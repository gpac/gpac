#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_COMPOSITOR)

#include "../mpeg4_form.c"

static void free_grouplist(void *data)
{
	gf_list_del(data);
}

unittest(form_empty_group_indices)
{
	u32 idx[1] = {0};
	FormStack st = {0};
	st.grouplist = gf_list_new();
	assert_not_null(st.grouplist);
	test_defer(free_grouplist, st.grouplist);

	/*both used to read idx[count-1]*/
	form_apply(&st, "SH", idx, 0);
	form_apply(&st, "SV", idx, 0);
	assert_equal(gf_list_count(st.grouplist), 0, "%u");
}

#else
unittest_disabled(form_empty_group_indices, "VRML compositor disabled")
#endif
