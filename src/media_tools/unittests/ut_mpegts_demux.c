#include "tests.h"
#include <string.h>
#include <gpac/mpegts.h>
#include <gpac/tools.h>

Bool gf_m2ts_get_split_section_length(GF_M2TS_SectionFilter *sec, const u8 *data, u32 ptr_field);
u32 gf_m2ts_get_pes_payload_size(const GF_M2TS_PESHeader *pesh, u32 data_size, u32 offset, u32 header_size);
void gf_m2ts_get_adaptation_field(GF_M2TS_Demuxer *ts, GF_M2TS_AdaptationField *paf, u8 *data, u32 size, u32 pid);

/* Tests for the AVS3 registration-descriptor handling in gf_m2ts_process_pmt:
   - a private-section ES (stream_type 0x05) carrying an AVSV descriptor must not
     dereference the NULL pes pointer nor copy the 10-byte descriptor unless the
     payload is complete (4-byte format ID + 10 bytes, i.e. len>=14)
   - a section ES must not keep a PES codec override (AVS3 video) as stream_type
   - a real PES (stream_type 0x1b) with AVSV keeps the AVS3 codec and gets the
     10-byte descriptor copied into pes->avs3_video_descriptor */

/* appends one 188-byte TS packet carrying a single section */
static u8 *add_packet(u8 *out, u16 pid, const u8 *section, u32 section_size)
{
	u8 *p = out;
	*p++ = 0x47;
	*p++ = 0x40 | ((pid >> 8) & 0x1f);
	*p++ = pid & 0xff;
	*p++ = 0x10; /* payload only */
	*p++ = 0x00; /* pointer field */
	memcpy(p, section, section_size);
	p += section_size;
	memset(p, 0xff, 188 - (u32) (p - out));
	return out + 188;
}

/* builds a TS with one PAT (program 1 -> PMT PID 0x0100) and one PMT declaring
   a single ES on PID 0x0200 with the given stream_type and a registration
   descriptor holding the 4CC plus payload_len extra bytes */
static u32 build_ts(u8 *out, u8 stream_type, u32 fourcc, u32 payload_len)
{
	u8 *ts_start = out;
	u8 section[128];
	u8 *p;
	u32 crc, desc_len = 4 + payload_len, n;

	/* PAT */
	p = section;
	*p++ = 0x00; /* table_id */
	*p++ = 0xb0; *p++ = 0x0d; /* section_length */
	*p++ = 0x00; *p++ = 0x01; /* transport_stream_id */
	*p++ = 0xc1; *p++ = 0x00; *p++ = 0x00; /* version, sec num, last sec num */
	*p++ = 0x00; *p++ = 0x01; /* program_number 1 */
	*p++ = 0xe1; *p++ = 0x00; /* PMT PID 0x0100 */
	crc = gf_crc_32(section, (u32) (p - section));
	*p++ = (crc >> 24) & 0xff; *p++ = (crc >> 16) & 0xff;
	*p++ = (crc >> 8) & 0xff; *p++ = crc & 0xff;
	out = add_packet(out, 0x0000, section, (u32) (p - section));

	/* PMT: 8-byte section header, then PCR PID, program_info_length, one ES */
	p = section;
	*p++ = 0x02; /* table_id */
	*p++ = 0xb0; *p++ = 0x00; /* section_length, filled below */
	*p++ = 0x00; *p++ = 0x01; /* program_number (table extension) */
	*p++ = 0xc1; *p++ = 0x00; *p++ = 0x00; /* version, sec num, last sec num */
	*p++ = 0xe2; *p++ = 0x00; /* PCR PID 0x0200 */
	*p++ = 0xf0; *p++ = 0x00; /* program_info_length = 0 */
	*p++ = stream_type;
	*p++ = 0xe0 | 0x02; *p++ = 0x00; /* ES PID 0x0200 */
	*p++ = (u8) (0xf0 | ((desc_len >> 8) & 0x0f)); *p++ = (u8) (desc_len & 0xff);
	*p++ = GF_M2TS_REGISTRATION_DESCRIPTOR;
	*p++ = (u8) (desc_len & 0xff);
	*p++ = (fourcc >> 24) & 0xff; *p++ = (fourcc >> 16) & 0xff;
	*p++ = (fourcc >> 8) & 0xff; *p++ = fourcc & 0xff;
	for (n = 0; n < payload_len; n++) *p++ = (u8) (0xA0 + n);
	{
		u32 sec_len = (u32) (p - section) + 1; /* after section_length field, CRC included */
		section[1] = (u8) (0xb0 | ((sec_len >> 8) & 0x0f));
		section[2] = (u8) (sec_len & 0xff);
	}
	crc = gf_crc_32(section, (u32) (p - section));
	*p++ = (crc >> 24) & 0xff; *p++ = (crc >> 16) & 0xff;
	*p++ = (crc >> 8) & 0xff; *p++ = crc & 0xff;
	out = add_packet(out, 0x0100, section, (u32) (p - section));

	return (u32) (out - ts_start);
}

