/*
 *					GPAC Multimedia Framework
 *
 *			Authors: Jean Le Feuvre
 *			Copyright (c) Telecom ParisTech 2005-2026
 *					All rights reserved
 *
 *  This file is part of GPAC / downloader sub-project
 *
 *  GPAC is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU Lesser General Public License as published by
 *  the Free Software Foundation; either version 2, or (at your option)
 *  any later version.
 *
 *  GPAC is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU Lesser General Public License for more details.
 *
 *  You should have received a copy of the GNU Lesser General Public
 *  License along with this library; see the file COPYING.  If not, write to
 *  the Free Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
 *
 */

#include "downloader.h"

#ifndef GPAC_DISABLE_NETWORK

#ifdef GPAC_HAS_HTTP2
#include <nghttp2/nghttp2.h>
#endif

#ifdef GPAC_HAS_NGTCP2
#include <ngtcp2/ngtcp2_crypto.h>
#ifdef GPAC_HAS_GNUTLS
#include <ngtcp2/ngtcp2_crypto_gnutls.h>
#else
#include <ngtcp2/ngtcp2_crypto_ossl.h>
#endif
#endif

#ifdef GPAC_HAS_SSL

#ifndef GPAC_HAS_GNUTLS
static void init_prng (void)
{
	char namebuf[256];
	const char *random_file;

	if (RAND_status ()) return;

	namebuf[0] = '\0';
	random_file = RAND_file_name (namebuf, sizeof (namebuf));

	if (random_file && *random_file)
		RAND_load_file(random_file, 16384);

	if (RAND_status ()) return;
}

/* NPN TLS extension client callback. We check that server advertised
   the HTTP/2 protocol the nghttp2 library supports. If not, exit
   the program. */
static int ssl_select_next_proto_cb(SSL *ssl , unsigned char **out,
                                unsigned char *outlen, const unsigned char *in,
                                unsigned int inlen, void *arg)
{
#ifdef GPAC_HAS_HTTP2
	if (nghttp2_select_next_protocol(out, outlen, in, inlen) <= 0) {
		GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTP/2] Server did not advertise " NGHTTP2_PROTO_VERSION_ID));
	}
#endif
	return SSL_TLSEXT_ERR_OK;
}

#endif

static Bool _ssl_is_initialized = GF_FALSE;

/*!
 * initialize the SSL library once for all download managers
\return GF_FALSE if everyhing is OK, GF_TRUE otherwise
 */
Bool gf_ssl_init_lib()
{
	if (_ssl_is_initialized)
		return GF_FALSE;
	GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPS] Initializing SSL library...\n"));
#ifndef GPAC_HAS_GNUTLS //openssl
	init_prng();
	if (RAND_status() != 1) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPS] Error while initializing Random Number generator, failed to init SSL !\n"));
		return GF_TRUE;
	}

	/* per https://www.openssl.org/docs/man1.1.0/ssl/OPENSSL_init_ssl.html
	** As of version 1.1.0 OpenSSL will automatically allocate all resources that it needs so no explicit initialisation is required.
	** Similarly it will also automatically deinitialise as required.
	*/
#if OPENSSL_VERSION_NUMBER < 0x10100000L
	SSL_library_init();
	SSL_load_error_strings();
	SSLeay_add_all_algorithms();
	SSLeay_add_ssl_algorithms();
#endif

#else //gnutls

	if (gnutls_global_init() != GNUTLS_E_SUCCESS) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPS] Failed to init GnuTLS!\n"));
		return GF_TRUE;
	}

#endif

	_ssl_is_initialized = GF_TRUE;
	GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPS] Initialization of SSL library complete.\n"));
	return GF_FALSE;
}

#ifndef GPAC_DISABLE_LOG

#ifndef GPAC_HAS_GNUTLS
static const char *tls_rt_get_name(int type)
{
	switch(type) {
#ifdef SSL3_RT_HEADER
	case SSL3_RT_HEADER: return "TLS header";
#endif
	case SSL3_RT_CHANGE_CIPHER_SPEC: return "TLS change cipher";
	case SSL3_RT_ALERT: return "TLS alert";
	case SSL3_RT_HANDSHAKE: return "TLS handshake";
	case SSL3_RT_APPLICATION_DATA: return "TLS app data";
	default: return "TLS Unknown";
	}
}

static const char *ssl_msg_get_name(int version, int msg)
{
#ifdef SSL_CTRL_SET_MSG_CALLBACK

#ifdef SSL2_VERSION_MAJOR
	if (version == SSL2_VERSION_MAJOR) {
		switch(msg) {
		case SSL2_MT_ERROR: return "Error";
		case SSL2_MT_CLIENT_HELLO: return "Client hello";
		case SSL2_MT_CLIENT_MASTER_KEY: return "Client key";
		case SSL2_MT_CLIENT_FINISHED: return "Client finished";
		case SSL2_MT_SERVER_HELLO: return "Server hello";
		case SSL2_MT_SERVER_VERIFY: return "Server verify";
		case SSL2_MT_SERVER_FINISHED: return "Server finished";
		case SSL2_MT_REQUEST_CERTIFICATE: return "Request CERT";
		case SSL2_MT_CLIENT_CERTIFICATE: return "Client CERT";
		}
	} else
#endif
	if (version == SSL3_VERSION_MAJOR) {
		switch(msg) {
		case SSL3_MT_HELLO_REQUEST: return "Hello request";
		case SSL3_MT_CLIENT_HELLO: return "Client hello";
		case SSL3_MT_SERVER_HELLO: return "Server hello";
	#ifdef SSL3_MT_NEWSESSION_TICKET
		case SSL3_MT_NEWSESSION_TICKET: return "Newsession Ticket";
	#endif
		case SSL3_MT_CERTIFICATE: return "Certificate";
		case SSL3_MT_SERVER_KEY_EXCHANGE: return "Server key exchange";
		case SSL3_MT_CLIENT_KEY_EXCHANGE: return "Client key exchange";
		case SSL3_MT_CERTIFICATE_REQUEST: return "Request CERT";
		case SSL3_MT_SERVER_DONE: return "Server finished";
		case SSL3_MT_CERTIFICATE_VERIFY: return "CERT verify";
		case SSL3_MT_FINISHED: return "Finished";
#ifdef SSL3_MT_CERTIFICATE_STATUS
		case SSL3_MT_CERTIFICATE_STATUS: return "Certificate Status";
#endif
#ifdef SSL3_MT_ENCRYPTED_EXTENSIONS
		case SSL3_MT_ENCRYPTED_EXTENSIONS: return "Encrypted Extensions";
#endif
#ifdef SSL3_MT_SUPPLEMENTAL_DATA
		case SSL3_MT_SUPPLEMENTAL_DATA: return "Supplemental data";
#endif
#ifdef SSL3_MT_END_OF_EARLY_DATA
		case SSL3_MT_END_OF_EARLY_DATA: return "End of early data";
#endif
#ifdef SSL3_MT_KEY_UPDATE
		case SSL3_MT_KEY_UPDATE: return "Key update";
#endif
#ifdef SSL3_MT_NEXT_PROTO
		case SSL3_MT_NEXT_PROTO: return "Next protocol";
#endif
#ifdef SSL3_MT_MESSAGE_HASH
		case SSL3_MT_MESSAGE_HASH: return "Message hash";
#endif
		}
	}
#endif
	return "Unknown";
}

