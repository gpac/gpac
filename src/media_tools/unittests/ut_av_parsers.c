#include "tests.h"

#if !defined(GPAC_DISABLE_AV_PARSERS)

#include <gpac/bitstream.h>
#include <gpac/internal/media_dev.h>
#include <gpac/avparse.h>
#include <gpac/mpeg4_odf.h>

unittest(avc_pps_weighted_bipred_idc)
{
	AVCState *avc;
	s32 pps_id;
	//minimal AVC PPS NAL, byte-aligned:
	//- byte 0 (0x68): NAL header (nal_ref_idc=3, nal_unit_type=8/PPS)
	//- byte 1 (0xCE) + byte 2 (0x78): PPS RBSP with all ue(v)/se(v) fields set
	//  to 0 except weighted_bipred_idc, encoded as 1 (binary "01")
	u8 pps_nal[] = { 0x68, 0xCE, 0x78 };
	GF_BitStream *bs;

	GF_SAFEALLOC(avc, AVCState)
	//fake a registered SPS so the PPS sps_id lookup doesn't reject the PPS
	avc->sps[0].state = 1;

	bs = gf_bs_new(pps_nal, sizeof(pps_nal), GF_BITSTREAM_READ);
	pps_id = gf_avc_read_pps_bs(bs, avc);
	gf_bs_del(bs);

	assert_true(pps_id == 0);
	assert_equal(avc->pps[0].weighted_bipred_idc, 1, "%u");

	gf_free(avc);
}

#ifndef GPAC_DISABLE_AV_PARSERS
static void av1_annexb_test_leb128(GF_BitStream *bs, u32 value)
{
	do {
		u8 byte = value & 127;
		value >>= 7;
		gf_bs_write_u8(bs, byte | (value ? 128 : 0));
	} while (value);
}
#endif

unittest(av1_annexb_partial_temporal_unit)
{
#ifndef GPAC_DISABLE_AV_PARSERS
	//128x64 reduced still-picture headers, with synthetic tile payloads
	const u8 sequence[] = { 0x0a, 0x06, 0x18, 0x19, 0x7f, 0xfe, 0xd8, 0x04 };
	const u8 header[] = { 0x13, 0xc0, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00 };
	const u32 tile_size = 64;
	const u32 obu_size = 2 + sizeof(header) + tile_size;
	u32 i, j, size, payload_size;
	u8 *data, *payload;
	GF_BitStream *bs, *tu = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	GF_BitStream *out = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	AV1State *state, *snapshot;
	GF_SAFEALLOC(state, AV1State);
	GF_SAFEALLOC(snapshot, AV1State);
	gf_av1_init_state(state);
	state->config = gf_odf_av1_cfg_new();
	state->mem_mode = GF_TRUE;
	state->bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	*snapshot = *state;

	//Use 3 frames to ensure some complete frames precede a truncated frame
	for (i=0; i<3; i++) {
		u32 frame_size = 1 + obu_size;
		if (!i) frame_size += 3 + 1 + sizeof(sequence);
		av1_annexb_test_leb128(tu, frame_size);
		if (!i) {
			gf_bs_write_u8(tu, 2);
			gf_bs_write_u8(tu, 0x12); //temporal delimiter
			gf_bs_write_u8(tu, 0);
			gf_bs_write_u8(tu, sizeof(sequence));
			gf_bs_write_data(tu, sequence, sizeof(sequence));
		}
		gf_bs_write_u8(tu, obu_size);
		gf_bs_write_u8(tu, 0x32); //OBU_FRAME
		gf_bs_write_u8(tu, sizeof(header) + tile_size);
		gf_bs_write_data(tu, header, sizeof(header));
		for (j=0; j<tile_size; j++) gf_bs_write_u8(tu, i+j);
	}
	gf_bs_get_content(tu, &payload, &payload_size);
	av1_annexb_test_leb128(out, payload_size);
	gf_bs_write_data(out, payload, payload_size);
	gf_bs_get_content(out, &data, &size);
	gf_free(payload);
	gf_bs_del(tu);
	gf_bs_del(out);

	//try several truncation points:
	bs = gf_bs_new(data, size, GF_BITSTREAM_READ);
	for (i=size-1; i>0; i--) {
		GF_Err e;
		gf_bs_reassign_buffer(bs, data, i);
		e = aom_av1_parse_temporal_unit_from_annexb(bs, state);
		assert_equal(e, GF_BUFFER_TOO_SMALL, "%d");
		assert_equal_mem(state, snapshot, sizeof(*state));
		assert_equal(state->config->chroma_subsampling_x, 0, "%u");
		assert_equal(gf_bs_get_position(state->bs), (u64) 0, LLU);
		if (e != GF_BUFFER_TOO_SMALL || memcmp(state, snapshot, sizeof(*state))) break;
	}
	gf_bs_reassign_buffer(bs, data, size);
	//reset any state left by the old parser so the complete-input control also
	//runs when demonstrating the regression against the unpatched build
	gf_av1_reset_state(state, GF_FALSE);
	assert_equal(aom_av1_parse_temporal_unit_from_annexb(bs, state), GF_OK, "%d");
	assert_equal(gf_bs_get_position(bs), (u64) size, LLU);
	assert_equal(state->width, 128, "%u");
	assert_equal(state->height, 64, "%u");
	assert_equal(state->frame_state.nb_tiles_in_obu, 1, "%u");
	assert_equal(state->frame_state.tiles[0].size, tile_size, "%u");
	assert_equal(state->RefUpscaledWidth[0], 128, "%u");
	assert_equal(state->RefFrameHeight[0], 64, "%u");
	assert_greater(gf_bs_get_position(state->bs), (u64) 0, LLU);

	gf_av1_reset_state(state, GF_TRUE);
	gf_odf_av1_cfg_del(state->config);
	gf_bs_del(bs);
	gf_free(data);
	gf_free(snapshot);
	gf_free(state);
#endif
}

