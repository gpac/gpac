#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_COMPOSITOR)

#include "../mpeg4_form.c"

static void form_test_add_group(FormStack *st, ChildGroup *cg, s32 y, s32 height)
{
	FormGroup *fg = form_new_group(st);
	assert_not_null(fg);
	memset(cg, 0, sizeof(ChildGroup));
	cg->final.y = INT2FIX(y);
	cg->final.width = INT2FIX(10);
	cg->final.height = INT2FIX(height);
	gf_list_add(fg->children, cg);
	fg_compute_bounds(fg);
}

static void form_test_cleanup(void *data)
{
	FormStack *st = (FormStack *)data;
	form_reset(st);
	gf_list_del(st->grouplist);
	gf_free(st);
}

/*group 0 is the form itself (top at 50), groups 1, 2 and 3 have one child each*/
static FormStack *form_test_setup(ChildGroup *cg)
{
	FormGroup *fg;
	FormStack *st;
	GF_SAFEALLOC(st, FormStack);
	assert_not_null(st);
	st->grouplist = gf_list_new();
	test_defer(form_test_cleanup, st);

	st->clip = gf_rect_center(INT2FIX(100), INT2FIX(100));
	fg = form_new_group(st);
	assert_not_null(fg);
	fg->origin = fg->final = st->clip;
	form_test_add_group(st, &cg[0], 40, 10);
	form_test_add_group(st, &cg[1], 0, 4);
	form_test_add_group(st, &cg[2], -20, 20);
	return st;
}

unittest(form_sv_valid_groups)
{
	ChildGroup cg[3];
	u32 idx[3] = {1, 2, 3};

	form_apply(form_test_setup(cg), "SV", idx, 3);
	/*space is (40+20 - 20 - 4) / 2*/
	assert_true(cg[0].final.y == INT2FIX(40));
	assert_true(cg[1].final.y == INT2FIX(12));
	assert_true(cg[2].final.y == INT2FIX(-20));

	form_apply(form_test_setup(cg), "SV 5", idx, 3);
	assert_true(cg[0].final.y == INT2FIX(40));
	assert_true(cg[1].final.y == INT2FIX(25));
	assert_true(cg[2].final.y == INT2FIX(16));
}

unittest(form_sv_missing_group)
{
	ChildGroup cg[3];
	u32 idx[3] = {1, 99, 3};

	form_apply(form_test_setup(cg), "SV", idx, 3);
	assert_true(cg[0].final.y == INT2FIX(40));
	assert_true(cg[2].final.y == INT2FIX(-20));
}

unittest(form_sv_space_missing_group)
{
	ChildGroup cg[3];
	u32 idx[4] = {0, 1, 99, 3};

	form_apply(form_test_setup(cg), "SV 5", idx, 4);
	/*group 1 is placed below the top of the form, group 3 has no valid previous group*/
	assert_true(cg[0].final.y == INT2FIX(45));
	assert_true(cg[2].final.y == INT2FIX(-20));
}

#else
unittest_disabled(form_sv_valid_groups, "VRML compositor disabled")
unittest_disabled(form_sv_missing_group, "VRML compositor disabled")
unittest_disabled(form_sv_space_missing_group, "VRML compositor disabled")
#endif // !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_COMPOSITOR)
