#include "tests.h"
#include <gpac/isomedia.h>
#include <gpac/tools.h>

/* Regression tests for the msix brand of DASH media segments: the styp listed msix as a compatible brand
for every segment, also when the segment was written without a sidx. msix is the brand of the Indexed Media
Segment (ISO/IEC 23009-1:2019, 6.3.4.4), which shall contain one or more sidx boxes. */

#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE) && !defined(GPAC_DISABLE_ISOM_FRAGMENTS)

#define UT_STYP_INIT "ut-isom-styp-msix-init.mp4"
#define UT_STYP_SEG "ut-isom-styp-msix-seg.m4s"
#define UT_STYP_PREV_SEG "ut-isom-styp-msix-prev.m4s"
#define UT_STYP_SAMPLE_SIZE 8
#define UT_STYP_SAMPLE_DUR 1024
#define UT_STYP_FRAGS 2
#define UT_STYP_FRAG_SAMPLES 4

typedef enum {
	/* gf_isom_close_segment() with a negative number of subsegments per sidx: no sidx */
	UT_STYP_CLOSE_NO_SIDX = 0,
	/* gf_isom_close_segment() with a reference track: one sidx for the segment */
	UT_STYP_CLOSE_SIDX,
	/* gf_isom_close_segment() with subsegments per sidx, but no reference track and no daisy chain: no sidx */
	UT_STYP_CLOSE_NO_REF,
	/* each fragment written with gf_isom_flush_fragments(), as for low latency output: no sidx */
	UT_STYP_FLUSH,
} StypSegMode;

static void defer_delete_file(void *name)
{
	gf_file_delete((const char *) name);
}

static void defer_free(void *ptr)
{
	gf_free(ptr);
}

/* writes one DASH media segment of UT_STYP_FRAGS fragments in its own file */
static GF_Err write_segment(GF_ISOFile *mov, GF_ISOTrackID track_id, u32 desc_index, const char *name, StypSegMode mode, u64 *dts)
{
	u8 data[UT_STYP_SAMPLE_SIZE];
	u64 seg_dts = *dts;
	u32 i, f;
	GF_Err e;

	memset(data, 0x55, sizeof(data));
	e = gf_isom_start_segment(mov, name, GF_FALSE);
	if (e) return e;
	for (f=0; f<UT_STYP_FRAGS; f++) {
		e = gf_isom_start_fragment(mov, GF_ISOM_FRAG_MOOF_FIRST);
		if (e) return e;
		e = gf_isom_set_traf_base_media_decode_time(mov, track_id, *dts);
		if (e) return e;
		for (i=0; i<UT_STYP_FRAG_SAMPLES; i++) {
			GF_ISOSample samp = {0};
			samp.data = data;
			samp.dataLength = UT_STYP_SAMPLE_SIZE;
			samp.DTS = *dts;
			samp.IsRAP = RAP;
			e = gf_isom_fragment_add_sample(mov, track_id, &samp, desc_index, UT_STYP_SAMPLE_DUR, 0, 0, GF_FALSE);
			if (e) return e;
			*dts += UT_STYP_SAMPLE_DUR;
		}
		if (mode==UT_STYP_FLUSH) {
			e = gf_isom_flush_fragments(mov, GF_FALSE);
			if (e) return e;
		}
	}
	return gf_isom_close_segment(mov,
		(mode==UT_STYP_CLOSE_SIDX) ? 0 : ((mode==UT_STYP_CLOSE_NO_REF) ? 1 : -1),
		(mode==UT_STYP_CLOSE_SIDX) ? track_id : 0,
		seg_dts, 0, *dts, GF_FALSE, GF_FALSE, GF_FALSE, GF_FALSE, 0, NULL, NULL, NULL);
}

/* writes an init segment and one media segment, after another one with a sidx if after_indexed is set */
static GF_Err write_segments(StypSegMode mode, Bool after_indexed)
{
	GF_ISOFile *mov;
	GF_GenericSampleDescription desc = {0};
	u32 track, desc_index = 0;
	GF_ISOTrackID track_id;
	u64 dts = 0;
	GF_Err e;

	mov = gf_isom_open(UT_STYP_INIT, GF_ISOM_OPEN_WRITE, NULL);
	if (!mov) return GF_IO_ERR;
	track = gf_isom_new_track(mov, 0, GF_ISOM_MEDIA_AUDIO, 48000);
	if (!track) { gf_isom_delete(mov); return GF_IO_ERR; }
	track_id = gf_isom_get_track_id(mov, track);
	desc.codec_tag = GF_4CC('t', 'e', 's', 't');
	e = gf_isom_new_generic_sample_description(mov, track, NULL, NULL, &desc, &desc_index);
	if (e) goto exit;
	e = gf_isom_setup_track_fragment(mov, track_id, desc_index, UT_STYP_SAMPLE_DUR, UT_STYP_SAMPLE_SIZE, 0, 0, 0, GF_FALSE);
	if (e) goto exit;
	e = gf_isom_finalize_for_fragment(mov, 1, GF_TRUE);
	if (e) goto exit;

	if (after_indexed) {
		e = write_segment(mov, track_id, desc_index, UT_STYP_PREV_SEG, UT_STYP_CLOSE_SIDX, &dts);
		if (e) goto exit;
	}
	e = write_segment(mov, track_id, desc_index, UT_STYP_SEG, mode, &dts);

exit:
	if (e) {
		gf_isom_delete(mov);
		return e;
	}
	return gf_isom_close(mov);
}

