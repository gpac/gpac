#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_BIFS) && !defined(GPAC_DISABLE_BIFS_ENC)

#include <gpac/internal/scenegraph_dev.h>
#include <gpac/nodes_mpeg4.h>
#include <gpac/bifs.h>

/*ways to run a command*/
enum
{
	RUN_APPLY = 0,
	/*encode, decode to a command and apply it*/
	RUN_BIFS_COMMAND,
	/*encode, apply while decoding*/
	RUN_BIFS_DIRECT,
	RUN_MODES
};

/*
	DEF GROUP Group {
		children [
			DEF SHAPE Shape {
				appearance DEF APP Appearance { material DEF MAT Material2D {} }
				geometry DEF CIRCLE Circle { radius 1 }
			}
			DEF SUB Transform2D { children [ DEF SUB_SHAPE Shape {} ] }
		]
	}
	DEF INTERP ScalarInterpolator { key [0 0.5 1] }
	DEF INDEX Switch { whichChoice 1 }
*/
typedef struct
{
	GF_SceneGraph *sg;
	GF_Node *group, *shape, *app, *mat, *circle, *sub, *sub_shape, *interp, *index;
} Scene;

static GF_Node *new_node(GF_SceneGraph *sg, u32 tag, GF_Node *parent)
{
	GF_Node *n = gf_node_new(sg, tag);
	gf_node_register(n, parent);
	gf_node_set_id(n, gf_sg_get_next_available_node_id(sg), NULL);
	return n;
}

static void scene_del(void *data)
{
	Scene *s = data;
	gf_node_unregister(s->group, NULL);
	gf_node_unregister(s->interp, NULL);
	gf_node_unregister(s->index, NULL);
	gf_sg_del(s->sg);
	gf_free(s);
}

static Scene *scene_new()
{
	u32 i;
	Scene *s;
	MFFloat *key;
	GF_SAFEALLOC(s, Scene);
	s->sg = gf_sg_new();
	s->group = new_node(s->sg, TAG_MPEG4_Group, NULL);
	s->shape = new_node(s->sg, TAG_MPEG4_Shape, s->group);
	gf_node_list_add_child(&((M_Group *)s->group)->children, s->shape);
	s->app = new_node(s->sg, TAG_MPEG4_Appearance, s->shape);
	((M_Shape *)s->shape)->appearance = s->app;
	s->mat = new_node(s->sg, TAG_MPEG4_Material2D, s->app);
	((M_Appearance *)s->app)->material = s->mat;
	s->circle = new_node(s->sg, TAG_MPEG4_Circle, s->shape);
	((M_Shape *)s->shape)->geometry = s->circle;
	s->sub = new_node(s->sg, TAG_MPEG4_Transform2D, s->group);
	gf_node_list_add_child(&((M_Group *)s->group)->children, s->sub);
	s->sub_shape = new_node(s->sg, TAG_MPEG4_Shape, s->sub);
	gf_node_list_add_child(&((M_Transform2D *)s->sub)->children, s->sub_shape);

	s->interp = new_node(s->sg, TAG_MPEG4_ScalarInterpolator, NULL);
	key = &((M_ScalarInterpolator *)s->interp)->key;
	gf_sg_vrml_mf_alloc(key, GF_SG_VRML_MFFLOAT, 3);
	for (i=0; i<3; i++) key->vals[i] = FLT2FIX(0.5f*i);

	s->index = new_node(s->sg, TAG_MPEG4_Switch, NULL);
	((M_Switch *)s->index)->whichChoice = 1;
	test_defer(scene_del, s);
	return s;
}

static u32 field_index(GF_Node *n, char *name)
{
	GF_FieldInfo info;
	assert_equal(gf_node_get_field_by_name(n, name, &info), GF_OK, "%d");
	return info.fieldIndex;
}

/*XREPLACE target.field[pos] BY ..., pos is taken from INDEX.whichChoice if dyn_index is set*/
static GF_Command *xreplace(Scene *s, GF_Node *target, char *field, s32 pos, Bool dyn_index)
{
	GF_CommandField *inf;
	GF_Command *com = gf_sg_command_new(s->sg, GF_SG_XREPLACE);
	gf_sg_command_set_node(com, target);
	gf_node_register(target, NULL);
	inf = gf_sg_command_field_new(com);
	inf->fieldIndex = field_index(target, field);
	inf->pos = pos;
	if (dyn_index) {
		com->toNodeID = gf_node_get_id(s->index);
		com->toFieldIndex = field_index(s->index, "whichChoice");
	}
	return com;
}

