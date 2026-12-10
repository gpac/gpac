#include "tests.h"

#ifdef GPAC_ENABLE_DSMCC

#include <gpac/mpegts.h>
#include <gpac/dsmcc.h>

/* When at least one DSM-CC overlord exists, demuxer teardown used to free
   ts->dsmcc_root_dir twice: once inside the controller cleanup block and once
   again unconditionally at the end of gf_m2ts_demux_del. Any real DSM-CC
   reception creates an overlord, so this is the common teardown path. */
unittest(mpegts_dsmcc_teardown_with_overlord)
{
	GF_M2TS_Demuxer *ts;
	GF_M2TS_DSMCC_OVERLORD *overlord;

	gf_sys_init(0, NULL);
	ts = gf_m2ts_demux_new();
	assert_not_null(ts);
	gf_m2ts_demux_dmscc_init(ts);
	assert_not_null(ts->dsmcc_controler);

	overlord = gf_m2ts_init_dsmcc_overlord(1);
	assert_not_null(overlord);
	overlord->root_dir = gf_strdup(ts->dsmcc_root_dir);
	gf_list_add(ts->dsmcc_controler, overlord);

	/* unpatched: double-free abort inside this call */
	gf_m2ts_demux_del(ts);
	assert_true(GF_TRUE);
}

#endif /* GPAC_ENABLE_DSMCC */
