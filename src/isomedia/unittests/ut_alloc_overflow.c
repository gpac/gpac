#include "tests.h"

/*
 * The ISOBMFF box readers allocate arrays whose element count comes from the
 * parsed file. GF_SAFE_ALLOC_N and GF_SAFE_REALLOC_N are the shared helpers
 * guaranteeing that count * sizeof(element) does not wrap size_t before the
 * allocation. These checks pin that guarantee: a wrapping count must yield a
 * NULL pointer (refusal) rather than a successfully allocated, undersized
 * buffer that the reader loop would then overflow.
 */

unittest(safe_alloc_n_rejects_wrapping_count)
{
	u64 *entries = NULL;
	/* (SIZE_MAX/8 + 2) * 8 wraps around to 8 on a 64-bit size_t. */
	const size_t wrapping_count = SIZE_MAX / sizeof(u64) + 2;

	GF_SAFE_ALLOC_N(entries, wrapping_count, u64);
	assert_true(entries == NULL);
}

unittest(safe_alloc_n_allocates_and_zeroes)
{
	u32 *entries = NULL;
	u32 i;

	GF_SAFE_ALLOC_N(entries, 64, u32);
	assert_not_null(entries);
	for (i = 0; i < 64; i++)
		assert_equal(entries[i], 0, "%u");
	/* the buffer is writable over the full count */
	for (i = 0; i < 64; i++)
		entries[i] = i;
	assert_equal(entries[63], 63, "%u");
	gf_free(entries);
}

unittest(safe_alloc_n_refuses_count_at_size_limit)
{
	u64 *entries = (u64 *) 1;
	/* SIZE_MAX/8 does not wrap, but no implementation can satisfy it:
	 * the request must be refused with NULL rather than truncated. */
	const size_t huge_count = SIZE_MAX / sizeof(u64);

	GF_SAFE_ALLOC_N(entries, huge_count, u64);
	assert_true(entries == NULL);
}

unittest(safe_realloc_n_rejects_wrapping_count)
{
	u64 *entries = NULL;
	u64 *resized = NULL;

	GF_SAFE_ALLOC_N(entries, 4, u64);
	assert_not_null(entries);
	entries[0] = 0x0123456789ABCDEF;

	/* (SIZE_MAX/8 + 2) * 8 wraps around to 8 on a 64-bit size_t. */
	GF_SAFE_REALLOC_N(resized, SIZE_MAX / sizeof(u64) + 2, u64);
	assert_true(resized == NULL);
	/* the original block is left untouched and still usable */
	assert_equal(entries[0], 0x0123456789ABCDEF, LLU);
	gf_free(entries);
}

unittest(safe_realloc_n_grows_preserving_content)
{
	u64 *entries = NULL;
	u32 i;

	GF_SAFE_ALLOC_N(entries, 4, u64);
	assert_not_null(entries);
	for (i = 0; i < 4; i++)
		entries[i] = 0x1000 + i;

	GF_SAFE_REALLOC_N(entries, 8, u64);
	assert_not_null(entries);
	for (i = 0; i < 4; i++)
		assert_equal(entries[i], 0x1000 + i, LLU);
	gf_free(entries);
}
