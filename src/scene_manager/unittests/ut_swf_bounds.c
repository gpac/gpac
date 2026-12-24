#include "tests.h"
#include <gpac/filters.h>

unittest(swf_compressed_eos_terminates)
{
	static const u8 data[] = {
		0x43,0x57,0x53,0x06,0x13,0x00,0x00,0x00,0x78,0x01,0x01,0x0b,0x00,0xf4,0xff,
		0x00,0x00,0x01,0x01,0x00,0x7f,0x72,0xff,0xff,0xff,0xff,0x0f,0x46,0x04,0xf0
	};
	GF_Err e = GF_OK;
	GF_FilterSession *fs;
	GF_Filter *source, *inspect;
	FILE *f = gf_fopen("ut-compressed-eos.swf", "wb");
	assert_not_null(f);
	if (!f) return;
	gf_fwrite(data, sizeof(data), f);
	gf_fclose(f);

	fs = gf_fs_new_defaults(0);
	assert_not_null(fs);
	if (!fs) return;
	source = gf_fs_load_source(fs, "ut-compressed-eos.swf", NULL, NULL, &e);
	inspect = e ? NULL : gf_fs_load_filter(fs, "inspect:log=null", &e);
	if (!e) e = gf_filter_set_source(inspect, source, NULL);
	if (!e) e = gf_fs_run(fs);
	assert_true((e == GF_OK) || (e == GF_EOS) || (e == GF_NON_COMPLIANT_BITSTREAM));
	gf_fs_del(fs);
	gf_file_delete("ut-compressed-eos.swf");
}
