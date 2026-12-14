#include "tests.h"
#include <gpac/ietf.h>
#include <gpac/internal/ietf_dev.h>

#ifndef GPAC_DISABLE_STREAMING

/*
 * Regression tests for issue #4135: gf_rtsp_get_command() trusted the
 * Content-Length header without validating it against the buffered data.
 * A Content-Length larger than the received body made the parser read
 * past the heap buffer (or copy out-of-bounds data into the command body).
 *
 * The session TCP buffer is pre-filled and the socket is never read from:
 * gf_rtsp_fill_buffer() is a no-op when data is already buffered, so these
 * tests only exercise the parsing / bounds-checking code paths.
 */

#define RTSP_UT_URL "rtsp://127.0.0.1:554/test"
/*RTSP_PCK_SIZE, must stay in sync with rtsp_session.c*/
#define RTSP_UT_BUFFER_SIZE 1000

static void rtsp_ut_session_del(void *data)
{
	gf_rtsp_session_del((GF_RTSPSession *) data);
}

static void rtsp_ut_command_del(void *data)
{
	gf_rtsp_command_del((GF_RTSPCommand *) data);
}

/*
 * Creates an RTSP session with a dummy (unconnected) TCP socket and the given
 * request pre-filled in its TCP buffer. The dummy socket only satisfies the
 * "session has a connection" check in gf_rtsp_get_command(); no read can
 * happen as long as the message fits in the pre-filled buffer.
 */
static GF_RTSPSession *rtsp_ut_session_from_request(const char *request)
{
	GF_RTSPSession *sess = gf_rtsp_session_new((char *) RTSP_UT_URL, 0);
	u32 len;

	if (!sess) return NULL;
	sess->connection = gf_sk_new_ex(GF_SOCK_TYPE_TCP, NULL);
	if (!sess->connection) {
		gf_rtsp_session_del(sess);
		return NULL;
	}
	len = (u32) strlen(request);
	memcpy(sess->tcp_buffer, request, len + 1);
	sess->CurrentPos = 0;
	sess->CurrentSize = len;
	return sess;
}

/*runs gf_rtsp_get_command() on a session built from the given request*/
static GF_Err rtsp_ut_get_command(const char *request, GF_RTSPCommand *com)
{
	GF_RTSPSession *sess = rtsp_ut_session_from_request(request);
	GF_Err e;
	if (!sess) return GF_BAD_PARAM;
	e = gf_rtsp_get_command(sess, com);
	gf_rtsp_session_del(sess);
	return e;
}

/*valid request with a complete body, fully buffered: control case*/
unittest(rtsp_command_parses_valid_body)
{
	GF_RTSPCommand *com = gf_rtsp_command_new();
	GF_Err e;
	assert_not_null(com);
	test_defer(rtsp_ut_command_del, com);

	e = rtsp_ut_get_command("SETUP rtsp://127.0.0.1:554/test RTSP/1.0\r\n"
	                        "CSeq: 1\r\n"
	                        "Content-Length: 4\r\n"
	                        "\r\n"
	                        "body", com);
	assert_equal(e, GF_OK, "%d");
	assert_equal(com->StatusCode, NC_RTSP_OK, "%u");
	assert_equal_str(com->method, "SETUP");
	assert_equal(com->CSeq, 1, "%u");
	assert_equal(com->Content_Length, 4, "%u");
	assert_not_null(com->body);
	assert_equal_mem(com->body, "body", 4);
}

/*
 * Content-Length larger than the buffered body: the message must be refused
 * instead of reading past the TCP buffer. On unpatched code the same input
 * over-read the heap (issue #4135).
 */
unittest(rtsp_command_content_length_past_buffer_is_refused)
{
	GF_RTSPCommand *com = gf_rtsp_command_new();
	GF_Err e;
	assert_not_null(com);
	test_defer(rtsp_ut_command_del, com);

	e = rtsp_ut_get_command("SETUP rtsp://127.0.0.1:554/test RTSP/1.0\r\n"
	                        "CSeq: 1\r\n"
	                        "Content-Length: 5000\r\n"
	                        "\r\n"
	                        "short", com);
	/*
	 * The declared length exceeds the socket buffer: the message is dropped
	 * with GF_BUFFER_TOO_SMALL. Any non-OK result is acceptable as long as
	 * the parser refuses the message.
	 */
	assert_true(e != GF_OK);
}

/*
 * Content-Length whose value does not fit on 32 bits: atoi() would silently
 * wrap, the value must be refused.
 */
unittest(rtsp_command_content_length_overflow_is_refused)
{
	GF_RTSPCommand *com = gf_rtsp_command_new();
	GF_Err e;
	assert_not_null(com);
	test_defer(rtsp_ut_command_del, com);

	e = rtsp_ut_get_command("SETUP rtsp://127.0.0.1:554/test RTSP/1.0\r\n"
	                        "CSeq: 1\r\n"
	                        "Content-Length: 99999999999999\r\n"
	                        "\r\n"
	                        "body", com);
	assert_true(e != GF_OK);
}