/* reads the top-level boxes of a segment and the compatible brands of its styp */
static void check_segment_file(const char *name, Bool expect_sidx)
{
	u8 *data = NULL;
	u32 size = 0, offset = 0, i;
	u32 nb_styp = 0, nb_sidx = 0, nb_moof = 0, nb_msdh = 0, nb_msix = 0;
	GF_Err e;

	e = gf_file_load_data(name, &data, &size);
	assert_equal(e, GF_OK, "%d");
	test_defer(defer_free, data);

	while (offset + 8 <= size) {
		u32 box_size = GF_4CC(data[offset], data[offset+1], data[offset+2], data[offset+3]);
		u32 box_type = GF_4CC(data[offset+4], data[offset+5], data[offset+6], data[offset+7]);
		if ((box_size < 8) || (box_size > size - offset)) break;
		if (box_type == GF_4CC('s','t','y','p')) {
			/* the segment starts with its styp */
			assert_equal(offset, 0, "%u");
			nb_styp++;
			/* compatible brands follow the major brand and the minor version */
			for (i=16; i+4<=box_size; i+=4) {
				u32 brand = GF_4CC(data[offset+i], data[offset+i+1], data[offset+i+2], data[offset+i+3]);
				if (brand == GF_ISOM_BRAND_MSDH) nb_msdh++;
				else if (brand == GF_ISOM_BRAND_MSIX) nb_msix++;
			}
		}
		else if (box_type == GF_4CC('s','i','d','x')) {
			/* the sidx comes before any moof */
			assert_equal(nb_moof, 0, "%u");
			nb_sidx++;
		}
		else if (box_type == GF_4CC('m','o','o','f')) nb_moof++;
		offset += box_size;
	}
	assert_equal(offset, size, "%u");
	assert_equal(nb_styp, 1, "%u");
	assert_equal(nb_moof, UT_STYP_FRAGS, "%u");
	assert_equal(nb_msdh, 1, "%u");
	/* msix if and only if the segment has a sidx */
	assert_equal(nb_sidx, (expect_sidx ? 1 : 0), "%u");
	assert_equal(nb_msix, nb_sidx, "%u");
}

static void check_segment(StypSegMode mode, Bool after_indexed, Bool expect_sidx)
{
	GF_Err e;

	test_defer(defer_delete_file, UT_STYP_INIT);
	test_defer(defer_delete_file, UT_STYP_SEG);
	if (after_indexed) test_defer(defer_delete_file, UT_STYP_PREV_SEG);
	e = write_segments(mode, after_indexed);
	assert_equal(e, GF_OK, "%d");
	if (after_indexed) check_segment_file(UT_STYP_PREV_SEG, GF_TRUE);
	check_segment_file(UT_STYP_SEG, expect_sidx);
}

unittest(isom_styp_no_msix_without_sidx)
{
	check_segment(UT_STYP_CLOSE_NO_SIDX, GF_FALSE, GF_FALSE);
}

unittest(isom_styp_msix_with_sidx)
{
	check_segment(UT_STYP_CLOSE_SIDX, GF_FALSE, GF_TRUE);
}

unittest(isom_styp_no_msix_without_reference_track)
{
	check_segment(UT_STYP_CLOSE_NO_REF, GF_FALSE, GF_FALSE);
}

unittest(isom_styp_no_msix_flush_fragments)
{
	check_segment(UT_STYP_FLUSH, GF_FALSE, GF_FALSE);
}

unittest(isom_styp_msix_removed_after_indexed_segment)
{
	check_segment(UT_STYP_CLOSE_NO_SIDX, GF_TRUE, GF_FALSE);
	check_segment(UT_STYP_FLUSH, GF_TRUE, GF_FALSE);
}

#else
unittest_disabled(isom_styp_no_msix_without_sidx, "ISO media fragment writing disabled")
unittest_disabled(isom_styp_msix_with_sidx, "ISO media fragment writing disabled")
unittest_disabled(isom_styp_no_msix_without_reference_track, "ISO media fragment writing disabled")
unittest_disabled(isom_styp_no_msix_flush_fragments, "ISO media fragment writing disabled")
unittest_disabled(isom_styp_msix_removed_after_indexed_segment, "ISO media fragment writing disabled")
#endif
