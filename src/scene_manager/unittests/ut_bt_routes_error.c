#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_LOADER_BT)

#include <gpac/scene_manager.h>
#include <gpac/scenegraph.h>
#include <gpac/tools.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>

/* Regression test for the unresolved-route use-after-free.

   A DELETE ROUTE command naming a not-yet-defined route is added both to the
   surrounding command buffer (owned by the enclosing Conditional node) and to
   the parser's unresolved_routes bookkeeping list. When parse of the buffer
   is cut short the Conditional node is destroyed along with its commands,
   but the bookkeeping list keeps referencing the freed command. Resolution at
   end of parsing (gf_bt_resolve_routes) then dereferences it. */
unittest(scene_manager_bt_unresolved_route_lifetime)
{
	GF_SceneLoader sload;
	GF_SceneManager *sm;
	GF_SceneGraph *sg;
	GF_Err e;
	char path[256];
	FILE *f;
	const char *bt =
		"OrderedGroup {\n"
		" children [\n"
		"  Background2D {\n"
		"  }\n"
		"  DEF N2 Conditional {\n"
		"   buffer {\n"
		"    DELETE ROUTE R1\n";

	snprintf(path, sizeof(path), "%s/gpac_ut_bt_routes.bt", gf_get_default_cache_directory());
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
