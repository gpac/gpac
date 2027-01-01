#include "tests.h"
#include <gpac/id3.h>
#include <string.h>

static GF_BitStream *id3_bs_from_tag(GF_ID3_TAG *tag)
{
	GF_BitStream *bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	if (!bs) return NULL;
	if (gf_id3_to_bitstream(tag, bs) != GF_OK) {
		gf_bs_del(bs);
		return NULL;
	}
	return bs;
}

unittest(id3_roundtrip_terminated_uris)
{
	GF_ID3_TAG src, dst;
	GF_BitStream *wbs, *rbs;
	u8 *buf = NULL;
	u32 size = 0;
	u8 payload[] = { 0x49, 0x44, 0x33, 0x04 };

	memset(&src, 0, sizeof(src));
	memset(&dst, 0, sizeof(dst));
	assert_equal(gf_id3_tag_new(&src, 1000, 42, payload, sizeof(payload)), GF_OK, "%d");

	wbs = id3_bs_from_tag(&src);
	assert_not_null(wbs);
	gf_bs_get_content(wbs, &buf, &size);
	gf_bs_del(wbs);
	assert_not_null(buf);

	rbs = gf_bs_new(buf, size, GF_BITSTREAM_READ);
	assert_not_null(rbs);
	assert_equal(gf_id3_from_bitstream(&dst, rbs), GF_OK, "%d");
	gf_bs_del(rbs);
	gf_free(buf);

	assert_equal(dst.timescale, 1000, "%u");
	assert_equal(dst.pts, (u64) 42, LLU);
	assert_equal_str(dst.scheme_uri, src.scheme_uri);
	assert_equal_str(dst.value_uri, src.value_uri);
	assert_equal(dst.data_length, (u32) sizeof(payload), "%u");
	assert_true(dst.data && !memcmp(dst.data, payload, sizeof(payload)));

	gf_id3_tag_free(&src);
	gf_id3_tag_free(&dst);
}

unittest(id3_unterminated_uris_are_safe_c_strings)
{
	/* Serialized tag whose URI fields are not NUL-terminated.
	 * mux_isom copies them with gf_strdup, which used to read past the heap block. */
	u8 blob[] = {
		0x00, 0x00, 0x03, 0xE8, /* timescale 1000 */
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* pts */
		0x00, 0x00, 0x00, 0x04, 'A', 'A', 'A', 'A',
		0x00, 0x00, 0x00, 0x01, 'B',
		0x00, 0x00, 0x00, 0x01, 0x00
	};
	GF_ID3_TAG tag;
	GF_BitStream *bs;
	char *scheme_copy, *value_copy;

	memset(&tag, 0, sizeof(tag));
	bs = gf_bs_new(blob, sizeof(blob), GF_BITSTREAM_READ);
	assert_not_null(bs);
	assert_equal(gf_id3_from_bitstream(&tag, bs), GF_OK, "%d");
	gf_bs_del(bs);

	assert_not_null(tag.scheme_uri);
	assert_not_null(tag.value_uri);
	assert_equal_str(tag.scheme_uri, "AAAA");
	assert_equal_str(tag.value_uri, "B");

	/* Same use as mp4_process_id3(): these must not read past the allocation. */
	scheme_copy = gf_strdup(tag.scheme_uri);
	value_copy = gf_strdup(tag.value_uri);
	assert_equal_str(scheme_copy, "AAAA");
	assert_equal_str(value_copy, "B");
	gf_free(scheme_copy);
	gf_free(value_copy);

	gf_id3_tag_free(&tag);
}

unittest(id3_truncated_field_is_rejected)
{
	u8 blob[] = {
		0x00, 0x00, 0x03, 0xE8,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x08, 'A', 'A' /* length says 8, only 2 bytes follow */
	};
	GF_ID3_TAG tag;
	GF_BitStream *bs;

	memset(&tag, 0, sizeof(tag));
	bs = gf_bs_new(blob, sizeof(blob), GF_BITSTREAM_READ);
	assert_not_null(bs);
	assert_true(gf_id3_from_bitstream(&tag, bs) != GF_OK);
	gf_bs_del(bs);
	gf_id3_tag_free(&tag);
}
