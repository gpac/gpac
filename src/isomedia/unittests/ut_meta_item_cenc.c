#include "tests.h"
#include <gpac/isomedia.h>

unittest(meta_item_without_properties_is_not_protected)
{
#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE)
	u32 item_id = 0, skip = 0, crypt = 0, key_info_size = 0;
	const u8 *key_info = NULL;
	Bool is_protected = GF_TRUE;
	GF_Err e;
	//edit mode uses a temporary backing file, delete without writing output
	GF_ISOFile *file = gf_isom_open("meta-item-cenc.mp4", GF_ISOM_WRITE_EDIT, NULL);
	assert_not_null(file);

	e = gf_isom_set_meta_type(file, GF_TRUE, 0, GF_4CC('t', 'e', 's', 't'));
	assert_equal(e, GF_OK, "%d");
	e = gf_isom_add_meta_item_memory(file, GF_TRUE, 0, "item", &item_id, GF_4CC('t', 'e', 's', 't'), NULL, NULL, NULL, "data", 4, NULL);
	assert_equal(e, GF_OK, "%d");
	e = gf_isom_extract_meta_item_get_cenc_info(file, GF_TRUE, 0, item_id, &is_protected, &skip, &crypt, &key_info, &key_info_size, NULL, NULL, NULL, NULL);
	assert_equal(e, GF_OK, "%d");
	assert_true(!is_protected);
	assert_true(key_info == NULL);

	gf_isom_delete(file);
#else
	test_skip("ISO media writing disabled");
#endif
}