static void ssl_on_log(int write_p, int version, int content_type, const void *buf, size_t len, SSL *ssl, void *udat)
{
	const char *msg_name, *tls_rt_name;
	int msg_type;
	char szUnknown[32];
	const char *szVersion = NULL;

	if (!version) return;
#ifdef SSL3_RT_INNER_CONTENT_TYPE
	if (content_type == SSL3_RT_INNER_CONTENT_TYPE) return;
#endif

	switch (version) {
#ifdef SSL2_VERSION
	case SSL2_VERSION: szVersion = "SSLv2"; break;
#endif
#ifdef SSL3_VERSION
	case SSL3_VERSION: szVersion = "SSLv3"; break;
#endif
	case TLS1_VERSION: szVersion = "TLSv1.0"; break;
#ifdef TLS1_1_VERSION
	case TLS1_1_VERSION: szVersion = "TLSv1.1"; break;
#endif
#ifdef TLS1_2_VERSION
	case TLS1_2_VERSION: szVersion = "TLSv1.2"; break;
#endif
#ifdef TLS1_3_VERSION
	case TLS1_3_VERSION: szVersion = "TLSv1.3"; break;
#endif
	case 0: break;
	default:
		snprintf(szUnknown, 31, "(%x)", version);
		szVersion = szUnknown;
		break;
	}
	version >>= 8;
	if ((version == SSL3_VERSION_MAJOR) && content_type)
		tls_rt_name = tls_rt_get_name(content_type);
	else
		tls_rt_name = "";

	if (content_type == SSL3_RT_CHANGE_CIPHER_SPEC) {
		msg_type = *(char *)buf;
		msg_name = "Change cipher spec";
	} else if (content_type == SSL3_RT_ALERT) {
		msg_type = (((char *)buf)[0] << 8) + ((char *)buf)[1];
		msg_name = SSL_alert_desc_string_long(msg_type);
	} else {
		msg_type = *(char *)buf;
		msg_name = ssl_msg_get_name(version, msg_type);
	}
	GF_LOG(GF_LOG_DEBUG, GF_LOG_NETWORK, ("[%s] %s %s (%d)\n", szVersion, tls_rt_name, msg_name, msg_type));
}

#else // end openssl

static void gnutls_log_callback(int level, const char* str) {
    // Map GnuTLS levels to GPAC levels
    // GnuTLS levels 0-9 (0 is least verbose, 9 is most)
    GF_LOG(GF_LOG_DEBUG, GF_LOG_NETWORK, ("[GnuTLS] %d: %s", level, str));
}

#endif // gnutls

#endif //GPAC_DISABLE_LOG

#ifndef GPAC_HAS_GNUTLS
static char ALPN_PROTOS[20];
#else
#ifdef GPAC_HAS_HTTP2
static const gnutls_datum_t alpn_h2 = { (unsigned char *)"h2", 2 };
#endif
#ifdef GPAC_HAS_NGTCP2
static const gnutls_datum_t alpn_h3 = { (unsigned char *)"h3", 2 };
#endif
static gnutls_datum_t alpn_protos[2];
static u32 alpn_count = 0;
#endif

void *gf_dm_ssl_init(GF_DownloadManager *dm, Bool no_quic) {

#ifndef GPAC_HAS_GNUTLS
#if OPENSSL_VERSION_NUMBER > 0x00909000
	const
#endif
	SSL_METHOD *meth;
#endif

	if (!dm) return NULL;

	gf_mx_p(dm->cache_mx);
	/* The SSL has already been initialized. */
	if (dm->ssl_ctx) {
		gf_mx_v(dm->cache_mx);
		return dm->ssl_ctx;
	}
	/* Init the PRNG.  If that fails, bail out.  */
	if (gf_ssl_init_lib()) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPS] Failed to properly initialize SSL library\n"));
		goto error;
	}


#ifndef GPAC_HAS_GNUTLS // openssl
#if OPENSSL_VERSION_NUMBER < 0x10100000L
	meth = SSLv23_client_method();
#else
	meth = TLS_client_method();
#endif

	dm->ssl_ctx = SSL_CTX_new(meth);
	if (!dm->ssl_ctx) goto error;
	SSL_CTX_set_options(dm->ssl_ctx, SSL_OP_ALL);
	SSL_CTX_set_default_verify_paths(dm->ssl_ctx);
	SSL_CTX_load_verify_locations (dm->ssl_ctx, NULL, NULL);
	/* SSL_VERIFY_NONE instructs OpenSSL not to abort SSL_connect if the
	 certificate is invalid.  We verify the certificate separately in
	 ssl_check_certificate, which provides much better diagnostics
	 than examining the error stack after a failed SSL_connect.  */
	SSL_CTX_set_verify(dm->ssl_ctx, SSL_VERIFY_NONE, NULL);

#else

	int ret = gnutls_certificate_allocate_credentials(&dm->ssl_ctx);
	if (ret < 0) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_CORE, ("[SSL] Unable to create GnuTLS credentials: %s\n", gnutls_strerror(ret)));
		goto error;
	}
	alpn_count = 0;

#endif

	if (!gf_opts_get_bool("core", "broken-cert")) {

		const char* ca_bundle = gf_opts_get_key("core", "ca-bundle");

		if (ca_bundle && gf_file_exists(ca_bundle)) {
#ifndef GPAC_HAS_GNUTLS // openssl
			SSL_CTX_load_verify_locations(dm->ssl_ctx, ca_bundle, NULL);
#else
			gnutls_certificate_set_x509_trust_file(dm->ssl_ctx, ca_bundle, GNUTLS_X509_FMT_PEM);
#endif
			GF_LOG(GF_LOG_DEBUG, GF_LOG_CORE, ("[SSL] Using CA bundle at %s\n", ca_bundle));
		}
		else {

#ifndef GPAC_HAS_GNUTLS // openssl

			const char* ossl_bundle = X509_get_default_cert_file_env();
			ossl_bundle = getenv(ossl_bundle);
			if (!ossl_bundle)
				ossl_bundle = X509_get_default_cert_file();

			GF_LOG(GF_LOG_DEBUG, GF_LOG_CORE, ("[SSL] OpenSSL CA bundle location: %s\n", ossl_bundle));

			if (!ossl_bundle || !gf_file_exists(ossl_bundle)) {

				const char* ca_bundle_default = gf_opts_get_key("core", "ca-bundle-default");

				if (ca_bundle_default) {
					SSL_CTX_load_verify_locations(dm->ssl_ctx, ca_bundle_default, NULL);
					GF_LOG(GF_LOG_DEBUG, GF_LOG_CORE, ("[SSL] Using default CA bundle at %s\n", ca_bundle_default));
				}
			}

#else // gnutls

			int certnb = gnutls_certificate_set_x509_system_trust(dm->ssl_ctx);
			if (certnb > 0) {
				GF_LOG(GF_LOG_DEBUG, GF_LOG_CORE, ("[SSL] Using system default CA bundle, loaded %d certs\n", certnb));
			}
			else {

				const char* ca_bundle_default = gf_opts_get_key("core", "ca-bundle-default");

				if (ca_bundle_default) {
					gnutls_certificate_set_x509_trust_file(dm->ssl_ctx, ca_bundle_default, GNUTLS_X509_FMT_PEM);
					GF_LOG(GF_LOG_DEBUG, GF_LOG_CORE, ("[SSL] Using default CA bundle at %s\n", ca_bundle_default));
				}


			}
#endif // gnutls

		}
	}


#ifndef GPAC_DISABLE_LOG
	if (gf_log_tool_level_on(GF_LOG_NETWORK, GF_LOG_DEBUG) ) {
#ifndef GPAC_HAS_GNUTLS // openssl
		SSL_CTX_set_msg_callback(dm->ssl_ctx, ssl_on_log);
#else
        gnutls_global_set_log_function(gnutls_log_callback);
        gnutls_global_set_log_level(9);
#endif
	}
#endif

#ifndef GPAC_HAS_GNUTLS // openssl
	ALPN_PROTOS[0] = 0;
#endif

