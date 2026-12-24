#include "tests.h"
#include <gpac/tools.h>

Bool gf_isom_sample_range_is_available(u64 offset, u32 data_size, u64 file_size, u64 *missing);

unittest(isom_sample_range_checked_before_allocation)
{
	u64 missing = 0;
	assert_true(gf_isom_sample_range_is_available(10, 20, 30, &missing));
	assert_false(gf_isom_sample_range_is_available(10, 21, 30, &missing));
	assert_equal(missing, (u64) 1, LLU);
	assert_false(gf_isom_sample_range_is_available(GF_UINT64_MAX-1, 4, GF_UINT64_MAX, &missing));
}
