#include "tests.h"

#if !defined(GPAC_DISABLE_ISOM)

#include <gpac/internal/isomedia_dev.h>

unittest(isom_opus_boxes_registered)
{
	//the Opus boxes do not depend on the Ogg demuxer being built
	GF_Box *box = gf_isom_box_new(GF_ISOM_BOX_TYPE_OPUS);
	assert_true(box != NULL);
	assert_true(box->type == GF_ISOM_BOX_TYPE_OPUS);
	gf_isom_box_del(box);

	box = gf_isom_box_new(GF_ISOM_BOX_TYPE_DOPS);
	assert_true(box != NULL);
	assert_true(box->type == GF_ISOM_BOX_TYPE_DOPS);
	gf_isom_box_del(box);
}

#else
unittest_disabled(isom_opus_boxes_registered, "ISOBMFF disabled")
#endif
