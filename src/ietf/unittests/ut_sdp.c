#include "tests.h"
#include <gpac/ietf.h>

#ifndef GPAC_DISABLE_STREAMING
static void sdp_test_cleanup(void *data)
{
	gf_sdp_info_del((GF_SDPInfo *) data);
}

unittest(sdp_dynamic_payload_formatting)
{
	static const struct {
		const char *rtpmap_payload;
		const char *media_payload;
		const char *remaining_payload;
	} cases[] = {
		{"0", "0", NULL},
		{"96", "96", NULL},
		{"127", "127", NULL},
		{"96", "105", "105"},
		{"2147483647", "2147483647", NULL},
		/* Malformed rtpmap payload from issue #4081. */
		{"10999999999N99999999999'd", "105", "105"},
		{"-2147483648", "105", "105"},
		{"-2147483648", "2147483648", NULL},
		{"-1", "4294967295", NULL},
	};
	u32 i;

	for (i = 0; i < GF_ARRAY_LENGTH(cases); i++) {
		char sdp[256];
		GF_SDPMedia *media;
		GF_SDPInfo *info = gf_sdp_info_new();
		assert_not_null(info);
		test_defer(sdp_test_cleanup, info);
		snprintf(sdp, sizeof(sdp), "v=0\r\nm=audio 5009 RTP/AVP %s\r\n"
		         "a=rtpmap:%s L16/8000\r\n",
		         cases[i].media_payload, cases[i].rtpmap_payload);
		assert_equal(gf_sdp_info_parse(info, sdp, (u32) strlen(sdp)), GF_OK, "%d");
		media = gf_list_get(info->media_desc, 0);
		assert_not_null(media);
		if (cases[i].remaining_payload) {
			assert_equal_str(media->fmt_list, cases[i].remaining_payload);
		} else {
			assert_true(media->fmt_list == NULL);
		}
	}
}
#else
unittest_disabled(sdp_dynamic_payload_formatting, "streaming support disabled")
#endif

/*
 * A NUL byte inside an a=fmtp value used to make gf_sdp_info_parse() spin forever:
 * gf_token_get() is strlen-based and stops at the NUL, so the fmtp loop kept
 * re-reading the same position and allocating an attribute on every iteration.
 *
 * The input is written as an explicit byte array because the length passed to the
 * parser must include the bytes that follow the embedded NUL.
 */
unittest(sdp_fmtp_with_nul_byte_terminates)
{
	const u8 sdp[] = "v=0\r\n"
	                 "o=- 1 1 IN IP4 127.0.0.1\r\n"
	                 "s=Stream\r\n"
	                 "t=0 0\r\n"
	                 "m=video 0 RTP/AVP 96\r\n"
	                 "a=rtpmap:96 H264/90000\r\n"
	                 "a=fmtp:96 packetization-mo\0e=1\r\n";
	GF_SDPInfo *info = gf_sdp_info_new();

	assert_not_null(info);
	/* sizeof(sdp) covers the whole array, including the bytes after the NUL. */
	assert_equal(gf_sdp_info_parse(info, (char *) sdp, (u32) sizeof(sdp) - 1), GF_OK, "%d");

	gf_sdp_info_del(info);
}

unittest(sdp_fmtp_without_nul_byte_parses)
{
	const u8 sdp[] = "v=0\r\n"
	                 "m=video 0 RTP/AVP 96\r\n"
	                 "a=fmtp:96 profile-level-id=42e01f;packetization-mode=1\r\n";
	GF_SDPInfo *info = gf_sdp_info_new();

	assert_not_null(info);
	assert_equal(gf_sdp_info_parse(info, (char *) sdp, (u32) sizeof(sdp) - 1), GF_OK, "%d");

	gf_sdp_info_del(info);
}
