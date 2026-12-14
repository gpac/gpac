/*
 *			GPAC - Multimedia Framework C SDK
 *
 *			Authors: Jean Le Feuvre
 *			Copyright (c) Telecom ParisTech 2019-2026
 *					All rights reserved
 *
 *  This file is part of GPAC / http server and output filter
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

#include <gpac/internal/media_dev.h>

#ifndef GPAC_DISABLE_NETWORK

#include <gpac/constants.h>
#include <gpac/maths.h>

#include <gpac/filters.h>
#include <gpac/ietf.h>
#include <gpac/config_file.h>
#include <gpac/base_coding.h>
#include <gpac/network.h>
#include <gpac/mpd.h>

#ifdef GPAC_HAS_QJS
#include "../quickjs/quickjs.h"
#include "../scenegraph/qjs_common.h"
#endif

#include "../utils/downloader_exp.h"

GF_OPT_ENUM (GF_HTTPOutFilterOperationMode,
	MODE_DEFAULT=0,
	MODE_PUSH,
	MODE_SOURCE,
);

GF_OPT_ENUM (GF_HTTPOutCORSMode,
	CORS_AUTO=0,
	CORS_OFF,
	CORS_ON,
);

GF_OPT_ENUM (GF_HTTPOutCTEMode,
	CTE_OFF=0,
	CTE_ON,
	CTE_FRAG
);

enum
{
	SKIP_RES_NO=0,
	SKIP_RES_FILE,
	SKIP_RES_PUSH,
};

typedef struct
{
	char *name;
	u32 name_len;
	char *path;
	char *ru, *rg, *wu, *wg;
	Bool is_subpath;
} HTTP_DIRInfo;

typedef struct __httpout_session GF_HTTPOutSession;

typedef struct
{
	//options
	char *dst, *user_agent, *ifce, *cache_control, *ext, *mime, *wdir, *cert, *pkey, *reqlog;
#ifdef GPAC_HAS_QJS
	char *js;
#endif
	GF_PropStringList rdirs;
	Bool close, hold, quit, post, dlist, ice, reopen, blockio, norange;
	GF_HTTPOutCTEMode cte;
	u32 block_size, maxc, maxp, timeout, sutc, max_client_errors, max_async_buf, ka, zmax, maxs;
	GF_HTTPOutFilterOperationMode hmode;
	GF_HTTPOutCORSMode cors;
	s32 max_cache_segs;
	GF_PropStringList hdrs;
	GF_PropUIntList port;

	//internal
	GF_Filter *filter;
	GF_Socket *server_sock;
	GF_Socket *server_sock_alt;
	GF_Socket *server_sock_h3;
#ifdef GPAC_HAS_QUIC
	u32 quic_port;
	GF_QuicServer *quic_sock;
	void *ssl_ctx_quic;
#endif


	GF_List *sessions, *active_sessions;
	GF_List *inputs;

	//shortest delay requested for the next pass, in us; -1 when none. Set through httpout_ask_wake
	s32 wake_request_us;
	//set when an event will wake us (new input packet), to skip the default polling
	Bool no_reschedule;
	char *ip;
	Bool done;
	struct __httpout_input *dst_in;

	GF_SockGroup *sg;
	Bool no_etag;

	u32 nb_connections;
	Bool had_connections;

	GF_FilterCapability in_caps[2];
	char szExt[10];

	//set to true when no mounted dirs and not push mode
	Bool single_mode;

	void *ssl_ctx;

	u64 req_id;
	Bool log_record;

	const char *mem_url;
	GF_FileIO *mem_fileio;
	u32 nb_sess_flush_pending;

	GF_List *directories;
	Bool has_read_dir, has_write_dir;


#ifdef GPAC_HAS_QJS
	JSContext *jsc;
	Bool owns_context;
	JSValue js_obj;
	JSValue request_fun;
#endif
	s32 (*on_request)(void *udta, GF_HTTPOutSession *session, const char *method, const char *url, u32 auth_code, u32 nb_hdrs, const char **hdrs);
	void *rt_udta;
} GF_HTTPOutCtx;

typedef struct __httpout_input
{
	GF_HTTPOutCtx *ctx;
	GF_FilterPid *ipid;
	char *path;
	Bool dash_mode;
	char *mime;
	u32 nb_dest;
	Bool hold, write_not_ready;
	u32 file_size;
	u32 llhas_mode;

	Bool is_open, done, is_delete;
	Bool patch_blocks;
	GF_List *file_deletes;

	//for PUT mode, NULL in server mode
	GF_DownloadSession *upload;
	GF_Socket *upload_sock;
	GF_HTTPSessionType http_type;
	Bool use_cte, blockio;
	u32 cur_header;

	u64 offset_at_seg_start;
	u64 nb_write, write_start_range, write_end_range;
	char range_hdr[100];
	Bool seg_info_sent;

	//because of LLHLS/DASH SSR with separate parts, we cannot use packet aggregation from fiter core
	GF_FilterPacket *no_cte_cache, *no_cte_llhas_cache;
	u32 no_cte_cache_size, no_cte_llhas_cache_size;
	Bool no_cte_flush_pending;

	//for server mode, recording
	char *local_path;
	FILE *resource;
	u32 skip_resource;

	FILE *llhas_part;
	char *llhas_part_path, *llhas_part_local_path;
	char *llhas_template;

	u8 *tunein_data;
	u32 tunein_data_size;

	Bool force_dst_name;
	Bool in_error;
	u32 clock_first_error;

	//max number of files to keep per pid
	u32 max_segs;
	//list of past files in non-mem mode
	GF_List *past_files;

	//list of files created in mem - read-only fileios are not stored here
	GF_List *mem_files;
	Bool is_manifest;

	//for PUT mode for LLHAS SF, NULL in server mode
	GF_DownloadSession *llhas_upload;
	u32 llhas_cur_header;
	Bool llhas_is_open;
	char *llhas_url;

	Bool flush_close, flush_close_llhas, flush_open, flush_llhas_open;
	//start of current packet already processed (file opened), postponed while waiting for LLHAS close
	Bool start_done;
} GF_HTTPOutInput;

typedef struct
{
	s64 start;
	s64 end;
} HTTByteRange;

typedef enum
{
	SESS_END_OK=0,
	SESS_END_CANCEL,
	SESS_END_CLOSE
} SessionEndType;

struct __httpout_session {
	GF_HTTPOutCtx *ctx;

	GF_Socket *socket;
	GF_DownloadSession *http_sess;
	char peer_address[GF_MAX_IP_NAME_LEN];
	u32 peer_port;

	Bool headers_done;

	Double start_range;

	FILE *resource;
	char *path, *mime, *req_url;
	u64 file_size, file_pos, nb_bytes, bytes_in_req;
	u8 *buffer;
	Bool done;
	u32 flush_close;
	u64 last_file_modif;

	u64 req_start_time;
	u64 last_active_time;
	Bool file_in_progress;
	Bool use_chunk_transfer;
	Bool blockio;
	u32 put_in_progress;
	//for upload only: 0 not an upload, 1 creation, 2: update
	u32 upload_type;
	Bool upload_eos_pending;
	u64 content_length;
	GF_FilterPid *opid;
	Bool reconfigure_output;

	GF_HTTPOutInput *in_source;
	Bool send_init_data;
	Bool in_source_is_llhas_part;

	u32 nb_ranges, alloc_ranges, range_idx;
	HTTByteRange *ranges;

	u32 do_log;
	u64 req_id;
	u32 method_type, reply_code, nb_consecutive_errors;

	GF_HTTPSessionType http_type;
	Bool sub_sess_pending;
	SessionEndType req_end_type;

	Bool force_destroy;

	HTTP_DIRInfo *dir_desc;

	u8 *comp_data;

#ifdef GPAC_HAS_QJS
	JSValue obj;
#endif
	u32 (*cbk_throttle)(void *udta, u64 done, u64 total);
	s32 (*cbk_read)(void *udta, u8 *buffer, u32 buffer_size);
	u32 (*cbk_write)(void *udta, const u8 *buffer, u32 buffer_size);
	void (*cbk_close)(void *udta, GF_Err reason);
	void *rt_udta;

	u32 async_pending;
	char *body_or_file;
	GF_List *headers;
	u32 reply;
	u64 next_process_clock;
};

static void httpout_delete_input(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in);

/*GF FileIO for mem mode*/
typedef struct __gf_http_io
{
	//only for read
	struct __gf_http_io *parent;
	u64 pos;

	//only for write
	u64 size;
	u8 *data;
	//source PID
	GF_HTTPOutInput *in;
	u32 nb_used;
	GF_FileIO *fio;
	Bool is_llhas_chunk, do_remove, is_static;
} GF_HTTPFileIO;

static void httpio_del(GF_HTTPFileIO *hio)
{
	gf_fileio_del(hio->fio);
	if (hio->data) gf_free(hio->data);
	gf_free(hio);
}

static GF_Err httpio_seek(GF_FileIO *fileio, u64 offset, s32 whence)
{
	GF_HTTPFileIO *ioctx = gf_fileio_get_udta(fileio);
	if (!ioctx || !ioctx->parent) return GF_BAD_PARAM;
	if (whence == SEEK_CUR) ioctx->pos += offset;
	else if (whence == SEEK_SET) ioctx->pos = offset;
	else if (whence == SEEK_END) ioctx->pos = ioctx->parent->size - offset;
	if (ioctx->pos > ioctx->parent->size) return GF_BAD_PARAM;
	return GF_OK;
}
static u32 httpio_read(GF_FileIO *fileio, u8 *buffer, u32 bytes)
{
	GF_HTTPFileIO *ioctx = gf_fileio_get_udta(fileio);
	if (!ioctx || !ioctx->parent) return 0;
	u32 to_read = bytes;
	if (to_read > ioctx->parent->size - ioctx->pos)
		to_read = (u32) (ioctx->parent->size - ioctx->pos);

	if (to_read) {
		memcpy(buffer, ioctx->parent->data + ioctx->pos, to_read);
		ioctx->pos += to_read;
	}
	return to_read;
}
static u32 httpio_write(GF_FileIO *fileio, u8 *buffer, u32 bytes)
{
	if (!buffer || !bytes) return 0;
	GF_HTTPFileIO *ioctx = gf_fileio_get_udta(fileio);
	if (!ioctx || ioctx->parent || !buffer) return 0;

	ioctx->data = gf_realloc(ioctx->data, sizeof(u8)*((size_t)ioctx->size+bytes));
	if (!ioctx->data) return 0;
	memcpy(ioctx->data + ioctx->size, buffer, bytes);
	ioctx->size += bytes;
	ioctx->pos += bytes;
	return bytes;
}
static s64 httpio_tell(GF_FileIO *fileio)
{
	GF_HTTPFileIO *ioctx = gf_fileio_get_udta(fileio);
	if (!ioctx) return -1;
	return (s64) ioctx->pos;
}

//not used but mandatory in constructor
static Bool httpio_eof(GF_FileIO *fileio)
{
	GF_HTTPFileIO *ioctx = gf_fileio_get_udta(fileio);
	if (!ioctx || !ioctx->parent) return GF_TRUE;
	if (ioctx->pos == ioctx->parent->size) return GF_TRUE;
	return GF_FALSE;
}

static GF_FileIO *httpio_open(GF_FileIO *fileio_ref, const char *url, const char *mode, GF_Err *out_err)
{
	u32 i, count;
	GF_FileIO *gfio=NULL;
	GF_HTTPFileIO *ioctx = gf_fileio_get_udta(fileio_ref);

	*out_err = GF_OK;

	if (!strcmp(mode, "close")) {
		//read file io, drop
		if (ioctx->parent) {
			GF_HTTPFileIO *par = ioctx->parent;
			ioctx->parent->nb_used--;
			httpio_del(ioctx);
			//last read session on a discarded object, fallthrough to discard parent
			if (!par->nb_used && par->do_remove) {
				gf_assert(par->in);
				GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOutIO] delete old version of input file %s\n", gf_fileio_resource_url(ioctx->fio) ));
				gf_list_del_item(par->in->mem_files, par);
				httpio_del(par);
			}
			return NULL;
		}
		//write file io
		gf_assert(ioctx->in);

		//purge old files
		count = gf_list_count(ioctx->in->mem_files);
		if (count > ioctx->in->max_segs) count -= ioctx->in->max_segs;
		else count = 0;

		for (i=0; i<count; i++) {
			GF_HTTPFileIO *old = gf_list_get(ioctx->in->mem_files, i);
			//static file (init seg, manifest), do not purge
			if (old->is_static) continue;
			//stop at first used io, or first LLHAS chunk, if any
			if (old->nb_used || old->is_llhas_chunk) break;

			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOutIO] remove %s in write mode, exceed max_cache_segs %d\n", gf_fileio_resource_url(old->fio), count));
			gf_list_rem(ioctx->in->mem_files, i);
			httpio_del(old);
			i--;
			count--;
		}
		//keep active
		return NULL;
	}

	if (!strcmp(mode, "wb")) {
		GF_SAFEALLOC(ioctx, GF_HTTPFileIO);
		if (!ioctx) {
			*out_err = GF_OUT_OF_MEM;
			return NULL;
		}

		gfio = gf_fileio_new((char *)url, ioctx, httpio_open, httpio_seek, httpio_read, httpio_write, httpio_tell, httpio_eof, NULL);
		if (!gfio) {
			gf_free(ioctx);
			*out_err = GF_OUT_OF_MEM;
		}
		ioctx->fio = gfio;
	}
	if (!strcmp(mode, "rb")) {
		GF_SAFEALLOC(ioctx, GF_HTTPFileIO);
		if (!ioctx) {
			*out_err = GF_OUT_OF_MEM;
			return NULL;
		}
		//in read mode, the url given as parent is the gfio:// of the file
		ioctx->parent = gf_fileio_get_udta(fileio_ref);
		ioctx->parent->nb_used++;

		gfio = gf_fileio_new((char *) gf_fileio_resource_url(fileio_ref), ioctx, httpio_open, httpio_seek, httpio_read, NULL, httpio_tell, httpio_eof, NULL);
		if (!gfio) {
			gf_free(ioctx);
			*out_err = GF_OUT_OF_MEM;
		}
		ioctx->fio = gfio;
	}
	return gfio;
}

static void httpout_mark_session_done(GF_HTTPOutSession *sess)
{
	sess->done = GF_TRUE;
	sess->async_pending = 0;
	if (sess->upload_eos_pending) {
		sess->upload_eos_pending = GF_FALSE;
		if (sess->opid) gf_filter_pid_set_eos(sess->opid);
	}
}

static void httpout_close_session(GF_HTTPOutSession *sess, GF_Err code)
{
	Bool last_connection = GF_TRUE;
	if (!sess->http_sess) return;

	if (sess->http_type) {
		u32 nb_sub_sess = gf_dm_sess_subsession_count(sess->http_sess);
		if (nb_sub_sess > 1) {
			last_connection = GF_FALSE;
			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] %d sub-sessions still active in connection to %s, keeping alive\n", nb_sub_sess-1, sess->peer_address ));
		}
		else {
			gf_dm_sess_close_hmux(sess->http_sess);
		}
	}
	if (last_connection) {
		if (sess->ctx->nb_connections)
			sess->ctx->nb_connections--;

		if (sess->socket)
			gf_sk_group_unregister(sess->ctx->sg, sess->socket);
	}

	gf_dm_sess_del(sess->http_sess);
	sess->http_sess = NULL;
	sess->socket = NULL;
	if (sess->comp_data) {
		gf_free(sess->comp_data);
		sess->comp_data = NULL;
	}
	httpout_mark_session_done(sess);
	sess->flush_close = 0;
	if (sess->cbk_close)
		sess->cbk_close(sess->rt_udta, code);
#ifdef GPAC_HAS_QJS
	if (sess->ctx->jsc && !JS_IsUndefined(sess->obj)) {
		gf_js_lock(sess->ctx->jsc, GF_TRUE);
		JS_SetOpaque(sess->obj, NULL);
		JS_FreeValue(sess->ctx->jsc, sess->obj);
		sess->obj = JS_UNDEFINED;
		gf_js_lock(sess->ctx->jsc, GF_FALSE);
	}
#endif
	if (sess->body_or_file) gf_free(sess->body_or_file);
	sess->body_or_file=NULL;
	if (sess->headers) {
		while (1) {
			char *v = gf_list_pop_back(sess->headers);
			if (!v) break;
			gf_free(v);
		}
		gf_list_del(sess->headers);
		sess->headers = NULL;
	}
	if (sess->in_source) sess->in_source->nb_dest--;
}

static void log_request_done(GF_HTTPOutSession *sess);

// return true when a session was touched within window_us
static Bool httpout_has_recent_activity(GF_HTTPOutCtx *ctx, u64 window_us)
{
	u32 i, count = gf_list_count(ctx->active_sessions);
	u64 now = gf_sys_clock_high_res();
	for (i=0; i<count; i++) {
		GF_HTTPOutSession *sess = gf_list_get(ctx->active_sessions, i);
		if (now - sess->last_active_time < window_us) return GF_TRUE;
	}
	return GF_FALSE;
}

// Ask to be rescheduled within given microseconds
static void httpout_ask_wake(GF_HTTPOutCtx *ctx, u32 us)
{
	if ((ctx->wake_request_us < 0) || ((s32) us < ctx->wake_request_us))
		ctx->wake_request_us = (s32) us;
}

// Drop the wake requests made so far this pass
static void httpout_cancel_wake(GF_HTTPOutCtx *ctx)
{
	ctx->wake_request_us = -1;
	ctx->no_reschedule = GF_TRUE;
}

static Bool httpout_sess_flush_close(GF_HTTPOutSession *sess, Bool close_session, Bool from_cbk)
{
	if (!sess->blockio) {
		//first attempt at closing, remember close_session flag
		if (!sess->flush_close) {
			sess->flush_close = close_session ? 2 : 1;
			sess->ctx->nb_sess_flush_pending++;
		}
		GF_Err e = gf_dm_sess_flush_close(sess->http_sess);
		if (e == GF_IP_NETWORK_EMPTY) {
			httpout_ask_wake(sess->ctx, 1);
			return GF_FALSE;
		}
		//done closing, restore close_session flag
		if (sess->flush_close == 2)
			close_session = GF_TRUE;
		if (!from_cbk && (e==GF_IP_CONNECTION_CLOSED))
			close_session = GF_TRUE;

		sess->flush_close = 0;
		sess->ctx->nb_sess_flush_pending--;
	}
	log_request_done(sess);
	httpout_mark_session_done(sess);

	if (close_session) {
		httpout_close_session(sess, GF_OK);
	} else {
		if (sess->cbk_close)
			sess->cbk_close(sess->rt_udta, GF_EOS);

		//might be NULL if quit was set
		if (sess->http_sess) {
			sess->headers_done = GF_FALSE;
			gf_dm_sess_server_reset(sess->http_sess);
		}
	}
	return GF_TRUE;
}

void httpout_format_date(u64 time, char szDate[200], Bool for_listing)
{
	time_t gtime;
	struct tm *t;
	const char *wday, *month;
	u32 sec;
	gtime = time / 1000;
	t = gf_gmtime(&gtime);
	sec = t->tm_sec;
	//see issue #859, no clue how this happened...
	if (sec > 60)
		sec = 60;
	switch (t->tm_wday) {
	case 1: wday = "Mon"; break;
	case 2: wday = "Tue"; break;
	case 3: wday = "Wed"; break;
	case 4: wday = "Thu"; break;
	case 5: wday = "Fri"; break;
	case 6: wday = "Sat"; break;
	default: wday = "Sun"; break;
	}
	switch (t->tm_mon) {
	case 1: month = "Feb"; break;
	case 2: month = "Mar"; break;
	case 3: month = "Apr"; break;
	case 4: month = "May"; break;
	case 5: month = "Jun"; break;
	case 6: month = "Jul"; break;
	case 7: month = "Aug"; break;
	case 8: month = "Sep"; break;
	case 9: month = "Oct"; break;
	case 10: month = "Nov"; break;
	case 11: month = "Dec"; break;
	default: month = "Jan"; break;

	}

	if (for_listing) {
		sprintf(szDate, "%02d-%s-%d %02d:%02d:%02d", t->tm_mday, month, 1900 + t->tm_year, t->tm_hour, t->tm_min, sec);
	} else {
		sprintf(szDate, "%s, %02d %s %d %02d:%02d:%02d GMT", wday, t->tm_mday, month, 1900 + t->tm_year, t->tm_hour, t->tm_min, sec);
	}
}

typedef struct
{
	HTTP_DIRInfo *di;
	char **listing;
} HTTP_DirEnum;

static Bool httpout_dir_file_enum(void *cbck, char *item_name, char *item_path, GF_FileEnumInfo *file_info, Bool is_dir)
{
	char szFmt[200];
	u64 size;
	u32 name_len;
	char *unit=NULL;
	Bool add_slash=GF_FALSE;
	HTTP_DirEnum *denum = (HTTP_DirEnum *) cbck;
	char **listing = (char **) denum->listing;

	if (file_info && (file_info->hidden || file_info->system))
		return GF_FALSE;

	if (is_dir)
		gf_dynstrcat(listing, "+  <a href=\"", NULL);
	else
		gf_dynstrcat(listing, "   <a href=\"", NULL);

	if (is_dir) {
		u32 len = (u32) strlen(item_name);
		if (len && (item_name[len-1]!='/')) add_slash = GF_TRUE;
	}
	name_len = (u32) strlen(item_name);
	if (add_slash) name_len++;
	gf_dynstrcat(listing, item_name, NULL);
	if (add_slash) gf_dynstrcat(listing, "/", NULL);
	gf_dynstrcat(listing, "\">", NULL);
	gf_dynstrcat(listing, item_name, NULL);
	if (add_slash) gf_dynstrcat(listing, "/", NULL);
	gf_dynstrcat(listing, "</a>", NULL);
	while (name_len<60) {
		name_len++;
		gf_dynstrcat(listing, " ", NULL);
	}
	if (file_info) {
		char szDate[200];
		httpout_format_date(file_info->last_modified/1000, szDate, GF_TRUE);
		gf_dynstrcat(listing, szDate, NULL);
	}

	if (is_dir || !file_info) {
		gf_dynstrcat(listing, "    -\n", NULL);
		return GF_FALSE;
	}
	size = file_info->size;
	if (size<1000) unit="";
	else if (size<1000000) { unit="K"; size/=1000; }
	else if (size<1000000000) { unit="M"; size/=1000000; }
	else if (size<1000000000000) { unit="G"; size/=1000000000; }
	gf_dynstrcat(listing, "    ", NULL);
	sprintf(szFmt, LLU"%s\n", size, unit);
	gf_dynstrcat(listing, szFmt, NULL);

	return GF_FALSE;
}
static Bool httpout_dir_enum(void *cbck, char *item_name, char *item_path, GF_FileEnumInfo *file_info)
{
	return httpout_dir_file_enum(cbck, item_name, item_path, file_info, GF_TRUE);
}
static Bool httpout_file_enum(void *cbck, char *item_name, char *item_path, GF_FileEnumInfo *file_info)
{
	return httpout_dir_file_enum(cbck, item_name, item_path, file_info, GF_FALSE);
}

static char *httpout_create_listing(GF_HTTPOutCtx *ctx, char *full_path, HTTP_DIRInfo *di)
{
	char szHost[GF_MAX_IP_NAME_LEN];
	char *has_par;
	u32 len, i, count = gf_list_count(ctx->directories);
	char *listing = NULL;
	char *name;
	char *www_name = NULL;
	HTTP_DirEnum denum;

	len = di ? (u32) strlen(di->path) : 0;
	if (di && di->name && !strncmp(full_path, di->path, len)) {
		gf_dynstrcat(&www_name, "/", NULL);
		gf_dynstrcat(&www_name, di->name, NULL);
		if (full_path[len]=='/')
			gf_dynstrcat(&www_name, full_path+len+1, NULL);
		else
			gf_dynstrcat(&www_name, full_path+len, NULL);
		len = (u32) strlen(www_name);
		if ((len>2) && (www_name[len-1]=='/') && (www_name[len-2]=='/'))
			www_name[len-1] = 0;
	} else {
		www_name = gf_strdup(full_path);
	}
	name = www_name;
	while (name && (name[0]=='.'))
		name++;

	denum.listing = &listing;
	gf_dynstrcat(&listing, "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\n<html>\n<head>\n<title>Index of ", NULL);
	gf_dynstrcat(&listing, name, NULL);
	gf_dynstrcat(&listing, "</title>\n</head>\n<body><h1>Index of ", NULL);
	gf_dynstrcat(&listing, name, NULL);
	gf_dynstrcat(&listing, "</h1>\n<pre>Name                                                                Last modified      Size\n<hr>\n", NULL);

	has_par=NULL;
	if (full_path) {
		len = (u32) strlen(www_name);
		has_par=NULL;
		if (len && strchr("/\\", www_name[len-1]))
			www_name[len-1] = 0;

		has_par = strrchr(www_name+1, '/');
	}

	if (has_par) {
		u8 c = has_par[1];
		has_par[1] = 0;

		//retranslate server root
		gf_dynstrcat(&listing, ".. <a href=\"", NULL);
		if (name)
			gf_dynstrcat(&listing, name, NULL);

		gf_dynstrcat(&listing, "\">Parent Directory</a>\n", NULL);
		has_par[1] = c;
	} else if (di) {
		gf_dynstrcat(&listing, ".. <a href=\"/", NULL);
		gf_dynstrcat(&listing, "\">Parent Directory</a>\n", NULL);
	}
	gf_free(www_name);


	if (!full_path || !strlen(full_path) || !strcmp(full_path, "/")) {
		for (i=0; i<count; i++) {
			HTTP_DIRInfo *a_di = gf_list_get(ctx->directories, i);
			if (a_di->is_subpath) continue;
			denum.di = a_di;
			if (a_di->name) {
				httpout_dir_file_enum(&denum, a_di->name, a_di->name, NULL, GF_TRUE);
			} else {
				gf_enum_directory(a_di->path, GF_TRUE, httpout_dir_enum, &denum, NULL);
				gf_enum_directory(a_di->path, GF_FALSE, httpout_file_enum, &denum, NULL);
			}
		}
	} else {
		denum.di = NULL;
		gf_enum_directory(full_path, GF_TRUE, httpout_dir_enum, &denum, NULL);
		gf_enum_directory(full_path, GF_FALSE, httpout_file_enum, &denum, NULL);
	}

	gf_dynstrcat(&listing, "\n<hr></pre>\n<address>", NULL);
	gf_dynstrcat(&listing, ctx->user_agent, NULL);
	gf_sk_get_host_name(szHost);
	gf_dynstrcat(&listing, " at ", NULL);
	gf_dynstrcat(&listing, szHost, NULL);
	gf_dynstrcat(&listing, " Port ", NULL);
	if (ctx->port.nb_items>1)
		sprintf(szHost, "%d and %d ", ctx->port.vals[0], ctx->port.vals[1]);
	else
		sprintf(szHost, "%d", ctx->port.vals[0]);
	gf_dynstrcat(&listing, szHost, NULL);
	gf_dynstrcat(&listing, "</address>\n</body></html>", NULL);
	return listing;
}


static void httpout_set_local_path(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in)
{
	char *dir;
	u32 len;
	gf_assert(in->path);
	//not recording
	if (!ctx->has_read_dir) return;
	HTTP_DIRInfo *di = gf_list_get(ctx->directories, 0);
	dir = di->path;
	if (!dir) return;
	len = (u32) strlen(dir);
	if (in->local_path) gf_free(in->local_path);
	in->local_path = NULL;
	gf_dynstrcat(&in->local_path, dir, NULL);
	if (!strchr("/\\", dir[len-1]))
		gf_dynstrcat(&in->local_path, "/", NULL);
    if (in->path[0]=='/')
		gf_dynstrcat(&in->local_path, in->path+1, NULL);
	else
		gf_dynstrcat(&in->local_path, in->path, NULL);
}

typedef enum
{
	RANGE_OK = 0,
	RANGE_BAD_FORMAT,
	RANGE_INVALID_FORMAT,
	RANGE_NOT_ALLOWED,

} RangeState;

