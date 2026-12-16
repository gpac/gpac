#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_COMPOSITOR) && !defined(GPAC_DISABLE_SVG)

#include <gpac/internal/compositor_dev.h>
#include <gpac/internal/scenegraph_dev.h>
#include <gpac/internal/bifs_tables.h>
#include <gpac/constants.h>
#include <gpac/thread.h>

/* Regression test for GPAC issue #4148.

   A media object whose stream setup failed or is still pending is not associated
   with any object manager (obj->odm is NULL) and is only tracked in
   scene->scene_objects. When a node registered as an event target of such a
   media object is destroyed, the target dies with the node and must not be
   left dangling in the object's evt_targets list - otherwise the reverse
   teardown path (gf_scene_remove_object enumerating the targets) dereferences
   freed memory.

   This test reproduces that lifetime condition with a minimal scene: the media
   object is only in scene_objects, no ODM exists in scene->resources. Before
   the fix, the destroy-time cleanup only scanned ODM-associated media objects
   (and the root od), so the target survived node destruction. */
unittest(compositor_media_object_orphan_target_cleanup)
{
	GF_Compositor *compositor = NULL;
	GF_Scene *scene = NULL;
	GF_MediaObject *mo = NULL;
	GF_Node *node = NULL;
	GF_SceneGraph *sg = NULL;

	GF_SAFEALLOC(compositor, GF_Compositor);
	assert_true(compositor != NULL);
	compositor->evq_mx = gf_mx_new("ut_mo_targets");

	GF_SAFEALLOC(scene, GF_Scene);
	assert_true(scene != NULL);
	scene->resources = gf_list_new();
	scene->scene_objects = gf_list_new();
	scene->compositor = compositor;

	sg = gf_sg_new();
	assert_true(sg != NULL);
	scene->graph = sg;
	gf_sg_set_private(sg, scene);
	gf_sg_set_node_callback(sg, gf_scene_node_callback);

	/* media object never associated with an object manager: it only lives in scene_objects */
	mo = gf_mo_new();
	assert_true(mo != NULL);
	assert_true(mo->odm == NULL);
	gf_list_add(scene->scene_objects, mo);

	/* node registered as event target of the orphan media object */
	node = gf_node_new(sg, TAG_MPEG4_InputSensor);
	assert_true(node != NULL);
	gf_node_register(node, NULL);
	gf_mo_event_target_add_node(mo, node);
	assert_true(gf_list_count(mo->evt_targets) == 1);

	/* destroying the node must drop its target from every media object of the scene,
	   including ODM-less ones - before the fix the target was left dangling here */
	gf_node_unregister(node, NULL);
	assert_true(gf_list_count(mo->evt_targets) == 0);

	/* teardown: the media object is now detached from everything */
	gf_list_del_item(scene->scene_objects, mo);
	gf_sg_vrml_mf_reset(&mo->URLs, GF_SG_VRML_MFURL);
	gf_mo_del(mo);
	gf_sg_del(sg);
	gf_list_del(scene->resources);
	gf_list_del(scene->scene_objects);
	gf_free(scene);
	gf_mx_del(compositor->evq_mx);
	gf_free(compositor);
}

/* same condition, but the media object additionally has a regular ODM association:
   the target must be removed exactly once and the object must remain usable */
unittest(compositor_media_object_odm_target_cleanup)
{
	GF_Compositor *compositor = NULL;
	GF_Scene *scene = NULL;
	GF_MediaObject *mo = NULL;
	GF_ObjectManager *odm = NULL;
	GF_Node *node = NULL;
	GF_SceneGraph *sg = NULL;

	GF_SAFEALLOC(compositor, GF_Compositor);
	assert_true(compositor != NULL);
	compositor->evq_mx = gf_mx_new("ut_mo_targets_odm");

	GF_SAFEALLOC(scene, GF_Scene);
	assert_true(scene != NULL);
	scene->resources = gf_list_new();
	scene->scene_objects = gf_list_new();
	scene->compositor = compositor;

	sg = gf_sg_new();
	assert_true(sg != NULL);
	scene->graph = sg;
	gf_sg_set_private(sg, scene);
	gf_sg_set_node_callback(sg, gf_scene_node_callback);

	mo = gf_mo_new();
	assert_true(mo != NULL);
	gf_list_add(scene->scene_objects, mo);

	/* regular case: object manager linked to the media object */
	GF_SAFEALLOC(odm, GF_ObjectManager);
	assert_true(odm != NULL);
	odm->mo = mo;
	mo->odm = odm;
	gf_list_add(scene->resources, odm);

	node = gf_node_new(sg, TAG_MPEG4_InputSensor);
	assert_true(node != NULL);
	gf_node_register(node, NULL);
	gf_mo_event_target_add_node(mo, node);
	assert_true(gf_list_count(mo->evt_targets) == 1);

	gf_node_unregister(node, NULL);
	assert_true(gf_list_count(mo->evt_targets) == 0);

	odm->mo = NULL;
	mo->odm = NULL;
	gf_list_del_item(scene->resources, odm);
	gf_free(odm);
	gf_list_del_item(scene->scene_objects, mo);
	gf_sg_vrml_mf_reset(&mo->URLs, GF_SG_VRML_MFURL);
	gf_mo_del(mo);
	gf_sg_del(sg);
	gf_list_del(scene->resources);
	gf_list_del(scene->scene_objects);
	gf_free(scene);
	gf_mx_del(compositor->evq_mx);
	gf_free(compositor);
}

#else
unittest_disabled(compositor_media_object_orphan_target_cleanup, "VRML compositor disabled")
unittest_disabled(compositor_media_object_odm_target_cleanup, "VRML compositor disabled")
#endif // !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_COMPOSITOR) && !defined(GPAC_DISABLE_SVG)