#ifdef GPAC_HAS_HTTP2
	if (!dm->disable_http2) {
#ifndef GPAC_HAS_GNUTLS // openssl
		gf_strcat(ALPN_PROTOS, "\x02h2");
#else
        alpn_protos[alpn_count++] = alpn_h2;
#endif
	}
#endif

	//configure H3
	if (dm->h3_mode && !no_quic) {
#ifdef GPAC_HAS_NGTCP2
#ifndef GPAC_HAS_GNUTLS // openssl
		gf_strcat(ALPN_PROTOS, "\x02h3");
#else // gnutls
		alpn_protos[alpn_count++] = alpn_h3;
#endif // ssl lib

#endif // is quic
	}

#ifndef GPAC_HAS_GNUTLS // openssl
	if (ALPN_PROTOS[0]) {
		SSL_CTX_set_next_proto_select_cb(dm->ssl_ctx, ssl_select_next_proto_cb, NULL);
#if OPENSSL_VERSION_NUMBER >= 0x10002000L
		SSL_CTX_set_alpn_protos(dm->ssl_ctx, ALPN_PROTOS, (u32) strlen(ALPN_PROTOS));
#endif
	}

	/* Since fd_write unconditionally assumes partial writes (and handles them correctly),
	allow them in OpenSSL.  */
	SSL_CTX_set_mode(dm->ssl_ctx, SSL_MODE_ENABLE_PARTIAL_WRITE);
#endif // openssl

	gf_mx_v(dm->cache_mx);
	return dm->ssl_ctx;
error:
	gf_ssl_server_context_del(dm->ssl_ctx);
	dm->ssl_ctx = NULL;
	gf_mx_v(dm->cache_mx);
	return NULL;
}

#ifdef GPAC_HAS_HTTP2
void h2_initialize_session(GF_DownloadSession *sess);
#endif


#if defined(GPAC_HAS_HTTP2) || defined(GPAC_HAS_NGTCP2)

#ifndef GPAC_HAS_GNUTLS // openssl

static unsigned char next_proto_list[256];
static size_t next_proto_list_len;

#ifndef OPENSSL_NO_NEXTPROTONEG
static int next_proto_cb(SSL *ssl, const unsigned char **data, unsigned int *len, void *arg)
{
	if (data && len) {
		*data = next_proto_list;
		*len = (unsigned int)next_proto_list_len;
	}
	return SSL_TLSEXT_ERR_OK;
}
#endif //OPENSSL_NO_NEXTPROTONEG

#if OPENSSL_VERSION_NUMBER >= 0x10002000L
static int alpn_select_proto_cb(SSL *ssl, const unsigned char **out, unsigned char *outlen, const unsigned char *in, unsigned int inlen, void *arg)
{

#ifdef GPAC_HAS_NGTCP2
	ngtcp2_crypto_conn_ref *cref = (ngtcp2_crypto_conn_ref *) SSL_get_app_data(ssl);
	if (cref) {
		const uint8_t *alpn;
		size_t alpnlen;
		// This should be the negotiated version, but we have not set the
		// negotiated version when this callback is called.
		uint32_t version = ngtcp2_conn_get_client_chosen_version( cref->get_conn(cref) );

		switch (version) {
		case NGTCP2_PROTO_VER_V1:
		case NGTCP2_PROTO_VER_V2:
			alpn = "\x2h3";
			alpnlen = 3;
			break;
		default:
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Unexpected quic protocol version %X\n", version ));
			return SSL_TLSEXT_ERR_ALERT_FATAL;
		}
		const unsigned char *p, *end;
		for (p = in, end = in + inlen; p + alpnlen <= end; p += *p + 1) {
			if (!strncmp(alpn, p, alpnlen)) {
				*out = p + 1;
				*outlen = *p;
				return SSL_TLSEXT_ERR_OK;
			}
		}
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Client did not present ALPN %s\n", &alpn[1] ));
		return SSL_TLSEXT_ERR_ALERT_FATAL;
	}
#endif


#ifdef GPAC_HAS_HTTP2
	int rv = nghttp2_select_next_protocol((unsigned char **)out, outlen, in, inlen);
	if (rv == 1)
		return SSL_TLSEXT_ERR_OK;
#endif
	return SSL_TLSEXT_ERR_NOACK;
}

#endif /* OPENSSL_VERSION_NUMBER >= 0x10002000L */

#endif // openssl

#endif //GPAC_HAS_HTTP2


#if !defined(LIBRESSL_VERSION_NUMBER) && defined(GPAC_HAS_NGTCP2) && !defined(GPAC_HAS_GNUTLS)
int ngq_gen_ticket_cb(SSL *ssl, void *arg)
{
	ngtcp2_crypto_conn_ref *cref = (ngtcp2_crypto_conn_ref *) SSL_get_app_data(ssl);
	if (!cref) return 0;
	int ver = htonl(ngtcp2_conn_get_negotiated_version(cref->get_conn(cref) ) );
	if (!SSL_SESSION_set1_ticket_appdata(SSL_get0_session(ssl), &ver, sizeof(ver))) {
		return 0;
	}
	return 1;
}

SSL_TICKET_RETURN ngq_decrypt_ticket_cb(SSL *ssl, SSL_SESSION *session, const unsigned char *keyname, size_t keynamelen, SSL_TICKET_STATUS status, void *arg)
{
	switch (status) {
	case SSL_TICKET_EMPTY:
	case SSL_TICKET_NO_DECRYPT:
		return SSL_TICKET_RETURN_IGNORE_RENEW;
	}

	uint8_t *pver;
	uint32_t ver;
	size_t verlen;

	if (!SSL_SESSION_get0_ticket_appdata(session, (void **) &pver, &verlen) || (verlen != sizeof(ver))) {
		switch (status) {
		case SSL_TICKET_SUCCESS:
			return SSL_TICKET_RETURN_IGNORE;
		case SSL_TICKET_SUCCESS_RENEW:
		default:
			return SSL_TICKET_RETURN_IGNORE_RENEW;
		}
	}
	memcpy(&ver, pver, sizeof(ver));
	ngtcp2_crypto_conn_ref *cref = (ngtcp2_crypto_conn_ref *) SSL_get_app_data(ssl);
	if (!cref) return SSL_TICKET_RETURN_IGNORE_RENEW;

	if (ngtcp2_conn_get_client_chosen_version(cref->get_conn(cref) ) != ntohl(ver)) {
		switch (status) {
		case SSL_TICKET_SUCCESS:
			return SSL_TICKET_RETURN_IGNORE;
		case SSL_TICKET_SUCCESS_RENEW:
		default:
			return SSL_TICKET_RETURN_IGNORE_RENEW;
		}
	}
	switch (status) {
	case SSL_TICKET_SUCCESS:
		return SSL_TICKET_RETURN_USE;
	case SSL_TICKET_SUCCESS_RENEW:
	default:
	return SSL_TICKET_RETURN_USE_RENEW;
	}
}

//TODO: look into 0-RTT ticket support for gnutls with gnutls_db_set_store_function() or gnutls_session_ticket_enable_server()
#endif // !definedLIBRESSL_VERSION_NUMBER) && defined(GPAC_HAS_NGTCP2) && !defined(GPAC_HAS_GNUTLS)



void *gf_ssl_server_context_new(const char *cert, const char *key, Bool for_quic)
{
    gf_ssl_ctx_t ctx;

#ifndef GPAC_HAS_GNUTLS
    const SSL_METHOD *method;
    method = SSLv23_server_method();
#endif

#ifdef GPAC_HAS_QUIC
	if (for_quic) {
#ifndef GPAC_HAS_GNUTLS
		method = TLS_server_method();
#endif
	}
#else
	if (for_quic) return NULL;
#endif

#ifndef GPAC_HAS_GNUTLS // openssl
    ctx = SSL_CTX_new(method);
    if (!ctx) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_CORE, ("Unable to create SSL context\n"));
		ERR_print_errors_fp(stderr);
		return NULL;
    }
