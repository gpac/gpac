#include "tests.h"
#include <gpac/isomedia.h>
#include <gpac/tools.h>

/* Regression test for a fragment that starts later than the durations of the samples before it add up to
(tfdt higher than the cumulated time). MergeTrack() gives the difference to the last sample before the
fragment. It did not add it to the cumulated time, so it found the same difference again at every later
fragment and each of them started later than its tfdt. */

#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE) && !defined(GPAC_DISABLE_ISOM_FRAGMENTS)

#define UT_GAP_FILE "ut-isom-tfdt-gap.mp4"
#define UT_GAP_SAMPLE_SIZE 8
#define UT_GAP_SAMPLE_DUR 512
#define UT_GAP_FRAGS 5
#define UT_GAP_FRAG_SAMPLES 4
/* the fragment that starts later than the one before it ends (0-based), and by how much */
#define UT_GAP_FRAG 2
#define UT_GAP 3000

static void gap_delete_file(void *name)
{
	gf_file_delete((const char *) name);
}

static void gap_close_file(void *mov)
{
	gf_isom_delete((GF_ISOFile *) mov);
}

/* the decode time the file gives to a sample: the tfdt of its fragment plus the durations before it */
static u64 gap_sample_dts(u32 frag, u32 idx)
{
	u64 dts = (u64) frag * UT_GAP_FRAG_SAMPLES * UT_GAP_SAMPLE_DUR + idx * UT_GAP_SAMPLE_DUR;
	if (frag >= UT_GAP_FRAG) dts += UT_GAP;
	return dts;
}

/* writes UT_GAP_FRAGS fragments with a tfdt each. The duration of the last sample before the gap is
last_dur, which does not cover the gap */
static GF_Err gap_write_file(u32 last_dur)
{
	GF_ISOFile *mov;
	GF_GenericSampleDescription desc = {0};
	u8 data[UT_GAP_SAMPLE_SIZE];
	u32 track, desc_index = 0, i, f;
	GF_ISOTrackID track_id;
	GF_Err e;

	memset(data, 0x55, sizeof(data));
	mov = gf_isom_open(UT_GAP_FILE, GF_ISOM_OPEN_WRITE, NULL);
	if (!mov) return GF_IO_ERR;
	track = gf_isom_new_track(mov, 0, GF_ISOM_MEDIA_AUDIO, 48000);
	if (!track) { gf_isom_delete(mov); return GF_IO_ERR; }
	track_id = gf_isom_get_track_id(mov, track);
	desc.codec_tag = GF_4CC('t', 'e', 's', 't');
	e = gf_isom_new_generic_sample_description(mov, track, NULL, NULL, &desc, &desc_index);
	if (e) goto exit;
	e = gf_isom_setup_track_fragment(mov, track_id, desc_index, UT_GAP_SAMPLE_DUR, UT_GAP_SAMPLE_SIZE, 0, 0, 0, GF_FALSE);
	if (e) goto exit;
	e = gf_isom_finalize_for_fragment(mov, 0, GF_TRUE);
	if (e) goto exit;

	for (f=0; f<UT_GAP_FRAGS; f++) {
		e = gf_isom_start_fragment(mov, GF_ISOM_FRAG_MOOF_FIRST);
		if (e) goto exit;
		e = gf_isom_set_traf_base_media_decode_time(mov, track_id, gap_sample_dts(f, 0));
		if (e) goto exit;
		for (i=0; i<UT_GAP_FRAG_SAMPLES; i++) {
			GF_ISOSample samp = {0};
			u32 dur = UT_GAP_SAMPLE_DUR;
			if ((f+1 == UT_GAP_FRAG) && (i+1 == UT_GAP_FRAG_SAMPLES)) dur = last_dur;
			samp.data = data;
			samp.dataLength = UT_GAP_SAMPLE_SIZE;
			samp.DTS = gap_sample_dts(f, i);
			samp.IsRAP = RAP;
			e = gf_isom_fragment_add_sample(mov, track_id, &samp, desc_index, dur, 0, 0, GF_FALSE);
			if (e) goto exit;
		}
	}

exit:
	if (e) {
		gf_isom_delete(mov);
		return e;
	}
	return gf_isom_close(mov);
}

/* writes the file, reads it back and checks that every sample has the decode time its fragment gives it */
static void gap_check_file(u32 last_dur)
{
	GF_ISOFile *mov;
	u32 f, i;
	GF_Err e;

	test_defer(gap_delete_file, UT_GAP_FILE);
	e = gap_write_file(last_dur);
	assert_equal(e, GF_OK, "%d");

	mov = gf_isom_open(UT_GAP_FILE, GF_ISOM_OPEN_READ, NULL);
	assert_not_null(mov);
	test_defer(gap_close_file, mov);
	assert_equal(gf_isom_get_track_count(mov), 1, "%u");
	assert_equal(gf_isom_get_sample_count(mov, 1), UT_GAP_FRAGS*UT_GAP_FRAG_SAMPLES, "%u");

	for (f=0; f<UT_GAP_FRAGS; f++) {
		for (i=0; i<UT_GAP_FRAG_SAMPLES; i++) {
			u32 di = 0;
			u64 offset = 0;
			u64 dts;
			GF_ISOSample *samp = gf_isom_get_sample_info(mov, 1, f*UT_GAP_FRAG_SAMPLES + i + 1, &di, &offset);
			assert_not_null(samp);
			dts = samp->DTS;
			gf_isom_sample_del(&samp);
			assert_equal(dts, gap_sample_dts(f, i), LLU);
		}
	}
}

/* the last sample before the gap has the duration of the others */
unittest(isom_tfdt_gap_not_repeated)
{
	gap_check_file(UT_GAP_SAMPLE_DUR);
}

/* the last sample before the gap has a duration of 0 */
unittest(isom_tfdt_gap_not_repeated_null_duration)
{
	gap_check_file(0);
}

#else
unittest_disabled(isom_tfdt_gap_not_repeated, "ISO media fragment writing disabled")
unittest_disabled(isom_tfdt_gap_not_repeated_null_duration, "ISO media fragment writing disabled")
#endif
