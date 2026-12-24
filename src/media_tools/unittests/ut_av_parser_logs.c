#include "tests.h"

#if !defined(GPAC_DISABLE_AV_PARSERS)

#include "../av_parsers.c"

typedef struct
{
	const char *names[64];
	s32 indices[64];
	u32 count;
} ParserLog;

static void parser_log_capture(void *udta, const char *field_name, u32 nb_bits, u64 field_val, s32 idx1, s32 idx2, s32 idx3)
{
	ParserLog *log = udta;
	(void) nb_bits;
	(void) field_val;
	(void) idx2;
	(void) idx3;
	if (log->count == 64) return;
	log->names[log->count] = field_name;
	log->indices[log->count] = idx1;
	log->count++;
}

static u32 parser_log_count(ParserLog *log, const char *name, s32 index)
{
	u32 i, count = 0;
	for (i=0; i<log->count; i++) {
		if (!strcmp(log->names[i], name) && (log->indices[i] == index)) count++;
	}
	return count;
}

unittest(vp9_quantization_log_names)
{
	const u8 data[] = { 0, 0 };
	ParserLog log = {0};
	GF_BitStream *bs = gf_bs_new(data, sizeof(data), GF_BITSTREAM_READ);

	gf_bs_set_logger(bs, parser_log_capture, &log);
	vp9_quantization_params(bs);

	assert_equal(parser_log_count(&log, "delta_coded_y_dc", -1), 1, "%u");
	assert_equal(parser_log_count(&log, "delta_coded_uv_dc", -1), 1, "%u");
	assert_equal(parser_log_count(&log, "delta_coded_uv_ac", -1), 1, "%u");
	gf_bs_del(bs);
}

unittest(m4a_extension_log_names)
{
	const u8 explicit_sbr[] = { 0x2a, 0x12, 0x58, 0x88, 0x00, 0x00 };
	const u8 sync_extensions[] = { 0x13, 0x88, 0x56, 0xe5, 0xa5, 0x48, 0x80 };
	GF_M4ADecSpecInfo cfg;
	ParserLog log = {0};
	GF_BitStream *bs = gf_bs_new(explicit_sbr, sizeof(explicit_sbr), GF_BITSTREAM_READ);

	gf_bs_set_logger(bs, parser_log_capture, &log);
	gf_m4a_parse_config(bs, &cfg, GF_TRUE);
	assert_equal(parser_log_count(&log, "channel_configuration", -1), 1, "%u");
	assert_equal(parser_log_count(&log, "extension_channel_configuration", -1), 1, "%u");
	gf_bs_del(bs);

	memset(&log, 0, sizeof(log));
	bs = gf_bs_new(sync_extensions, sizeof(sync_extensions), GF_BITSTREAM_READ);
	gf_bs_set_logger(bs, parser_log_capture, &log);
	gf_m4a_parse_config(bs, &cfg, GF_TRUE);
	assert_equal(parser_log_count(&log, "syncExtensionType", -1), 1, "%u");
	assert_equal(parser_log_count(&log, "syncExtensionTypePS", -1), 1, "%u");
	gf_bs_del(bs);
}

unittest(av1_operating_parameter_log_indices)
{
	const u8 data[] = { 0 };
	ParserLog log = {0};
	GF_BitStream *bs = gf_bs_new(data, sizeof(data), GF_BITSTREAM_READ);

	gf_bs_set_logger(bs, parser_log_capture, &log);
	operating_parameters_info(bs, 2, 2);
	assert_equal(parser_log_count(&log, "decoder_buffer_delay", 2), 1, "%u");
	assert_equal(parser_log_count(&log, "encoder_buffer_delay", 2), 1, "%u");
	assert_equal(parser_log_count(&log, "low_delay_mode_flag", 2), 1, "%u");
	gf_bs_del(bs);
}

unittest(avc_reference_list_log_names)
{
	const u8 data[] = { 0x92, 0x40 };
	ParserLog log = {0};
	GF_BitStream *bs = gf_bs_new(data, sizeof(data), GF_BITSTREAM_READ);

	gf_bs_set_logger(bs, parser_log_capture, &log);
	avc_ref_pic_list_modification(bs, 1, GF_FALSE);
	assert_equal(parser_log_count(&log, "modification_of_pic_nums_idc_l0", 0), 1, "%u");
	assert_equal(parser_log_count(&log, "modification_of_pic_nums_idc_l1", 0), 1, "%u");
	gf_bs_del(bs);
}

#endif