#else //gnutls
    int ret = gnutls_certificate_allocate_credentials(&ctx);
    if (ret < 0) {
        GF_LOG(GF_LOG_ERROR, GF_LOG_CORE, ("[SSL] Unable to create GnuTLS credentials: %s\n", gnutls_strerror(ret)));
        return NULL;
    }
#endif //gnutls


#ifndef GPAC_DISABLE_LOG
	if (gf_log_tool_level_on(GF_LOG_NETWORK, GF_LOG_DEBUG) ) {
#ifndef GPAC_HAS_GNUTLS // openssl
		 SSL_CTX_set_msg_callback(ctx, ssl_on_log);
#else
		gnutls_global_set_log_function(gnutls_log_callback);
		gnutls_global_set_log_level(2);
#endif
	}
#endif

	//configure H2 for openssl
#if defined(GPAC_HAS_HTTP2) && !defined(GPAC_HAS_GNUTLS)
	if (!for_quic && !gf_opts_get_bool("core", "no-h2")) {
		next_proto_list[0] = NGHTTP2_PROTO_VERSION_ID_LEN;
		memcpy(&next_proto_list[1], NGHTTP2_PROTO_VERSION_ID, NGHTTP2_PROTO_VERSION_ID_LEN);
		next_proto_list_len = 1 + NGHTTP2_PROTO_VERSION_ID_LEN;
	}
#endif


#ifdef GPAC_HAS_NGTCP2
	if (for_quic) {
#ifndef GPAC_HAS_GNUTLS // openssl
		next_proto_list[next_proto_list_len] = 2;
		memcpy(&next_proto_list[next_proto_list_len+1], "h3", 2);
		next_proto_list_len = 1 + 2;

		SSL_CTX_set_max_early_data(ctx, UINT32_MAX);

		u64 ssl_opts = (SSL_OP_ALL & ~SSL_OP_DONT_INSERT_EMPTY_FRAGMENTS) |
                            SSL_OP_SINGLE_ECDH_USE |
                            SSL_OP_CIPHER_SERVER_PREFERENCE
#ifndef LIBRESSL_VERSION_NUMBER
                            | SSL_OP_NO_ANTI_REPLAY
#endif // !defined(LIBRESSL_VERSION_NUMBER)
		;
		SSL_CTX_set_options(ctx, ssl_opts);

		SSL_CTX_set_mode(ctx, SSL_MODE_RELEASE_BUFFERS);

#ifndef LIBRESSL_VERSION_NUMBER
		SSL_CTX_set_session_ticket_cb(ctx, ngq_gen_ticket_cb, ngq_decrypt_ticket_cb, NULL);
#endif // !defined(LIBRESSL_VERSION_NUMBER)

		SSL_CTX_set_ciphersuites(ctx, "TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256");
		SSL_CTX_set1_groups_list(ctx, "X25519:P-256:P-384:P-521");

#else // GPAC_HAS_GNUTLS
        // GnuTLS: no context-level QUIC setup.
        // ngtcp2_crypto_gnutls_configure_server_session() is called
        // per-session in gf_quic_create_connection() in downloader_ngtcp2.c.
        // The gnutls_certificate_credentials_t ctx already holds cert+key; nothing else needed.

#endif // GPAC_HAS_GNUTLS
	}
#endif


#ifndef GPAC_HAS_GNUTLS // openssl
/*	if (!for_quic)
		SSL_CTX_set_quic_method(ctx, NULL);
*/
#if defined(GPAC_HAS_HTTP2) || defined(GPAC_HAS_NGTCP2)
	if (next_proto_list_len) {
		SSL_CTX_set_next_protos_advertised_cb(ctx, next_proto_cb, NULL);
#if OPENSSL_VERSION_NUMBER >= 0x10002000L
		SSL_CTX_set_alpn_select_cb(ctx, alpn_select_proto_cb, NULL);
#endif // OPENSSL_VERSION_NUMBER >= 0x10002000L
	}
#endif

	SSL_CTX_set_default_verify_paths(ctx);
	SSL_CTX_set_ecdh_auto(ctx, 1);

//	if (SSL_CTX_use_certificate_file(ctx, cert, SSL_FILETYPE_PEM) <= 0) {
	if (SSL_CTX_use_certificate_chain_file(ctx, cert) != 1) {
		ERR_print_errors_fp(stderr);
		SSL_CTX_free(ctx);
		return NULL;
	}
	if (SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) <= 0 ) {
		ERR_print_errors_fp(stderr);
		SSL_CTX_free(ctx);
		return NULL;
	}
	if (SSL_CTX_check_private_key(ctx) != 1) {
		ERR_print_errors_fp(stderr);
		SSL_CTX_free(ctx);
		return NULL;
	}

#else //gnutls

    ret = gnutls_certificate_set_x509_key_file(ctx, cert, key, GNUTLS_X509_FMT_PEM);
    if (ret < 0) {
        GF_LOG(GF_LOG_ERROR, GF_LOG_CORE, ("[SSL] Error loading certificate/key (%s/%s): %s\n", cert, key, gnutls_strerror(ret)));
        gnutls_certificate_free_credentials(ctx);
        return NULL;
    }

#endif


    return (void*)ctx;
}

void gf_ssl_server_context_del(void *ssl_ctx)
{
	if (ssl_ctx) {
#ifdef GPAC_HAS_GNUTLS
		gnutls_certificate_free_credentials((gf_ssl_ctx_t)ssl_ctx);
#else
		SSL_CTX_free((gf_ssl_ctx_t)ssl_ctx);
#endif
	}
}

void *gf_ssl_new(void *ssl_ctx, GF_Socket *client_sock, GF_Err *e)
{

#ifndef GPAC_HAS_GNUTLS //openssl

	SSL *ssl;
	ssl = SSL_new(ssl_ctx);
	if (!ssl) {
		*e = GF_IO_ERR;
		return NULL;
	}

	SSL_set_fd(ssl, gf_sk_get_handle(client_sock) );
	if (SSL_accept(ssl) <= 0) {
		if (gf_log_tool_level_on(GF_LOG_NETWORK, GF_LOG_DEBUG)) {
			//this one crashes /exits on windows, only use if debug level
			ERR_print_errors_fp(stderr);
		} else {
			ERR_print_errors_fp(stderr);
			GF_LOG(GF_LOG_WARNING, GF_LOG_NETWORK, ("[SSL] Accept failure\n"));
		}
		SSL_shutdown(ssl);
        SSL_free(ssl);
		*e = GF_AUTHENTICATION_FAILURE;
		return NULL;
	}

#else // gnutls

    gnutls_session_t ssl;

    // Initialize session as a SERVER
    int ret = gnutls_init(&ssl, GNUTLS_SERVER);

	if (ret < 0) {
        GF_LOG(GF_LOG_ERROR, GF_LOG_CORE, ("[SSL] Error initializing server session: %s\n", gnutls_strerror(ret)));
		*e = GF_IO_ERR;
        return NULL;
    }

    gnutls_priority_set_direct(ssl, "NORMAL", NULL);
    gnutls_credentials_set(ssl, GNUTLS_CRD_CERTIFICATE, (gnutls_certificate_credentials_t)ssl_ctx);

    gnutls_datum_t _alpn_protos[2];
    u32 _alpn_count = 0;

#ifdef GPAC_HAS_HTTP2
    if (!gf_opts_get_bool("core", "no-h2")) {
        _alpn_protos[_alpn_count++] = alpn_h2;
    }
#endif
#ifdef GPAC_HAS_NGTCP2
    if (!gf_opts_get_bool("core", "no-h3")) {
        _alpn_protos[_alpn_count++] = alpn_h3;
    }
#endif

    ret = gnutls_alpn_set_protocols(ssl, _alpn_protos, _alpn_count, 0);
    GF_LOG(GF_LOG_DEBUG, GF_LOG_NETWORK, ("[SSL] server set %d alpn protocols retuned: %s\n", _alpn_count, gnutls_strerror(ret)));

    gnutls_transport_set_int(ssl, gf_sk_get_handle(client_sock));
    do {
        ret = gnutls_handshake(ssl);
    } while (ret == GNUTLS_E_INTERRUPTED || ret == GNUTLS_E_AGAIN);

    if (ret < 0) {
        GF_LOG(GF_LOG_WARNING, GF_LOG_NETWORK, ("[SSL] Accept/Handshake failure: %s\n", gnutls_strerror(ret)));
        gnutls_deinit(ssl);
        *e = GF_AUTHENTICATION_FAILURE;
        return NULL;
    }

#endif //gnutls

	*e = GF_OK;
	return (void*)ssl;
}