static void write_truncated_avc_pps_slice_groups(u8 **out, u32 *out_size)
{
	GF_BitStream *bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	u32 sz;
	gf_bs_write_u8(bs, 0x68);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_ue(bs, 0xFFFF);
	gf_bs_write_ue(bs, 0);
	gf_bs_align(bs);
	sz = (u32) ((gf_bs_get_position(bs) + 7) / 8);
	gf_bs_get_content(bs, out, out_size);
	gf_bs_del(bs);
	*out = gf_realloc(*out, sz);
	*out_size = sz;
}

unittest(avc_pps_truncated_slice_groups)
{
	AVCState *avc;
	s32 pps_id;
	u8 *nal;
	u32 nal_size;
	GF_BitStream *bs;

	write_truncated_avc_pps_slice_groups(&nal, &nal_size);
	GF_SAFEALLOC(avc, AVCState)
	avc->sps[0].state = 1;

	bs = gf_bs_new(nal, nal_size, GF_BITSTREAM_READ);
	pps_id = gf_avc_read_pps_bs(bs, avc);
	gf_bs_del(bs);

	assert_equal(pps_id, -1, "%d");

	gf_free(avc);
	gf_free(nal);
}

static void write_truncated_hevc_sps_long_term_refs(u8 **out, u32 *out_size)
{
	GF_BitStream *bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);

	gf_bs_write_u16(bs, 0x4201);

	gf_bs_write_int(bs, 0, 4);
	gf_bs_write_int(bs, 0, 3);
	gf_bs_write_int(bs, 1, 1);

	gf_bs_write_int(bs, 0, 2);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 1, 5);
	gf_bs_write_int(bs, 0x60000000, 32);
	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_long_int(bs, 0, 44);
	gf_bs_write_int(bs, 120, 8);

	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 1);
	gf_bs_write_ue(bs, 16);
	gf_bs_write_ue(bs, 16);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);

	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);

	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);

	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);

	gf_bs_write_ue(bs, 0);

	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_ue(bs, 0xFFFFF);

	gf_bs_align(bs);
	{
		u32 sz = (u32) ((gf_bs_get_position(bs) + 7) / 8);
		gf_bs_get_content(bs, out, out_size);
		gf_bs_del(bs);
		*out = gf_realloc(*out, sz);
		*out_size = sz;
	}
}

unittest(hevc_sps_truncated_long_term_ref_pics)
{
	HEVCState *hevc;
	s32 sps_id;
	u8 *nal;
	u32 nal_size;

	write_truncated_hevc_sps_long_term_refs(&nal, &nal_size);
	GF_SAFEALLOC(hevc, HEVCState)

	sps_id = gf_hevc_read_sps(nal, nal_size, hevc);

	assert_equal(sps_id, -1, "%d");

	gf_free(hevc);
	gf_free(nal);
}

static void write_truncated_hevc_pps_chroma_qp_list(u8 **out, u32 *out_size)
{
	GF_BitStream *bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);

	gf_bs_write_int(bs, 0x44, 8);
	gf_bs_write_int(bs, 0x01, 8);

	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 3);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_se(bs, 0);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_se(bs, 0);
	gf_bs_write_se(bs, 0);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_int(bs, 0, 1);

	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 4);

	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0xFFFF);

	gf_bs_align(bs);
	{
		u32 sz = (u32) ((gf_bs_get_position(bs) + 7) / 8);
		gf_bs_get_content(bs, out, out_size);
		gf_bs_del(bs);
		*out = gf_realloc(*out, sz);
		*out_size = sz;
	}
}