/*
 * Two different Content-Length headers: the request is ambiguous and must be
 * refused rather than silently using the first value.
 */
unittest(rtsp_command_conflicting_content_length_is_refused)
{
	GF_RTSPCommand *com = gf_rtsp_command_new();
	GF_Err e;
	assert_not_null(com);
	test_defer(rtsp_ut_command_del, com);

	e = rtsp_ut_get_command("SETUP rtsp://127.0.0.1:554/test RTSP/1.0\r\n"
	                        "CSeq: 1\r\n"
	                        "Content-Length: 4\r\n"
	                        "Content-Length: 5\r\n"
	                        "\r\n"
	                        "body", com);
	assert_true(e != GF_OK);
}

/*
 * The header scan must stop at the end of the header section: a
 * "Content-Length" line inside the body must not be parsed as a header.
 */
unittest(rtsp_command_content_length_in_body_is_ignored)
{
	GF_RTSPCommand *com = gf_rtsp_command_new();
	const char *body = "Content-Length: 100\r\n";
	char request[512];
	GF_Err e;
	assert_not_null(com);
	test_defer(rtsp_ut_command_del, com);

	snprintf(request, sizeof(request), "SETUP rtsp://127.0.0.1:554/test RTSP/1.0\r\n"
	         "CSeq: 1\r\n"
	         "Content-Length: %u\r\n"
	         "\r\n"
	         "%s", (u32) strlen(body), body);
	e = rtsp_ut_get_command(request, com);
	assert_equal(e, GF_OK, "%d");
	assert_equal(com->Content_Length, (u32) strlen(body), "%u");
	assert_not_null(com->body);
	assert_equal_mem(com->body, body, strlen(body));
}

/*
 * gf_rtsp_merge_tunnel() grows the session TCP buffer to fit the pending
 * data of the tunnel POST session. The buffer must keep its trailing byte
 * for the NUL terminators written by the refill/fill paths: without the
 * extra byte, gf_rtsp_refill_buffer() writes one byte past the heap.
 */
unittest(rtsp_merge_tunnel_buffer_keeps_trailing_nul)
{
	GF_RTSPSession *sess = gf_rtsp_session_new((char *) RTSP_UT_URL, 0);
	GF_RTSPSession *post_sess = gf_rtsp_session_new((char *) RTSP_UT_URL, 0);
	GF_Err e;
	u32 i;
	assert_not_null(sess);
	assert_not_null(post_sess);
	test_defer(rtsp_ut_session_del, sess);
	test_defer(rtsp_ut_session_del, post_sess);

	sess->HTTP_Cookie = gf_strdup("42");
	post_sess->HTTP_Cookie = gf_strdup("42");
	sess->connection = gf_sk_new_ex(GF_SOCK_TYPE_TCP, NULL);
	post_sess->connection = gf_sk_new_ex(GF_SOCK_TYPE_TCP, NULL);
	assert_not_null(sess->connection);
	assert_not_null(post_sess->connection);
	assert_equal(sess->SockBufferSize, RTSP_UT_BUFFER_SIZE, "%u");

	//pre-fill the POST session with more pending data than the session buffer
	e = gf_rtsp_set_buffer_size(post_sess, sess->SockBufferSize + 100);
	assert_equal(e, GF_OK, "%d");
	for (i = 0; i < sess->SockBufferSize + 100; i++) {
		post_sess->tcp_buffer[i] = (u8) (i & 0xff);
	}
	post_sess->CurrentPos = 0;
	post_sess->CurrentSize = sess->SockBufferSize + 100;

	e = gf_rtsp_merge_tunnel(sess, post_sess);
	assert_equal(e, GF_OK, "%d");
	assert_equal(sess->CurrentSize, post_sess->CurrentSize, "%u");
	assert_equal(sess->tunnel_mode, RTSP_HTTP_SERVER, "%d");
	//the moved data must be intact
	for (i = 0; i < sess->CurrentSize; i++) {
		assert_equal(sess->tcp_buffer[i], (u8) (i & 0xff), "%u");
	}

	//refilling the merged buffer writes the NUL terminator at tcp_buffer[CurrentSize]:
	//with CurrentSize == SockBufferSize this must stay within the allocation
	//(one-byte heap overflow without the trailing byte, caught by a sanitizer build)
	e = gf_rtsp_refill_buffer(sess);
	assert_equal(e, GF_BUFFER_TOO_SMALL, "%d");
	assert_equal(sess->CurrentPos, 0, "%u");
	assert_equal(sess->CurrentSize, 0, "%u");
}

#else
unittest_disabled(rtsp_command_parses_valid_body, "streaming support disabled")
unittest_disabled(rtsp_command_content_length_past_buffer_is_refused, "streaming support disabled")
unittest_disabled(rtsp_command_content_length_overflow_is_refused, "streaming support disabled")
unittest_disabled(rtsp_command_conflicting_content_length_is_refused, "streaming support disabled")
unittest_disabled(rtsp_command_content_length_in_body_is_ignored, "streaming support disabled")
unittest_disabled(rtsp_merge_tunnel_buffer_keeps_trailing_nul, "streaming support disabled")
#endif