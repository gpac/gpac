#include "tests.h"

#if !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_COMPOSITOR)

#include "../nodes_stacks.h"
#include "../visual_manager.h"

static void cleanup_scenegraph(void *data)
{
	gf_sg_del((GF_SceneGraph *)data);
}

unittest(pointset2d_rejects_invalid_coord_node)
{
	GF_SceneGraph *sg = gf_sg_new();
	GF_Node *ps_node, *bad_coord, *inner_coord;
	M_PointSet2D *ps;
	M_XCurve2D *xcurve;
	Drawable *stack;
	GF_TraverseState tr_state;
	GF_VisualManager visual;
	GF_Compositor compositor;

	assert_not_null(sg);
	test_defer(cleanup_scenegraph, sg);

	ps_node = gf_node_new(sg, TAG_MPEG4_PointSet2D);
	bad_coord = gf_node_new(sg, TAG_MPEG4_XCurve2D);
	inner_coord = gf_node_new(sg, TAG_MPEG4_Coordinate2D);
	assert_not_null(ps_node);
	assert_not_null(bad_coord);
	assert_not_null(inner_coord);

	gf_node_register(ps_node, NULL);
	gf_node_register(bad_coord, ps_node);
	gf_node_register(inner_coord, bad_coord);

	xcurve = (M_XCurve2D *)bad_coord;
	xcurve->point = inner_coord;
	xcurve->fineness = FLT2FIX(1.0f);

	compositor_init_pointset2d(NULL, ps_node);
	ps = (M_PointSet2D *)ps_node;
	ps->coord = bad_coord;
	gf_node_dirty_set(ps_node, 0, GF_FALSE);

	memset(&compositor, 0, sizeof(compositor));
	memset(&visual, 0, sizeof(visual));
	visual.compositor = &compositor;
	memset(&tr_state, 0, sizeof(tr_state));
	tr_state.visual = &visual;
	tr_state.traversing_mode = TRAVERSE_GET_BOUNDS;
	gf_mx2d_init(tr_state.transform);

	gf_node_traverse(ps_node, &tr_state);

	stack = (Drawable *)gf_node_get_private(ps_node);
	assert_not_null(stack);
	assert_true(!stack->path || stack->path->n_points == 0);

	gf_node_unregister(ps_node, NULL);
}

unittest(pointset2d_accepts_coordinate2d_node)
{
	GF_SceneGraph *sg = gf_sg_new();
	GF_Node *ps_node, *coord_node;
	M_PointSet2D *ps;
	M_Coordinate2D *coord;
	Drawable *stack;
	GF_TraverseState tr_state;
	GF_VisualManager visual;
	GF_Compositor compositor;

	assert_not_null(sg);
	test_defer(cleanup_scenegraph, sg);

	ps_node = gf_node_new(sg, TAG_MPEG4_PointSet2D);
	coord_node = gf_node_new(sg, TAG_MPEG4_Coordinate2D);
	assert_not_null(ps_node);
	assert_not_null(coord_node);

	gf_node_register(ps_node, NULL);
	gf_node_register(coord_node, ps_node);

	coord = (M_Coordinate2D *)coord_node;
	gf_sg_vrml_mf_alloc(&coord->point, GF_SG_VRML_MFVEC2F, 2);
	coord->point.vals[0].x = INT2FIX(10);
	coord->point.vals[0].y = INT2FIX(20);
	coord->point.vals[1].x = INT2FIX(30);
	coord->point.vals[1].y = INT2FIX(40);

	compositor_init_pointset2d(NULL, ps_node);
	ps = (M_PointSet2D *)ps_node;
	ps->coord = coord_node;
	gf_node_dirty_set(ps_node, 0, GF_FALSE);

	memset(&compositor, 0, sizeof(compositor));
	memset(&visual, 0, sizeof(visual));
	visual.compositor = &compositor;
	memset(&tr_state, 0, sizeof(tr_state));
	tr_state.visual = &visual;
	tr_state.traversing_mode = TRAVERSE_GET_BOUNDS;
	gf_mx2d_init(tr_state.transform);

	gf_node_traverse(ps_node, &tr_state);

	stack = (Drawable *)gf_node_get_private(ps_node);
	assert_not_null(stack);
	assert_not_null(stack->path);
	assert_true(stack->path->n_points > 0);

	gf_node_unregister(ps_node, NULL);
}

#else
unittest_disabled(pointset2d_rejects_invalid_coord_node, "VRML compositor disabled")
unittest_disabled(pointset2d_accepts_coordinate2d_node, "VRML compositor disabled")
#endif // !defined(GPAC_DISABLE_VRML) && !defined(GPAC_DISABLE_COMPOSITOR)