static Bool httpout_sess_parse_range(GF_HTTPOutSession *sess, char *range, char **response_body)
{
	Bool request_ok = GF_TRUE;
	u32 i;
	Bool has_open_start=GF_FALSE;
	Bool has_file_end=GF_FALSE;
	Bool complete_file = !sess->in_source && !sess->file_in_progress && !sess->put_in_progress && !sess->upload_type;
	u64 known_file_size;
	RangeState rst = RANGE_OK;
	const char *range_msg = NULL;

	sess->nb_ranges = 0;
	sess->nb_bytes = 0;
	sess->range_idx = 0;
	if (!range) return GF_TRUE;

	if (sess->in_source && !sess->ctx->has_read_dir) {
		rst = RANGE_NOT_ALLOWED;
		range_msg = "no associated read directory";
		goto exit;
	}

	while (range) {
		char *sep;
		u32 len;
		s64 start, end;
		char *next = strchr(range, ',');
		if (next) next[0] = 0;

		while (range[0] == ' ') range++;

		//unsupported unit
		if (strncmp(range, "bytes=", 6)) {
			rst = RANGE_INVALID_FORMAT;
			goto exit;
		}
		range += 6;
		sep = strchr(range, '/');
		if (sep) sep[0] = 0;
		len = (u32) strlen(range);
		start = end = -1;
		if (!len) {
			request_ok = GF_FALSE;
		}
		//end range only
		else if (range[0] == '-') {
			if (has_file_end)
				request_ok = GF_FALSE;
			has_file_end = GF_TRUE;
			start = -1;
			if (sscanf(range+1, LLD, &end) != 1)
				request_ok = GF_FALSE;
		}
		//start -> EOF
		else if (range[len-1] == '-') {
			if (has_open_start)
				request_ok = GF_FALSE;
			has_open_start = GF_TRUE;
			end = -1;
			if (sscanf(range, LLD"-", &start) != 1)
				request_ok = GF_FALSE;
		} else {
			if (sscanf(range, LLD"-"LLD, &start, &end) != 2)
				request_ok = GF_FALSE;
		}
		if ((start==-1) && (end==-1)) {
			request_ok = GF_FALSE;
		}

		if (request_ok) {
			if (sess->nb_ranges >= sess->alloc_ranges) {
				sess->alloc_ranges = sess->nb_ranges + 1;
				sess->ranges = gf_realloc(sess->ranges, sizeof(HTTByteRange)*sess->alloc_ranges);
			}
			sess->ranges[sess->nb_ranges].start = start;
			sess->ranges[sess->nb_ranges].end = end;
			sess->nb_ranges++;
		}

		if (sep) sep[0] = '/';
		if (!next) break;
		next[0] = ',';
		range = next+1;
		if (!request_ok) break;
	}
	if (!request_ok) {
		rst = RANGE_BAD_FORMAT;
		goto exit;
	}

	known_file_size = 0;
	if (sess->in_source && !sess->resource) {
		//cannot fetch end of file it is not yet known !
		if (has_file_end) {
			rst = RANGE_NOT_ALLOWED;
			range_msg = "resource does not yet existing";
			goto exit;
		}
		known_file_size = sess->in_source->nb_write;
	} else {
		//HTTP does not allow for "range: X-" to resolve in "content-range: X-/*"
		//we support this in GPAC and allow other clients too if they set "X-Allow-Open-Partial-Range" (GPAC specific)
		Bool allow_partial_unknown_size = GF_FALSE;
		const char *str = gf_dm_sess_get_header(sess->http_sess, "User-Agent");
		if (str && !strncmp(str, "GPAC/", 5))
			allow_partial_unknown_size = GF_TRUE;
		str = gf_dm_sess_get_header(sess->http_sess, "X-Allow-Open-Partial-Range");
		if (str && (!strcmp(str, "1") || !strcmp(str, "true") || !strcmp(str, "yes")))
			allow_partial_unknown_size = GF_TRUE;

		if (!allow_partial_unknown_size || !sess->file_in_progress) {
			known_file_size = sess->file_size;
		}
	}
	sess->bytes_in_req = 0;
	for (i=0; i<sess->nb_ranges; i++) {
		if (sess->ranges[i].start>=0) {
			//if start, end is a pos in bytes in size (0-based)
			if (sess->ranges[i].end==-1) {
				if (known_file_size==0) continue;

				sess->ranges[i].end = known_file_size-1;
			}
			if (known_file_size==0) {
				request_ok = GF_FALSE;
				break;
			}

			if (sess->ranges[i].end >= (s64) known_file_size) {
				if (!complete_file) {
					request_ok = GF_FALSE;
					break;
				}
				sess->ranges[i].end = known_file_size-1;
			}
			if (sess->ranges[i].start >= (s64) known_file_size) {
				request_ok = GF_FALSE;
				break;
			}
			if (sess->ranges[i].start > (s64) sess->ranges[i].end) {
				request_ok = GF_FALSE;
				break;
			}
		} else {
			if (known_file_size==0) {
				request_ok = GF_FALSE;
				break;
			}
			//no start, end is a file size
			if (sess->ranges[i].end > (s64) known_file_size) {
				if (!complete_file) {
					request_ok = GF_FALSE;
					break;
				}
				sess->ranges[i].end = known_file_size;
			}
			sess->ranges[i].start = known_file_size - sess->ranges[i].end;
			sess->ranges[i].end = known_file_size - 1;

			if (sess->ranges[i].start > (s64) sess->ranges[i].end) {
				request_ok = GF_FALSE;
				break;
			}
		}
		sess->bytes_in_req += (sess->ranges[i].end + 1 - sess->ranges[i].start);
	}
	//if we have a single byte range request covering the entire file, reply 200 OK and not 206 partial
	if ((sess->nb_ranges == 1) && known_file_size && !sess->ranges[0].start && (sess->ranges[0].end==known_file_size-1))
		sess->nb_ranges = 0;

	if (!request_ok) {
		if (!sess->in_source || (sess->nb_ranges>1)) {
			rst = RANGE_NOT_ALLOWED;
			range_msg = sess->in_source ? "multiple byte ranges not allowed" : "no associated source";
			goto exit;
		}
		//source in progress, we accept single range - note that this could be further refined by postponing the request until the source
		//is done or has written the requested byte range, however this will delay sending chunk in LLHAS byterange ...
		//for now, since we use chunk transfer in this case, we will send less data than asked and close resource using last 0-size chunk
	}
	sess->file_pos = sess->ranges[0].start;
	if (sess->resource)
		gf_fseek(sess->resource, sess->file_pos, SEEK_SET);

	return GF_TRUE;

exit:
	switch (rst) {
	case RANGE_BAD_FORMAT:
		gf_dynstrcat(response_body, "Range format not valid: ", NULL);
		break;
	case RANGE_INVALID_FORMAT:
		gf_dynstrcat(response_body, "Range format is not supported, only \"bytes\" units allowed: ", NULL);
		break;
	case RANGE_NOT_ALLOWED:
		gf_dynstrcat(response_body, "Range request not satisfiable: ", NULL);
		break;
	case RANGE_OK:
		return GF_TRUE;
	}
	sess->reply_code = 416;
	gf_dynstrcat(response_body, range, NULL);
	if (range_msg)
		gf_dynstrcat(response_body, range_msg, " : ");

	GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] %s\n", *response_body));
	return GF_FALSE;
}

static u32 httpout_do_log(GF_HTTPOutSession *sess, u32 method)
{
	u32 ret = 1;
	if (!sess->ctx->reqlog) return 0;
	char *reqs = sess->ctx->reqlog;
	if (reqs[0] =='-') {
		reqs++;
		ret=2;
	}

	if (!strcmp(reqs, "*")) return ret;

	switch (method) {
	case GF_HTTP_GET:
		if (strstr(reqs, "GET") || strstr(reqs, "get")) return ret;
		break;
	case GF_HTTP_PUT:
		if (strstr(reqs, "PUT") || strstr(reqs, "put")) return ret;
		break;
	case GF_HTTP_POST:
		if (strstr(reqs, "POST") || strstr(reqs, "post")) return ret;
		break;
	case GF_HTTP_DELETE:
		if (strstr(reqs, "DEL") || strstr(reqs, "del")) return ret;
		break;
	case GF_HTTP_HEAD:
		if (strstr(reqs, "HEAD") || strstr(reqs, "head")) return ret;
		break;
	case GF_HTTP_OPTIONS:
		if (strstr(reqs, "OPT") || strstr(reqs, "opt")) return ret;
		break;
	default:
		return ret;
	}
	return 0;
}

#ifndef GPAC_DISABLE_LOG
static const char *get_method_name(u32 method)
{
	switch (method) {
	case GF_HTTP_GET: return "GET";
	case GF_HTTP_HEAD: return "HEAD";
	case GF_HTTP_PUT: return "PUT";
	case GF_HTTP_POST: return "POST";
	case GF_HTTP_DELETE: return "DELETE";
	case GF_HTTP_TRACE: return "TRACE";
	case GF_HTTP_CONNECT: return "CONNECT";
	case GF_HTTP_OPTIONS: return "OPTIONS";
	default: return "UNKNOWN";
	}
}
#endif //GPAC_DISABLE_LOG

GF_Err httpout_new_subsession(GF_HTTPOutSession *sess, s64 stream_id)
{
	GF_HTTPOutSession *sub_sess;
	GF_Err e;
	//warning, sess->http_type might not be set yet
	if (!sess->http_type) {
		sess->http_type = gf_dm_sess_is_hmux(sess->http_sess);
	}
	if (!sess || !sess->http_sess || !sess->http_type)
		return GF_BAD_PARAM;

	GF_SAFEALLOC(sub_sess, GF_HTTPOutSession);
	if (!sub_sess) return GF_OUT_OF_MEM;
	sub_sess->socket = sess->socket;
	sub_sess->ctx = sess->ctx;
	sub_sess->last_active_time = gf_sys_clock_high_res();
	//mark the subsession as being hmux right away so that we can process it even if no pending data on socket (cf httpout_process_session)
	sub_sess->http_type = sess->http_type;
	gf_strcpy(sub_sess->peer_address, sess->peer_address);
	sub_sess->http_sess = gf_dm_sess_new_subsession(sess->http_sess, stream_id, sub_sess, &e);
	if (!sub_sess->http_sess) {
		gf_free(sub_sess);
		return e;
	}
	gf_dm_sess_set_timeout(sub_sess->http_sess, sess->ctx->timeout);
	gf_list_add(sess->ctx->sessions, sub_sess);
	gf_list_add(sess->ctx->active_sessions, sub_sess);
	sess->sub_sess_pending = GF_TRUE;
#ifdef GPAC_HAS_QJS
	sess->obj = JS_UNDEFINED;
#endif
	return GF_OK;
}


static u32 httpout_auth_check(HTTP_DIRInfo *di, const char *auth_header, Bool for_write)
{
	if (di) {
		char *c_u=NULL, *c_g=NULL;
		if (for_write) {
			if (!di->wu && !di->wg) return 403;
			if (di->wu && !strcmp(di->wu, "$NONE")) return 403;

			if (di->wu && strcmp(di->wu, "$ALL")) c_u=di->wu;
			if (di->wg && strcmp(di->wg, "$ALL")) c_g=di->wg;
		} else {
			if (di->ru && !strcmp(di->ru, "$NONE")) return 403;
			c_u=di->ru;
			c_g=di->rg;
		}
		if (!c_u && !c_g)
			return 200;
	}

	//no auth info, return unauthorized
	if (!auth_header)
		return 401;

	char *sep = strstr(auth_header, "Basic ");
	if (!sep) return 403; //no support for other auth schemes, return forbidden

	char szUsrPass[200], *user=NULL, *pass=NULL;

	u32 len = gf_base64_decode(sep+6, (u32) strlen(sep)-6, szUsrPass, 100);
	szUsrPass[len]=0;
	sep = strchr(szUsrPass, ':');
	if (!sep) return 400; //return bad request

	pass = sep+1;
	sep[0] = 0;
	user = szUsrPass;
	GF_Err creds_ok = gf_creds_check_password(user, pass);
	if (creds_ok==GF_OK) return 200;
	//return forbidden
	return 403;
}

#ifdef GPAC_HAS_QJS
u32 js_sess_throttle(void *udta, u64 done, u64 total)
{
	s32 next_time=0;
	JSValue args[2];
	GF_HTTPOutSession *sess = (void *)udta;
	gf_js_lock(sess->ctx->jsc, GF_TRUE);
	JSValue fun = JS_GetPropertyStr(sess->ctx->jsc, sess->obj, "throttle");
	args[0] = JS_NewInt64(sess->ctx->jsc, done);
	args[1] = JS_NewInt64(sess->ctx->jsc, total);
	JSValue ret = JS_Call(sess->ctx->jsc, fun, sess->obj, 2, args);
	if (JS_IsException(ret)) {
		js_dump_error(sess->ctx->jsc);
	} else {
		JS_ToInt32(sess->ctx->jsc, &next_time, ret);
	}
	JS_FreeValue(sess->ctx->jsc, fun);
	JS_FreeValue(sess->ctx->jsc, ret);
	JS_FreeValue(sess->ctx->jsc, args[0]);
	JS_FreeValue(sess->ctx->jsc, args[1]);
	gf_js_lock(sess->ctx->jsc, GF_FALSE);
	return next_time;
}

s32 js_sess_read(void *udta, u8 *buffer, u32 buffer_size)
{
	GF_HTTPOutSession *sess = (void *)udta;
	gf_js_lock(sess->ctx->jsc, GF_TRUE);
	//check we haven't been canceled
	if (JS_IsUndefined(sess->obj)) {
		gf_js_lock(sess->ctx->jsc, GF_FALSE);
		return 0;
	}
	JSValue fun = JS_GetPropertyStr(sess->ctx->jsc, sess->obj, "read");
	JSValue arg = JS_NewArrayBuffer(sess->ctx->jsc, sess->buffer, sess->ctx->block_size, NULL, NULL, 0);
	JSValue ret = JS_Call(sess->ctx->jsc, fun, sess->obj, 1, &arg);
	s32 nb_read=0;
	if (JS_IsException(ret))
		js_dump_error(sess->ctx->jsc);
	else
		JS_ToInt32(sess->ctx->jsc, &nb_read, ret);

	JS_FreeValue(sess->ctx->jsc, ret);
	JS_FreeValue(sess->ctx->jsc, fun);
	JS_FreeValue(sess->ctx->jsc, arg);
	//detach as soon as EOS
	if (!nb_read) {
		if (sess->cbk_close) sess->cbk_close(sess->rt_udta, GF_EOS);
		JS_SetOpaque(sess->obj, NULL);
		JS_FreeValue(sess->ctx->jsc, sess->obj);
		sess->obj = JS_UNDEFINED;
	}
	gf_js_lock(sess->ctx->jsc, GF_FALSE);
	return nb_read;
}
u32 js_sess_write(void *udta, const u8 *data, u32 size)
{
	GF_HTTPOutSession *sess = (void *)udta;
	if (!sess || JS_IsUndefined(sess->obj)) return 0;

	gf_js_lock(sess->ctx->jsc, GF_TRUE);
	JSValue fun = JS_GetPropertyStr(sess->ctx->jsc, sess->obj, "write");
	JSValue arg = data ? JS_NewArrayBuffer(sess->ctx->jsc, (u8*)data, size, NULL, NULL, 0) : JS_NULL;
	JSValue ret = JS_Call(sess->ctx->jsc, fun, sess->obj, 1, &arg);
	if (JS_IsException(ret)) {
		js_dump_error(sess->ctx->jsc);
	}
	JS_FreeValue(sess->ctx->jsc, ret);
	JS_FreeValue(sess->ctx->jsc, fun);
	JS_FreeValue(sess->ctx->jsc, arg);
	gf_js_lock(sess->ctx->jsc, GF_FALSE);
	return size;
}
void js_sess_close(void *udta, GF_Err code)
{
	GF_HTTPOutSession *sess = (void *)udta;
	if (!sess || JS_IsUndefined(sess->obj)) return;

	gf_js_lock(sess->ctx->jsc, GF_TRUE);
	JSValue fun = JS_GetPropertyStr(sess->ctx->jsc, sess->obj, "close");
	JSValue arg = JS_NewInt32(sess->ctx->jsc, code);
	JSValue ret = JS_Call(sess->ctx->jsc, fun, sess->obj, 1, &arg);
	if (JS_IsException(ret)) {
		js_dump_error(sess->ctx->jsc);
	}
	JS_FreeValue(sess->ctx->jsc, ret);
	JS_FreeValue(sess->ctx->jsc, arg);
	JS_FreeValue(sess->ctx->jsc, fun);
	gf_js_lock(sess->ctx->jsc, GF_FALSE);
}

static JSValue httpout_js_send(JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv)
{
	JSClassID _classID;
	GF_HTTPOutSession *sess = JS_GetAnyOpaque(this_val, &_classID);

	if (!sess)
		return js_throw_err_msg(c, GF_BAD_PARAM, "send() called on invalid session\n");
	if (sess->async_pending!=1)
		return js_throw_err_msg(c, GF_BAD_PARAM, "send() called multiple times\n");

	JSValue ret = JS_GetPropertyStr(c, sess->obj, "body");
	if (JS_IsString(ret)) {
		const char *b = JS_ToCString(c, ret);
		sess->body_or_file = gf_strdup(b);
		JS_FreeCString(c, b);
	}
	JS_FreeValue(c, ret);

	ret = JS_GetPropertyStr(c, sess->obj, "reply");
	if (JS_ToInt32(c, &sess->reply, ret))
		sess->reply = 500;
	JS_FreeValue(c, ret);

	sess->content_length = 0;
	sess->use_chunk_transfer = GF_FALSE;
	JSValue hdrs = JS_GetPropertyStr(c, sess->obj, "headers_out");
	u32 i, nb_hdrs=0;
	ret = JS_GetPropertyStr(c, hdrs, "length");
	if (JS_ToInt32(c, &nb_hdrs, ret))
		nb_hdrs = 0;
	JS_FreeValue(c, ret);
	for (i=0; i<nb_hdrs; i++) {
		ret = JS_GetPropertyUint32(c, hdrs, i);
		JSValue rname = JS_GetPropertyStr(c, ret, "name");
		JSValue rval = JS_GetPropertyStr(c, ret, "value");
		const char *n = JS_ToCString(c, rname);
		const char *v = JS_ToCString(c, rval);
		if (n && v) {
			if (!sess->headers) sess->headers = gf_list_new();
			gf_list_add(sess->headers, gf_strdup(n));
			gf_list_add(sess->headers, gf_strdup(v));
			if (!stricmp(n, "Content-Length"))
				sess->content_length = atoi(v);
			if (!stricmp(n, "Transfer-Encoding") && !stricmp(v, "chunked") && !sess->http_type)
				sess->use_chunk_transfer=GF_TRUE;
		}
		if (n) JS_FreeCString(c, n);
		if (v) JS_FreeCString(c, v);
		JS_FreeValue(c, rname);
		JS_FreeValue(c, rval);
		JS_FreeValue(c, ret);
	}
	JS_FreeValue(c, hdrs);

	sess->async_pending = 2;
	sess->rt_udta = sess;
	sess->next_process_clock = 0;
	ret = JS_GetPropertyStr(c, sess->obj, "throttle");
	sess->cbk_throttle = NULL;
	if (JS_IsFunction(c, ret))
		sess->cbk_throttle = js_sess_throttle;
	JS_FreeValue(c, ret);

	ret = JS_GetPropertyStr(c, sess->obj, "close");
	sess->cbk_close = NULL;
	if (JS_IsFunction(c, ret))
		sess->cbk_close = js_sess_close;
	JS_FreeValue(c, ret);

	sess->cbk_read = NULL;
	if (sess->method_type==GF_HTTP_GET) {
		ret = JS_GetPropertyStr(c, sess->obj, "read");
		if (JS_IsFunction(c, ret))
			sess->cbk_read = js_sess_read;
		JS_FreeValue(c, ret);
	}
	sess->cbk_write = NULL;
	if (sess->reply && ((sess->method_type==GF_HTTP_PUT) || (sess->method_type==GF_HTTP_POST))) {
		ret = JS_GetPropertyStr(c, sess->obj, "write");
		sess->upload_type = 0;
		if (JS_IsFunction(c, ret)) {
			sess->upload_type = 1;
			sess->cbk_write = js_sess_write;
		}
		JS_FreeValue(c, ret);
		if (!sess->upload_type)
			return js_throw_err_msg(c, GF_BAD_PARAM, "Missing required callback function on_data for PUT/POST method\n");
	}

	return JS_UNDEFINED;
}

static s32 httpout_js_on_request(void *udta, GF_HTTPOutSession *sess, const char * method, const char *url, u32 auth_code, u32 nb_hdrs, const char **headers)
{
	JSContext *c = sess->ctx->jsc;
	if (!c) {
		sess->async_pending=2;
		return 0;
	}
	gf_js_lock(c, GF_TRUE);

	if (!JS_IsUndefined(sess->obj)) {
		JS_SetOpaque(sess->obj, NULL);
		JS_FreeValue(c, sess->obj);
	}

	sess->obj = JS_NewObject(c);
	JS_SetOpaque(sess->obj, sess);
	JS_SetPropertyStr(c, sess->obj, "method", JS_NewString(c, method ));
	JS_SetPropertyStr(c, sess->obj, "url", JS_NewString(c, url));
	JS_SetPropertyStr(c, sess->obj, "auth_code", JS_NewInt32(c, auth_code ));
	JS_SetPropertyStr(c, sess->obj, "send", JS_NewCFunction(c, httpout_js_send, "send", 0) );
	JS_SetPropertyStr(c, sess->obj, "reply", JS_NewInt32(c, 0));
	JS_SetPropertyStr(c, sess->obj, "tls", JS_NewBool(c, gf_dm_sess_use_tls(sess->http_sess) ? 1 : 0));
	JS_SetPropertyStr(c, sess->obj, "netid", JS_NewInt64(c, sess->socket ? (s64)(uintptr_t) sess->socket : 0));
	JS_SetPropertyStr(c, sess->obj, "IP", JS_NewString(c, sess->peer_address));
	JS_SetPropertyStr(c, sess->obj, "port", JS_NewInt32(c, sess->peer_port));

	JSValue hdrs = JS_NewArray(c);
	JS_SetPropertyStr(c, sess->obj, "headers_out", hdrs);
	hdrs = JS_NewArray(c);
	JS_SetPropertyStr(c, sess->obj, "headers_in", hdrs);
	u32 i, k=0;
	for (i=0; i<nb_hdrs; i+=2) {
		if (!headers[i] || !headers[i+1]) continue;
		JSValue h = JS_NewObject(c);
		JS_SetPropertyStr(c, h, "name", JS_NewString(c, headers[i] ));
		JS_SetPropertyStr(c, h, "value", JS_NewString(c, headers[i+1] ));
		JS_SetPropertyUint32(c, hdrs, k, h);
		k++;
	}

	JSValue ret = JS_Call(c, sess->ctx->request_fun, sess->ctx->js_obj, 1, &sess->obj);
	if (JS_IsException(ret)) {
		js_dump_error(c);
		JS_FreeValue(c, ret);
		JS_SetOpaque(sess->obj, NULL);
		JS_FreeValue(c, sess->obj);
		sess->obj = JS_UNDEFINED;
		gf_js_lock(c, GF_FALSE);
		sess->async_pending = 0;
		return 500;
	}
	JS_FreeValue(c, ret);

	gf_js_lock(c, GF_FALSE);
	return 0;
}

static void httpout_cleanup_js(GF_HTTPOutCtx *ctx)
{
	gf_js_lock(ctx->jsc, GF_TRUE);
	JS_FreeValue(ctx->jsc, ctx->request_fun);
	ctx->request_fun = JS_UNDEFINED;

	if (!ctx->owns_context)
		JS_FreeValue(ctx->jsc, ctx->js_obj);

	gf_js_lock(ctx->jsc, GF_FALSE);
	if (ctx->owns_context)
		gf_js_delete_context(ctx->jsc);
	ctx->jsc = NULL;
	ctx->owns_context = GF_FALSE;
}

JSValue httpout_bind_js(GF_Filter *f, JSContext *jsc, JSValueConst obj)
{
	GF_HTTPOutCtx *ctx = (GF_HTTPOutCtx *) gf_filter_get_udta(f);
	JSValue req_fun = JS_GetPropertyStr(jsc, obj, "on_request");
	if (! JS_IsFunction(jsc, req_fun)) {
		JS_FreeValue(jsc, req_fun);
		return js_throw_err_msg(jsc, GF_BAD_PARAM, "Object does not define an on_request function\n");
	}

	if (ctx->jsc) {
		httpout_cleanup_js(ctx);
	}
	ctx->jsc = jsc;
	ctx->js_obj = JS_DupValue(jsc, obj);
	ctx->request_fun = req_fun;
	ctx->on_request = httpout_js_on_request;
	return JS_UNDEFINED;
}
#endif

