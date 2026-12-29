#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_LOADER_XMT)

#include <gpac/scene_manager.h>
#include <gpac/nodes_mpeg4.h>

typedef struct
{
	GF_SceneLoader load;
	GF_SceneGraph *sg;
} XMTFixture;

static void xmt_fixture_del(void *data)
{
	XMTFixture *f = data;
	gf_sm_load_done(&f->load);
	if (f->load.ctx) gf_sm_del(f->load.ctx);
	gf_sg_del(f->sg);
	gf_free(f);
}

unittest(loader_xmt_xreplace_dynamic_index)
{
	const char *xmt = "<XMT-A><Header/><Body>"
		"<par begin=\"0\"><Replace><Scene><OrderedGroup><children>"
		"<ScalarInterpolator DEF=\"INTERP\" key=\"0 0.5 1\"/>"
		"<Switch DEF=\"INDEX\" whichChoice=\"1\"/>"
		"</children></OrderedGroup></Scene></Replace></par>"
		"<par begin=\"1\"><Replace atNode=\"INTERP\" atField=\"key\" atIndexNode=\"INDEX\" atIndexField=\"whichChoice\" value=\"7\"/></par>"
		"</Body></XMT-A>";
	GF_StreamContext *sc;
	GF_AUContext *au;
	GF_Command *com;
	GF_CommandField *inf;
	XMTFixture *f;

	GF_SAFEALLOC(f, XMTFixture);
	f->sg = gf_sg_new();
	f->load.ctx = gf_sm_new(f->sg);
	f->load.type = GF_SM_LOAD_XMTA;
	f->load.flags = GF_SM_LOAD_FOR_PLAYBACK;
	test_defer(xmt_fixture_del, f);
	assert_equal(gf_sm_load_init(&f->load), GF_OK, "%d");
	assert_equal(gf_sm_load_string(&f->load, xmt, 0, GF_FALSE), GF_OK, "%d");

	sc = gf_list_get(f->load.ctx->streams, 0);
	assert_not_null(sc);
	au = gf_list_last(sc->AUs);
	assert_not_null(au);
	com = gf_list_get(au->commands, 0);
	assert_not_null(com);
	assert_equal(com->tag, GF_SG_XREPLACE, "%u");
	/*the value is one item of the MFFloat*/
	inf = gf_list_get(com->command_fields, 0);
	assert_equal(inf->fieldType, GF_SG_VRML_SFFLOAT, "%u");
	assert_true(*(SFFloat *)inf->field_ptr == INT2FIX(7));
}

#else
unittest_disabled(loader_xmt_xreplace_dynamic_index, "XMT loader disabled")
#endif