unittest(hevc_pps_truncated_chroma_qp_list)
{
	HEVCState *hevc;
	s32 pps_id;
	u8 *nal;
	u32 nal_size;

	write_truncated_hevc_pps_chroma_qp_list(&nal, &nal_size);
	GF_SAFEALLOC(hevc, HEVCState)

	pps_id = gf_hevc_read_pps(nal, nal_size, hevc);

	assert_equal(pps_id, -1, "%d");

	gf_free(hevc);
	gf_free(nal);
}

static void write_truncated_vvc_pps_slices(u8 **out, u32 *out_size)
{
	GF_BitStream *bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);

	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 6);
	gf_bs_write_int(bs, 16, 5);
	gf_bs_write_int(bs, 1, 3);

	gf_bs_write_int(bs, 0, 6);
	gf_bs_write_int(bs, 0, 4);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_ue(bs, 64);
	gf_bs_write_ue(bs, 32);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 2);
	gf_bs_write_ue(bs, 1);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_ue(bs, 0);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_ue(bs, 0x3FFFFFFF);

	gf_bs_align(bs);
	{
		u32 sz = (u32) ((gf_bs_get_position(bs) + 7) / 8);
		gf_bs_get_content(bs, out, out_size);
		gf_bs_del(bs);
		*out = gf_realloc(*out, sz);
		*out_size = sz;
	}
}

unittest(vvc_pps_truncated_slices_in_pic)
{
	VVCState *vvc;
	s32 ret;
	u8 *nal, nal_unit_type, temporal_id, layer_id;
	u32 nal_size;
	GF_BitStream *bs;

	write_truncated_vvc_pps_slices(&nal, &nal_size);
	GF_SAFEALLOC(vvc, VVCState)

	bs = gf_bs_new(nal, nal_size, GF_BITSTREAM_READ);
	ret = gf_vvc_parse_nalu_bs(bs, vvc, &nal_unit_type, &temporal_id, &layer_id);
	gf_bs_del(bs);

	assert_equal(ret, -1, "%d");

	gf_free(vvc);
	gf_free(nal);
}

static u8 *write_truncated_ac4_substream_group(u32 *out_size)
{
	GF_BitStream *bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	u8 *buf = NULL;
	u32 size = 0;
	u32 i;

	gf_bs_write_u16(bs, 0xAC40);
	gf_bs_write_int(bs, 0x0040, 16);

	gf_bs_write_int(bs, 2, 2);
	gf_bs_write_int(bs, 0, 10);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 4);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);

	gf_bs_write_int(bs, 1, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 3);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 2);
	gf_bs_write_int(bs, 0, 3);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 2);
	gf_bs_write_int(bs, 0, 2);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 3);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 2);

	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 3, 2);
	for (i = 0; i < 10; i++) {
		gf_bs_write_int(bs, 3, 2);
		gf_bs_write_int(bs, 1, 1);
	}
	gf_bs_write_int(bs, 0, 2);
	gf_bs_write_int(bs, 0, 1);
	gf_bs_write_int(bs, 1, 1);

	gf_bs_align(bs);
	{
		u32 sz = (u32) ((gf_bs_get_position(bs) + 7) / 8);
		gf_bs_get_content(bs, &buf, &size);
		gf_bs_del(bs);
		buf = gf_realloc(buf, sz);
		size = sz;
	}
	*out_size = size;
	return buf;
}

unittest(ac4_truncated_substream_group)
{
	GF_AC4Config cfg;
	Bool ret;
	u8 *frame;
	u32 frame_size;
	GF_BitStream *bs;

	frame = write_truncated_ac4_substream_group(&frame_size);
	memset(&cfg, 0, sizeof(cfg));

	bs = gf_bs_new(frame, frame_size, GF_BITSTREAM_READ);
	ret = gf_ac4_parser_bs(bs, &cfg, GF_TRUE, GF_FALSE);
	gf_bs_del(bs);

	assert_true(!ret);

	gf_odf_ac4_cfg_clean_list(&cfg);
	gf_free(frame);
}