static void httpout_push_headers(GF_HTTPOutSession *sess)
{
	if (!sess->headers) return;
	while (gf_list_count(sess->headers)) {
		char *n = gf_list_pop_front(sess->headers);
		char *v = gf_list_pop_front(sess->headers);
		gf_dm_sess_set_header_ex(sess->http_sess, n, v, GF_FALSE);
		gf_free(n);
		gf_free(v);
	}
	gf_list_del(sess->headers);
	sess->headers=NULL;
}
static void httpout_sess_io(void *usr_cbk, GF_NETIO_Parameter *parameter)
{
	const char *durl="";
	char *url=NULL;
	char *full_path=NULL;
	char szFmt[100];
	char szDate[200];
	char szRange[200];
	char szETag[100];
	u64 modif_time=0;
	u32 body_size=0;
	const char *etag=NULL, *range=NULL;
	const char *mime = NULL;
	char *cors_origin = NULL;
	char *response_body = NULL;
	GF_Err e=GF_OK;
	Bool not_modified = GF_FALSE;
	Bool is_upload = GF_FALSE;
	Bool is_options = GF_FALSE;
	Bool is_head = GF_FALSE;
	Bool no_body = GF_FALSE;
	Bool send_cors;
	u32 i, count;
	GF_HTTPOutInput *source_pid = NULL;
	Bool source_pid_is_llhas_part = GF_FALSE;
	GF_HTTPOutSession *source_sess = NULL;
	GF_HTTPOutSession *sess = usr_cbk;
	HTTP_DIRInfo *the_dir=NULL;

	if (parameter->msg_type == GF_NETIO_REQUEST_SESSION) {
		parameter->error = httpout_new_subsession(sess, parameter->stream_id);
		return;
	}
	if (parameter->msg_type == GF_NETIO_CANCEL_STREAM) {
		sess->req_end_type = SESS_END_CANCEL;
		return;
	}

	if (parameter->msg_type != GF_NETIO_PARSE_REPLY) {
		parameter->error = GF_BAD_PARAM;
		return;
	}

	send_cors = GF_FALSE;
	sess->reply_code = 0;
	switch (parameter->reply) {
	case GF_HTTP_GET:
	case GF_HTTP_HEAD:
		break;
	case GF_HTTP_PUT:
	case GF_HTTP_POST:
	case GF_HTTP_DELETE:
		is_upload = GF_TRUE;
		break;
	case GF_HTTP_OPTIONS:
		is_options = GF_TRUE;
		break;
	default:
		sess->reply_code = 501;
		gf_dynstrcat(&response_body, "Method is not supported by GPAC", NULL);
		goto exit;
	}

	durl = gf_dm_sess_get_resource_name(sess->http_sess);
	if (!durl || (durl[0] != '/')) {
		sess->reply_code = 400;
		goto exit;
	}
	url = gf_url_percent_decode(durl);

	sess->file_pos = 0;
	sess->file_size = 0;
	sess->bytes_in_req = 0;
	sess->nb_ranges = 0;
	sess->do_log = httpout_do_log(sess, parameter->reply);
	sess->dir_desc = NULL;
	if (sess->comp_data) {
		gf_free(sess->comp_data);
		sess->comp_data=NULL;
	}

	if (!sess->async_pending && sess->ctx->on_request) {
		sess->async_pending = 1;
		sess->method_type = parameter->reply;
		sess->cbk_read = NULL;
		sess->cbk_write = NULL;
		sess->cbk_close = NULL;
		sess->cbk_throttle = NULL;

		u32 i=0, nb_hdrs=0;
		char **hdrs=NULL;
		while (1) {
			const char *name, *val;
			if (gf_dm_sess_enum_headers(sess->http_sess, &i, &name, &val)!=GF_OK)
				break;
			hdrs = gf_realloc(hdrs, sizeof(char*)*(nb_hdrs+2));
			if (!hdrs) break;
			hdrs[nb_hdrs] = (char*)name;
			hdrs[nb_hdrs+1] = (char*)val;
			nb_hdrs+=2;
		}
		sess->nb_bytes = sess->bytes_in_req = 0;

		if (sess->req_url) gf_free(sess->req_url);
		sess->req_url = gf_strdup(url);

		HTTP_DIRInfo *di=NULL;
		u32 di_len=0;
		Bool is_write = GF_FALSE;
		if ((parameter->reply==GF_HTTP_PUT) || (parameter->reply==GF_HTTP_POST) || (parameter->reply==GF_HTTP_DELETE))
			is_write=GF_TRUE;
		for (i=0; i<gf_list_count(sess->ctx->directories); i++) {
			HTTP_DIRInfo *adi = gf_list_get(sess->ctx->directories, i);
			if (is_write) {
				if (!adi->wu && !adi->wg) continue;
			} else {
				if (!adi->ru && !adi->rg) continue;
			}
			if (adi->name && strncmp(adi->name, url+1, adi->name_len))
				continue;
			if (!adi->name || (adi->name_len>di_len)) {
				di = adi;
				di_len = adi->name_len;
			}
		}
		u32 auth_code = 200;
		if (di) {
			sess->dir_desc = di;
			auth_code = httpout_auth_check(sess->dir_desc, gf_dm_sess_get_header(sess->http_sess, "Authorization"), GF_FALSE);
		}
		s32 ret = sess->ctx->on_request(sess->ctx->rt_udta, sess, get_method_name(parameter->reply), url, auth_code, nb_hdrs, (const char**)hdrs);
		gf_free(hdrs);
		if (ret>0) {
			sess->reply_code = ret;
			goto exit;
		}
	}
	if (sess->async_pending==1) {
		if (url) gf_free(url);
		return;
	}

	cors_origin = (char *) gf_dm_sess_get_header(sess->http_sess, "Origin");
	switch (sess->ctx->cors) {
	case CORS_ON:
		send_cors = GF_TRUE;
		break;
	case CORS_AUTO:
		if (cors_origin != NULL) {
			send_cors = GF_TRUE;
			break;
		}
	default:
		send_cors = GF_FALSE;
		break;
	}

	if (sess->async_pending==2) {
		sess->async_pending = 3;
		if (sess->reply) {
			sess->reply_code = sess->reply;
			goto exit;
		}
		//no reply set, regular process - if body is set and resolve to a file, serve this file
		if (sess->body_or_file) {
			if (gf_file_exists(sess->body_or_file))
				full_path = sess->body_or_file;
			else
				gf_free(sess->body_or_file);
			sess->body_or_file=NULL;
		}
	}

	//resolve name against upload dir, unless resolved by the on_request handler
	if (is_upload && !full_path) {
		if (!sess->ctx->has_write_dir && (sess->ctx->hmode!=MODE_SOURCE)) {
			sess->reply_code = 405;
			gf_dynstrcat(&response_body, "No write directory enabled on server", NULL);
			goto exit;
		}
		if (strstr(url, "../") || strstr(url, "..\\")) {
			sess->reply_code = 405;
			gf_dynstrcat(&response_body, "Invalid URL", NULL);
			goto exit;
		}
		if (sess->ctx->has_write_dir) {
			HTTP_DIRInfo *di=NULL;
			u32 di_len=0;
			for (i=0; i<gf_list_count(sess->ctx->directories); i++) {
				HTTP_DIRInfo *adi = gf_list_get(sess->ctx->directories, i);
				if (!adi->wu && !adi->wg) continue;
				if (adi->name && strncmp(adi->name, url+1, adi->name_len))
					continue;
				if (!adi->name || (adi->name_len>di_len)) {
					di = adi;
					di_len = adi->name_len;
				}
			}
			if (!di) {
				sess->reply_code = 400;
				goto exit;
			}

			u32 len = (u32) strlen(di->path);
			gf_dynstrcat(&full_path, di->path, NULL);
			if (!strchr("/\\", di->path[len-1]))
				gf_dynstrcat(&full_path, "/", NULL);

			if (di->name) {
				gf_dynstrcat(&full_path, url+di->name_len+1, NULL);
			} else {
				gf_dynstrcat(&full_path, url+1, NULL);
			}
			sess->dir_desc = di;

			sess->reply_code = httpout_auth_check(di, gf_dm_sess_get_header(sess->http_sess, "Authorization"), GF_TRUE);
			if (sess->reply_code != 200) {
				gf_free(full_path);
				full_path=NULL;
				goto exit;
			}
		} else if (sess->ctx->hmode==MODE_SOURCE) {
			full_path = gf_strdup(url+1);
		}
	}
	if (parameter->reply==GF_HTTP_DELETE)
		is_upload = GF_FALSE;

	if (is_upload) {
		const char *hdr;
		range = gf_dm_sess_get_header(sess->http_sess, "Range");

		if (sess->in_source) {
			sess->in_source->nb_dest--;
			sess->in_source = NULL;
		}
		sess->content_length = 0;
		hdr = gf_dm_sess_get_header(sess->http_sess, "Content-Length");
		if (hdr) {
			sscanf(hdr, LLU, &sess->content_length);
		}
		sess->use_chunk_transfer = GF_FALSE;
		hdr = gf_dm_sess_get_header(sess->http_sess, "Transfer-Encoding");
		if (hdr && !strcmp(hdr, "chunked")) {
			sess->use_chunk_transfer = GF_TRUE;
		} else {
			sess->http_type = gf_dm_sess_is_hmux(sess->http_sess);
			if (sess->http_type==GF_SESS_TYPE_HTTP3) sess->blockio = GF_FALSE;
		}
		sess->file_in_progress = GF_FALSE;
		sess->nb_bytes = 0;
		sess->done = GF_FALSE;
		gf_assert(full_path);
		if (sess->path) gf_free(sess->path);
		sess->path = full_path;
		if (sess->resource) gf_fclose(sess->resource);
		sess->resource = NULL;

		if (sess->ctx->maxs && sess->content_length && (sess->content_length>sess->ctx->maxs)) {
			char szTmp[100];
			sprintf(szTmp, "%u bytes", sess->ctx->maxs);
			sess->reply_code = 413;
			gf_dynstrcat(&response_body, "Maximum payload size allowed is ", NULL);
			gf_dynstrcat(&response_body, szTmp, NULL);
			goto exit;
		}

		if (sess->ctx->hmode==MODE_SOURCE) {
			if (range) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Cannot handle PUT/POST request as PID output with byte ranges (%s)\n", range));
				sess->reply_code = 416;
				gf_dynstrcat(&response_body, "Server running in source mode - cannot handle PUT/POST request with byte ranges ", NULL);
				gf_dynstrcat(&response_body, range, NULL);
				goto exit;
			}
			sess->upload_type = 1;
			sess->reconfigure_output = GF_TRUE;
		} else {
			if (gf_file_exists(sess->path))
				sess->upload_type = 2;
			else
				sess->upload_type = 1;

			sess->resource = gf_fopen(sess->path, range ? "rb+" : "wb");
			if (!sess->resource) {
				sess->reply_code = 403;
				gf_dynstrcat(&response_body, "File exists but cannot be open", NULL);
				goto exit;
			}
			if (!sess->content_length && !sess->use_chunk_transfer && !sess->http_type) {
				sess->reply_code = 411;
				gf_dynstrcat(&response_body, "No content length specified and chunked transfer not enabled", NULL);
				goto exit;
			}
			sess->file_size = gf_fsize(sess->resource);
		}
		sess->file_pos = 0;

		range = gf_dm_sess_get_header(sess->http_sess, "Range");
		if (!httpout_sess_parse_range(sess, (char *) range, &response_body)) {
			goto exit;
		}
		if (!sess->buffer) {
			sess->buffer = gf_malloc(sizeof(u8)*sess->ctx->block_size);
		}
		if (gf_list_find(sess->ctx->active_sessions, sess)<0) {
			gf_list_add(sess->ctx->active_sessions, sess);
			gf_sk_group_register(sess->ctx->sg, sess->socket);
		}
		sess->last_active_time = gf_sys_clock_high_res();

		if (sess->do_log) {
			sess->req_id = ++sess->ctx->req_id;
			sess->method_type = parameter->reply;
			if (range) {
				GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] REQ#"LLU" %s %s %s [range: %s] start%s\n", sess->req_id, sess->peer_address, get_method_name(sess->method_type), url+1, range, sess->use_chunk_transfer ? " chunk-transfer" : ""));
			} else {
				GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] REQ#"LLU" %s %s %s start%s\n", sess->req_id, sess->peer_address, get_method_name(sess->method_type), url+1, sess->use_chunk_transfer ? " chunk-transfer" : ""));
			}
		}
		sess->nb_consecutive_errors = 0;
		sess->req_start_time = gf_sys_clock_high_res();
		if (url) gf_free(url);
		gf_dm_sess_clear_headers(sess->http_sess);

		gf_dm_sess_set_timeout(sess->http_sess, sess->ctx->timeout/10);

		httpout_push_headers(sess);
		//send reply once we are done receiving
		assert(sess->nb_bytes==0);
		return;
	}

	/*first check active inputs*/
	count = gf_list_count(sess->ctx->inputs);
	//delete only accepts local files
	if (parameter->reply == GF_HTTP_DELETE)
		count = 0;

	Bool no_longer_avail = GF_FALSE;
	for (i=0; i<count; i++) {
		GF_HTTPOutInput *in = gf_list_get(sess->ctx->inputs, i);
		gf_assert(in->path[0] == '/');
		//matching name and input pid not done: file has been created and is in progress
		//if input pid done, try from file
		if (!strcmp(in->path, url)) {
			//source done in server mode with no storage, no longer available unless reopen is set
			if (in->done && !sess->ctx->has_read_dir && (!sess->ctx->reopen || (gf_filter_pid_is_eos(in->ipid) && !gf_filter_pid_is_flush_eos(in->ipid) ))) {
				no_longer_avail = GF_TRUE;
			} else if (!in->done) {
				source_pid = in;
				break;
			}
		}
		if (in->llhas_part_path && !strcmp(in->llhas_part_path, url) && !in->done) {
			source_pid = in;
			source_pid_is_llhas_part = GF_TRUE;
			break;
		}
		if (in->mem_files) {
			u32 j, count2 = gf_list_count(in->mem_files);
			for (j=0; j<count2; j++) {
				GF_HTTPFileIO *hio = gf_list_get(in->mem_files, j);
				if (hio->do_remove) continue;
				const char *fio_url = gf_fileio_resource_url(hio->fio);
				//skip "gmem"
				if (fio_url && !strcmp(fio_url+4, url)) {
					gf_dynstrcat(&full_path, gf_fileio_url(hio->fio), NULL);
					break;
				}
			}
			if (full_path) break;
		}
	}

	/*not resolved and no source matching, check file on disk*/
	if (!source_pid && !full_path) {
		count = gf_list_count(sess->ctx->directories);
		for (i=0; i<count; i++) {
			HTTP_DIRInfo *adi = gf_list_get(sess->ctx->directories, i);
			//only check roots
			if (adi->is_subpath) continue;
			char *res_url = url+1;
			if (adi->name) {
				if (strncmp(adi->name, url+1, adi->name_len)) continue;
				res_url += adi->name_len;
			}

			char *mdir = adi->path;
			u32 len = (u32) strlen(mdir);
			if (!len) continue;
			gf_dynstrcat(&full_path, mdir, NULL);
			if (!strchr("/\\", mdir[len-1]))
				gf_dynstrcat(&full_path, "/", NULL);

			char *querystring = strchr(res_url, '?');

			// ignore query string when looking for a file on disk
			if (querystring)
				querystring[0] = 0;

			gf_dynstrcat(&full_path, res_url, NULL);

			// restore query string in original url
			if (querystring)
				querystring[0] = '?';

			if (gf_file_exists(full_path) || gf_dir_exists(full_path) ) {
				the_dir = adi;
				break;
			}
			gf_free(full_path);
			full_path = NULL;
		}

		// check that the resolved absolute path is a child of a root and allowed to be accessed
		if (full_path) {
			HTTP_DIRInfo *di = NULL;
			u32 di_len = 0;

			char* full_path_res = gf_realpath(full_path, NULL); // allocates its results without gf_malloc

			if (full_path_res) {
				u32 full_path_len = (u32)strlen(full_path_res);

				for (i=0; i<count; i++) {
					Bool is_child = GF_TRUE;
					HTTP_DIRInfo *adi = gf_list_get(sess->ctx->directories, i);
					u32 adi_len = (u32) strlen(adi->path);

					char* adi_res = gf_realpath(adi->path, NULL); // we'll check the absolute file against the absolute root
					if (!adi_res) continue;

					u32 adi_res_len = (u32) strlen(adi_res);

					// if the root isn't a prefix of the file => denied
					if (strncmp(adi_res, full_path_res, adi_res_len)) {
						is_child = GF_FALSE;
					}

					// check for cases like root=/webroot file=/webroot_secret/file
					else if (full_path_len > adi_res_len) {

						char next_char = full_path_res[adi_res_len];
						if (next_char != '/' && next_char != '\\') {
							if (adi_res_len && adi->path[adi_res_len-1] != '/' && adi->path[adi_res_len-1] != '\\')
								is_child = GF_FALSE;
						}
					}

					// allowed
					if (is_child) {
						if (!di || (di_len < adi_len)) {
							di_len = adi_len;
							di = adi;
						}
					}
					free(adi_res);
				}
			}
			if (di)
				sess->dir_desc = di;
			else {
				// if di hasn't been set => denied
				gf_free(full_path);
				full_path=NULL;
			}
			free(full_path_res);
		}

		if (!full_path && !strcmp(url+1, "favicon.ico")) {
			char path[GF_MAX_PATH];
			if (gf_opts_default_shared_directory(path)) {
				gf_strcat(path, "/res/gpac.ico");
				if (gf_file_exists(path)) full_path = gf_strdup(path);
			}
		}
	}

	if (is_options && (!url || !strcmp(url, "*"))) {
		sess->reply_code = 204;
		goto exit;
	}

	if (sess->dir_desc) {
		sess->reply_code = httpout_auth_check(sess->dir_desc, gf_dm_sess_get_header(sess->http_sess, "Authorization"), GF_FALSE);
		if (sess->reply_code != 200) {
			if (full_path) gf_free(full_path);
			goto exit;
		}
	}

	if (!full_path && !source_pid) {
		if (!sess->ctx->dlist || strcmp(url, "/")) {
			sess->reply_code = 404;
			gf_dynstrcat(&response_body, "Resource ", NULL);
			gf_dynstrcat(&response_body, url, NULL);
			if (no_longer_avail)
				gf_dynstrcat(&response_body, " is no longer available", NULL);
			else
				gf_dynstrcat(&response_body, " cannot be resolved", NULL);
			goto exit;
		}
	}

	if (is_options) {
		sess->reply_code = 200;
		goto exit;
	}

	//check if request is HEAD or GET on a file being uploaded
	if (full_path && ((parameter->reply == GF_HTTP_GET) || (parameter->reply == GF_HTTP_HEAD))) {
		count = gf_list_count(sess->ctx->sessions);
		for (i=0; i<count; i++) {
			source_sess = gf_list_get(sess->ctx->sessions, i);
			if ((source_sess != sess) && !source_sess->done && source_sess->upload_type && !strcmp(source_sess->path, full_path)) {
				break;
			}
			source_sess = NULL;
		}
	}

	szETag[0] = 0;

	//session is on an active input being uploaded, always consider as modified
	if (source_pid && !sess->ctx->single_mode) {
		etag = NULL;
	}
	//resource is being uploaded, always consider as modified
	else if (source_sess) {
		etag = NULL;
	}
	//check ETag
	else if (full_path) {
		modif_time = gf_file_modification_time(full_path);
		if (modif_time) {
			sprintf(szETag, LLU, modif_time);
			etag = gf_dm_sess_get_header(sess->http_sess, "If-None-Match");
		}
	}

	range = sess->ctx->norange ? NULL : gf_dm_sess_get_header(sess->http_sess, "Range");

	if (sess->in_source) {
		sess->in_source->nb_dest--;
		sess->in_source = NULL;
	}
	sess->file_in_progress = GF_FALSE;
	sess->use_chunk_transfer = GF_FALSE;
	sess->put_in_progress = 0;
	sess->nb_bytes = 0;
	sess->upload_type = 0;

	if (parameter->reply==GF_HTTP_DELETE) {
		no_body = GF_TRUE;
		sess->upload_type = 0;
		if (sess->path) gf_free(sess->path);
		sess->path = full_path;
		if (sess->resource) gf_fclose(sess->resource);
		sess->resource = NULL;
		sess->file_pos = sess->file_size = 0;

		if (sess->ctx->mem_url) {
			e = GF_NOT_SUPPORTED;
		}
		else if (gf_file_exists(full_path)) {
			e = gf_file_delete(full_path);

			if (e) {
				sess->reply_code = 500;
				GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Error deleting file %s (full path %s)\n", url, full_path));
				gf_dynstrcat(&response_body, "Error while deleting ", NULL);
				gf_dynstrcat(&response_body, url, NULL);
				gf_dynstrcat(&response_body, ": ", NULL);
				gf_dynstrcat(&response_body, gf_error_to_string(e), NULL);
				goto exit;
			}
			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] Deleting file %s (full path %s)\n", url, full_path));

			if (sess->do_log) {
				sess->req_id = ++sess->ctx->req_id;
				GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] REQ#"LLU" %s DELETE %s\n", sess->req_id, sess->peer_address, url+1));
				sess->do_log = 0;
			}
		} else {
			e = GF_URL_ERROR;
		}
		range = NULL;
	}
	/*we have a source and we are not in record mode */
	else if (source_pid && sess->ctx->single_mode) {
		if (sess->path) gf_free(sess->path);
		sess->path = NULL;
		sess->in_source = source_pid;
		source_pid->nb_dest++;
		sess->send_init_data = GF_TRUE;
		source_pid->hold = GF_FALSE;

		sess->file_pos = sess->file_size = 0;
		sess->use_chunk_transfer = source_pid->use_cte;
	}
	/*we have matching etag*/
	else if (etag && !strcmp(etag, szETag) && !sess->ctx->no_etag) {
		if (sess->path) gf_free(sess->path);
		sess->path = full_path;
		not_modified = GF_TRUE;
	}
	/*we have the same URL, source file is setup and not modified, no need to resetup - byte-range is setup after */
	else if (!sess->in_source && sess->resource && (sess->last_file_modif == modif_time) && sess->path && full_path && !strcmp(sess->path, full_path) ) {
		gf_free(full_path);
		sess->file_pos = 0;
	}
	else {
		if (sess->path) gf_free(sess->path);
		if (source_pid) {
			//source_pid->resource may be NULL at this point (PID created but no data written yet), typically happens on manifest PIDs or init segments
			sess->in_source = source_pid;
			source_pid->nb_dest++;
			source_pid->hold = GF_FALSE;
			sess->send_init_data = GF_TRUE;
			sess->in_source_is_llhas_part = source_pid_is_llhas_part;

			sess->file_in_progress = GF_TRUE;
			gf_assert(!full_path);
			gf_assert(source_pid->local_path);
			if (source_pid_is_llhas_part)
				full_path = gf_strdup(source_pid->llhas_part_local_path);
			else
				full_path = gf_strdup(source_pid->local_path);
			sess->use_chunk_transfer = source_pid->use_cte;
			sess->file_size = 0;
		}
		sess->path = full_path;
		if (!full_path || gf_dir_exists(full_path)) {
			if (sess->ctx->dlist) {
				range = NULL;
				if (!strcmp(url, "/")) {
					response_body = httpout_create_listing(sess->ctx, (char *) url, NULL);
				} else {
					response_body = httpout_create_listing(sess->ctx, full_path, the_dir ? the_dir : sess->dir_desc);
				}
				sess->file_size = sess->file_pos = 0;
			} else {
				sess->reply_code = 403;
				gf_dynstrcat(&response_body, "Directory browsing is not allowed", NULL);
				goto exit;
			}
		} else {
			GF_FilterProbeScore probe_score=GF_FPROBE_NOT_SUPPORTED;

			if (sess->resource) gf_fclose(sess->resource);
			//no need to use gf_fopen_ex in mem mode, since the fullpath is the gfio:// URL of the mem resource
			sess->resource = gf_fopen(full_path, "rb");
			//we may not have the file if it is currently being created
			if (!sess->resource && !sess->in_source) {
				sess->reply_code = 500;
				gf_dynstrcat(&response_body, "File exists but no read access", NULL);
				goto exit;
			}
			//warning, sess->resource may still be NULL here !

			mime = source_pid ? source_pid->mime : NULL;
			//probe for mime
			if (!mime && sess->resource) {
				u8 probe_buf[5001];
				u32 read = (u32) gf_fread(probe_buf, 5000, sess->resource);
				if ((s32) read < 0) {
					if (source_sess) {
						read = 0;
					} else {
						sess->reply_code = 500;
						gf_dynstrcat(&response_body, "File opened but read operation failed", NULL);
						goto exit;
					}
				}
				if (read) {
					probe_buf[read] = 0;
					mime = gf_filter_probe_data(sess->ctx->filter, probe_buf, read, &probe_score);
				}
			}
			//set some default mimes for wasm and JS
			if (!mime || (probe_score<=GF_FPROBE_MAYBE_SUPPORTED)) {
				const char *ext = gf_file_ext_start(full_path);
				if (ext) {
					ext++;
					if (!strcmp(ext, "wasm")) mime = "application/wasm";
					if (!strcmp(ext, "js")) mime = "application/ecmascript";
				}
			}
			if (source_sess) {
				//use uploaded size on source as max file size for this request
				sess->file_size = source_sess->file_pos;
				//we cannot disable CTE in this case for now as the source is still uploading
				//we would need to postpone the request until upload is done
				sess->use_chunk_transfer = GF_TRUE;
				sess->put_in_progress = 1;
			} else if (sess->resource) {
				//get file size, might be incomplete if file writing is in progress
				sess->file_size = gf_fsize(sess->resource);
			} else {
				sess->file_size = 0;
			}
		}
		sess->file_pos = 0;
		sess->bytes_in_req = sess->file_size;

		if (sess->mime) gf_free(sess->mime);
		sess->mime = ( mime && strcmp(mime, "*")) ? gf_strdup(mime) : NULL;
		sess->last_file_modif = gf_file_modification_time(full_path);
	}

	//parse byte range except if associated input in single mode where byte ranges are ignored
	//or if not modified: a 304 reply has no body, so the range does not apply
	if (!not_modified && (!sess->in_source || !sess->ctx->single_mode) && !httpout_sess_parse_range(sess, (char *) range, &response_body)) {
		goto exit;
	}

	if (not_modified) {
		sess->reply_code = 304;
	} else if (sess->nb_ranges) {
		sess->reply_code = 206;
	} else if ((parameter->reply==GF_HTTP_DELETE) && (e==GF_URL_ERROR)) {
		sess->reply_code = 204;
	} else {
		sess->reply_code = 200;
	}

	u32 content_encoding=0;
	const char *encode = (char *) gf_dm_sess_get_header(sess->http_sess, "Accept-Encoding");
	if (encode) {
		if (strstr(encode, "gzip")) content_encoding=1;
		else if (strstr(encode, "deflate")) content_encoding=2;
	}


	//copy range for logs before resetting session headers
	if (sess->do_log && range) {
		gf_strcpy(szRange, range);
	} else {
		szRange[0] = 0;
	}
	//copy cors origin
	if (cors_origin)
		cors_origin = gf_strdup(cors_origin);

	gf_dm_sess_clear_headers(sess->http_sess);

	gf_dm_sess_set_header(sess->http_sess, "Server", sess->ctx->user_agent);

	httpout_format_date(gf_net_get_utc(), szDate, GF_FALSE);
	gf_dm_sess_set_header(sess->http_sess, "Date", szDate);

	if (send_cors) {
		gf_dm_sess_set_header(sess->http_sess, "Access-Control-Allow-Origin", cors_origin ? cors_origin : "*");
		gf_dm_sess_set_header(sess->http_sess, "Access-Control-Expose-Headers", "*");
		//for wasm sharedarraybuffer
		gf_dm_sess_set_header(sess->http_sess, "Cross-Origin-Embedder-Policy", "require-corp");
		gf_dm_sess_set_header(sess->http_sess, "Cross-Origin-Opener-Policy", "same-origin");
//		gf_dm_sess_set_header(sess->http_sess, "Cross-Origin-Resource-Policy", "cross-origin");
	}
	if (cors_origin) gf_free(cors_origin);

#ifdef GPAC_HAS_QUIC
	if ((sess->http_type!=GF_SESS_TYPE_HTTP3) && sess->ctx->quic_sock) {
		char szTmp[100];
		sprintf(szTmp, "h3=\":%u\"", sess->ctx->quic_port);
		gf_dm_sess_set_header(sess->http_sess, "Alt-svc", szTmp);
	}
#endif

	if (sess->ctx->sutc) {
		sprintf(szFmt, LLU, gf_net_get_utc() );
		gf_dm_sess_set_header(sess->http_sess, "Server-UTC", szFmt);
	}

	if (parameter->reply == GF_HTTP_HEAD) {
		is_head = GF_TRUE;
		no_body = GF_TRUE;
	}

	if (sess->ctx->close) {
		gf_dm_sess_set_header(sess->http_sess, "Connection", "close");
	} else {
		gf_dm_sess_set_header(sess->http_sess, "Connection", "keep-alive");
		if (sess->ctx->timeout) {
			sprintf(szFmt, "timeout=%d", sess->ctx->timeout);
			gf_dm_sess_set_header(sess->http_sess, "Keep-Alive", szFmt);
		}
	}

	if (response_body) {
		body_size = (u32) strlen(response_body);
		gf_dm_sess_set_header(sess->http_sess, "Content-Type", "text/html");
		sprintf(szFmt, "%d", body_size);
		gf_dm_sess_set_header(sess->http_sess, "Content-Length", szFmt);
	}
	//for HEAD/GET only
	else if (!not_modified && (parameter->reply!=GF_HTTP_DELETE) ) {
		if (!sess->in_source && !sess->ctx->no_etag && szETag[0]) {
			gf_dm_sess_set_header(sess->http_sess, "ETag", szETag);
			if (sess->ctx->cache_control) {
				gf_dm_sess_set_header(sess->http_sess, "Cache-Control", sess->ctx->cache_control);
			}
		} else if (sess->in_source && !sess->ctx->has_read_dir) {
			sess->nb_ranges = 0;
			gf_dm_sess_set_header(sess->http_sess, "Cache-Control", "no-cache, no-store");
		}
		//setup compression if asked, only if no chunk transfer and no ranges
		if (!is_head && !sess->use_chunk_transfer && !sess->nb_ranges
			&& !sess->file_in_progress && content_encoding
			&& (sess->file_size<=sess->ctx->zmax)
		) {
			u8 *data;
			u32 osize;
			if (gf_file_load_data_filep(sess->resource, &data, &osize)==GF_OK) {
				u32 comp_size=0;
				//only compress text files
				if (gf_utf8_is_legal(data, osize)
					&& (gf_gz_compress_payload_ex((u8 **) &data, osize, &comp_size, 0, GF_FALSE, NULL, (content_encoding==1) ? GF_COMP_GZ : GF_COMP_ZLIB) == GF_OK)
				) {
					sess->comp_data = data;
					data = NULL;
					sess->file_size = comp_size;
					sess->bytes_in_req = comp_size;
					gf_dm_sess_set_header(sess->http_sess, "Content-Encoding", (content_encoding==1) ? "gzip" : "deflate");
				}
				if (data) gf_free(data);
			}
			gf_fseek(sess->resource, 0, SEEK_SET);
		}
		//only put content length if not using chunk transfer - bytes_in_req may be > 0 if we have a byte range on a chunk-transfer session
		if ((sess->bytes_in_req || (sess->nb_ranges==1)) && !sess->use_chunk_transfer) {
			sprintf(szFmt, LLU, sess->bytes_in_req);
			gf_dm_sess_set_header(sess->http_sess, "Content-Length", szFmt);
		}
		mime = sess->in_source ? sess->in_source->mime : mime;
		if (mime && !strcmp(mime, "*")) mime = NULL;
		if (mime) {
			gf_dm_sess_set_header(sess->http_sess, "Content-Type", mime);
		}
		//data comes either directly from source pid, or from file written by source pid, we must use chunk transfer
		if (!is_head && sess->use_chunk_transfer) {
			gf_dm_sess_set_header(sess->http_sess, "Transfer-Encoding", "chunked");
		}

		if (!is_head && sess->nb_ranges) {
			char *ranges = NULL;
			//BNF: UNIT SP range, no bytes= as in request Range header ...
			gf_dynstrcat(&ranges, "bytes ", NULL);
			for (i=0; i<sess->nb_ranges; i++) {
				if (sess->ranges[i].end==-1) {
					sprintf(szFmt, LLD"-/*", sess->ranges[i].start);
				} else if (sess->in_source || !sess->file_size) {
					sprintf(szFmt, LLD"-"LLD"/*", sess->ranges[i].start, sess->ranges[i].end);
				} else {
					sprintf(szFmt, LLD"-"LLD"/"LLU, sess->ranges[i].start, sess->ranges[i].end, sess->file_size);
				}
				gf_dynstrcat(&ranges, szFmt, i ? ", " : NULL);
			}
			gf_dm_sess_set_header(sess->http_sess, "Content-Range", ranges);
			gf_free(ranges);
		}

		if (sess->in_source && sess->ctx->ice) {
			const GF_PropertyValue *p;
			u32 sr=0, br=0, nb_ch=0, p_idx;
			u32 w=0, h=0;
			p = gf_filter_pid_get_property(sess->in_source->ipid, GF_PROP_PID_SAMPLE_RATE);
			if (p) sr = p->value.uint;
			p = gf_filter_pid_get_property(sess->in_source->ipid, GF_PROP_PID_NUM_CHANNELS);
			if (p) nb_ch = p->value.uint;
			p = gf_filter_pid_get_property(sess->in_source->ipid, GF_PROP_PID_BITRATE);
			if (p) br = p->value.uint;

			p = gf_filter_pid_get_property(sess->in_source->ipid, GF_PROP_PID_WIDTH);
			if (p) w = p->value.uint;
			p = gf_filter_pid_get_property(sess->in_source->ipid, GF_PROP_PID_HEIGHT);
			if (p) h = p->value.uint;

			if (sr || br || nb_ch) {
				if (sr && br && nb_ch)
					sprintf(szFmt, "samplerate=%d;channels=%d;bitrate=%d", sr, nb_ch, br);
				else if (sr && nb_ch)
					sprintf(szFmt, "samplerate=%d;channels=%d", sr, nb_ch);
				else if (sr && br)
					sprintf(szFmt, "samplerate=%d;bitrate=%d", sr, br);
				else if (nb_ch && br)
					sprintf(szFmt, "channels=%d;bitrate=%d", nb_ch, br);
				else if (nb_ch)
					sprintf(szFmt, "channels=%d", nb_ch);
				else
					sprintf(szFmt, "bitrate=%d", br);

				gf_dm_sess_set_header(sess->http_sess, "ice-audio-info", szFmt);
			}
			if (w && h) {
				sprintf(szFmt, "width=%d;height=%d", w, h);
				gf_dm_sess_set_header(sess->http_sess, "ice-video-info", szFmt);
			}

			if (br) {
				sprintf(szFmt, "%d", br);
				gf_dm_sess_set_header(sess->http_sess, "icy-br", szFmt);
			}
			gf_dm_sess_set_header(sess->http_sess, "icy-pub", "1");
			GF_PropertyEntry *pe=NULL;
			p = gf_filter_pid_get_info(sess->in_source->ipid, GF_PROP_PID_SERVICE_NAME, &pe);
			if (p && p->value.string) {
				gf_dm_sess_set_header(sess->http_sess, "icy-name", p->value.string);
			}
			gf_filter_release_property(pe);

			p_idx = 0;
			while (1) {
				const char *pname;
				p = gf_filter_pid_enum_properties(sess->in_source->ipid, &p_idx, NULL, &pname);
				if (!p) break;
				if (!pname || strncmp(pname, "ice-", 4)) continue;
				if (!p->value.string) continue;
				gf_dm_sess_set_header(sess->http_sess, pname, p->value.string);
			}
		}
	}

	for (i=0; i<sess->ctx->hdrs.nb_items; i+=2) {
		char *hdr=sess->ctx->hdrs.vals[i];
		char *val=sess->ctx->hdrs.vals[i+1];
		gf_dm_sess_set_header(sess->http_sess, hdr, val);
	}
	httpout_push_headers(sess);

	GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] Sending response to %s\n", sess->peer_address));

	if (sess->do_log) {
		sess->req_id = ++sess->ctx->req_id;
		sess->method_type = parameter->reply;
		sess->req_start_time = gf_sys_clock_high_res();
#ifndef GPAC_DISABLE_LOG
		u32 log_level = (sess->reply_code>=400) ? GF_LOG_WARNING : GF_LOG_INFO;
#endif
		if (not_modified) {
			GF_LOG(log_level, GF_LOG_ALL, ("[HTTPOut] REQ#"LLU" %s %s %s: reply %d\n", sess->req_id, sess->peer_address, get_method_name(sess->method_type), url+1, sess->reply_code));
		} else if (szRange[0]) {
			GF_LOG(log_level, GF_LOG_ALL, ("[HTTPOut] REQ#"LLU" %s %s %s [range: %s] start%s\n", sess->req_id, sess->peer_address, get_method_name(sess->method_type), url+1, szRange, sess->use_chunk_transfer ? " chunk-transfer" : ""));
		} else {
			GF_LOG(log_level, GF_LOG_ALL, ("[HTTPOut] REQ#"LLU" %s %s %s start%s\n", sess->req_id, sess->peer_address, get_method_name(sess->method_type), url+1, sess->use_chunk_transfer ? " chunk-transfer" : ""));
		}
	}

	sess->nb_consecutive_errors = 0;
	sess->req_end_type = SESS_END_OK;
	gf_assert(sess->reply_code);
	e = gf_dm_sess_send_reply(sess->http_sess, sess->reply_code, response_body, response_body ? (u32) strlen(response_body) : 0, no_body);
	sess->headers_done = GF_TRUE;
	sess->http_type = gf_dm_sess_is_hmux(sess->http_sess);
	if (sess->http_type==GF_SESS_TYPE_HTTP3) sess->blockio = GF_FALSE;

	if (url) gf_free(url);
	if (!sess->buffer) {
		sess->buffer = gf_malloc(sizeof(u8)*sess->ctx->block_size);
	}
	if (response_body) {
		gf_free(response_body);
		httpout_mark_session_done(sess);
	} else if (parameter->reply == GF_HTTP_DELETE) {
		httpout_mark_session_done(sess);
	} else if (parameter->reply == GF_HTTP_HEAD) {
		sess->done = GF_FALSE;
		sess->file_pos = sess->file_size;
	} else {
		sess->done = GF_FALSE;
		if (gf_list_find(sess->ctx->active_sessions, sess)<0) {
			gf_list_add(sess->ctx->active_sessions, sess);
			gf_sk_group_register(sess->ctx->sg, sess->socket);
		}
		if (not_modified) {
			httpout_mark_session_done(sess);
		}
	}

	if (e<0) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Error sending reply: %s\n", gf_error_to_string(e)));
		httpout_mark_session_done(sess);
	}

	if (sess->done)
		sess->headers_done = GF_FALSE;

	gf_dm_sess_clear_headers(sess->http_sess);

	if (sess->done) {
		sess->done = GF_FALSE;
		httpout_sess_flush_close(sess, GF_FALSE, GF_TRUE);
	}
	sess->last_active_time = gf_sys_clock_high_res();
	return;

