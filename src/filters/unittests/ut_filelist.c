#include "tests.h"

#ifndef GPAC_DISABLE_FLIST
#include "../filelist.c"

unittest(filelist_rational_ranges)
{
	GF_FileListCtx ctx = {0};
	filelist_parse_range("1/25", &ctx.start);
	filelist_parse_range("4/25", &ctx.stop);
	assert_true(ctx.start.num == 1 && ctx.start.den == 25);
	assert_false(filelist_range_done(&ctx, 2, 25));
	assert_true(filelist_range_done(&ctx, 3, 25));
	filelist_parse_range("0.04", &ctx.start);
	filelist_parse_range("4/25", &ctx.stop);
	assert_true(filelist_range_done(&ctx, 3, 25));
	filelist_parse_range("1/3", &ctx.start);
	filelist_parse_range("5/6", &ctx.stop);
	assert_false(filelist_range_done(&ctx, 499, 1000));
	assert_true(filelist_range_done(&ctx, 500, 1000));
	filelist_parse_range("-1.5", &ctx.start);
	assert_true(ctx.start.num == -15 && ctx.start.den == 10);
	filelist_parse_range("1e-1", &ctx.stop);
	assert_true(ctx.stop.num == 1 && ctx.stop.den == 10);
	filelist_parse_range("1/0", &ctx.stop);
	assert_true(ctx.stop.num == 0 && ctx.stop.den == 1);
	filelist_parse_range("1/3", &ctx.start);
	assert_false(filelist_range_done(&ctx, 500, 1000));
	assert_true(filelist_frac_ge(GF_UINT64_MAX-1, GF_UINT64_MAX, 1, 2));
	assert_false(filelist_frac_ge(1, 2, GF_UINT64_MAX-1, GF_UINT64_MAX));
}
#else
unittest_disabled(filelist_rational_ranges, "file list support disabled")
#endif
