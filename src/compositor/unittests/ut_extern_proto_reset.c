#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_COMPOSITOR)

#include <gpac/internal/compositor_dev.h>
#include <gpac/internal/scenegraph_dev.h>

/* Regression test for the extern proto teardown use-after-free.

   EXTERNPROTO declarations whose URLs differ only in their fragment resolve to
   the same media object: gf_scene_get_media_object treats the fragment as a
   sub-address of the same resource, so several entries in scene->extern_protos
   may share one media object. When the proto library cannot be loaded, the
   object is never attached to an object manager (pl->mo->odm is NULL) and the
   scene reset path in gf_inline_get_proto_lib discards it manually. Before the
   fix, the reset loop deleted the object while the remaining links still
   referenced it, so the next popped link dereferenced freed memory in
   pl->mo->odm.

   This test reproduces that ownership condition directly: two proto links
   sharing one unattached media object, then the reset entry point is called.
   On unpatched code the second link reads the object after it was freed
   (caught by ASan); with the fix every link is detached before deletion. */
unittest(compositor_extern_proto_shared_object_reset)
{
	GF_Scene *scene = NULL;
	GF_MediaObject *mo = NULL;
	GF_ProtoLink *pl1 = NULL, *pl2 = NULL;

	GF_SAFEALLOC(scene, GF_Scene);
	assert_true(scene != NULL);
	scene->extern_protos = gf_list_new();
	scene->scene_objects = gf_list_new();

	/* media object never attached to an object manager, as happens when
	   the proto library service cannot be loaded */
	mo = gf_mo_new();
	assert_true(mo != NULL);
	assert_true(mo->odm == NULL);
	gf_list_add(scene->scene_objects, mo);

	/* two proto links sharing the object (same base URL, different fragments) */
	GF_SAFEALLOC(pl1, GF_ProtoLink);
	assert_true(pl1 != NULL);
	GF_SAFEALLOC(pl2, GF_ProtoLink);
	assert_true(pl2 != NULL);
	pl1->mo = mo;
	pl2->mo = mo;
	gf_list_add(scene->extern_protos, pl1);
	gf_list_add(scene->extern_protos, pl2);

	/* scene reset: destroys all proto links. The shared object must be
	   detached from every remaining link before being deleted. */
	gf_inline_get_proto_lib(scene, NULL);

	assert_true(gf_list_count(scene->extern_protos) == 0);

	gf_list_del(scene->extern_protos);
	gf_list_del(scene->scene_objects);
	gf_free(scene);
}

/* control: a single proto link keeps the regular reset path working, and an
   attached object (odm set) must not be deleted by the reset loop */
unittest(compositor_extern_proto_reset_controls)
{
	GF_Scene *scene = NULL;
	GF_MediaObject *mo_shared = NULL, *mo_attached = NULL;
	GF_ProtoLink *pl1 = NULL, *pl2 = NULL;
	GF_ObjectManager *odm = NULL;

	GF_SAFEALLOC(scene, GF_Scene);
	assert_true(scene != NULL);
	scene->extern_protos = gf_list_new();
	scene->scene_objects = gf_list_new();

	/* single unattached link: regular manual discard */
	mo_shared = gf_mo_new();
	gf_list_add(scene->scene_objects, mo_shared);
	GF_SAFEALLOC(pl1, GF_ProtoLink);
	pl1->mo = mo_shared;
	gf_list_add(scene->extern_protos, pl1);

	/* attached object: the reset loop must leave it alone */
	mo_attached = gf_mo_new();
	GF_SAFEALLOC(odm, GF_ObjectManager);
	mo_attached->odm = odm;
	gf_list_add(scene->scene_objects, mo_attached);
	GF_SAFEALLOC(pl2, GF_ProtoLink);
	pl2->mo = mo_attached;
	gf_list_add(scene->extern_protos, pl2);

	gf_inline_get_proto_lib(scene, NULL);

	assert_true(gf_list_count(scene->extern_protos) == 0);
	/* the attached object survived and is still tracked */
	assert_true(gf_list_find(scene->scene_objects, mo_attached) >= 0);
	/* the unattached object was discarded */
	assert_true(gf_list_find(scene->scene_objects, mo_shared) < 0);

	gf_free(odm);
	gf_mo_del(mo_attached);
	gf_list_del(scene->extern_protos);
	gf_list_del(scene->scene_objects);
	gf_free(scene);
}
#endif
