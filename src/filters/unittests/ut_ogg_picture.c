#include "tests.h"
#include <gpac/tools.h>

Bool gf_ogg_parse_picture_header(const u8 *data, u32 data_size, u32 *picture_type, u32 *picture_offset, u32 *picture_size);

unittest(ogg_picture_size_bounds)
{
	u8 picture[32] = {0};
	u32 type, offset, size;
	picture[3] = 3;
	picture[28] = 0xff;
	picture[29] = 0xff;
	picture[30] = 0xff;
	picture[31] = 0xff;
	assert_false(gf_ogg_parse_picture_header(picture, sizeof(picture), &type, &offset, &size));

	picture[28] = picture[29] = picture[30] = picture[31] = 0;
	assert_true(gf_ogg_parse_picture_header(picture, sizeof(picture), &type, &offset, &size));
	assert_equal(type, (u32) 3, "%u");
	assert_equal(offset, (u32) 32, "%u");
	assert_equal(size, (u32) 0, "%u");
}