void gf_ssl_shutdown(void *ssl) {
    if (ssl) {
#ifdef GPAC_HAS_GNUTLS
        gnutls_bye(ssl, GNUTLS_SHUT_WR);
        gnutls_deinit(ssl);
#else
        SSL_shutdown(ssl);
        SSL_free(ssl);
#endif
    }
}

void gf_ssl_free_ctx(gf_ssl_ctx_t ssl_ctx) {
    if (ssl_ctx) {
#ifdef GPAC_HAS_GNUTLS
        gnutls_certificate_free_credentials(ssl_ctx);
#else
        SSL_CTX_free(ssl_ctx);
#endif
    }
}

//name the server certificate must match: IPv6 address without the URL brackets, host name without a trailing dot
static const char *ssl_peer_name(const char *server_name, char *buf, u32 buf_size)
{
	u32 start = 0, len = server_name ? (u32) strlen(server_name) : 0;
	if ((len>2) && (server_name[0]=='[') && (server_name[len-1]==']')) {
		start = 1;
		len -= 2;
	} else if ((len>1) && (server_name[len-1]=='.')) {
		len -= 1;
	} else {
		return server_name;
	}
	if (len >= buf_size) return server_name;
	memcpy(buf, server_name+start, len);
	buf[len] = 0;
	return buf;
}

#ifndef GPAC_HAS_GNUTLS //openssl
/*sets the identity the server certificate must match, before the handshake (RFC 6125):
an IP address literal is matched against the certificate IP addresses, any other name against its DNS names.
A mismatch is then reported by SSL_get_verify_result in gf_ssl_check_cert.
Without a name nothing is set (picoquic verifies the server itself) and gf_ssl_check_cert fails.
Returns GF_FALSE if the name could not be set*/
Bool gf_ssl_set_peer_name(void *ssl, const char *server_name)
{
	char buf[256];
	const char *name = ssl_peer_name(server_name, buf, sizeof(buf));
	if (!ssl || !name || !name[0]) return GF_TRUE;

	X509_VERIFY_PARAM *param = SSL_get0_param(ssl);
	X509_VERIFY_PARAM_set_hostflags(param, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
	//returns 0 if name is not an IP address literal
	if (X509_VERIFY_PARAM_set1_ip_asc(param, name)) return GF_TRUE;
	return X509_VERIFY_PARAM_set1_host(param, name, 0) ? GF_TRUE : GF_FALSE;
}
#endif

Bool gf_ssl_check_cert(void *ssl, const char *server_name)
{
	char buf[256];
	//without a name the server identity cannot be checked, and the check fails
	if (!server_name) server_name = "";
	const char *name = ssl_peer_name(server_name, buf, sizeof(buf));
#ifndef GPAC_HAS_GNUTLS //openssl
	//covers the name set by gf_ssl_set_peer_name
	long vresult = SSL_get_verify_result(ssl);
	//X509_V_OK is also returned when the server sent no certificate (or for a resumed session, not used here)
	if ((vresult == X509_V_OK) && !SSL_get_peer_cert_chain(ssl)) vresult = X509_V_ERR_UNSPECIFIED;
	if ((vresult == X509_V_OK) && !name[0]) vresult = X509_V_ERR_HOSTNAME_MISMATCH;
#else
	u32 vresult;
	//checks the chain and that the certificate was issued for name (DNS name or IP address)
	if (!name[0]) vresult = GNUTLS_CERT_INVALID | GNUTLS_CERT_UNEXPECTED_OWNER;
	else if (gnutls_certificate_verify_peers3(ssl, name, &vresult) < 0) vresult = GNUTLS_CERT_INVALID;
#endif

	Bool success = (vresult == 0);

	if (!success) {
		int level = GF_LOG_ERROR;
		if (gf_opts_get_bool("core", "broken-cert")) {
			success = GF_TRUE;
			level = GF_LOG_WARNING;
		}

#ifndef GPAC_HAS_GNUTLS //openssl
		GF_LOG(level, GF_LOG_HTTP, ("[SSL] Certificate verification failed for domain %s: %s. %s\n", server_name, X509_verify_cert_error_string(vresult), (level == GF_LOG_ERROR ? "Use -broken-cert to bypass." : "")));
#else
		gnutls_datum_t out;
		gnutls_certificate_verification_status_print(vresult, GNUTLS_CRT_X509, &out, 0);

		GF_LOG(level, GF_LOG_HTTP, ("[SSL] Certificate verification failed for %s: %s. %s\n", server_name, out.data, (level == GF_LOG_ERROR ? "Use -broken-cert to bypass." : "")));

		gnutls_free(out.data);
#endif

	}

	return success;
}

GF_Err gf_ssl_write(GF_DownloadSession *sess, const u8 *buffer, u32 size, u32 *written)
{
#ifndef GPAC_HAS_GNUTLS //openssl

	u32 idx=0;
	s32 nb_tls_blocks = size/16000;
	*written = 0;
	while (nb_tls_blocks>=0) {
		s32 len, to_write = 16000;
		if (nb_tls_blocks==0)
			to_write = size - idx*16000;

		len = SSL_write(sess->ssl, buffer + idx*16000, to_write);
		nb_tls_blocks--;
		idx++;

		if (len != to_write) {
			if (sess->flags & GF_NETIO_SESSION_NO_BLOCK) {
				int err = SSL_get_error(sess->ssl, len);
				if ((err==SSL_ERROR_WANT_READ) || (err==SSL_ERROR_WANT_WRITE)) {
					return GF_IP_NETWORK_EMPTY;
				}
				if (err==SSL_ERROR_SSL) {
					char msg[1024];
					SSL_load_error_strings();
					ERR_error_string_n(ERR_get_error(), msg, 1023);
					msg[1023]=0;
					GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Cannot send, error %s\n", msg));
				}
			}
			return GF_IP_NETWORK_FAILURE;
		}
		*written += to_write;
	}

#else

	*written = 0;
	while (*written < size) {
		ssize_t ret = gnutls_record_send(sess->ssl, buffer + *written, size - *written);
		if (ret < 0) {
			if ((ret == GNUTLS_E_AGAIN) || (ret == GNUTLS_E_INTERRUPTED)) {
				// non-blocking: caller keeps the remainder and retries from buffer + *written, which is what GnuTLS requires after E_AGAIN
				if (sess->flags & GF_NETIO_SESSION_NO_BLOCK)
					return GF_IP_NETWORK_EMPTY;
				if (ret == GNUTLS_E_AGAIN)
					gf_sk_select(sess->sock, GF_SK_SELECT_WRITE);
				continue;
			}
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Cannot send, error %s\n", gnutls_strerror((int)ret)));
			return GF_IP_NETWORK_FAILURE;
		}
		*written += (u32)ret;
	}

#endif

	return GF_OK;
}

GF_Err gf_ssl_read_data(GF_DownloadSession *sess, char *data, u32 data_size, u32 *out_read)
{
	s32 size;
	GF_Err e;

	//receive on null buffer (select only, check if data available)
	e = gf_sk_receive(sess->sock, NULL, 0, NULL);

	//empty and no pending bytes in SSL, network empty
#ifndef GPAC_HAS_GNUTLS

	if ((e==GF_IP_NETWORK_EMPTY) &&
#if 1
		!SSL_pending(sess->ssl)
#else
		//no support for SSL_has_pending in old libSSL and same result can be achieved with SSL_pending
		!SSL_has_pending(sess->ssl)
#endif
	) {
		return GF_NOT_READY;
	}

	size = SSL_read(sess->ssl, data, data_size);

	if (size < 0) {
		int err = SSL_get_error(sess->ssl, size);
		if (err==SSL_ERROR_SSL) {
			char msg[1024];
			SSL_load_error_strings();
			ERR_error_string_n(ERR_get_error(), msg, 1023);
			msg[1023]=0;
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Cannot read, error %s\n", msg));
			e = GF_IO_ERR;
		} else {
			e = gf_sk_probe(sess->sock);
		}
	}

#else

	if ( (e==GF_IP_NETWORK_EMPTY) && !gnutls_record_check_pending(sess->ssl) ) {
		return GF_NOT_READY;
	}

	size = gnutls_record_recv(sess->ssl, data, data_size);
	if (size < 0) {

		if (size == GNUTLS_E_AGAIN || size == GNUTLS_E_INTERRUPTED) {
			return GF_IP_NETWORK_EMPTY;
		}

		if (!gnutls_error_is_fatal(size)) {
			// warning alert or similar, session still usable
			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[SSL] Non-fatal read error %s\n", gnutls_strerror(size)));
			return GF_IP_NETWORK_EMPTY;
		}
		// peer closed (with or without close_notify, e.g. GNUTLS_E_PREMATURE_TERMINATION): probe like the OpenSSL path
		e = gf_sk_probe(sess->sock);
		if (!e) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Cannot read, error %s\n", gnutls_strerror(size)));
			e = (size == GNUTLS_E_PREMATURE_TERMINATION) ? GF_IP_CONNECTION_CLOSED : GF_IO_ERR;
		}
    }

#endif

	else if (!size)
		e = GF_IP_NETWORK_EMPTY;
	else {
		e = GF_OK;
		*out_read = size;
	}
	return e;
}

