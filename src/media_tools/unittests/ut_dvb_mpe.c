#include "tests.h"
#include <string.h>
#include <gpac/mpegts.h>

#ifdef GPAC_ENABLE_MPE

void gf_m2ts_process_int(GF_M2TS_Demuxer *ts, GF_M2TS_SECTION_ES *ip_table, u8 *data, u32 data_size, u32 table_id);

/* INT section (table id 0x4C) whose first stream descriptor loop declares a
   time_slice_fec descriptor of length 255 although the section ends right
   after its first payload byte. Parsing this must not read past the section. */
static const u8 int_oob_time_slice_fec[] = {
	0x4c, 0xb0, 0x14, 0x00, 0x01, 0xc1, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,
	0x77, 0xff, 0x00, 0x35, 0xd8, 0xb8, 0x15
};

/* Well-formed INT section: empty platform descriptor loop, one operational
   descriptor loop with a time_slice_fec (len 3) and a stream location (len 9)
   descriptor, one target loop with a single 5-byte IPv4 target descriptor. */
static const u8 int_valid[] = {
	0x4c, 0xb0, 0x2a, 0x00, 0x01, 0xc1, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
	0x77, 0x03, 0x20, 0x40, 0x00, 0x13, 0x09, 0x00,
	0x01, 0x00, 0x01, 0x00, 0x01, 0x00, 0x01, 0x01,
	0x00, 0x07, 0x0f, 0x05, 0xc0, 0xa8, 0x01, 0x01,
	0x18, 0xd1, 0x31, 0xb4, 0x85
};

unittest(dvb_int_stream_loop_oob)
{
	GF_M2TS_Demuxer *ts = gf_m2ts_demux_new();
	u8 buf[sizeof(int_oob_time_slice_fec)];
	u32 old_level = gf_log_get_tool_level(GF_LOG_CONTAINER);
	memcpy(buf, int_oob_time_slice_fec, sizeof(buf));
	gf_log_set_tool_level(GF_LOG_CONTAINER, GF_LOG_QUIET);

	/* the truncated descriptor must be rejected before parsing: nothing may
	   be read past the end of the section (asan crashes here on the bug) */
	gf_m2ts_process_int(ts, NULL, buf, sizeof(buf), 0x4C);

	gf_log_set_tool_level(GF_LOG_CONTAINER, old_level);
	gf_m2ts_demux_del(ts);
}

unittest(dvb_int_valid_parses)
{
	GF_M2TS_Demuxer *ts = gf_m2ts_demux_new();
	u8 buf[sizeof(int_valid)];
	memcpy(buf, int_valid, sizeof(buf));

	/* a well-formed INT section passes validation and parses without error */
	gf_m2ts_process_int(ts, NULL, buf, sizeof(buf), 0x4C);

	gf_m2ts_demux_del(ts);
}

#endif /* GPAC_ENABLE_MPE */
