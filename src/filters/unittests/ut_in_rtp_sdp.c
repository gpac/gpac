#include "tests.h"
#include <gpac/filters.h>

#ifndef GPAC_DISABLE_STREAMING

static void run_sdp_through_rtpin(const char *sdp_text)
{
	char buf[512];
	char url[128];
	GF_Blob blob;
	GF_FilterSession *fs;
	GF_Filter *src, *sink;
	GF_Err e;
	char *blob_url;

	u32 len = (u32) gf_strlcpy(buf, sdp_text, sizeof(buf));
	memset(&blob, 0, sizeof(blob));
	blob.data = (u8 *) buf;
	blob.size = len;
	blob_url = gf_blob_register(&blob);
	gf_free(blob_url);
	snprintf(url, sizeof(url), "gmem://%p.sdp", &blob);

	fs = gf_fs_new_defaults(0);
	assert_not_null(fs);
	src = gf_fs_load_source(fs, url, "udp_timeout=10", NULL, &e);
	assert_equal(e, GF_OK, "%d");
	assert_not_null(src);
	sink = gf_fs_load_filter(fs, "inspect:mode=pck:deep=no:log=null", &e);
	assert_equal(e, GF_OK, "%d");
	assert_not_null(sink);

	gf_fs_run(fs);
	gf_fs_del(fs);
	gf_blob_unregister(&blob);
}

unittest(rtpin_sdp_valueless_isma_compliance)
{
	const char *valueless_sdp =
		"v=0\r\n"
		"o=- 0 0 IN IP4 127.0.0.1\r\n"
		"s=test\r\n"
		"c=IN IP4 127.0.0.1\r\n"
		"t=0 0\r\n"
		"a=isma-compliance\r\n"
		"m=video 5000 RTP/AVP 96\r\n"
		"a=rtpmap:96 H264/90000\r\n";
	const char *valid_sdp =
		"v=0\r\n"
		"o=- 0 0 IN IP4 127.0.0.1\r\n"
		"s=test\r\n"
		"c=IN IP4 127.0.0.1\r\n"
		"t=0 0\r\n"
		"a=isma-compliance:1,1.0,1\r\n"
		"m=video 5000 RTP/AVP 96\r\n"
		"a=rtpmap:96 H264/90000\r\n";

	run_sdp_through_rtpin(valueless_sdp);
	run_sdp_through_rtpin(valid_sdp);
}

#else
unittest_disabled(rtpin_sdp_valueless_isma_compliance, "streaming disabled")
#endif
