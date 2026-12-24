#include "tests.h"
#include <gpac/filters.h>

static void qcp_test_file(const char *path, u16 packet_size)
{
	u8 data[195] = {0};
	FILE *f;
	memcpy(data, "RIFF", 4);
	data[4] = 0xbf;
	memcpy(data+8, "QLCMfmt ", 8);
	data[16] = 0x96;
	{
		const u8 guid[] = {0x41,0x6d,0x7f,0x5e,0x15,0xb1,0xd0,0x11,0xba,0x91,0x00,0x80,0x5f,0xb4,0xb9,0x7e};
		memcpy(data+22, guid, sizeof(guid));
	}
	data[38] = 1;
	memcpy(data+40, "name", 4);
	data[120] = 0x40; data[121] = 0x1f;
	data[122] = packet_size & 0xff; data[123] = packet_size >> 8;
	data[124] = 0xa0;
	data[126] = 0x40; data[127] = 0x1f;
	data[128] = 0x10;
	memcpy(data+170, "vrat", 4);
	data[174] = 8;
	memcpy(data+186, "data", 4);
	data[190] = 1;
	data[194] = 0x58;
	f = gf_fopen(path, "wb");
	if (!f) return;
	gf_fwrite(data, sizeof(data), f);
	gf_fclose(f);
}

static GF_Err qcp_test_run(const char *path)
{
	GF_Err e = GF_OK;
	GF_FilterSession *fs = gf_fs_new_defaults(0);
	GF_Filter *source, *inspect;
	if (!fs) return GF_OUT_OF_MEM;
	source = gf_fs_load_source(fs, path, NULL, NULL, &e);
	inspect = e ? NULL : gf_fs_load_filter(fs, "inspect:log=null", &e);
	if (!e) e = gf_filter_set_source(inspect, source, NULL);
	if (!e) {
		e = gf_fs_run(fs);
		if (e == GF_EOS) e = GF_OK;
	}
	if (!e) e = gf_fs_get_last_connect_error(fs);
	if (!e) e = gf_fs_get_last_process_error(fs);
	gf_fs_del(fs);
	return e;
}

unittest(qcp_truncated_data_chunk_terminates)
{
	qcp_test_file("ut-qcp-truncated.qcp", 2);
	assert_equal(qcp_test_run("ut-qcp-truncated.qcp"), GF_OK, "%d");
	gf_file_delete("ut-qcp-truncated.qcp");
}

unittest(qcp_rejects_zero_packet_size)
{
	GF_Err e;
	qcp_test_file("ut-qcp-zero.qcp", 0);
	e = qcp_test_run("ut-qcp-zero.qcp");
	assert_true((e == GF_NON_COMPLIANT_BITSTREAM) || (e == GF_FILTER_NOT_FOUND));
	gf_file_delete("ut-qcp-zero.qcp");
}
