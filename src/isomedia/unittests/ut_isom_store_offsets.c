#include "tests.h"

#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE)

/* UpdateOffsets is static: include the implementation instead of exporting it for
testing (see unittests/README.md). */
#include "../isom_store.c"

/* Chunk offsets are relative to the end of the moov. Shifting them can push a track
past 0xFFFFFFFF, which promotes its stco to co64 and grows the moov, which grows the
shift and can promote the tracks that were just below the limit. UpdateOffsets must
keep shifting until the computed moov size stops growing: stopping earlier leaves the
later tracks short by the co64 growth, so their samples are read at the wrong position. */

#define UT_NB_TRACKS		2
#define UT_CHUNKS_PER_TRACK	3
#define UT_SAMPLE_SIZE		16
/* mdat header for a 32-bit size field, as used with offset_mdat=GF_TRUE */
#define UT_MDAT_HDR			8
/* an stco entry is 4 bytes, a co64 entry 8: promoting one track grows the moov by this */
#define UT_PROMOTION_GROWTH	(4 * UT_CHUNKS_PER_TRACK)

typedef struct {
	GF_ISOFile *movie;
	GF_List *writers;
	u32 track[UT_NB_TRACKS];
	u64 orig[UT_NB_TRACKS][UT_CHUNKS_PER_TRACK];
} OffsetFixture;

static void free_offset_fixture(void *ptr)
{
	OffsetFixture *fx = (OffsetFixture *) ptr;
	if (!fx) return;
	/* the writers only reference sample table boxes owned by the movie */
	if (fx->writers) {
		CleanWriters(fx->writers);
		gf_list_del(fx->writers);
	}
	if (fx->movie) gf_isom_delete(fx->movie);
	gf_free(fx);
}

/* the shift UpdateOffsets applies for the moov size currently computed: every chunk
offset must finally be relative to this value for the file to be readable */
static u64 final_shift(GF_ISOFile *movie, GF_List *writers)
{
	return GetMoovAndMetaSize(movie, writers) + movie->padding + UT_MDAT_HDR;
}

static OffsetFixture *make_offset_fixture(u32 padding)
{
	u32 t, i;
	OffsetFixture *fx;
	MovieWriter mw;
	GF_Err e;

	GF_SAFEALLOC(fx, OffsetFixture);
	assert_not_null(fx);
	if (!fx) return NULL;
	test_defer(free_offset_fixture, fx);

	fx->movie = gf_isom_open("ut-isom-offsets.mp4", GF_ISOM_WRITE_EDIT, NULL);
	assert_not_null(fx->movie);
	if (!fx->movie) return NULL;
	fx->movie->padding = padding;
	/* mdat below 4 GB, so its header stays 8 bytes: the promotion is driven by the
	chunk offsets, not by the size of the media data */
	fx->movie->mdat->dataSize = 0x10000;

	for (t=0; t<UT_NB_TRACKS; t++) {
		GF_GenericSampleDescription desc = {0};
		u8 data[UT_SAMPLE_SIZE];
		u32 desc_index = 0;

		fx->track[t] = gf_isom_new_track(fx->movie, 0, GF_ISOM_MEDIA_VISUAL, 1000);
		assert_true(fx->track[t] != 0);
		if (!fx->track[t]) return NULL;
		desc.codec_tag = GF_4CC('t', 'e', 's', 't');
		e = gf_isom_new_generic_sample_description(fx->movie, fx->track[t], NULL, NULL, &desc, &desc_index);
		assert_equal(e, GF_OK, "%d");
		if (e) return NULL;

		for (i=0; i<UT_CHUNKS_PER_TRACK; i++) {
			GF_ISOSample samp = {0};
			memset(data, (int) (t*UT_CHUNKS_PER_TRACK + i + 1), sizeof(data));
			samp.data = data;
			samp.dataLength = UT_SAMPLE_SIZE;
			samp.DTS = i*1024;
			samp.IsRAP = RAP;
			e = gf_isom_add_sample(fx->movie, fx->track[t], desc_index, &samp);
			assert_equal(e, GF_OK, "%d");
			if (e) return NULL;
		}
	}

	/* SetupWriters builds the stsc/stco tables UpdateOffsets shifts, as done before the
	offsets are finalized when writing an interleaved file */
	memset(&mw, 0, sizeof(mw));
	mw.movie = fx->movie;
	fx->writers = gf_list_new();
	assert_not_null(fx->writers);
	if (!fx->writers) return NULL;
	e = SetupWriters(&mw, fx->writers, 0);
	assert_equal(e, GF_OK, "%d");
	if (e) return NULL;
	assert_equal(gf_list_count(fx->writers), UT_NB_TRACKS, "%u");

	/* one chunk per sample; the offset values set below replace the ones recorded here */
	for (t=0; t<UT_NB_TRACKS; t++) {
		TrackWriter *w = (TrackWriter *) gf_list_get(fx->writers, t);
		assert_not_null(w);
		if (!w) return NULL;
		/* otherwise shift_chunk_offsets skips the track and nothing is promoted */
		assert_true(w->all_dref_mode != ISOM_DREF_EXT);
		assert_true(Media_IsSelfContained(w->mdia, 1));
		for (i=0; i<UT_CHUNKS_PER_TRACK; i++) {
			e = stbl_SetChunkAndOffset(w->stbl, i+1, 1, w->stsc, &w->stco, (u64) i*UT_SAMPLE_SIZE, GF_TRUE, 1);
			assert_equal(e, GF_OK, "%d");
			if (e) return NULL;
		}
		/* must start 32-bit: the promotion is what is under test */
		assert_equal(w->stco->type, GF_ISOM_BOX_TYPE_STCO, "%u");
		assert_equal(((GF_ChunkOffsetBox *) w->stco)->nb_entries, UT_CHUNKS_PER_TRACK, "%u");
	}
	return fx;
}