exit:

	if (cors_origin && ((sess->reply_code==200) || (sess->reply_code==401)))
		send_cors = GF_TRUE;

	gf_dm_sess_clear_headers(sess->http_sess);

	gf_dm_sess_set_header(sess->http_sess, "Server", sess->ctx->user_agent);

	httpout_format_date(gf_net_get_utc(), szDate, GF_FALSE);
	gf_dm_sess_set_header(sess->http_sess, "Date", szDate);

	sess->nb_consecutive_errors++;
	if (sess->nb_consecutive_errors == sess->ctx->max_client_errors) {
		gf_dm_sess_set_header(sess->http_sess, "Connection", "close");
	} else {
		sess->last_active_time = gf_sys_clock_high_res();
	}

	if (is_options) {
		if (sess->ctx->hmode==MODE_SOURCE) {
			gf_dm_sess_set_header(sess->http_sess, "Allow", "POST,PUT,OPTIONS");
		} else if (sess->ctx->has_write_dir) {
			gf_dm_sess_set_header(sess->http_sess, "Allow", "GET,POST,PUT,DELETE,HEAD,OPTIONS");
		} else {
			gf_dm_sess_set_header(sess->http_sess, "Allow", "GET,HEAD,OPTIONS");
		}
	}
	if (send_cors) {
		gf_dm_sess_set_header(sess->http_sess, "Access-Control-Allow-Origin", "*");
		gf_dm_sess_set_header(sess->http_sess, "Access-Control-Expose-Headers", "*");
		//for wasm sharedarraybuffer
		gf_dm_sess_set_header(sess->http_sess, "Cross-Origin-Embedder-Policy", "require-corp");
		gf_dm_sess_set_header(sess->http_sess, "Cross-Origin-Opener-Policy", "same-origin");
//		gf_dm_sess_set_header(sess->http_sess, "Cross-Origin-Resource-Policy", "cross-origin");

		if (is_options) {
			gf_dm_sess_set_header(sess->http_sess, "Access-Control-Allow-Methods", "*");
			gf_dm_sess_set_header(sess->http_sess, "Access-Control-Allow-Headers", "*");
		}
	}
#ifdef GPAC_HAS_QUIC
	if ((sess->http_type!=GF_SESS_TYPE_HTTP3) && sess->ctx->quic_sock) {
		char szTmp[100];
		sprintf(szTmp, "h3=\":%u\"", sess->ctx->quic_port);
		gf_dm_sess_set_header(sess->http_sess, "Alt-svc", szTmp);
	}
#endif

	if (sess->reply_code == 401) {
		gf_dm_sess_set_header(sess->http_sess, "WWW-Authenticate", "Basic");
	}
	if (sess->reply_code == 416) {
		sprintf(szFmt, "bytes */"LLU, sess->file_size);
		gf_dm_sess_set_header(sess->http_sess, "Content-Range", szFmt);
	}

	if (response_body || sess->body_or_file) {
		body_size = (u32) strlen(response_body ? response_body : sess->body_or_file);
		if (response_body)
			gf_dm_sess_set_header(sess->http_sess, "Content-Type", "text/plain");

		sprintf(szFmt, "%d", body_size);
		gf_dm_sess_set_header(sess->http_sess, "Content-Length", szFmt);
	}
	else if (is_options) {
		//if this header is not present, firefox may timeout on preflight
		gf_dm_sess_set_header(sess->http_sess, "Content-Length", "0");
	}

	if (sess->ctx->sutc) {
		sprintf(szFmt, LLU, gf_net_get_utc() );
		gf_dm_sess_set_header(sess->http_sess, "Server-UTC", szFmt);
	}

	if ((sess->reply_code>=200) && (sess->reply_code<300)) {
		if (sess->cbk_read || sess->cbk_write) {
			if (sess->cbk_read && !sess->content_length) {
				gf_dm_sess_set_header(sess->http_sess, "Transfer-Encoding", "chunked");
				sess->use_chunk_transfer=GF_TRUE;
			}
			if (!sess->buffer) {
				sess->buffer = gf_malloc(sizeof(u8)*sess->ctx->block_size);
			}
			sess->http_type = gf_dm_sess_is_hmux(sess->http_sess);
		}
	}

	httpout_push_headers(sess);

	//upload with custom IO, do not send reply
	if (sess->cbk_write && (sess->reply_code<400) ) {
	} else {
		char *body = (sess->body_or_file || sess->cbk_read) ? sess->body_or_file : response_body;
		gf_dm_sess_send_reply(sess->http_sess, sess->reply_code, body, body ? (u32) strlen(body) : 0, GF_FALSE);
	}
	sess->http_type = gf_dm_sess_is_hmux(sess->http_sess);
	if (sess->http_type==GF_SESS_TYPE_HTTP3) sess->blockio = GF_FALSE;

	if (response_body) gf_free(response_body);
	if (sess->body_or_file) {
		gf_free(sess->body_or_file);
		sess->body_or_file=NULL;
	}
	gf_dm_sess_clear_headers(sess->http_sess);

	if (sess->do_log) {
		sess->req_id = ++sess->ctx->req_id;
		if (sess->reply_code<204) {
			GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] REQ#"LLU" %s %s %s OK\n", sess->req_id, sess->peer_address, get_method_name(parameter->reply), url ? (url+1) : ""));
		} else {
			GF_LOG(GF_LOG_WARNING, GF_LOG_ALL, ("[HTTPOut] REQ#"LLU" %s %s %s error %d\n", sess->req_id, sess->peer_address, get_method_name(parameter->reply), url ? (url+1) : "", sess->reply_code));
		}
	}

	if (url) gf_free(url);
	sess->req_end_type = SESS_END_OK;
	sess->headers_done = GF_FALSE;

	if ((sess->reply_code>=200) && (sess->reply_code<300)) {
		if (sess->cbk_read || sess->cbk_write) {
			if (sess->cbk_read) sess->headers_done = GF_TRUE;
			sess->done = GF_FALSE;
			return;
		}
	}
	sess->upload_type = 0;

	httpout_sess_flush_close(sess, GF_FALSE, GF_TRUE);

	if (!sess->http_type && (sess->ctx->close || (sess->nb_consecutive_errors == sess->ctx->max_client_errors))) {
		sess->force_destroy = GF_TRUE;
	} else if (sess->http_sess) {
		gf_dm_sess_server_reset(sess->http_sess);
	}
	return;
}

enum
{
	HTTP_PUT_HEADER_ENCODING=0,
	HTTP_PUT_HEADER_MIME,
	HTTP_PUT_HEADER_RANGE,
	HTTP_PUT_HEADER_DONE
};

static void httpout_in_io_ex(void *usr_cbk, GF_NETIO_Parameter *parameter, Bool is_llhas)
{
	GF_HTTPOutInput *in =usr_cbk;

	u32 *cur_header = is_llhas ? &in->llhas_cur_header : &in->cur_header;

	if (parameter->msg_type==GF_NETIO_GET_METHOD) {
		if (in->is_delete)
			parameter->name = "DELETE";
		else
			parameter->name = in->ctx->post ? "POST" : "PUT";

		*cur_header = HTTP_PUT_HEADER_ENCODING;
		return;
	}
	if (parameter->msg_type==GF_NETIO_GET_HEADER) {
		parameter->name = parameter->value = NULL;

		if (in->is_delete) return;

		switch (*cur_header) {
		case HTTP_PUT_HEADER_ENCODING:

			if (!in->use_cte) {
				parameter->name = "Content-Length";
				sprintf(in->range_hdr, "%u", in->file_size);
				parameter->value = in->range_hdr;
			} else {
				parameter->name = "Transfer-Encoding";
				parameter->value = "chunked";
			}

			if (in->mime)
				*cur_header = HTTP_PUT_HEADER_MIME;
			else
				*cur_header = in->write_start_range ? HTTP_PUT_HEADER_RANGE : HTTP_PUT_HEADER_DONE;
			break;
		case HTTP_PUT_HEADER_MIME:
			parameter->name = "Content-Type";
			parameter->value = in->mime;
			*cur_header = HTTP_PUT_HEADER_DONE;
			//range only for non LLHAS
			if (in->write_start_range && !is_llhas)
				in->cur_header = HTTP_PUT_HEADER_RANGE;
			break;
		case HTTP_PUT_HEADER_RANGE:
			parameter->name = "Range";
			if (in->write_end_range) {
				sprintf(in->range_hdr, "bytes="LLU"-"LLU, in->write_start_range, in->write_end_range);
			} else {
				sprintf(in->range_hdr, "bytes="LLU"-", in->write_start_range);
			}
			parameter->value = in->range_hdr;
			in->cur_header = HTTP_PUT_HEADER_DONE;
			break;
		default:
			parameter->name = NULL;
			parameter->value = NULL;
			if (2 * ( *cur_header - HTTP_PUT_HEADER_DONE) < in->ctx->hdrs.nb_items) {
				u32 h_idx = 2*( *cur_header - HTTP_PUT_HEADER_DONE);
				parameter->name = in->ctx->hdrs.vals[h_idx];
				parameter->value = in->ctx->hdrs.vals[h_idx+1];
				*cur_header = *cur_header+1;
			}
			break;
		}
	}
}

static void httpout_in_io(void *usr_cbk, GF_NETIO_Parameter *parameter)
{
	httpout_in_io_ex(usr_cbk, parameter, GF_FALSE);
}
static void httpout_in_io_llhas(void *usr_cbk, GF_NETIO_Parameter *parameter)
{
	httpout_in_io_ex(usr_cbk, parameter, GF_TRUE);
}

static void httpout_configure_directories(GF_HTTPOutCtx *ctx)
{
	u32 i;
	Bool has_gmem = GF_FALSE;
	ctx->has_read_dir = GF_FALSE;
	ctx->has_write_dir = GF_FALSE;
	ctx->directories = gf_list_new();
	for (i=0; i<ctx->rdirs.nb_items; i++) {
		char *dpath = ctx->rdirs.vals[i];
		if (gf_file_exists(dpath)) {
			GF_Config *rules = gf_cfg_new(NULL, dpath);
			u32 j, count = gf_cfg_get_section_count(rules);
			for (j=0; j<count; j++) {
				const char *dname = gf_cfg_get_section_name(rules, j);
				if (!strcmp(dpath, "gmem")) {
					if (has_gmem) {
						GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Only a single gmem directory can be specified, ignoring rule\n"));
						continue;
					}
					has_gmem = GF_TRUE;
				}
				//we allow for non-existing directory names for virtual services

				const char *fnames = gf_cfg_get_key(rules, dname, "filters");
				if (fnames && strcmp(fnames, "*") && strcmp(fnames, "all")) {
					if (!strstr(fnames, "httpout")) continue;
				}
				HTTP_DIRInfo *di;
				GF_SAFEALLOC(di, HTTP_DIRInfo);
				di->path = gf_strdup(dname);
				gf_list_add(ctx->directories, di);
				di->name = (char*)gf_cfg_get_key(rules, dname, "name");
				if (di->name) {
					di->name = gf_strdup(di->name);
					di->name_len = (u32) strlen(di->name);
					if (di->name[di->name_len-1] != '/') {
						gf_dynstrcat(&di->name, "/", NULL);
						di->name_len += 1;
					}
				}
				di->ru = (char*)gf_cfg_get_key(rules, dname, "ru");
				if (di->ru) di->ru = gf_strdup(di->ru);
				di->rg = (char*)gf_cfg_get_key(rules, dname, "rg");
				if (di->rg) di->rg = gf_strdup(di->rg);
				di->wu = (char*)gf_cfg_get_key(rules, dname, "wu");
				if (di->wu) di->wu = gf_strdup(di->wu);
				di->wg = (char*)gf_cfg_get_key(rules, dname, "wg");
				if (di->wg) di->wg = gf_strdup(di->wg);

				if (di->wu || di->wg) ctx->has_write_dir = GF_TRUE;
				ctx->has_read_dir = GF_TRUE;
			}
			gf_cfg_del(rules);
		} else {
			HTTP_DIRInfo *di;
			if (!strcmp(dpath, "gmem")) {
				if (has_gmem) continue;
				has_gmem = GF_TRUE;
			} else if (!gf_dir_exists(dpath)) {
				GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] No such directory \"%s\": creating\n", dpath));
				GF_Err err = gf_mkdir(dpath);
				if (err) {
					GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Failed to create directory \"%s\", ignoring rule\n", dpath));
					continue;
				}
			}
			GF_SAFEALLOC(di, HTTP_DIRInfo);
			di->path = gf_strdup(dpath);
			gf_list_add(ctx->directories, di);
			ctx->has_read_dir = GF_TRUE;
		}
	}
	if (ctx->wdir) {
		HTTP_DIRInfo *di;
		GF_SAFEALLOC(di, HTTP_DIRInfo);
		di->path = gf_strdup(ctx->wdir);
		di->wu = gf_strdup("$ALL");
		gf_list_add(ctx->directories, di);
		ctx->has_write_dir = GF_TRUE;
	}

	u32 count = gf_list_count(ctx->directories);
	for (i=0; i<count; i++) {
		HTTP_DIRInfo *di = gf_list_get(ctx->directories, i);
		u32 j, len = (u32) strlen(di->path);
		for (j=0; j<count; j++) {
			if (i==j) continue;
			HTTP_DIRInfo *adi = gf_list_get(ctx->directories, j);
			if (adi->is_subpath) continue;
			u32 alen = (u32) strlen(adi->path);
			if (alen>len) {
				if (!strncmp(di->path, adi->path, len)) adi->is_subpath = GF_TRUE;
			} else if (alen<len) {
				if (!strncmp(adi->path, di->path, alen)) di->is_subpath = GF_TRUE;
			}
		}
	}

	if (has_gmem) {
		ctx->mem_fileio = gf_fileio_new("gmem", NULL, httpio_open, httpio_seek, httpio_read, httpio_write, httpio_tell, httpio_eof, NULL);
		ctx->mem_url = gf_fileio_url(ctx->mem_fileio);
		if (ctx->max_cache_segs==0) ctx->max_cache_segs = 1;
		else if (ctx->max_cache_segs<0) ctx->max_cache_segs = -ctx->max_cache_segs;

		ctx->has_read_dir = GF_TRUE;

#ifdef GPAC_ENABLE_COVERAGE
		if (gf_sys_is_cov_mode()) {
			httpio_eof(ctx->mem_fileio);
		}
#endif
	}
}

static GF_Err httpout_configure_pid(GF_Filter *filter, GF_FilterPid *pid, Bool is_remove)
{
	const GF_PropertyValue *p;
	GF_HTTPOutInput *pctx;
	GF_HTTPOutCtx *ctx = (GF_HTTPOutCtx *) gf_filter_get_udta(filter);

	if (!is_remove) {
		p = gf_filter_pid_get_property(pid, GF_PROP_PID_STREAM_TYPE);
		if (!p || (p->value.uint!=GF_STREAM_FILE))
			return GF_NOT_SUPPORTED;
	}

	pctx = gf_filter_pid_get_udta(pid);
	if (!pctx) {
		GF_HTTPOutCtx *ctx_orig;
		Bool patch_blocks = GF_FALSE;
		GF_FilterEvent evt;
		const char *res_path;

		if (is_remove) return GF_OK;

		p = gf_filter_pid_get_property(pid, GF_PROP_PID_DISABLE_PROGRESSIVE);
		if (p && p->value.uint) {
			if (ctx->hmode==MODE_PUSH) {
				if (p->value.uint==GF_PID_FILE_PATCH_INSERT) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Push cannot be used to insert blocks in remote files (not supported by HTTP)\n"));
					return GF_FILTER_NOT_SUPPORTED;
				}
				patch_blocks = GF_TRUE;
			} else {
				GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Server cannot deliver PIDs with progressive download disabled\n"));
				return GF_FILTER_NOT_SUPPORTED;
			}
		}

		/*if PID was connected to an alias, get the alias context to get the destination
		Otherwise PID was directly connected to the main filter, use main filter destination*/
		ctx_orig = (GF_HTTPOutCtx *) gf_filter_pid_get_alias_udta(pid);
		if (!ctx_orig) ctx_orig = ctx;

		if (!ctx_orig->dst && (ctx->hmode==MODE_PUSH))  {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Push output but no destination set !\n"));
			return GF_BAD_PARAM;
		}

		GF_SAFEALLOC(pctx, GF_HTTPOutInput);
		if (!pctx) return GF_OUT_OF_MEM;
		pctx->ipid = pid;
		pctx->ctx = ctx;
		pctx->patch_blocks = patch_blocks;
		pctx->hold = ctx->hold;

		p = gf_filter_pid_get_property(pid, GF_PROP_PID_TIMESHIFT_SEGS);
		if (ctx->mem_fileio) {
			pctx->mem_files = gf_list_new();
			pctx->max_segs = (u32) ctx->max_cache_segs;
		} else if (ctx->max_cache_segs) {
			if (ctx->max_cache_segs<0) {
				pctx->max_segs = (u32) (-ctx->max_cache_segs);
				p = NULL;
			} else if (p) {
				pctx->max_segs = (u32) ctx->max_cache_segs;
			}

			if (pctx->max_segs)
				pctx->past_files = gf_list_new();
		}

		if (p && p->value.uint) {
			if (ctx->mem_fileio && (p->value.uint > (u32) ctx->max_cache_segs)) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Timeshift buffer of %d segments but max segments cache set to %d, may result in client errors\n\tTry increasing segment buffer using --max_cache_segs\n", p->value.uint, ctx->max_cache_segs));
			} else {
				pctx->max_segs = p->value.uint;
			}
		}

		p = gf_filter_pid_get_property(pid, GF_PROP_PID_IS_MANIFEST);
		if (p && p->value.uint) {
			pctx->is_manifest = GF_TRUE;
			if (!ctx->hmode && !ctx->has_read_dir) {
				if (!ctx->reopen) {
					char szFName[GF_MAX_PATH];
					const char *cache_dir = gf_get_default_cache_directory();
					sprintf(szFName, "%s%cgpac_%u_" LLU "_%u", cache_dir, GF_PATH_SEPARATOR, gf_sys_get_process_id(), gf_sys_clock_high_res(), gf_rand());
					GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] DASH/HLS in server mode with no directory set: defaulting to %s\n", szFName));

					// create a fake rdir and propagate the change
					ctx->rdirs.nb_items = 1;
					ctx->rdirs.vals = gf_malloc(sizeof(char*));
					ctx->rdirs.vals[0] = gf_strdup(szFName);
					gf_filter_make_sticky(filter);
					httpout_configure_directories(ctx);
					ctx->single_mode = GF_FALSE;
				} else {
					GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Using DASH/HLS in server mode with no directory set will result in inconsistent file states, use at your own risks\n"));
				}
			}
		}
		res_path = NULL;
		if (ctx_orig->dst) {
			res_path = ctx_orig->dst;
			char *path = strstr(res_path, "://");
			if (path) path = strchr(path+3, '/');
			if (path) pctx->path = gf_strdup(path);
		} else if (!ctx->dst) {
			p = gf_filter_pid_get_property(pid, GF_PROP_PID_FILEPATH);
			if (p && p->value.string) {
				res_path = p->value.string;
				pctx->path = gf_strdup(res_path);
			}
		}
		if (res_path) {
			if (ctx->hmode==MODE_PUSH) {
				GF_Err e;
				u32 flags = GF_NETIO_SESSION_NOT_THREADED|GF_NETIO_SESSION_NOT_CACHED|GF_NETIO_SESSION_PERSISTENT|GF_NETIO_SESSION_SHARE_SOCKET;
				if (!ctx->blockio) {
					flags |= GF_NETIO_SESSION_NO_BLOCK;
				} else {
					pctx->blockio = GF_TRUE;
				}

				//note that ctx_orig->dst might be wrong (eg indicating MPD url rather than segment), but this is fixed in httpout_open_input by resetting up the session
				//with the correct URL
				pctx->upload = gf_dm_sess_new(gf_filter_get_download_manager(filter), ctx_orig->dst, flags, httpout_in_io, pctx, &e);
				if (!pctx->upload) {
					gf_free(pctx);
					return e;
				}
				gf_dm_sess_set_timeout(pctx->upload, ctx->timeout);
				gf_dm_sess_set_sock_group(pctx->upload, ctx->sg);
			} else {
				if (!pctx->path) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Output path not specified\n"));
					return GF_BAD_PARAM;
				}
				httpout_set_local_path(ctx, pctx);
			}
			if (ctx->dst && !gf_list_count(ctx->inputs))
				pctx->force_dst_name = GF_TRUE;

			//reset caps to anything (mime or ext) in case a URL was given, since graph resolution is now done
			//this allows working with input filters dispatching files without creating a new destination (dashin in file mode for example)
			//we do not reset caps to default as the default caps list an output and we don't want gf_filter_connections_pending to think we will produce one
			ctx->in_caps[1].val = PROP_NAME( "*" );
		}
		//in any cast store dash state, mime, register input and fire play
		p = gf_filter_pid_get_property(pid, GF_PROP_PID_DASH_MODE);
		if (p && p->value.uint) pctx->dash_mode = GF_TRUE;

		p = gf_filter_pid_get_property(pid, GF_PROP_PID_MIME);
		if (p && p->value.string) pctx->mime = gf_strdup(p->value.string);

		p = gf_filter_pid_get_property(pid, GF_PROP_PID_LLHAS_MODE);
		pctx->llhas_mode = p ? p->value.uint : GF_LLHAS_NONE;

		gf_filter_pid_set_udta(pid, pctx);
		gf_list_add(ctx->inputs, pctx);

		//configure chunked transfer encoding for this input
		pctx->use_cte = (ctx->cte != CTE_OFF);

		gf_filter_pid_init_play_event(pid, &evt, 0.0, 1.0, "HTTPOut");
		gf_filter_pid_send_event(pid, &evt);
	}
	if (is_remove) {
		if (pctx) {
			gf_list_del_item(ctx->inputs, pctx);
			httpout_delete_input(ctx, pctx);
		}
		return GF_OK;
	}

	//we act as a server

	return GF_OK;
}

static void httpout_check_connection(GF_HTTPOutSession *sess)
{
	GF_Err e = gf_sk_probe(sess->socket);
	if (e==GF_IP_CONNECTION_CLOSED) {
		sess->last_active_time = gf_sys_clock_high_res();
		httpout_mark_session_done(sess);
		sess->req_end_type = SESS_END_OK;
		sess->upload_type = 0;
		GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] Client %s disconnected, destroying session\n", sess->peer_address));
		httpout_close_session(sess, e);
		return;
	}
}

static Bool httpout_accept_connection(GF_HTTPOutCtx *ctx, const char *peer_address, u32 peer_port)
{
	//check max connections
	if (ctx->maxc && (ctx->nb_connections>=ctx->maxc)) {
		GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Connection rejected due to too many connections\n"));
		return GF_FALSE;
	}
	if (ctx->maxp) {
		u32 i, nb_conn=0, count = gf_list_count(ctx->sessions);
		for (i=0; i<count; i++) {
			GF_HTTPOutSession *sess = gf_list_get(ctx->sessions, i);
			if (strcmp(sess->peer_address, peer_address)) continue;
			httpout_check_connection(sess);
			if (sess->done) continue;
			nb_conn++;
		}
		if (nb_conn>=ctx->maxp) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Connection rejected due to too many connections from peer %s (%d vs max %d)\n", peer_address, nb_conn, ctx->maxp));
			return GF_FALSE;
		}
	}
	return GF_TRUE;
}


#ifdef GPAC_HAS_QUIC
static Bool on_h3_accept(void *udta, GF_DownloadSession *http_sess, const char *address, u32 port)
{
	GF_HTTPOutSession *sess;
	GF_HTTPOutCtx *ctx = udta;
	if (!httpout_accept_connection(ctx, address, port))
		return GF_FALSE;

	GF_SAFEALLOC(sess, GF_HTTPOutSession);
	if (!sess) return GF_FALSE;
#ifdef GPAC_HAS_QJS
	sess->obj = JS_UNDEFINED;
#endif
	//we keep track of the socket for sock group (un)register
	sess->ctx = ctx;
	sess->last_active_time = gf_sys_clock_high_res();
	sess->http_type = GF_SESS_TYPE_HTTP3;
	sess->blockio = GF_FALSE;

	sess->http_sess = http_sess;
	gf_dm_sess_set_callback(http_sess, httpout_sess_io, sess);

	gf_dm_sess_set_timeout(sess->http_sess, ctx->timeout);
	ctx->nb_connections++;
	if (ctx->quit)
		ctx->had_connections = GF_TRUE;

	gf_list_add(ctx->sessions, sess);
	gf_list_add(ctx->active_sessions, sess);

	gf_strcpy(sess->peer_address, address);
	sess->peer_port = port;

	GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] Accepting new QUIC connection from %s\n", sess->peer_address));
	//ask immediate reschedule
	httpout_ask_wake(ctx, 1);
	return GF_TRUE;
}
#endif

static void httpout_check_new_session(GF_HTTPOutCtx *ctx, GF_Socket *serversock)
{
	char peer_address[GF_MAX_IP_NAME_LEN];
	u32 peer_port;
	GF_HTTPOutSession *sess;
	GF_Err e;
	void *ssl_c;
	GF_Socket *new_conn;

check_next_conn:
	ssl_c = NULL;
	new_conn = NULL;

	if (serversock == ctx->server_sock_h3) {
		return;
	} else {
		e = gf_sk_accept(serversock, &new_conn);
	}
	if (e==GF_IP_NETWORK_EMPTY)
		return;

	if (e) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Accept failure %s\n", gf_error_to_string(e) ));
		return;
	}
	gf_sk_get_remote_address_port(new_conn, peer_address, &peer_port);

	if (!httpout_accept_connection(ctx, peer_address, peer_port)) {
		gf_sk_del(new_conn);
		return;
	}

	GF_SAFEALLOC(sess, GF_HTTPOutSession);
	if (!sess) {
		if (new_conn) gf_sk_del(new_conn);
		return;
	}
#ifdef GPAC_HAS_QJS
	sess->obj = JS_UNDEFINED;
#endif

	//we keep track of the socket for sock group (un)register
	sess->socket = new_conn;
	sess->ctx = ctx;
	sess->last_active_time = gf_sys_clock_high_res();

#ifdef GPAC_HAS_SSL
	if (ctx->ssl_ctx && new_conn
		&& ((serversock == ctx->server_sock_alt) || !ctx->server_sock_alt)
	) {
		ssl_c = gf_ssl_new(ctx->ssl_ctx, new_conn, &e);
		if (e) {
			GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] Failed to create TLS session from %s: %s\n", sess->peer_address, gf_error_to_string(e) ));
			gf_free(sess);
			gf_sk_del(new_conn);
			return;
		}
	}
#endif

	sess->http_sess = gf_dm_sess_new_server(gf_filter_get_download_manager(ctx->filter), new_conn, ssl_c, httpout_sess_io, sess, !ctx->blockio, &e);

	if (!sess->http_sess) {
		if (new_conn) gf_sk_del(new_conn);
		GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] Failed to create HTTP server session from %s: %s\n", sess->peer_address, gf_error_to_string(e) ));
		gf_free(sess);
		return;
	}
	sess->blockio = ctx->blockio;

	gf_dm_sess_set_timeout(sess->http_sess, ctx->timeout);
	ctx->nb_connections++;
	if (ctx->quit)
		ctx->had_connections = GF_TRUE;

	gf_list_add(ctx->sessions, sess);
	gf_list_add(ctx->active_sessions, sess);
	gf_sk_group_register(ctx->sg, sess->socket);

	gf_sk_set_buffer_size(new_conn, GF_FALSE, ctx->block_size);
	gf_sk_set_buffer_size(new_conn, GF_TRUE, ctx->block_size);
	gf_strcpy(sess->peer_address, peer_address);
	sess->peer_port = peer_port;

	GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] Accepting new %sconnection from %s\n", ssl_c ? " TLS" : "", sess->peer_address));
	//ask immediate reschedule
	httpout_ask_wake(ctx, 1);

	goto check_next_conn;
}

