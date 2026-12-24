#include "tests.h"
#include <gpac/internal/isomedia_dev.h>

#if !defined(GPAC_DISABLE_ISOM)

/* Declared text length (0xFF00) far exceeds the 2 payload bytes.
   gf_bs_read_data copies nothing on overread, so the parser must clamp
   len to the available payload instead of exposing uninitialized text. */
unittest(subtitle_truncated_text_len)
{
	u8 data[] = {0xFF, 0x00, 'H', 'i'};
	GF_BitStream *bs = gf_bs_new(data, sizeof(data), GF_BITSTREAM_READ);
	GF_TextSample *samp;
	assert_not_null(bs);
	samp = gf_isom_parse_text_sample(bs);
	assert_not_null(samp);
	assert_equal(samp->len, 2, "%u");
	assert_not_null(samp->text);
	assert_equal_mem(samp->text, "Hi", 2);
	gf_isom_delete_text_sample(samp);
	gf_bs_del(bs);
}

unittest(subtitle_valid_text_len)
{
	u8 data[] = {0x00, 0x05, 'h', 'e', 'l', 'l', 'o'};
	GF_BitStream *bs = gf_bs_new(data, sizeof(data), GF_BITSTREAM_READ);
	GF_TextSample *samp;
	assert_not_null(bs);
	samp = gf_isom_parse_text_sample(bs);
	assert_not_null(samp);
	assert_equal(samp->len, 5, "%u");
	assert_not_null(samp->text);
	assert_equal_mem(samp->text, "hello", 5);
	gf_isom_delete_text_sample(samp);
	gf_bs_del(bs);
}

unittest(subtitle_add_text_overflow)
{
	GF_TextSample *samp = gf_isom_new_text_sample();
	assert_not_null(samp);
	samp->len = GF_UINT_MAX;
	assert_equal(gf_isom_text_add_text(samp, "x", 1), GF_OUT_OF_MEM, "%d");
	samp->len = 0;
	gf_isom_delete_text_sample(samp);
}

#endif
