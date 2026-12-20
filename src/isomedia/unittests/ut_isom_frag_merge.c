#include "tests.h"
#include <gpac/internal/isomedia_dev.h>

/* Regression tests for #4202: merging track fragments must keep one composition
offset (ctts) and one sample dependency (sdtp) entry per sample, including the
samples already in the moov, since reading takes the values by sample number and
purging samples during progressive reading removes from these tables by count.
Without composition offsets, the fragments written here hold runs of equal size,
duration and flags, which the reader merges as packed runs. */

#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE) && !defined(GPAC_DISABLE_ISOM_FRAGMENTS)

#define UT_FRAG_FILE "ut-isom-frag-merge.mp4"
#define UT_FRAG_SAMPLE_SIZE 8
#define UT_FRAG_SAMPLE_DUR 1024
#define UT_FRAG_MOOV_SAMPLES 3
#define UT_FRAG_FRAG_SAMPLES 4

/* writes nb_moov samples in the moov (no composition offset, so no ctts), then two fragments of UT_FRAG_FRAG_SAMPLES
samples each with the given composition offset; in each fragment, the first sample is sync and depends on no other,
the following ones are not sync and depend on others */
static GF_Err write_frag_file(u32 nb_moov, s32 cts_offset)
{
	GF_ISOFile *mov;
	GF_GenericSampleDescription desc = {0};
	u8 data[UT_FRAG_SAMPLE_SIZE];
	u32 track, desc_index = 0, i, f;
	GF_ISOTrackID track_id;
	u64 dts = 0;
	GF_Err e;

	memset(data, 0x55, sizeof(data));
	mov = gf_isom_open(UT_FRAG_FILE, GF_ISOM_OPEN_WRITE, NULL);
	if (!mov) return GF_IO_ERR;
	track = gf_isom_new_track(mov, 0, GF_ISOM_MEDIA_AUDIO, 48000);
	if (!track) { gf_isom_delete(mov); return GF_IO_ERR; }
	track_id = gf_isom_get_track_id(mov, track);
	desc.codec_tag = GF_4CC('t', 'e', 's', 't');
	e = gf_isom_new_generic_sample_description(mov, track, NULL, NULL, &desc, &desc_index);
	if (e) goto exit;

	for (i=0; i<nb_moov; i++) {
		GF_ISOSample samp = {0};
		samp.data = data;
		samp.dataLength = UT_FRAG_SAMPLE_SIZE;
		samp.DTS = dts;
		samp.IsRAP = RAP;
		e = gf_isom_add_sample(mov, track, desc_index, &samp);
		if (e) goto exit;
		dts += UT_FRAG_SAMPLE_DUR;
	}
	if (nb_moov) {
		e = gf_isom_set_last_sample_duration(mov, track, UT_FRAG_SAMPLE_DUR);
		if (e) goto exit;
	}

	e = gf_isom_setup_track_fragment(mov, track_id, desc_index, UT_FRAG_SAMPLE_DUR, UT_FRAG_SAMPLE_SIZE, 0, 0, 0, GF_FALSE);
	if (e) goto exit;
	e = gf_isom_finalize_for_fragment(mov, 0, GF_TRUE);
	if (e) goto exit;

	for (f=0; f<2; f++) {
		e = gf_isom_start_fragment(mov, GF_ISOM_FRAG_MOOF_FIRST);
		if (e) goto exit;
		e = gf_isom_set_traf_base_media_decode_time(mov, track_id, dts);
		if (e) goto exit;
		for (i=0; i<UT_FRAG_FRAG_SAMPLES; i++) {
			GF_ISOSample samp = {0};
			samp.data = data;
			samp.dataLength = UT_FRAG_SAMPLE_SIZE;
			samp.DTS = dts;
			samp.IsRAP = i ? RAP_NO : RAP;
			samp.CTS_Offset = cts_offset;
			e = gf_isom_fragment_add_sample(mov, track_id, &samp, desc_index, UT_FRAG_SAMPLE_DUR, 0, 0, GF_FALSE);
			if (e) goto exit;
			e = gf_isom_fragment_set_sample_flags(mov, track_id, 0, i ? 1 : 2, 0, 0);
			if (e) goto exit;
			dts += UT_FRAG_SAMPLE_DUR;
		}
	}

exit:
	if (e) {
		gf_isom_delete(mov);
		return e;
	}
	return gf_isom_close(mov);
}

/* checks the dependency entries of samples first_sample to nb_samples: samples from the moov have no known
dependency, and first_sample_flags only apply to the first sample of each fragment */
static void check_samples(GF_ISOFile *mov, u32 nb_moov, s32 cts_offset, u32 nb_purged, u32 nb_samples)
{
	u32 i;
	for (i=1; i<=nb_samples; i++) {
		u32 is_leading, depends_on, depended_on, redundant, di;
		u32 orig_num = i + nb_purged;
		u32 expected = 0;
		s32 cts;
		GF_ISOSample *samp;
		if (orig_num > nb_moov) expected = ((orig_num - nb_moov - 1) % UT_FRAG_FRAG_SAMPLES) ? 1 : 2;
		GF_Err e = gf_isom_get_sample_flags(mov, 1, i, &is_leading, &depends_on, &depended_on, &redundant);
		assert_equal(e, GF_OK, "%d");
		assert_equal(depends_on, expected, "%u");
		samp = gf_isom_get_sample_info(mov, 1, i, &di, NULL);
		assert_not_null(samp);
		cts = samp->CTS_Offset;
		gf_isom_sample_del(&samp);
		assert_equal(cts, ((orig_num > nb_moov) ? cts_offset : 0), "%d");
	}
}