static GF_Err httpout_initialize(GF_Filter *filter)
{
	char szIP[1024];
	GF_Err e;
	u16 port, def_port;
	char *ip;
	const char *ext = NULL;
	char *sep, *url;
	GF_HTTPOutCtx *ctx = (GF_HTTPOutCtx *) gf_filter_get_udta(filter);

	if (ctx->hdrs.nb_items%2) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Invalid custom headers, got odd number but expecting even number\n"));
		return GF_BAD_PARAM;
	}
	if (!ctx->port.nb_items) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Invalid port specifier, at least one port shall be indicated\n"));
		return GF_BAD_PARAM;
	}
	port = def_port = ctx->port.vals[0];
	ip = ctx->ifce;

	url = ctx->dst;
	sep = NULL;
	if (ctx->dst) {
		if (!strncmp(ctx->dst, "http://", 7)) {
			sep = strchr(ctx->dst+7, '/');
		} else if (!strncmp(ctx->dst, "https://", 8)) {
			sep = strchr(ctx->dst+8, '/');
		}
	}
	if (sep) {
		u32 cplen;
		url = sep+1;
		cplen = (u32) (sep-ctx->dst-7);
		if (cplen>1023) cplen=1023;
		memcpy(szIP, ctx->dst+7, cplen);
		szIP[MIN(cplen,1023)] = 0;
		sep = strchr(szIP, ':');
		if (sep) {
			port = atoi(sep+1);
			if (!port) port = def_port;
			sep[0] = 0;
		}
		if (strlen(szIP)) ip = szIP;
	}
	if (url && !strlen(url))
		url = NULL;

	if (url) {
		if (ctx->ext) ext = ctx->ext;
		else {
			ext = gf_file_ext_start(url);
			if (!ext) ext = ".*";
			ext += 1;
		}

		if (!ext && !ctx->mime) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] No extension provided nor mime type for output %s, cannot infer format\nThis may result in invalid filter chain resolution", ctx->dst));
		} else {
			//static cap, streamtype = file
			ctx->in_caps[0].code = GF_PROP_PID_STREAM_TYPE;
			ctx->in_caps[0].val = PROP_UINT(GF_STREAM_FILE);
			ctx->in_caps[0].flags = GF_CAPS_INPUT_STATIC;

			if (ctx->mime) {
				ctx->in_caps[1].code = GF_PROP_PID_MIME;
				ctx->in_caps[1].val = PROP_NAME( ctx->mime );
				ctx->in_caps[1].flags = GF_CAPS_INPUT;
			} else {
				gf_strcpy(ctx->szExt, ext);
				strlwr(ctx->szExt);
				ctx->in_caps[1].code = GF_PROP_PID_FILE_EXT;
				ctx->in_caps[1].val = PROP_NAME( ctx->szExt );
				ctx->in_caps[1].flags = GF_CAPS_INPUT;
			}
			gf_filter_override_caps(filter, ctx->in_caps, 2);
		}
	}
	/*this is an alias for our main filter, nothing to initialize*/
	if (gf_filter_is_alias(filter) || gf_filter_is_temporary(filter) ) {
		return GF_OK;
	}

	if (ctx->rdirs.nb_items || ctx->wdir) {
		gf_filter_make_sticky(filter);
		httpout_configure_directories(ctx);
	} else if (ctx->hmode!=MODE_PUSH) {
		ctx->single_mode = GF_TRUE;
	}

	if (ctx->has_write_dir)
		ctx->hmode = MODE_DEFAULT;

	if (!url && !ctx->has_read_dir && !ctx->has_write_dir && (ctx->hmode!=MODE_SOURCE)) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] No root dir(s) for server, no URL set and not configured as source, cannot run!\n" ));
		return GF_BAD_PARAM;
	}

	ctx->sessions = gf_list_new();
	ctx->active_sessions = gf_list_new();
	ctx->inputs = gf_list_new();
	ctx->filter = filter;
	//used in both server and push modes
	ctx->sg = gf_sk_group_new();

	if (ip)
		ctx->ip = gf_strdup(ip);

	if (ctx->cache_control) {
		if (!strcmp(ctx->cache_control, "none")) ctx->no_etag = GF_TRUE;
	}

	if (ctx->hmode==MODE_PUSH) {
		ctx->hold = GF_FALSE;
		return GF_OK;
	}
	ctx->port.vals[0] = port;
	if (ctx->cert && !ctx->pkey) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] missing server private key file\n"));
		return GF_BAD_PARAM;
	}
	if (!ctx->cert && ctx->pkey) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] missing server certificate file\n"));
		return GF_BAD_PARAM;
	}
	if (ctx->cert && ctx->pkey) {
#ifdef GPAC_HAS_SSL
		if (!gf_file_exists(ctx->cert)) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Certificate file %s not found\n", ctx->cert));
			return GF_IO_ERR;
		}
		if (!gf_file_exists(ctx->pkey)) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Private key file %s not found\n", ctx->pkey));
			return GF_IO_ERR;
		}
		if (gf_ssl_init_lib()) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Failed to initialize OpenSSL library\n"));
			return GF_IO_ERR;
		}
		ctx->ssl_ctx = gf_ssl_server_context_new(ctx->cert, ctx->pkey, GF_FALSE);
		if (!ctx->ssl_ctx) return GF_IO_ERR;

		if (!ctx->port.vals[0])
			ctx->port.vals[0] = 443;
#else
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] TLS key/certificate set but GPAC compiled without TLS support\n"));
		return GF_NOT_SUPPORTED;

#endif
	} else if (ctx->port.nb_items>1) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Cannot use 2 ports if TLS is not enabled\n"));
		return GF_BAD_PARAM;
	}

	if (!ctx->port.vals[0])
		ctx->port.vals[0] = 80;

	gf_filter_set_blocking(filter, ctx->blockio);

	//load DM if we are pushing (for rate limit)
	if (ctx->hmode==MODE_SOURCE)
		gf_filter_get_download_manager(ctx->filter);

	Bool use_tcp = GF_TRUE;
#ifdef GPAC_HAS_QUIC
	Bool use_h3 = GF_TRUE;
	const char *opt = gf_opts_get_key("core", "h3");
	if (opt && !strcmp(opt, "no")) use_h3 = GF_FALSE;
	else if (opt && !strcmp(opt, "only")) use_tcp = GF_FALSE;
	if (!ctx->cert || !ctx->pkey) {
		use_h3 = GF_FALSE;
		if (!use_tcp) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] HTTP3 only requested but key/certificate not specified\n"));
			return GF_BAD_PARAM;
		}
	}

	if (use_h3) {
		ctx->ssl_ctx_quic = gf_ssl_server_context_new(ctx->cert, ctx->pkey, GF_TRUE);
		if (!ctx->ssl_ctx_quic) return GF_IO_ERR;

		u32 q_port = ctx->port.vals[ctx->port.nb_items-1];
		if (q_port==80) port = 443;
		e = gf_dm_quic_server_new(gf_filter_get_download_manager(filter), ctx->ssl_ctx_quic, &ctx->quic_sock, ip, q_port, gf_filter_get_netcap_id(filter),
			on_h3_accept,
			ctx);

		if (e) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] failed to start QUIC server on port %u: %s\n", q_port, gf_error_to_string(e) ));
			return e;
		}
#ifdef GPAC_HAS_NGTCP2
		if (ctx->quit && (ctx->hmode==MODE_SOURCE))
			gf_dm_quic_server_wait_for_client_close(ctx->quic_sock);
#endif
		ctx->server_sock_h3 = gf_dm_quic_get_socket(ctx->quic_sock);
		ctx->quic_port = q_port;
		gf_sk_group_register(ctx->sg, ctx->server_sock_h3);
		GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] QUIC Server running on port %u\n", q_port));
		if (ctx->reqlog) {
			GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] QUIC Server running on port %u\n", q_port));
		}
	}
#endif

	if (use_tcp) {
		ctx->server_sock = gf_sk_new_ex(GF_SOCK_TYPE_TCP, gf_filter_get_netcap_id(filter) );
		e = gf_sk_bind(ctx->server_sock, NULL, ctx->port.vals[0], ip, 0, GF_SOCK_REUSE_PORT);
		if (!e) e = gf_sk_listen(ctx->server_sock, ctx->maxc);
		if (e) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] failed to start server on port %u: %s\n", ctx->port.vals[0], gf_error_to_string(e) ));
			return e;
		}
		gf_sk_group_register(ctx->sg, ctx->server_sock);
		gf_sk_server_mode(ctx->server_sock, GF_TRUE);
		GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] Server running on port %u\n", ctx->port.vals[0]));
		if (ctx->reqlog) {
			GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] Server running on port %u\n", ctx->port.vals[0]));
		}

		if ((ctx->port.nb_items==2) && ctx->cert && ctx->pkey) {
			ctx->server_sock_alt = gf_sk_new_ex(GF_SOCK_TYPE_TCP, gf_filter_get_netcap_id(filter) );
			e = gf_sk_bind(ctx->server_sock_alt, NULL, ctx->port.vals[1], ip, 0, GF_SOCK_REUSE_PORT);
			if (!e) e = gf_sk_listen(ctx->server_sock_alt, ctx->maxc);
			if (e) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] failed to start server on port %d: %s\n", ctx->port.vals[1], gf_error_to_string(e) ));
				return e;
			}
			gf_sk_group_register(ctx->sg, ctx->server_sock_alt);
			gf_sk_server_mode(ctx->server_sock_alt, GF_TRUE);

			GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] Server running on secondary port %d\n", ctx->port.vals[1]));
			if (ctx->reqlog) {
				GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] Server running on secondary port %d\n", ctx->port.vals[1]));
			}
		}
	}

	if (ctx->reqlog && strstr(ctx->reqlog, "REC"))
		ctx->log_record = GF_TRUE;

#ifdef GPAC_HAS_QJS
	if (ctx->js) {
		JSValue global_obj, ret;
		u8 *buf;
		u32 buf_len;
		GF_Err e;
		u32 flags = JS_EVAL_TYPE_GLOBAL;

		e = gf_file_load_data(ctx->js, &buf, &buf_len);
		if (e) return e;

		ctx->jsc = gf_js_create_context();
		if (!ctx->jsc) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_SCRIPT, ("[DASHDmx] Failed to load QuickJS context\n"));
			if (buf) gf_free(buf);
			return GF_IO_ERR;
		}
		JS_SetContextOpaque(ctx->jsc, ctx);
		ctx->owns_context = GF_TRUE;

		global_obj = JS_GetGlobalObject(ctx->jsc);
		js_load_constants(ctx->jsc, global_obj);

		JS_SetPropertyStr(ctx->jsc, global_obj, "_gpac_log_name", JS_NewString(ctx->jsc, gf_file_basename(ctx->js) ) );
		ctx->js_obj = JS_NewObject(ctx->jsc);
		JS_SetPropertyStr(ctx->jsc, global_obj, "httpout", ctx->js_obj);

		if (!gf_opts_get_bool("core", "no-js-mods") && buf && JS_DetectModule((char *)buf, buf_len)) {
			//init modules, except webgl
			qjs_init_all_modules(ctx->jsc, GF_TRUE, GF_FALSE);
			flags = JS_EVAL_TYPE_MODULE;
		}

		ret = buf ? JS_Eval(ctx->jsc, (char *)buf, buf_len, ctx->js, flags) : JS_TRUE;
		if (buf) gf_free(buf);

		if (JS_IsException(ret)) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_SCRIPT, ("[HTTPOut] Error loading script %s\n", ctx->js));
			js_dump_error(ctx->jsc);
			JS_FreeValue(ctx->jsc, ret);
			JS_FreeValue(ctx->jsc, global_obj);
			return GF_BAD_PARAM;
		}
		JS_FreeValue(ctx->jsc, ret);
		JS_FreeValue(ctx->jsc, global_obj);

		ctx->request_fun = JS_GetPropertyStr(ctx->jsc, ctx->js_obj, "on_request");
		if (! JS_IsFunction(ctx->jsc, ctx->request_fun)) {
			JS_FreeValue(ctx->jsc, ctx->request_fun);
			ctx->request_fun = JS_UNDEFINED;
			GF_LOG(GF_LOG_ERROR, GF_LOG_SCRIPT, ("[HTTPOut] JS file does not define an on_request function in httpout object\n"));
			return GF_BAD_PARAM;
		}
		ctx->on_request = httpout_js_on_request;
	}
#endif
	gf_filter_post_process_task(filter);
	return GF_OK;
}

static void httpout_del_session(GF_HTTPOutSession *s)
{
	gf_list_del_item(s->ctx->active_sessions, s);
	gf_list_del_item(s->ctx->sessions, s);
	if (s->http_sess)
		httpout_close_session(s, GF_OK);
	if (s->buffer) gf_free(s->buffer);
	if (s->path) gf_free(s->path);
	if (s->mime) gf_free(s->mime);
	if (s->req_url) gf_free(s->req_url);
	if (s->opid) gf_filter_pid_remove(s->opid);
	if (s->resource) gf_fclose(s->resource);
	if (s->ranges) gf_free(s->ranges);

#ifdef GPAC_HAS_QJS
	if (!JS_IsUndefined(s->obj)) {
		JS_SetOpaque(s->obj, NULL);
		s->obj = JS_UNDEFINED;
	}
#endif

	gf_free(s);
}

static void httpout_check_mem_path(GF_HTTPOutSession *sess, GF_HTTPOutInput *in)
{
	u32 i, count;
	if (!in || !in->mem_files) return;
	if (!sess->path) return;
	if (!strncmp(sess->path, "gfio://", 7)) return;

	count = gf_list_count(in->mem_files);
	for (i=0; i<count; i++) {
		GF_HTTPFileIO *hio = gf_list_get(in->mem_files, i);
		const char *url = gf_fileio_resource_url(hio->fio);
		if (url && !strcmp(url, sess->path)) {
			gf_free(sess->path);
			sess->path = gf_strdup(gf_fileio_url(hio->fio) );
			return;
		}
	}
}

static void httpout_close_llhas_part(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in, Bool final_flush)
{
	if (!in->llhas_part) return;

	GF_LOG(GF_LOG_DEBUG, GF_LOG_MMIO, ("[HTTPOut] Closing output %s\n", in->llhas_part_path));

	gf_fclose(in->llhas_part);
	in->llhas_part = NULL;
	in->llhas_is_open = GF_FALSE;

	if (!final_flush) {
		u32 i, count;
		//detach all clients from this input and reassign to a regular output
		count = gf_list_count(ctx->sessions);
		for (i=0; i<count; i++) {
			GF_HTTPOutSession *sess = gf_list_get(ctx->sessions, i);
			if (sess->in_source != in) continue;
			if (!sess->in_source_is_llhas_part) continue;
			if (strcmp(sess->path, in->local_path)) continue;

			gf_assert(sess->file_in_progress);
			if (sess->in_source) {
				sess->in_source->nb_dest--;
				sess->in_source = NULL;
				if (!sess->resource && sess->path) {
					//in mem mode, sess->path may still be a local path, convert to gfio of source if needed
					httpout_check_mem_path(sess, sess->in_source);
					sess->resource = gf_fopen(sess->path, "rb");
				}
			}
			sess->in_source_is_llhas_part = GF_FALSE;
			sess->file_size = gf_fsize(sess->resource);
			gf_fseek(sess->resource, sess->file_pos, SEEK_SET);
			sess->file_in_progress = GF_FALSE;
		}
	}

	if (in->llhas_part_path) gf_free(in->llhas_part_path);
	in->llhas_part_path = NULL;
	if (in->llhas_part_local_path) gf_free(in->llhas_part_local_path);
	in->llhas_part_local_path = NULL;
}

static void httpout_delete_input(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in)
{
	if (in->local_path) gf_free(in->local_path);
	if (in->path) gf_free(in->path);
	if (in->mime) gf_free(in->mime);

	httpout_close_llhas_part(ctx, in, GF_TRUE);

	if (in->resource) gf_fclose(in->resource);
	if (in->llhas_upload) gf_dm_sess_del(in->llhas_upload);
	if (in->llhas_url) gf_free(in->llhas_url);
	if (in->upload) {
		if (in->upload_sock)
			gf_sk_group_unregister(ctx->sg, in->upload_sock);
		gf_dm_sess_del(in->upload);
	}
	if (in->file_deletes) {
		while (gf_list_count(in->file_deletes)) {
			char *url = gf_list_pop_back(in->file_deletes);
			gf_free(url);
		}
		gf_list_del(in->file_deletes);
	}
	if (in->mem_files) {
		while (gf_list_count(in->mem_files)) {
			GF_HTTPFileIO *hio = gf_list_pop_back(in->mem_files);
			httpio_del(hio);
		}
		gf_list_del(in->mem_files);
	}
	if (in->past_files) {
		while (gf_list_count(in->past_files)) {
			char *url = gf_list_pop_back(in->past_files);
			gf_free(url);
		}
		gf_list_del(in->past_files);
	}
	if (in->no_cte_llhas_cache) gf_filter_pck_discard(in->no_cte_llhas_cache);
	if (in->no_cte_cache) gf_filter_pck_discard(in->no_cte_cache);
	if (in->llhas_template) gf_free(in->llhas_template);

	gf_free(in);
}

static void httpout_finalize(GF_Filter *filter)
{
	GF_HTTPOutCtx *ctx = (GF_HTTPOutCtx *) gf_filter_get_udta(filter);

	/*this is an alias for our main filter, nothing to finalize*/
	if (gf_filter_is_alias(filter))
		return;

	while (gf_list_count(ctx->sessions)) {
		GF_HTTPOutSession *tmp = gf_list_get(ctx->sessions, 0);
		tmp->opid = NULL;
		httpout_del_session(tmp);
	}
	gf_list_del(ctx->sessions);
	gf_list_del(ctx->active_sessions);

	while (gf_list_count(ctx->inputs)) {
		GF_HTTPOutInput *in = gf_list_pop_back(ctx->inputs);
		httpout_delete_input(ctx, in);
	}
	gf_list_del(ctx->inputs);
	if (ctx->server_sock) gf_sk_del(ctx->server_sock);
	if (ctx->server_sock_alt) gf_sk_del(ctx->server_sock_alt);
#ifdef GPAC_HAS_QUIC
	if (ctx->quic_sock) {
		gf_dm_quic_server_del(ctx->quic_sock);
	}
#endif

	if (ctx->sg) gf_sk_group_del(ctx->sg);
	if (ctx->ip) gf_free(ctx->ip);

	if (ctx->mem_fileio) gf_fileio_del(ctx->mem_fileio);
#ifdef GPAC_HAS_SSL
	if (ctx->ssl_ctx) {
		gf_ssl_server_context_del(ctx->ssl_ctx);
	}
#ifdef GPAC_HAS_QUIC
	if (ctx->ssl_ctx_quic) {
		gf_ssl_server_context_del(ctx->ssl_ctx_quic);
	}
#endif
#endif


	while (gf_list_count(ctx->directories)) {
		HTTP_DIRInfo *di = gf_list_pop_back(ctx->directories);
		gf_free(di->path);
		if (di->name) gf_free(di->name);
		if (di->ru) gf_free(di->ru);
		if (di->rg) gf_free(di->rg);
		if (di->wu) gf_free(di->wu);
		if (di->wg) gf_free(di->wg);
		gf_free(di);
	}
	gf_list_del(ctx->directories);

#ifdef GPAC_HAS_QJS
	if (ctx->jsc) {
		httpout_cleanup_js(ctx);
	}
#endif
}

static GF_Err httpout_sess_data_upload(GF_HTTPOutSession *sess, const u8 *data, u32 size)
{
	u32 remain, write, to_write;

	if (sess->cbk_write) {
		sess->cbk_write(sess->rt_udta, data, size);
		sess->nb_bytes += size;
		sess->file_pos += size;
		return GF_OK;
	}

	if (sess->opid || sess->reconfigure_output) {
		GF_FilterPacket *pck;
		u8 *buffer;
		Bool is_first = GF_FALSE;
		if (sess->reconfigure_output) {
			sess->reconfigure_output = GF_FALSE;
			gf_filter_pid_raw_new(sess->ctx->filter, sess->path, NULL, sess->mime, NULL, (u8 *) data, size, GF_FALSE, &sess->opid);
			is_first = GF_TRUE;
		}
		if (!sess->opid) return GF_SERVICE_ERROR;
		pck = gf_filter_pck_new_alloc(sess->opid, size, &buffer);
		if (!pck) return GF_IO_ERR;
		memcpy(buffer, data, size);
		gf_filter_pck_set_framing(pck, is_first, GF_FALSE);
		gf_filter_pck_send(pck);
		sess->nb_bytes += size;
		sess->file_pos += size;
		return GF_OK;
	}
	if (!sess->resource) {
		gf_fatal_assert(0);
	}

	if (!sess->nb_ranges) {
		write = (u32) gf_fwrite(data, size, sess->resource);
		if (write != size) {
			return GF_IO_ERR;
		}
		gf_fflush(sess->resource);
		sess->nb_bytes += write;
		sess->file_pos += write;
		return GF_OK;
	}
	remain = size;
	while (remain) {
		if (sess->ranges[sess->range_idx].end<0)
			to_write = remain;
		else
			to_write = (u32) (sess->ranges[sess->range_idx].end + 1 - sess->file_pos);

		if (to_write>=remain) {
			write = (u32) gf_fwrite(data, remain, sess->resource);
			if (write != remain) {
				return GF_IO_ERR;
			}
			gf_fflush(sess->resource);
			sess->nb_bytes += write;
			sess->file_pos += remain;
			remain = 0;
			break;
		}
		write = (u32) gf_fwrite(data, to_write, sess->resource);
		if (write!=to_write)
			return GF_IO_ERR;

		sess->nb_bytes += write;
		remain -= to_write;
		sess->range_idx++;
		gf_fflush(sess->resource);
		if (sess->range_idx>=sess->nb_ranges) break;
		sess->file_pos = sess->ranges[sess->range_idx].start;
		gf_fseek(sess->resource, sess->file_pos, SEEK_SET);
	}
	if (remain) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Error in file upload, more bytes uploaded than described in byte range\n"));
		return GF_BAD_PARAM;
	}
	return GF_OK;
}

static void log_request_done(GF_HTTPOutSession *sess)
{
	if (sess->do_log!=1) return;
	const char *sprefix = (sess->http_type==GF_SESS_TYPE_HTTP3) ? "H3" : (sess->http_type ? "H2 " : "");

	if ((!sess->socket && (sess->http_type!=GF_SESS_TYPE_HTTP3))
		|| (sess->req_end_type == SESS_END_CLOSE)
	) {
		GF_LOG(GF_LOG_WARNING, GF_LOG_ALL, ("[HTTPOut] %sREQ#"LLU" %s aborted!\n", sprefix, sess->req_id, get_method_name(sess->method_type)));
	} else if (sess->req_end_type==SESS_END_CANCEL) {
		GF_LOG(GF_LOG_WARNING, GF_LOG_ALL, ("[HTTPOut] %sREQ#"LLU" %s canceled\n", sprefix, sess->req_id, get_method_name(sess->method_type)));
	} else {
		char *unit = "bps";
		u64 diff_us = (gf_sys_clock_high_res() - sess->req_start_time);
		Double bps = (Double)sess->nb_bytes * 8000000;
		bps /= diff_us;
		if (bps>1000000) {
			unit = "mbps";
			bps/=1000000;
		} else if (bps>1000) {
			unit = "kbps";
			bps/=1000;
		}
		GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] %sREQ#"LLU" %s done: reply %d - "LLU" bytes in %d ms at %g %s\n", sprefix, sess->req_id, get_method_name(sess->method_type), sess->reply_code, sess->nb_bytes, (u32) (diff_us/1000), bps, unit));
	}
	sess->do_log = 2;
}

static void httpout_process_session(GF_Filter *filter, GF_HTTPOutCtx *ctx, GF_HTTPOutSession *sess)
{
	u32 read;
	u64 to_read=0;
	GF_Err e = GF_OK;
	Bool file_in_progress, last_range;
	Bool close_session = ctx->close;

	if (sess->force_destroy) {
		httpout_close_session(sess, GF_SERVICE_ERROR);
		return;
	}

	if (sess->cbk_throttle) {
		if (sess->next_process_clock) {
			if (gf_sys_clock_high_res() < sess->next_process_clock) {
				httpout_ask_wake(ctx, 1);
				return;
			}
			sess->next_process_clock=0;
		} else {
			u32 next_time = sess->cbk_throttle(sess->rt_udta, sess->nb_bytes, sess->body_or_file ? (u32) strlen(sess->body_or_file) : sess->file_size);
			if (next_time>0) {
				//max 10s 
				if (next_time>10000000) next_time=10000000;
				sess->next_process_clock = gf_sys_clock_high_res()+next_time;
				httpout_ask_wake(ctx, 1);
				return;
			}
		}
	}


	//upload session (PUT, POST)
	if (sess->upload_type) {
		u32 i, count;
		GF_Err write_e=GF_OK;

		if (sess->done)
			return;

		read = 0;
		if (sess->req_end_type) {
			e = GF_EOS;
		} else {
			e = gf_dm_sess_fetch_data(sess->http_sess, sess->buffer, ctx->block_size, &read);
		}

		if (e>=GF_OK) {
			if (read)
				write_e = httpout_sess_data_upload(sess, sess->buffer, read);
			else
				write_e = GF_OK;

			if (!write_e) {
				sess->last_active_time = gf_sys_clock_high_res();
				//reschedule asap
				httpout_ask_wake(ctx, 1);

				//if PUT/POST does not use chunk-transfer, monitor content length if set
				if (!sess->use_chunk_transfer && sess->content_length) {
					if (sess->nb_bytes==sess->content_length)
						e = GF_EOS;
					else if (sess->nb_bytes>sess->content_length) {
						GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Too many bytes for uploaded content %s: %u vs %u announced\n", sess->path ? sess->path : sess->req_url, sess->nb_bytes, sess->content_length));
						e = GF_REMOTE_SERVICE_ERROR;
					}
				}
				if (ctx->maxs && (sess->nb_bytes > ctx->maxs)) {
					GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Too many bytes for uploaded content %s: %u vs %u max\n", sess->path ? sess->path : sess->req_url, sess->nb_bytes, ctx->maxs));
					e = GF_REMOTE_SERVICE_ERROR;
				}


				//we way be in end of stream
				if (e==GF_OK)
					return;
				if (sess->cbk_write)
					sess->cbk_write(sess->rt_udta, NULL, 0);
			} else {
				e = write_e;
			}
		} else if (e==GF_IP_NETWORK_EMPTY) {
			httpout_ask_wake(ctx, 500);
			sess->last_active_time = gf_sys_clock_high_res();
			//httpout_check_connection(sess);
			return;
		} else if (e==GF_IP_CONNECTION_CLOSED) {
			sess->last_active_time = gf_sys_clock_high_res();
			httpout_mark_session_done(sess);
			sess->req_end_type = SESS_END_OK;
			sess->upload_type = 0;
			httpout_close_session(sess, e);
			log_request_done(sess);
			return;
		}
		//done (error or end of upload)
		if (sess->opid) {
			GF_FilterPacket *pck = gf_filter_pck_new_alloc(sess->opid, 0, NULL);
			if (pck) {
				gf_filter_pck_set_framing(pck, GF_FALSE, GF_TRUE);
				if (sess->req_end_type)
					gf_filter_pck_set_corrupted(pck, GF_TRUE);

				gf_filter_pck_send(pck);
			}
#ifdef GPAC_HAS_NGTCP2
			//EOS can stop the graph and close the UDP socket before QUIC has delivered the reply.
			if (ctx->quit && (ctx->hmode==MODE_SOURCE) && (sess->http_type==GF_SESS_TYPE_HTTP3)
				&& (e==GF_EOS) && !sess->req_end_type)
				sess->upload_eos_pending = GF_TRUE;
			else
#endif
				gf_filter_pid_set_eos(sess->opid);
		} else {
			if (sess->resource) gf_fclose(sess->resource);
			sess->resource = NULL;
			//for now we remove any canceled file
			if (sess->req_end_type)
				gf_file_delete(sess->path);
		}

		if (sess->req_end_type) {
			log_request_done(sess);
		} else {
			char szDate[200];

			if (e==GF_EOS) {
				if (sess->upload_type==2) {
					sess->reply_code = 200;
				} else {
					sess->reply_code = 201;
				}
			} else if (write_e==GF_BAD_PARAM) {
				close_session = GF_TRUE;
				sess->reply_code = 416;
			} else {
				close_session = GF_TRUE;
				sess->reply_code = 500;
			}
			gf_dm_sess_set_header(sess->http_sess, "Server", sess->ctx->user_agent);

			httpout_format_date(gf_net_get_utc(), szDate, GF_FALSE);
			gf_dm_sess_set_header(sess->http_sess, "Date", szDate);

			if (close_session)
				gf_dm_sess_set_header(sess->http_sess, "Connection", "close");
			else
				gf_dm_sess_set_header(sess->http_sess, "Connection", "keep-alive");

			if (e==GF_EOS) {
				if (ctx->hmode==MODE_SOURCE) {
					char *loc = NULL;
					gf_dynstrcat(&loc, sess->path, "/");
					gf_dm_sess_set_header(sess->http_sess, "Content-Location", loc);
					gf_free(loc);
				} else if (sess->path) {
					char *dpath=NULL;
					char *spath = strchr(sess->path, '/');
					if (spath) spath = spath+1;
					else spath = sess->path;

					if (sess->dir_desc) {
						char *path = sess->dir_desc->path;
						u32 plen = (u32) strlen(path);
						if ((path[plen-1] == '/') || (path[plen-1] == '\\'))
							plen--;
						if (!strncmp(path, sess->path, plen)) {
							spath = sess->path + plen;
							if (sess->dir_desc->name) {
								gf_dynstrcat(&dpath, "/", NULL);
								gf_dynstrcat(&dpath, sess->dir_desc->name, NULL);
								gf_dynstrcat(&dpath, spath, NULL);
								spath = dpath;
							}
						}
					}
					gf_dm_sess_set_header(sess->http_sess, "Content-Location", spath);
					if (dpath) gf_free(dpath);
				} else {
					httpout_push_headers(sess);
				}
			}

			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] Sending PUT response to %s - reply %d\n", sess->peer_address, sess->reply_code));

			gf_dm_sess_send_reply(sess->http_sess, sess->reply_code, NULL, 0, GF_TRUE);
			//logging is done below
		}

		sess->last_active_time = gf_sys_clock_high_res();
		sess->req_end_type = SESS_END_OK;
		sess->upload_type = 0;
		sess->nb_consecutive_errors = 0;

		//notify all download (GET, HEAD) sessions using the same resource that we are done
		count = gf_list_count(sess->ctx->sessions);
		for (i=0; i<count; i++) {
			GF_HTTPOutSession *a_sess = gf_list_get(sess->ctx->sessions, i);
			if (a_sess == sess) continue;
			if (a_sess->done || !a_sess->put_in_progress) continue;
			if (a_sess->path && sess->path && !strcmp(a_sess->path, sess->path)) {
				a_sess->put_in_progress = (sess->reply_code>201) ? 2 : 0;
				a_sess->file_size = gf_fsize(a_sess->resource);
				gf_fseek(a_sess->resource, a_sess->file_pos, SEEK_SET);
			}
		}

		httpout_sess_flush_close(sess, close_session, GF_FALSE);
		return;
	}


	//other session: read incoming request and process headers
	if (!sess->headers_done) {
		//check we have something to read if not http2
		//if http2, data might have been received on this session while processing another session
		if (!sess->http_type && !gf_sk_group_sock_is_set(ctx->sg, sess->socket, GF_SK_SELECT_READ)) {
			//session is in progress, reschedule asap
			if (!sess->done) httpout_ask_wake(ctx, 1);
			return;
		}
		e = gf_dm_sess_process(sess->http_sess);

		if ((e==GF_IP_NETWORK_EMPTY) || (sess->async_pending==1)) {
			return;
		}

		if (e<0) {
			GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] Connection to %s closed: %s\n", sess->peer_address, gf_error_to_string(e) ));
			httpout_close_session(sess, e);
			if (!sess->done)
				log_request_done(sess);
			return;
		}

		sess->last_active_time = gf_sys_clock_high_res();
		//reschedule asap
		httpout_ask_wake(ctx, 1);

		//request has been process, if not an upload we don't need the session anymore
		//otherwise we use the session to parse transfered data
		if (!sess->upload_type) {
			sess->headers_done = GF_TRUE;

			if (sess->done)
				goto session_done;
		} else {
			//flush any data received
			httpout_process_session(filter, ctx, sess);
			return;
		}
	}
	if (!sess->http_sess) return;

	//H2 session, keep on processing inputs
	if (sess->http_type
//		&& gf_sk_group_sock_is_set(ctx->sg, sess->socket, GF_SK_SELECT_READ)
	) {
		gf_dm_sess_process(sess->http_sess);
	}

	if (sess->done) return;
	//associated input directly writes to session
	if (sess->in_source && !sess->in_source->resource) return;

	if (sess->req_end_type) {
		log_request_done(sess);
		goto session_done;
	}

	if (sess->socket && !gf_sk_group_sock_is_set(ctx->sg, sess->socket, GF_SK_SELECT_WRITE)) {
		httpout_ask_wake(ctx, 1);
		return;
	}
	//flush session if async, with no select
	if (gf_dm_sess_flush_async(sess->http_sess, GF_TRUE)==GF_IP_NETWORK_EMPTY) {
		httpout_ask_wake(ctx, 1);
		return;
	}
	//resource is not set
	if (!sess->resource && sess->path) {
		if (sess->in_source && !sess->in_source->nb_write) {
			sess->last_active_time = gf_sys_clock_high_res();
			return;
		}

		//in mem mode, sess->path is still a local path, convert to gfio of source
		httpout_check_mem_path(sess, sess->in_source);

		sess->resource = gf_fopen(sess->path, "rb");
		if (!sess->resource) return;
		sess->last_active_time = gf_sys_clock_high_res();
		gf_fseek(sess->resource, sess->file_pos, SEEK_SET);
	}

	//refresh file size
	if (sess->put_in_progress==1) {
		sess->file_size = gf_fsize(sess->resource);
		gf_fseek(sess->resource, sess->file_pos, SEEK_SET);
	}

