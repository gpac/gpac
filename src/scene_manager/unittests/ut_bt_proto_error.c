#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_LOADER_BT)

#include <gpac/scene_manager.h>
#include <gpac/scenegraph.h>
#include <gpac/tools.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>

/* Regression test for the BT proto parse error use-after-free.

   While parsing a nested PROTO body, gf_bt_parse_proto temporarily swaps the
   loader's scene graph for the proto subgraph (parser->load->scene_graph).
   When the nested proto declaration fails - here because the input is
   truncated in the middle of the inner proto body - the error path destroyed
   the proto together with its subgraph but never restored the parser state.
   The caller keeps parsing the outer proto body, and the next node token
   resolution in gf_bt_sf_node walks parser->load->scene_graph, dereferencing
   the destroyed subgraph in gf_sg_find_proto.

   The payload below is the minimal shape: a stray closing brace, then a
   nested proto whose inner declaration is cut off mid-body. On unpatched
   code the lookup reads freed memory (caught by ASan); with the fix the
   error path restores the graph stack before deleting the proto. */
unittest(scene_manager_bt_proto_error_graph_restore)
{
	GF_SceneLoader sload;
	GF_SceneManager *sm;
	GF_SceneGraph *sg;
	GF_Err e;
	char path[256];
	FILE *f;
	const char *bt =
		"}\n"
		"PROTO Palette [\n"
		"] {\n"
		" PROTO PaletteElement [\n"
		" ] {\n"
		"        width 3\n";

	/* the production trigger is file parsing - replicate it exactly */
	snprintf(path, sizeof(path), "%s/gpac_ut_bt_proto.bt", gf_get_default_cache_directory());
	f = fopen(path, "wb");
	assert_true(f != NULL);
	fwrite(bt, 1, strlen(bt), f);
	fclose(f);

	sg = gf_sg_new();
	assert_true(sg != NULL);
	sm = gf_sm_new(sg);
	assert_true(sm != NULL);

	memset(&sload, 0, sizeof(GF_SceneLoader));
	sload.scene_graph = sg;
	sload.ctx = sm;
	sload.fileName = path;
	sload.type = GF_SM_LOAD_BT;

	/* the payload is malformed, so the parse error returned here is expected.
	   The assertion of this test is implicit: on unpatched code the node
	   lookup during this very parse dereferences the destroyed proto subgraph
	   and ASan aborts the process; with the fix parsing completes with a
	   regular error. Note gf_sm_load_init already runs the initial parse and
	   cleans up after itself on failure, so the run/done calls are only for
	   the success path. */
	e = gf_sm_load_init(&sload);
	if (!e) {
		gf_sm_load_run(&sload);
		gf_sm_load_done(&sload);
	}
	gf_sm_del(sm);
	gf_sg_del(sg);
	unlink(path);
}
#endif