/* runs one built TS and returns the ES declared by the PMT (streams[1], after
   the PMT section ES registered from the PAT) */
static GF_M2TS_ES *run_pmt(u8 *buf, u8 stream_type, u32 fourcc, u32 payload_len, GF_M2TS_Demuxer **out_ts)
{
	GF_M2TS_Demuxer *ts = gf_m2ts_demux_new();
	GF_M2TS_Program *prog;
	u32 size = build_ts(buf, stream_type, fourcc, payload_len);
	assert_not_null(ts);
	gf_m2ts_process_data(ts, buf, size);
	assert_equal(gf_list_count(ts->programs), (u32) 1, "%u");
	prog = (GF_M2TS_Program *) gf_list_get(ts->programs, 0);
	assert_equal(gf_list_count(prog->streams), (u32) 2, "%u");
	*out_ts = ts;
	return (GF_M2TS_ES *) gf_list_get(prog->streams, 1);
}

unittest(m2ts_split_section_header_bounds)
{
	GF_M2TS_SectionFilter sec = {0};
	const u8 data_after_one[] = { 0, 0xB0, 0x0D };
	const u8 data_after_two[] = { 0, 0x0D };
	char section[2] = { 0, 0xB0 };
	sec.section = section;

	sec.received = 1;
	assert_false(gf_m2ts_get_split_section_length(&sec, data_after_one, 1));
	assert_equal(sec.length, (u32) 0, "%u");
	assert_true(gf_m2ts_get_split_section_length(&sec, data_after_one, 2));
	assert_equal(sec.length, (u32) 16, "%u");

	sec.length = 0;
	sec.received = 2;
	assert_false(gf_m2ts_get_split_section_length(&sec, data_after_two, 0));
	assert_true(gf_m2ts_get_split_section_length(&sec, data_after_two, 1));
	assert_equal(sec.length, (u32) 16, "%u");
}

unittest(m2ts_adaptation_descriptor_header_bounds)
{
	u8 adaptation[] = { 0x01, 2, 0, 0x99 };
	GF_M2TS_AdaptationField field;
	GF_M2TS_Demuxer *ts = gf_m2ts_demux_new();
	assert_not_null(ts);
	if (!ts) return;
	memset(&field, 0, sizeof(field));
	gf_m2ts_get_adaptation_field(ts, &field, adaptation, sizeof(adaptation), 16);
	gf_m2ts_demux_del(ts);
}

unittest(m2ts_pes_payload_uses_declared_size)
{
	GF_M2TS_PESHeader pesh = {0};
	pesh.pck_len = 21;
	pesh.hdr_data_len = 5;
	assert_equal(gf_m2ts_get_pes_payload_size(&pesh, 175, 14, 14), (u32) 13, "%u");
	pesh.pck_len = 0;
	assert_equal(gf_m2ts_get_pes_payload_size(&pesh, 175, 14, 14), (u32) 161, "%u");
}

/* section ES + full AVSV payload: no NULL-pes write, codec override reverted */
unittest(m2ts_avsv_pmt_section_reverted)
{
	u8 buf[376];
	GF_M2TS_Demuxer *ts = NULL;
	GF_M2TS_ES *es = run_pmt(buf, 0x05, GF_4CC('A','V','S','V'), 10, &ts);
	assert_equal(es->pid, (u32) 0x200, "%u");
	assert_true(es->flags & GF_M2TS_ES_IS_SECTION);
	assert_equal(es->stream_type, (u32) 0x05, "%u");
	gf_m2ts_demux_del(ts);
}

/* section ES + short AVSV payload (len 10 < 14): no over-read, still reverted */
unittest(m2ts_avsv_pmt_section_short_desc)
{
	u8 buf[376];
	GF_M2TS_Demuxer *ts = NULL;
	GF_M2TS_ES *es = run_pmt(buf, 0x05, GF_4CC('A','V','S','V'), 6, &ts);
	assert_equal(es->pid, (u32) 0x200, "%u");
	assert_true(es->flags & GF_M2TS_ES_IS_SECTION);
	assert_equal(es->stream_type, (u32) 0x05, "%u");
	gf_m2ts_demux_del(ts);
}

/* control: AVSV on a PES (H.264) keeps the AVS3 codec and copies the descriptor */
unittest(m2ts_avsv_pmt_pes_keeps_avs3)
{
	u8 buf[376];
	u8 expected[10];
	GF_M2TS_Demuxer *ts = NULL;
	GF_M2TS_ES *es = run_pmt(buf, 0x1b, GF_4CC('A','V','S','V'), 10, &ts);
	u32 n;
	for (n = 0; n < 10; n++) expected[n] = (u8) (0xA0 + n);
	assert_equal(es->pid, (u32) 0x200, "%u");
	assert_true(es->flags & GF_M2TS_ES_IS_PES);
	assert_equal(es->stream_type, (u32) GF_M2TS_VIDEO_AVS3, "%u");
	assert_equal_mem(((GF_M2TS_PES *) es)->avs3_video_descriptor, expected, 10);
	gf_m2ts_demux_del(ts);
}