resend:
	last_range=GF_FALSE;
	file_in_progress = sess->file_in_progress;
	if (sess->put_in_progress==1) file_in_progress = GF_TRUE;
	to_read=0;
	//we have ranges
	if (sess->nb_ranges) {
		Bool range_done=GF_FALSE;
		//current range is done - an open range has end -1, end 0 is the closed range "0-0"
		if ((sess->ranges[sess->range_idx].end>=0)
			&& ((s64) sess->file_pos > sess->ranges[sess->range_idx].end)
		) {
			//load next range, seeking file
			if (sess->range_idx+1<sess->nb_ranges) {
				sess->range_idx++;
				sess->file_pos = (u64) sess->ranges[sess->range_idx].start;
				gf_fseek(sess->resource, sess->file_pos, SEEK_SET);
			} else {
				range_done = GF_TRUE;
				file_in_progress = GF_FALSE;
			}
		}
		if (!range_done && (sess->range_idx<sess->nb_ranges)) {
			if (sess->ranges[sess->range_idx].end>=0) {
				to_read = sess->ranges[sess->range_idx].end + 1 - sess->file_pos;
				//we have an explicit closed range request, stop even if file is still being produced
				file_in_progress = GF_FALSE;
				if (sess->range_idx+1 == sess->nb_ranges)
					last_range = GF_TRUE;
			} else if (sess->file_size > sess->file_pos) {
				to_read = sess->file_size - sess->file_pos;
			}
		}
	} else if (sess->file_pos < sess->file_size) {
		to_read = sess->file_size - sess->file_pos;
		last_range = GF_TRUE;
	}
#ifdef GPAC_HAS_QJS
	else if (sess->cbk_read) {
		s32 nb_read = sess->cbk_read(sess->rt_udta, sess->buffer, sess->ctx->block_size);

		if (nb_read<0) {
			httpout_ask_wake(ctx, 1000);
			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] sess %s no data\n", sess->path ? sess->path : sess->req_url));
			return;
		}
		to_read = (u32) nb_read;
		sess->file_size = sess->nb_bytes+nb_read;
	}
#endif

	if (to_read) {
		u64 remain = to_read;
		//reschedule asap while we send
		httpout_ask_wake(ctx, 1);

		if (to_read > (u64) sess->ctx->block_size)
			to_read = (u64) sess->ctx->block_size;

		if (sess->comp_data) {
			memcpy(sess->buffer, sess->comp_data+(u32)sess->file_pos, (u32) to_read);
			read = (u32) to_read;
		}
		else if (sess->resource) {
			read = (u32) gf_fread(sess->buffer, (u32) to_read, sess->resource);
			//may happen when file writing is in progress
			if (!read) {
				if (!sess->file_in_progress && sess->put_in_progress!=1 && sess->file_pos>=sess->file_size) {
					goto session_done;
				}
				sess->last_active_time = gf_sys_clock_high_res();
				return;
			}
		} else {
			read = (u32) to_read;
		}
		//transfer of file being uploaded, use chunk transfer
		if (!sess->http_type && sess->use_chunk_transfer) {
			char szHdr[100];
			u32 len;
			sprintf(szHdr, "%X\r\n", read);
			len = (u32) strlen(szHdr);

			e = gf_dm_sess_send(sess->http_sess, szHdr, len);
			e |= gf_dm_sess_send(sess->http_sess, sess->buffer, read);
			e |= gf_dm_sess_send(sess->http_sess, "\r\n", 2);
		} else {
			e = gf_dm_sess_send(sess->http_sess, sess->buffer, read);
		}
		sess->last_active_time = gf_sys_clock_high_res();

		sess->file_pos += read;
		sess->nb_bytes += read;

		if (e) {
			if ((e==GF_IP_CONNECTION_CLOSED) || (e==GF_URL_REMOVED)) {
				GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] Connection to %s for %s closed\n", sess->peer_address, sess->path ? sess->path : sess->req_url));
				httpout_mark_session_done(sess);
				sess->req_end_type = SESS_END_CLOSE;
				httpout_close_session(sess, e);
				log_request_done(sess);
				return;
			}
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Error sending data to %s for %s: %s\n", sess->peer_address, sess->path ? sess->path : sess->req_url, gf_error_to_string(e) ));
		} else {
			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] sending data to %s for %s: "LLU"/"LLU" bytes\n", sess->peer_address, sess->path ? sess->path : sess->req_url, sess->nb_bytes, sess->bytes_in_req));

			//not in progress and we are done, notify (for chunk-transfer or h2) right away
			if (!file_in_progress && last_range && (remain==read)) {
				if (sess->http_type && (gf_dm_sess_flush_async(sess->http_sess, GF_FALSE)!=GF_OK)) {
					sess->last_active_time = gf_sys_clock_high_res();
					httpout_ask_wake(ctx, 1);
					return;
				}
				goto session_done;
			}

			if (gf_dm_sess_flush_async(sess->http_sess, GF_FALSE)==GF_OK) {
				goto resend;
			}
		}
		httpout_ask_wake(ctx, 1);
		return;
	}
	//file not done yet ...
	if (file_in_progress) {
		sess->last_active_time = gf_sys_clock_high_res();
		return;
	}

session_done:

	sess->file_pos = sess->file_size;
	sess->last_active_time = gf_sys_clock_high_res();

	//an error ocured uploading the resource, we cannot notify that error so we force a close...
	if (sess->put_in_progress==2)
		close_session = GF_TRUE;

	//quit does not force a close here: the session ends when the client closes
	//it, and the server exits once no session is left (see httpout_process)

	if (!sess->done) {
		if (!sess->http_type && sess->use_chunk_transfer) {
			gf_dm_sess_send(sess->http_sess, "0\r\n\r\n", 5);
		} else {
			gf_dm_sess_send(sess->http_sess, NULL, 0);

			if (gf_dm_sess_flush_async(sess->http_sess, GF_FALSE)==GF_IP_NETWORK_EMPTY) {
				sess->last_active_time = gf_sys_clock_high_res();
				return;
			}
		}
		if (sess->resource) gf_fclose(sess->resource);
		sess->resource = NULL;

		if (sess->comp_data) gf_free(sess->comp_data);
		sess->comp_data = NULL;

		if (sess->nb_bytes) {
			GF_LOG(GF_LOG_INFO, GF_LOG_HTTP, ("[HTTPOut] Done sending %s to %s ("LLU"/"LLU" bytes)\n", sess->path ? sess->path : sess->req_url, sess->peer_address, sess->nb_bytes, sess->bytes_in_req));
		}

		//keep resource active
		sess->req_end_type = SESS_END_OK;

		httpout_sess_flush_close(sess, close_session, GF_FALSE);
		return;
	}
	if (close_session) {
		httpout_close_session(sess, sess->req_end_type ? GF_URL_REMOVED : GF_OK);
	} else {
		if (sess->cbk_close)
			sess->cbk_close(sess->rt_udta, GF_EOS);

		//might be NULL if quit was set
		if (sess->http_sess) {
			sess->headers_done = GF_FALSE;
			gf_dm_sess_server_reset(sess->http_sess);
		}
	}
}

static Bool httpout_close_upload(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in, Bool for_llhas)
{
	Bool res = GF_TRUE;
	if (!for_llhas && in->skip_resource) {
		//res was not opened
		in->skip_resource = SKIP_RES_NO;
		in->flush_open = GF_FALSE;
		in->done = GF_TRUE;
		in->is_open = GF_FALSE;
		in->is_delete = GF_FALSE;
		in->write_not_ready = GF_FALSE;
		return GF_TRUE;
	}

	GF_DownloadSession *sess = for_llhas ? in->llhas_upload : in->upload;
	//flush async/h2 in case we have pending data
	GF_Err e = gf_dm_sess_flush_close(sess);
	if (!e)
		e = gf_dm_sess_process(sess);
	if (e) {
		if (!in->blockio && (e==GF_IP_NETWORK_EMPTY)) {
			res = GF_FALSE;
		} else {
			GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Failed to close output %s: %s\n", in->local_path ? in->local_path : in->path, gf_error_to_string(e) ));
		}
	}

	if (for_llhas) in->flush_close_llhas = !res;
	else in->flush_close = !res;
	if (res) {
		if (for_llhas) in->flush_llhas_open = GF_FALSE;
		else in->flush_open = GF_FALSE;
	}

	if (!for_llhas && in->is_delete && res) {
		in->done = GF_TRUE;
		in->is_open = GF_FALSE;
		in->is_delete = GF_FALSE;
		in->write_not_ready = GF_FALSE;
	}
	return res;
}


static Bool httpout_open_input(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in, const char *name, Bool is_delete, Bool is_static, Bool is_fake, Bool check_no_open)
{
//	Bool reassign_clients = GF_TRUE;
	u32 len = 0;
	char *o_url = NULL;
	const char *dir = NULL;
	const char *sep;

	if (in->is_open && !is_delete) return GF_FALSE;
	if (!in->upload) {
		//single session mode, not recording, nothing to do
		if (ctx->single_mode) {
			if (is_fake) return GF_FALSE;
			in->done = GF_FALSE;
			in->is_open = GF_TRUE;
			return GF_FALSE;
		}
		//server mode not recording, nothing to do
		if (!ctx->rdirs.nb_items) return GF_FALSE;
		//otherwise pickup first dir - this should be refined
		HTTP_DIRInfo *di = gf_list_get(ctx->directories, 0);
		if (!di || !di->path) return GF_FALSE;
		len = (u32) strlen(di->path);
		if (!len) return GF_FALSE;
		dir = di->path;
		if (in->resource) return GF_FALSE;
	}

	sep = name ? strstr(name, "://") : NULL;
	if (sep) sep = strchr(sep+3, '/');
	if (!sep) {
		if (in->force_dst_name) {
			sep = in->path;
		} else if (ctx->dst) {
			u32 i, count = gf_list_count(ctx->inputs);
			for (i=0; i<count; i++) {
				char *path_sep;
				GF_HTTPOutInput *an_in = gf_list_get(ctx->inputs, i);
				if (an_in==in) continue;
				if (!an_in->path) continue;
				if (ctx->dst && !an_in->force_dst_name) continue;
				if (!gf_filter_pid_share_origin(in->ipid, an_in->ipid))
					continue;

				o_url = gf_strdup(an_in->path);
				path_sep = strrchr(o_url, '/');
				if (path_sep) {
					path_sep[1] = 0;
					if (name[0]=='/')
						gf_dynstrcat(&o_url, name+1, NULL);
					else
						gf_dynstrcat(&o_url, name, NULL);
					sep = o_url;
				} else {
					sep = name;
				}
				break;
			}
		} else {
			sep = name;
		}
	}
	//default to name
	if (!sep && ctx->dst && in->path) {
		sep = name;
	}
	if (!sep) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_MMIO, ("[HTTPOut] %s output %s but cannot guess path !\n", is_delete ? "Deleting" : "Opening",  name));
		return GF_FALSE;
	}

	if (sep[0] != '/') {
		char *new_url = NULL;
		gf_dynstrcat(&new_url, "/", NULL);
		gf_dynstrcat(&new_url, sep, NULL);
		if (o_url) gf_free(o_url);
		sep = o_url = new_url;
	}

	if (!is_fake) {
		GF_LOG(GF_LOG_INFO, GF_LOG_MMIO, ("[HTTPOut] %s output %s\n", is_delete ? "Deleting" : "Opening", sep+1));
	}

	if (in->upload) {
		GF_Err e;
		char *orig_path = NULL;
		in->done = GF_FALSE;

		in->is_delete = is_delete;
		if (is_delete && !is_fake)
			orig_path = gf_strdup(in->path);

		if (!in->force_dst_name) {
			char *old = in->path;
			in->path = gf_strdup(sep);
			if (old) gf_free(old);
		}
		if (o_url) gf_free(o_url);
		if (is_fake) return GF_TRUE;

		in->is_open = GF_TRUE;
		//only for CTE disabled in HTTP1
		if (check_no_open && (in->llhas_mode==GF_LLHAS_SUBSEG)) {
			in->flush_open = GF_FALSE;
			in->http_type = GF_SESS_TYPE_HTTP;
			in->skip_resource = SKIP_RES_PUSH;
			return GF_TRUE;
		}
		if (in->upload_sock) {
			gf_sk_group_unregister(ctx->sg, in->upload_sock);
			in->upload_sock = NULL;
		}
		e = gf_dm_sess_setup_from_url(in->upload, in->path, GF_FALSE);
		if (!e) {
			in->cur_header = 0;
			e = gf_dm_sess_process(in->upload);
		}
		if (!in->blockio && (e==GF_IP_NETWORK_EMPTY)) {
			in->flush_open = GF_TRUE;
			e = GF_OK;
		}

		if (e) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Failed to open output %s: %s\n", in->path, gf_error_to_string(e) ));
			in->is_open = GF_FALSE;
			if (orig_path) gf_free(orig_path);
			return GF_FALSE;
		}
		in->http_type = gf_dm_sess_is_hmux(in->upload);
		if (in->http_type == GF_SESS_TYPE_HTTP3) in->blockio = GF_FALSE;
		if (is_delete) {
			httpout_close_upload(ctx, in, GF_FALSE);
			//restore path before delete for LLHAS setup
			if (orig_path) {
				if (in->path) gf_free(in->path);
				in->path = orig_path;
			}
		}
		return GF_TRUE;
	}

	if (ctx->log_record && !is_fake) {
		GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] %s output %s\n", is_delete ? "Deleting" : "Opening",  name));
	}

	//file delete is async (the resource associated with the input can still be active)
	if (is_delete) {
		char *loc_path = NULL;
		gf_dynstrcat(&loc_path, dir, NULL);
		if (!strchr("/\\", dir[len-1]))
			gf_dynstrcat(&loc_path, "/", NULL);
		if (sep[0]=='/')
			gf_dynstrcat(&loc_path, sep+1, NULL);
		else
			gf_dynstrcat(&loc_path, sep, NULL);


		//purge mem
		if (in->mem_files) {
			u32 i, count = gf_list_count(in->mem_files);
			for (i=0; i<count; i++) {
				GF_HTTPFileIO *hio = gf_list_get(in->mem_files, i);
				const char *res_url = gf_fileio_resource_url(hio->fio);
				if (!res_url || strcmp(res_url, loc_path)) continue;

				gf_list_rem(in->mem_files, i);
				GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOutIO] delete old version of input file %s\n", res_url ));

				httpio_del(hio);
				break;
			}
		}

		gf_file_delete(loc_path);
		if (o_url) gf_free(o_url);
		gf_free(loc_path);
		return GF_TRUE;
	}

	if (in->path && !strcmp(in->path, sep)) {
//		reassign_clients = GF_FALSE;
	} else {
		if (in->path) gf_free(in->path);
		in->path = gf_strdup(sep);
	}
	if (o_url) gf_free(o_url);

	httpout_set_local_path(ctx, in);
	if (is_fake) return GF_FALSE;

	in->done = GF_FALSE;
	in->is_open = GF_TRUE;
	in->skip_resource = 0;
	if (check_no_open && (in->llhas_mode==GF_LLHAS_SUBSEG)) {
		in->skip_resource = GF_TRUE;
		in->resource = NULL;
		return GF_TRUE;
	}

	//for mem mode, pass the parent gfio for fileIO construction
	gf_assert(in->resource == NULL);
	in->resource = gf_fopen_ex(in->local_path, ctx->mem_url, "wb", GF_FALSE);
	if (!in->resource)
		in->is_open = GF_FALSE;

	if (ctx->mem_url) {
		u32 i, count;
		GF_HTTPFileIO *hio = gf_fileio_get_udta((GF_FileIO *) in->resource);
		hio->in = in;

		count = gf_list_count(in->mem_files);
		for (i=0; i<count; i++) {
			GF_HTTPFileIO *prev_hio = gf_list_get(in->mem_files, i);
			const char *res_url = gf_fileio_resource_url(prev_hio->fio);
			if (strcmp(res_url, in->local_path )) continue;
			if (prev_hio->nb_used) {
				prev_hio->do_remove = GF_TRUE;
				continue;
			}
			gf_list_rem(in->mem_files, i);
			httpio_del(prev_hio);
			i--;
			count--;
		}
		if (is_static) hio->is_static = GF_TRUE;
		gf_list_add(in->mem_files, hio);
	} else if (in->past_files) {
		if (!in->file_deletes)
			in->file_deletes = gf_list_new();

		//move past files beyond our timeshift to list of files to delete
		//we don't call delete directly since the file could still be used by a session
		while (gf_list_count(in->past_files)>in->max_segs) {
			char *url = gf_list_pop_front(in->past_files);
			gf_list_add(in->file_deletes, url);
		}
		if (!is_static)
			gf_list_add(in->past_files, gf_strdup(name));
	}
	return GF_TRUE;
}

static void httpout_input_in_error(GF_HTTPOutInput *in, GF_Err e)
{
	Bool force_close=GF_FALSE;
	if (e) {
		if (!in->clock_first_error) {
			in->clock_first_error = gf_sys_clock();
		} else if (gf_sys_clock() - in->clock_first_error > in->ctx->timeout*1000) {
			force_close = GF_TRUE;
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Failed to open output %s: %s, aborting\n", in->path, gf_error_to_string(e) ));
		}
	}

	if ((!in->ctx->ka || force_close) && !in->in_error) {
		GF_FilterEvent evt;
		in->in_error = GF_TRUE;
		gf_filter_pid_set_discard(in->ipid, GF_TRUE);
		GF_FEVT_INIT(evt, GF_FEVT_STOP, in->ipid);
		gf_filter_pid_send_event(in->ipid, &evt);
	}
}

//for upload of LLHAS in separate file mode only
static void httpout_close_input_llhas(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in)
{
	GF_Err e;
	if (!in->llhas_is_open || !in->llhas_upload) return;

	GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] Closing LLHAS %s upload\n", in->llhas_url));

	in->llhas_is_open = GF_FALSE;
	//close prev session
	if ((in->http_type==GF_SESS_TYPE_HTTP) && in->use_cte) {
		e = gf_dm_sess_send(in->llhas_upload, "0\r\n\r\n", 5);
		if (e) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Error sending EOF of LLHAS part %s: %s\n", in->llhas_url, gf_error_to_string(e) ));
		}
	}
	//signal we're done sending the body
	gf_dm_sess_send(in->llhas_upload, NULL, 0);

	httpout_close_upload(ctx, in, GF_TRUE);
}

static void httpout_close_input(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in)
{
	httpout_close_input_llhas(ctx, in);
	if (!in->is_open) return;
	in->is_open = GF_FALSE;
	in->done = GF_TRUE;
	in->clock_first_error = 0;

	GF_LOG(GF_LOG_INFO, GF_LOG_MMIO, ("[HTTPOut] Closing output %s\n", in->local_path ? in->local_path : in->path));

	if (in->upload) {
		GF_Err e;
		if ((in->http_type==GF_SESS_TYPE_HTTP) && in->use_cte && !in->skip_resource) {
			e = gf_dm_sess_send(in->upload, "0\r\n\r\n", 5);
			if (e) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Error sending last chunk to %s: %s\n", in->local_path ? in->local_path : in->path, gf_error_to_string(e) ));
				if (e==GF_IP_CONNECTION_CLOSED) {
					httpout_input_in_error(in, e);
					return;
				}
			}
		}
		//signal we're done sending the body
		if (!in->skip_resource)
			gf_dm_sess_send(in->upload, NULL, 0);

		httpout_close_upload(ctx, in, GF_FALSE);

	} else {
		u32 i, count;

		if (ctx->log_record) {
			GF_LOG(GF_LOG_INFO, GF_LOG_ALL, ("[HTTPOut] Closing output %s\n", in->local_path ? in->local_path : in->path));
		}

		if (in->resource || in->skip_resource) {
			gf_assert(in->local_path);
			//close all LLHAS chunks before closing session
			httpout_close_llhas_part(ctx, in, GF_FALSE);

			//detach all clients from this input and reassign to a regular output
			count = gf_list_count(ctx->sessions);
			for (i=0; i<count; i++) {
				GF_HTTPOutSession *sess = gf_list_get(ctx->sessions, i);
				if (sess->in_source != in) continue;
				gf_assert(sess->file_in_progress);
				if (sess->in_source) {
					//in mem mode, sess->path may still be a local path, convert to gfio of source if needed
					httpout_check_mem_path(sess, sess->in_source);
					sess->in_source->nb_dest--;
					sess->in_source = NULL;
					if (!sess->resource && sess->path && in->resource) {
						sess->resource = gf_fopen(sess->path, "rb");
					}
					//reset last modif time to avoid rematching the session when doing byte-range access
					sess->last_file_modif = 0;
				}
				//get final size by forcing a seek
				if (sess->resource) {
					sess->file_size = gf_fsize(sess->resource);
					gf_fseek(sess->resource, sess->file_pos, SEEK_SET);
				}
				sess->file_in_progress = GF_FALSE;
			}
			if (in->resource) {
				gf_fclose(in->resource);
				in->resource = NULL;
			}
			in->skip_resource = SKIP_RES_NO;
		} else {
			count = gf_list_count(ctx->active_sessions);
			for (i=0; i<count; i++) {
				GF_HTTPOutSession *sess = gf_list_get(ctx->active_sessions, i);
				if (!sess->http_sess || sess->done) continue;
				if (sess->in_source != in) continue;
				//if we sent bytes, flush - otherwise session has just started
				if (sess->nb_bytes) {
					if (!sess->http_type && in->use_cte)
						gf_dm_sess_send(sess->http_sess, "0\r\n\r\n", 5);

					//signal we're done sending the body
					gf_dm_sess_send(sess->http_sess, NULL, 0);

					//flush session
					httpout_sess_flush_close(sess, GF_FALSE, GF_FALSE);
				}
			}
		}
	}
	in->nb_write = 0;
	in->offset_at_seg_start = 0;
}


//for upload of LLHAS in separate file mode only
static Bool httpout_open_input_llhas(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in, char *dst)
{
	GF_Err e = gf_dm_sess_setup_from_url(in->llhas_upload, dst, GF_FALSE);
	if (!e) {
		in->llhas_cur_header = 0;
		e = gf_dm_sess_process(in->llhas_upload);
	}
	if (!in->blockio && (e==GF_IP_NETWORK_EMPTY)) {
		in->flush_llhas_open = GF_TRUE;
		e = GF_OK;
	}
	if (e) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Failed to open output %s: %s\n", in->path, gf_error_to_string(e) ));
		in->llhas_is_open = GF_FALSE;
		return GF_FALSE;
	}

	in->llhas_is_open = GF_TRUE;
	if (in->llhas_url != dst) {
		if (in->llhas_url) gf_free(in->llhas_url);
		in->llhas_url = gf_strdup(dst);
	}

	return GF_TRUE;
}

u32 httpout_write_input(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in, const u8 *pck_data, u32 pck_size, Bool file_start, Bool no_llhas)
{
	u32 out=0;

	if (!in->is_open && !in->llhas_is_open) return 0;

	if (in->upload) {
		char szChunkHdr[100];
		u32 chunk_hdr_len=0;
		GF_Err e;
		u32 s_idx, max_out = 1;
		u32 nb_retry = 0;
		out = pck_size;

		if ((in->http_type==GF_SESS_TYPE_HTTP) && in->use_cte) {
			sprintf(szChunkHdr, "%X\r\n", pck_size);
			chunk_hdr_len = (u32) strlen(szChunkHdr);
		}
		if (in->llhas_upload && in->llhas_is_open && !no_llhas)
			max_out = 2;

		for (s_idx=0; s_idx<max_out; s_idx++) {
			GF_DownloadSession *up_sess = s_idx ? in->llhas_upload : in->upload;
			if (!s_idx && !in->is_open) continue;
			if (!s_idx && in->skip_resource) continue;
			if (s_idx && !in->llhas_is_open) continue;

			const char *loc_path = s_idx ? in->llhas_url : (in->local_path ? in->local_path : in->path);

			GF_LOG(GF_LOG_DEBUG, GF_LOG_MMIO, ("[HTTPOut] Writing %u bytes to output %s\n", pck_size, loc_path));

retry:
			if ((in->http_type==GF_SESS_TYPE_HTTP) && in->use_cte) {
				e = gf_dm_sess_send(up_sess, szChunkHdr, chunk_hdr_len);
				e |= gf_dm_sess_send(up_sess, (u8 *) pck_data, pck_size);
				e |= gf_dm_sess_send(up_sess, "\r\n", 2);
			} else {
				e = gf_dm_sess_send(up_sess, (u8 *) pck_data, pck_size);
			}
			if ((e==GF_IP_CONNECTION_CLOSED) || (e==GF_URL_REMOVED)) {
				if (file_start && (nb_retry<10) ) {
					in->is_open = GF_FALSE;
					nb_retry++;
					//reopen
					if (s_idx) {
						if (httpout_open_input_llhas(ctx, in, in->llhas_url)) {
							//force sync
							while (in->flush_llhas_open) {
								e = gf_dm_sess_process(in->llhas_upload);
								if (e==GF_IP_NETWORK_EMPTY) {
									gf_sleep(1);
									continue;
								}
								if (!e) in->flush_llhas_open = GF_FALSE;
								break;
							}
							if (!in->flush_llhas_open)
								goto retry;
						}
					} else {
						if (httpout_open_input(ctx, in, in->path, GF_FALSE, GF_FALSE, GF_FALSE, GF_TRUE)) {
							//force sync
							while (in->flush_open) {
								e = gf_dm_sess_process(in->upload);
								if (e==GF_IP_NETWORK_EMPTY) {
									gf_sleep(1);
									continue;
								}
								if (!e) in->flush_open = GF_FALSE;
								break;
							}
							if (!in->flush_open)
								goto retry;
						}
					}
				}
				if (s_idx) in->flush_llhas_open = GF_FALSE;
				else in->flush_open = GF_FALSE;

				GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Connection lost, aborting source %s\n", loc_path));
				httpout_input_in_error(in, GF_IP_CONNECTION_CLOSED);
				httpout_close_input(ctx, in);
				return 0;
			}

			if (e) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_MMIO, ("[HTTPOut] Error writing to output %s: %s\n", loc_path, gf_error_to_string(e) ));
				out = 0;
			}
		}

	} else {
		char szChunkHdr[100];
		u32 chunk_hdr_len=0;
		u32 i, count = gf_list_count(ctx->active_sessions);

		if (in->resource || in->llhas_part) {

			if (in->resource) {
				GF_LOG(GF_LOG_DEBUG, GF_LOG_MMIO, ("[HTTPOut] Writing %d bytes to output %s\n", pck_size, in->local_path ? in->local_path : in->path));
				out = (u32) gf_fwrite(pck_data, pck_size, in->resource);
				gf_fflush(in->resource);
			}
			if (in->llhas_part && !no_llhas) {
				GF_LOG(GF_LOG_DEBUG, GF_LOG_MMIO, ("[HTTPOut] Writing %d bytes to output %s\n", pck_size, in->llhas_part_path));
				u32 wb = (u32) gf_fwrite(pck_data, pck_size, in->llhas_part);
				if (wb != pck_size) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Write error for LLHAS chunk, wrote %d bytes but had %d to write\n", wb, pck_size));
					out = 0; //to trigger IO err in process
				} else if (!in->resource) {
					out = pck_size;
				}
				gf_fflush(in->llhas_part);
			}
		} else {
			out = pck_size;
		}

		for (i=0; i<count; i++) {
			GF_HTTPOutSession *sess = gf_list_get(ctx->active_sessions, i);
			if (sess->in_source != in) continue;
			if (sess->done) continue;

			if (sess->send_init_data && in->tunein_data_size && !sess->file_in_progress) {
				if (!sess->http_type && in->use_cte) {
					char szHdrInit[100];
					sprintf(szHdrInit, "%X\r\n", in->tunein_data_size);
					u32 len_hdr = (u32) strlen(szHdrInit);
					gf_dm_sess_send(sess->http_sess, szHdrInit, len_hdr);
					gf_dm_sess_send(sess->http_sess, in->tunein_data, in->tunein_data_size);
					gf_dm_sess_send(sess->http_sess, "\r\n", 2);
				} else {
					gf_dm_sess_send(sess->http_sess, in->tunein_data, in->tunein_data_size);
				}
				sess->nb_bytes += in->tunein_data_size;
			}
			sess->send_init_data = GF_FALSE;

			/*source is read from disk but a different file handle is used, force refresh by using fseek (so use fsize and seek back to current pos)*/
			if (sess->file_in_progress) {
				sess->file_size = gf_fsize(sess->resource);
				gf_fseek(sess->resource, sess->file_pos, SEEK_SET);
			}
			/*source is not read from disk, write data*/
			else {
				GF_Err e;
				if (!sess->http_type && in->use_cte) {
					if (!chunk_hdr_len) {
						sprintf(szChunkHdr, "%X\r\n", pck_size);
						chunk_hdr_len = (u32) strlen(szChunkHdr);
					}
					e = gf_dm_sess_send(sess->http_sess, szChunkHdr, chunk_hdr_len);
					e |= gf_dm_sess_send(sess->http_sess, (u8*) pck_data, pck_size);
					e |= gf_dm_sess_send(sess->http_sess, "\r\n", 2);
				} else {
					e = gf_dm_sess_send(sess->http_sess, (u8*) pck_data, pck_size);
				}
				if ((e==GF_IP_CONNECTION_CLOSED) || (e==GF_URL_REMOVED)) {
					httpout_close_session(sess, e);
				}
				if (!e)
					sess->nb_bytes += pck_size;
			}
		}
	}
	//don't reschedule, we will be notified when new packets are ready
	httpout_cancel_wake(ctx);
	return out;
}