static void check_tables(GF_SampleTableBox *stbl, u32 nb_samples)
{
	assert_equal(stbl->SampleSize->sampleCount, nb_samples, "%u");
	assert_not_null(stbl->SampleDep);
	if (stbl->SampleDep) assert_equal(stbl->SampleDep->sampleCount, nb_samples, "%u");
	assert_not_null(stbl->CompositionOffset);
	if (stbl->CompositionOffset) {
		GF_CompositionOffsetBox *ctts = stbl->CompositionOffset;
		u32 i, nb_cts = 0;
		for (i=0; i<ctts->nb_entries; i++) nb_cts += ctts->unpack_mode ? 1 : ctts->entries[i].sampleCount;
		assert_equal(nb_cts, nb_samples, "%u");
		assert_equal(ctts->w_LastSampleNumber, nb_samples, "%u");
	}
}

/* cleanups run after the test function, also when an assertion fails, in reverse order of registration */
static void defer_delete_file(void *name)
{
	gf_file_delete((const char *) name);
}

static void defer_free(void *ptr)
{
	gf_free(ptr);
}

static void defer_close_movie(void *mov)
{
	gf_isom_close((GF_ISOFile *) mov);
}

/* reads the file as progressive reading from a pipe does: the moov and first fragment, purge, then the
second fragment merged after the purge (with the composition offsets unpacked), purge again */
static void check_merge_and_purge(u32 nb_moov, s32 cts_offset)
{
	GF_ISOFile *mov = NULL;
	GF_TrackBox *trak;
	GF_SampleTableBox *stbl;
	u8 *data = NULL;
	u32 size = 0, offset = 0, nb_moof = 0, nb_samples, nb_purged;
	u64 missing = 0;
	FILE *f;
	GF_Err e;

	test_defer(defer_delete_file, UT_FRAG_FILE);
	e = write_frag_file(nb_moov, cts_offset);
	assert_equal(e, GF_OK, "%d");
	e = gf_file_load_data(UT_FRAG_FILE, &data, &size);
	assert_equal(e, GF_OK, "%d");
	test_defer(defer_free, data);

	/* the file ends at the second moof */
	while (offset + 8 <= size) {
		u32 box_size = GF_4CC(data[offset], data[offset+1], data[offset+2], data[offset+3]);
		if (GF_4CC(data[offset+4], data[offset+5], data[offset+6], data[offset+7]) == GF_4CC('m','o','o','f')) {
			nb_moof++;
			if (nb_moof==2) break;
		}
		if (box_size < 8) break;
		offset += box_size;
	}
	assert_equal(nb_moof, 2, "%u");
	f = gf_fopen(UT_FRAG_FILE, "wb");
	assert_not_null(f);
	gf_fwrite(data, offset, f);
	gf_fclose(f);

	e = gf_isom_open_progressive(UT_FRAG_FILE, 0, 0, GF_FALSE, &mov, &missing);
	assert_equal(e, GF_OK, "%d");
	assert_not_null(mov);
	test_defer(defer_close_movie, mov);
	trak = gf_isom_get_track_box(mov, 1);
	assert_not_null(trak);
	stbl = trak->Media->information->sampleTable;

	/* one entry per sample in each table, or purging underflows */
	nb_samples = gf_isom_get_sample_count(mov, 1);
	assert_equal(nb_samples, nb_moov + UT_FRAG_FRAG_SAMPLES, "%u");
	check_tables(stbl, nb_samples);
	check_samples(mov, nb_moov, cts_offset, 0, nb_samples);

	/* purge one sample, then all but the last two, as progressive reading does */
	e = gf_isom_purge_samples(mov, 1, 1);
	assert_equal(e, GF_OK, "%d");
	check_tables(stbl, nb_samples - 1);
	check_samples(mov, nb_moov, cts_offset, 1, nb_samples - 1);
	nb_purged = nb_samples - 2;
	e = gf_isom_purge_samples(mov, 1, nb_purged - 1);
	assert_equal(e, GF_OK, "%d");
	check_tables(stbl, 2);
	check_samples(mov, nb_moov, cts_offset, nb_purged, 2);

	/* the second fragment arrives */
	f = gf_fopen(UT_FRAG_FILE, "wb");
	assert_not_null(f);
	gf_fwrite(data, size, f);
	gf_fclose(f);
	e = gf_isom_refresh_fragmented(mov, &missing, UT_FRAG_FILE);
	assert_equal(e, GF_OK, "%d");
	nb_samples = gf_isom_get_sample_count(mov, 1);
	assert_equal(nb_samples, 2 + UT_FRAG_FRAG_SAMPLES, "%u");
	check_tables(stbl, nb_samples);
	check_samples(mov, nb_moov, cts_offset, nb_purged, nb_samples);

	e = gf_isom_purge_samples(mov, 1, nb_samples - 1);
	assert_equal(e, GF_OK, "%d");
	check_tables(stbl, 1);
}

unittest(isom_frag_merge_packed_runs_dependency_entries)
{
	check_merge_and_purge(0, 0);
}

unittest(isom_frag_merge_moov_samples_dependency_entries)
{
	check_merge_and_purge(UT_FRAG_MOOV_SAMPLES, 0);
}

/* the fragment samples carry a composition offset, the moov samples have none (no ctts) */
unittest(isom_frag_merge_moov_samples_composition_offsets)
{
	check_merge_and_purge(UT_FRAG_MOOV_SAMPLES, 512);
}

#else

unittest_disabled(isom_frag_merge_packed_runs_dependency_entries, "ISO media write or fragments disabled")
unittest_disabled(isom_frag_merge_moov_samples_dependency_entries, "ISO media write or fragments disabled")
unittest_disabled(isom_frag_merge_moov_samples_composition_offsets, "ISO media write or fragments disabled")

#endif