void gf_dm_sess_server_setup_ssl(GF_DownloadSession *sess)
{
	gf_assert(sess->ssl);

#ifndef GPAC_HAS_GNUTLS //openssl
	if (sess->flags & GF_NETIO_SESSION_NO_BLOCK)
		SSL_set_mode(sess->ssl, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER|SSL_MODE_ENABLE_PARTIAL_WRITE);

#ifdef GPAC_HAS_HTTP2
	const unsigned char *alpn = NULL;
	unsigned int alpnlen = 0;
	SSL_get0_next_proto_negotiated(sess->ssl, &alpn, &alpnlen);
#if OPENSSL_VERSION_NUMBER >= 0x10002000L
	if (alpn == NULL) {
		SSL_get0_alpn_selected(sess->ssl, &alpn, &alpnlen);
	}
#endif // OPENSSL_VERSION_NUMBER >= 0x10002000L

	if (alpn && (alpnlen == 2) && !memcmp("h2", alpn, 2)) {
		h2_initialize_session(sess);
	}
#endif //GPAC_HAS_HTTP2

#else //gnutls

#ifdef GPAC_HAS_HTTP2
	gnutls_datum_t alpn = {0, 0};
    int ret = gnutls_alpn_get_selected_protocol(sess->ssl, &alpn);

	GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[SSL] server alpn selection retured: %s\n", gnutls_strerror((int)ret)));

    if (ret == 0 && alpn.size == 2 && memcmp(alpn.data, "h2", 2) == 0) {
        h2_initialize_session(sess);
    }

#endif //GPAC_HAS_HTTP2

#endif //gnutls

}

SSLConnectStatus gf_ssl_try_connect(GF_DownloadSession *sess, const char *proxy)
{
	u64 now = gf_sys_clock_high_res();
	if (sess->dm && !sess->dm->ssl_ctx)
		gf_dm_ssl_init(sess->dm, (sess->flags & GF_NETIO_SESSION_USE_QUIC) ? GF_FALSE : GF_TRUE);

	/*socket is connected, configure SSL layer*/
	if (!sess->dm || !sess->dm->ssl_ctx) return SSL_CONNECT_OK;

	int ret;
	Bool success;
	Bool use_quic = (sess->flags & GF_NETIO_SESSION_USE_QUIC) ? GF_TRUE : GF_FALSE;
#ifdef GPAC_HAS_HTTP2
	Bool use_h2 = GF_FALSE;
#endif

	if (!sess->ssl) {

#ifndef GPAC_HAS_GNUTLS //openssl

		sess->ssl = SSL_new(sess->dm->ssl_ctx);

		SSL_set_fd(sess->ssl, gf_sk_get_handle(sess->sock));
		SSL_ctrl(sess->ssl, SSL_CTRL_SET_TLSEXT_HOSTNAME, TLSEXT_NAMETYPE_host_name, (void*) proxy);
		if (!gf_ssl_set_peer_name(sess->ssl, proxy)) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Failed to set the expected server name %s\n", proxy));
			SSL_free(sess->ssl);
			sess->ssl = NULL;
			sess->status = GF_NETIO_STATE_ERROR;
			SET_LAST_ERR(GF_OUT_OF_MEM)
			gf_dm_sess_notify_state(sess, sess->status, sess->last_error);
			return SSL_CONNECT_ERROR;
		}
		SSL_set_connect_state(sess->ssl);

		if (sess->flags & GF_NETIO_SESSION_NO_BLOCK)
			SSL_set_mode(sess->ssl, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER|SSL_MODE_ENABLE_PARTIAL_WRITE);


#ifdef GPAC_HAS_HTTP2
		if (!use_quic && sess->dm && !sess->dm->disable_http2) {
			if (sess->h2_upgrade_state == 3) {
				SSL_set_alpn_protos(sess->ssl, NULL, 0);
				sess->h2_upgrade_state = 0;
			} else if (sess->h2_upgrade_state == 4) {
				SSL_set_alpn_protos(sess->ssl, NULL, 0);
			}
		}
#endif

#else //gnutls

		gnutls_session_t session;

#ifdef GPAC_HAS_NGTCP2
		if (use_quic) {
			ret = gnutls_init(&session, GNUTLS_CLIENT | GNUTLS_NONBLOCK);
			gnutls_priority_set_direct(session, "%DISABLE_TLS13_COMPAT_MODE:NORMAL:-VERS-ALL:+VERS-TLS1.3", NULL);

		} else
#endif
		{
			ret = gnutls_init(&session, GNUTLS_CLIENT);
			gnutls_priority_set_direct(session, "NORMAL", NULL);
		}

		if (ret < 0) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] gnutls_init client session failed: %s\n", gnutls_strerror(ret)));
			sess->status = GF_NETIO_STATE_ERROR;
			SET_LAST_ERR(GF_IO_ERR)
			gf_dm_sess_notify_state(sess, sess->status, sess->last_error);
			return SSL_CONNECT_ERROR;
		}

		sess->ssl = session;

		// Apply credentials from the DownloadManager
		gnutls_credentials_set(sess->ssl, GNUTLS_CRD_CERTIFICATE, sess->dm->ssl_ctx);

		// Set SNI (Server Name Indication)
		if (proxy)
			gnutls_server_name_set(sess->ssl, GNUTLS_NAME_DNS, proxy, strlen(proxy));

