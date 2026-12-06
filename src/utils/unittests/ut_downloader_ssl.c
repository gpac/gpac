#include "tests.h"
#include "../downloader.h"

#if defined(GPAC_HAS_SSL) && !defined(GPAC_DISABLE_NETWORK)

//declared here as in filters/in_rtp.h, the downloader headers do not export it
void *gf_dm_ssl_init(GF_DownloadManager *dm, Bool no_quic);

#if !defined(GPAC_HAS_GNUTLS) && (OPENSSL_VERSION_NUMBER < 0x10100000L)
#define TLS_server_method SSLv23_server_method
#endif

/*test-only CA, a server certificate it issued for DNS:localhost, IP:127.0.0.1 and IP:::1,
and one it issued for DNS:other.example only (EC P-256, valid from 2025-01-01 to 2125-01-01)*/
static const char *ut_ca_pem =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIBazCCARGgAwIBAgIBATAKBggqhkjOPQQDAjAcMRowGAYDVQQDDBFHUEFDIHVu\n"
	"aXQgdGVzdCBDQTAgFw0yNTAxMDEwMDAwMDBaGA8yMTI1MDEwMTAwMDAwMFowHDEa\n"
	"MBgGA1UEAwwRR1BBQyB1bml0IHRlc3QgQ0EwWTATBgcqhkjOPQIBBggqhkjOPQMB\n"
	"BwNCAARb3t2UGDsblfUc4XOcDUx8FXZFr6iQ237CX8trgD+abz8J8WuMA4fuUjY9\n"
	"uCGip1M2mrgZr/tgqL3bTCu0SlJFo0IwQDAPBgNVHRMBAf8EBTADAQH/MA4GA1Ud\n"
	"DwEB/wQEAwICBDAdBgNVHQ4EFgQUnIvpdfH03X7/8LqaUopRJgHWdhowCgYIKoZI\n"
	"zj0EAwIDSAAwRQIhALB6OKvm1KqV7tl9SOsj1j3YZBfs+/eNVbXC7fnAqi1YAiBc\n"
	"gDdDERIatnz1JUsPQcP40Bhjqd9AGw3Uapif9IOxqQ==\n"
	"-----END CERTIFICATE-----\n";

static const char *ut_server_pem =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIBszCCAVmgAwIBAgIBAjAKBggqhkjOPQQDAjAcMRowGAYDVQQDDBFHUEFDIHVu\n"
	"aXQgdGVzdCBDQTAgFw0yNTAxMDEwMDAwMDBaGA8yMTI1MDEwMTAwMDAwMFowFDES\n"
	"MBAGA1UEAwwJbG9jYWxob3N0MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEvA0g\n"
	"d1Njc0cx2xnsUdiEOk0okkOuu71Csn5+0lVoch/+hTD9KOWybK299vhF3OpjvbCd\n"
	"EDIPMFFyRcFizTN5NqOBkTCBjjAJBgNVHRMEAjAAMBMGA1UdJQQMMAoGCCsGAQUF\n"
	"BwMBMCwGA1UdEQQlMCOCCWxvY2FsaG9zdIcEfwAAAYcQAAAAAAAAAAAAAAAAAAAA\n"
	"ATAfBgNVHSMEGDAWgBSci+l18fTdfv/wuppSilEmAdZ2GjAdBgNVHQ4EFgQUanHC\n"
	"jDsBGBN99F2RSQvVCPRclMUwCgYIKoZIzj0EAwIDSAAwRQIgaFlexvIFLtj7h6dq\n"
	"Mki7ykG+u3Y6PCnhDJWvd2SJB/4CIQCw7DnzF+ya1lGKWKDfZEGhD5gCgYCzxfGY\n"
	"y72gEOZ+nQ==\n"
	"-----END CERTIFICATE-----\n";

static const char *ut_server_key =
	"-----BEGIN PRIVATE KEY-----\n"
	"MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQghXX18/SCkWKP8fOf\n"
	"3GWfZ/K1Qsi2jgVCT+dQIl0/jmChRANCAAS8DSB3U2NzRzHbGexR2IQ6TSiSQ667\n"
	"vUKyfn7SVWhyH/6FMP0o5bJsrb32+EXc6mO9sJ0QMg8wUXJFwWLNM3k2\n"
	"-----END PRIVATE KEY-----\n";