static GF_Err run_bifs(Scene *s, GF_Command *com, u32 mode)
{
	GF_BIFSConfig cfg;
	GF_BifsEncoder *enc;
	GF_BifsDecoder *dec;
	u8 *dsi, *au;
	u32 dsi_size, au_size;
	GF_Err e;
	GF_List *list = gf_list_new();

	memset(&cfg, 0, sizeof(cfg));
	cfg.nodeIDbits = 5;
	enc = gf_bifs_encoder_new(s->sg);
	gf_list_add(list, com);
	assert_equal(gf_bifs_encoder_new_stream(enc, 1, &cfg, GF_FALSE, GF_FALSE), GF_OK, "%d");
	assert_equal(gf_bifs_encoder_get_config(enc, 1, &dsi, &dsi_size), GF_OK, "%d");
	assert_equal(gf_bifs_encode_au(enc, 1, list, &au, &au_size), GF_OK, "%d");
	gf_bifs_encoder_del(enc);
	gf_sg_command_del(com);
	gf_list_reset(list);

	dec = gf_bifs_decoder_new(s->sg, (mode==RUN_BIFS_COMMAND) ? GF_TRUE : GF_FALSE);
	assert_equal(gf_bifs_decoder_configure_stream(dec, 1, dsi, dsi_size, 1), GF_OK, "%d");
	if (mode==RUN_BIFS_COMMAND) {
		e = gf_bifs_decode_command_list(dec, 1, au, au_size, list);
		if (!e) e = gf_sg_command_apply_list(s->sg, list, 0);
		while ((com = gf_list_pop_back(list))) gf_sg_command_del(com);
	} else {
		e = gf_bifs_decode_au(dec, 1, au, au_size, 0);
	}
	gf_bifs_decoder_del(dec);
	gf_list_del(list);
	gf_free(dsi);
	gf_free(au);
	return e;
}

/*runs and deletes the command*/
static GF_Err run(Scene *s, GF_Command *com, u32 mode)
{
	GF_Err e;
	if (mode!=RUN_APPLY) return run_bifs(s, com, mode);
	e = gf_sg_command_apply(s->sg, com, 0);
	gf_sg_command_del(com);
	return e;
}

static GF_Err run_from(Scene *s, GF_Command *com, GF_Node *from, char *from_field, u32 mode)
{
	com->fromNodeID = gf_node_get_id(from);
	com->fromFieldIndex = field_index(from, from_field);
	return run(s, com, mode);
}

static GF_Err run_float(Scene *s, GF_Command *com, Fixed value, u32 mode)
{
	GF_CommandField *inf = gf_list_get(com->command_fields, 0);
	inf->fieldType = GF_SG_VRML_SFFLOAT;
	inf->field_ptr = gf_sg_vrml_field_pointer_new(inf->fieldType);
	*(SFFloat *)inf->field_ptr = value;
	return run(s, com, mode);
}

static GF_Err run_node(Scene *s, GF_Command *com, GF_Node *node, u32 mode)
{
	GF_CommandField *inf = gf_list_get(com->command_fields, 0);
	inf->fieldType = GF_SG_VRML_SFNODE;
	inf->new_node = node;
	gf_node_register(node, NULL);
	inf->field_ptr = &inf->new_node;
	return run(s, com, mode);
}

static GF_Node *new_rectangle(Scene *s, u32 width)
{
	M_Rectangle *r = (M_Rectangle *)gf_node_new(s->sg, TAG_MPEG4_Rectangle);
	r->size.x = INT2FIX(width);
	return (GF_Node *)r;
}

static GF_Node *new_switch(Scene *s, u32 choice)
{
	M_Switch *sw = (M_Switch *)gf_node_new(s->sg, TAG_MPEG4_Switch);
	sw->whichChoice = choice;
	return (GF_Node *)sw;
}

static GF_Node *child(GF_Node *parent, u32 pos)
{
	return gf_node_list_get_child(((GF_ParentNode *)parent)->children, pos);
}

unittest(xreplace_node_type_check)
{
	u32 mode;
	for (mode=0; mode<RUN_MODES; mode++) {
		Scene *s = scene_new();
		/*a float or a list of nodes is no node*/
		assert_less(run_from(s, xreplace(s, s->group, "children", 0, GF_FALSE), s->circle, "radius", mode), GF_OK, "%d");
		assert_less(run_from(s, xreplace(s, s->group, "children", -1, GF_FALSE), s->circle, "radius", mode), GF_OK, "%d");
		assert_less(run_from(s, xreplace(s, s->group, "children", -2, GF_TRUE), s->circle, "radius", mode), GF_OK, "%d");
		assert_less(run_from(s, xreplace(s, s->group, "children", 0, GF_FALSE), s->sub, "children", mode), GF_OK, "%d");
		assert_true(child(s->group, 0) == s->shape);
		assert_true(child(s->group, 1) == s->sub);
		assert_true(child(s->group, 2) == NULL);
	}
}

