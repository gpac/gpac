#include "tests.h"
#include <gpac/utf.h>

unittest(utf8_bom_skips_three_bytes)
{
	const u8 data[] = { 0xEF, 0xBB, 0xBF, '[', 'x', ']' };
	char *allocated = NULL, *result = NULL;
	u32 size = 0;

	assert_equal(gf_utf_get_string_from_bom(data, sizeof(data), &allocated, &result, &size), GF_OK, "%d");
	assert_true(result == (char *) data + 3);
	assert_equal(size, (u32) 3, "%u");
	assert_true(allocated == NULL);
}