static const char *ut_other_pem =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIBoTCCAUegAwIBAgIBAzAKBggqhkjOPQQDAjAcMRowGAYDVQQDDBFHUEFDIHVu\n"
	"aXQgdGVzdCBDQTAgFw0yNTAxMDEwMDAwMDBaGA8yMTI1MDEwMTAwMDAwMFowGDEW\n"
	"MBQGA1UEAwwNb3RoZXIuZXhhbXBsZTBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IA\n"
	"BOzs+2Z9UjT/f40DKPan/P4k5S0I6IhaG9+rXI5Oldggk+gLcZ+iitGdXM48pJBD\n"
	"zRlHdhd9oda2ab9N7kmdxwmjfDB6MAkGA1UdEwQCMAAwEwYDVR0lBAwwCgYIKwYB\n"
	"BQUHAwEwGAYDVR0RBBEwD4INb3RoZXIuZXhhbXBsZTAfBgNVHSMEGDAWgBSci+l1\n"
	"8fTdfv/wuppSilEmAdZ2GjAdBgNVHQ4EFgQU09ce+7UFr94Hwa5s5viIhsovo80w\n"
	"CgYIKoZIzj0EAwIDSAAwRQIhAJb4LAbTetNIjR00vnXnRSnygR+qQswGfehbbmmI\n"
	"qr95AiAFrSvd0GvJgGcz7C+eirFbYvW97mFO2iCRYosasV2arQ==\n"
	"-----END CERTIFICATE-----\n";

static const char *ut_other_key =
	"-----BEGIN PRIVATE KEY-----\n"
	"MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgXqWVl0VCWdkGmuMZ\n"
	"zFeTQfcM+2bEFnTBAmnpByAFhluhRANCAATs7PtmfVI0/3+NAyj2p/z+JOUtCOiI\n"
	"Whvfq1yOTpXYIJPoC3GfoorRnVzOPKSQQ80ZR3YXfaHWtmm/Te5JnccJ\n"
	"-----END PRIVATE KEY-----\n";

typedef struct
{
	GF_DownloadManager dm;
	gf_ssl_ctx_t server_ctx;
	u32 http_log_level;
#ifdef GPAC_HAS_GNUTLS
	//in-memory transport, one buffer per direction
	u8 to_server[16384], to_client[16384];
	u32 to_server_len, to_client_len;
#endif
} UTSSLFixture;

static void ut_ssl_fixture_del(void *data)
{
	UTSSLFixture *f = data;
	gf_log_set_tool_level(GF_LOG_HTTP, (GF_LOG_Level) f->http_log_level);
	gf_ssl_server_context_del(f->dm.ssl_ctx);
	gf_ssl_server_context_del(f->server_ctx);
	gf_mx_del(f->dm.cache_mx);
	gf_free(f);
}

static void ut_reset_broken_cert(void *unused)
{
	gf_opts_set_key("core", "broken-cert", NULL);
}

#ifdef GPAC_HAS_GNUTLS
#include <errno.h>

typedef struct
{
	UTSSLFixture *f;
	gnutls_session_t session;
	Bool is_client;
} UTEndpoint;

static ssize_t ut_push(gnutls_transport_ptr_t ptr, const void *data, size_t size)
{
	UTEndpoint *ep = ptr;
	u8 *buf = ep->is_client ? ep->f->to_server : ep->f->to_client;
	u32 *len = ep->is_client ? &ep->f->to_server_len : &ep->f->to_client_len;
	if (size > sizeof(ep->f->to_server) - *len) {
		gnutls_transport_set_errno(ep->session, EAGAIN);
		return -1;
	}
	memcpy(buf + *len, data, size);
	*len += (u32) size;
	return (ssize_t) size;
}

