#include "tests.h"
#include <gpac/internal/isomedia_dev.h>

#ifndef GPAC_DISABLE_ISOM

/* labl payload is only the 6 fixed bytes; the following bytes belong to a
   sibling box. The language string must not consume them: before the fix
   size was overstated by 4, strlen(language) == size, and
   size -= strlen(language) + 1 underflowed to 0xFFFFFFFF. */
unittest(labl_box_unterminated_language)
{
	static const u8 data[] = {
		0x00, 0x00, 0x00, 0x3e, 'm', 'e', 't', 'a',
		0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x32, 'g', 'r', 'p', 'l',
		0x00, 0x00, 0x00, 0x2a, 'p', 'r', 's', 'l',
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x0e, 'l', 'a', 'b', 'l',
		0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
		'A', 'B', 'C', 'D', 'X', 'Y', 'Z', 0x00
	};
	GF_BitStream *bs = gf_bs_new(data, sizeof(data), GF_BITSTREAM_READ);
	GF_Box *box = NULL;
	GF_Err e;

	assert_not_null(bs);
	e = gf_isom_box_parse(&box, bs);
	assert_true(e != GF_OK);
	if (box) gf_isom_box_del(box);
	gf_bs_del(bs);
}

unittest(labl_box_valid)
{
	static const u8 data[] = {
		0x00, 0x00, 0x00, 0x14, 'l', 'a', 'b', 'l',
		0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
		'e', 'n', 0x00, 'h', 'i', 0x00
	};
	GF_BitStream *bs = gf_bs_new(data, sizeof(data), GF_BITSTREAM_READ);
	GF_Box *box = NULL;
	GF_LabelBox *labl;
	GF_Err e;

	assert_not_null(bs);
	e = gf_isom_box_parse(&box, bs);
	assert_equal(e, GF_OK, "%d");
	assert_not_null(box);
	labl = (GF_LabelBox *) box;
	if (labl) {
		assert_equal(labl->label_id, 1, "%u");
		assert_not_null(labl->language);
		assert_not_null(labl->label);
		if (labl->language) assert_equal_str(labl->language, "en");
		if (labl->label) assert_equal_str(labl->label, "hi");
		gf_isom_box_del(box);
	}
	gf_bs_del(bs);
}

#endif /* GPAC_DISABLE_ISOM */
