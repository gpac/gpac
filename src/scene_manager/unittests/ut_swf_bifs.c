#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_SWF_IMPORT)

#include "../swf_bifs.c"

/* The scene graph can force-free a node while a command still targets it, the command must not keep a dangling pointer */
unittest(swf_bifs_commands_track_target_node)
{
	GF_SceneLoader load = {0};
	SWFReader read = {0};
	SWF_Button btn = {0};
	SWFAction action = {0};
	GF_List *commands;
	GF_Command *com;
	u32 i, nb_targets = 0;

	load.fileName = "test.swf";
	load.scene_graph = gf_sg_new();
	load.ctx = gf_sm_new(load.scene_graph);
	read.load = &load;
	read.frame_rate = 25;

	assert_equal(swf_to_bifs_init(&read), GF_OK, "%d");
	commands = read.bifs_au->commands;

	/* dictionary insert, plus an action stored in a Conditional owned by the graph itself */
	btn.ID = 1;
	assert_equal(swf_bifs_define_button(&read, &btn), GF_OK, "%d");
	action.type = GF_SWF_AS3_GET_URL;
	action.button_mask = GF_SWF_COND_OVERUP_TO_OVERDOWN;
	action.url = "http://localhost/";
	assert_true(swf_bifs_action(&read, &action));
	assert_equal(gf_list_count(read.btn_active), 2, "%u");
	swf_bifs_define_button(&read, NULL);

	/* display list replace, display list reset and field replace */
	assert_equal(swf_bifs_place_obj(&read, 0, btn.ID, 0, SWF_PLACE, NULL, NULL, NULL, NULL), GF_OK, "%d");
	assert_equal(swf_bifs_remove_obj(&read, 0, btn.ID), GF_OK, "%d");
	assert_equal(swf_bifs_set_backcol(&read, 0), GF_OK, "%d");

	/* load the scene, the graph then owns the root node */
	assert_equal(gf_sg_command_apply_list(load.scene_graph, commands, 0), GF_OK, "%d");
	i=0;
	while ((com = gf_list_enum(commands, &i))) {
		if (com->node) nb_targets++;
	}
	assert_equal(nb_targets, 4, "%u");

	/* force-frees all nodes with an ID, including the targets of the commands above */
	gf_sg_del(load.scene_graph);

	i=0;
	while ((com = gf_list_enum(commands, &i))) {
		assert_true(com->node == NULL);
	}
	gf_sm_del(load.ctx);
}

#else
unittest_disabled(swf_bifs_commands_track_target_node, "SWF import disabled")
#endif // !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_SWF_IMPORT)
