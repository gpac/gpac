#include "tests.h"

#ifndef GPAC_DISABLE_SVG

#include <gpac/scene_manager.h>
#include <gpac/nodes_svg.h>
#include <gpac/internal/scenegraph_dev.h>

static void svg_loader_del(void *data)
{
	GF_SceneLoader *load = data;
	GF_SceneGraph *sg = load->scene_graph;
	gf_sm_load_done(load);
	gf_sg_del(sg);
	gf_free(load);
}

/*loads a scene where a command references the element before it is parsed, and returns the element*/
static GF_Node *load_forward_ref(const char *element)
{
	char svg[1000];
	GF_SceneLoader *load;
	GF_SAFEALLOC(load, GF_SceneLoader);
	load->scene_graph = gf_sg_new();
	load->type = GF_SM_LOAD_SVG;
	load->flags = GF_SM_LOAD_FOR_PLAYBACK;
	test_defer(svg_loader_del, load);
	snprintf(svg, sizeof(svg), "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:s=\"http://www.w3.org/2000/svg\" xmlns:lsr=\"urn:mpeg:mpeg4:LASeR:2005\">"
	         "<lsr:conditional><lsr:Activate ref=\"ref1\"/></lsr:conditional>%s</svg>", element);
	assert_equal(gf_sm_load_init(load), GF_OK, "%d");
	assert_equal(gf_sm_load_string(load, svg, 0, GF_FALSE), GF_OK, "%d");
	return gf_sg_find_node_by_name(load->scene_graph, "ref1");
}

static void check_element(const char *element, u32 tag, u32 child_tag)
{
	GF_Node *child, *n = load_forward_ref(element);
	assert_not_null(n);
	assert_equal(gf_node_get_tag(n), tag, "%u");
	child = gf_node_list_get_child(((SVG_Element *)n)->children, 0);
	assert_not_null(child);
	assert_equal(gf_node_get_tag(child), child_tag, "%u");
}

unittest(loader_svg_forward_ref)
{
	check_element("<g id=\"ref1\"><rect/></g>", TAG_SVG_g, TAG_SVG_rect);
	/*prefixed name*/
	check_element("<s:g id=\"ref1\"><s:rect/></s:g>", TAG_SVG_g, TAG_SVG_rect);
	check_element("<s:animate id=\"ref1\" foo=\"bar\"><s:desc/></s:animate>", TAG_SVG_animate, TAG_SVG_desc);
	/*unknown name*/
	check_element("<foo id=\"ref1\" foo=\"bar\"><rect/></foo>", TAG_DOMFullNode, TAG_SVG_rect);
	/*prefix defined by the element itself*/
	check_element("<u:g id=\"ref1\" foo=\"bar\" xmlns:u=\"http://www.w3.org/2000/svg\"><rect/></u:g>", TAG_DOMFullNode, TAG_SVG_rect);
	check_element("<u:handler id=\"ref1\" xmlns:u=\"http://www.w3.org/2000/svg\" xmlns:ev=\"http://www.w3.org/2001/xml-events\" ev:event=\"click\"><rect/></u:handler>", TAG_DOMFullNode, TAG_SVG_rect);
}

unittest(svg_attribute_by_name_type_check)
{
	GF_FieldInfo info;
	GF_SceneGraph *sg = gf_sg_new();
	GF_Node *n = gf_node_new(sg, TAG_UndefinedNode);
	gf_node_register(n, NULL);
	assert_equal(gf_node_get_attribute_by_name(n, "foo", 0, GF_TRUE, GF_FALSE, &info), GF_BAD_PARAM, "%d");
	gf_node_unregister(n, NULL);
	gf_sg_del(sg);
}

#else
unittest_disabled(loader_svg_forward_ref, "SVG disabled")
unittest_disabled(svg_attribute_by_name_type_check, "SVG disabled")
#endif
