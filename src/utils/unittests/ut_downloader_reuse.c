#include "tests.h"
#include "../downloader.c"

#if defined(GPAC_HAS_HTTP2) && !defined(GPAC_DISABLE_NETWORK)

#define UT_REUSE_FLAGS (GF_NETIO_SESSION_NOT_THREADED|GF_NETIO_SESSION_NOT_CACHED|GF_NETIO_SESSION_NO_BLOCK)

//the test HTTP/2 session has no transport behind it
static GF_Err ut_reuse_setup_session(GF_DownloadSession *sess, Bool is_destroy)
{
	return GF_OK;
}

typedef struct
{
	GF_DownloadManager *dm;
	GF_HMUX_Session hmux;
	GF_DownloadSession *conn, *sess;
	u32 http_log_level;
} UTReuseFixture;

static void ut_reuse_fixture_del(void *data)
{
	UTReuseFixture *f = data;
	//undo the attachment by hand, there is no transport to close
	if (f->sess && (f->sess->hmux_sess == &f->hmux)) {
		gf_list_del_item(f->hmux.sessions, f->sess);
		f->sess->hmux_sess = NULL;
		//the session took the mutex of the HTTP/2 session (non-threaded sessions have none of their own)
		f->sess->mx = NULL;
	}
	if (f->conn) f->conn->hmux_sess = NULL;
	if (f->dm) gf_dm_del(f->dm);
	if (f->hmux.sessions) gf_list_del(f->hmux.sessions);
	if (f->hmux.mx) gf_mx_del(f->hmux.mx);
	gf_log_set_tool_level(GF_LOG_HTTP, (GF_LOG_Level) f->http_log_level);
	gf_free(f);
}

/*creates a session for conn_url that has an HTTP/2 session, as after an h2c upgrade or ALPN h2,
then a session for url, and runs gf_dm_connect() on the latter once.
Returns GF_TRUE if it was attached to the HTTP/2 session of the first one.
There is no network access: a session that opens its own connection fails at once (simulate_no_connection)*/
static Bool ut_reuse_attaches(const char *conn_url, u32 conn_flags, const char *url)
{
	//URL parsing writes into the URL string, pass writable copies
	char conn_buf[64], url_buf[64];
	GF_Err e;
	UTReuseFixture *f;
	snprintf(conn_buf, sizeof(conn_buf), "%s", conn_url);
	snprintf(url_buf, sizeof(url_buf), "%s", url);
	GF_SAFEALLOC(f, UTReuseFixture);
	assert_not_null(f);
	f->http_log_level = gf_log_get_tool_level(GF_LOG_HTTP);
	gf_log_set_tool_level(GF_LOG_HTTP, GF_LOG_QUIET);
	test_defer(ut_reuse_fixture_del, f);

	f->dm = gf_dm_new(NULL);
	assert_not_null(f->dm);
	f->dm->disable_http2 = GF_FALSE;
	f->dm->simulate_no_connection = GF_TRUE;

	f->hmux.sessions = gf_list_new();
	f->hmux.mx = gf_mx_new("ut reuse");
	f->hmux.setup_session = ut_reuse_setup_session;

	f->conn = gf_dm_sess_new(f->dm, conn_buf, UT_REUSE_FLAGS, NULL, NULL, &e);
	assert_not_null(f->conn);
	f->conn->flags |= conn_flags;
	f->conn->hmux_sess = &f->hmux;

	f->sess = gf_dm_sess_new(f->dm, url_buf, UT_REUSE_FLAGS, NULL, NULL, &e);
	assert_not_null(f->sess);
	gf_dm_connect(f->sess);

	if (f->sess->hmux_sess == &f->hmux) return GF_TRUE;
	//not attached: it tried its own connection
	assert_true(f->sess->hmux_sess == NULL);
	assert_equal(f->sess->status, GF_NETIO_STATE_ERROR, "%d");
	return GF_FALSE;
}

#endif

unittest(downloader_reuse_same_scheme)
{
#if defined(GPAC_HAS_HTTP2) && !defined(GPAC_DISABLE_NETWORK)
	// http:// after http:// to the same server and port uses the h2c connection.
	assert_true(ut_reuse_attaches("http://127.0.0.1:8080/a", 0, "http://127.0.0.1:8080/b"));
	// https:// after https:// uses the TLS connection.
	assert_true(ut_reuse_attaches("https://127.0.0.1:8443/a", 0, "https://127.0.0.1:8443/b"));
#else
	test_skip("HTTP/2 or network support disabled");
#endif
}

unittest(downloader_reuse_rejects_other_scheme)
{
#if defined(GPAC_HAS_HTTP2) && !defined(GPAC_DISABLE_NETWORK)
	// https:// must not use the cleartext (h2c) connection of an http:// URL: no TLS, no certificate check.
	assert_false(ut_reuse_attaches("http://127.0.0.1:8080/a", 0, "https://127.0.0.1:8080/b"));
	// http:// does not use the TLS connection of an https:// URL.
	assert_false(ut_reuse_attaches("https://127.0.0.1:8443/a", 0, "http://127.0.0.1:8443/b"));
#else
	test_skip("HTTP/2 or network support disabled");
#endif
}

unittest(downloader_reuse_tls_retry)
{
#if defined(GPAC_HAS_HTTP2) && !defined(GPAC_DISABLE_NETWORK)
	// An http:// session retried over TLS after the server closed the connection
	// (GF_DOWNLOAD_SESSION_SSL_FORCED) is still an http:// session: http:// URLs
	// share its connection as before, https:// URLs do not.
	assert_true(ut_reuse_attaches("http://127.0.0.1:8080/a", GF_DOWNLOAD_SESSION_SSL_FORCED, "http://127.0.0.1:8080/b"));
	assert_false(ut_reuse_attaches("http://127.0.0.1:8080/a", GF_DOWNLOAD_SESSION_SSL_FORCED, "https://127.0.0.1:8080/b"));
#else
	test_skip("HTTP/2 or network support disabled");
#endif
}

unittest(downloader_reuse_rejects_other_server)
{
#if defined(GPAC_HAS_HTTP2) && !defined(GPAC_DISABLE_NETWORK)
	assert_false(ut_reuse_attaches("https://127.0.0.1:8443/a", 0, "https://127.0.0.1:9443/b"));
	assert_false(ut_reuse_attaches("https://127.0.0.1:8443/a", 0, "https://localhost:8443/b"));
#else
	test_skip("HTTP/2 or network support disabled");
#endif
}