/* places the last chunk of the track at last_offset, the other chunks just before it */
static void set_chunk_offsets(OffsetFixture *fx, u32 track_idx, u64 last_offset)
{
	u32 i;
	TrackWriter *w = (TrackWriter *) gf_list_get(fx->writers, track_idx);
	GF_ChunkOffsetBox *stco = (GF_ChunkOffsetBox *) w->stco;
	u64 base = last_offset - (u64) UT_SAMPLE_SIZE * (UT_CHUNKS_PER_TRACK - 1);

	assert_less_equal(last_offset, (u64) 0xFFFFFFFF, LLU);
	for (i=0; i<UT_CHUNKS_PER_TRACK; i++) {
		fx->orig[track_idx][i] = base + (u64) i*UT_SAMPLE_SIZE;
		stco->offsets[i] = (u32) fx->orig[track_idx][i];
	}
}

static u64 chunk_offset(TrackWriter *w, u32 idx)
{
	if (w->stco->type == GF_ISOM_BOX_TYPE_CO64)
		return ((GF_ChunkLargeOffsetBox *) w->stco)->offsets[idx];
	return ((GF_ChunkOffsetBox *) w->stco)->offsets[idx];
}

static void check_chunk_offsets(OffsetFixture *fx, const Bool *promoted)
{
	u32 t, i;
	u64 shift = final_shift(fx->movie, fx->writers);

	for (t=0; t<UT_NB_TRACKS; t++) {
		TrackWriter *w = (TrackWriter *) gf_list_get(fx->writers, t);
		assert_equal(w->stco->type, promoted[t] ? GF_ISOM_BOX_TYPE_CO64 : GF_ISOM_BOX_TYPE_STCO, "%u");
		for (i=0; i<UT_CHUNKS_PER_TRACK; i++)
			assert_equal(chunk_offset(w, i), fx->orig[t][i] + shift, LLU);
	}
}

/* Regression test: the first shift only promotes track 0, so the shift needed to place
track 1 is only known once track 0 has grown the moov. */
unittest(isom_store_offsets_shift_until_moov_stable)
{
	OffsetFixture *fx;
	Bool promoted[UT_NB_TRACKS] = { GF_TRUE, GF_TRUE };
	u64 first, second;
	GF_Err e;

	fx = make_offset_fixture(0);
	assert_not_null(fx);
	if (!fx) return;

	first = final_shift(fx->movie, fx->writers);
	second = first + UT_PROMOTION_GROWTH;
	/* track 0 crosses 0xFFFFFFFF with the first shift, track 1 only once the growth
	from track 0's promotion is added */
	set_chunk_offsets(fx, 0, (u64) 0xFFFFFFFF - first + 1);
	set_chunk_offsets(fx, 1, (u64) 0xFFFFFFFF - second + 1);

	e = UpdateOffsets(fx->movie, fx->writers, GF_TRUE, GF_TRUE);
	assert_equal(e, GF_OK, "%d");
	if (e) return;

	/* with a single extra pass track 1 ends up UT_PROMOTION_GROWTH short, which is the
	reported corruption */
	check_chunk_offsets(fx, promoted);
}

/* Control: both tracks cross with the first shift, so one extra pass is enough and
shifting any further would corrupt the offsets. */
unittest(isom_store_offsets_all_tracks_promote_at_once)
{
	OffsetFixture *fx;
	Bool promoted[UT_NB_TRACKS] = { GF_TRUE, GF_TRUE };
	u64 first;
	GF_Err e;

	fx = make_offset_fixture(0);
	assert_not_null(fx);
	if (!fx) return;

	first = final_shift(fx->movie, fx->writers);
	set_chunk_offsets(fx, 0, (u64) 0xFFFFFFFF - first + 1);
	set_chunk_offsets(fx, 1, (u64) 0xFFFFFFFF - first + 1);

	e = UpdateOffsets(fx->movie, fx->writers, GF_TRUE, GF_TRUE);
	assert_equal(e, GF_OK, "%d");
	if (e) return;

	check_chunk_offsets(fx, promoted);
}

/* Control: offsets far from the 32-bit limit, with padding set. The moov size never
changes, so the offsets must be shifted by exactly the initial moov size. */
unittest(isom_store_offsets_no_co64_promotion)
{
	OffsetFixture *fx;
	Bool promoted[UT_NB_TRACKS] = { GF_FALSE, GF_FALSE };
	GF_Err e;

	fx = make_offset_fixture(1000);
	assert_not_null(fx);
	if (!fx) return;

	set_chunk_offsets(fx, 0, (u64) 0x10000);
	set_chunk_offsets(fx, 1, (u64) 0x20000);

	e = UpdateOffsets(fx->movie, fx->writers, GF_TRUE, GF_TRUE);
	assert_equal(e, GF_OK, "%d");
	if (e) return;

	check_chunk_offsets(fx, promoted);
}

#else
unittest_disabled(isom_store_offsets_shift_until_moov_stable, "ISO media write disabled")
unittest_disabled(isom_store_offsets_all_tracks_promote_at_once, "ISO media write disabled")
unittest_disabled(isom_store_offsets_no_co64_promotion, "ISO media write disabled")
#endif