static ssize_t ut_pull(gnutls_transport_ptr_t ptr, void *data, size_t size)
{
	UTEndpoint *ep = ptr;
	u8 *buf = ep->is_client ? ep->f->to_client : ep->f->to_server;
	u32 *len = ep->is_client ? &ep->f->to_client_len : &ep->f->to_server_len;
	if (!*len) {
		gnutls_transport_set_errno(ep->session, EAGAIN);
		return -1;
	}
	if (size > *len) size = *len;
	memcpy(data, buf, size);
	memmove(buf, buf + size, *len - size);
	*len -= (u32) size;
	return (ssize_t) size;
}
#endif

//server credentials from in-memory PEM, NULL on error
static gf_ssl_ctx_t ut_server_ctx(const char *cert_pem, const char *key_pem)
{
	gf_ssl_ctx_t ctx = NULL;
#ifndef GPAC_HAS_GNUTLS
	BIO *bio = BIO_new_mem_buf(cert_pem, -1);
	X509 *cert = PEM_read_bio_X509(bio, NULL, NULL, NULL);
	BIO_free(bio);
	bio = BIO_new_mem_buf(key_pem, -1);
	EVP_PKEY *key = PEM_read_bio_PrivateKey(bio, NULL, NULL, NULL);
	BIO_free(bio);
	ctx = SSL_CTX_new(TLS_server_method());
	if (ctx && (!cert || !key || (SSL_CTX_use_certificate(ctx, cert)!=1) || (SSL_CTX_use_PrivateKey(ctx, key)!=1))) {
		SSL_CTX_free(ctx);
		ctx = NULL;
	}
	X509_free(cert);
	EVP_PKEY_free(key);
#else
	gnutls_datum_t cert = { (unsigned char *) cert_pem, (unsigned int) strlen(cert_pem) };
	gnutls_datum_t key = { (unsigned char *) key_pem, (unsigned int) strlen(key_pem) };
	if (gnutls_certificate_allocate_credentials(&ctx) < 0) return NULL;
	if (gnutls_certificate_set_x509_key_mem(ctx, &cert, &key, GNUTLS_X509_FMT_PEM) < 0) {
		gnutls_certificate_free_credentials(ctx);
		ctx = NULL;
	}
#endif
	return ctx;
}

//adds the test CA to a client context from gf_dm_ssl_init
static Bool ut_trust_test_ca(gf_ssl_ctx_t ctx)
{
#ifndef GPAC_HAS_GNUTLS
	BIO *bio = BIO_new_mem_buf(ut_ca_pem, -1);
	X509 *ca = PEM_read_bio_X509(bio, NULL, NULL, NULL);
	BIO_free(bio);
	Bool added = (ca && (X509_STORE_add_cert(SSL_CTX_get_cert_store(ctx), ca)==1)) ? GF_TRUE : GF_FALSE;
	X509_free(ca);
	return added;
#else
	gnutls_datum_t ca = { (unsigned char *) ut_ca_pem, (unsigned int) strlen(ut_ca_pem) };
	return (gnutls_certificate_set_x509_trust_mem(ctx, &ca, GNUTLS_X509_FMT_PEM)==1) ? GF_TRUE : GF_FALSE;
#endif
}

//client context from gf_dm_ssl_init (as used by the downloader), trusting the test CA only if trust_ca is set
static UTSSLFixture *ut_ssl_fixture(Bool trust_ca)
{
	UTSSLFixture *f;
	GF_SAFEALLOC(f, UTSSLFixture);
	assert_not_null(f);
	f->dm.cache_mx = gf_mx_new("ut_ssl");
	f->dm.disable_http2 = GF_TRUE;
	//the expected verification failures are logged as errors
	f->http_log_level = gf_log_get_tool_level(GF_LOG_HTTP);
	gf_log_set_tool_level(GF_LOG_HTTP, GF_LOG_QUIET);
	test_defer(ut_ssl_fixture_del, f);

	assert_not_null(gf_dm_ssl_init(&f->dm, GF_TRUE));
	if (trust_ca) assert_true(ut_trust_test_ca(f->dm.ssl_ctx));
	f->server_ctx = ut_server_ctx(ut_server_pem, ut_server_key);
	assert_not_null(f->server_ctx);
	return f;
}