static Bool httpout_input_write_ready(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in)
{
	u32 i, count;
	if (ctx->has_read_dir)
		return GF_TRUE;

	if (in->upload) {
		if (!in->upload_sock) {
			in->upload_sock = gf_dm_sess_get_socket(in->upload);
			if (!in->upload_sock) return GF_FALSE;
			gf_sk_group_register(ctx->sg, in->upload_sock);
			gf_sk_group_select(ctx->sg, 10, GF_SK_SELECT_BOTH);
			gf_sk_set_buffer_size(in->upload_sock, GF_FALSE, ctx->block_size);
			gf_sk_set_buffer_size(in->upload_sock, GF_TRUE, ctx->block_size);

		}
		if (!gf_sk_group_sock_is_set(ctx->sg, in->upload_sock, GF_SK_SELECT_WRITE))
			return GF_FALSE;
		//flush session if async, with no select
		if (gf_dm_sess_flush_async(in->upload, GF_TRUE) == GF_IP_NETWORK_EMPTY)
			return GF_FALSE;
		return GF_TRUE;
	}

	count = gf_list_count(ctx->active_sessions);
	if (!count) return GF_FALSE;

	u32 nb_ready=0;
	for (i=0; i<count; i++) {
		GF_HTTPOutSession *sess = gf_list_get(ctx->active_sessions, i);
		if (sess->in_source != in) continue;
		if (sess->done) continue;
		//file-based upload
		if (sess->file_in_progress) continue;
		//direct stream write, check if ready

		if (sess->socket && !gf_sk_group_sock_is_set(ctx->sg, sess->socket, GF_SK_SELECT_WRITE))
			continue;
		nb_ready++;
		//data still pending, flush. If flush not full, check how many bytes are still pending
		if (gf_dm_sess_flush_async(sess->http_sess, GF_TRUE)==GF_IP_NETWORK_EMPTY) {
			//decide what to do if one source is not reading fast enough
			u32 bytes_pending = gf_dm_sess_async_pending(sess->http_sess);
			if (bytes_pending > ctx->max_async_buf) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Peer %s not reading fast enough on shared output connection (%d bytes in async buffer), disconnecting it\n", sess->peer_address, bytes_pending ));
				httpout_del_session(sess);
				count--;
				i--;
			}
		}
	}
	return nb_ready ? GF_TRUE : GF_FALSE;
}

static void httpin_send_seg_info(GF_HTTPOutInput *in)
{
	GF_FilterEvent evt;

	GF_FEVT_INIT(evt, GF_FEVT_SEGMENT_SIZE, in->ipid);
	evt.seg_size.seg_url = NULL;

	if (in->dash_mode==1) {
		evt.seg_size.is_init = 1;
		in->dash_mode = 2;
		evt.seg_size.media_range_start = 0;
		evt.seg_size.media_range_end = 0;
		gf_filter_pid_send_event(in->ipid, &evt);
	} else {
		//we already sent the info
		if (in->seg_info_sent) return;
		evt.seg_size.is_init = 0;
		evt.seg_size.media_range_start = in->offset_at_seg_start;
		//end range excludes last byte, except if 0 size (some text segments)
		evt.seg_size.media_range_end = in->nb_write ? (in->nb_write-1) : 0;
		in->offset_at_seg_start = 1+evt.seg_size.media_range_end;
		gf_filter_pid_send_event(in->ipid, &evt);
		in->seg_info_sent = GF_TRUE;
	}
}

static void httpout_prune_files(GF_HTTPOutCtx *ctx, GF_HTTPOutInput *in)
{
	//not sending/writing anything, delete files
	if (!in->is_open && in->file_deletes && !in->flush_close) {
		while (gf_list_count(in->file_deletes)) {
			char *url = gf_list_pop_front(in->file_deletes);
			httpout_open_input(ctx, in, url, GF_TRUE, GF_FALSE, GF_FALSE, GF_FALSE);
			//URL may be queued for later delete, remove it
			if (in->past_files) {
				u32 i, count = gf_list_count(in->past_files);
				for (i=0; i<count; i++) {
					char *past_url = gf_list_get(in->past_files, i);
					if (!strcmp(past_url, url)) {
						gf_list_rem(in->past_files, i);
						gf_free(past_url);
						break;
					}
				}
			}
			gf_free(url);
			if (in->flush_open)
				return;
		}
		gf_list_del(in->file_deletes);
		in->file_deletes = NULL;
	}
}

static void httpout_input_drop(GF_HTTPOutInput *in, GF_FilterPacket *pck)
{
	in->start_done = GF_FALSE;
	if (pck==in->no_cte_llhas_cache) {
		in->no_cte_llhas_cache_size = 0;
		in->no_cte_flush_pending = GF_FALSE;
	} else if (pck==in->no_cte_cache) {
		in->no_cte_cache_size = 0;
		in->no_cte_flush_pending = GF_FALSE;
	} else {
		gf_filter_pid_drop_packet(in->ipid);
	}
}

static GF_Err httpout_cache_append(GF_FilterPacket *cache, u32 *cache_size, GF_FilterPacket *pck)
{
	u32 size;
	u8 *new_range;
	const u8 *data = gf_filter_pck_get_data(pck, &size);
	GF_Err e;
	if (!size)
		return GF_OK;
	if (!data)
		return GF_BAD_PARAM;
	e = gf_filter_pck_expand(cache, size, NULL, &new_range, cache_size);
	if (e) 
		return e;
	memcpy(new_range, data, size);
	return GF_OK;
}

static void httpout_process_inputs(GF_HTTPOutCtx *ctx)
{
	Bool keep_alive=GF_FALSE;
	u32 i, nb_eos=0, nb_nopck=0, count = gf_list_count(ctx->inputs);
	for (i=0; i<count; i++) {
		Bool start, end, skip_start;
		const GF_PropertyValue *p;
		const u8 *pck_data;
		u32 pck_size, nb_write;
		Bool no_cte_flush;
		Bool no_cte_fake_open;
		Bool no_cte_no_llhas;
		Bool no_cte_frag_push;
		Bool cte_frag;
		GF_FilterPacket *pck;
		GF_HTTPOutInput *in = gf_list_get(ctx->inputs, i);
		cte_frag = (ctx->cte == CTE_FRAG) && in->upload;

		//prune files (does nothing if waiting for reply
		httpout_prune_files(ctx, in);
		//shutdown PID if server is shuting down (:quit activated)
		if (ctx->done) {
			GF_FilterEvent evt;
			gf_filter_pid_set_discard(in->ipid, GF_TRUE);
			GF_FEVT_INIT(evt, GF_FEVT_STOP, in->ipid);
			gf_filter_pid_send_event(in->ipid, &evt);
			continue;
		}

next_pck:
		skip_start = GF_FALSE;
		no_cte_flush=GF_FALSE;
		no_cte_fake_open = GF_FALSE;
		no_cte_no_llhas = GF_FALSE;
		//if waiting for reply (llhas or regular), flush if possible, otherwise postpone
		if (in->flush_close_llhas && !httpout_close_upload(ctx, in, GF_TRUE)) {
			httpout_ask_wake(ctx, 10);
			keep_alive=GF_TRUE;
			continue;
		}
		if (in->flush_close && !httpout_close_upload(ctx, in, GF_FALSE)) {
			httpout_ask_wake(ctx, 10);
			keep_alive=GF_TRUE;
			continue;
		}

		//no destination and holding for first connect, don't drop
		if (!ctx->hmode && !ctx->has_read_dir && !in->nb_dest && in->hold) {
			continue;
		}
		if (gf_dm_sess_flush_async(in->upload, GF_TRUE) == GF_IP_NETWORK_EMPTY) {
			httpout_ask_wake(ctx, 1);
			continue;
		}
		if (gf_dm_sess_flush_async(in->llhas_upload, GF_TRUE) == GF_IP_NETWORK_EMPTY) {
			httpout_ask_wake(ctx, 1);
			continue;
		}

		pck = (cte_frag && in->no_cte_flush_pending && in->no_cte_llhas_cache_size)
			? in->no_cte_llhas_cache : gf_filter_pid_get_packet(in->ipid);
		if (!pck && cte_frag && in->no_cte_llhas_cache_size && gf_filter_pid_is_eos(in->ipid) && !gf_filter_pid_is_flush_eos(in->ipid)) {
			Bool cache_start;
			//flush any final bytes even if the producer did not mark the last fragment
			pck = in->no_cte_llhas_cache;
			gf_filter_pck_get_framing(pck, &cache_start, NULL);
			gf_filter_pck_set_framing(pck, cache_start, GF_TRUE);
			in->no_cte_flush_pending = GF_TRUE;
		}
		if (!pck && (in->use_cte || !in->no_cte_flush_pending)) {
			//check end of PID state
			if (gf_filter_pid_is_eos(in->ipid) && !gf_filter_pid_is_flush_eos(in->ipid)) {
				if (in->no_cte_cache_size || in->no_cte_llhas_cache_size) {
					no_cte_flush = GF_TRUE;
				} else {
					nb_eos++;
					if (in->dash_mode && !in->seg_info_sent) {
						httpin_send_seg_info(in);
					}
					httpout_close_input(ctx, in);

					if (in->flush_close || in->flush_close_llhas)
						keep_alive = GF_TRUE;
				}
			}
			if (!no_cte_flush) {
				nb_nopck++;
				//test mode, don't destroy too early: relax the polling instead of asking for it
				if (ctx->hold && gf_sys_is_test_mode() && (gf_list_count(ctx->sessions)==1))
					httpout_ask_wake(ctx, 50000);
				else
					httpout_ask_wake(ctx, 1000);
				continue;
			}
		}
		if (in->in_error) {
			continue;
		}

		if (pck) {
			gf_filter_pck_get_framing(pck, &start, &end);
		} else {
			start = no_cte_flush;
			end = GF_FALSE;
		}

		//reuse the LL-HAS packet cache for CTE fragments:
		//- its first packet carries the segment and part properties;
		//- the end flag is set when the producer signals a completed fragment.
		p = cte_frag ? gf_filter_pid_get_property_str(in->ipid, "isom:frag_end") : NULL;
		if (cte_frag && (pck != in->no_cte_llhas_cache)) {
			const GF_PropertyValue *frag_end, *eods;
			Bool has_markers = p && (p->type == GF_PROP_BOOL) && p->value.boolean;
			u32 size;
			GF_Err e;

			eods = gf_filter_pck_get_property(pck, GF_PROP_PCK_EODS);
			if (in->no_cte_llhas_cache_size && (!has_markers || start || (eods && eods->value.boolean))) {
				in->no_cte_flush_pending = GF_TRUE;
				httpout_ask_wake(ctx, 1);
				goto next_pck;
			}
			if (!has_markers) goto cte_frag_done;
			frag_end = gf_filter_pck_get_property_str(pck, "isom:frag_end");
			gf_filter_pck_get_data(pck, &size);
			if (!size && !in->no_cte_llhas_cache_size) goto cte_frag_done;
			if (!in->no_cte_llhas_cache_size) {
				if (in->no_cte_llhas_cache) gf_filter_pck_discard(in->no_cte_llhas_cache);
				in->no_cte_llhas_cache = gf_filter_pck_dangling_clone(pck, NULL);
				if (!in->no_cte_llhas_cache) {
					gf_filter_setup_failure(ctx->filter, GF_OUT_OF_MEM);
					in->in_error = GF_TRUE;
					continue;
				}
				in->no_cte_llhas_cache_size = size;
			} else {
				e = httpout_cache_append(in->no_cte_llhas_cache, &in->no_cte_llhas_cache_size, pck);
				if (e) {
					gf_filter_setup_failure(ctx->filter, e);
					in->in_error = GF_TRUE;
					continue;
				}
			}
			if (end || (frag_end && frag_end->value.boolean)) {
				Bool cache_start;
				gf_filter_pck_get_framing(in->no_cte_llhas_cache, &cache_start, NULL);
				gf_filter_pck_set_framing(in->no_cte_llhas_cache, cache_start, end);
				in->no_cte_flush_pending = GF_TRUE;
			}
			gf_filter_pid_drop_packet(in->ipid);
			httpout_ask_wake(ctx, 1);
			goto next_pck;
		}
cte_frag_done:

		//CTE disabled, we need to reaggregate full packet on one hand and LLHAS fragments on the other
		//in CTE mode, the input is open on first packet of segment, and if needed opened for LLHAS
		//in non-CTE mode, we must push fragments before the segment. Therefore
		//- we fake an open() on the segment to setup paths without opening / writing (variable no_cte_fake_open)
		//- when flushing the segment (all fragments are written), we don't write anything on the LLHAS (variable no_cte_no_llhas)
		no_cte_frag_push = GF_FALSE;
		if (!in->use_cte) {
			p = pck ? gf_filter_pck_get_property(pck, GF_PROP_PCK_LLHAS_FRAG_NUM) : NULL;
			//new LLHAS fragment or EOS, flush previous
			if ((p || no_cte_flush) && in->no_cte_llhas_cache_size) {
				pck = in->no_cte_llhas_cache;
				in->file_size = in->no_cte_llhas_cache_size;
				httpout_ask_wake(ctx, 1);
				start = end = GF_FALSE;
				no_cte_frag_push = GF_TRUE;
				//we always push LLHAS frag first, so we will need to fake an open on the regular fragment to properly setup segment name
				if (!in->llhas_is_open) {
					Bool seg_start, seg_end;
					gf_filter_pck_get_framing(in->no_cte_llhas_cache, &seg_start, &seg_end);
					if (seg_start)
						no_cte_fake_open = GF_TRUE;
				}
			}
			//new file, flush previous file
			else if (start && in->no_cte_cache_size) {
				pck = in->no_cte_cache;
				start = end = GF_TRUE;
				in->file_size = in->no_cte_cache_size;
				httpout_ask_wake(ctx, 1);
				//disable writing LLHAS data
				no_cte_no_llhas = GF_TRUE;
			}
			else if (start && end) {
				gf_filter_pck_get_data(pck, &in->file_size);
			} else {
				if (!pck) {
					in->no_cte_flush_pending = GF_FALSE;
					goto next_pck;
				}
				//start new packet
				if (start) {
					gf_assert(in->no_cte_cache_size==0);
					in->no_cte_cache = gf_filter_pck_dangling_clone(pck, in->no_cte_cache);
					if (!in->no_cte_cache) {
						gf_filter_setup_failure(ctx->filter, GF_OUT_OF_MEM);
						in->in_error = GF_TRUE;
						continue;
					}
					gf_filter_pck_get_data(pck, &in->no_cte_cache_size);
				} else {
					GF_Err e = httpout_cache_append(in->no_cte_cache, &in->no_cte_cache_size, pck);
					if (e) {
						gf_filter_setup_failure(ctx->filter, e);
						in->in_error = GF_TRUE;
						continue;
					}
				}

				//also aggregate LLHAS
				if (p) {
					gf_assert(in->no_cte_llhas_cache_size==0);
					in->no_cte_llhas_cache = gf_filter_pck_dangling_clone(pck, in->no_cte_llhas_cache);
					if (!in->no_cte_llhas_cache) {
						gf_filter_setup_failure(ctx->filter, GF_OUT_OF_MEM);
						in->in_error = GF_TRUE;
						continue;
					}
					gf_filter_pck_get_data(pck, &in->no_cte_llhas_cache_size);
				} else if (in->no_cte_llhas_cache_size) {
					GF_Err e = httpout_cache_append(in->no_cte_llhas_cache, &in->no_cte_llhas_cache_size, pck);
					if (e) {
						gf_filter_setup_failure(ctx->filter, e);
						in->in_error = GF_TRUE;
						continue;
					}
				}

				gf_filter_pid_drop_packet(in->ipid);
				httpout_ask_wake(ctx, 1);
				if (end) in->no_cte_flush_pending = GF_TRUE;
				continue;
			}
		}

		if (in->dash_mode) {
			p = gf_filter_pck_get_property(pck, GF_PROP_PCK_FILENUM);
			if (p) {
				httpin_send_seg_info(in);

				if ( gf_filter_pck_get_property(pck, GF_PROP_PCK_FILENAME)) {
					start = GF_TRUE;
				} else {
					//single-file case, reset seg_info_flag right away
					in->seg_info_sent = GF_FALSE;
				}
			}
			p = gf_filter_pck_get_property(pck, GF_PROP_PCK_EODS);
			if (p && p->value.boolean) {
				httpin_send_seg_info(in);
				end = GF_TRUE;
				goto packet_done;
			}
		}
		//we are waiting for open ack
		if (in->flush_open) {
			GF_Err e = gf_dm_sess_process(in->upload);
			if (e==GF_IP_NETWORK_EMPTY) continue;
			if (e) {
				httpout_input_in_error(in, e);
				GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] Failed to open output %s: %s, retrying\n", in->path, gf_error_to_string(e) ));
				in->is_open = GF_FALSE;
				//if ignoring error, consider the flush open is done
				if (!ctx->ka) continue;
				//a cached fragment is not the packet currently on the input PID
				if (!cte_frag || (pck != in->no_cte_llhas_cache)) {
					pck = gf_filter_pid_get_packet(in->ipid);
					if (!pck) continue;
				}
			}
			in->flush_open = GF_FALSE;
			//disable start since this setup for this output is already done done
			skip_start = GF_TRUE;
			//in case we had an upgrade
			in->http_type = gf_dm_sess_is_hmux(in->upload);
			if (in->http_type == GF_SESS_TYPE_HTTP3) in->blockio = GF_FALSE;
		}
		//we are waiting for LLHAS open ack - this means that we already processed open for this packet (always before LLHAS), disable start
		if (in->flush_llhas_open) {
			skip_start = GF_TRUE;
		}
		//last retry, we couldn't write but we could open the upload, skip start
		if (in->is_open && in->write_not_ready)
			skip_start = GF_TRUE;

		//open already done for this packet, we were waiting for LLHAS close
		if (in->start_done)
			skip_start = GF_TRUE;

		if ((start && !skip_start) || no_cte_fake_open) {
			Bool is_static = in->is_manifest;
			Bool is_init = GF_FALSE;
			const GF_PropertyValue *fnum, *fname;
			const char *name = NULL;
			fname = NULL;
			if (in->is_open) {
				httpout_close_input(ctx, in);
			}

			httpout_prune_files(ctx, in);
			//both calls above may trigger waiting for reply on session, postpone
			if (in->flush_close)
				continue;

			//file num increased per packet, open new file
			fnum = gf_filter_pck_get_property(pck, GF_PROP_PCK_FILENUM);
			if (fnum) {
				fname = gf_filter_pid_get_property(in->ipid, GF_PROP_PID_OUTPATH);
				//if (!fname) name = ctx->dst;
			}
			//filename change at packet start, open new file
			if (!fname) {
				fname = gf_filter_pck_get_property(pck, GF_PROP_PCK_FILENAME);
				if (fname) in->force_dst_name = GF_FALSE;
			}

			if (fname) name = fname->value.string;

			p = gf_filter_pck_get_property(pck, GF_PROP_PCK_INIT);
			if (p && p->value.boolean) {
				is_static = GF_TRUE;
				is_init = GF_TRUE;
			}

			p = gf_filter_pck_get_property(pck, GF_PROP_PCK_LLHAS_TEMPLATE);
			if (p) {
				if (in->llhas_template) gf_free(in->llhas_template);
				in->llhas_template = gf_strdup(p->value.string);
			}

			p = gf_filter_pck_get_property(pck, GF_PROP_PCK_FILE_REL);
			Bool use_rel = (p && p->value.boolean) ? GF_TRUE : GF_FALSE;
			char *dyn_name=NULL;

			if (!name) {
				/*if PID was connected to an alias, get the alias context to get the destination
				Otherwise PID was directly connected to the main filter, use main filter destination*/
				GF_HTTPOutCtx *orig_ctx = gf_filter_pid_get_alias_udta(in->ipid);
				if (!orig_ctx) orig_ctx = ctx;

				if (orig_ctx->dst_in && (orig_ctx->dst_in != in) ) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Multiple input PIDs with no file name set, broken graph, discarding input %s\n\tYou may retry by adding a new http output filter\n", gf_filter_pid_get_name(in->ipid) ));
					httpout_input_in_error(in, GF_SERVICE_ERROR);
					continue;
				} else {
					name = orig_ctx->dst;
					orig_ctx->dst_in = in;
				}
			} else if (in->force_dst_name && !ctx->dst_in) {
				ctx->dst_in = in;
			} else if (use_rel) {
				dyn_name = gf_url_concatenate(ctx->dst, name);
			}

			httpout_open_input(ctx, in, dyn_name ? dyn_name : name, GF_FALSE, is_static, no_cte_fake_open, !is_init);
			if (dyn_name) gf_free(dyn_name);

			if (!no_cte_fake_open) {
				if (!in->is_open) {
					httpout_input_in_error(in, GF_SERVICE_ERROR);
					continue;
				}

				if (!ctx->hmode && !ctx->has_read_dir && !in->nb_dest) {
					if ((gf_filter_pck_get_dependency_flags(pck)==0xFF) && (gf_filter_pck_get_carousel_version(pck)==1)) {
						pck_data = gf_filter_pck_get_data(pck, &pck_size);
						if (pck_data) {
							in->tunein_data_size = pck_size;
							in->tunein_data = gf_realloc(in->tunein_data, pck_size);
							memcpy(in->tunein_data, pck_data, pck_size);
						}
					}
				}

				if (in->flush_open) {
					continue;
				}
				//reset seg_info_sent only once we have acknowledged opening of the file
				in->seg_info_sent = GF_FALSE;
			}
		}

		p = no_cte_no_llhas ? NULL : gf_filter_pck_get_property(pck, GF_PROP_PCK_LLHAS_FRAG_NUM);
		if (p && in->local_path && (in->resource || (in->skip_resource==SKIP_RES_FILE) || no_cte_frag_push) ) {
			char *llhas_chunkname = gf_mpd_resolve_subnumber(in->llhas_template, in->local_path, p->value.uint);

			httpout_close_llhas_part(ctx, in, GF_FALSE);
			gf_assert(in->llhas_part == NULL);
			GF_LOG(GF_LOG_INFO, GF_LOG_MMIO, ("[HTTPOut] Opening output %s\n", llhas_chunkname));
			//for mem mode, pass the parent gfio for fileIO construction
			in->llhas_part = gf_fopen_ex(llhas_chunkname, ctx->mem_url, "wb", GF_FALSE);
			in->llhas_part_local_path = llhas_chunkname;

			llhas_chunkname = gf_mpd_resolve_subnumber(in->llhas_template, in->path, p->value.uint);
			in->llhas_part_path = llhas_chunkname;
			in->llhas_is_open = GF_TRUE;

			if (ctx->mem_url && in->llhas_part) {
				GF_HTTPFileIO *hio = gf_fileio_get_udta((GF_FileIO *) in->llhas_part);
				hio->in = in;
				hio->is_llhas_chunk = GF_TRUE;
				gf_list_add(in->mem_files, hio);
			}
		} else if (p && in->upload) {
			GF_Err e;

			if (!in->llhas_upload) {
				u32 flags = GF_NETIO_SESSION_NOT_THREADED|GF_NETIO_SESSION_NOT_CACHED|GF_NETIO_SESSION_PERSISTENT;
				if (!in->blockio)
					flags |= GF_NETIO_SESSION_NO_BLOCK;

				in->llhas_upload = gf_dm_sess_new(gf_filter_get_download_manager(ctx->filter), ctx->dst, flags, httpout_in_io_llhas, in, &e);

				if (in->llhas_upload) {
					gf_dm_sess_set_sock_group(in->llhas_upload, ctx->sg);
					gf_dm_sess_set_timeout(in->llhas_upload, ctx->timeout);
				}
			}

			if (in->llhas_upload) {
				if (in->flush_llhas_open) {
					e = gf_dm_sess_process(in->llhas_upload);
					if (e==GF_IP_NETWORK_EMPTY) {
						continue;
					} else if (e) {
						GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Failed to open output %s: %s\n", in->path, gf_error_to_string(e) ));
						in->llhas_is_open = GF_FALSE;
						continue;
					}
					in->flush_llhas_open = GF_FALSE;
				} else {
					//close llhas file - if cannot be done sync, abort (we will resume here at next call)
					httpout_close_input_llhas(ctx, in);
					if (in->flush_close_llhas) {
						in->start_done = GF_TRUE;
						continue;
					}
					in->start_done = GF_FALSE;

					char *llhas_chunkname = gf_mpd_resolve_subnumber(in->llhas_template, in->path, p->value.uint);
					httpout_open_input_llhas(ctx, in, llhas_chunkname);
					gf_free(llhas_chunkname);
					if (in->flush_llhas_open) continue;
				}
			}
		}

		//no destination and not holding packets (either first connection not here or disabled), trash packet
		if (!ctx->hmode && !ctx->has_read_dir && !in->nb_dest && !in->hold) {
			if (end) {
				httpout_close_input(ctx, in);
			}
			httpout_input_drop(in, pck);
			if (in->nb_write && ctx->quit) {
				httpout_input_in_error(in, GF_OK);
				nb_eos++;
			}
			continue;
		}

		in->write_not_ready=GF_FALSE;
		if (!httpout_input_write_ready(ctx, in)) {
			in->write_not_ready=GF_TRUE;
			httpout_ask_wake(ctx, 1);
			GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] push socket not ready\n"));
			continue;
		}

		pck_data = gf_filter_pck_get_data(pck, &pck_size);
		if (in->upload || ctx->single_mode || (in->resource || in->skip_resource || no_cte_frag_push) ) {
			GF_FilterFrameInterface *hwf = gf_filter_pck_get_frame_interface(pck);
			if (pck_data && pck_size) {

				if (in->patch_blocks && gf_filter_pck_get_seek_flag(pck)) {
					u64 bo = gf_filter_pck_get_byte_offset(pck);
					if (bo==GF_FILTER_NO_BO) {
						GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Cannot patch file, wrong byte offset\n"));
					} else {
						if (gf_filter_pck_get_interlaced(pck)) {
							GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Cannot patch file by byte insertion, not supported by HTTP\n"));
						} else {
							u64 pos = in->nb_write;
							//file open pending, flush
							if (in->flush_open) {
								GF_Err e = gf_dm_sess_process(in->upload);
								if (e==GF_IP_NETWORK_EMPTY) continue;
								in->flush_open = GF_FALSE;
								if (e) {
									GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Failed to open output %s: %s\n", in->path, gf_error_to_string(e) ));
									in->is_open = GF_FALSE;
									continue;
								}
							} else {
								//close file - if cannot be done sync, abort (we will resume here at next call)
								httpout_close_input(ctx, in);
								if (in->flush_close)
									continue;

								//re-open file
								in->write_start_range = bo;
								in->write_end_range = bo + pck_size - 1;
								//we muse use sync open here
								httpout_open_input(ctx, in, in->path, GF_FALSE, GF_FALSE, GF_FALSE, GF_FALSE);
								if (in->flush_open) continue;
							}

							nb_write = httpout_write_input(ctx, in, pck_data, pck_size, start, no_cte_no_llhas);
							if (nb_write!=pck_size) {
								GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Write error, wrote %d bytes but had %d to write\n", nb_write, pck_size));
							}
							httpout_close_input(ctx, in);
							//no pb if waiting for reply since we are done with the packet

							in->write_start_range = pos;
							in->write_end_range = 0;
						}
					}
				} else {
					if (in->write_start_range) {
						if (in->flush_open) {
							GF_Err e = gf_dm_sess_process(in->upload);
							if (e==GF_IP_NETWORK_EMPTY) continue;
							in->flush_open = GF_FALSE;
							if (e) {
								GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Failed to open output %s: %s\n", in->path, gf_error_to_string(e) ));
								in->is_open = GF_FALSE;
								continue;
							}
						} else {
							httpout_open_input(ctx, in, in->path, GF_FALSE, GF_FALSE, GF_FALSE, GF_FALSE);
							if (in->flush_open) continue;
						}
					}

					nb_write = httpout_write_input(ctx, in, pck_data, pck_size, start, no_cte_no_llhas);
					if (nb_write!=pck_size) {
						GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Write error, wrote %d bytes but had %d to write\n", nb_write, pck_size));
					}
					in->nb_write += nb_write;
				}
			} else if (hwf) {
				u32 w, h, stride, stride_uv, pf;
				u32 nb_planes, uv_height;
				p = gf_filter_pid_get_property(in->ipid, GF_PROP_PID_WIDTH);
				w = p ? p->value.uint : 0;
				p = gf_filter_pid_get_property(in->ipid, GF_PROP_PID_HEIGHT);
				h = p ? p->value.uint : 0;
				p = gf_filter_pid_get_property(in->ipid, GF_PROP_PID_PIXFMT);
				pf = p ? p->value.uint : 0;

				stride = stride_uv = 0;

				if (gf_pixel_get_size_info(pf, w, h, NULL, &stride, &stride_uv, &nb_planes, &uv_height) == GF_TRUE) {
					u32 k;
					for (k=0; k<nb_planes; k++) {
						u32 j, write_h, lsize;
						const u8 *out_ptr;
						u32 out_stride = k ? stride_uv : stride;
						GF_Err e = hwf->get_plane(hwf, k, &out_ptr, &out_stride);
						if (e) {
							GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Failed to fetch plane #%d data from hardware frame, cannot write\n", k));
							break;
						}
						if (k) {
							write_h = uv_height;
							lsize = stride_uv;
						} else {
							write_h = h;
							lsize = stride;
						}
						for (j=0; j<write_h; j++) {
							nb_write = (u32) httpout_write_input(ctx, in, out_ptr, lsize, start, no_cte_no_llhas);
							if (nb_write!=lsize) {
								GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Write error, wrote %d bytes but had %d to write\n", nb_write, lsize));
							}
							in->nb_write += nb_write;
							out_ptr += out_stride;
							start = GF_FALSE;
						}
					}
				}
			} else {
				GF_LOG(GF_LOG_DEBUG, GF_LOG_HTTP, ("[HTTPOut] No data associated with packet, cannot write\n"));
			}
			httpout_ask_wake(ctx, 1);
		} else if (pck_size) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] output handle is not opened, discarding %d bytes\n", pck_size));
		}