unittest(av1_spatial_operating_point)
{
	//sequence header with operating_point_idc[0] = 0x100
	static const u8 obu[] = { 0x0a, 0x0a, 0x00, 0x01, 0x00, 0x03, 0x37, 0xff, 0xe0, 0x0c, 0x00, 0x40 };
	ObuType obu_type;
	u64 obu_size;
	u32 hdr_size;
	GF_BitStream *bs = gf_bs_new(obu, sizeof(obu), GF_BITSTREAM_READ);
	AV1State *state;

	GF_SAFEALLOC(state, AV1State)
	gf_av1_init_state(state);
	state->config = gf_odf_av1_cfg_new();
	gf_av1_parse_obu(bs, &obu_type, &obu_size, &hdr_size, state);
	assert_equal((u32) state->operating_point_idc[0], 0x100, "%u");

	gf_av1_reset_state(state, GF_TRUE);
	gf_odf_av1_cfg_del(state->config);
	gf_bs_del(bs);
	gf_free(state);
}

unittest(vvc_pps_invalid_subpic_id_size)
{
	u8 *nal, nal_unit_type, temporal_id, layer_id;
	u32 i, nal_size;
	s32 ret;
	VVCState *vvc;
	GF_BitStream *bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	gf_bs_write_u16(bs, 0x0081);
	gf_bs_write_int(bs, 0, 11); //pps_id=0, sps_id=0, mixed_nal_types=0
	gf_bs_write_int(bs, 9, 7); //width=8
	gf_bs_write_int(bs, 9, 7); //height=8
	gf_bs_write_int(bs, 0, 3); //no windows, output_flag_present_flag=0
	gf_bs_write_int(bs, 3, 2); //no_pic_partition_flag=1, subpic_id_mapping_present_flag=1
	gf_bs_write_int(bs, 17, 9); //pps_subpic_id_len_minus1=16, max is 15
	for (i=0; i<256; i++) gf_bs_write_int(bs, 1, 1); //flags set, exp-golomb values of 0
	gf_bs_align(bs);
	gf_bs_get_content(bs, &nal, &nal_size);
	gf_bs_del(bs);

	GF_SAFEALLOC(vvc, VVCState)
	vvc->sps[0].state = 1;
	ret = gf_vvc_parse_nalu(nal, nal_size, vvc, &nal_unit_type, &temporal_id, &layer_id);
	gf_free(vvc);
	gf_free(nal);
	assert_equal(ret, -1, "%d");
}

unittest(hevc_pps_invalid_default_active_refs)
{
	u8 *nal;
	u32 nal_size;
	s32 ret;
	HEVCState *hevc;
	GF_BitStream *bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	gf_bs_write_u16(bs, 0x4401);
	gf_bs_write_int(bs, 3, 2); //pps_id=0, sps_id=0
	gf_bs_write_int(bs, 0, 7); //flags and num_extra_slice_header_bits
	gf_bs_write_int(bs, 16, 9); //num_ref_idx_l0_default_active_minus1=15
	gf_bs_write_int(bs, 1, 1); //num_ref_idx_l1_default_active_minus1=0
	gf_bs_write_int(bs, 1, 1); //init_qp_minus26=0
	gf_bs_write_int(bs, 0, 3); //flags
	gf_bs_write_int(bs, 3, 2); //cb and cr offsets
	gf_bs_write_int(bs, 0, 10); //flags
	gf_bs_write_int(bs, 1, 1); //log2_parallel_merge_level_minus2=0
	gf_bs_write_int(bs, 0, 2); //flags
	gf_bs_write_int(bs, 0x80, 8);
	gf_bs_align(bs);
	gf_bs_write_u32(bs, 0);
	gf_bs_get_content(bs, &nal, &nal_size);
	gf_bs_del(bs);

	GF_SAFEALLOC(hevc, HEVCState)
	hevc->sps[0].state = 1;
	ret = gf_hevc_read_pps(nal, nal_size, hevc);
	assert_equal(ret, -1, "%d");
	gf_free(hevc);
	gf_free(nal);
}

#else
unittest_disabled(avc_pps_weighted_bipred_idc, "AV parsers disabled")
unittest_disabled(av1_annexb_partial_temporal_unit, "AV parsers disabled")
unittest_disabled(avc_pps_truncated_slice_groups, "AV parsers disabled")
unittest_disabled(hevc_sps_truncated_long_term_ref_pics, "AV parsers disabled")
unittest_disabled(hevc_pps_truncated_chroma_qp_list, "AV parsers disabled")
unittest_disabled(vvc_pps_truncated_slices_in_pic, "AV parsers disabled")
unittest_disabled(ac4_truncated_substream_group, "AV parsers disabled")
unittest_disabled(av1_spatial_operating_point, "AV parsers disabled")
unittest_disabled(vvc_pps_invalid_subpic_id_size, "AV parsers disabled")
unittest_disabled(hevc_pps_invalid_default_active_refs, "AV parsers disabled")
#endif // !defined(GPAC_DISABLE_AV_PARSERS)