/*runs a TLS handshake in memory against the test server, connecting to host as the downloader does,
then returns the verdict of gf_ssl_check_cert for host*/
static Bool ut_connect_and_check(UTSSLFixture *f, const char *host)
{
	Bool done = GF_FALSE, verified = GF_FALSE;
	u32 i;
#ifndef GPAC_HAS_GNUTLS
	SSL *client = SSL_new(f->dm.ssl_ctx);
	SSL *server = SSL_new(f->server_ctx);
	BIO *client_bio = NULL, *server_bio = NULL;
	if (client && server && gf_ssl_set_peer_name(client, host) && BIO_new_bio_pair(&client_bio, 0, &server_bio, 0)) {
		int rc = 0, rs = 0;
		SSL_set_bio(client, client_bio, client_bio);
		SSL_set_bio(server, server_bio, server_bio);
		SSL_set_connect_state(client);
		SSL_set_accept_state(server);
		for (i=0; (i<20) && ((rc!=1) || (rs!=1)); i++) {
			if (rc!=1) rc = SSL_do_handshake(client);
			if (rs!=1) rs = SSL_do_handshake(server);
		}
		done = ((rc==1) && (rs==1)) ? GF_TRUE : GF_FALSE;
		if (done) verified = gf_ssl_check_cert(client, host);
	}
	SSL_free(client);
	SSL_free(server);
#else
	UTEndpoint c = {f, NULL, GF_TRUE}, s = {f, NULL, GF_FALSE};
	f->to_server_len = f->to_client_len = 0;
	if (!gnutls_init(&c.session, GNUTLS_CLIENT|GNUTLS_NONBLOCK) && !gnutls_init(&s.session, GNUTLS_SERVER|GNUTLS_NONBLOCK)) {
		int rc = GNUTLS_E_AGAIN, rs = GNUTLS_E_AGAIN;
		gnutls_priority_set_direct(c.session, "NORMAL", NULL);
		gnutls_priority_set_direct(s.session, "NORMAL", NULL);
		gnutls_credentials_set(c.session, GNUTLS_CRD_CERTIFICATE, f->dm.ssl_ctx);
		gnutls_credentials_set(s.session, GNUTLS_CRD_CERTIFICATE, f->server_ctx);
		gnutls_transport_set_ptr(c.session, &c);
		gnutls_transport_set_ptr(s.session, &s);
		gnutls_transport_set_push_function(c.session, ut_push);
		gnutls_transport_set_pull_function(c.session, ut_pull);
		gnutls_transport_set_push_function(s.session, ut_push);
		gnutls_transport_set_pull_function(s.session, ut_pull);
		for (i=0; (i<20) && (rc || rs); i++) {
			if (rc==GNUTLS_E_AGAIN) rc = gnutls_handshake(c.session);
			if (rs==GNUTLS_E_AGAIN) rs = gnutls_handshake(s.session);
		}
		done = (!rc && !rs) ? GF_TRUE : GF_FALSE;
		if (done) verified = gf_ssl_check_cert(c.session, host);
	}
	if (c.session) gnutls_deinit(c.session);
	if (s.session) gnutls_deinit(s.session);
#endif
	//certificate errors do not abort the handshake, gf_ssl_check_cert is the only gate
	assert_true(done);
	return verified;
}

typedef struct
{
	GF_DownloadManager *dm;
	GF_Socket *listener, *conn;
	gf_ssl_ctx_t server_ctx;
	gf_ssl_sess_t server;
	u32 http_log_level;
} UTHTTPSFixture;

static void ut_https_fixture_del(void *data)
{
	UTHTTPSFixture *h = data;
	//also deletes the download session and the client context
	if (h->dm) gf_dm_del(h->dm);
#ifndef GPAC_HAS_GNUTLS
	if (h->server) SSL_free(h->server);
#else
	if (h->server) gnutls_deinit(h->server);
#endif
	if (h->server_ctx) gf_ssl_server_context_del(h->server_ctx);
	if (h->conn) gf_sk_del(h->conn);
	if (h->listener) gf_sk_del(h->listener);
	gf_log_set_tool_level(GF_LOG_HTTP, (GF_LOG_Level) h->http_log_level);
	gf_free(h);
}