unittest(xreplace_value_type_check)
{
	u32 mode;
	for (mode=0; mode<RUN_MODES; mode++) {
		Scene *s = scene_new();
		MFFloat *key = &((M_ScalarInterpolator *)s->interp)->key;
		/*an integer or a list of floats is no float, the direct decoder ignores them*/
		run_from(s, xreplace(s, s->interp, "key", 1, GF_FALSE), s->index, "whichChoice", mode);
		run_from(s, xreplace(s, s->interp, "key", 1, GF_FALSE), s->interp, "key", mode);
		run_from(s, xreplace(s, s->interp, "key", -2, GF_TRUE), s->index, "whichChoice", mode);
		assert_equal(key->count, 3, "%u");
		assert_true(key->vals[1] == FLT2FIX(0.5f));

		assert_equal(run_from(s, xreplace(s, s->interp, "key", 0, GF_FALSE), s->circle, "radius", mode), GF_OK, "%d");
		assert_equal(run_from(s, xreplace(s, s->interp, "key", -2, GF_TRUE), s->circle, "radius", mode), GF_OK, "%d");
		assert_equal(key->count, 3, "%u");
		assert_true(key->vals[0] == FIX_ONE);
		assert_true(key->vals[1] == FIX_ONE);
	}
}

unittest(xreplace_by_node_of_replaced_node)
{
	u32 mode;
	for (mode=0; mode<RUN_MODES; mode++) {
		Scene *s = scene_new();
		/*the replaced node holds the only instance of the new one*/
		assert_equal(run_from(s, xreplace(s, s->shape, "appearance", -2, GF_FALSE), s->app, "material", mode), GF_OK, "%d");
		assert_true(((M_Shape *)s->shape)->appearance == s->mat);
		assert_equal(gf_node_get_num_instances(s->mat), 1, "%u");

		assert_equal(run_from(s, xreplace(s, s->group, "children", 0, GF_FALSE), s->shape, "geometry", mode), GF_OK, "%d");
		assert_true(child(s->group, 0) == s->circle);
		assert_true(child(s->group, 1) == s->sub);
		assert_equal(gf_node_get_num_instances(s->circle), 1, "%u");

		assert_equal(run_from(s, xreplace(s, s->group, "children", -2, GF_FALSE), s->sub, "children", mode), GF_OK, "%d");
		assert_true(child(s->group, 0) == s->sub_shape);
		assert_true(child(s->group, 1) == NULL);
		assert_equal(gf_node_get_num_instances(s->sub_shape), 1, "%u");
	}
}

unittest(xreplace_by_value)
{
	u32 i, mode;
	GF_Node *n;
	for (mode=0; mode<RUN_MODES; mode++) {
		Scene *s = scene_new();
		MFFloat *key = &((M_ScalarInterpolator *)s->interp)->key;
		assert_equal(run_float(s, xreplace(s, s->interp, "key", 0, GF_FALSE), INT2FIX(7), mode), GF_OK, "%d");
		assert_equal(run_float(s, xreplace(s, s->interp, "key", -2, GF_TRUE), INT2FIX(8), mode), GF_OK, "%d");
		assert_equal(key->count, 3, "%u");
		assert_true(key->vals[0] == INT2FIX(7));
		assert_true(key->vals[1] == INT2FIX(8));
		assert_true(key->vals[2] == FIX_ONE);

		assert_equal(run_node(s, xreplace(s, s->shape, "geometry", -2, GF_FALSE), new_rectangle(s, 5), mode), GF_OK, "%d");
		n = ((M_Shape *)s->shape)->geometry;
		assert_equal(gf_node_get_tag(n), TAG_MPEG4_Rectangle, "%u");
		assert_true(((M_Rectangle *)n)->size.x == INT2FIX(5));

		assert_equal(run_node(s, xreplace(s, s->group, "children", 0, GF_FALSE), new_switch(s, 5), mode), GF_OK, "%d");
		assert_equal(run_node(s, xreplace(s, s->group, "children", -2, GF_TRUE), new_switch(s, 6), mode), GF_OK, "%d");
		for (i=0; i<2; i++) {
			n = child(s->group, i);
			assert_equal(gf_node_get_tag(n), TAG_MPEG4_Switch, "%u");
			assert_equal(((M_Switch *)n)->whichChoice, 5+i, "%d");
		}
		assert_true(child(s->group, 2) == NULL);
	}
}

unittest(xreplace_missing_node)
{
	Scene *s = scene_new();
	GF_Command *com = xreplace(s, s->shape, "geometry", -2, GF_FALSE);
	((GF_CommandField *)gf_list_get(com->command_fields, 0))->fieldType = GF_SG_VRML_SFNODE;
	assert_equal(run(s, com, RUN_APPLY), GF_NON_COMPLIANT_BITSTREAM, "%d");
	assert_true(((M_Shape *)s->shape)->geometry == s->circle);
}

#else
unittest_disabled(xreplace_node_type_check, "BIFS disabled")
unittest_disabled(xreplace_value_type_check, "BIFS disabled")
unittest_disabled(xreplace_by_node_of_replaced_node, "BIFS disabled")
unittest_disabled(xreplace_by_value, "BIFS disabled")
unittest_disabled(xreplace_missing_node, "BIFS disabled")
#endif