#ifdef GPAC_HAS_NGTCP2
		if (use_quic) {
			// QUIC always uses h3 regardless of HTTP/2 support
			gnutls_alpn_set_protocols(sess->ssl, &alpn_h3, 1, GNUTLS_ALPN_MANDATORY);
		} else
#endif
		{
#ifdef GPAC_HAS_HTTP2
			if (sess->dm && !sess->dm->disable_http2) {
				if (sess->h2_upgrade_state == 3) {
					gnutls_alpn_set_protocols(sess->ssl, NULL, 0, 0);
					sess->h2_upgrade_state = 0;
				} else if (sess->h2_upgrade_state == 4) {
					gnutls_alpn_set_protocols(sess->ssl, NULL, 0, 0);
				} else {
					gnutls_alpn_set_protocols(sess->ssl, alpn_protos, alpn_count, 0);
				}
			}
#endif
		}

#ifdef GPAC_HAS_NGTCP2
		if (!use_quic)
#endif
			gnutls_transport_set_int(sess->ssl, gf_sk_get_handle(sess->sock));

#endif

	}

	if (use_quic) {
#if defined(GPAC_HAS_NGTCP2) && defined(GPAC_HAS_GNUTLS)
        if (ngtcp2_crypto_gnutls_configure_client_session(sess->ssl) != 0) {
            GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[QUIC] ngtcp2_crypto_gnutls_configure_client_session failed\n"));
            gnutls_deinit(sess->ssl);
            sess->ssl = NULL;
            return SSL_CONNECT_ERROR;
        }
#endif
		return SSL_CONNECT_RETRY;
	}

	sess->connect_pending = 0;

#ifndef GPAC_HAS_GNUTLS //openssl
	ret = SSL_connect(sess->ssl);
	if (ret<=0) {
		ret = SSL_get_error(sess->ssl, ret);
		if (ret==SSL_ERROR_SSL) {

#if (OPENSSL_VERSION_NUMBER >= 0x10002000L) && defined(GPAC_HAS_HTTP2)
			//error and we tried with alpn for h2, retry without (kill/reconnect)
			if (!sess->h2_upgrade_state && !sess->dm->disable_http2) {
				SSL_free(sess->ssl);
				sess->ssl = NULL;
				dm_sess_sk_del(sess);
				sess->status = GF_NETIO_SETUP;
				sess->h2_upgrade_state = 3;
				return SSL_CONNECT_RETRY;
			}
#endif

			char msg[1024];
			SSL_load_error_strings();
			ERR_error_string_n(ERR_get_error(), msg, 1023);
			msg[1023]=0;
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Cannot connect, error %s\n", msg));
			if (!sess->dm->disable_http2) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("\tYou may want to retry with HTTP/2 support disabled (-no-h2)\n"));
			}
			SET_LAST_ERR(GF_SERVICE_ERROR)
		} else if ((ret==SSL_ERROR_WANT_READ) || (ret==SSL_ERROR_WANT_WRITE)) {
			sess->status = GF_NETIO_SETUP;
			sess->connect_pending = 2;
			sess->last_error = GF_IP_NETWORK_EMPTY;
			return SSL_CONNECT_WAIT;
		} else {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Cannot connect, error %d\n", ret));
			SET_LAST_ERR(GF_REMOTE_SERVICE_ERROR)
		}
		//fatal error, as for GnuTLS: no server certificate to check, drop the failed TLS session
		SSL_free(sess->ssl);
		sess->ssl = NULL;
		gf_dm_disconnect(sess, HTTP_RESET_CONN);
		sess->status = GF_NETIO_STATE_ERROR;
		gf_dm_sess_notify_state(sess, sess->status, sess->last_error);
		return SSL_CONNECT_ERROR;
	} else {
		GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[SSL] connected\n"));


#ifdef GPAC_HAS_HTTP2
		if (!sess->dm->disable_http2) {
			const u8 *alpn = NULL;
			u32 alpnlen = 0;
			SSL_get0_next_proto_negotiated(sess->ssl, &alpn, &alpnlen);
#if OPENSSL_VERSION_NUMBER >= 0x10002000L
			if (alpn == NULL) {
				SSL_get0_alpn_selected(sess->ssl, &alpn, &alpnlen);
			}
#endif
			if (alpn == NULL || alpnlen != 2 || memcmp("h2", alpn, 2) != 0) {
				GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[SSL] HTTP/2 is not negotiated\n"));
				//disable h2 for the session
				sess->h2_upgrade_state = 4;
			} else {
				use_h2 = GF_TRUE;
			}
		}
#endif
	}


#else // gnutls

	ret = gnutls_handshake(sess->ssl);

	if (ret<0) {

		// Non-blocking wait
		if (ret == GNUTLS_E_AGAIN || ret == GNUTLS_E_INTERRUPTED) {
			// GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[SSL] gnutls_handshake wait: %s\n", gnutls_strerror(ret)));
			sess->status = GF_NETIO_SETUP;
			sess->connect_pending = 2;
			sess->last_error = GF_IP_NETWORK_EMPTY;
			return SSL_CONNECT_WAIT;
		}

		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[SSL] Handshake failed: %s\n", gnutls_strerror(ret)));

#if defined(GPAC_HAS_HTTP2)
		//error and we tried with alpn for h2, retry without (kill/reconnect)
		if (!sess->h2_upgrade_state && !sess->dm->disable_http2) {
			// SSL_free(sess->ssl);
			gnutls_deinit(sess->ssl);
			sess->ssl = NULL;
			dm_sess_sk_del(sess);
			sess->status = GF_NETIO_SETUP;
			sess->h2_upgrade_state = 3;
			return SSL_CONNECT_RETRY;
		}
#endif
		//fatal error: drop the failed TLS session instead of retrying the handshake on it
		gnutls_deinit(sess->ssl);
		sess->ssl = NULL;
		gf_dm_disconnect(sess, HTTP_RESET_CONN);
		sess->status = GF_NETIO_STATE_ERROR;
		SET_LAST_ERR(GF_SERVICE_ERROR)
		gf_dm_sess_notify_state(sess, sess->status, sess->last_error);
		return SSL_CONNECT_ERROR;
	}


	GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[SSL] connected\n"));


#ifdef GPAC_HAS_HTTP2
	if (!sess->dm->disable_http2) {

		gnutls_datum_t selected;
		// Check what the server picked
		int alpn_ret = gnutls_alpn_get_selected_protocol((gnutls_session_t)sess->ssl, &selected);

		if (alpn_ret == 0 && selected.size == 2 && memcmp(selected.data, "h2", 2) == 0) {
			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[SSL] HTTP/2 negotiated via ALPN\n"));
			use_h2 = GF_TRUE;
		} else {
			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[SSL] HTTP/2 not negotiated, falling back\n"));
			sess->h2_upgrade_state = 4;
		}

	}
#endif


#endif //gnutls

	//the TLS peer is the host we connected to (the proxy if any), as used for SNI
	success = gf_ssl_check_cert(sess->ssl, proxy);
	if (!success) {
		gf_dm_disconnect(sess, HTTP_RESET_CONN);
		sess->status = GF_NETIO_STATE_ERROR;
		SET_LAST_ERR(GF_AUTHENTICATION_FAILURE)
		gf_dm_sess_notify_state(sess, sess->status, sess->last_error);
	}
#ifdef GPAC_HAS_HTTP2
	//only once the server is verified: other sessions to this server can then use the connection
	else if (use_h2) {
		h2_initialize_session(sess);
	}