/*fetches https://127.0.0.1:port/ut with a downloader session (gf_dm_sess_new, non-blocking) from a TLS server
run here on 127.0.0.1 with the given certificate, alternating client and server steps.
Returns GF_TRUE if the server received the request, and the last session status in client_err*/
static Bool ut_https_request(const char *cert_pem, const char *key_pem, GF_Err *client_err)
{
	char url[64], req[4];
	u16 port = 0;
	u32 i, req_len = 0;
	Bool handshake_done = GF_FALSE;
	GF_Err e = GF_OK;
	UTHTTPSFixture *h;
	GF_SAFEALLOC(h, UTHTTPSFixture);
	assert_not_null(h);
	h->http_log_level = gf_log_get_tool_level(GF_LOG_HTTP);
	gf_log_set_tool_level(GF_LOG_HTTP, GF_LOG_QUIET);
	test_defer(ut_https_fixture_del, h);

	h->server_ctx = ut_server_ctx(cert_pem, key_pem);
	assert_not_null(h->server_ctx);
	h->listener = gf_sk_new(GF_SOCK_TYPE_TCP);
	assert_not_null(h->listener);
	/*gf_sk_bind cannot pick a free port (port 0), try ports derived from the clock.
	Without an interface it binds all interfaces, as the HTTP and RTSP server filters do;
	the test server accepts a single connection*/
	for (i=0; i<20; i++) {
		port = 20000 + (u16) ((gf_sys_clock_high_res() + i*7919) % 40000);
		e = gf_sk_bind(h->listener, NULL, port, "127.0.0.1", 0, 0);
		if (!e) e = gf_sk_listen(h->listener, 1);
		if (!e) break;
		gf_sk_del(h->listener);
		h->listener = gf_sk_new(GF_SOCK_TYPE_TCP);
		assert_not_null(h->listener);
	}
	assert_equal(e, GF_OK, "%d");
	gf_sk_set_block_mode(h->listener, GF_TRUE);

	h->dm = gf_dm_new(NULL);
	assert_not_null(h->dm);
	assert_not_null(gf_dm_ssl_init(h->dm, GF_TRUE));
	assert_true(ut_trust_test_ca(h->dm->ssl_ctx));
	snprintf(url, sizeof(url), "https://127.0.0.1:%u/ut", port);
	GF_DownloadSession *sess = gf_dm_sess_new(h->dm, url, GF_NETIO_SESSION_NOT_THREADED|GF_NETIO_SESSION_NOT_CACHED|GF_NETIO_SESSION_NO_BLOCK, NULL, NULL, &e);
	assert_not_null(sess);

	//until the server got the start of the request or the session failed
	for (i=0; (i<2000) && (req_len<4); i++) {
		e = gf_dm_sess_process(sess);
		if ((e != GF_OK) && (e != GF_IP_NETWORK_EMPTY)) break;

		if (!h->conn) {
			if (gf_sk_accept(h->listener, &h->conn) != GF_OK) h->conn = NULL;
			if (!h->conn) {
				gf_sleep(1);
				continue;
			}
			gf_sk_set_block_mode(h->conn, GF_TRUE);
#ifndef GPAC_HAS_GNUTLS
			h->server = SSL_new(h->server_ctx);
			assert_not_null(h->server);
			SSL_set_fd(h->server, gf_sk_get_handle(h->conn));
#else
			int ret = gnutls_init(&h->server, GNUTLS_SERVER|GNUTLS_NONBLOCK);
			assert_equal(ret, 0, "%d");
			gnutls_priority_set_direct(h->server, "NORMAL", NULL);
			gnutls_credentials_set(h->server, GNUTLS_CRD_CERTIFICATE, h->server_ctx);
			gnutls_transport_set_int(h->server, gf_sk_get_handle(h->conn));
#endif
		} else if (!handshake_done) {
#ifndef GPAC_HAS_GNUTLS
			handshake_done = (SSL_accept(h->server)==1) ? GF_TRUE : GF_FALSE;
#else
			handshake_done = (gnutls_handshake(h->server)==0) ? GF_TRUE : GF_FALSE;
#endif
		} else {
#ifndef GPAC_HAS_GNUTLS
			int read = SSL_read(h->server, req+req_len, 4-req_len);
#else
			int read = (int) gnutls_record_recv(h->server, req+req_len, 4-req_len);
#endif
			if (read>0) req_len += (u32) read;
		}
		gf_sleep(1);
	}
	*client_err = e;
	return ((req_len==4) && !memcmp(req, "GET ", 4)) ? GF_TRUE : GF_FALSE;
}

