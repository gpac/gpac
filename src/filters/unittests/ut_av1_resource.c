#include "tests.h"
#include <gpac/filters.h>

unittest(av1_zero_obus_make_progress)
{
	u8 block[1024] = {0};
	u32 remaining = 50001;
	GF_Err e = GF_OK;
	GF_FilterSession *fs;
	GF_Filter *source, *inspect;
	FILE *f = gf_fopen("ut-zero-obus.av1", "wb");
	assert_not_null(f);
	if (!f) return;
	while (remaining) {
		u32 size = MIN(remaining, (u32) sizeof(block));
		gf_fwrite(block, size, f);
		remaining -= size;
	}
	gf_fclose(f);

	fs = gf_fs_new_defaults(0);
	assert_not_null(fs);
	if (!fs) return;
	source = gf_fs_load_source(fs, "ut-zero-obus.av1", NULL, NULL, &e);
	inspect = e ? NULL : gf_fs_load_filter(fs, "inspect:log=null", &e);
	if (!e) e = gf_filter_set_source(inspect, source, NULL);
	if (!e) e = gf_fs_run(fs);
	assert_true((e == GF_OK) || (e == GF_EOS) || (e == GF_NON_COMPLIANT_BITSTREAM));
	gf_fs_del(fs);
	gf_file_delete("ut-zero-obus.av1");
}