packet_done:
		httpout_input_drop(in, pck);
		if (end) {
			httpout_close_input(ctx, in);
		}
		if (!in->blockio && in->upload && gf_dm_sess_async_pending(in->upload))
			continue;

		goto next_pck;
	}

	if (count && (nb_eos==count)) {
		if (ctx->has_read_dir) {
			if (gf_list_count(ctx->active_sessions))
				gf_filter_post_process_task(ctx->filter);
			else
				ctx->done = GF_TRUE;
		}
		else
			ctx->done = GF_TRUE;
	}
	//push mode and no packets on inputs, do not ask for RT reschedule (we will get called if new packets are to be processed)
	if ((nb_nopck==count) && (ctx->hmode==MODE_PUSH))
		httpout_cancel_wake(ctx);

	if (keep_alive)
		gf_filter_post_process_task(ctx->filter);
}

static GF_Err httpout_process(GF_Filter *filter)
{
	GF_Err e=GF_OK;
	u32 i, count;
	GF_HTTPOutCtx *ctx = gf_filter_get_udta(filter);

	if (ctx->done && !ctx->nb_sess_flush_pending)
		return GF_EOS;

#ifdef GPAC_HAS_QJS
	if (ctx->jsc && ctx->owns_context) {
		gf_js_lock(ctx->jsc, GF_TRUE);
		js_std_loop(ctx->jsc);
		gf_js_lock(ctx->jsc, GF_FALSE);
	}
#endif

	//fresh set of wake requests for this pass
	ctx->wake_request_us = -1;
	ctx->no_reschedule = GF_FALSE;

	e = gf_sk_group_select(ctx->sg, 10, GF_SK_SELECT_BOTH);
	if ((e==GF_OK) && (ctx->server_sock||ctx->server_sock_h3)) {
		//server mode, check pending connections
		if (ctx->server_sock && gf_sk_group_sock_is_set(ctx->sg, ctx->server_sock, GF_SK_SELECT_READ)) {
			httpout_check_new_session(ctx, ctx->server_sock);
		}
		if (ctx->server_sock_alt && gf_sk_group_sock_is_set(ctx->sg, ctx->server_sock_alt, GF_SK_SELECT_READ)) {
			httpout_check_new_session(ctx, ctx->server_sock_alt);
		}

#ifdef GPAC_HAS_QUIC
		if (ctx->server_sock_h3 && gf_sk_group_sock_is_set(ctx->sg, ctx->server_sock_h3, GF_SK_SELECT_READ)) {
			gf_dm_quic_process(ctx->quic_sock);
		}
#endif
		count = gf_list_count(ctx->active_sessions);
		for (i=0; i<count; i++) {
			GF_HTTPOutSession *sess = gf_list_get(ctx->active_sessions, i);
			if ((sess->flush_close && !httpout_sess_flush_close(sess, GF_FALSE, GF_FALSE))
#ifdef GPAC_HAS_QJS
				|| (sess->async_pending==1)
#endif
			) {
				httpout_ask_wake(ctx, 1);
				gf_filter_post_process_task(filter);
				continue;
			}

			if (sess->async_pending==2) {
				GF_NETIO_Parameter par;
				memset(&par, 0, sizeof(GF_NETIO_Parameter));
				par.msg_type = GF_NETIO_PARSE_REPLY;
				par.reply = sess->method_type;
				httpout_sess_io(sess, &par);
			}


			//if true push, don't process
			if (sess->in_source && !sess->file_in_progress) continue;

			//regular download
			if (sess->http_sess)
				httpout_process_session(filter, ctx, sess);

			//closed, remove - the session may have been closed previously but not removed from our list
			if (! sess->http_sess) {
				httpout_del_session(sess);
				i--;
				count--;
				if (!count && ctx->quit)
					ctx->done = GF_TRUE;
				continue;
			}

			if (sess->sub_sess_pending) {
				sess->sub_sess_pending = GF_FALSE;
				count = gf_list_count(ctx->active_sessions);
				i = -1;
			}
		}
	} else if ((e==GF_IP_NETWORK_EMPTY) && gf_list_count(ctx->active_sessions)) {
		httpout_ask_wake(ctx, 1);
	}
#ifdef GPAC_HAS_QUIC
	if (gf_dm_quic_verify(ctx->quic_sock)==GF_OK)
		httpout_ask_wake(ctx, 1);
#endif

	httpout_process_inputs(ctx);

	if (ctx->timeout && (ctx->server_sock||ctx->server_sock_h3)) {
		u32 nb_active=0;
		count = gf_list_count(ctx->active_sessions);
		for (i=0; i<count; i++) {
			u32 diff_sec;
			GF_HTTPOutSession *sess = gf_list_get(ctx->active_sessions, i);
			if (sess->http_sess) nb_active++;

			diff_sec = (u32) (gf_sys_clock_high_res() - sess->last_active_time)/1000000;
			if (diff_sec>ctx->timeout) {
				GF_LOG(sess->done ? GF_LOG_INFO : GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Timeout for peer %s after %d sec, closing connection (last request %s)\n", sess->peer_address, diff_sec, sess->in_source ? sess->in_source->path : (sess->path ? sess->path : sess->req_url) ));

				httpout_close_session(sess, GF_IP_UDP_TIMEOUT);

				httpout_del_session(sess);
				i--;
				count--;
			}
		}
		if (count && !nb_active && (ctx->hmode==MODE_SOURCE)) {
			ctx->done = GF_TRUE;
			return GF_EOS;
		}
		if (ctx->had_connections && !count) {
			ctx->done = GF_TRUE;
			return GF_EOS;
		}
	}

	if (e==GF_EOS) {
		if (ctx->dst) return GF_EOS;
		e=GF_OK;
	}

	//nothing asked for a timer this pass: poll, fast while a client is bursting
	//and slow when idle. A burst would otherwise wait a full idle interval per
	//request, since the keep-alive re-post runs before the next request arrives.
	//The idle session timeout scan still needs a periodic wake, so this applies
	//even with no request pending.
	if ((ctx->wake_request_us < 0) && !ctx->no_reschedule)
		ctx->wake_request_us = httpout_has_recent_activity(ctx, 250000) ? 1000 : 50000;

#ifdef GPAC_HAS_QUIC
	{
		s32 quic_wake = gf_dm_quic_next_wake(ctx->quic_sock);
		if (quic_wake > 0 && (ctx->wake_request_us <= 0 || quic_wake < ctx->wake_request_us))
			ctx->wake_request_us = quic_wake;
	}
#endif
	if (ctx->wake_request_us>0) {
		gf_filter_ask_rt_reschedule(filter, (u32) ctx->wake_request_us);
	}

	return e;
}

static Bool httpout_process_event(GF_Filter *filter, const GF_FilterEvent *evt)
{
	GF_HTTPOutInput *in;
	GF_HTTPOutCtx *ctx = (GF_HTTPOutCtx *) gf_filter_get_udta(filter);

	if (ctx->hmode==MODE_SOURCE) {
		if (evt->base.type==GF_FEVT_STOP) {
			u32 i, count = gf_list_count(ctx->sessions);
			for (i=0; i<count; i++) {
				GF_HTTPOutSession *sess = gf_list_get(ctx->sessions, i);
				if (sess->opid == evt->base.on_pid) {
					httpout_close_session(sess, GF_URL_REMOVED);
				}
			}
		}
		return GF_FALSE;
	}

	if (evt->base.type!=GF_FEVT_FILE_DELETE)
		return GF_FALSE;

	if (!evt->base.on_pid) return GF_TRUE;
	in = gf_filter_pid_get_udta(evt->base.on_pid);
	if (!in) return GF_TRUE;

	//simple server mode (no record, no push), nothing to do
	if (!in->upload && !ctx->has_read_dir) return GF_TRUE;

	if (!in->file_deletes)
		in->file_deletes = gf_list_new();
	gf_list_add(in->file_deletes, gf_strdup(evt->file_del.url));
	return GF_TRUE;
}

static GF_FilterProbeScore httpout_probe_url(const char *url, const char *mime)
{
	if (!strnicmp(url, "http://", 7)) return GF_FPROBE_SUPPORTED;
	if (!strnicmp(url, "https://", 8)) return GF_FPROBE_SUPPORTED;
	return GF_FPROBE_NOT_SUPPORTED;
}

static Bool httpout_use_alias(GF_Filter *filter, const char *url, const char *mime)
{
	u32 len;
	char *sep;
	GF_HTTPOutCtx *ctx = (GF_HTTPOutCtx *) gf_filter_get_udta(filter);

	//check we have same hostname. If so, accept this destination as a source for our filter
	sep = strstr(url, "://");
	if (!sep) return GF_FALSE;
	sep += 3;
	sep = strchr(sep, '/');
	if (!sep) {
		if (!strcmp(ctx->dst, url)) return GF_TRUE;
		return GF_FALSE;
	}
	len = (u32) (sep - url);
	if (ctx->dst && !strncmp(ctx->dst, url, len)) return GF_TRUE;
	return GF_FALSE;
}

static const GF_FilterCapability HTTPOutCaps[] =
{
	CAP_UINT(GF_CAPS_INPUT,GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
	CAP_STRING(GF_CAPS_INPUT,GF_PROP_PID_FILE_EXT, "*"),
	CAP_STRING(GF_CAPS_INPUT,GF_PROP_PID_MIME, "*")
};


#define OFFS(_n)	#_n, offsetof(GF_HTTPOutCtx, _n)
static const GF_FilterArgs HTTPOutArgs[] =
{
	{ OFFS(dst), "location of destination resource", GF_PROP_NAME, NULL, NULL, 0},
	{ OFFS(port), "server port", GF_PROP_UINT_LIST, "0", NULL, 0},
	{ OFFS(ifce), "default network interface to use", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(rdirs), "list of directories to expose for read", GF_PROP_STRING_LIST, NULL, NULL, 0},
	{ OFFS(wdir), "directory to expose for write", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(cert), "certificate file in PEM format to use for TLS mode", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(pkey), "private key file in PEM format to use for TLS mode", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(block_size), "block size used to read and write TCP socket", GF_PROP_UINT, "10000", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(user_agent), "user agent string, by default solved from GPAC preferences", GF_PROP_STRING, "$GUA", NULL, 0},
	{ OFFS(close), "close HTTP connection after each request", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(maxc), "maximum number of connections, 0 is unlimited", GF_PROP_UINT, "100", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(maxp), "maximum number of connections for one peer (0 is unlimited)", GF_PROP_UINT, "6", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(cache_control), "specify the `Cache-Control` string to add (`none` disable cache control and ETag)", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(hold), "hold packets until one client connects", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(hmode), "filter operation mode, ignored if [-wdir]() is set\n"
	"- default: run in server mode\n"
	"- push: run in client mode using PUT or POST\n"
	"- source: use server as source filter on incoming PUT/POST", GF_PROP_UINT, "default", "default|push|source", GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(timeout), "timeout in seconds for persistent connections (0 disable timeout)", GF_PROP_UINT, "30", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(ext), "set extension for graph resolution, regardless of file extension", GF_PROP_NAME, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(mime), "set mime type for graph resolution", GF_PROP_NAME, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(quit), "exit server once all connections are closed (for test purposes)", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(post), "use POST instead of PUT for uploading files", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(dlist), "enable HTML listing for GET requests on directories", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(sutc), "insert server UTC in response headers as `Server-UTC: VAL_IN_MS`", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(cors), "insert CORS header allowing all domains\n"
		"- off: disable CORS\n"
		"- on: enable CORS\n"
		"- auto: enable CORS when `Origin` is found in request", GF_PROP_UINT, "auto", "auto|off|on", GF_FS_ARG_HINT_EXPERT},
	{ OFFS(reqlog), "provide short log of the requests indicated in this option (comma separated list, `*` for all) regardless of HTTP log settings. Value `REC` logs file writing start/end. If prefix `-` is set, do not log request end", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(ice), "insert ICE meta-data in response headers in sink mode", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(max_client_errors), "force disconnection after specified number of consecutive errors from HTTTP 1.1 client (ignored in H/2 or when `close` is set)", GF_PROP_UINT, "20", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(max_cache_segs), "maximum number of segments cached per HAS quality (see filter help)", GF_PROP_SINT, "5", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(reopen), "in server mode with no read dir, accept requests on files already over but with input pid not in end of stream", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(max_async_buf), "maximum async buffer size in bytes when sharing output over multiple connection without file IO", GF_PROP_UINT, "100000", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(blockio), "use blocking IO in push or source mode or in server mode with no read dir", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(ka), "keep input alive if failure in push mode", GF_PROP_BOOL, "true", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(hdrs), "additional HTTP headers to inject, even values are names, odd values are values ", GF_PROP_STRING_LIST, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
#ifdef GPAC_HAS_QJS
	{ OFFS(js), "javascript logic for server", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
#endif
	{ OFFS(zmax), "maximum uncompressed size allowed for gzip or deflate compression for text files (only enabled if client indicates it), 0 will disable compression", GF_PROP_UINT, "50000", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(cte), "chunked transfer-encoding mode\n"
		"- true: use chunked transfer-encoding when possible\n"
		"- false: disable chunked transfer-encoding\n"
		"- frag: in push mode, buffer complete live DASH MP4 fragments and send each as one HTTP/1.1 chunk", GF_PROP_UINT, "true", "false|true|frag", GF_FS_ARG_HINT_EXPERT},
	{ OFFS(maxs), "maximum upload size allowed in bytes", GF_PROP_UINT, "50M", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(norange), "disable byte range support in GET (reply 200 on partial requests)", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{0}
};


GF_FilterRegister HTTPOutRegister = {
	.name = "httpout",
	GF_FS_SET_DESCRIPTION("HTTP server")

	GF_FS_SET_HELP("The HTTP output filter can act as:\n"
		"- a simple HTTP server\n"
		"- an HTTP server sink\n"
		"- an HTTP server file sink\n"
		"- an HTTP __client__ sink\n"
		"- an HTTP server __source__\n"
		"  \n"
		"The server currently handles GET, HEAD, PUT, POST, DELETE methods, and basic OPTIONS support.\n"
		"Single or multiple byte ranges are supported for both GET and PUT/POST methods, in all server modes.\n"
		"- for GET, the resulting body is a single-part body formed by the concatenated byte ranges as requested (no overlap checking).\n"
		"- for PUT/POST, the received data is pushed to the target file according to the byte ranges specified in the client request.\n"
		"  \n"
		"Warning: the partial PUT request is RFC2616 compliant but not compliant with RFC7230. PATCH method is not yet implemented in GPAC.\n"
		"  \n"
		"When a single read directory is specified, the server root `/` is the content of this directory.\n"
		"When multiple read directories are specified, the server root `/` contains the list of the mount points with their directory names.\n"
		"When a write directory is specified, the upload resource name identifies a file in this directory (the write directory name is not present in the URL).\n"
		"  \n"
		"Warning: files uploaded / created in the write directory are always created in non-atomic modes.\n"
		"  \n"
		"A directory rule file (cf `gpac -h creds`) can be specified in [-rdirs]() but NOT in [-wdir](). When rules are used:\n"
		"- if a directory has a `name` rule, it will be used in the URL\n"
		"- otherwise, the directory is directly available under server root `/`\n"
		"- read and write access rights are checked\n"
		"EX [foodir]\n"
		"EX name=bar\n"
		"Content `RES` of this directory is exposed as `http://SERVER/bar/RES`.\n"
		"  \n"
		"To authenticate services handled by bindings, use a non-existing directory and a name describing the authentication.\n"
		"EX [NonExistingDir]\n"
		"EX name=service_root\n"
		"Requests in the form `http://SERVER/service_root/*` will be authenticated by this rule.\n"
		"  \n"
		"Listing can be enabled on server using [-dlist]().\n"
		"When disabled, a GET on a directory will fail.\n"
		"When enabled, a GET on a directory will return a simple HTML listing of the content inspired from Apache.\n"
		"  \n"
		"Custom headers can be specified using [-hdrs](), they apply to all requests. For more advanced control on requests, use a javascript binding (see [-js]() and howtos).\n"
		"  \n"
		"Text files are compressed using gzip or deflate if the client accepts these encodings, unless [-zmax]() is set to 0.\n"
		"  \n"
		"# Simple HTTP server\n"
		"In this mode, the filter does not need any input connection and exposes all files in the directories given by [-rdirs]().\n"
		"PUT and POST methods are only supported if a write directory is specified by [-wdir]() option.\n"
		"EX gpac httpout:rdirs=outcoming\n"
		"This sets up a read-only server.\n"
		"  \n"
		"EX gpac httpout:wdir=incoming\n"
		"This sets up a write-only server.\n"
		"  \n"
		"EX gpac httpout:rdirs=outcoming:wdir=incoming:port=8080\n"
		"This sets up a read-write server running on [-port]() 8080.\n"
		"  \n"
		"# HTTP server sink\n"
		"In this mode, the filter will forward input PIDs to connected clients, trashing the data if no client is connected unless [-hold]() is specified.\n"
		"The filter does not use any read directory in this mode.\n"
		"This mode is mostly useful to setup live HTTP streaming of media sessions such as MP3, MPEG-2 TS or other multiplexed representations:\n"
		"EX gpac -i MP3_SOURCE -o http://localhost/live.mp3 --hold\n"
		"In this example, the server waits for client requests on `/live.mp3` and will then push each input packet to all connected clients.\n"
		"If the source is not real-time, you can inject a reframer filter performing realtime regulation.\n"
		"EX gpac -i MP3_SOURCE reframer:rt=on -o http://localhost/live.mp3\n"
		"In this example, the server will push each input packet to all connected clients, or trash the packet if no connected clients.\n"
		"  \n"
		"In this mode, ICECast meta-data can be inserted using [-ice](). The default inserted values are `ice-audio-info`, `icy-br`, `icy-pub` (set to 1) and `icy-name` if input `ServiceName` property is set.\n"
		"The server will also look for any property called `ice-*` on the input PID and inject them.\n"
		"EX gpac -i source.mp3:#ice-Genre=CoolRock -o http://IP/live.mp3 --ice\n"
		"This will inject the header `ice-Genre: CoolRock` in the response."
		"  \n"
		"Once one complete input file is sent, it is no longer available for download unless [-reopen]() is set and input PID is not over.\n"
		"  \n"
		"This mode should not be used with multiple files muxers such as DASH or HLS.\n"
		"  \n"
		"# HTTP server file sink\n"
		"In this mode, the filter will write input PIDs to files in the first read directory specified, acting as a file output sink.\n"
		"The filter uses a read directory in this mode, which must be writable.\n"
		"Upon client GET request, the server will check if the requested URL matches the name of a file currently being written by the server.\n"
		"- If so, the server will:\n"
		"  - send the content using HTTP chunk transfer mode, starting with what is already written on disk\n"
		"  - push remaining data to the client as soon as received while writing it to disk, until source file is done\n"
		"- If not so, the server will simply send the file from the disk as a regular HTTP session, without chunk transfer.\n"
		"  \nThis mode is typically used for origin server in HAS sessions where clients may request files while they are being produced (low latency DASH).\n"
		"EX gpac -i SOURCE reframer:rt=on -o http://localhost:8080/live.mpd --rdirs=temp --dmode=dynamic --cdur=0.1\n"
		"In this example, a real-time dynamic DASH session with chunks of 100ms is created, writing files to `temp`. A client connecting to the live edge will receive segments as they are produced using HTTP chunk transfer.\n"
		"  \n"
		"The server can store incoming files to memory mode by setting the read directory to `gmem`.\n"
		"In this mode, [-max_cache_segs]() is always at least 1.\n"
		"  \n"
		"If [-max_cache_segs]() value `N` is not 0, each incoming PID will store at most:\n"
		"- `MIN(N, time-shift depth)` files if stored in memory\n"
		"- `-N` files if stored locally and `N` is negative\n"
		"- `MAX(N, time-shift depth)` files if stored locally and `N` is positive\n"
		"- unlimited otherwise (files stored locally, `N` is positive and no time-shift info)\n"
		"  \n"
		"# HTTP client sink\n"
		"In this mode, the filter will upload input PIDs data to remote server using PUT (or POST if [-post]() is set).\n"
		"This mode must be explicitly activated using [-hmode]().\n"
		"The filter uses no read or write directories in this mode.\n"
		"EX gpac -i SOURCE -o http://targethost:8080/live.mpd:gpac:hmode=push\n"
		"In this example, the filter will send PUT methods to the server running on [-port]() 8080 at `targethost` location (IP address or name).\n"
		"With `cte=frag`, the first HTTP chunk of a media segment contains its segment header, then complete fragments are buffered and transmitted. This parameter does not control HTTP/2 or HTTP/3 framing, or chunk boundaries after an HTTP intermediary.\n"
		"  \n"
		"# HTTP server source\n"
		"In this mode, the server acts as a source rather than a sink. It declares incoming PUT or POST methods as output PIDs\n"
		"This mode must be explicitly activated using [-hmode]().\n"
		"The filter uses no read or write directories in this mode, and uploaded data is NOT stored by the server.\n"
		"EX gpac httpout:hmode=source vout aout\n"
		"In this example, the filter will try to play uploaded files through video and audio output.\n"
		"  \n"
		"# HTTPS server\n"
		"The server can run over TLS (https) for all the server modes. TLS is enabled by specifying [-cert]() and [-pkey]() options.\n"
		"Both certificate and key must be in PEM format.\n"
		"The server currently only operates in either HTTPS or HTTP mode and cannot run both modes at the same time. You will need to use two httpout filters for this, one operating in HTTPS and one operating in HTTP.\n"
		"  \n"
		"# Multiple destinations on single server\n"
		"When running in server mode, multiple HTTP outputs with same URL/port may be used:\n"
		"- the first loaded HTTP output filter with same URL/port will be reused\n"
		"- all httpout options of subsequent httpout filters, except [-dst]() will be ignored, other options will be inherited as usual\n"
		"\n"
		"EX gpac -i dash.mpd dashin:forward=file:FID=D1 dashin:forward=segb:FID=D2 -o http://localhost:80/live.mpd:SID=D1:rdirs=dash -o http://localhost:80/live_rw.mpd:SID=D2:sigfrag\n"
		"This will:\n"
		"- load the HTTP server and forward (through `D1`) the dash session to this server using `live.mpd` as manifest name\n"
		"- reuse the HTTP server and regenerate the manifest (through `D2` and `sigfrag` option), using `live_rw.mpd` as manifest name\n"
		)
	.private_size = sizeof(GF_HTTPOutCtx),
	.max_extra_pids = -1,
	.args = HTTPOutArgs,
	.probe_url = httpout_probe_url,
	.initialize = httpout_initialize,
	.finalize = httpout_finalize,
	SETCAPS(HTTPOutCaps),
	.configure_pid = httpout_configure_pid,
	.process = httpout_process,
	.process_event = httpout_process_event,
	.use_alias = httpout_use_alias,
	.flags = GF_FS_REG_TEMP_INIT|GF_FS_REG_USE_SYNC_READ,
	.hint_class_type = GF_FS_CLASS_NETWORK_IO
};


const GF_FilterRegister *httpout_register(GF_FilterSession *session)
{
	if (gf_opts_get_bool("temp", "get_proto_schemes")) {
		gf_opts_set_key("temp_out_proto", HTTPOutRegister.name, "http,https");
	}
	return &HTTPOutRegister;
}

#else

typedef void GF_HTTPOutSession ;

const GF_FilterRegister *httpout_register(GF_FilterSession *session)
{
	return NULL;
}
#endif //GPAC_DISABLE_NETWORK




GF_EXPORT
GF_Err gf_filter_bind_httpout_callbacks(GF_Filter *filter, void *udta,
	s32 (*on_request)(void *udta, GF_HTTPOutSession *session, const char *method, const char *url, u32 auth_code, u32 nb_hdrs, const char **hdrs)
)
{
#ifndef GPAC_DISABLE_NETWORK
	if (!gf_filter_is_instance_of(filter, &HTTPOutRegister))
		return GF_BAD_PARAM;
	GF_HTTPOutCtx *ctx = (GF_HTTPOutCtx*) gf_filter_get_udta(filter);

	if (on_request) {
		ctx->on_request = on_request;
		ctx->rt_udta = udta;
	} else {
		ctx->on_request = NULL;
		ctx->rt_udta = udta;
	}
	return GF_OK;
#else
	return GF_NOT_SUPPORTED;
#endif
}

GF_EXPORT
GF_Err gf_httpout_send_request(GF_HTTPOutSession *sess, void *udta,
	u32 reply,
	char *body_or_file,
	u32 nb_headers,
	const char **headers,
	u32 (*throttle)(void *udta, u64 done, u64 total),
	s32 (*read)(void *udta, u8 *buffer, u32 buffer_size),
	u32 (*write)(void *udta, const u8 *buffer, u32 buffer_size),
	void (*close)(void *udta, GF_Err reason)
)
{
#ifndef GPAC_DISABLE_NETWORK
	if (!sess) return GF_BAD_PARAM;
	if (sess->async_pending!=1) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] send() called multiple times - state %u\n", sess->async_pending));
		return GF_BAD_PARAM;
	}
	sess->async_pending = 2;
	sess->next_process_clock = 0;

	if (sess->body_or_file) gf_free(sess->body_or_file);
	sess->body_or_file = body_or_file ? gf_strdup(body_or_file) : NULL;
	sess->reply = reply;
	sess->cbk_write = write;
	sess->cbk_close = close;
	sess->cbk_throttle = throttle;
	sess->upload_type = 0;
	sess->rt_udta = udta;
	if (reply && !sess->body_or_file && (sess->method_type==GF_HTTP_GET)) {
		if (!read && reply) {
			sess->reply = 500;
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Missing required callback function read for GET method\n"));
			return GF_BAD_PARAM;
		}
		sess->cbk_read = read;
	} else {
		sess->cbk_read = NULL;
	}
	if (nb_headers%2) {
		nb_headers--;
		GF_LOG(GF_LOG_WARNING, GF_LOG_HTTP, ("[HTTPOut] Not enough values in header list, truncating to %u\n", nb_headers));
	}
	sess->nb_bytes = 0;
	sess->bytes_in_req = 0;
	if (nb_headers) {
		if (!sess->headers) sess->headers = gf_list_new();
		u32 i;
		for (i=0; i<nb_headers; i+=2) {
			if (headers[i] && headers[i+1]) {
				gf_list_add(sess->headers, gf_strdup(headers[i]));
				gf_list_add(sess->headers, gf_strdup(headers[i+1]));
				if (!stricmp(headers[i], "Content-Length")) {
					sess->bytes_in_req = atoi(headers[i+1]);
				}
			}
		}
	}
	if (sess->reply && ((sess->method_type==GF_HTTP_PUT) || (sess->method_type==GF_HTTP_POST))) {
		if (!sess->cbk_write) {
			sess->reply = 500;
			GF_LOG(GF_LOG_ERROR, GF_LOG_HTTP, ("[HTTPOut] Missing required callback function write for PUT/POST method\n"));
			return GF_BAD_PARAM;
		} else {
			sess->upload_type = 1;
		}
	} else {
		sess->cbk_write=NULL;
	}
	return GF_OK;
#else
	return GF_NOT_SUPPORTED;
#endif
}