unittest(ssl_check_cert_dns_name)
{
	UTSSLFixture *f = ut_ssl_fixture(GF_TRUE);
	assert_true(ut_connect_and_check(f, "localhost"));
	assert_true(ut_connect_and_check(f, "LocalHost"));
	assert_true(ut_connect_and_check(f, "localhost."));
	//CA-valid certificate issued for another name
	assert_false(ut_connect_and_check(f, "other.example"));
	assert_false(ut_connect_and_check(f, "www.localhost"));
}

unittest(ssl_check_cert_ip_address)
{
	UTSSLFixture *f = ut_ssl_fixture(GF_TRUE);
	assert_true(ut_connect_and_check(f, "127.0.0.1"));
	assert_false(ut_connect_and_check(f, "127.0.0.2"));
	//URL form of IPv6 literals
	assert_true(ut_connect_and_check(f, "[::1]"));
	assert_false(ut_connect_and_check(f, "[::2]"));
}

unittest(ssl_check_cert_untrusted_chain)
{
	UTSSLFixture *f = ut_ssl_fixture(GF_FALSE);
	assert_false(ut_connect_and_check(f, "localhost"));
}

unittest(ssl_check_cert_no_server_name)
{
	UTSSLFixture *f = ut_ssl_fixture(GF_TRUE);
	//without a name the server identity cannot be checked
	assert_false(ut_connect_and_check(f, NULL));
	assert_false(ut_connect_and_check(f, ""));
}

//the downloader checks the name at connection time: no request reaches a server whose certificate is for another name
unittest(ssl_download_rejects_other_server_name)
{
	GF_Err e;
	//control: the other.example certificate is valid for other.example, only its name differs
	UTSSLFixture *f = ut_ssl_fixture(GF_TRUE);
	gf_ssl_server_context_del(f->server_ctx);
	f->server_ctx = ut_server_ctx(ut_other_pem, ut_other_key);
	assert_not_null(f->server_ctx);
	assert_true(ut_connect_and_check(f, "other.example"));
	//certificate issued for 127.0.0.1: the request is sent
	assert_true(ut_https_request(ut_server_pem, ut_server_key, &e));
	//certificate from the same CA, issued for other.example: the session fails before sending anything
	assert_false(ut_https_request(ut_other_pem, ut_other_key, &e));
	assert_equal(e, GF_AUTHENTICATION_FAILURE, "%d");
}

unittest(ssl_check_cert_broken_cert_option)
{
	UTSSLFixture *f = ut_ssl_fixture(GF_TRUE);
	gf_opts_set_key("core", "broken-cert", "yes");
	test_defer(ut_reset_broken_cert, NULL);
	assert_true(ut_connect_and_check(f, "other.example"));
}

#else
unittest_disabled(ssl_check_cert_dns_name, "TLS or network support disabled")
unittest_disabled(ssl_check_cert_ip_address, "TLS or network support disabled")
unittest_disabled(ssl_check_cert_untrusted_chain, "TLS or network support disabled")
unittest_disabled(ssl_check_cert_no_server_name, "TLS or network support disabled")
unittest_disabled(ssl_download_rejects_other_server_name, "TLS or network support disabled")
unittest_disabled(ssl_check_cert_broken_cert_option, "TLS or network support disabled")
#endif