#endif

	sess->ssl_setup_time = (u32) (gf_sys_clock_high_res() - now);
	return SSL_CONNECT_OK;
}

#endif // GPAC_HAS_SSL

/**
 * \brief Saves the digest for authentication of password and username
\param dm The download manager
\param creds The credentials to fill
\param password the password
\param store_info write to cred file or not
\return GF_OK if info has been filled, GF_BAD_PARAM if creds == NULL or dm == NULL, GF_AUTHENTICATION_FAILURE if user did not filled the info.
 */
static GF_Err gf_user_credentials_save_digest( GF_DownloadManager * dm, GF_UserCredentials * creds, const char * password, Bool store_info) {
	int size;
	char *pass_buf = NULL;
	char range_buf[1024];
	if (!dm || !creds || !password)
		return GF_BAD_PARAM;
	gf_dynstrcat(&pass_buf, creds->username, NULL);
	gf_dynstrcat(&pass_buf, password, ":");
	if (!pass_buf) return GF_OUT_OF_MEM;
	size = gf_base64_encode(pass_buf, (u32) strlen(pass_buf), range_buf, 1024);
	gf_free(pass_buf);
	range_buf[size] = 0;
	gf_strcpy(creds->digest, range_buf);
	creds->valid = GF_TRUE;

#ifndef GPAC_DISABLE_CRYPTO
	if (store_info) {
		u32 plen = (u32) strlen(password);
		char *key = NULL;
		char szPATH[GF_MAX_PATH];
		const char *cred = gf_opts_get_key("core", "cred");
		if (!cred) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_CORE, ("[Core] No credential key defined, will not store password - use -cred=PATH_TO_KEY to specify it\n"));
			return GF_OK;
		}

		FILE *f = gf_fopen(cred, "r");
		bin128 k;
		if (!f) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_CORE, ("[Core] Failed to open credential key %s, will not store password\n", cred));
			return GF_OK;
		}
		u32 ksize = (u32) gf_fread(k, 16, f);
		gf_fclose(f);
		if (ksize!=16) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_CORE, ("[Core] Invalid credential key %s: size %d but expecting 16 bytes, will not store password\n", cred, ksize));
			return GF_OK;
		}

		GF_Crypt *gfc = gf_crypt_open(GF_AES_128, GF_CTR);
		gf_crypt_init(gfc, k, NULL);
		gf_strcpy(szPATH, password);
		gf_crypt_encrypt(gfc, szPATH, plen);
		gf_crypt_close(gfc);
		szPATH[plen] = 0;
		gf_dynstrcat(&key, creds->username, NULL);
		gf_dynstrcat(&key, szPATH, ":");
		gf_opts_set_key("credentials", creds->site, key);
		gf_free(key);
		gf_opts_save();
	}
#endif
	return GF_OK;
}
/**
 * Find a User's credentials for a given site
 */
GF_UserCredentials* gf_user_credentials_find_for_site(GF_DownloadManager *dm, const char *server_name, const char *user_name)
{
	GF_UserCredentials * cred;
	u32 count, i;
	if (!dm || !dm->credentials || !server_name || !strlen(server_name))
		return NULL;
	count = gf_list_count( dm->credentials);
	for (i = 0 ; i < count; i++) {
		cred = (GF_UserCredentials*)gf_list_get(dm->credentials, i );
		if (!cred || strcmp(cred->site, server_name))
			continue;

		if (!user_name || !strcmp(user_name, cred->username))
			return cred;
	}

#ifndef GPAC_DISABLE_CRYPTO
	char *key = (char*) gf_opts_get_key("credentials", server_name);
	if (key) {
		bin128 k;
		const char *credk = gf_opts_get_key("core", "cred");
		if (credk) {
			FILE *f = gf_fopen(credk, "r");
			if (f) {
				gf_fread(k, 16, f);
				gf_fclose(f);
			} else {
				credk = NULL;
			}
		}
		char *sep = credk ? strrchr(key, ':') : NULL;
		if (sep) {
			char szP[1024];
			GF_SAFEALLOC(cred, GF_UserCredentials);
			if (!cred) return NULL;
			cred->dm = dm;
			sep[0] = 0;
			gf_strcpy(cred->username, key);
			gf_strcpy(szP, sep+1);
			sep[0] = ':';

			GF_Crypt *gfc = gf_crypt_open(GF_AES_128, GF_CTR);
			gf_crypt_init(gfc, k, NULL);
			gf_crypt_decrypt(gfc, szP, (u32) strlen(szP));
			gf_crypt_close(gfc);
			gf_user_credentials_save_digest(dm, cred, szP, GF_FALSE);
			return cred;
		}
	}
#endif
	return NULL;
}


static void on_user_pass(void *udta, const char *user, const char *pass, Bool store_info)
{
	GF_UserCredentials *creds = (GF_UserCredentials *)udta;
	if (!creds) return;
	u32 len = user ? (u32) strlen(user) : 0;
	if (len && (user != creds->username)) {
		if (len> 49) len = 49;
		memcpy(creds->username, user, 49);
		creds->username[len]=0;
	}
	if (user && pass) {
		GF_Err e = gf_user_credentials_save_digest((GF_DownloadManager *)creds->dm, creds, pass, store_info);
		if (e != GF_OK) {
			creds->valid = GF_FALSE;
		}
	} else {
		creds->valid = GF_FALSE;
	}
	creds->req_state = GF_CREDS_STATE_DONE;
}

/**
 * \brief Asks the user for credentials for given site
\param dm The download manager
\param creds The credentials to fill
\param secure is auth required?
\return GF_OK if info has been filled, GF_BAD_PARAM if creds == NULL or dm == NULL, GF_AUTHENTICATION_FAILURE if user did not filled the info.
 */
static GF_Err gf_user_credentials_ask_password( GF_DownloadManager * dm, GF_UserCredentials * creds, Bool secure)
{
	char szPASS[50];
	if (!dm || !creds)
		return GF_BAD_PARAM;
	memset(szPASS, 0, 50);
	if (!dm->get_user_password) return GF_AUTHENTICATION_FAILURE;
	creds->req_state = GF_CREDS_STATE_PENDING;
	if (!dm->get_user_password(dm->usr_cbk, secure, creds->site, creds->username, szPASS, on_user_pass, creds)) {
		creds->req_state = GF_CREDS_STATE_NONE;
		return GF_AUTHENTICATION_FAILURE;
	}
	return GF_OK;
}

GF_UserCredentials * gf_user_credentials_register(GF_DownloadManager * dm, Bool secure, const char * server_name, const char * username, const char * password, Bool valid)
{
	GF_UserCredentials * creds;
	if (!dm)
		return NULL;
	gf_assert( server_name );
	creds = gf_user_credentials_find_for_site(dm, server_name, username);
	/* If none found, we create one */
	if (!creds) {
		GF_SAFEALLOC(creds, GF_UserCredentials);
		if (!creds) return NULL;
		creds->dm = dm;
		gf_list_insert(dm->credentials, creds, 0);
	}
	creds->valid = valid;
	if (username) {
		gf_strcpy(creds->username, username);
	} else {
		creds->username[0] = 0;
	}
	gf_strcpy(creds->site, server_name);
	if (username && password && valid)
		gf_user_credentials_save_digest(dm, creds, password, GF_FALSE);
	else {
		if (GF_OK != gf_user_credentials_ask_password(dm, creds, secure)) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP,
			       ("[Downloader] Failed to get password information.\n"));
			gf_list_del_item( dm->credentials, creds);
			gf_free( creds );
			creds = NULL;
		}
	}
	return creds;
}


#endif //GPAC_DISABLE_NETWORK
