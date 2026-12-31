/*
 *			GPAC - Multimedia Framework C SDK
 *
 *			Authors: Jean Le Feuvre
 *			Copyright (c) Telecom ParisTech 2018-2026
 *					All rights reserved
 *
 *  This file is part of GPAC / MPEG-DASH/HLS segmenter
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

#include <gpac/filters.h>
#include <gpac/constants.h>
#include <gpac/iso639.h>
#include <gpac/mpd.h>
#include <gpac/internal/media_dev.h>
#include <gpac/internal/scte35.h>
#include <gpac/internal/dash_segment_events.h>
#include <gpac/base_coding.h>
#include <gpac/network.h>
#include <gpac/crypt_tools.h>

#ifndef GPAC_DISABLE_DASHER

#define DEFAULT_PERIOD_ID	 "_gf_dash_def_period"

typedef struct
{
	GF_List *streams;

	//DASH Period XML element we will fill
	GF_MPD_Period *period;
} GF_DasherPeriod;

//bitstream switching modes
GF_OPT_ENUM (DasherBSSwitchingMode,
	DASHER_BS_SWITCH_DEF=0,
	DASHER_BS_SWITCH_OFF,
	DASHER_BS_SWITCH_ON,
	DASHER_BS_SWITCH_INBAND,
	DASHER_BS_SWITCH_INBAND_PPS,
	DASHER_BS_SWITCH_BOTH,
	DASHER_BS_SWITCH_FORCE,
	DASHER_BS_SWITCH_MULTI,
);

typedef enum
{
	DASHER_UTCREF_NONE=0,
	DASHER_UTCREF_NTP,
	DASHER_UTCREF_HTTP_HEAD,
	DASHER_UTCREF_ISO,
	DASHER_UTCREF_XSDATE,
	DASHER_UTCREF_INBAND,
} DasherUTCTimingType;

// NTP clock handling as a packet property
GF_OPT_ENUM (DasherNTPClockMode,
	DASHER_NTP_REM=0,
	DASHER_NTP_YES,
	DASHER_NTP_KEEP,
);

// Sample Access Point signalling (SAP 1 also being called 'sync' as it has been called in ISOBMFF)
GF_OPT_ENUM (DasherSAPStrictMode,
	DASHER_SAP_OFF=0,
	DASHER_SAP_SIG,
	DASHER_SAP_ON,
	DASHER_SAP_INTRA_ONLY,
);

// Values for the 'sbound' option
GF_OPT_ENUM (DasherTSSHandlingMode,
	DASHER_BOUNDS_OUT=0,
	DASHER_BOUNDS_CLOSEST,
	DASHER_BOUNDS_IN,
);

GF_OPT_ENUM (DasherMuxType,
	DASHER_MUX_ISOM=0,
	DASHER_MUX_TS,
	DASHER_MUX_MKV,
	DASHER_MUX_WEBM,
	DASHER_MUX_OGG,
	DASHER_MUX_RAW,
	DASHER_MUX_AUTO,
);

// MPEG-H 3D Audio flags
GF_OPT_ENUM (DasherAdaptSetGenMode,

	DASHER_MPHA_NO=0,
	DASHER_MPHA_COMP_ONLY,
	DASHER_MPHA_ALL,
);

// DASHer 'forward_mode' option values
enum
{
	DASHER_FWD_NO = 0,
	DASHER_FWD_SEGS,
	DASHER_FWD_ALL,
};

enum
{
	//unknown samples sync state at startup
	DASHER_SYNC_UNKNOWN=0,
	//all samples sync
	DASHER_SYNC_NONE,
	//some samples sync
	DASHER_SYNC_PRESENT,
};


GF_OPT_ENUM (DasherCMAFMode,
	DASHER_CMAF_NONE=0,
	DASHER_CMAF_CMFC,
	DASHER_CMAF_CMF2,
);

GF_OPT_ENUM (DasherDefaultKIDInjection,
	DASHER_DEFKID_OFF=0,
	DASHER_DEFKID_ON,
	DASHER_DEFKID_AUTO,
);

// Period switching
GF_OPT_ENUM (DasherPeriodSwitchMode,
	DASHER_PSWITCH_SINGLE=0,
	DASHER_PSWITCH_FORCE,
	DASHER_PSWITCH_STSD,
);

// Segment force sync
GF_OPT_ENUM (DasherWaitLastPktCtrl,
	DASHER_SEGSYNC_NO=0,
	DASHER_SEGSYNC_YES,
	DASHER_SEGSYNC_AUTO,
);

// Index mode as used from a GHI (GPAC HTTP Streaming index) demuxer
enum
{
	IDXMODE_NONE=0,
	IDXMODE_ALL,
	IDXMODE_MANIFEST,
	IDXMODE_CHILD,
	IDXMODE_INIT,
	IDXMODE_SEG,
};

// 'sflush' option (ex 'force_flush' option)
GF_OPT_ENUM (DasherSegFlushMode,
	SFLUSH_OFF=0,
	SFLUSH_SINGLE,
	SFLUSH_END,
);

enum
{
	AC4_OTHER_CONTENT = 0,
	AC4_IMMERSIVE_STEREO,
	AC4_IMMERSIVE_STEREO_ATMOS,
	AC4_CHANNEL_BASED_CONTENT,
	AC4_CHANNEL_BASED_IMMERSIVE_CONTENT,
	AC4_OBJECT_BASED_CONTENT,
	AC4_OBJECT_BASED_AJOC_CONTENT,
};

// SCTE-35 HLS signalling
GF_OPT_ENUM (Scte35ModeHLS,
    SCTE35_DATERANGE,
    SCTE35_HLS_OAT_CLS,
    SCTE35_SPLICEPOINT,
    SCTE35_CUE,
);

//these are not exported for now
//get destination name by index
char *gf_filter_pid_get_destination_ex(GF_FilterPid *pid, u32 dst_idx);
//skip segment_size events
void gf_filter_skip_seg_size_events(GF_Filter *f);
//prevent pid to link to multiple filters - only valid for this pid, not for remaining connections
void gf_filter_pid_force_single_link(GF_FilterPid *pid);
//prevent filter cloning in pid link
void gf_filter_pid_disable_clone(GF_FilterPid *pid);

typedef struct
{
	DasherBSSwitchingMode bs_switch;
	GF_DashProfile profile;
	u32 spd;
	DasherNTPClockMode ntp;
	GF_DASH_ContentLocationMode cp;
	s32 subs_sidx;
	s32 buf, timescale;
	Bool sfile, sseg, no_sar, mix_codecs, stl, tpl, align, sap, no_frag_def, sidx, split, hlsc, strict_cues, force_flush, last_seg_merge, keep_ts, base64;
	DasherAdaptSetGenMode mha_compat;
	DasherSegFlushMode sflush;
	DasherSAPStrictMode strict_sap;
	GF_DASHPSSHMode pssh;
	DasherCMAFMode cmaf;
	DasherDefaultKIDInjection dkid;
	GF_Fraction segdur;
	GF_Fraction hls_tdur; /* optional, fixed playlist target duration */
	GF_DashDynamicMode dmode;
	char *template;
	char *segext;
	char *initext;
	DasherMuxType muxtype;
	Bool rawsub;
	char *profX;
	char *query;
	Double asto;
	char *ast;
	char *state;
	char *cues;
	char *title, *source, *info, *cprt, *lang;
	char *chain, *chain_fbk;
	GF_PropStringList location, base;
	Bool check_dur, skip_seg, loop, reschedule, scope_deps, keep_src, tpl_force, keep_segs;
	Double refresh, tsb, subdur;
	u64 *_p_gentime, *_p_mpdtime;
	Bool cmpd, dual, segcts, sreg, ttml_agg, evte_agg;
	char *styp;
	Bool sigfrag, sigfo;
	DasherTSSHandlingMode sbound;
	DasherPeriodSwitchMode pswitch;
	Bool kpswitch;
	char *utcs;
	char *mname;
	char *hlsdrm;
	char *ckurl, *laurl, *certurl;
	GF_PropStringList hlsx;
	GF_DashHLSLowLatencyType llhls;
	Bool hlsiv;
	u32 td_limit, td_detect;
	//inherited from mp4mx
	GF_Fraction cdur;
	Bool ll_preload_hint, ll_rend_rep;
	Bool gencues, force_init, gxns;
	Bool ssai_align; /* opt-in common A/V segment schedule for SSAI */
	Double ll_part_hb;
	GF_DashAbsoluteURLMode hls_absu;
	DasherWaitLastPktCtrl seg_sync;
	Bool hls_ap;
	Scte35Mode scte35;
	//Scte35ModeHLS scte35_hls;

	//internal
	Bool in_error;

	//Manifest output pid
	GF_FilterPid *opid;

	GF_FilterPid *opid_alt;
	GF_Filter *alt_dst;
	Bool opid_alt_m3u8;

	GF_MPD *mpd;

	GF_DasherPeriod *current_period, *next_period;
	GF_List *pids;
	struct _dash_stream *ssai_ref;
	GF_List *ssai_cut_times; /* u64 timestamps on the 90 kHz source clock */
	Bool template_use_source;
	s32 period_idx;

	GF_List *tpl_records;
	Bool use_xlink, use_cenc, check_main_role, use_clearkey;

	//options for muxers, constrained by profile
	Bool no_fragments_defaults;

	Bool is_eos;
	u32 nb_seg_url_pending;
	u64 last_evt_check_time;
	Bool on_demand_done;
	Bool subdur_done;
	char *out_path;
	char *out_path_alt;

	GF_Err setup_failure;

	Double nb_secs_to_discard;
	Bool first_context_load, store_init_params;
	Bool do_m3u8, do_mpd;
	u32 do_index;
	Bool is_period_restore, is_empty_period;

	Bool store_seg_states;

	GF_List *postponed_pids;
	u32 last_dyn_period_id;
	u32 next_pid_id_in_period;
	Bool post_play_events;

	Bool force_period_switch;
	GF_Fraction64 period_switch_cts;
	Bool period_not_ready;
	Bool period_pck_sent;
	Bool check_connections;

	//-1 forces report update, otherwise this is a packet count
	s32 update_report;

	Bool purge_segments;

	u32 nb_playing;
	Bool use_mabr;

	Bool no_seg_dur;

	u32 utc_initialized;
#ifdef GPAC_USE_DOWNLOADER
	GF_DownloadSession *utc_sess;
#endif

	DasherUTCTimingType utc_timing_type;
	s32 utc_diff;

	Bool force_hls_ll_manifest;

	u32 forward_mode;

	u8 last_hls_signature[GF_SHA1_DIGEST_SIZE], last_mpd_signature[GF_SHA1_DIGEST_SIZE], last_hls2_signature[GF_SHA1_DIGEST_SIZE];

	GF_CryptInfo *cinfo;

	Bool use_cues;
	Bool dyn_rate;

	u64 min_segment_start_time, last_min_segment_start_time;

	u32 def_max_seg_dur;

	u32 index_max_seg_dur;
	u64 index_media_duration;
	GF_Fraction64 min_cts_period;
	//clock at which we started waiting for a packet on every stream to compute min_cts_period, 0 if not waiting
	u32 min_cts_wait_start;

	u32 from_index;
	u32 def_template;

	Bool move_to_static;
	Bool explicit_mode;
	GF_PropStringList inband_event; //{GF_MPD_Inband_Event}

	Bool has_pid_removed;
	u32 next_discontinuity_id;

	Bool has_pending_discontinuity;

} GF_DasherCtx;

typedef struct _dash_stream
{
	GF_FilterPid *ipid, *opid;

	//stream properties
	u32 codec_id, timescale, stream_type, dsi_crc, dsi_enh_crc, id, dep_id, src_id;
	GF_Fraction sar, fps;
	u32 width, height;
	u32 sr, nb_ch;
	char *lang;
	Bool interlaced, rawmux;
	const GF_PropertyValue *p_role;
	const GF_PropertyValue *p_period_desc;
	const GF_PropertyValue *p_as_desc;
	const GF_PropertyValue *p_as_any_desc;
	const GF_PropertyValue *p_rep_desc;
	const GF_PropertyValue *p_base_url;
	char *template;
	char *xlink;
	char *hls_vp_name;
	u32 nb_surround, nb_lfe, atmos_complexity_type;
	u64 ch_layout;
	u32 ch_mask;
	u8 ac4_content_type;
	u8 ac4_content_classifier;
	GF_PropVec4i srd;
	u32 color_primaries, color_transfer_characteristics, color_matrix, color_transfer_characteristics_alt;
	Bool sscale;
	Bool skip_sap;
	char *init_base_64;

	//TODO: get the values for all below
	u32 view_id;
	//end of TODO


	u32 bitrate;
	GF_DasherPeriod *period;
	GF_MPD_Period *last_period;

	GF_Fraction dash_dur;

	char *period_id;
	char *period_continuity_id;
	GF_Fraction64 period_start;
	GF_Fraction64 period_dur;
	//0: not done, 1: eos/abort, 2: subdur exceeded
	u32 done;
	Bool seg_done;
	u32 ts_disc_idx;

	u32 nb_comp, nb_comp_done;

	Bool is_av;

	u32 nb_rep, nb_rep_done;
	Double set_seg_duration;

	//repID for this stream, generated if not found
	char *rep_id;
	//AS ID for this stream, may be 0
	u32 as_id;
	u32 sync_as_id;
	struct _dash_stream *muxed_base;
	GF_List *complementary_streams;
	GF_List *comp_pids;

	//the one and only representation element
	GF_MPD_Representation *rep;
	//the parent adaptation set
	GF_MPD_AdaptationSet *set;
	Bool owns_set;
	//set to 1 if full inband params, 2 if pps/aps only, 3 if both inband and outband, 0 otherwise
	u32 inband_params;
	GF_List *multi_pids;
	GF_List *multi_tracks;
	//in case we share the same init segment, we MUST use the same timescale
	u32 force_timescale;


	u32 startNumber, seg_number;
	Bool rep_init;
	Bool forced_period_switch;
	u64 first_cts;
	u64 first_dts;
	s64 pts_minus_cts, prev_pts_minus_cts;
	Bool is_encrypted;
	//only used for SegmentTimeline
	u64 presentation_time_offset;

	//target MPD timescale
	u32 mpd_timescale;
	//segment start time in target MPD timescale
	u64 seg_start_time;
	Bool split_set_names;
	Bool skip_tpl_reuse;
	u64 max_period_dur, current_max_period_dur;

	GF_Filter *dst_filter;

	char *src_url;

	char *init_seg, *seg_template, *idx_template;
	u32 nb_sap_3, nb_sap_4;
	//ID of output pid (renumbered), used for content component and making sure output muxers use the same IDs
	u32 pid_id;
	//dependency ID of output pid (renumbered)
	u32 dep_pid_id;
	u32 nb_samples_in_source;
	u32 sync_points_type;
	//seg urls not yet handled (waiting for size/index callbacks)
	GF_List *pending_segment_urls;
	//segment states not yet handled (waiting for size/index/etc callbacks), used for M3U8 and state mode
	GF_List *pending_segment_states;
	//next segment start time in this stream timescale (NOT MPD timescale)
	u64 next_seg_start;
	//adjusted next segment start time in this stream timescale (NOT MPD timescale)
	//the value is the same as next_seg_start until the end of segment is found (SAP)
	//in which case it is adjusted to the SAP time
	u64 adjusted_next_seg_start;

	//force representation time end in this stream timescale (NOT MPD timescale)
	u64 force_rep_end;

	Bool segment_started;
	u64 first_cts_in_seg;
	u64 first_cts_in_next_seg;
	u64 min_cts_in_seg_plus_one;
	//used for last segment computation of segmentTimeline
	u64 est_first_cts_in_next_seg;
	u64 last_cts, last_dts;
	u64 cumulated_dur;
	Double cumulated_subdur;
	Bool subdur_done;
	u64 subdur_forced_use_period_dur;
	u64 nb_pck;
	u64 est_next_dts;
	u64 seek_to_pck;
	u64 ts_offset;
	u32 nb_repeat;
	//set when reloading context with keep_ts, triggers a strict timeline continuity check on the first packet
	Bool ts_check_reload;

	Bool splitable;
	u32 loop_state;
	u32 split_dur_next;

	u32 moof_sn_inc, moof_sn;
	GF_Fraction64 clamped_dur;

	u32 nb_segments_purged;
	Double dur_purged;
	Bool tile_base;
	Bool tile_dep_id_merged;
	struct _dash_stream *merged_tile_dep;

	u32 cues_timescale;
	u32 nb_cues;
	GF_DASHCueInfo *cues;
	Bool cues_use_edits;
	s32 cues_ts_offset;
	Bool inband_cues;

	/* SCTE-35 splice cuts (90 kHz): pending ordered cuts and per-stream
	 * event identities retained so duplicate delivery cannot re-arm a cut. */
	GF_List *scte35_pending_cuts;
	GF_List *scte35_seen_events;
	u64 scte35_completed_cut; /* highest physically serviced SCTE cut (90 kHz) */
	u32 ssai_cut_index; /* next reference cut to apply */

	Bool clamp_done;
	u32 dcd_not_ready;

	Bool reschedule;

	GF_Fraction64 duration;
	GF_List *packet_queue;
	u32 nb_sap_in_queue;
	DasherTSSHandlingMode sbound;

	u32 request_period_switch;

	//gm_ for gen manifest
	Double gm_duration_total, gm_duration_min, gm_duration_max;
	u32 gm_nb_segments;

	Bool no_seg_dur;
	//for route
	u64 hls_ref_id;
	GF_DASH_SegmentContext *current_seg_state;

	Bool transcode_detected;

	//HLS full seg encryption
	GF_CryptInfo *cinfo;
	GF_TrackCryptInfo *tci;
	u64 iv_low, iv_high;
	u32 key_idx;
	u32 nb_crypt_seg;

	Bool dyn_bitrate;
	u64 rate_first_dts_plus_one, rate_last_dts;
	u64 rate_media_size;

	u64 period_continuity_next_cts;

	u64 last_min_segment_start_time;
	Bool stl;
	//start of the period (PTO), in MPD timescale
	u64 period_pto;
	//presentation time at which the stream ends, streams muxed with it included: so far, and at the end of the last segment
	GF_Fraction64 current_end_pts, end_pts;

	Bool set_period_switch;
	u32 all_stsd_crc;
	u32 cenc_key_info_crc;
	Bool cenc_key_info_init;

	u64 frag_start_offset, frag_first_ftdt;
	u32 tpl_use_time;
	Bool last_stl_is_ll;

	u32 discontinuity_id;
	Bool is_discontinuity;
} GF_DashStream;

static void dasher_flush_segment(GF_DasherCtx *ctx, GF_DashStream *ds, Bool is_last_in_period);
static void dasher_update_rep(GF_DasherCtx *ctx, GF_DashStream *ds);
static void dasher_reset_stream(GF_Filter *filter, GF_DashStream *ds, Bool is_destroy);
static void dasher_scte35_clear_schedule(GF_DashStream *ds);
static void dasher_update_period_duration(GF_DasherCtx *ctx, Bool is_period_switch);
static u64 *dasher_find_pto(GF_MPD_Representation *rep, GF_MPD_AdaptationSet *set);
static s64 dasher_get_period_shift(GF_DashStream *ds);
static GFINLINE u64 dasher_get_period_end(GF_DashStream *ds);
static GFINLINE void dasher_update_end_pts(GF_DashStream *base_ds, u64 end_pts, u32 timescale);
static GFINLINE u64 dasher_get_time_origin(GF_DashStream *ds, u64 first_pts);
static GF_Err dasher_setup_period(GF_Filter *filter, GF_DasherCtx *ctx, GF_DashStream *for_ds);
static GF_Err dasher_setup_profile(GF_DasherCtx *ctx);
static void dasher_inject_eods(GF_DasherCtx *ctx, GF_DashStream *ds, Bool forced);

static GF_DasherPeriod *dasher_new_period()
{
	GF_DasherPeriod *period;
	GF_SAFEALLOC(period, GF_DasherPeriod);
	if (period)
		period->streams = gf_list_new();
	return period;
}

#ifndef GPAC_DISABLE_AV_PARSERS
static GF_Err dasher_get_audio_info_with_m4a_sbr_ps(GF_DashStream *ds, const GF_PropertyValue *dsi, u32 *SampleRate, u32 *Channels)
{
	GF_M4ADecSpecInfo a_cfg;
	GF_Err e;
	if (SampleRate) *SampleRate = ds->sr;
	if (Channels) *Channels = ds->nb_ch;

	if (!dsi) {
		if (!ds->dcd_not_ready) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] missing AAC config\n"));
		}
		return GF_OK;
	}
	e = gf_m4a_get_config(dsi->value.data.ptr, dsi->value.data.size, &a_cfg);
	if (e) {
		GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] corrupted AAC Config, %s\n", gf_error_to_string(e)));
		return GF_NOT_SUPPORTED;
	}
	if (SampleRate && a_cfg.has_sbr) {
		*SampleRate = a_cfg.sbr_sr;
	}
	if (Channels) *Channels = a_cfg.nb_chan;
	return e;
}
#endif


static void dasher_ensure_outpath(GF_DasherCtx *ctx)
{
	if (!ctx->out_path) {
		ctx->out_path = gf_filter_pid_get_destination(ctx->opid);
		if (!ctx->out_path) {
			//special case when connecting to filters without a dst set (eg custom filters), get output name from mname
			GF_Filter *adst = gf_filter_pid_enum_destinations(ctx->opid, 0);
			if (adst && ctx->mname) ctx->out_path = gf_strdup(ctx->mname);
			return;
		}

		// output manifest name for ATSC3
		if (ctx->mname) {
			char *sep = strstr(ctx->out_path, "://");
			if (sep) {
				char *opath = gf_url_concatenate(ctx->out_path, ctx->mname);
				if (opath) {
					gf_free(ctx->out_path);
					ctx->out_path = opath;
				}
			}
		}
	}
	//for routeout
	if (ctx->opid)
		gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_URL, &PROP_STRING(ctx->out_path) );
	if (ctx->opid_alt)
		gf_filter_pid_set_property(ctx->opid_alt, GF_PROP_PID_URL, &PROP_STRING(ctx->out_path_alt) );
}


static GF_Err dasher_hls_setup_crypto(GF_DasherCtx *ctx, GF_DashStream *ds)
{
#ifndef GPAC_DISABLE_CRYPTO
	GF_Err e;
	u32 pid_id=1;
	u32 i, count;
	const GF_PropertyValue *p;
	GF_CryptInfo *cinfo = NULL;
	const char *drm = ctx->hlsdrm;
	if (!ctx->do_m3u8) return GF_OK;
	if (ds->is_encrypted) return GF_OK;
	p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_CRYPT_INFO);
	if (p)
		drm = p->value.string;
	else
		cinfo = ctx->cinfo;
	if (!drm && !cinfo) return GF_OK;

	if (ctx->sfile) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Cannot use HLS segment encryption with single file output\n"));
		return GF_BAD_PARAM;
	}

	if (!cinfo) {
		cinfo = gf_crypt_info_load(drm, &e);
		if (!cinfo) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Cannot load HLS DRM file %s\n", drm ));
			return e;
		}
		if (p) {
			if (ds->cinfo) gf_crypt_info_del(ds->cinfo);
			ds->cinfo = cinfo;
		} else {
			ctx->cinfo = cinfo;
		}
	}
	ds->tci = NULL;
	p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_ID);
	if (p) pid_id = p->value.uint;
	count = gf_list_count(cinfo->tcis);
	for (i=0; i<count; i++) {
		GF_TrackCryptInfo *tci = gf_list_get(cinfo->tcis, i);
		if (tci->trackID && (tci->trackID != pid_id)) continue;

		ds->tci = tci;
		break;
	}
	if (!ds->tci) return GF_OK;

	ds->key_idx = 0;
	ds->iv_low = ds->iv_high = 0;
	for (i=0; i<8; i++) {
		ds->iv_high |= ds->tci->keys[ds->key_idx].IV[i];
		ds->iv_low |= ds->tci->keys[ds->key_idx].IV[i + 8];
		if (i<7) {
			ds->iv_high <<= 8;
			ds->iv_low <<= 8;
		}
	}
	return GF_OK;
#else
	return GF_NOT_SUPPORTED;
#endif
}

static u32 dasher_get_dep_bitrate(GF_DasherCtx *ctx, GF_DashStream *ds)
{
	u32 bitrate = ds->bitrate;
	if (ds->dep_id) {
		u32 i, count = gf_list_count(ctx->current_period->streams);
		for (i=0; i<count; i++) {
			GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, i);
			if (a_ds == ds) continue;

			if (gf_list_find(a_ds->complementary_streams, ds)>=0) {
				bitrate += dasher_get_dep_bitrate(ctx, a_ds);
			}
		}
	}
	return bitrate;
}

static void dasher_update_bitrate(GF_DasherCtx *ctx, GF_DashStream *ds)
{
	u64 rate;
	u32 scaler;
	if (!ds->dyn_bitrate || ds->bitrate) {
		return;
	}

	if (!ds->rate_first_dts_plus_one) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't compute bitrate of PID %s in time for manifest generation, please specify #Bitrate property\n", gf_filter_pid_get_name(ds->ipid)));
		return;
	}

	rate = ds->rate_media_size;
	rate *= 8;
	if (ds->rate_last_dts > ds->rate_first_dts_plus_one - 1) {
		rate *= ds->timescale;
		rate /= (ds->rate_last_dts - ds->rate_first_dts_plus_one + 1);
	} else {
		rate *= ds->dash_dur.den;
		rate /= ds->dash_dur.num;
	}
	//express rates in 100kbps or 10kbps, and if ds is done, trust the average, otherwise add 10%
	scaler = (rate > 1000000) ? 100000 : 10000;
	if (rate > 10*scaler) {
		rate /= scaler;
		if (!ds->done) scaler = 11 * scaler / 10;
		rate *= scaler;
	}

	ds->bitrate = (u32) rate;

	if (ds->rep) {
		ds->rep->bandwidth = ds->bitrate;

		if (ds->dep_id) {
			ds->rep->bandwidth = dasher_get_dep_bitrate(ctx, ds);
		} else if (ds->nb_comp && !ds->muxed_base) {
			u32 i, count = gf_list_count(ctx->current_period->streams);
			for (i=0; i<count; i++) {
				GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, i);
				if (ds == a_ds) continue;
				if (a_ds->muxed_base != ds) continue;
				if (a_ds->dyn_bitrate) {
					dasher_update_bitrate(ctx, a_ds);
				}
				ds->rep->bandwidth += a_ds->bitrate;
			}
		}
	}

	//keep refreshing our rate estimation
	if (!ds->done && (ds->dyn_bitrate==1))
		ds->bitrate = 0;
}


static GF_Err dasher_stream_period_changed(GF_Filter *filter, GF_DasherCtx *ctx, GF_DashStream *ds, Bool is_new_period_request)
{
	GF_Err e = GF_OK;
	//period switching, check the stream is still scheduled - if so and not done, flush it, update period duration
	s32 res = gf_list_find(ctx->current_period->streams, ds);
	//force end of segment if stream is not yet done and in current period
	if ((res>=0) && !ds->done && !ds->seg_done) {
		GF_DashStream *base_ds = ds->muxed_base ? ds->muxed_base : ds;
		if (is_new_period_request) {
			GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] New period requested for PID %s\n", gf_filter_pid_get_name(ds->ipid) ));
		} else {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] PID %s config changed during active period, forcing period switch\n", gf_filter_pid_get_name(ds->ipid) ));
		}
		ds->seg_done = GF_TRUE;
		//for HLS remember we have a discontinuity, this will be used to mark next packet as discontinuity start
		ds->is_discontinuity = GF_TRUE;
		if(base_ds->nb_comp_done >= base_ds->nb_comp) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Invalid new period: %u components processed (max %u expected)\n", base_ds->nb_comp_done, base_ds->nb_comp));
			e = GF_BAD_PARAM;
			goto exit;
		}
		base_ds->nb_comp_done++;
		ds->first_cts_in_next_seg = ds->est_first_cts_in_next_seg;

		dasher_inject_eods(ctx, ds, GF_FALSE);
		if (base_ds->nb_comp_done == base_ds->nb_comp) {
			dasher_flush_segment(ctx, base_ds, GF_TRUE);
		}

		ctx->force_period_switch = GF_TRUE;
		if (!ctx->period_switch_cts.den
			|| gf_timestamp_less(ds->period_continuity_next_cts, ds->timescale, ctx->period_switch_cts.num, ctx->period_switch_cts.den)
		) {
			ctx->period_switch_cts.num = ds->period_continuity_next_cts;
			ctx->period_switch_cts.den = ds->timescale;
		}
		dasher_update_period_duration(ctx, GF_TRUE);
	}
	//remove stream from period
	if (res>=0) {
		//force an EOS on this stream for ondemand / side index generation flush
		if (ds->opid)
			gf_filter_pid_set_eos(ds->opid);
		ds->rep_init = GF_FALSE;
		//indicate this input is moved to next period. If a scheduled input is muxed with this one in the current period
		//it will abort its current segment
		ds->forced_period_switch = GF_TRUE;
		ds->presentation_time_offset = 0;
		gf_list_rem(ctx->current_period->streams, res);
	} else {
		//stream is not in current period, and this is not an explicit new period request
		//if the period was not ready (not yet setup), add to current streams
		//this is needed for cases such as HEVC tiling where secondary pids are added after the main pid is configured
		//see issue 1849
		if (!is_new_period_request && ctx->period_not_ready && !ds->rep) {
			gf_list_add(ctx->current_period->streams, ds);
			ds->period = ctx->current_period;
			ds->request_period_switch = 0;
			e = GF_OK;
			goto exit;
		}
	}
	ds->request_period_switch = 0;

	//this is tricky, when reassigning period IDs in the middle of a stream, we may have cases where some streams
	//are ready several packets before other streams due to processing delay, which results in period switch signal not
	//happening at the same time
	if (is_new_period_request && !ds->rep && ctx->current_period->period && gf_list_count(ctx->current_period->streams)) {
		Bool inject_in_period = GF_FALSE;
		if (ds->period_id && ctx->current_period->period->ID && !strcmp(ds->period_id, ctx->current_period->period->ID))
			inject_in_period = GF_TRUE;
		else if ((ctx->period_idx>0) && (ds->period_start.num<0) && ((s32) -ds->period_start.num == ctx->period_idx))
			inject_in_period = GF_TRUE;
		else if (ds->period_start.num * 1000 == ctx->current_period->period->start * ds->period_start.den)
			inject_in_period = GF_TRUE;

		if (inject_in_period) {
			gf_list_add(ctx->current_period->streams, ds);
			ds->period = ctx->current_period;
			e = dasher_setup_period(filter, ctx, ds);
			//force a MPD publish asap
			if (ctx->dmode != GF_DASH_STATIC)
				ctx->mpd->publishTime = 0;
			goto exit;
		}
	}
	gf_list_add(ctx->next_period->streams, ds);
	ds->period = ctx->next_period;

exit:
	ds->stl = ctx->stl;
	if (ctx->sigfrag) {
		const GF_PropertyValue *p = gf_filter_pid_get_property_str(ds->ipid, "source_template");
		if (p) {
			p = gf_filter_pid_get_property_str(ds->ipid, "stl_timescale");
			if (p && p->value.uint) {
				ds->stl = GF_TRUE;
				ds->mpd_timescale = p->value.uint;
			} else if (ctx->stl) {
				ds->mpd_timescale = ds->timescale;
			}
		}
	}
	return e;
}

static void dasher_get_dash_dur(GF_DasherCtx *ctx, GF_DashStream *ds)
{
	ds->dash_dur = ctx->segdur;
	const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_DASH_DUR);
	if (p) {
		ds->dash_dur = p->value.frac;
		ds->no_seg_dur = GF_FALSE;
		if (!ds->dash_dur.num || !ds->dash_dur.den) {
			ds->dash_dur.num = 1;
			ds->dash_dur.den = 1;
		}
	}
	//this avoids very weird cases where (u64) (dash_dur*timescale) is 0. we limit the max segment duration to 1M sec, a bit more than 11.5 days
	if ((u64) ds->dash_dur.num > (u64)ds->dash_dur.den * 1000000) {
		ds->dash_dur.num = 1000000;
		ds->dash_dur.den = 1;
	}
}

static void dasher_send_transport_hints(GF_DasherCtx *ctx, GF_DashStream *ds)
{
	//send transport hints even if segment timeline is used
	if (!ctx->sfile && !ctx->use_cues) {
		GF_FilterEvent evt;
		GF_FEVT_INIT(evt, GF_FEVT_TRANSPORT_HINTS, ds->ipid)
		if (!ds->dash_dur.num)
			dasher_get_dash_dur(ctx, ds);

		switch (ctx->from_index) {
		case IDXMODE_NONE:
			evt.transport_hints.seg_duration = ds->dash_dur;
			break;
		case IDXMODE_SEG:
		case IDXMODE_CHILD:
			break;
		case IDXMODE_ALL:
		case IDXMODE_INIT:
		case IDXMODE_MANIFEST:
			evt.transport_hints.gen_dsi_only = GF_TRUE;
			break;
		}
		evt.transport_hints.wait_seg_boundary = ctx->segcts;

		gf_filter_pid_send_event(ds->ipid, &evt);
	}
}

static Bool dasher_template_use_source_url(const char *template)
{
	if (!template) return GF_FALSE;
	if (strstr(template, "$File$") != NULL) return GF_TRUE;
	else if (strstr(template, "$FSRC$") != NULL) return GF_TRUE;
	else if (strstr(template, "$SourcePath$") != NULL) return GF_TRUE;
	else if (strstr(template, "$FURL$") != NULL) return GF_TRUE;
	else if (strstr(template, "$URL$") != NULL) return GF_TRUE;
	return GF_FALSE;
}

static Bool dasher_merge_prop(void *cbk, u32 prop_4cc, const char *prop_name, const GF_PropertyValue *src_prop)
{
	GF_DasherCtx *ctx = (GF_DasherCtx *) cbk;

	switch (prop_4cc) {
	case GF_PROP_PID_FILE_EXT:
	case GF_PROP_PID_MIME:
	case GF_PROP_PID_DASH_SEGMENTS:
	case GF_PROP_PID_HLS_REF:
	case GF_PROP_PID_REP_ID:
	case GF_PROP_PID_DASH_DUR:
	case GF_PROP_PID_PERIOD_ID:
	case GF_PROP_PID_AS_ID:
	case GF_PROP_PID_ID:
	case GF_PROP_PID_DEPENDENCY_ID:
	case GF_PROP_PID_DASH_SPARSE:
	case GF_PROP_PID_MUX_SRC:
	case GF_PROP_PID_DASH_MODE:
	case GF_PROP_PID_FORCE_SEG_SYNC:
	case GF_PROP_PID_NO_INIT:
	case GF_PROP_PID_PREMUX_STREAM_TYPE:
	case GF_PROP_PID_TEMPLATE:
	case GF_PROP_PID_BITRATE:
	case GF_PROP_PID_INIT_NAME:
	case GF_PROP_PID_CODEC:
	case GF_PROP_PID_DASH_MULTI_PID:
	case GF_PROP_PID_DASH_MULTI_PID_IDX:
	case GF_PROP_PID_DASH_MULTI_TRACK:
	case GF_PROP_PID_LLHAS_MODE:
	case GF_PROP_PID_TIMESHIFT_SEGS:
	case GF_PROP_PID_TIMESCALE:
	case GF_PROP_PID_DASH_CUE:
		return GF_FALSE;
	case GF_PROP_PID_CENC_PSSH:
		if (ctx->pssh == GF_DASH_PSSH_MPD) return GF_FALSE;
		return GF_TRUE;
	}
	return GF_TRUE;
}

static GF_Err dasher_configure_pid(GF_Filter *filter, GF_FilterPid *pid, Bool is_remove)
{
	Bool period_switch = GF_FALSE;
	Bool is_reconfigure = GF_FALSE;
	const GF_PropertyValue *p, *dsi=NULL;
	u32 dc_crc, dc_enh_crc;
	GF_Err e;
	GF_DashStream *ds=NULL;
	Bool old_period_switch;
	u32 prev_stream_type;
	Bool new_period_request = GF_FALSE;
	const char *cue_file=NULL;
	s64 old_clamp_dur = 0;
	GF_DasherCtx *ctx = gf_filter_get_udta(filter);

	if (is_remove) {
		ds = gf_filter_pid_get_udta(pid);
		if (ds) {
			if (ds->dyn_bitrate) dasher_update_bitrate(ctx, ds);
			gf_list_del_item(ctx->pids, ds);
			gf_list_del_item(ctx->current_period->streams, ds);

			// ds can be pointed to in other dash streams in the muxed_base member
			u32 stream_nb = gf_list_count(ctx->current_period->streams);
			for (u32 i=0; i<stream_nb; i++) {
				GF_DashStream *ds2 = gf_list_get(ctx->current_period->streams, i);
				if (ds && ds2 && ds2->muxed_base == ds) {
					ds2->muxed_base = NULL;
				}
				//we also may need to swap the set ds
				if (ds2 && ds2->set && ds2->set->udta==ds)
					ds2->set->udta = ds2;
			}

			if (ctx->next_period)
				gf_list_del_item(ctx->next_period->streams, ds);
			dasher_reset_stream(filter, ds, GF_TRUE);
			gf_free(ds);
			ctx->has_pid_removed = GF_TRUE;
		}
		return GF_OK;
	}
	ctx->check_connections = GF_TRUE;
	if (!ctx->opid && !ctx->gencues) {
		u32 i, nb_opids = ctx->dual ? 2 : 1;
		for (i=0; i < nb_opids; i++) {
			char *segext=NULL;
			char *force_ext=NULL;
			GF_FilterPid *opid=NULL;
			if (i==0) {
				ctx->opid = gf_filter_pid_new(filter);
				gf_filter_pid_set_name(ctx->opid, "MANIFEST");
				opid = ctx->opid;
			} else if (!ctx->alt_dst && (ctx->out_path || ctx->mname)) {
				char szSRC[100];
				GF_FileIO *gfio = NULL;
				char *mpath = ctx->out_path ? ctx->out_path : ctx->mname;
				if (!strncmp(mpath, "gfio://", 7)) {
					gfio = gf_fileio_from_url(mpath);
					if (!gfio) return GF_BAD_PARAM;
					//only use basename as we will create the new resource through factory
					mpath = (char *) gf_file_basename(gf_fileio_resource_url(gfio));
					if (!mpath) return GF_OUT_OF_MEM;
				}

				char *out_path = gf_strdup(mpath);
				if (!out_path) return GF_OUT_OF_MEM;
				char *sep = gf_file_ext_start(out_path);
				if (sep) sep[0] = 0;
				if (ctx->do_m3u8) {
					gf_dynstrcat(&out_path, ".mpd", NULL);
					force_ext = "mpd";
				} else {
					ctx->opid_alt_m3u8 = GF_TRUE;
					ctx->do_m3u8 = GF_TRUE;
					gf_dynstrcat(&out_path, ".m3u8", NULL);
					force_ext = "m3u8";
				}
				if (gfio) {
					const char *rel = gf_fileio_factory(gfio, out_path);
					gf_free(out_path);
					out_path = gf_strdup(rel);
					if (!out_path) return GF_OUT_OF_MEM;
				}

				ctx->alt_dst = gf_filter_connect_destination(filter, out_path, &e);
				if (e) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't create secondary manifest output %s: %s\n", out_path, gf_error_to_string(e) ));
					gf_free(out_path);
					break;
				}
				if (ctx->out_path_alt) gf_free(ctx->out_path_alt);
				ctx->out_path_alt = out_path;

				//reset any sourceID given in the dst_arg and assign sourceID to be the dasher filter
				gf_filter_reset_source(ctx->alt_dst);
				snprintf(szSRC, 100, "MuxSrc%cdasher_%p", gf_filter_get_sep(filter, GF_FS_SEP_NAME), ctx->alt_dst);
				gf_filter_set_source(ctx->alt_dst, filter, szSRC);

				ctx->opid_alt = gf_filter_pid_new(filter);
				gf_filter_pid_set_name(ctx->opid_alt, "MANIFEST_ALT");

				snprintf(szSRC, 100, "dasher_%p", ctx->alt_dst);
				gf_filter_pid_set_property(ctx->opid_alt, GF_PROP_PID_MUX_SRC, &PROP_STRING(szSRC) );
				//we also need to set the property on main output just to avoid the connection
				snprintf(szSRC, 100, "dasher_%p", ctx);
				gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_MUX_SRC, &PROP_STRING(szSRC) );
				opid = ctx->opid_alt;
			} else {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Cannot guess output file name when explicitly loaded, disabling dual output mode."
					"\n\tUse --mname=URL to specify output location for alternate manifest\n"));
			}
			if (!opid)
				continue;

			//copy properties at init or reconfig
			gf_filter_pid_copy_properties(opid, pid);
			gf_filter_pid_set_property(opid, GF_PROP_PID_DECODER_CONFIG, NULL);
			gf_filter_pid_set_property(opid, GF_PROP_PID_DECODER_CONFIG_ENHANCEMENT, NULL);
			gf_filter_pid_set_property(opid, GF_PROP_PID_CODECID, NULL);
			gf_filter_pid_set_property(opid, GF_PROP_PID_UNFRAMED, NULL);
			gf_filter_pid_set_property(opid, GF_PROP_PID_STREAM_TYPE, &PROP_UINT(GF_STREAM_FILE) );
			//for routeout
			gf_filter_pid_set_property(opid, GF_PROP_PID_PREMUX_STREAM_TYPE, &PROP_UINT(GF_STREAM_FILE) );

			dasher_ensure_outpath(ctx);

			p = gf_filter_pid_caps_query(pid, GF_PROP_PID_FILE_EXT);
			if (p) {
				gf_filter_pid_set_property(opid, GF_PROP_PID_FILE_EXT, p );
				segext = p->value.string;
			} else {
				segext = NULL;
				if (ctx->out_path) {
					segext = gf_file_ext_start(ctx->out_path);
				} else if (ctx->mname) {
					segext = gf_file_ext_start(ctx->mname);
				}
				if (!segext) {
					if (!ctx->dual && ctx->do_m3u8) segext = "m3u8" ;
					else segext = i ? "m3u8" : "mpd";
				} else {
					segext++;
				}
				if (force_ext)
					segext = force_ext;
				gf_filter_pid_set_property(opid, GF_PROP_PID_FILE_EXT, &PROP_STRING(segext) );

				if (ctx->explicit_mode) {
					//prevent the second pid from linking to another output in case of a graph such as
					// dasher:dual -o live.mpd
					//the explicit dasher will link mpd to mpd and will try to clone fout(live.mpd) for the manifest pid
					//since the default ext is * and cloning is enabled by default in implicit linking
					if (i)
						gf_filter_pid_disable_clone(opid);

					//override URL/path when loaded dynamically in case output filter(s) do not set a manifest name
					char *path = (opid==ctx->opid_alt) ? ctx->out_path_alt : ctx->out_path;
					gf_filter_pid_set_property(opid, GF_PROP_PID_URL, path ? &PROP_STRING(path) : NULL );
					gf_filter_pid_set_property(opid, GF_PROP_PID_FILEPATH, path ? &PROP_STRING(path) : NULL );
				}

				if (!strcmp(segext, "m3u8")) {
					gf_filter_pid_set_property(opid, GF_PROP_PID_MIME, &PROP_STRING("video/mpegurl"));
				} else if (!strcmp(segext, "ghi")) {
					gf_filter_pid_set_property(opid, GF_PROP_PID_MIME, &PROP_STRING("application/x-gpac-ghi"));
				} else if (!strcmp(segext, "ghix")) {
					gf_filter_pid_set_property(opid, GF_PROP_PID_MIME, &PROP_STRING("application/x-gpac-ghix"));
				} else {
					gf_filter_pid_set_property(opid, GF_PROP_PID_MIME, &PROP_STRING("application/dash+xml"));
				}
			}

			u32 manifest_type = 0;
			if (!strcmp(segext, "m3u8")) {
				ctx->do_m3u8 = GF_TRUE;
				gf_filter_pid_set_name(opid, "manifest_m3u8" );
				manifest_type = 2;
			} else if (!strcmp(segext, "ghix") || !strcmp(segext, "ghi")) {
				ctx->do_index = !strcmp(segext, "ghix") ? 2 : 1;
				//we allow sigfrag in this mode, we'll just need to estimate segment duration
				ctx->align = ctx->sap = GF_TRUE;
				ctx->sseg = ctx->sfile = ctx->tpl = GF_FALSE;
				if (ctx->state) {
					gf_free(ctx->state);
					ctx->state = NULL;
					GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Index generation mode, disabling state\n" ));
				}
				if (!ctx->template)
					ctx->template = gf_strdup("$RepresentationID$-$Number$$Init=init$");

				gf_filter_pid_set_name(opid, "dash_index" );
				manifest_type = 3;
			} else {
				ctx->do_mpd = GF_TRUE;
				gf_filter_pid_set_name(opid, "manifest_mpd" );
				manifest_type = 1;
			}
			if (ctx->dmode>=GF_DASH_DYNAMIC)
				manifest_type |= (1<<8);

			gf_filter_pid_set_property(opid, GF_PROP_PID_IS_MANIFEST, &PROP_UINT(manifest_type));
		}

		ctx->store_seg_states = GF_FALSE;
		//in m3u8 mode, always store all seg states. In MPD only if state, not ondemand
		if (((ctx->state || ctx->purge_segments) && !ctx->sseg) || ctx->do_m3u8) ctx->store_seg_states = GF_TRUE;
	}

	ds = gf_filter_pid_get_udta(pid);
	if (!ds) {
		GF_SAFEALLOC(ds, GF_DashStream);
		if (!ds) return GF_OUT_OF_MEM;
		ds->ipid = pid;
		gf_list_add(ctx->pids, ds);
		ds->complementary_streams = gf_list_new();
		period_switch = GF_TRUE;
		gf_filter_pid_set_udta(pid, ds);
		ds->sbound = ctx->sbound;
		ds->startNumber = 1;
		ds->discontinuity_id = ++ctx->next_discontinuity_id;
		if (ctx->sbound!=DASHER_BOUNDS_OUT)
			ds->packet_queue = gf_list_new();

		/*initial connection and we already have sent play event, send a PLAY on this new PID
		TODO: we need to send STOP/PLAY depending on period
		*/
		if (ctx->nb_playing) {
			GF_FilterEvent evt;

			dasher_send_transport_hints(ctx, ds);

			GF_FEVT_INIT(evt, GF_FEVT_PLAY, ds->ipid);
			evt.play.speed = 1.0;
			gf_filter_pid_send_event(ds->ipid, &evt);
		}
		//don't create pid at this time except in gencues mode

		if (ctx->gencues) {
			ds->opid = gf_filter_pid_new(filter);
			gf_filter_pid_copy_properties(ds->opid, pid);
			gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_CUE, &PROP_STRING("inband") );
		}
	} else {
		is_reconfigure = GF_TRUE;
	}

	gf_filter_pid_set_framing_mode(pid, GF_TRUE);

#define CHECK_PROP(_type, _mem, _e) \
	p = gf_filter_pid_get_property(pid, _type); \
	if (!p && (_e<=0) ) return _e; \
	if (p && (p->value.uint != _mem) && _mem) period_switch = GF_TRUE; \
	if (p) _mem = p->value.uint; \

#define CHECK_PROPL(_type, _mem, _e) \
	p = gf_filter_pid_get_property(pid, _type); \
	if (!p && (_e<=0) ) return _e; \
	if (p && (p->value.longuint != _mem) && _mem) period_switch = GF_TRUE; \
	if (p) _mem = p->value.longuint; \

#define CHECK_PROP_BOOL(_type, _mem, _e) \
	p = gf_filter_pid_get_property(pid, _type); \
	if (!p && (_e<=0) ) return _e; \
	if (p && (p->value.boolean != _mem) && _mem) period_switch = GF_TRUE; \
	if (p) _mem = p->value.uint; \

#define CHECK_PROP_FRAC(_type, _mem, _e) \
	p = gf_filter_pid_get_property(pid, _type); \
	if (!p && (_e<=0) ) return _e; \
	if (p && (p->value.frac.num * _mem.den != p->value.frac.den * _mem.num) && _mem.den && _mem.num) period_switch = GF_TRUE; \
	if (p) _mem = p->value.frac; \

#define CHECK_PROP_FRAC64(_type, _mem, _e) \
	p = gf_filter_pid_get_property(pid, _type); \
	if (!p && (_e<=0) ) return _e; \
	if (p && (p->value.lfrac.num * _mem.den != p->value.lfrac.den * _mem.num) && _mem.den && _mem.num) period_switch = GF_TRUE; \
	if (p) _mem = p->value.lfrac; \


#define CHECK_PROP_STR(_type, _mem, _e) \
	p = gf_filter_pid_get_property(pid, _type); \
	if (!p && (_e<=0) ) return _e; \
	if (p && p->value.string && _mem && strcmp(_mem, p->value.string)) period_switch = GF_TRUE; \
	if (p) { \
		if (_mem) gf_free(_mem); \
		_mem = gf_strdup(p->value.string); \
	}\


#define CHECK_PROP_PROP(_type, _mem, _e) \
	p = gf_filter_pid_get_property(pid, _type); \
	if (!p && (_e<=0) ) return _e; \
	if (p && _mem && !gf_props_equal(p, _mem)) period_switch = GF_TRUE;\
	else if (!p && _mem) period_switch = GF_TRUE; \
	else if (p && !_mem) period_switch = GF_TRUE; \
	_mem = p; \

	prev_stream_type = ds->stream_type;
	CHECK_PROP(GF_PROP_PID_STREAM_TYPE, ds->stream_type, GF_NOT_SUPPORTED)

	if (ctx->sigfrag) {
		p = gf_filter_pid_get_property_str(pid, "nofrag");
		if (p && p->value.boolean) {
			p = gf_filter_pid_get_property(pid, GF_PROP_PID_URL);
			GF_LOG(GF_LOG_ERROR, GF_LOG_CONTAINER, ("[IsoMedia] sigfrag requested but file %s is not fragmented\n", p->value.string));
			return GF_BAD_PARAM;
		}
	}

	ds->tile_base = GF_FALSE;
	ds->skip_sap = GF_FALSE;

	if (ds->stream_type != GF_STREAM_FILE) {
		u32 prev_bitrate = ds->bitrate;
		if (ds->stream_type==GF_STREAM_ENCRYPTED) {
			CHECK_PROP(GF_PROP_PID_ORIG_STREAM_TYPE, ds->stream_type, GF_EOS)
			ds->is_encrypted = GF_TRUE;
		}
		if (prev_stream_type==ds->stream_type)
			period_switch = GF_FALSE;

		//ignore bitrate changes for period switch detection as this may change quite a lot when loading from playlists
		p = gf_filter_pid_get_property(pid, GF_PROP_PID_BITRATE);
		ds->bitrate = p ? p->value.uint : prev_bitrate;

		CHECK_PROP(GF_PROP_PID_CODECID, ds->codec_id, GF_NOT_SUPPORTED)
		CHECK_PROP(GF_PROP_PID_TIMESCALE, ds->timescale, GF_NOT_SUPPORTED)

		if (!ds->timescale) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_CONTAINER, ("[Dasher] Input PID %s has no timescale, cannot dash\n", gf_filter_pid_get_name(pid) ));
			return GF_FILTER_NOT_SUPPORTED;
		}

		if (ds->stream_type==GF_STREAM_VISUAL) {
			CHECK_PROP(GF_PROP_PID_WIDTH, ds->width, GF_EOS)
			CHECK_PROP(GF_PROP_PID_HEIGHT, ds->height, GF_EOS)
			//don't return if not defined
			CHECK_PROP_FRAC(GF_PROP_PID_SAR, ds->sar, GF_EOS)
			if (ds->sar.num<=0) ds->sar.num = ds->sar.den = 1;
			CHECK_PROP_FRAC(GF_PROP_PID_FPS, ds->fps, GF_EOS)


			p = gf_filter_pid_get_property(pid, GF_PROP_PID_TILE_BASE);
			if (p) {
				ds->srd.x = ds->srd.y = 0;
				ds->srd.z = ds->width;
				ds->srd.w = ds->height;
				ds->tile_base = GF_TRUE;
			} else {
				p = gf_filter_pid_get_property(pid, GF_PROP_PID_CROP_POS);
				if (p && ((p->value.vec2i.x != ds->srd.x) || (p->value.vec2i.y != ds->srd.y) ) ) period_switch = GF_TRUE;
				if (p) {
					ds->srd.x = p->value.vec2i.x;
					ds->srd.y = p->value.vec2i.y;
					ds->srd.z = ds->width;
					ds->srd.w = ds->height;
				} else {
					p = gf_filter_pid_get_property(pid, GF_PROP_PID_SRD);
					if (p && (
						(p->value.vec4i.x != ds->srd.x)
						|| (p->value.vec4i.y != ds->srd.y)
						|| (p->value.vec4i.z != ds->srd.z)
						|| (p->value.vec4i.w != ds->srd.w)
					) )
						period_switch = GF_TRUE;

					if (p) {
						ds->srd.x = p->value.vec4i.x;
						ds->srd.y = p->value.vec4i.y;
						ds->srd.z = p->value.vec4i.z;
						ds->srd.w = p->value.vec4i.w;
					}
				}
			}
		} else if (ds->stream_type==GF_STREAM_AUDIO) {
			CHECK_PROP(GF_PROP_PID_SAMPLE_RATE, ds->sr, GF_EOS)
			CHECK_PROP(GF_PROP_PID_NUM_CHANNELS, ds->nb_ch, GF_EOS)
			CHECK_PROPL(GF_PROP_PID_CHANNEL_LAYOUT, ds->ch_layout, GF_EOS)

			switch (ds->codec_id) {
			case GF_CODECID_USAC:
			case GF_CODECID_MHAS:
			case GF_CODECID_MPHA:
				break;
			default:
				ds->skip_sap = GF_TRUE;
			}
		}

		old_period_switch = period_switch;

		//these ones can change without triggering period switch
		CHECK_PROP(GF_PROP_PID_NB_FRAMES, ds->nb_samples_in_source, GF_EOS)
		CHECK_PROP_FRAC64(GF_PROP_PID_DURATION, ds->duration, GF_EOS)
		CHECK_PROP_STR(GF_PROP_PID_URL, ds->src_url, GF_EOS)
		period_switch = old_period_switch;
		if (ds->duration.num<0) ds->duration.num = 0;

		CHECK_PROP(GF_PROP_PID_ID, ds->id, GF_EOS)
		if (!p) GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Input PID %s has no explicit ID. Segment names may not be correct.\n", gf_filter_pid_get_name(pid)));
		CHECK_PROP(GF_PROP_PID_DEPENDENCY_ID, ds->dep_id, GF_EOS)

		p = gf_filter_pid_get_property(pid, GF_PROP_PID_HAS_SYNC);
		u32 sync_type = DASHER_SYNC_UNKNOWN;
		if (p) sync_type = p->value.boolean ? DASHER_SYNC_PRESENT : DASHER_SYNC_NONE;
		if ((sync_type != DASHER_SYNC_UNKNOWN) && (sync_type != ds->sync_points_type)) {
			period_switch = GF_TRUE;
			ds->sync_points_type = sync_type;
		}

		if (ds->inband_cues)
			period_switch = old_period_switch;

		if (ctx->scope_deps) {
			const char *src_args = gf_filter_pid_orig_src_args(pid, GF_TRUE);
			if (src_args) {
				ds->src_id = gf_crc_32(src_args, (u32) strlen(src_args));
			}
		}

		//check if we had up-front declarations of codec configs
		if (ctx->pswitch==DASHER_PSWITCH_STSD) {
			p = gf_filter_pid_get_property(pid, GF_PROP_PID_ISOM_STSD_ALL_TEMPLATES);
			if (p) {
				u32 all_stsd_crc = gf_crc_32(p->value.data.ptr, p->value.data.size);
				//same config, we assume the muxer dealt with this at setup, reset dsi crc to skip period switch test below
				if (all_stsd_crc==ds->all_stsd_crc) {
					ds->dsi_crc = 0;
					ds->dsi_enh_crc = 0;
				} else {
					ds->all_stsd_crc = all_stsd_crc;
				}
			} else {
				ds->all_stsd_crc = 0;
			}
		}

		dc_crc = 0;
		dsi = p = gf_filter_pid_get_property(pid, GF_PROP_PID_DECODER_CONFIG);
		if (p && (p->type==GF_PROP_DATA))
			dc_crc = gf_crc_32(p->value.data.ptr, p->value.data.size);

		dc_enh_crc = 0;
		p = gf_filter_pid_get_property(pid, GF_PROP_PID_DECODER_CONFIG_ENHANCEMENT);
		if (p && (p->type==GF_PROP_DATA)) dc_enh_crc = gf_crc_32(p->value.data.ptr, p->value.data.size);

		if (((dc_crc != ds->dsi_crc) && ds->dsi_crc)
			|| ((dc_enh_crc != ds->dsi_enh_crc) && ds->dsi_enh_crc)
		) {
			//check which codecs can support inband param sets
			switch (ds->codec_id) {
			case GF_CODECID_AVC:
			case GF_CODECID_SVC:
			case GF_CODECID_MVC:
			case GF_CODECID_HEVC:
			case GF_CODECID_LHVC:
				if (!ctx->bs_switch)
					period_switch = GF_TRUE;
				break;
			//ignore reconfig for these subtitle formats
			case GF_CODECID_SIMPLE_TEXT:
			case GF_CODECID_WEBVTT:
			case GF_CODECID_SUBS_XML:
				break;
			default:
				period_switch = GF_TRUE;
				break;
			}
		}
		//check if input is ready
		ds->dcd_not_ready = 0;
		if (!dc_crc && !dc_enh_crc) {
			switch (ds->codec_id) {
			case GF_CODECID_AVC:
			case GF_CODECID_SVC:
			case GF_CODECID_MVC:
			case GF_CODECID_HEVC:
			case GF_CODECID_LHVC:
			case GF_CODECID_AAC_MPEG4:
			case GF_CODECID_AAC_MPEG2_MP:
			case GF_CODECID_AAC_MPEG2_LCP:
			case GF_CODECID_AAC_MPEG2_SSRP:
			case GF_CODECID_USAC:
			case GF_CODECID_AC3:
			case GF_CODECID_EAC3:
			case GF_CODECID_AV1:
			case GF_CODECID_VP8:
			case GF_CODECID_VP9:
				ds->dcd_not_ready = gf_sys_clock();
				break;
			default:
				break;
			}
		}
		ds->dsi_crc = dc_crc;

		CHECK_PROP_STR(GF_PROP_PID_TEMPLATE, ds->template, GF_EOS)
		CHECK_PROP_STR(GF_PROP_PID_LANGUAGE, ds->lang, GF_EOS)
		CHECK_PROP_BOOL(GF_PROP_PID_INTERLACED, ds->interlaced, GF_EOS)
		CHECK_PROP_PROP(GF_PROP_PID_AS_COND_DESC, ds->p_as_desc, GF_EOS)
		CHECK_PROP_PROP(GF_PROP_PID_AS_ANY_DESC, ds->p_as_any_desc, GF_EOS)
		CHECK_PROP_PROP(GF_PROP_PID_REP_DESC, ds->p_rep_desc, GF_EOS)
		CHECK_PROP_PROP(GF_PROP_PID_BASE_URL, ds->p_base_url, GF_EOS)
		CHECK_PROP_PROP(GF_PROP_PID_ROLE, ds->p_role, GF_EOS)
		CHECK_PROP_BOOL(GF_PROP_PID_SINGLE_SCALE, ds->sscale, GF_EOS)

		//if manifest generation mode with template and no template at PID or filter level, switch to main profile
		if (ctx->sigfrag && ctx->tpl && !ctx->template && !ds->template) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Warning, manifest generation only mode requested for live-based profile but no template provided, switching to main profile.\n"));
			ctx->profile = GF_DASH_PROFILE_MAIN;
			ctx->tpl = GF_FALSE;
			dasher_setup_profile(ctx);
			//we force single file in this mode, but we will replace byte ranges by source URL
			ctx->sfile = GF_TRUE;
		}

		if (ds->rate_first_dts_plus_one)
			dasher_update_bitrate(ctx, ds);

		if (!ds->bitrate) {
			char *tpl = ds->template ? ds->template : ctx->template;
			if (tpl && strstr(tpl, "$Bandwidth$")) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] No bitrate property assigned to PID %s but template uses $Bandwidth$, cannot initialize !\n\tTry specifying bitrate property after your source, e.g. -i source.raw:#Bitrate=VAL\n", gf_filter_pid_get_name(ds->ipid)));
				ctx->in_error = GF_TRUE;
				return GF_BAD_PARAM;
			} else {
				GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] No bitrate property assigned to PID %s, computing from bitstream\n", gf_filter_pid_get_name(ds->ipid)));
				ds->dyn_bitrate = GF_TRUE;
				ds->rate_first_dts_plus_one = 0;
				ds->rate_media_size = 0;
			}
		} else {
			ds->dyn_bitrate = GF_FALSE;
		}

		if (!ds->src_url)
			ds->src_url = gf_strdup("file");

		CHECK_PROP(GF_PROP_PID_START_NUMBER, ds->startNumber, GF_EOS)

		ds->no_seg_dur = ctx->no_seg_dur;
		dasher_get_dash_dur(ctx, ds);

		ds->splitable = GF_FALSE;
		ds->is_av = GF_FALSE;
		switch (ds->stream_type) {
		case GF_STREAM_TEXT:
		case GF_STREAM_METADATA:
		case GF_STREAM_OD:
		case GF_STREAM_SCENE:
			ds->splitable = ctx->split;
			break;
		case GF_STREAM_VISUAL:
		case GF_STREAM_AUDIO:
			ds->is_av = GF_TRUE;
			break;
		}

		old_clamp_dur = ds->clamped_dur.num;
		ds->clamped_dur.num = 0;
		ds->clamped_dur.den = 1;
		p = gf_filter_pid_get_property(pid, GF_PROP_PID_CLAMP_DUR);
		if (p && p->value.lfrac.den) ds->clamped_dur = p->value.lfrac;

		//HLS variant playlist is allowed to use templates, resolve
		char *old_hls_vp_name = ds->hls_vp_name;
		p = gf_filter_pid_get_property(pid, GF_PROP_PID_HLS_PLAYLIST);
		ds->hls_vp_name = (p && p->value.string) ? gf_strdup(p->value.string) : NULL;
		if (ds->hls_vp_name) {
			char szTempName[GF_MAX_PATH], szFinalName[GF_MAX_PATH];
			e = gf_filter_pid_resolve_file_template(ds->ipid, ds->hls_vp_name, szTempName, 0, NULL);

			if (!e) {
				e = gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_INITIALIZATION_SKIPINIT, GF_FALSE, szFinalName, ds->rep_id, NULL, szTempName, NULL, 0, ds->bitrate, 0, ds->stl, ctx->tpl_force);
			}

			if (!e) {
				gf_free(ds->hls_vp_name);
				ds->hls_vp_name = gf_strdup(szFinalName);
			} else {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Failed to solve HLS variant playlist template %s: %s - will use default\n", ds->hls_vp_name, gf_error_to_string(e)));
				gf_free(ds->hls_vp_name);
				ds->hls_vp_name = NULL;
			}
		}
		//we cannot use the CHECK_PROP_STR macro since this might use template and hls_vp_name is the resolved version
		if (old_hls_vp_name) {
			if (!ds->hls_vp_name || strcmp(ds->hls_vp_name, old_hls_vp_name))
				period_switch = GF_TRUE;
			gf_free(old_hls_vp_name);
		} else if (ds->hls_vp_name) {
			period_switch = GF_TRUE;
		}


		p = gf_filter_pid_get_property(pid, GF_PROP_PID_COLR_PRIMARIES);
		if(p){
			ds->color_primaries = p->value.uint;
		}
		p = gf_filter_pid_get_property(pid, GF_PROP_PID_COLR_TRANSFER);
		if(p){
			ds->color_transfer_characteristics = p->value.uint;
		}
		p = gf_filter_pid_get_property(pid, GF_PROP_PID_COLR_TRANSFER_ALT);
		if(p){
			ds->color_transfer_characteristics_alt = p->value.uint;
		}
		p = gf_filter_pid_get_property(pid, GF_PROP_PID_COLR_MX);
		if(p){
			ds->color_matrix = p->value.uint;
		}


#if !defined(GPAC_DISABLE_AV_PARSERS)
		if (dsi) {
			if (ds->codec_id == GF_CODECID_LHVC || ds->codec_id == GF_CODECID_HEVC_TILES || ds->codec_id == GF_CODECID_HEVC) {
				GF_HEVCConfig* hevccfg = gf_odf_hevc_cfg_read(dsi->value.data.ptr, dsi->value.data.size, GF_FALSE);
				if (hevccfg) {
					Bool is_interlaced = hevccfg->interlaced_source_flag ? GF_TRUE : GF_FALSE;
					if (ds->interlaced != is_interlaced){
						ds->interlaced = is_interlaced;
						period_switch = GF_TRUE;
					}
					gf_odf_hevc_cfg_del(hevccfg);
				}
			}
			else if (ds->codec_id == GF_CODECID_AVC || ds->codec_id == GF_CODECID_SVC || ds->codec_id == GF_CODECID_MVC) {
				GF_AVCConfig* avccfg = gf_odf_avc_cfg_read(dsi->value.data.ptr, dsi->value.data.size);
				if (avccfg) {
					GF_NALUFFParam *sl = (GF_NALUFFParam *)gf_list_get(avccfg->sequenceParameterSets, 0);
					if (sl) {
						s32 idx;
						AVCState *avc_state;
						GF_SAFEALLOC(avc_state, AVCState);
						if (avc_state) {
							idx = gf_avc_read_sps(sl->data, sl->size, avc_state, 0, NULL);
							if (idx>=0) {
								Bool is_interlaced = avc_state->sps[idx].frame_mbs_only_flag ? GF_FALSE : GF_TRUE;
								if (ds->interlaced != is_interlaced) period_switch = GF_TRUE;
								ds->interlaced = is_interlaced;
							}
							gf_free(avc_state);
						}
					}
					gf_odf_avc_cfg_del(avccfg);
				}
			}
		}
#endif /*!GPAC_DISABLE_AV_PARSERS*/

		if (ds->stream_type==GF_STREAM_AUDIO) {
			u32 _sr=0, _nb_ch=0;
			switch (ds->codec_id) {
#ifndef GPAC_DISABLE_AV_PARSERS
			case GF_CODECID_AAC_MPEG4:
			case GF_CODECID_AAC_MPEG2_MP:
			case GF_CODECID_AAC_MPEG2_LCP:
			case GF_CODECID_AAC_MPEG2_SSRP:
			case GF_CODECID_USAC:
				//DASH-IF and MPEG disagree here:
				if ((ctx->profile == GF_DASH_PROFILE_AVC264_LIVE)
					|| (ctx->profile == GF_DASH_PROFILE_AVC264_ONDEMAND)
					|| (ctx->profile == GF_DASH_PROFILE_DASHIF_LL)
				) {
					GF_Err res = dasher_get_audio_info_with_m4a_sbr_ps(ds, dsi, &_sr, &_nb_ch);
					if (res) {
						//DASH-IF IOP 3.3 mandates the SBR/PS info
						GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Could not get AAC info, %s\n", gf_error_to_string(res)));
					}
				} else if (dsi) {
					dasher_get_audio_info_with_m4a_sbr_ps(ds, dsi, NULL, &_nb_ch);
				}
				break;
			case GF_CODECID_AC3:
			case GF_CODECID_EAC3:
				if (dsi) {
					GF_AC3Config ac3 = {0};
					gf_odf_ac3_cfg_parse(dsi->value.data.ptr, dsi->value.data.size, (ds->codec_id==GF_CODECID_EAC3) ? GF_TRUE : GF_FALSE, &ac3);

					ds->nb_lfe = ac3.streams[0].lfon ? 1 : 0;
					ds->nb_surround = gf_ac3_get_surround_channels(ac3.streams[0].acmod);
					ds->atmos_complexity_type = ac3.is_ec3 ? ac3.complexity_index_type : 0;
					_nb_ch = gf_ac3_get_total_channels(ac3.streams[0].acmod);
					if (ac3.streams[0].nb_dep_sub) {
						_nb_ch += gf_eac3_get_chan_loc_count(ac3.streams[0].chan_loc);
					}
					if (ds->nb_lfe) _nb_ch++;
					ds->ch_layout = gf_ac3_get_channel_layout(&ac3);
				}
				break;
			case GF_CODECID_AC4:
				if (dsi) {
					GF_AC4Config ac4 = {0};
					gf_odf_ac4_cfg_parse(dsi->value.data.ptr, dsi->value.data.size, &ac4);
					GF_AC4PresentationV1* p = (GF_AC4PresentationV1*)gf_list_get(ac4.stream.presentations, 0);
					if (p) {
						ds->ch_mask = p->presentation_v1_channel_groups;
						if (ds->ch_mask == 0) ds->ch_mask = 0x800000;
						_nb_ch = gf_ac4_dolby_channel_count_from_channel_mask_v1(ds->ch_mask);
						// Dolby AC-4 in MPEG-DASH for Online Delivery Specification 2.5.1 presentation_version of immersive stereo content is 2
						if (p->presentation_version == 2) {
							ds->ac4_content_type = AC4_IMMERSIVE_STEREO;
							if (p->immersive_audio_indicator) {
								ds->ac4_content_type = AC4_IMMERSIVE_STEREO_ATMOS;
							}
						} else if (p->presentation_version == 1) {
							// ETSI TS 103 190-2 V1.2.1 (2018-02) E.10.10 b_presentation_channel_coded indicates if the presentation is channel-based (1) or object-based (0)
							if (p->b_presentation_channel_coded == 1) {
								ds->ac4_content_type = AC4_CHANNEL_BASED_CONTENT;
								if (p->immersive_audio_indicator || p->dsi_presentation_ch_mode == 15 ||
									(p->dsi_presentation_ch_mode >= 11 && p->dsi_presentation_ch_mode <= 14 && p->pres_top_channel_pairs > 0)) {
									ds->ac4_content_type = AC4_CHANNEL_BASED_IMMERSIVE_CONTENT;
								}
							} else {
								ds->ac4_content_type = AC4_OBJECT_BASED_CONTENT;
								GF_AC4SubStreamGroupV1 *sg = gf_list_get(p->substream_groups, 0);
								if (sg && sg->substreams) {
									GF_AC4SubStream *ss = gf_list_get(sg->substreams, 0);
									// ETSI TS 103 190-2 V1.2.1 (2018-02) E.11.8 b_ajoc indicates that the substream is coded using the A-JOC coding tool
									if (ss && ss->b_ajoc == 1) {
										ds->ac4_content_type = AC4_OBJECT_BASED_AJOC_CONTENT;
										_nb_ch = ss->n_umx_objects_minus1 + 2;
									}
								}
							}
						}
						if (p->substream_groups) {
							GF_AC4SubStreamGroupV1 *group = gf_list_get(p->substream_groups, 0);
							if (p->n_substream_groups > 1) {
								if (p->presentation_config == 2 && p->n_substream_groups > 1) {
									group = gf_list_get(p->substream_groups, 1);
								} else if ((p->presentation_config == 3 || p->presentation_config == 4) && p->n_substream_groups > 2) {
									group = gf_list_get(p->substream_groups, 2);
								} else if (p->presentation_config == 5) {
									for (u32 i = 0; i < p->n_substream_groups; i++) {
										GF_AC4SubStreamGroupV1 *sg = gf_list_get(p->substream_groups, i);
										if (sg && sg->b_content_type) {
											if (sg->content_classifier == 2 || sg->content_classifier == 3 ||
												sg->content_classifier == 5 || sg->content_classifier == 6 ||
												sg->content_classifier == 7) {
													group = sg;
													break;
											}
										}
									}
								}
							}
							if (group && group->b_content_type) {
								ds->ac4_content_classifier = group->content_classifier;
							}
						}
					}
					gf_odf_ac4_cfg_clean_list(&ac4);
				}
				break;
#endif
			case GF_CODECID_MHAS:
			case GF_CODECID_MPHA:
				if (!ds->ch_layout && dsi && (dsi->value.data.size>3)) {
					u8 ref_layout = dsi->value.data.ptr[2];
					ds->ch_layout = gf_audio_fmt_get_layout_from_cicp(ref_layout);
				}
				break;
			}
			if (_sr > ds->sr) ds->sr = _sr;
			if (_nb_ch > ds->nb_ch) ds->nb_ch = _nb_ch;
			if ((ds->codec_id == GF_CODECID_EAC3 || ds->codec_id == GF_CODECID_AC4) && _nb_ch != 0) ds->nb_ch = _nb_ch;
		}

		ds->prev_pts_minus_cts = ds->pts_minus_cts;
		ds->pts_minus_cts = 0;
		p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_DELAY);
		if (p && p->value.longsint) {
			ds->pts_minus_cts = p->value.longsint;
		}

		//only reload queues if we detected a period switch
		if (period_switch) {
			cue_file = ctx->cues;
			if (!cue_file || strcmp(cue_file, "none") ) {
				p = gf_filter_pid_get_property(pid, GF_PROP_PID_DASH_CUE);
				if (p) cue_file = p->value.string;
			}

			if (ds->cues) gf_free(ds->cues);
			ds->cues = NULL;
			ds->nb_cues = 0;
			ds->inband_cues = GF_FALSE;
			if (cue_file) {
				if (!strcmp(cue_file, "inband")) {
					ds->inband_cues = GF_TRUE;
					//if manifest generation mode, do not setup dash forward mode
					if (!ctx->sigfrag) {
						p = gf_filter_pid_get_property(pid, GF_PROP_PID_DASH_FWD);
						if (p && p->value.uint)
							ctx->forward_mode = p->value.uint;
					}
				} else if (!strcmp(cue_file, "idx_all")) {
					ds->inband_cues = GF_TRUE;
					ctx->from_index = IDXMODE_ALL;
				} else if (!strcmp(cue_file, "idx_man")) {
					ds->inband_cues = GF_TRUE;
					ctx->from_index = IDXMODE_MANIFEST;
				} else if (!strcmp(cue_file, "idx_init")) {
					ds->inband_cues = GF_TRUE;
					ctx->from_index = IDXMODE_INIT;
				} else if (!strcmp(cue_file, "idx_child")) {
					ds->inband_cues = GF_TRUE;
					ctx->from_index = IDXMODE_CHILD;
				} else if (!strcmp(cue_file, "idx_seg")) {
					ds->inband_cues = GF_TRUE;
					ctx->from_index = IDXMODE_SEG;
				} else if (strcmp(cue_file, "none")) {
					e = gf_mpd_load_cues(cue_file, ds->id, &ds->cues_timescale, &ds->cues_use_edits, &ds->cues_ts_offset, &ds->cues, &ds->nb_cues);
					if (e) return e;
					if (!ds->cues_timescale)
						ds->cues_timescale = ds->timescale;
				}


				if (ctx->from_index==IDXMODE_CHILD) {
					p = gf_filter_pid_get_property_str(ds->ipid, "idx_out");
					if (p) {
						if (ds->hls_vp_name) gf_free(ds->hls_vp_name);
						ds->hls_vp_name = gf_strdup(p->value.string);
					}
				}

			}
		}
	} else {

		p = gf_filter_pid_get_property(pid, GF_PROP_PID_URL);
		if (!p) p = gf_filter_pid_get_property(pid, GF_PROP_PID_FILEPATH);
		if (p) return GF_NOT_SUPPORTED;

		CHECK_PROP_STR(GF_PROP_PID_XLINK, ds->xlink, GF_EOS)
	}

	//check if we have an explicit time discontinuity, in which case we switch periods
	p = gf_filter_pid_get_property(pid, GF_PROP_PID_TIME_DISCONTINUITY);
	if (p && (p->value.uint != ds->ts_disc_idx)) {
		period_switch = GF_TRUE;
		ds->ts_disc_idx = p->value.uint;
	}

	if (ctx->kpswitch) {
		u32 cenc_key_info_crc = 0;

		p = gf_filter_pid_get_property(pid, GF_PROP_PID_CENC_KEY_INFO);
		if (p && (p->type==GF_PROP_DATA) && p->value.data.ptr && p->value.data.size) {
			cenc_key_info_crc = gf_crc_32(p->value.data.ptr, p->value.data.size);
		}

		if ( is_reconfigure && (cenc_key_info_crc != ds->cenc_key_info_crc) ) {
			period_switch = GF_TRUE;
			new_period_request = GF_TRUE;
			GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] Encryption key changed for PID %s, requesting new Period\n", gf_filter_pid_get_name(ds->ipid)));
		}

		ds->cenc_key_info_crc = cenc_key_info_crc;
		ds->cenc_key_info_init = GF_TRUE;
	}

	if (ctx->do_index || ctx->from_index) {
		if (!ds->template && ctx->def_template) {
			p = gf_filter_pid_get_property_str(ds->ipid, "idx_template");
			if (p) {
				ds->template = gf_strdup(p->value.string);
				GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] Using template from index pass %s\n", ds->template));
			}
		}
		char *template = ds->template;

		if (!ds->template) {
			if ((ctx->def_template==1) && ctx->do_index) {
				gf_free(ctx->template);
				ctx->template = gf_strdup("$RepresentationID$-$Number$$Init=init$");
				ctx->def_template = 2;
				GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] No template assigned in index mode, using %s\n", ctx->template));
			}
			template = ctx->template;
		}

		if (dasher_template_use_source_url(template)) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Cannot use file-based templates with index mode\n"));
			return GF_BAD_PARAM;
		}
	}

	//stream representation was not yet setup but is scheduled for this period, do not trigger period switch
	//this typically happens when we post-poned representation setup waiting for the decoder config
	if (!ds->rep && (gf_list_find(ctx->current_period->streams, ds)>=0))
		period_switch = GF_FALSE;

	//some demux update properties before sending the first packet, don't switch if we didn't send any packet
	if (is_reconfigure && !ds->nb_pck) {
		period_switch = GF_FALSE;
	}
	old_period_switch = period_switch;
	period_switch = GF_FALSE;
	CHECK_PROP_STR(GF_PROP_PID_PERIOD_ID, ds->period_id, GF_EOS)
	CHECK_PROP_PROP(GF_PROP_PID_PERIOD_DESC, ds->p_period_desc, GF_EOS)
	if (!period_switch && (ctx->pswitch==DASHER_PSWITCH_FORCE))
		period_switch = GF_TRUE;

	if (gf_filter_pid_get_property_str(pid, "period_switch"))
		period_switch = GF_TRUE;

	p = gf_filter_pid_get_property(pid, GF_PROP_PID_PERIOD_START);
	if (p && p->value.lfrac.den) {
		if (ds->period_start.num * p->value.lfrac.den != p->value.lfrac.num * ds->period_start.den) period_switch = GF_TRUE;
		ds->period_start = p->value.lfrac;
	} else {
		if (ds->period_start.num) period_switch = GF_TRUE;
		ds->period_start.num = 0;
		ds->period_start.den = 1000;
	}
	gf_assert(ds->period_start.den);

	if (period_switch) {
		new_period_request = GF_TRUE;
		//skip segment number continuity
		ds->seg_number = 0;
	} else {
		period_switch = old_period_switch;
	}

	if (ds->period_continuity_id) gf_free(ds->period_continuity_id);
	ds->period_continuity_id = NULL;
	p = gf_filter_pid_get_property_str(ds->ipid, "period_resume");
	if (!ctx->mpd || (gf_list_find(ctx->mpd->periods, ds->last_period)<0))
		ds->last_period = NULL;

	if (p && p->value.string && ds->last_period) {
		if (!ds->last_period->ID) {
			if (p->value.string[0]) {
				ds->last_period->ID = gf_strdup(p->value.string);
			} else {
				char szPName[50];
				sprintf(szPName, "P%d", 1 + gf_list_find(ctx->mpd->periods, ds->last_period));
				ds->last_period->ID = gf_strdup(szPName);
			}
		}
		if (ds->set && (ds->set->id<0)) {
			//period may be NULL (no longer scheduled)
			if (!ds->as_id && ds->period && ds->period->period)
				ds->as_id = gf_list_find(ds->period->period->adaptation_sets, ds->set) + 1;
			ds->set->id = ds->as_id;
		}
		ds->period_continuity_id = gf_strdup(ds->last_period->ID);
	}
	ds->last_period = NULL;

	ds->period_dur.num = 0;
	ds->period_dur.den = 1;
	p = gf_filter_pid_get_property(pid, GF_PROP_PID_PERIOD_DUR);
	if (p) ds->period_dur = p->value.lfrac;

	p = gf_filter_pid_get_property_str(pid, "max_seg_dur");
	ctx->index_max_seg_dur = p ? p->value.uint : 0;
	p = gf_filter_pid_get_property_str(pid, "mpd_duration");
	ctx->index_media_duration = p ? p->value.longuint : 0;

	if (ds->stream_type==GF_STREAM_FILE) {
		if (!ds->xlink && !ds->period_start.num && !ds->period_dur.num) {
			ds->done = 1;
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] null PID specified without any XLINK/start/duration, ignoring\n"));
		} else if (ds->xlink) {
			ctx->use_xlink = GF_TRUE;
		}
	} else {
		if (ds->xlink) gf_free(ds->xlink);
		ds->xlink = NULL;
		CHECK_PROP_STR(GF_PROP_PID_XLINK, ds->xlink, GF_EOS)
		if (ds->xlink)
			ctx->use_xlink = GF_TRUE;
	}

	//input was done due to clamp but forced to new period, reschedule
	if (new_period_request && ds->done && old_clamp_dur) {
		gf_list_del_item(ctx->next_period->streams, ds);
		//reset discard, blocking mode on output (set by EOS) and reset dasher EOS state
		gf_filter_pid_set_discard(ds->ipid, GF_FALSE);
		if (ds->opid && !ctx->gencues) {
			gf_filter_pid_discard_block(ds->opid);
			gf_filter_pid_remove(ds->opid);
			ds->opid = NULL;
		}
		if (ctx->is_eos) {
			ctx->is_eos = GF_FALSE;
			gf_filter_pid_discard_block(ctx->opid);
			if (ctx->opid_alt)
			gf_filter_pid_discard_block(ctx->opid_alt);
		}
		ds->rep_init = GF_FALSE;
		ds->presentation_time_offset = 0;
		ds->rep = NULL;
		ds->set = NULL;
		ds->period = NULL;
		ds->done = 0;
//		gf_filter_post_process_task(filter);
//		dasher_reset_stream(filter, ds, GF_FALSE);
	}

	//our stream is already scheduled for next period, don't do anything
	if (gf_list_find(ctx->next_period->streams, ds)>=0)
		period_switch = GF_FALSE;

	//assign default ID
	if (!ds->period_id)
		ds->period_id = gf_strdup(DEFAULT_PERIOD_ID);

	e = dasher_hls_setup_crypto(ctx, ds);
	if (e) return e;

	if (!period_switch) {
		if (ds->opid) {
			//merge props, filtering out props setup by dasher
			//do NOT copy properties as this will reset properties setup at PID creation
			gf_filter_pid_merge_properties(ds->opid, pid, dasher_merge_prop, ctx);
		}
		if (ds->rep)
			dasher_update_rep(ctx, ds);
		return GF_OK;
	}
	//period switch !

	//if stream is scheduled in period, mark discontinuity
	if (gf_list_find(ctx->current_period->streams, ds)>=0)
		ds->is_discontinuity = GF_TRUE;

	//we have queued packets (sbound modes), we cannot switch period for this stream now, force queue flush
	if (gf_list_count(ds->packet_queue)) {
		ds->request_period_switch = new_period_request ? 2 : 1;
		return GF_OK;
	}
	//done for this stream
	return dasher_stream_period_changed(filter, ctx, ds, new_period_request);
}

static void	dasher_check_chaining(GF_DasherCtx *ctx, char *scheme_id, char *url)
{
	GF_MPD_Descriptor *d = gf_mpd_get_descriptor(ctx->mpd->supplemental_properties, scheme_id);
	if (!d && !url) return;
	if (!url) {
		gf_list_del_item(ctx->mpd->supplemental_properties, d);
		gf_mpd_descriptor_free(d);
		return;
	}
	if (d) {
		gf_free(d->value);
		d->value = gf_strdup(url);
		return;
	}
	d = gf_mpd_descriptor_new(NULL, scheme_id, url);
	if (!ctx->mpd->supplemental_properties)
		ctx->mpd->supplemental_properties = gf_list_new();

	gf_list_add(ctx->mpd->supplemental_properties, d);
}


static GF_Err dasher_update_mpd(GF_DasherCtx *ctx)
{
	char profiles_string[GF_MAX_PATH];
	GF_XMLAttribute *cenc_att = NULL;
	GF_XMLAttribute *xlink_att = NULL;
	GF_XMLAttribute *ck_att = NULL;

	u32 i, count=gf_list_count(ctx->mpd->x_attributes);
	for (i=0; i<count; i++) {
		GF_XMLAttribute * att = gf_list_get(ctx->mpd->x_attributes, i);
		if (!strcmp(att->name, "xmlns:cenc")) cenc_att = att;
		if (!strcmp(att->name, "xmlns:xlink")) xlink_att = att;
		if (!strcmp(att->name, "xmlns:ck")) ck_att = att;
	}
	if (ctx->dmode==GF_MPD_TYPE_DYNAMIC) {
		ctx->mpd->type = GF_MPD_TYPE_DYNAMIC;
	} else {
		ctx->mpd->type = GF_MPD_TYPE_STATIC;
		ctx->mpd->availabilityStartTime = 0;
	}

	Bool is_m2ts = (ctx->muxtype==DASHER_MUX_TS) ? GF_TRUE : GF_FALSE;
	if (ctx->profile==GF_DASH_PROFILE_LIVE) {
		if (ctx->use_xlink && !is_m2ts) {
			gf_strcpy(profiles_string, "urn:mpeg:dash:profile:isoff-segext-live:2014");
		} else {
			sprintf(profiles_string, "urn:mpeg:dash:profile:%s:2011", is_m2ts ? "mp2t-simple" : "isoff-live");
		}
	} else if (ctx->profile==GF_DASH_PROFILE_ONDEMAND) {
		if (ctx->use_xlink) {
			gf_strcpy(profiles_string, "urn:mpeg:dash:profile:isoff-segext-on-demand:2014");
		} else {
			gf_strcpy(profiles_string, "urn:mpeg:dash:profile:isoff-on-demand:2011");
		}
	} else if (ctx->profile==GF_DASH_PROFILE_MAIN) {
		sprintf(profiles_string, "urn:mpeg:dash:profile:%s:2011", is_m2ts ? "mp2t-main" : "isoff-main");
	} else if (ctx->profile==GF_DASH_PROFILE_HBBTV_1_5_ISOBMF_LIVE) {
		gf_strcpy(profiles_string, "urn:hbbtv:dash:profile:isoff-live:2012");
	} else if (ctx->profile==GF_DASH_PROFILE_AVC264_LIVE) {
		gf_strcpy(profiles_string, "urn:mpeg:dash:profile:isoff-live:2011,http://dashif.org/guidelines/dash264");
	} else if (ctx->profile==GF_DASH_PROFILE_AVC264_ONDEMAND) {
		gf_strcpy(profiles_string, "urn:mpeg:dash:profile:isoff-on-demand:2011,http://dashif.org/guidelines/dash264");
	} else if (ctx->profile==GF_DASH_PROFILE_DASHIF_LL) {
		gf_strcpy(profiles_string, "urn:mpeg:dash:profile:isoff-live:2011,http://www.dashif.org/guidelines/low-latency-live-v5");
	} else {
		gf_strcpy(profiles_string, "urn:mpeg:dash:profile:full:2011");
	}

	if (ctx->cmaf) {
		gf_strcat(profiles_string, ",urn:mpeg:dash:profile:cmaf:2019");
	}

	if (ctx->profX) {
		if (ctx->profX[0] == '+') {
			if (ctx->mpd->profiles) gf_free(ctx->mpd->profiles);
			ctx->mpd->profiles = gf_strdup(ctx->profX+1);
			ctx->mpd->profiles = gf_strdup(ctx->profX+1);
		} else {
			char profiles_w_ext[GF_MAX_PATH+256];
			sprintf(profiles_w_ext, "%s,%s", profiles_string, ctx->profX);
			if (ctx->mpd->profiles) gf_free(ctx->mpd->profiles);
			ctx->mpd->profiles = gf_strdup(profiles_w_ext);
		}
	} else {
		if (ctx->mpd->profiles) gf_free(ctx->mpd->profiles);
		ctx->mpd->profiles = gf_strdup(profiles_string);
	}

	if (ctx->use_cenc && !cenc_att) {
		cenc_att = gf_xml_dom_create_attribute("xmlns:cenc", "urn:mpeg:cenc:2013");
		gf_list_add(ctx->mpd->x_attributes, cenc_att);
	}
	if (ctx->use_xlink && !xlink_att) {
		xlink_att = gf_xml_dom_create_attribute("xmlns:xlink", "http://www.w3.org/1999/xlink");
		gf_list_add(ctx->mpd->x_attributes, xlink_att);
	}
	if (ctx->use_clearkey && !ck_att) {
		ck_att = gf_xml_dom_create_attribute("xmlns:ck", "http://dashif.org/guidelines/clearKey");
		gf_list_add(ctx->mpd->x_attributes, ck_att);
	}

	ctx->mpd->time_shift_buffer_depth = 0;
	ctx->mpd->minimum_update_period = 0;

	if (ctx->dmode==GF_MPD_TYPE_DYNAMIC) {
		ctx->mpd->time_shift_buffer_depth = (u32) -1;
		if (ctx->tsb>=0) ctx->mpd->time_shift_buffer_depth = (u32) (1000*ctx->tsb);
		if (ctx->spd>0) ctx->mpd->suggested_presentation_delay = ctx->spd;

		if (ctx->refresh>=0) {
			if (ctx->refresh) {
				ctx->mpd->minimum_update_period = (u32) (1000*ctx->refresh);
			} else {
				ctx->mpd->minimum_update_period = ctx->segdur.num * 1000;
				ctx->mpd->minimum_update_period /= ctx->segdur.den;
			}
		} else {
			ctx->mpd->minimum_update_period = 0;
		}
	}
	dasher_check_chaining(ctx, "urn:mpeg:dash:mpd-chaining:2016", ctx->chain);
	dasher_check_chaining(ctx, "urn:mpeg:dash:fallback:2016", ctx->chain_fbk);

	//final move from dynamic to static, reset all tsb entry indexes to write the complete manifest
	if (ctx->move_to_static && (ctx->dmode == GF_MPD_TYPE_DYNAMIC_LAST) && ctx->keep_segs) {
		u32 i=0;
		GF_MPD_Period *p;
		while ((p=gf_list_enum(ctx->mpd->periods, &i))) {
			u32 j=0;
			GF_MPD_AdaptationSet *as;
			//period may have been hidden from manifest when all its segments expired
			p->skip_serialize = GF_FALSE;
			while ((as=gf_list_enum(p->adaptation_sets, &j))) {
				u32 k=0;
				if (as->segment_template) as->segment_template->tsb_first_entry = 0;
				if (as->segment_list) as->segment_list->tsb_first_entry=0;
				GF_MPD_Representation *rep;
				while ((rep=gf_list_enum(as->representations, &k))) {
					rep->tsb_first_entry=0;
					if (rep->segment_template) rep->segment_template->tsb_first_entry = 0;
					if (rep->segment_list) rep->segment_list->tsb_first_entry = 0;
				}
			}
		}
	}
	return GF_OK;
}
static GF_Err dasher_setup_mpd(GF_DasherCtx *ctx)
{
	u32 i, count;
	GF_MPD_ProgramInfo *info;
	ctx->mpd = gf_mpd_new();
	ctx->mpd->index_mode = ctx->do_index;
	if (ctx->do_index && ctx->sigfrag)
		ctx->mpd->segment_duration = 0;
	else
		ctx->mpd->segment_duration = (u32) gf_timestamp_rescale(ctx->segdur.num, ctx->segdur.den, 1000);
	ctx->mpd->xml_namespace = "urn:mpeg:dash:schema:mpd:2011";
	ctx->mpd->base_URLs = gf_list_new();
	ctx->mpd->locations = gf_list_new();
	ctx->mpd->program_infos = gf_list_new();
	ctx->mpd->periods = gf_list_new();
	ctx->mpd->use_gpac_ext = ctx->gxns;
	//created by default because we store xmlns in it
	ctx->mpd->x_attributes = gf_list_new();
	if (ctx->buf<0) {
		GF_Fraction segdur = ctx->segdur;
		s32 buf = -ctx->buf;
		if (ctx->no_seg_dur && ctx->from_index) {
			GF_DashStream *ds = gf_list_get(ctx->current_period->streams, 0);
			if (ds && ds->dash_dur.num && ds->dash_dur.den)
				segdur = ds->dash_dur;
		}
		ctx->mpd->min_buffer_time = (u32) ( segdur.num * 10 * buf / segdur.den); //*1000 (ms) / 100 (percent)
	} else
		ctx->mpd->min_buffer_time = ctx->buf;

	GF_SAFEALLOC(info, GF_MPD_ProgramInfo);
	if (info) {
		gf_list_add(ctx->mpd->program_infos, info);
		if (ctx->title)
			info->title = gf_strdup(ctx->title);
		else {
			char tmp[256];
			const char *name = NULL;
			if (ctx->out_path) {
				const char *url = ctx->out_path;
				if (!strncmp(ctx->out_path, "gfio://", 7)) {
					url = gf_fileio_translate_url(ctx->out_path);
					if (!url) url = "";
				}
				name = strrchr(url, '/');
				if (!name) name = strrchr(url, '\\');
				if (!name) name = url;
				else name++;
			}
			snprintf(tmp, 255, "%s generated by GPAC", name ? name : "");
			tmp[255]=0;
			info->title = gf_strdup(tmp);
		}
		if (ctx->cprt) info->copyright = gf_strdup(ctx->cprt);
		if (ctx->info) info->more_info_url = gf_strdup(ctx->info);
		else info->more_info_url = gf_sys_old_arch_compat() ? gf_strdup("http://gpac.io") : gf_strdup("https://gpac.io");
		if (ctx->source) info->source = gf_strdup(ctx->source);
		if (ctx->lang) info->lang = gf_strdup(ctx->lang);
	}

	count = ctx->location.nb_items;
	for (i=0; i<count; i++) {
		char *l = ctx->location.vals[i];
		gf_list_add(ctx->mpd->locations, gf_strdup(l));
	}
	count = ctx->base.nb_items;
	for (i=0; i<count; i++) {
		GF_MPD_BaseURL *base;
		char *b = ctx->base.vals[i];
		GF_SAFEALLOC(base, GF_MPD_BaseURL);
		if (base) {
			base->URL = gf_strdup(b);
			gf_list_add(ctx->mpd->base_URLs, base);
		}
	}
	return dasher_update_mpd(ctx);
}


static GF_Err dasher_get_rfc_6381_codec_name(GF_DasherCtx *ctx, GF_DashStream *ds, char *szCodec, Bool force_inband, Bool force_sbr)
{
	const GF_PropertyValue *tile_base_dcd = NULL;
	if (ds->codec_id==GF_CODECID_HEVC_TILES) {
		const GF_PropertyValue *dcd = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_DECODER_CONFIG);
		if (!dcd && ds->dep_id) {
			u32 i, count = gf_list_count(ctx->current_period->streams);
			for (i=0; i<count; i++) {
				GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, i);
				if (a_ds->id != ds->dep_id) continue;
				tile_base_dcd = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_DECODER_CONFIG);
				break;
			}
		}
	}

	if (!force_inband) {
		force_inband = ds->inband_params;
	}
	return gf_filter_pid_get_rfc_6381_codec_string(ds->ipid, szCodec, force_inband, force_sbr, tile_base_dcd, &ds->inband_params);
}

static GF_Err dasher_add_x_attribute(GF_List* list, const char *name, const char *value)
{
	Bool has_attr = GF_FALSE;
	for (u32 i=0; i<gf_list_count(list); i++) {
		GF_XMLAttribute *att = gf_list_get(list, i);
		if (!strcmp(att->name, name)) {
			has_attr = GF_TRUE;
			gf_free(att->value);
			att->value = gf_strdup(value);
		}
	}
	if (!has_attr) {
		GF_XMLAttribute *att = gf_xml_dom_create_attribute(name, value);
		gf_list_add(list, att);
	}
	return GF_OK;
}

static GF_Err dasher_setup_preselection(GF_DasherCtx *ctx, GF_DashStream *ds, GF_FilterPid *pid)
{
	GF_Err e = GF_OK;
	GF_MPD_Period *period = ctx->current_period->period;
	GF_List *cfg_list = NULL;
	GF_MPD_Preselection *p_mpd = NULL;
	const GF_PropertyValue *p = gf_filter_pid_get_property(pid, GF_PROP_PID_PRESELECTION);
	GF_MPD_Descriptor *desc = NULL;
	GF_MPD_GroupLabel *gl = NULL;
	GF_MPD_Label *l = NULL;

	if (!p || !period || !period->preselections) return GF_OK;
	if (!ds->set || !ds->set->representations) return GF_OK;

	// TODO: 
	// For now, we only support the case where the Preselection elements are used when there are more than one presentation within one stream (“fat streams”). In this case, one AdaptationSet can be referenced by multiple Preselection.

	// check if this AdaptationSet is already referenced by existed Preselection element in the MPD
	for (u32 i = 0; i < gf_list_count(period->preselections); i++) {
		p_mpd = (GF_MPD_Preselection*)gf_list_get(period->preselections, i);
		if (!p_mpd || !p_mpd->preselection_components) continue;

		for (u32 j = 0 ; j < gf_list_count(p_mpd->preselection_components); j++) {
			u32 *as_id = (u32*)gf_list_get(p_mpd->preselection_components, j);
			if (as_id && *as_id == ds->as_id) {
				return GF_OK;
			}
		}
	}

	cfg_list = gf_list_new();
	if (!cfg_list) return GF_OUT_OF_MEM;

	e = gf_odf_preselection_cfg_parse(p->value.data.ptr, p->value.data.size, cfg_list);
	if (e) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Could not parse preselection info, %s\n", gf_error_to_string(e)));
		return GF_BAD_PARAM;
	}

	// No preselection info found
	if (gf_list_count(cfg_list) == 0) {
		gf_list_del(cfg_list);
		return GF_OK;
	}

	// For DASH, we add preselection entity at Period level
	for (u32 i = 0; i < gf_list_count(cfg_list); i++) {
		GF_PreselectionConfig *p_cfg = (GF_PreselectionConfig*)gf_list_get(cfg_list, i);
		if (!p_cfg) continue;

		// Preselection id is assigned based on group_id from PreselectionConfig in default, but id shall be unique within one Period
		u32 max_existing_id = 0;
		for (u32 j = 0; j < gf_list_count(period->preselections); j++) {
			GF_MPD_Preselection *existing_p_mpd = (GF_MPD_Preselection*)gf_list_get(period->preselections, j);
			if (existing_p_mpd && existing_p_mpd->id > max_existing_id) {
				max_existing_id = existing_p_mpd->id;
			}
		}
		p_mpd = gf_mpd_preselection_new(p_cfg->group_id > max_existing_id ? p_cfg->group_id : max_existing_id + 1);
		if (!p_mpd) return GF_OUT_OF_MEM;

		// preselection_components
		u32 *comp = (u32*)gf_malloc(sizeof(u32));
		if (!comp) return GF_OUT_OF_MEM;
		*comp = ds->as_id;
		if (!p_mpd->preselection_components) {
			p_mpd->preselection_components = gf_list_new();
			if (!p_mpd->preselection_components) return GF_OUT_OF_MEM;
		}
		gf_list_add(p_mpd->preselection_components, comp);

		if (p_cfg->extended_language) {
			p_mpd->lang = gf_strdup(p_cfg->extended_language);
		}

		if (p_cfg->flags & 0x001000) { // GF_ISOM_PRESELECTION_TAG_PRESENT
			p_mpd->tag = gf_strdup(p_cfg->preselection_tag);
		}

		if (p_cfg->flags & 0x002000) { // GF_ISOM_SELECTION_PRIORITY_PRESENT
			p_mpd->selection_priority = p_cfg->selection_priority;
		}

		if (p_cfg->dialog_gain_present) {
			char tmp[50] = {0};
			if (p_cfg->dialog_gain == 0) {
				tmp[0] = '0';
			} else {
				sprintf(tmp, "%.1f", p_cfg->dialog_gain * 1.0 / PRESELECTION_DIALOG_GAIN_UNIT);
			}
			desc = gf_mpd_descriptor_new(NULL, "tag:dolby.com,2018:dash:audio_dialog_gain:2025", tmp);
			gf_list_add(p_mpd->supplemental_properties, desc);

			if (p_cfg->dialog_gain > 0) {
				desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:role:2011", "enhanced-audio-intelligibility");
				gf_list_add(p_mpd->accessibility, desc);
			}
		}

		for (u32 j = 0; j < gf_list_count(p_cfg->kinds); j++) {
			GF_Kind *kind = (GF_Kind*)gf_list_get(p_cfg->kinds, j);
			if (!kind || !kind->schemeURI) continue;

			if (!strcmp(kind->schemeURI, PRESELECTION_KIND_SCHEME_URI_DASH_URN) && (!strcmp(kind->value, PRESELECTION_KIND_VALUE_DASH_DESCRIPTION) ||
					!strcmp(kind->value, PRESELECTION_KIND_VALUE_DASH_ENHANCED_AUDIO_INTELLIGIBILITY))) {

				desc = gf_mpd_descriptor_new(NULL, kind->schemeURI, PRESELECTION_KIND_VALUE_DASH_ALTERNATE);
				gf_list_add(p_mpd->role, desc);

				// uses urn:mpeg:dash:role:2011 for Accessibility
				desc = gf_mpd_descriptor_new(NULL, kind->schemeURI, kind->value);
				gf_list_add(p_mpd->accessibility, desc);

				if (!strcmp(kind->value, PRESELECTION_KIND_VALUE_DASH_DESCRIPTION)) {
					// Audio description for the visually impaired
					desc = gf_mpd_descriptor_new(NULL, "urn:tva:metadata:cs:AudioPurposeCS:2007", "1");
					gf_list_add(p_mpd->accessibility, desc);
				} else {
					// Audio description for the hearing impaired
					desc = gf_mpd_descriptor_new(NULL, "urn:tva:metadata:cs:AudioPurposeCS:2007", "2");
					gf_list_add(p_mpd->accessibility, desc);
				}
			} else {
				desc = gf_mpd_descriptor_new(NULL, kind->schemeURI, kind->value);
				gf_list_add(p_mpd->role, desc);
			}
		}

		for (u32 j = 0; j < gf_list_count(p_cfg->labels); j++) {
			GF_Label *label = (GF_Label*)gf_list_get(p_cfg->labels, j);

			if (!label)	 continue;
			if (label->is_group_label) {
				gl = gf_mpd_grouplabel_new(label->label_id, label->language, label->label);
				gf_list_add(p_mpd->group_labels, gl);
			} else {
				l = gf_mpd_label_new(label->label_id, label->language, label->label);
				gf_list_add(p_mpd->labels, l);
			}
		}

		gf_list_add(period->preselections, p_mpd);
	}

	// create xml descriptor
	desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:preselection:2016", NULL);
	gf_list_add(ds->set->supplemental_properties, desc);

	gf_odf_preselection_cfg_del(cfg_list);

	return e;
}

static GF_Err dasher_add_dolby_vision_attribute(GF_DasherCtx *ctx, GF_DashStream *ds, Bool force_inband)
{
	GF_FilterPid *pid = ds->ipid;
	const GF_PropertyValue *p, *dovi;
	char supplementalCodecs[RFC6381_CODEC_NAME_SIZE_MAX] = {0};
	char supplementalProfiles[RFC6381_CODEC_NAME_SIZE_MAX] = {0};
	char supplementalForHls[RFC6381_CODEC_NAME_SIZE_MAX + RFC6381_CODEC_NAME_SIZE_MAX] = {0};
	u32 /*subtype=0, */codec_id;

	p = gf_filter_pid_get_property(pid, GF_PROP_PID_CODECID);
	if (!p) return GF_BAD_PARAM;
	codec_id = p->value.uint;

	if (!force_inband) {
		force_inband = ds->inband_params;
	}

	dovi = gf_filter_pid_get_property(pid, GF_PROP_PID_DOLBY_VISION);
	if (!dovi) { // not dolby vision
		return GF_OK;
	}

	GF_BitStream *bs = gf_bs_new(dovi->value.data.ptr, dovi->value.data.size, GF_BITSTREAM_READ);
	GF_DOVIDecoderConfigurationRecord *dvcc = gf_odf_dovi_cfg_read_bs(bs);
	gf_bs_del(bs);
	if (!dvcc) {
		GF_LOG(GF_LOG_DEBUG, GF_LOG_DASH, ("[DAHSER] No config found for Dolby Vision file\n"));
		return GF_BAD_PARAM;
	}

	// According to Dolby Vision streams within the HTTP Live Streaming format version 3.0 and Dolby Vision streams within the MPEG-DASH format version 3.0, add the attributes if needed
	if (!ds->rep->x_attributes) ds->rep->x_attributes = gf_list_new();
	if (!ds->rep->m3u8_x_attributes) ds->rep->m3u8_x_attributes = gf_list_new();

	// cross-compatible Dolby Vision streams should add scte214:supplementalCodecs and scte214:supplementalProfiles for DASH, SUPPLEMENTAL-CODECS for HLS
	// TODO: db2g is not defined in the current Dolby Vision in DASH gudielines,
	if (dvcc->dv_bl_signal_compatibility_id == 1 || dvcc->dv_bl_signal_compatibility_id == 2 || dvcc->dv_bl_signal_compatibility_id == 4) {
		switch (codec_id) {
		case GF_CODECID_HEVC:
			snprintf(supplementalCodecs, RFC6381_CODEC_NAME_SIZE_MAX, "%s.%02u.%02u", gf_4cc_to_str(force_inband ? GF_ISOM_SUBTYPE_DVHE : GF_ISOM_SUBTYPE_DVH1), dvcc->dv_profile, dvcc->dv_level);
			break;
		case GF_CODECID_AVC:
			snprintf(supplementalCodecs, RFC6381_CODEC_NAME_SIZE_MAX, "%s.%02u.%02u", gf_4cc_to_str(force_inband ? GF_ISOM_SUBTYPE_DVAV : GF_ISOM_SUBTYPE_DVA1), dvcc->dv_profile, dvcc->dv_level);
			break;
		case GF_CODECID_AV1:
			snprintf(supplementalCodecs, RFC6381_CODEC_NAME_SIZE_MAX, "%s.%02u.%02u", gf_4cc_to_str(GF_ISOM_SUBTYPE_DAV1), dvcc->dv_profile, dvcc->dv_level);
			break;
		default:
			gf_odf_dovi_cfg_del(dvcc);
			return GF_NOT_SUPPORTED;
		}

		if (dvcc->dv_bl_signal_compatibility_id == 1) {
			snprintf(supplementalProfiles, RFC6381_CODEC_NAME_SIZE_MAX, "db1p");
		} else if (dvcc->dv_bl_signal_compatibility_id == 2) {
			snprintf(supplementalProfiles, RFC6381_CODEC_NAME_SIZE_MAX, "db2g");
 		} else if (dvcc->dv_bl_signal_compatibility_id == 4) {
			if (ds->color_transfer_characteristics == GF_COLOR_TRC_BT2020_10) {
				snprintf(supplementalProfiles, RFC6381_CODEC_NAME_SIZE_MAX, "db4g");
			} else {
				snprintf(supplementalProfiles, RFC6381_CODEC_NAME_SIZE_MAX, "db4h");
			}
		}

		dasher_add_x_attribute(ctx->mpd->x_attributes, "xmlns:scte214", "urn:scte:dash:scte214-extensions");
		dasher_add_x_attribute(ds->rep->x_attributes, "scte214:supplementalCodecs", supplementalCodecs);
		dasher_add_x_attribute(ds->rep->x_attributes, "scte214:supplementalProfiles", supplementalProfiles);

		sprintf(supplementalForHls, "%s/%s", supplementalCodecs, supplementalProfiles);
		dasher_add_x_attribute(ds->rep->m3u8_x_attributes, "SUPPLEMENTAL-CODECS", supplementalForHls);
	}

	// The VIDEO-RANGE attribute must be present as indicated and must match the transfer characteristic of the video base layer based on the Dolby Vision cross-compatibility ID (CCID)
	if (dvcc->dv_bl_signal_compatibility_id == 0 || dvcc->dv_bl_signal_compatibility_id == 1) {
		dasher_add_x_attribute(ds->rep->m3u8_x_attributes, "VIDEO-RANGE", "PQ");
	} else if(dvcc->dv_bl_signal_compatibility_id == 4) {
		dasher_add_x_attribute(ds->rep->m3u8_x_attributes, "VIDEO-RANGE", "HLG");
	}

	// RFC8216 specifies that the value of the REQ-VIDEO-LAYOUT attribute must be set to CH-STEREO for stereoscopic video
	if (dvcc->dv_profile == 20) {
		dasher_add_x_attribute(ds->rep->m3u8_x_attributes, "REQ-VIDEO-LAYOUT", "CH-STEREO");
	}

	gf_odf_dovi_cfg_del(dvcc);

	return GF_OK;
}

static GF_DashStream *get_base_ds(GF_DasherCtx *ctx, GF_DashStream *for_ds)
{
	u32 i, count;
	if (!for_ds->dep_id) return NULL;
	count = gf_list_count(ctx->pids);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->pids, i);
		if (ds->id == for_ds->dep_id)
			return ds;
	}
	return NULL;
}

static void get_canon_urn(bin128 URN, char res[40])
{
	char sres[4];
	u32 i;
	/* Output canonical UUID form */
	gf_strlcpy(res, "", 40);
	for (i=0; i<4; i++) { sprintf(sres, "%02x", URN[i]); gf_strlcat(res, sres, 40); }
	gf_strlcat(res, "-", 40);
	for (i=4; i<6; i++) { sprintf(sres, "%02x", URN[i]); gf_strlcat(res, sres, 40); }
	gf_strlcat(res, "-", 40);
	for (i=6; i<8; i++) { sprintf(sres, "%02x", URN[i]); gf_strlcat(res, sres, 40); }
	gf_strlcat(res, "-", 40);
	for (i=8; i<10; i++) { sprintf(sres, "%02x", URN[i]); gf_strlcat(res, sres, 40); }
	gf_strlcat(res, "-", 40);
	for (i=10; i<16; i++) { sprintf(sres, "%02x", URN[i]); gf_strlcat(res, sres, 40); }
}

// DRM are known to users by their vernacular name even though systems use a different canonical one
static const char *get_drm_kms_name(const char *canURN, Bool vernacular)
{
	if (!stricmp(canURN, "67706163-6365-6E63-6472-6D746F6F6C31")) return "GPAC1.0";
	else if (!stricmp(canURN, "5E629AF5-38DA-4063-8977-97FFBD9902D4")) return "Marlin1.0";
	else if (!stricmp(canURN, "adb41c24-2dbf-4a6d-958b-4457c0d27b95")) return "MediaAccess3.0";
	else if (!stricmp(canURN, "A68129D3-575B-4F1A-9CBA-3223846CF7C3")) return "VideoGuard";
	else if (!stricmp(canURN, "9a04f079-9840-4286-ab92-e65be0885f95")) return vernacular ? "PlayReady" :  "MSPR 2.0";
	else if (!stricmp(canURN, "9a27dd82-fde2-4725-8cbc-4234aa06ec09")) return "VCAS";
	else if (!stricmp(canURN, "F239E769-EFA3-4850-9C16-A903C6932EFB")) return "Adobe";
	else if (!stricmp(canURN, "1f83e1e8-6ee9-4f0d-ba2f-5ec4e3ed1a66")) return "SecureMedia";
	else if (!stricmp(canURN, "644FE7B5-260F-4FAD-949A-0762FFB054B4")) return "CMLA (OMA DRM)";
	else if (!stricmp(canURN, "6a99532d-869f-5922-9a91-113ab7b1e2f3")) return "MobiTVDRM";
	else if (!stricmp(canURN, "35BF197B-530E-42D7-8B65-1B4BF415070F")) return "DivX DRM";
	else if (!stricmp(canURN, "B4413586-C58C-FFB0-94A5-D4896C1AF6C3")) return "VODRM";
	else if (!stricmp(canURN, "edef8ba9-79d6-4ace-a3c8-27dcd51d21ed")) return "Widevine";
	else if (!stricmp(canURN, "80a6be7e-1448-4c37-9e70-d5aebe04c8d2")) return "Irdeto";
	else if (!stricmp(canURN, "dcf4e3e3-62f1-5818-7ba6-0a6fe33ff3dd")) return "CA 1.0, DRM+ 2.0";
	else if (!stricmp(canURN, "45d481cb-8fe0-49c0-ada9-ab2d2455b2f2")) return "CoreCrypt";
	else if (!stricmp(canURN, "616C7469-6361-7374-2D50-726F74656374")) return "altiProtect";
	else if (!stricmp(canURN, "992c46e6-c437-4899-b6a0-50fa91ad0e39")) return "Arris SecureMedia SteelKnot version 1";
	else if (!stricmp(canURN, "1077efec-c0b2-4d02-ace3-3c1e52e2fb4b")) return "cenc initData";
	else if (!stricmp(canURN, "e2719d58-a985-b3c9-781a-b030af78d30e")) return "ClearKey1.0";
	else if (!stricmp(canURN, "94CE86FB-07FF-4F43-ADB8-93D2FA968CA2")) return "Fairplay";
	else if (!stricmp(canURN, "279fe473-512c-48fe-ade8-d176fee6b40f")) return "Arris Titanium";
	else if (!stricmp(canURN, "aa11967f-cc01-4a4a-8e99-c5d3dddfea2d")) return "UDRM";
	return "unknown";
}

static GF_List *dasher_get_content_protection_desc(GF_DasherCtx *ctx, GF_DashStream *ds, GF_MPD_AdaptationSet *for_set)
{
	u32 prot_scheme=0;
	u32 i, count;
	const GF_PropertyValue *p;
	GF_List *res = NULL;
	GF_BitStream *bs_r;

	count = gf_list_count(ctx->current_period->streams);
	bs_r = gf_bs_new((const char *) &count, 1, GF_BITSTREAM_READ);

	for (i=0; i<count; i++) {
		GF_MPD_Descriptor *desc;
		GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, i);
		if (!a_ds->is_encrypted) continue;

		if (for_set) {
			if (a_ds->set != for_set) continue;
			//for now only insert for the stream holding the set
			if (!a_ds->owns_set) continue;
		} else if ((a_ds != ds) && (a_ds->muxed_base != ds) ) {
			continue;
		}

		p = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_PROTECTION_SCHEME_TYPE);
		if (p) prot_scheme = p->value.uint;


#ifndef GPAC_DISABLE_ISOM
		if ((prot_scheme==GF_ISOM_CENC_SCHEME) || (prot_scheme==GF_ISOM_CBC_SCHEME) || (prot_scheme==GF_ISOM_CENS_SCHEME) || (prot_scheme==GF_ISOM_CBCS_SCHEME)
		) {
			char sCan[40];
			const GF_PropertyValue *ki;
			u32 j, nb_pssh;
			Bool add_kid=GF_FALSE;
			GF_XMLAttribute *att;
			char szVal[GF_MAX_PATH];

			ctx->use_cenc = GF_TRUE;

			ki = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_CENC_KEY_INFO);
			if (!ki || !ki->value.data.ptr) {
				continue;
			}

			if (!res) res = gf_list_new();
			desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:mp4protection:2011", gf_4cc_to_str(prot_scheme));
			gf_list_add(res, desc);

			if (ctx->dkid==DASHER_DEFKID_ON) {
				add_kid = GF_TRUE;
			} else if (ctx->dkid==DASHER_DEFKID_AUTO) {
				p = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_CENC_HAS_ROLL);
				if (!p || !p->value.boolean) add_kid = GF_TRUE;
			}

			if (add_kid) {
				get_canon_urn(ki->value.data.ptr + 4, sCan);
				att = gf_xml_dom_create_attribute("cenc:default_KID", sCan);
				if (!desc->x_attributes) desc->x_attributes = gf_list_new();
				gf_list_add(desc->x_attributes, att);
			}

			char *ck_url = ctx->ckurl;
			p = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_CLEARKEY_URI);
			if (p && p->value.string) ck_url = p->value.string;
			if (ck_url) {
				desc = gf_mpd_descriptor_new(NULL, "urn:uuid:e2719d58-a985-b3c9-781a-b030af78d30e", "ClearKey1.0");
				gf_list_add(res, desc);
				GF_XMLNode *ck = gf_xml_dom_node_new("ck", "Laurl");

				if (!desc->x_children) desc->x_children = gf_list_new();
				gf_list_add(desc->x_children, ck);

				GF_XMLNode *val = gf_xml_dom_node_new(NULL, NULL);
				val->type = GF_XML_TEXT_TYPE;
				val->name = gf_strdup(ck_url);
				if (!ck->content) ck->content = gf_list_new();
				gf_list_add(ck->content, val);
				ctx->use_clearkey = GF_TRUE;
			}

			if ((ctx->pssh <= GF_DASH_PSSH_MOOF) || (ctx->pssh == GF_DASH_PSSH_NONE)) {
				continue;
			}
			//(data) binary blob containing (u32)N [(bin128)SystemID(u32)version(u32)KID_count[(bin128)keyID](u32)priv_size(char*priv_size)priv_data]
			p = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_CENC_PSSH);
			if (!p) continue;

			gf_bs_reassign_buffer(bs_r, p->value.data.ptr, p->value.data.size);
			nb_pssh = gf_bs_read_u32(bs_r);

			//add pssh
			for (j=0; j<nb_pssh; j++) {
				u32 pssh_idx;
				bin128 sysID;
				GF_XMLNode *node;
				u32 version, k_count;
				u8 *pssh_data=NULL;
				u32 pssh_len, size_64;
				GF_BitStream *bs_w = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);

				//rewrite PSSH box
				gf_bs_write_u32(bs_w, 0);
				gf_bs_write_u32(bs_w, GF_ISOM_BOX_TYPE_PSSH);

				gf_bs_read_data(bs_r, sysID, 16);
				version = gf_bs_read_u32(bs_r);

				k_count = version ? gf_bs_read_u32(bs_r) : 0;
				gf_bs_write_u8(bs_w, version);
				gf_bs_write_u24(bs_w, 0);
				gf_bs_write_data(bs_w, sysID, 16);
				if (version) {
					gf_bs_write_u32(bs_w, k_count);
					for (j=0; j<k_count; j++) {
						bin128 keyID;
						gf_bs_read_data(bs_r, keyID, 16);
						gf_bs_write_data(bs_w, keyID, 16);
					}
				}
				k_count = gf_bs_read_u32(bs_r);
				gf_bs_write_u32(bs_w, k_count);
				for (pssh_idx=0; pssh_idx<k_count; pssh_idx++) {
					gf_bs_write_u8(bs_w, gf_bs_read_u8(bs_r) );
				}
				pssh_len = (u32) gf_bs_get_position(bs_w);
				gf_bs_seek(bs_w, 0);
				gf_bs_write_u32(bs_w, pssh_len);
				gf_bs_seek(bs_w, pssh_len);
				gf_bs_get_content(bs_w, &pssh_data, &pssh_len);
				gf_bs_del(bs_w);

				get_canon_urn(sysID, sCan);
				desc = gf_mpd_descriptor_new(NULL, NULL, NULL);
				desc->x_children = gf_list_new();
				sprintf(szVal, "urn:uuid:%s", sCan);
				desc->scheme_id_uri = gf_strdup(szVal);
				desc->value = gf_strdup(get_drm_kms_name(sCan, GF_FALSE));
				gf_list_add(res, desc);

				GF_SAFEALLOC(node, GF_XMLNode);
				if (node) {
					GF_XMLNode *pnode;
					node->type = GF_XML_NODE_TYPE;
					node->name = gf_strdup("cenc:pssh");
					node->content = gf_list_new();
					gf_list_add(desc->x_children, node);

					GF_SAFEALLOC(pnode, GF_XMLNode);
					if (pnode) {
						pnode->type = GF_XML_TEXT_TYPE;
						gf_list_add(node->content, pnode);

						size_64 = 2*pssh_len + 3;
						pnode->name = gf_malloc(sizeof(char) * size_64);
						if (pnode->name) {
							size_64 = gf_base64_encode((const char *)pssh_data, pssh_len, (char *)pnode->name, size_64);
							pnode->name[size_64] = 0;
						}
					}
				}

				// License acquisition URL
				{
					char la_url_mem[GF_MAX_PATH] = {0};

					char *la_url = ctx->laurl;
					p = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_LAURL);
					if (p && p->value.string) la_url = p->value.string;
					if (la_url) {
						gf_strlcpy(la_url_mem, la_url, GF_MAX_PATH);
						la_url = la_url_mem;
					}

					while (la_url) {
						Bool last = GF_FALSE;
						char *system_id = NULL;

						// localize end of parsing
						char *end = strchr(la_url, ',');
						if (end) end[0] = 0;
						else { end = la_url + strlen(la_url) + 1; last = GF_TRUE; }

						// check if this is the right system id
						if (la_url[0] == '(') {
							char *next = strchr(la_url, ')');
							if (!next) {
								GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Invalid systemID while parsing license acquisition URL \"%s\" - stop parsing\n", la_url));
								break;
							}

							system_id = la_url+1;
							next[0] = 0;
							la_url = next + 1;
						}
						if (system_id) {
							if (stricmp(get_drm_kms_name(sCan, GF_TRUE), system_id)) {
								la_url = last ? NULL : end+1;
								continue; // not applicable to this system
							}
						}

						if (!la_url || la_url[0] == 0) {
							GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Invalid license acquisition URL \"%s\" - stop parsing\n", la_url));
							break;
						}

						GF_XMLNode *la_node;
						GF_SAFEALLOC(la_node, GF_XMLNode);
						if (la_node) {
							la_node->orig_pos = gf_list_count(desc->x_children);
							GF_XMLAttribute *ns, *lt;
							la_node->type = GF_XML_NODE_TYPE;
							la_node->name = gf_strdup("dashif:Laurl");
							la_node->content = gf_list_new();
							gf_list_add(desc->x_children, la_node);

							la_node->attributes = gf_list_new();
							GF_SAFEALLOC(ns, GF_XMLAttribute);
							ns->name = gf_strdup("xmlns:dashif");
							ns->value = gf_strdup("https://dashif.org/CPS");
							gf_list_add(la_node->attributes, ns);

							GF_SAFEALLOC(lt, GF_XMLAttribute);
							lt->name = gf_strdup("licenseType");
							lt->value = gf_strdup("EME-1.0");
							gf_list_add(la_node->attributes, lt);

							GF_XMLNode *val_node;
							GF_SAFEALLOC(val_node, GF_XMLNode);
							if (val_node) {
								val_node->type = GF_XML_TEXT_TYPE;
								val_node->name = (char*)gf_malloc(strlen(la_url) + 1);
								gf_strlcpy(val_node->name, la_url, strlen(la_url) + 1);
								gf_list_add(la_node->content, val_node);
							}
						}

						la_url = last ? NULL : end+1;
					}
				}

				{
					// Certificate URL (mostly used by FairPlay)
					char cert_url_mem[GF_MAX_PATH] = {0};

					char *cert_url = ctx->certurl;
					p = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_CERTURL);
					if (p && p->value.string) cert_url = p->value.string;
					if (cert_url) {
						gf_strlcpy(cert_url_mem, cert_url, GF_MAX_PATH);
						cert_url = cert_url_mem;
					}

					while (cert_url) {
						Bool last = GF_FALSE;
						char *system_id = NULL;

						// localize end of parsing
						char *end = strchr(cert_url, ',');
						if (end) end[0] = 0;
						else { end = cert_url + strlen(cert_url) + 1; last = GF_TRUE; }

						// check if this is the right system id
						if (cert_url[0] == '(') {
							char *next = strchr(cert_url, ')');
							if (!next) {
								GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Invalid systemID while parsing certificate URL \"%s\" - stop parsing\n", cert_url));
								break;
							}

							system_id = cert_url+1;
							next[0] = 0;
							cert_url = next + 1;
						}
						if (system_id) {
							if (stricmp(get_drm_kms_name(sCan, GF_TRUE), system_id)) {
								cert_url = last ? NULL : end+1;
								continue; // not applicable to this system
							}
						}

						if (!cert_url || cert_url[0] == 0) {
							GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Invalid certificate URL \"%s\" - stop parsing\n", cert_url));
							break;
						}

						GF_XMLNode *cert_node;
						GF_SAFEALLOC(cert_node, GF_XMLNode);
						if (cert_node) {
							cert_node->orig_pos = gf_list_count(desc->x_children);
							GF_XMLAttribute *ns;
							cert_node->type = GF_XML_NODE_TYPE;
							cert_node->name = gf_strdup("dashif:Certurl");
							cert_node->content = gf_list_new();
							gf_list_add(desc->x_children, cert_node);

							cert_node->attributes = gf_list_new();
							GF_SAFEALLOC(ns, GF_XMLAttribute);
							ns->name = gf_strdup("xmlns:dashif");
							ns->value = gf_strdup("https://dashif.org/CPS");
							gf_list_add(cert_node->attributes, ns);

							GF_XMLNode *val_node;
							GF_SAFEALLOC(val_node, GF_XMLNode);
							if (val_node) {
								val_node->type = GF_XML_TEXT_TYPE;
								val_node->name = (char*)gf_malloc(strlen(cert_url) + 1);
								gf_strlcpy(val_node->name, cert_url, strlen(cert_url) + 1);
								gf_list_add(cert_node->content, val_node);
							}
						}

						cert_url = last ? NULL : end+1;
					}
				}

				gf_free(pssh_data);
			}
		} else
#endif // GPAC_DISABLE_ISOM
		{
			if (ctx->do_mpd) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Protection scheme %s has no official DASH mapping, using URI \"urn:gpac:dash:mp4protection:2018\"\n", gf_4cc_to_str(prot_scheme)));
			}
			if (!res) res = gf_list_new();
			desc = gf_mpd_descriptor_new(NULL, "urn:gpac:dash:mp4protection:2018", gf_4cc_to_str(prot_scheme));
			gf_list_add(res, desc);
		}
	}
	gf_bs_del(bs_r);
	return res;
}

static void dasher_get_mime_and_ext(GF_DasherCtx *ctx, GF_DashStream *ds, const char **out_subtype, const char **out_ext)
{
	const char *subtype = NULL;
	const char *mux_ext = NULL;
	const char *cstr;

	if (ctx->muxtype!=DASHER_MUX_AUTO) {
		switch (ctx->muxtype) {
		case DASHER_MUX_ISOM: subtype = "mp4"; mux_ext = "mp4"; break;
		case DASHER_MUX_TS: subtype = "mp2t"; mux_ext = "ts"; break;
		case DASHER_MUX_MKV: subtype = "x-matroska"; mux_ext = "mkv"; break;
		case DASHER_MUX_WEBM: subtype = "webm"; mux_ext = "webm"; break;
		case DASHER_MUX_OGG: subtype = "ogg"; mux_ext = "ogg"; break;
		case DASHER_MUX_RAW:
			cstr = gf_codecid_mime(ds->codec_id);
			if (cstr) {
				subtype = strchr(cstr, '/');
				if (subtype) subtype++;
				else subtype = "raw";
			}
			if (out_ext) {
				cstr = gf_codecid_file_ext(ds->codec_id);
				if (cstr) *out_ext = cstr;
			}
			break;
		}
	} else if (ctx->initext) {
		mux_ext = ctx->initext;
		if (!strcmp(ctx->initext, "ts") || !strcmp(ctx->initext, "m2ts")) {
			subtype = "mp2t";
			ctx->muxtype = DASHER_MUX_TS;
		} else if (!strcmp(ctx->initext, "mkv") || !strcmp(ctx->initext, "mka") || !strcmp(ctx->initext, "mks") || !strcmp(ctx->initext, "mk3d")) {
			subtype = "x-matroska";
			ctx->muxtype = DASHER_MUX_MKV;
		} else if (!strcmp(ctx->initext, "webm") || !strcmp(ctx->initext, "weba")) {
			subtype = "webm";
			ctx->muxtype = DASHER_MUX_WEBM;
		} else if (!strcmp(ctx->initext, "ogg") || !strcmp(ctx->initext, "oga") || !strcmp(ctx->initext, "ogv") || !strcmp(ctx->initext, "spx") || !strcmp(ctx->initext, "oggm") || !strcmp(ctx->initext, "opus")) {
			subtype = "ogg";
			ctx->muxtype = DASHER_MUX_OGG;
		}
		else if (!strcmp(ctx->initext, "null")) {
			mux_ext = "mp4";
			ctx->muxtype = DASHER_MUX_ISOM;
		}
	}
	if (!subtype) subtype = "mp4";
	if (out_subtype) *out_subtype = subtype;
	if (!mux_ext) mux_ext = "mp4";
	if (out_ext) *out_ext = mux_ext;
	//if not muxing in isom, force raw subs
	if (strcmp(subtype, "mp4") && (ds->stream_type==GF_STREAM_TEXT))
		ctx->rawsub = GF_TRUE;

}


static void dasher_update_rep(GF_DasherCtx *ctx, GF_DashStream *ds)
{
	char szCodec[RFC6381_CODEC_NAME_SIZE_MAX];

	//Outputs are not yet connected, derive mime from init segment extension
	if (!ds->rep->mime_type) {
		const char *subtype = NULL;
		dasher_get_mime_and_ext(ctx, ds, &subtype, NULL);

		if (ds->stream_type==GF_STREAM_VISUAL)
			gf_dynstrcat(&ds->rep->mime_type, "video/", NULL);
		else if (ds->stream_type==GF_STREAM_AUDIO)
			gf_dynstrcat(&ds->rep->mime_type, "audio/", NULL);
		else
			gf_dynstrcat(&ds->rep->mime_type, "application/", NULL);

		gf_dynstrcat(&ds->rep->mime_type, subtype, NULL);
	}

	ds->rep->bandwidth = ds->bitrate;
	if (ds->stream_type==GF_STREAM_VISUAL) {
		ds->rep->width = ds->width;
		ds->rep->height = ds->height;

		if (!ds->rep->sar) {
			GF_SAFEALLOC(ds->rep->sar, GF_MPD_Fractional);
		}
		if (ds->rep->sar) {
			ds->rep->sar->num = ds->sar.num;
			ds->rep->sar->den = ds->sar.den;
		}
		if (ds->fps.num && ds->fps.den) {
			if (!ds->rep->framerate) {
				GF_SAFEALLOC(ds->rep->framerate, GF_MPD_Fractional);
			}
			if (ds->rep->framerate) {
				ds->rep->framerate->num = ds->fps.num;
				ds->rep->framerate->den = ds->fps.den;
				gf_media_get_reduced_frame_rate(&ds->rep->framerate->num, &ds->rep->framerate->den);
			}
		}
	}
	else if (ds->stream_type==GF_STREAM_AUDIO) {
		Bool use_cicp = GF_FALSE;
		Bool use_dolbyx = GF_FALSE;
		Bool use_ac4 = GF_FALSE;
		Bool use_dtshd = GF_FALSE;
		Bool use_dtsx = GF_FALSE;
		GF_MPD_Descriptor *desc, *desc_audio=NULL;
		char value[256];
		ds->rep->samplerate = ds->sr;

		if (ds->nb_surround || ds->nb_lfe) use_cicp = GF_TRUE;
		if ((ds->codec_id==GF_CODECID_MHAS) || (ds->codec_id==GF_CODECID_MPHA)) use_cicp = GF_TRUE;
		if ((ds->codec_id==GF_CODECID_DTS_EXPRESS_LBR) || (ds->codec_id==GF_CODECID_DTS_CA) || (ds->codec_id==GF_CODECID_DTS_HD_HR_MASTER)
			|| (ds->codec_id==GF_CODECID_DTS_HD_LOSSLESS)) {
			use_dtshd = GF_TRUE;
		}
		if ((ds->codec_id==GF_CODECID_DTS_X) || (ds->codec_id==GF_CODECID_DTS_Y)) {
			if (ds->ch_layout) use_dtsx = GF_TRUE;
		}

		if ((ds->codec_id==GF_CODECID_AC3) || (ds->codec_id==GF_CODECID_EAC3)) {
			//if regular MPEG-DASH, use CICP, otherwise use Dolby signaling
			if (ctx->profile > GF_DASH_PROFILE_FULL) {
				use_dolbyx = GF_TRUE;
			}
			//ETSI TS 102 366 section I.1.2.1: AC3 and EAC3 should use CICP
			use_cicp = GF_TRUE;
		}
		if (ds->codec_id==GF_CODECID_AC4) {
			use_ac4 = GF_TRUE;
		}
		if (use_dolbyx) {
			u32 chanmap=0;
			if (ds->ch_layout) {
				chanmap = gf_audio_fmt_get_dolby_chanmap_from_layout(ds->ch_layout);
			} else {
				u32 cicp_layout = gf_audio_fmt_get_cicp_layout(ds->nb_ch, ds->nb_surround, ds->nb_lfe);
				chanmap = gf_audio_fmt_get_dolby_chanmap(cicp_layout);
			}
			sprintf(value, "%X", chanmap);
			desc = gf_mpd_descriptor_new(NULL, "tag:dolby.com,2014:dash:audio_channel_configuration:2011", value);
		} else if (use_ac4) {
			// ETSI TS 103 190-2 V1.3.1 (2025-07) G.3.3
			u32 mpeg_scheme_value = gf_audio_get_dolby_channel_config_value_from_mask(ds->ch_mask);
			if (ctx->profile <= GF_DASH_PROFILE_FULL) {
				if (mpeg_scheme_value != 0) {
					sprintf(value, "%d", mpeg_scheme_value);
					desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:mpegB:cicp:ChannelConfiguration", value);
				} else {
					sprintf(value, "%06X", ds->ch_mask);
					desc = gf_mpd_descriptor_new(NULL, "tag:dolby.com,2015:dash:audio_channel_configuration:2015", value);
				}
			} else {
				// To be compatible with both ATSC 3.0 and DVB-DASH, include two AudioChannelConfiguration descriptors
				sprintf(value, "%06X", ds->ch_mask);
				desc = gf_mpd_descriptor_new(NULL, "tag:dolby.com,2015:dash:audio_channel_configuration:2015", value);
				if (mpeg_scheme_value != 0) {
					sprintf(value, "%d", mpeg_scheme_value);
					desc_audio = gf_mpd_descriptor_new(NULL, "urn:mpeg:mpegB:cicp:ChannelConfiguration", value);
				}
			}
		} else if (use_dtshd) {
			sprintf(value, "%d", ds->nb_ch);
			desc = gf_mpd_descriptor_new(NULL, "tag:dts.com,2014:dash:audio_channel_configuration:2012", value);
		} else if (use_dtsx) {
			sprintf(value, LLX, ds->ch_layout);
			desc = gf_mpd_descriptor_new(NULL, "tag:dts.com,2018:uhd:audio_channel_configuration", value);
		} else if (!use_cicp) {
			sprintf(value, "%d", ds->nb_ch);
			desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:23003:3:audio_channel_configuration:2011", value);
		} else {
			u32 val1 = ds->ch_layout ? gf_audio_fmt_get_cicp_from_layout(ds->ch_layout) : 255;
			u32 val2 = gf_audio_fmt_get_cicp_layout(ds->nb_ch, ds->nb_surround, ds->nb_lfe);
			if (val1==255) val1 = val2;

			if (val2 && (val1!=val2)) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Mismatch between channel layout and channels %d/%d.%d, using layout\n", ds->nb_ch, ds->nb_surround, ds->nb_lfe));
			}
			sprintf(value, "%u", val1);
			desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:mpegB:cicp:ChannelConfiguration", value);
		}

		gf_mpd_del_list(ds->rep->audio_channels, gf_mpd_descriptor_free, GF_TRUE);

		gf_list_add(ds->rep->audio_channels, desc);
		if (desc_audio) gf_list_add(ds->rep->audio_channels, desc_audio);

		if (ds->atmos_complexity_type) {
			desc = gf_mpd_descriptor_new(NULL, "tag:dolby.com,2018:dash:EC3_ExtensionType:2018", "JOC");
			gf_list_add(ds->rep->supplemental_properties, desc);

			sprintf(value, "%d", ds->atmos_complexity_type);
			desc = gf_mpd_descriptor_new(NULL, "tag:dolby.com,2018:dash:EC3_ExtensionComplexityIndex:2018", value);
			gf_list_add(ds->rep->supplemental_properties, desc);
		}
		if (use_ac4 && (ds->ac4_content_type == AC4_IMMERSIVE_STEREO || ds->ac4_content_type == AC4_IMMERSIVE_STEREO_ATMOS)) {
			desc = gf_mpd_descriptor_new(NULL, "tag:dolby.com,2016:dash:virtualized_content:2016", "1");
			gf_list_add(ds->rep->supplemental_properties, desc);
		}
	}
	else if (ds->stream_type==GF_STREAM_TEXT) {
		const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_FORCED_SUB);
		if (p && p->value.uint) ds->rep->sub_forced = GF_TRUE;
	}

	if (ctx->from_index <= IDXMODE_MANIFEST) {
		dasher_get_rfc_6381_codec_name(ctx, ds, szCodec, ((ctx->bs_switch==DASHER_BS_SWITCH_INBAND) || (ctx->bs_switch==DASHER_BS_SWITCH_INBAND_PPS)) ? GF_TRUE : GF_FALSE, GF_TRUE);
		if (ds->rep->codecs) gf_free(ds->rep->codecs);
		ds->rep->codecs = gf_strdup(szCodec);

		dasher_add_dolby_vision_attribute(ctx, ds, ((ctx->bs_switch==DASHER_BS_SWITCH_INBAND) || (ctx->bs_switch==DASHER_BS_SWITCH_INBAND_PPS)) ? GF_TRUE : GF_FALSE);
	}

	if (ds->interlaced) ds->rep->scan_type = GF_MPD_SCANTYPE_INTERLACED;
	else {
		//profiles forcing scanType=progressive for progressive
		switch (ctx->profile) {
		case GF_DASH_PROFILE_HBBTV_1_5_ISOBMF_LIVE:
			ds->rep->scan_type = GF_MPD_SCANTYPE_PROGRESSIVE;
			break;
		}
	}

	if (ctx->cp!=GF_DASH_CPMODE_ADAPTATION_SET) {
		gf_mpd_del_list(ds->rep->content_protection, gf_mpd_descriptor_free, 0);
		ds->rep->content_protection = dasher_get_content_protection_desc(ctx, ds, NULL);
	}
}

static void dasher_setup_rep(GF_DasherCtx *ctx, GF_DashStream *ds, u32 *srd_rep_idx)
{
	const GF_PropertyValue *p;

	gf_assert(ds->rep==NULL);
	ds->rep = gf_mpd_representation_new();
	ds->rep->playback.udta = ds;
	ds->rep->discontinuity_id = ds->discontinuity_id;
	if (ds->tci)
		ds->rep->crypto_type = 1;
	else {
		if (!ds->is_encrypted) ds->rep->crypto_type = 0;
		else {
			p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_PROTECTION_SCHEME_TYPE);
			ds->rep->crypto_type = 2;
			if (p && (p->value.uint == GF_4CC('c','e','n','c'))) {
				if ((ctx->muxtype != DASHER_MUX_ISOM) && (ctx->muxtype != DASHER_MUX_AUTO)) {
					ctx->in_error = GF_TRUE;
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] CENC protection cannot be used with non-ISOBMF mux format\n"));
				} else {
					ds->rep->crypto_type = 3;
				}
			} else if (p && (p->value.uint == GF_4CC('s','a','e','s'))) {
				if (ctx->muxtype != DASHER_MUX_TS) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] SAES protection cannot be used with non-MPEG2TS mux format\n"));
					ctx->in_error = GF_TRUE;
				}
			}
		}
	}

	dasher_update_rep(ctx, ds);
	ds->rep->streamtype = ds->stream_type;

	p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_AS_ID);
	//do not reset as id in case of period continuity
	if (p) {
		if (ds->as_id != p->value.uint) {
			if (ds->period_continuity_id) gf_free(ds->period_continuity_id);
			ds->period_continuity_id = NULL;
		}
		ds->as_id = p->value.uint;
	}

	p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_REP_ID);
	if (p) {
		if (ds->rep_id) gf_free(ds->rep_id);

		if (!ds->tile_base && (ds->srd.w || ds->srd.z) && !ctx->sseg && !ctx->sfile) {
			char *rep_name = gf_malloc(sizeof(char) * (strlen(p->value.string) + 15) );
			sprintf(rep_name, "%s_%d", p->value.string, *srd_rep_idx);
			ds->rep_id = rep_name;
			(*srd_rep_idx) ++;
		} else {
			ds->rep_id = gf_strdup(p->value.string);
		}

	} else if (!ds->rep_id) {
		char szRepID[20];
		sprintf(szRepID, "%d", 1 + gf_list_find(ctx->pids, ds));
		ds->rep_id = gf_strdup(szRepID);
	}
	ds->rep->id = gf_strdup(ds->rep_id);

	p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_HLS_EXT_MASTER);
	if (p) {
		ds->rep->nb_hls_master_tags = p->value.string_list.nb_items;
		ds->rep->hls_master_tags = (const char **) p->value.string_list.vals;
	}
	p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_HLS_EXT_VARIANT);
	if (p) {
		ds->rep->nb_hls_variant_tags = p->value.string_list.nb_items;
		ds->rep->hls_variant_tags = (const char **) p->value.string_list.vals;
	}

	p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_URL);
	if (p && ctx->do_index) {
		char *dst = gf_filter_pid_get_destination(ctx->opid);
		if (dst) {
			char *opath=NULL, *ipath=NULL;
			if (gf_url_is_relative(p->value.string) && (p->value.string[0]!='.'))
				gf_dynstrcat(&opath, "./", NULL);
			gf_dynstrcat(&opath, p->value.string, NULL);

			//if dst is gfio, use resource url for concatenation otherwise we would create a non-existing source gfio
			if (!strncmp(dst, "gfio://", 7)) {
				const char *path = gf_fileio_resource_url(gf_fileio_from_url(dst));
				if (path) {
					if (ipath) gf_free(ipath);
					ipath = gf_strdup(path);
				}
			}
			if (!ipath) {
				if (gf_url_is_relative(dst) && (dst[0]!='.'))
					gf_dynstrcat(&ipath, "./", NULL);
				gf_dynstrcat(&ipath, dst, NULL);
			}
			ds->rep->res_url = gf_url_concatenate_parent(ipath, opath);
			gf_free(ipath);
			gf_free(opath);
		} else {
			ds->rep->res_url = gf_strdup(p->value.string);
		}
		if (dst) gf_free(dst);
		p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_ID);
		ds->rep->trackID = p ? p->value.uint : 0;

		// GHIX (=XML GHI)
		if (ctx->do_index==2) {
			if (!ds->rep->x_children) ds->rep->x_children = gf_list_new();
			u32 idx=0;
			char *obuf=NULL;
			u32 obuf_alloc = 0;
			while (1) {
				u32 p4cc;
				const char *pname;
				p = gf_filter_pid_enum_properties(ds->ipid, &idx, &p4cc, &pname);
				if (!p) break;
				switch (p4cc) {
				case GF_PROP_PID_ID:
				case GF_PROP_PID_URL:
				case GF_PROP_PID_FILEPATH:
				case GF_PROP_PID_FILE_EXT:
				case GF_PROP_PID_FILE_CACHED:
				case GF_PROP_PID_DOWN_SIZE:
				case GF_PROP_PID_DOWNLOAD_SESSION:
				case GF_PROP_PID_TRACK_NUM:
				case GF_PROP_PID_MEDIA_DATA_SIZE:
				case GF_PROP_PID_MAX_FRAME_SIZE:
				case GF_PROP_PID_AVG_FRAME_SIZE:
				case GF_PROP_PID_MAX_TS_DELTA:
				case GF_PROP_PID_CONSTANT_DURATION:
				case GF_PROP_PID_PLAYBACK_MODE:
				case GF_PROP_PID_CHAP_TIMES:
				case GF_PROP_PID_CHAP_NAMES:
				case GF_PROP_PID_ISOM_UDTA:
				case GF_PROP_PID_SEI_LOADED:
					continue;
				case GF_PROP_PID_DECODER_CONFIG_ENHANCEMENT:
					//for text streams, only used for SDP config by tx3g and we don't need it
					if (ds->stream_type==GF_STREAM_TEXT)
						continue;
				default:
					break;
				}
				if (p->type == GF_PROP_POINTER) continue;

				GF_XMLNode *prop = gf_xml_dom_node_new(NULL, "prop");
				prop->attributes = gf_list_new();
				gf_list_add(ds->rep->x_children,  prop);
				prop->orig_pos = -1;
				GF_XMLAttribute *att;
				if (p4cc) {
					att = gf_xml_dom_create_attribute("type", gf_props_4cc_get_name(p4cc));
					gf_list_add(prop->attributes, att);
				} else {
					att = gf_xml_dom_create_attribute("name", pname);
					gf_list_add(prop->attributes, att);
					att = gf_xml_dom_create_attribute("ptype", gf_props_get_type_name(p->type));
					gf_list_add(prop->attributes, att);
				}
				char szDump[GF_PROP_DUMP_ARG_SIZE];
				u32 res, obuf_size, j;
				char *cdata=NULL;

				switch (p->type) {
				case GF_PROP_DATA:
				case GF_PROP_DATA_NO_COPY:
				case GF_PROP_CONST_DATA:
					obuf_size = p->value.data.size*3;
					if (obuf_size>obuf_alloc) {
						obuf = gf_realloc(obuf, sizeof(char)*obuf_size);
						obuf_alloc = obuf_size;
					}
					res = gf_base64_encode(p->value.data.ptr, p->value.data.size, obuf, obuf_size);
					obuf[res] = 0;
					att = gf_xml_dom_create_attribute("value", obuf);
					gf_list_add(prop->attributes, att);
					break;
				case GF_PROP_STRING_LIST:
					for (j=0; j<p->value.string_list.nb_items; j++) {
						gf_dynstrcat( &cdata, p->value.string_list.vals[j], ",");
					}
					j = (u32) (strlen(cdata)+1);
					obuf_size = j*3;
					if (obuf_size>obuf_alloc) {
						obuf = gf_realloc(obuf, sizeof(char)*obuf_size);
						obuf_alloc = obuf_size;
					}
					res = gf_base64_encode(cdata, j, obuf, obuf_size);
					obuf[res] = 0;
					att = gf_xml_dom_create_attribute("value", obuf);
					gf_list_add(prop->attributes, att);
					gf_free(cdata);
					break;
				default:
					att = gf_xml_dom_create_attribute("value", gf_props_dump(p4cc, p, szDump, GF_PROP_DUMP_NO_REDUCE));
					gf_list_add(prop->attributes, att);
					break;
				}
			}
			if (obuf) gf_free(obuf);
		}
	}
}

static Bool dasher_same_roles(GF_DashStream *ds1, GF_DashStream *ds2)
{
	const GF_PropStringList *slist;
	if (ds1->p_role && ds2->p_role) {
		if (gf_props_equal(ds1->p_role, ds2->p_role)) return GF_TRUE;
	}
	if (!ds1->p_role && !ds2->p_role)
		return GF_TRUE;

	//special case, if one is set and the other is not, compare with "main" role
	slist = ds2->p_role ?  &ds2->p_role->value.string_list : &ds1->p_role->value.string_list;
	if (slist->nb_items==1) {
		if (!strcmp(slist->vals[0], "main")) return GF_TRUE;
	}
	return GF_FALSE;
}

static u32 dasher_get_next_as_id(GF_DasherCtx *ctx)
{
	u32 check_id = 1;
	u32 i, count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (ds->as_id == check_id) {
			check_id++;
			i = -1;
			continue;
		}
	}
	return check_id;
}

static Bool dasher_same_adaptation_set(GF_DasherCtx *ctx, GF_DashStream *ds, GF_DashStream *ds_test)
{
	const char *lang1, *lang2;
	const GF_PropertyValue *p1, *p2;

	//in all forward mode we don't rewrite the manifest, make each source file a single adaptation set
	if (ctx->forward_mode==DASHER_FWD_ALL)
		return GF_FALSE;

	//muxed representations
	if (ds_test->muxed_base) {
		if (ds_test->muxed_base == ds)
			return GF_TRUE;
		//if muxed base rep has been registered with this AdaptationSet, also register this stream
		if (gf_list_find(ds->set->representations, ds_test->muxed_base->rep)>=0)
			return GF_TRUE;
	}

	//otherwise we have to be of same type
	if (ds->stream_type != ds_test->stream_type) return GF_FALSE;

	//not the same roles
	if (!dasher_same_roles(ds, ds_test)) return GF_FALSE;

	//avoid text streams with no roles and same language to be in the same AS
	if (ds->stream_type==GF_STREAM_TEXT) {
		if (ds->codec_id==ds_test->codec_id) return GF_FALSE;
	}

	//intra-only trick mode belongs to a separate AS
	if ((ds->stream_type == GF_STREAM_VISUAL) && (ds->sync_points_type != ds_test->sync_points_type)) {
		//assign trickmode as id for dashif
		if (ds_test->sync_points_type == DASHER_SYNC_NONE) {
			if (!ds->as_id) ds->as_id = dasher_get_next_as_id(ctx);
			ds_test->sync_as_id = ds->as_id;
		}
		else if (ds->sync_points_type == DASHER_SYNC_NONE) {
			if (!ds_test->as_id) ds_test->as_id = dasher_get_next_as_id(ctx);
			ds->sync_as_id = ds_test->as_id;
		}
		return GF_FALSE;
	}

	/* if two inputs don't have the same (number and value) as_desc they don't belong to the same AdaptationSet
	   (use c_as_desc for AdaptationSet descriptors common to all inputs in an AS) */
	if (!ds->p_as_desc && ds_test->p_as_desc)
		return GF_FALSE;
	if (ds->p_as_desc && !ds_test->p_as_desc)
		return GF_FALSE;
	if (ds->p_as_desc && ! gf_props_equal(ds->p_as_desc, ds_test->p_as_desc))
		return GF_FALSE;

	//need same AS ID if specified
	if (ds->as_id && ds_test->as_id &&(ds->as_id != ds_test->as_id) )
		return GF_FALSE;

	//need same dash duration if aligned
	if (ctx->align) {
		if ((u64) ds->dash_dur.num * ds_test->dash_dur.den != (u64) ds_test->dash_dur.num * ds->dash_dur.den) return GF_FALSE;
	}

	//if one of the pid is marked with period resume and the other is not, one is a spliced media the other no
	//cf flist filter
	p1 = gf_filter_pid_get_property_str(ds->ipid, "period_resume");
	p2 = gf_filter_pid_get_property_str(ds_test->ipid, "period_resume");
	if ((!p1 && p2) || (p1 && !p2) || (p1 && gf_props_equal(p1, p2)))
		return GF_FALSE;

	u32 ow = 1, oh = 1, ow_t = 1, oh_t = 1;
	if (!ds->dep_id && !ds_test->dep_id) {
		const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_ORIG_SIZE);
		if (p) {
			ow = p->value.vec2i.x;
			oh = p->value.vec2i.y;
		}
		p = gf_filter_pid_get_property(ds_test->ipid, GF_PROP_PID_ORIG_SIZE);
		if (p) {
			ow_t = p->value.vec2i.x;
			oh_t = p->value.vec2i.y;
		}
	}

	if (ow_t * ds->srd.x != ow * ds_test->srd.x) return GF_FALSE;
	if (oh_t * ds->srd.y != oh * ds_test->srd.y) return GF_FALSE;
	if (ow_t * ds->srd.z != ow * ds_test->srd.z) return GF_FALSE;
	if (oh_t * ds->srd.w != oh * ds_test->srd.w) return GF_FALSE;

	if (ds->view_id != ds_test->view_id) return GF_FALSE;
	//according to DASH spec mixing interlaced and progressive is OK
	//if (ds->interlaced != ds_test->interlaced) return GF_FALSE;
	if (ds->nb_ch != ds_test->nb_ch) return GF_FALSE;

	//if ec-3, treat Dolby Atmos as a unique channel configuration, even though its channel configuration value matches either 5.1 or 7.1 content (EC-3 Online Delivery Kit v1.6)
	if (ds->codec_id==GF_CODECID_EAC3 && ds_test->codec_id==GF_CODECID_EAC3) {
		if (ds->atmos_complexity_type != ds_test->atmos_complexity_type) return GF_FALSE;
	}

	lang1 = ds->lang ? ds->lang : "und";
	lang2 = ds_test->lang ? ds_test->lang : "und";
	if (strcmp(lang1, lang2)) return GF_FALSE;

	if (ds->stream_type==GF_STREAM_VISUAL) {
		u32 w, h, tw, th;
		if (ctx->no_sar) {
			w = ds->width;
			h = ds->height;
			tw = ds_test->width;
			th = ds_test->height;
		} else {
			w = ds->width * ds->sar.num;
			h = ds->height * ds->sar.den;
			tw = ds_test->width * ds_test->sar.num;
			th = ds_test->height * ds_test->sar.den;
		}

		//not the same aspect ratio
		if (w * th != h * tw)
			return GF_FALSE;
	} else if (ds->stream_type==GF_STREAM_AUDIO) {
		if (!ctx->mix_codecs && (ds->codec_id != ds_test->codec_id) )
			return GF_FALSE;
		//we allow mix of channels config
	} else {
		if (!ctx->mix_codecs && strcmp(ds->rep->codecs, ds_test->rep->codecs)) return GF_FALSE;
		return GF_TRUE;
	}
	//ok, we are video or audio with mixed codecs
	if (ctx->mix_codecs) return GF_TRUE;
	//we need dependencies, unless SRD case
	if (!ds_test->srd.z && !ds_test->srd.w) {
		if (ds_test->dep_id && (ds_test->src_id==ds->src_id) && gf_list_find(ds->complementary_streams, ds_test) < 0) {
			return GF_FALSE;
		}
	}
	//we should be good
	return GF_TRUE;
}

static void dasher_add_descriptors(GF_List **p_dst_list, const GF_PropertyValue *desc_val)
{
	u32 j, count;
	GF_List *dst_list;
	if (!desc_val) return;
	if (desc_val->type != GF_PROP_STRING_LIST) return;
	count = desc_val->value.string_list.nb_items;
	if (!count) return;
	if ( ! (*p_dst_list)) *p_dst_list = gf_list_new();
	dst_list = *p_dst_list;
	for (j=0; j<count; j++) {
		char *desc = desc_val->value.string_list.vals[j];
		if (desc[0] == '<') {
			GF_XMLNode *d;
			GF_SAFEALLOC(d, GF_XMLNode);
			if (d) {
				d->type = GF_XML_TEXT_TYPE;
				d->name = gf_strdup(desc);
				gf_list_add(dst_list, d);
			}
		} else {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Invalid descriptor %s, expecting '<' as first character\n", desc));
		}
	}
}

static void dasher_add_inband_event(GF_DashStream *ds, GF_PropStringList *event_list)
{
	//inband events syntax: expecting triplets {scheme_id_uri,value,stream_type} separated by '@'
	for (u32 i=0; i<event_list->nb_items; ++i) {
		char *sep1 = strchr(event_list->vals[i], '@');
		if (!sep1) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Invalid inband events syntax: missing first '@' separator in \"%s\" - ignoring\n", event_list->vals[i]));
			continue;
		}
		char *sep2 = strchr(sep1+1, '@');
		if (!sep2) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Invalid inband events syntax: missing second '@' separator in \"%s\"\n", event_list->vals[i]));
			continue;
		}
		sep1[0] = 0;
		sep2[0] = 0;

		u32 stream_type = 0;
		if (!strcmp(sep2+1, "audio")) stream_type = GF_STREAM_AUDIO;
		else if (!strcmp(sep2+1, "video")) stream_type = GF_STREAM_VISUAL;
		else if (!strcmp(sep2+1, "text")) stream_type = GF_STREAM_TEXT;
		else if (!strcmp(sep2+1, "0")) stream_type = 0;
		else {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Invalid inband events syntax: unrecognized stream type \"%s\", use \"audio\", \"video\", \"text\", or \"all\". Inferring \"all\"\n", sep2+1));
			stream_type = 0; //all streams
		}

		if (!stream_type || ds->stream_type == stream_type) {
			GF_MPD_Inband_Event *event;
			GF_SAFEALLOC(event, GF_MPD_Inband_Event);
			if (!event) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Can't allocate inband event\n"));
				return;
			}
			event->scheme_id_uri = gf_strdup(event_list->vals[i]);
			event->value = gf_strdup(sep1+1);
			GF_LOG(GF_LOG_DEBUG, GF_LOG_DASH, ("[Dasher] inserting inband event with scheme: %s and value: %s\n", event->scheme_id_uri, event->value))
			gf_list_add(ds->set->inband_event, event);
		}
	}
}

static void dasher_setup_set_defaults(GF_DasherCtx *ctx, GF_MPD_AdaptationSet *set)
{
	u32 i, count;
	Bool main_role_set = GF_FALSE;
	//by default setup alignment
	if (ctx->sseg) set->subsegment_alignment = ctx->align;
	else set->segment_alignment = ctx->align;

	//startWithSAP is set when the first packet comes in

	//the rest depends on the various profiles/iop, to check
	count = gf_list_count(set->representations);
	for (i=0; i<count; i++) {
		GF_MPD_Representation *rep = gf_list_get(set->representations, i);
		GF_DashStream *ds = rep->playback.udta;

		if (set->max_width < ds->width) set->max_width = ds->width;
		if (set->max_height < ds->height) set->max_height = ds->height;
/*		if (set->max_bandwidth < ds->rep->bandwidth) set->max_bandwidth = ds->rep->bandwidth;
		if (set->max_framerate * ds->fps.den < ds->fps.num) set->max_framerate = (u32) (ds->fps.num / ds->fps.den);
*/

		/*set trick mode*/
		if (set->intra_only && (ds->stream_type==GF_STREAM_VISUAL)) {
			char value[256];
			GF_MPD_Descriptor* desc;
			sprintf(value, "%d", ds->sync_as_id);
			desc = gf_mpd_descriptor_new(NULL, "http://dashif.org/guidelines/trickmode", value);
			gf_list_add(set->essential_properties, desc);
		}
		/*set role*/
		Bool has_sub_forced=GF_FALSE;
		if (ds->p_role) {
			u32 j, role_count;
			role_count = ds->p_role->value.string_list.nb_items;
			for (j=0; j<role_count; j++) {
				char *role = ds->p_role->value.string_list.vals[j];
				GF_MPD_Descriptor *desc=NULL;
				char *uri=NULL;
				//all roles defined by dash 5th edition
				if (!strcmp(role, "caption") || !strcmp(role, "subtitle") || !strcmp(role, "main")
				    || !strcmp(role, "alternate") || !strcmp(role, "supplementary") || !strcmp(role, "commentary")
				    || !strcmp(role, "dub") || !strcmp(role, "description") || !strcmp(role, "sign")
					 || !strcmp(role, "metadata") || !strcmp(role, "enhanced-audio-inteligibility")
					 || !strcmp(role, "emergency") || !strcmp(role, "forced-subtitle")
					 || !strcmp(role, "easyreader") || !strcmp(role, "karaoke")
				) {
					uri = "urn:mpeg:dash:role:2011";
					if (!strcmp(role, "main")) main_role_set = GF_TRUE;
					if (!strcmp(role, "forced-subtitle")) has_sub_forced = GF_TRUE;
				} else {
					char *sep = strrchr(role, ':');
					if (sep) {
						sep[0] = 0;
						desc = gf_mpd_descriptor_new(NULL, role, sep+1);
						sep[0] = ':';
					} else {
						GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Unrecognized role %s - using GPAC urn for schemaID\n", role));
						uri = "urn:gpac:dash:role:2013";
					}
				}
				if (!desc)
					desc = gf_mpd_descriptor_new(NULL, uri, role);

				gf_list_add(set->role, desc);
			}
		}
		if (!has_sub_forced && ds->rep->sub_forced) {
			GF_MPD_Descriptor *desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:role:2011", "forced-subtitle");
			gf_list_add(set->role, desc);
		}
		//set SRD
		if (!i && ds->srd.z && ds->srd.w) {
			char value[256];
			GF_MPD_Descriptor *desc;
			if (ds->dep_id) {
				sprintf(value, "1,%d,%d,%d,%d", ds->srd.x, ds->srd.y, ds->srd.z, ds->srd.w);
			} else {
				if (ds->tile_base) {
					sprintf(value, "1,0,0,0,0,%d,%d", ds->srd.z, ds->srd.w);
				} else {
					const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_SRD_REF);
					if (p) {
						sprintf(value, "1,%d,%d,%d,%d,%d,%d", ds->srd.x, ds->srd.y, ds->srd.z, ds->srd.w, p->value.vec2i.x, p->value.vec2i.y);
					} else {
						sprintf(value, "1,%d,%d,%d,%d", ds->srd.x, ds->srd.y, ds->srd.z, ds->srd.w);
					}
				}
			}
			desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:srd:2014", value);
			gf_list_add(ds->tile_base ? set->essential_properties : set->supplemental_properties, desc);

			if (!ds->dep_id && !ds->tile_base && (ds->codec_id==GF_CODECID_HEVC)) {
				desc = gf_mpd_descriptor_new(NULL, "urn:gpac:video:merge:2023", "1");
				gf_list_add(set->supplemental_properties, desc);
			}
		}

		// ETSI TS 103 285 v1.4.1 - 5.2.5 Colour format and transfer characteristics signalling
		// TODO: add "urn:dvb:dash:profile:dvb-dash:2017" to profiles_string
		char value[256];
		GF_MPD_Descriptor* desc;
		if (ds->color_primaries > GF_COLOR_PRIM_UNSPECIFIED){
			sprintf(value, "%d", ds->color_primaries);
			desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:mpegB:cicp:ColourPrimaries", value);
			gf_list_add(set->essential_properties, desc);
		}
		if (ds->color_transfer_characteristics > GF_COLOR_TRC_UNSPECIFIED){
			sprintf(value, "%d", ds->color_transfer_characteristics);
				desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:mpegB:cicp:TransferCharacteristics", value);
				gf_list_add(set->essential_properties, desc);
		}
		if (ds->color_matrix > GF_COLOR_MX_UNSPECIFIED){
			sprintf(value, "%d", ds->color_matrix);
			desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:mpegB:cicp:MatrixCoefficients", value);
			gf_list_add(set->essential_properties, desc);

		}
		if (ds->color_transfer_characteristics_alt > GF_COLOR_TRC_UNSPECIFIED){
				sprintf(value, "%d", ds->color_transfer_characteristics_alt);
				desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:mpegB:cicp:TransferCharacteristics", value);
				gf_list_add(set->supplemental_properties, desc);
		}

		// add AudioPurposeCS for AC-4 in broadcast profiles
		if ((ds->codec_id == GF_CODECID_AC4) && (ctx->profile > GF_DASH_PROFILE_FULL)) {
			desc = NULL;
			if (ds->ac4_content_classifier == 2) { // visually impaired
				desc = gf_mpd_descriptor_new(NULL, "urn:tva:metadata:cs:AudioPurposeCS:2007", "1");
			} else if (ds->ac4_content_classifier == 3) { // hearing impaired
				desc = gf_mpd_descriptor_new(NULL, "urn:tva:metadata:cs:AudioPurposeCS:2007", "2");
			}
			if (desc) gf_list_add(set->accessibility, desc);
		}

		//add custom inband event in manifest
		dasher_add_inband_event(ds, &ctx->inband_event);
	}
	if (ctx->check_main_role && !main_role_set) {
		GF_MPD_Descriptor *desc;
		desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:role:2011", "main");
		gf_list_add(set->role, desc);
	}
}

static void rewrite_dep_ids(GF_DasherCtx *ctx, GF_DashStream *base_ds)
{
	u32 i, count = gf_list_count(ctx->pids);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->pids, i);
		if (ds->src_id != base_ds->src_id) continue;
		if (!ds->dep_id || !ds->rep) continue;
		if (ds->dep_id != base_ds->id) continue;

		ds->tile_dep_id_merged = GF_TRUE;
		if (ds->rep->dependency_id) gf_free(ds->rep->dependency_id);
		ds->rep->dependency_id = gf_strdup(base_ds->merged_tile_dep->rep->id);
	}
}

static void dasher_check_bitstream_switching(GF_DasherCtx *ctx, GF_MPD_AdaptationSet *set)
{
	u32 i, j, count;
	Bool use_inband = ((ctx->bs_switch==DASHER_BS_SWITCH_INBAND) || (ctx->bs_switch==DASHER_BS_SWITCH_INBAND_PPS) || (ctx->bs_switch==DASHER_BS_SWITCH_BOTH)) ? GF_TRUE : GF_FALSE;
	Bool use_multi = (ctx->bs_switch==DASHER_BS_SWITCH_MULTI) ? GF_TRUE : GF_FALSE;
	GF_MPD_Representation *base_rep = gf_list_get(set->representations, 0);
	GF_DashStream *base_ds;

	switch (ctx->muxtype) {
	case DASHER_MUX_TS:
	case DASHER_MUX_OGG:
	case DASHER_MUX_RAW:
		set->bitstream_switching = GF_TRUE;
		return;
	//other formats use an init segment
	default:
		break;
	}

	if (ctx->bs_switch==DASHER_BS_SWITCH_OFF) return;
	if (!base_rep) return;
	base_ds = base_rep->playback.udta;

	count = gf_list_count(set->representations);
	if (count==1) {
		if (ctx->bs_switch==DASHER_BS_SWITCH_FORCE) set->bitstream_switching=GF_TRUE;
		else if (use_inband) {
			base_ds->inband_params = ctx->bs_switch==DASHER_BS_SWITCH_BOTH ? 3 : 1;
			if (base_ds->codec_id==GF_CODECID_VVC && ctx->bs_switch==DASHER_BS_SWITCH_INBAND_PPS)
				base_ds->inband_params = 2;
		}
		return;
	}

	for (i=1; i<count; i++) {
		GF_MPD_Representation *rep = gf_list_get(set->representations, i);
		GF_DashStream *ds = rep->playback.udta;
		//same codec ID
		if (ds->codec_id == base_ds->codec_id) {
			//we will use inband params, so bs switching is OK
			if (use_inband || use_multi) continue;
			//we have deps, cannot use bitstream switching except for merged tile base
			if (ds->dep_id) {
				if (ds->codec_id==GF_CODECID_HEVC_TILES) {
					u32 id;
					GF_DashStream *tile_base = get_base_ds(ctx, ds);
					if (!tile_base) return;
					id = tile_base->merged_tile_dep ? tile_base->merged_tile_dep->id : tile_base->id;
					if (base_ds->dep_id==id) continue;
				}
				return;
			}
			//we consider we can switch in non-inband only if we have same CRC for the decoder config
			if (base_ds->dsi_crc == ds->dsi_crc) continue;
			//not the same config, no BS switching
			return;
		}
		//dependencies / different codec IDs, cannot use bitstream switching
		return;
	}
	//ok we can use BS switching, ensure we use the same timescale for every stream
	set->bitstream_switching = GF_TRUE;

	for (i=0; i<count; i++) {
		GF_MPD_Representation *rep = gf_list_get(set->representations, i);
		GF_DashStream *ds = rep->playback.udta;
		if (base_ds->tile_base && ds->tile_base && (base_ds != ds) ) {
			ds->merged_tile_dep = base_ds;
			if (ds->rep) {
				gf_list_rem(set->representations, i);
				i--;
				count--;
				gf_mpd_representation_free(ds->rep);
				ds->rep = NULL;
				//switch dependencyID of all reps depending on this one to the new base
				rewrite_dep_ids(ctx, ds);
				//and ignore this rep while flushing segments
				base_ds->nb_rep--;
			}
		}
		for (j=i+1; j<count; j++) {
			GF_DashStream *a_ds;
			rep = gf_list_get(set->representations, j);
			a_ds = rep->playback.udta;
			if (a_ds->stream_type != ds->stream_type) continue;
			if (a_ds->timescale != ds->timescale)
				a_ds->force_timescale = ds->timescale;
		}
	}
}

GF_Err gf_cryptfout_push_key(GF_Filter *filter, bin128 *key, bin128 *IV);

enum
{
	//init segment valid
	DASH_INITSEG_PRESENT=0,
	//no init segment for given format
	DASH_INITSEG_NONE,
	//init segment for given format but skipped due to bitstream switching constraints
	DASH_INITSEG_SKIP
};

static void dasher_open_destination(GF_Filter *filter, GF_DasherCtx *ctx, GF_MPD_Representation *rep, const char *szInitURL, u32 trash_init)
{
	GF_Err e;
	Bool has_frag=GF_FALSE;
	Bool has_subs=GF_FALSE;
	Bool has_strun=GF_FALSE;
	Bool has_vodcache=GF_FALSE;
	Bool has_cmaf=GF_FALSE;
	Bool has_psshs=GF_FALSE;
	const GF_PropertyValue *p;
	char sep_args = gf_filter_get_sep(filter, GF_FS_SEP_ARGS);
	char sep_name = gf_filter_get_sep(filter, GF_FS_SEP_NAME);
	const char *dst_args, *trailer_args=NULL, *dst_forced=NULL;
	char *szDST = NULL;
	char szSRC[100];

	if (ctx->sigfrag || ctx->gencues || ctx->do_index)
		return;

	GF_DashStream *ds = rep->playback.udta;
	if (ds->muxed_base) return;

	switch (ctx->from_index) {
	case IDXMODE_MANIFEST:
	case IDXMODE_CHILD:
		if (trash_init==DASH_INITSEG_NONE) return;
		trash_init = DASH_INITSEG_SKIP;
		break;
	case IDXMODE_ALL:
		if (trash_init==DASH_INITSEG_NONE) return;
		break;
	case IDXMODE_INIT:
		if (trash_init==DASH_INITSEG_NONE) return;
		p = gf_filter_pid_get_property_str(ds->ipid, "idx_out");
		if (p) dst_forced = p->value.string;
		break;
	}

	ctx->check_connections = GF_TRUE;
	if (dst_forced) {
		gf_dynstrcat(&szDST, dst_forced, NULL);
		szInitURL = dst_forced; //for logs
	}
	else if (ctx->out_path) {
		char *rel = NULL;
		if (ctx->do_m3u8 && ds->hls_vp_name) {
			char *tmp = gf_url_concatenate(ctx->out_path, ds->hls_vp_name);
			if (tmp) {
				rel = gf_url_concatenate(tmp, szInitURL);
				gf_free(tmp);
			}
		}
		if (!rel)
			rel = gf_url_concatenate(ctx->out_path, szInitURL);
		if (rel) {
			szDST = rel;
		}
	}
	else
		gf_dynstrcat(&szDST, szInitURL, NULL);


	if (ds->tci) {
		char *tmp = szDST;
		szDST = NULL;
		gf_dynstrcat(&szDST, "gcryp://", NULL);
		gf_dynstrcat(&szDST, tmp, NULL);
		gf_free(tmp);
	}
	u32 dst_len = (u32) strlen(szDST);

	sprintf(szSRC, "%cgfopt", sep_args);
	gf_dynstrcat(&szDST, szSRC, NULL);

	dst_args = gf_filter_get_dst_args(filter);
	if (dst_args) {
		char szKey[20], *sep;
		sprintf(szSRC, "%c", sep_args);
		gf_dynstrcat(&szDST, szSRC, NULL);

		gf_dynstrcat(&szDST, dst_args, NULL);
		sprintf(szKey, "%c%c", sep_args, sep_args);
		sep = strstr(szDST, szKey);
		if (sep) {
			sep[0] = 0;
			trailer_args = strstr(dst_args, szKey);
		}
		//remove trailing argument separator
		u32 dlen = (u32) strlen(szDST);
		while (dlen && (szDST[dlen-1] == sep_args)) {
			szDST[dlen-1] = 0;
			dlen--;
		}

		//look for frag arg
		sprintf(szKey, "%cfrag", sep_args);
		if (strstr(dst_args, szKey)) has_frag = GF_TRUE;
		else {
			sprintf(szKey, "%csfrag", sep_args);
			if (strstr(dst_args, szKey)) has_frag = GF_TRUE;
		}
		//look for subs_sidx arg
		sprintf(szKey, "%csubs_sidx", sep_args);
		if (strstr(dst_args, szKey)) has_subs = GF_TRUE;

		sprintf(szKey, "%cstrun", sep_args);
		if (strstr(dst_args, szKey)) has_strun = GF_TRUE;

		sprintf(szKey, "%cvodcache", sep_args);
		if (strstr(dst_args, szKey)) has_vodcache = GF_TRUE;

		sprintf(szKey, "%ccmaf", sep_args);
		if (strstr(dst_args, szKey)) has_cmaf = GF_TRUE;

		sprintf(szKey, "%cpsshs", sep_args);
		if (strstr(dst_args, szKey)) has_psshs = GF_TRUE;
	}
	if (ctx->from_index==IDXMODE_SEG)
		trash_init = DASH_INITSEG_SKIP;

	if (trash_init) {
		if (ds->rawmux)
			sprintf(szSRC, "%cnoinitraw", sep_args);
		else
			sprintf(szSRC, "%cnoinit", sep_args);
		gf_dynstrcat(&szDST, szSRC, NULL);
	}
	if (!has_frag) {
		sprintf(szSRC, "%cfrag", sep_args);
		gf_dynstrcat(&szDST, szSRC, NULL);
	}
	if (!ctx->forward_mode) {
		if (!has_subs && ctx->sseg) {
			sprintf(szSRC, "%csubs_sidx%c0", sep_args, sep_name);
			gf_dynstrcat(&szDST, szSRC, NULL);
		}
		if (ctx->cues && !has_strun) {
			sprintf(szSRC, "%cstrun", sep_args);
			gf_dynstrcat(&szDST, szSRC, NULL);
		}
		if (ctx->styp) {
			sprintf(szSRC, "%cstyp=%s", sep_args, ctx->styp);
			gf_dynstrcat(&szDST, szSRC, NULL);
		}
	}

	{
		//override xps inband declaration in args
		char *xps_inband;
		switch (ds->inband_params) {
		case 1: xps_inband = "all"; break;
		case 2: xps_inband = "pps"; break;
		case 3: xps_inband = "both"; break;
		default: xps_inband = "no"; break;
		}
		sprintf(szSRC, "%cxps_inband%c%s", sep_args, sep_name, xps_inband);
	}
	gf_dynstrcat(&szDST, szSRC, NULL);

	if (ctx->no_fragments_defaults) {
		sprintf(szSRC, "%cnofragdef", sep_args );
		gf_dynstrcat(&szDST, szSRC, NULL);
	}
	if (!has_psshs) {
		switch (ctx->pssh) {
		case GF_DASH_PSSH_MPD:
		case GF_DASH_PSSH_NONE:
			sprintf(szSRC, "%cpsshs%cnone", sep_args, sep_name);
			break;
		case GF_DASH_PSSH_MOOF:
		case GF_DASH_PSSH_MOOF_MPD:
			p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_CENC_HAS_ROLL);
			//dual moov+moof only for dash
			if (!ctx->do_mpd) p = NULL;
			if (p && p->value.boolean) {
				sprintf(szSRC, "%cpsshs%cboth", sep_args, sep_name);
			} else {
				sprintf(szSRC, "%cpsshs%cmoof", sep_args, sep_name);
			}
			break;
		default:
			p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_CENC_HAS_ROLL);
			//dual moov+moof only for dash
			if (!ctx->do_mpd) p = NULL;
			if (p && p->value.boolean) {
				sprintf(szSRC, "%cpsshs%cboth", sep_args, sep_name);
			} else {
				sprintf(szSRC, "%cpsshs%cmoov", sep_args, sep_name);
			}
			break;
		}
		gf_dynstrcat(&szDST, szSRC, NULL);
	}

	//patch for old arch: make sure we don't have any extra free box before the sidx
	//we could also use vodcache=insert but this might break http outputs
	if (gf_sys_old_arch_compat() && !has_vodcache && ctx->sseg) {
		sprintf(szSRC, "%cvodcache%con", sep_args, sep_name );
		if (!strstr(szDST, szSRC))
			gf_dynstrcat(&szDST, szSRC, NULL);
	}

	//we don't append mime in case of raw streams, raw format (writegen doesn't use mime types for raw media, only file ext)
	if (!ds->rawmux && ((ctx->muxtype!=DASHER_MUX_RAW) || (ds->codec_id != GF_CODECID_RAW)) ) {
		sprintf(szSRC, "%cmime%c%s", sep_args, sep_name, rep->mime_type);
		gf_dynstrcat(&szDST, szSRC, NULL);
	}

	if (ds->moof_sn>1) {
		sprintf(szSRC, "%cmsn%c%d", sep_args, sep_name, ds->moof_sn);
		gf_dynstrcat(&szDST, szSRC, NULL);
	}
	if (ds->moof_sn_inc>1) {
		sprintf(szSRC, "%cmsninc%c%d", sep_args, sep_name, ds->moof_sn_inc);
		gf_dynstrcat(&szDST, szSRC, NULL);
	}
	if (ds->sscale) {
		sprintf(szSRC, "%cmoovts%c-1", sep_args, sep_name);
		gf_dynstrcat(&szDST, szSRC, NULL);
	}

	if (!has_cmaf && ctx->cmaf) {
		sprintf(szSRC, "%ccmaf%c%s", sep_args, sep_name, (ctx->cmaf==DASHER_CMAF_CMF2) ? "cmf2" : "cmfc");
		gf_dynstrcat(&szDST, szSRC, NULL);
	}
	if (ctx->explicit_mode) {
		sprintf(szSRC, "%cuse_rel", sep_args);
		gf_dynstrcat(&szDST, szSRC, NULL);
	}

	if (trailer_args)
		gf_dynstrcat(&szDST, trailer_args, NULL);

	ds->dst_filter = gf_filter_connect_destination(filter, szDST, &e);
	if (e) {
		gf_free(szDST);
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't create output file %s: %s\n", szInitURL, gf_error_to_string(e) ));
		ctx->in_error = GF_TRUE;
		return;
	}
	//reset any sourceID given in the dst_arg and assign sourceID to be the dasher filter
	sprintf(szSRC, "MuxSrc%cdasher_%p", sep_name, ds->dst_filter);
	gf_filter_reset_source(ds->dst_filter);
	gf_filter_set_source(ds->dst_filter, filter, szSRC);

	u32 j=2;
	while (ctx->explicit_mode && !dst_forced) {
		char *opt = szDST + dst_len;
		char *alt_dst = NULL;
		alt_dst = gf_filter_pid_get_destination_ex(ctx->opid, j);
		if (!alt_dst) break;
		char *new_dst = gf_url_concatenate(alt_dst, szInitURL);

		gf_dynstrcat(&new_dst, opt, NULL);
		gf_free(alt_dst);
		j++;

		GF_Filter *alt = gf_filter_connect_destination(filter, new_dst, &e);
		gf_free(new_dst);
		if (e) {
			gf_free(szDST);
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't create output file %s: %s\n", szInitURL, gf_error_to_string(e) ));
			ctx->in_error = GF_TRUE;
			return;
		}
		gf_filter_reset_source(alt);
		gf_filter_set_source(alt, filter, szSRC);
		gf_filter_skip_seg_size_events(alt);
	}

	if (ds->tci && !trash_init) {
		//push NULL key, we are not encrypting the init segment
		gf_cryptfout_push_key(ds->dst_filter, NULL, NULL);
	}
	gf_free(szDST);
}

static void dasher_gather_deps(GF_DasherCtx *ctx, u32 dependency_id, GF_List *multi_tracks)
{
	u32 i, count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (ds->id == dependency_id) {
			if (ds->tile_base) continue;

			if (!ds->opid || gf_list_find(multi_tracks, ds->opid)>=0)
				continue;

			gf_list_insert(multi_tracks, ds->opid, 0);
			if (ds->dep_id) dasher_gather_deps(ctx, ds->dep_id, multi_tracks);
		}
	}
}

static void dasher_update_dep_list(GF_DasherCtx *ctx, GF_DashStream *ds, const char *ref_type)
{
	u32 i, j, count, base_id;
	GF_PropertyValue *p = (GF_PropertyValue *) gf_filter_pid_get_property_str(ds->opid, ref_type);
	if (!p) return;
	base_id = ds->dep_id ? ds->dep_id : ds->id;
	count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<p->value.uint_list.nb_items; i++) {
		for (j=0; j<count; j++) {
			GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, j);
			if (a_ds->dep_id != base_id) continue;
			if ((a_ds->id == p->value.uint_list.vals[i]) && a_ds->pid_id) {
				p->value.uint_list.vals[i] = a_ds->pid_id;
			}
		}
	}
}

static void dasher_inject_interposer(GF_Filter *filter, const char *name, GF_DashStream *ds, char *szSRC) {
		GF_Err e;
		GF_Filter *interposer = gf_filter_load_filter(filter, name, &e);
		gf_filter_set_source(interposer, filter, NULL);

		sprintf(szSRC, "MuxSrc%cdasher_%p", gf_filter_get_sep(filter, GF_FS_SEP_NAME), ds->dst_filter);
		gf_filter_reset_source(ds->dst_filter);
		gf_filter_set_source(ds->dst_filter, interposer, szSRC);
}

static void dasher_open_pid(GF_Filter *filter, GF_DasherCtx *ctx, GF_DashStream *ds, GF_List *multi_pids, Bool init_trashed)
{
	GF_DashStream *base_ds = ds->muxed_base ? ds->muxed_base : ds;
	char szSRC[1024];

	if (ctx->sigfrag || ctx->in_error || ctx->gencues || ctx->do_index)
		return;

	switch (ctx->from_index) {
	case IDXMODE_MANIFEST:
	case IDXMODE_CHILD:
	case IDXMODE_ALL:
	case IDXMODE_INIT:
		if (init_trashed) return;
		if (ds->muxed_base && !base_ds->dst_filter) return;
		break;
	}

	gf_assert(!ds->opid);
	gf_assert(base_ds->dst_filter);

	if (ds->tile_base && !init_trashed) {
		s32 res = gf_list_find(ctx->postponed_pids, ds);
		if (res < 0) {
			gf_list_add(ctx->postponed_pids, ds);
			return;
		} else {
			gf_list_rem(ctx->postponed_pids, res);
		}
	} else if (!ds->tile_base) {
		gf_list_del_item(ctx->postponed_pids, ds);
	}

	//tile base not live profile, make sure all our deps are ready
	if (ds->tile_base && !ctx->sseg) {
		u32 i, count = gf_list_count(ds->complementary_streams);
		for (i=0; i<count; i++) {
			GF_DashStream *a_ds = gf_list_get(ds->complementary_streams, i);
			//dep not ready
			if (!a_ds->opid) {
				if (gf_list_find(ctx->postponed_pids, a_ds)<0) {
					gf_list_add(ctx->postponed_pids, a_ds);
				}
				gf_list_del_item(ctx->postponed_pids, ds);
				gf_list_add(ctx->postponed_pids, ds);
				return;
			}
		}
	}

	sprintf(szSRC, "dasher_%p", base_ds->dst_filter);
	ds->opid = gf_filter_pid_new(filter);

	if (ctx->explicit_mode) {
		gf_filter_pid_force_single_link(ds->opid);
	}

#ifdef GPAC_64_BITS
	ds->hls_ref_id = (u64) ds->opid;
#else
	ds->hls_ref_id = (u64) ((u32) ds->opid);
#endif

	gf_filter_pid_copy_properties(ds->opid, ds->ipid);
	if (!ds->muxed_base) {
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_FILE_EXT, &PROP_STRING("*"));
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_MIME, &PROP_STRING(ds->rep->mime_type));
	}
	if (ds->nb_cues) {
		u32 ncues = ds->nb_cues;
		if ((ds->cues[0].sample_num>0) || (ds->cues[0].cts>0) || (ds->cues[0].dts>0))
			ncues++;
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_SEGMENTS, &PROP_UINT(ncues) );
	}
	//for route out
	if (ctx->do_m3u8)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_HLS_REF, &PROP_LONGUINT( ds->hls_ref_id ) );
	gf_filter_pid_set_property(ds->opid, GF_PROP_PID_REP_ID, &PROP_STRING( ds->rep_id ) );
	gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_DUR, &PROP_FRAC( ds->dash_dur ) );

	if (ctx->current_period->period->ID)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_PERIOD_ID, &PROP_STRING( ctx->current_period->period->ID ) );
	if (ds->owns_set && ctx->use_mabr) {
		if (!ds->as_id) {
			ds->as_id = gf_list_find(ctx->current_period->streams, ds)+1;
			ds->set->id = ds->as_id;
		}
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_AS_ID, &PROP_UINT( ds->as_id ) );
	}
	//end route_out

	gf_filter_pid_require_source_id(ds->opid);

	if (ctx->pssh == GF_DASH_PSSH_MPD) {
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_CENC_PSSH, NULL);
	}
	//multi-stsd disabled, remove stsd template (only needed at init)
	if (ctx->pswitch != DASHER_PSWITCH_STSD) {
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_ISOM_STSD_ALL_TEMPLATES, NULL);
	}

	//force PID ID
	gf_filter_pid_set_property(ds->opid, GF_PROP_PID_ID, &PROP_UINT(ds->pid_id) );
	if (ds->dep_pid_id)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DEPENDENCY_ID, &PROP_UINT(ds->dep_pid_id) );

	if (ctx->from_index || ctx->state)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_SPARSE, &PROP_BOOL(GF_TRUE) );

	gf_filter_pid_set_property(ds->opid, GF_PROP_PID_MUX_SRC, &PROP_STRING(szSRC) );
	gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_MODE, &PROP_UINT(ctx->sseg ? 2 : 1) );
	gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_DUR, &PROP_FRAC(ds->dash_dur) );
	switch (ctx->seg_sync) {
	case DASHER_SEGSYNC_AUTO:
		//if not HLS, don't wait for seg sync
		if (!ctx->do_m3u8) break;
		//fallthrough
	case DASHER_SEGSYNC_YES:
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_FORCE_SEG_SYNC, &PROP_BOOL(GF_TRUE) );
		break;
	case DASHER_SEGSYNC_NO:
		break;
	}
	if (ctx->base64)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_INIT_BASE64, &PROP_BOOL(GF_TRUE) );

	if (init_trashed)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_NO_INIT, &PROP_BOOL(GF_TRUE));
	//for routeout
	gf_filter_pid_set_property(ds->opid, GF_PROP_PID_PREMUX_STREAM_TYPE, &PROP_UINT(ds->stream_type) );

	if (ds->id != ds->pid_id) {
		dasher_update_dep_list(ctx, ds, "isom:scal");
		dasher_update_dep_list(ctx, ds, "isom:sabt");
	}

	/*timescale forced (bitstream switching) */
	if (ds->force_timescale)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_TIMESCALE, &PROP_UINT(ds->force_timescale) );

	if (ds->rep && ds->rep->segment_template)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_TEMPLATE, &PROP_STRING(ds->rep->segment_template->media));
	else if (ds->set && ds->set->segment_template)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_TEMPLATE, &PROP_STRING(ds->set->segment_template->media));

	gf_filter_pid_set_property(ds->opid, GF_PROP_PID_BITRATE, &PROP_UINT(ds->bitrate));
	gf_filter_pid_set_property(ds->opid, GF_PROP_PID_INIT_NAME, &PROP_STRING(ds->init_seg));

	if (ds->rep && ds->rep->codecs)
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_CODEC, &PROP_STRING(ds->rep->codecs));


	if (multi_pids) {
		s32 idx = 1+gf_list_find(multi_pids, ds->ipid);
		gf_fatal_assert(idx>0);
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_MULTI_PID, &PROP_POINTER(multi_pids) );
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_MULTI_PID_IDX, &PROP_UINT(idx) );
	}


	if (ds->tile_base && !ctx->sseg && !ctx->sfile) {
		u32 i, count = gf_list_count(ds->complementary_streams);
		if (!ds->multi_tracks) ds->multi_tracks = gf_list_new();
		gf_list_reset(ds->multi_tracks);

		//gather all streams depending on our base
		for (i=0; i<count; i++) {
			GF_DashStream *a_ds = gf_list_get(ds->complementary_streams, i);
			gf_assert(a_ds->opid);
			gf_list_add(ds->multi_tracks, a_ds->opid);
		}
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_MULTI_TRACK, &PROP_POINTER(ds->multi_tracks) );
	}
	if (ds->dep_id && !init_trashed) {
		if (!ds->multi_tracks) ds->multi_tracks = gf_list_new();
		gf_list_reset(ds->multi_tracks);
		dasher_gather_deps(ctx, ds->dep_id, ds->multi_tracks);
		if (gf_list_count(ds->multi_tracks)) {
			gf_filter_pid_set_property(ds->opid, GF_PROP_PID_DASH_MULTI_TRACK, &PROP_POINTER(ds->multi_tracks) );
		} else {
			gf_list_del(ds->multi_tracks);
			ds->multi_tracks = NULL;
		}
	}

	if (ds->set->ssr_mode) { // SSR=sub-segment representation
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_LLHAS_MODE, &PROP_UINT((ds->set->ssr_mode==1) ? GF_LLHAS_PARTS : GF_LLHAS_SUBSEG) );
	} else if (!ctx->llhls) {
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_LLHAS_MODE, NULL);
	}

	if (ctx->llhls) {
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_LLHAS_MODE, &PROP_UINT(ctx->llhls) );
	}

	if ((ctx->dmode > GF_DASH_STATIC) && (ctx->tsb>=0) && !ctx->keep_segs) {
		u32 tsb_seg = ds->dash_dur.num ? ((u32) (ctx->tsb * ds->dash_dur.den / ds->dash_dur.num)) : 0;
		tsb_seg++;
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_TIMESHIFT_SEGS, &PROP_UINT(tsb_seg) );
	} else {
		gf_filter_pid_set_property(ds->opid, GF_PROP_PID_TIMESHIFT_SEGS, NULL);
	}

	//inject ttml agg filter
	if (ctx->ttml_agg && !ctx->rawsub && (ds->codec_id==GF_CODECID_SUBS_XML)) {
		GF_Err e;
		GF_Filter *ttml_agg = gf_filter_load_filter(filter, "ttmlmerge", &e);
		gf_filter_set_source(ttml_agg, filter, NULL);

		sprintf(szSRC, "MuxSrc%cdasher_%p", gf_filter_get_sep(filter, GF_FS_SEP_NAME), ds->dst_filter);
		gf_filter_reset_source(ds->dst_filter);
		gf_filter_set_source(ds->dst_filter, ttml_agg, szSRC);
	}

	// SCTE-35
	if (ctx->evte_agg && (ds->codec_id==GF_CODECID_SCTE35 || ds->codec_id==GF_CODECID_EVTE)) {
		// DASH SCTE-35
		if (ctx->do_m3u8)
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] evte_agg option used with HLS is likely not supported by your player\n"));

		dasher_inject_interposer(filter, "scte35dec", ds, szSRC);
	}
	else if ( ds->codec_id==GF_CODECID_EVTE && (ctx->scte35 == SCTE35_DASH_XML_BIN || ctx->scte35 == SCTE35_ALL) ) {
		// inject scte35dec filter
		if (ctx->scte35==SCTE35_DASH_XML_BIN)
			dasher_inject_interposer(filter, "scte35dec:mode=m2ts", ds, szSRC);
		else
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] incompatible set of scte35 options\n"));
	}
}

static void dasher_set_content_components(GF_DashStream *ds)
{
	GF_MPD_ContentComponent *component;
	GF_DashStream *base_ds = ds->muxed_base ? ds->muxed_base : ds;
	u32 i=0;
	while ((component = gf_list_enum(base_ds->set->content_component, &i))) {
		if (component->id == ds->pid_id) return;
	}

	GF_SAFEALLOC(component, GF_MPD_ContentComponent);
	if (!component) return;

	component->id = ds->pid_id;
	switch (ds->stream_type) {
	case GF_STREAM_TEXT:
		component->type = gf_strdup("text");
		break;
	case GF_STREAM_VISUAL:
		component->type = gf_strdup("video");
		break;
	case GF_STREAM_AUDIO:
		component->type = gf_strdup("audio");
		break;
	case GF_STREAM_SCENE:
	case GF_STREAM_OD:
	default:
		component->type = gf_strdup("application");
		break;
	}
	/*if lang not specified at adaptationSet level, put it here*/
	if (!base_ds->set->lang && ds->lang && strcmp(ds->lang, "und")) {
		component->lang = gf_strdup(ds->lang);
	}
	gf_list_add(base_ds->set->content_component, component);
}

static char * dasher_cat_mpd_url(GF_DasherCtx *ctx, GF_DashStream *ds, const char *url)
{
	//if M3U8 and custom variant name, we must do the concatenation since the input URL is relative to the variant playlist
	//but we produce a URL for the MPD
	if (ctx->do_m3u8 && ds->hls_vp_name) {
		char *rel = gf_url_concatenate(ds->hls_vp_name, url);
		if (rel) return rel;
	}
	return gf_strdup(url);
}
typedef struct
{
	//this is not the template string, this is the resolved segment name for first segment, startNumber=0 and time=0
	char *tpl;
	u32 nb_reused;
} DashTemplateRecord;

static u32 dasher_check_template_reuse(GF_DasherCtx *ctx, GF_DashStream *ds, const char *tpl)
{
	DashTemplateRecord *tr;
	u32 i, count = gf_list_count(ctx->tpl_records);
	for (i=0; i<count; i++) {
		tr = gf_list_get(ctx->tpl_records, i);
		if (!strcmp(tr->tpl, tpl)) {
			tr->nb_reused++;
			return tr->nb_reused;
		}
	}
	GF_SAFEALLOC(tr, DashTemplateRecord)
	tr->tpl = dasher_cat_mpd_url(ctx, ds, tpl);
	gf_list_add(ctx->tpl_records, tr);
	return 0;
}

static Bool dasher_check_hls_variant_path(GF_DasherCtx *ctx, GF_DashStream *ds, GF_DashStream *a_ds)
{
	if (ctx->do_m3u8 && a_ds->hls_vp_name && ds->hls_vp_name && strcmp(a_ds->hls_vp_name, ds->hls_vp_name)) {
		Bool same_path = GF_FALSE;
		char * n1 = gf_url_concatenate(a_ds->hls_vp_name, "test.mp4");
		char * n2 = gf_url_concatenate(ds->hls_vp_name, "test.mp4");
		if (n1 && n2 && !strcmp(n1, n2)) same_path = GF_TRUE;
		if (n1) gf_free(n1);
		if (n2) gf_free(n2);
		if (!same_path)
			return GF_TRUE;
	}
	return GF_FALSE;
}

static void dasher_setup_sources(GF_Filter *filter, GF_DasherCtx *ctx, GF_MPD_AdaptationSet *set)
{
	char szDASHTemplate[GF_MAX_PATH];
	char szTemplate[GF_MAX_PATH];
	char szSegmentName[GF_MAX_PATH];
	char szInitSegmentTemplate[GF_MAX_PATH];
	char szInitSegmentFilename[GF_MAX_PATH];
	char szIndexSegmentName[GF_MAX_PATH];
	char szSetFileSuffix[200], szDASHSuffix[220];
	const char *template = NULL;
	u32 as_id = 0;
	Bool single_template = GF_TRUE;
	u32 i, j, count, nb_base, nb_streams;
	GF_List *multi_pids = NULL;
	u32 set_timescale = 0;
	Bool init_template_done=GF_FALSE;
	Bool use_inband = ((ctx->bs_switch==DASHER_BS_SWITCH_INBAND) || (ctx->bs_switch==DASHER_BS_SWITCH_INBAND_PPS) || (ctx->bs_switch==DASHER_BS_SWITCH_BOTH)) ? GF_TRUE : GF_FALSE;
	Bool template_use_source = GF_FALSE;
	Bool split_rep_names = GF_FALSE;
	Bool split_set_names = GF_FALSE;
	u32 force_ds_id;
	GF_DashStream *ds;
	GF_MPD_Representation *rep = gf_list_get(set->representations, 0);
	if (!rep) {
		gf_assert(0);
		return;
	}
	ds = rep->playback.udta;

	count = gf_list_count(set->representations);

	if (!ctx->sigfrag) {
		gf_assert(ctx->template);
		template = ((GF_DashStream *)set->udta)->template;
	}

	for (i=0; i<count; i++) {
		rep = gf_list_get(set->representations, i);
		ds = rep->playback.udta;
		if (!ds->template && !template) {}
		else if (ds->template && template && !strcmp(ds->template, template) ) {
		} else {
			single_template = GF_FALSE;
		}
		if (ds->template) template_use_source = dasher_template_use_source_url(ds->template);

		if (template_use_source) {
			single_template = GF_FALSE;
		}

		if (ds->as_id && !as_id)
			as_id = ds->as_id;

		if (ds->fps.den && ( (ds->fps.num*set->max_framerate.den) >= (s32) (set->max_framerate.num*ds->fps.den) )) {
			set->max_framerate.num = ds->fps.num;
			set->max_framerate.den = ds->fps.den;
			gf_media_get_reduced_frame_rate(&set->max_framerate.num, &set->max_framerate.den);
		}
		if (ds->width && ds->height) {
			if (!set->par) {
				GF_SAFEALLOC(set->par, GF_MPD_Fractional);
			}
			if (set->par) {
				set->par->num = ds->width * ds->sar.num;
				set->par->den = ds->height * ds->sar.den;
				gf_media_reduce_aspect_ratio(&set->par->num, &set->par->den);
			}
		}
	}
	if (!template) template = ctx->template;
	ds->tpl_use_time = GF_FALSE;
	if (template && !strstr(template, "$Number") && strstr(template, "$Time"))
		ds->tpl_use_time = GF_TRUE;

	if (as_id) {
		set->id = ds->as_id;
	}
	if (ctx->sseg) {
		set->segment_alignment = GF_TRUE;
		set->starts_with_sap = 1;
	}

	if (count==1)
		single_template = GF_TRUE;
	else if (single_template) {
		//for regular reps, if we depend on filename we cannot mutualize the template
		if (dasher_template_use_source_url(template) ) {
			single_template = GF_FALSE;
		}
		//and for scalable reps, if we don't have bandwidth /repID we cannot mutualize the template
		else if (gf_list_count(ds->complementary_streams) ) {
			if (strstr(template, "$Bandwidth$") != NULL) single_template = GF_FALSE;
			else if (strstr(template, "$RepresentationId$") != NULL) single_template = GF_FALSE;
		}
	}

	if (set->lang) gf_free(set->lang);
	set->lang = gf_strdup(ds->lang ? ds->lang : "und");

	//check all streams in active period not in this set
	force_ds_id = ds->id;
	nb_streams = gf_list_count(ctx->current_period->streams);
	for (i=0; i<nb_streams; i++) {
		char *frag_uri;
		u32 len1, len2;
		GF_DashStream *ads = gf_list_get(ctx->current_period->streams, i);

		if (force_ds_id && (ads != ds) && (ads->id == ds->id)) {
			force_ds_id = 0;
		}

		if (ads->set == set) continue;
		//custom HLS variant files are set and differ, no need to split set names
		if (dasher_check_hls_variant_path(ctx, ds, ads))
				continue;

		frag_uri = strrchr(ds->src_url, '#');
		if (frag_uri) len1 = (u32) (frag_uri-1 - ds->src_url);
		else len1 = (u32) strlen(ds->src_url);
		frag_uri = strrchr(ads->src_url, '#');
		if (frag_uri) len2 = (u32) (frag_uri-1 - ads->src_url);
		else len2 = (u32) strlen(ads->src_url);

		if ((len1==len2) && !strncmp(ds->src_url, ads->src_url, len1)) {
			split_set_names = GF_TRUE;
			break;
		}
	}

	if (ctx->timescale>0) {
		set_timescale = ctx->timescale;
	} else {
		u32 first_timescale;
		rep = gf_list_get(set->representations, 0);
		ds = rep->playback.udta;
		first_timescale = ds->timescale;
		for (i=1; i<count; i++) {
			rep = gf_list_get(set->representations, i);
			ds = rep->playback.udta;
			if (ds->timescale != first_timescale) {
				//we cannot use a single template if enforcing timescales which are not identical
				single_template = GF_FALSE;
				break;
			}
		}
	}

	for (i=0; i<count; i++) {
		if (ctx->sigfrag)
			break;

		rep = gf_list_get(set->representations, i);
		ds = rep->playback.udta;

		if (!dasher_template_use_source_url(template))
			continue;

		if (ds->muxed_base)
			continue;

		for (j=i+1; j<count; j++) {
			const GF_PropertyValue *p1, *p2;
			GF_DashStream *a_ds;
			rep = gf_list_get(set->representations, j);
			a_ds = rep->playback.udta;

			if (a_ds->muxed_base == ds)
				continue;

			//custom HLS variant files are set and differ, no need to split rep names
			if (dasher_check_hls_variant_path(ctx, ds, a_ds))
				continue;

			p1 = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_FILEPATH);
			p2 = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_FILEPATH);
			if (p1 && p2 && gf_props_equal(p1, p2)) split_rep_names = GF_TRUE;
			else if (!p1 && !p2) split_rep_names = GF_TRUE;
			p1 = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_URL);
			p2 = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_URL);
			if (p1 && p2 && gf_props_equal(p1, p2)) split_rep_names = GF_TRUE;
			else if (!p1 && !p2) split_rep_names = GF_TRUE;

			if (split_rep_names) break;
		}
		if (split_rep_names) break;
	}

	if (split_set_names) {
		if (!force_ds_id) {
			if (split_rep_names || !ds->split_set_names)
				force_ds_id = ds->id;
			else
				force_ds_id = gf_list_find(ctx->pids, ds) + 1;
		}
		sprintf(szSetFileSuffix, "_track%d_", force_ds_id);
	}

	//assign PID IDs - we assume only one component of a given media type per adaptation set
	//and assign the same PID ID for each component of the same type
	//we could refine this using roles, but most HAS solutions don't use roles at the mulitplexed level
	for (i=0; i<count; i++) {
		Bool is_bs_switching;
		rep = gf_list_get(set->representations, i);
		ds = rep->playback.udta;
		if (ds->pid_id) continue;
		//in bitstream switching mode, ensure each track in the set has the same ID
		//except when tile merge is used
		is_bs_switching = ds->tile_dep_id_merged ? GF_FALSE : set->bitstream_switching;
		if (is_bs_switching) {
			ctx->next_pid_id_in_period++;
			//except for base tile track where we force using input PID ID
			//to avoid messing up sabt/tbas references (SHVC tile dependent tracks)
			if (ds->tile_base) {
				ds->pid_id = ds->id;
				if (ctx->next_pid_id_in_period <= ds->pid_id)
					ctx->next_pid_id_in_period = ds->pid_id;
			} else {
				ds->pid_id = ctx->next_pid_id_in_period;
			}

			for (j=i+1; j<count; j++) {
				GF_DashStream *a_ds;
				rep = gf_list_get(set->representations, j);
				a_ds = rep->playback.udta;
				if (a_ds->pid_id) continue;
				if (a_ds->dep_id) continue;
				if (a_ds->stream_type == ds->stream_type) a_ds->pid_id = ds->pid_id;
			}
		}
		//otherwise copy over the source PID
		else {
			ds->pid_id = ds->id;
		}
	}

	for (i=0; i<count; i++) {
		rep = gf_list_get(set->representations, i);
		ds = rep->playback.udta;
		if (!ds->dep_id) continue;

		for (j=i+1; j<count; j++) {
			GF_DashStream *a_ds;
			rep = gf_list_get(set->representations, j);
			a_ds = rep->playback.udta;
			if (ds->dep_id == a_ds->id) {
				ds->dep_pid_id = a_ds->pid_id;
				break;
			}
		}
	}

	//this is crude because we don't copy the properties, we just pass a list of pids to the destination muxer !!
	//we should cleanup one of these days
	if (set->bitstream_switching && (ctx->bs_switch==DASHER_BS_SWITCH_MULTI)) {
		multi_pids = gf_list_new();
		for (i=0; i<count; i++) {
			rep = gf_list_get(set->representations, i);
			ds = rep->playback.udta;
			if (ds->owns_set) ds->multi_pids = multi_pids;
			gf_list_add(multi_pids, ds->ipid);
		}
	}

	if (ctx->cp!=GF_DASH_CPMODE_REPRESENTATION) {
		gf_mpd_del_list(set->content_protection, gf_mpd_descriptor_free, 0);
		set->content_protection = dasher_get_content_protection_desc(ctx, NULL, set);
	}

	for (i=0; i<count; i++) {
		GF_Err e;
		char szRawExt[20];
		Bool use_dash_suffix = GF_FALSE;
		Bool is_source_template = GF_FALSE;
		const char *seg_ext, *init_ext, *idx_ext, *force_init_seg_tpl;
#if 0
		GF_MPD_URL *force_init_seg_sl;
#endif
		u32 skip_init_type = DASH_INITSEG_PRESENT;
		GF_DashStream *tile_base_ds = NULL;
		Bool is_bs_switch;
		u32 reused_template_idx;
		u32 init_template_mode = GF_DASH_TEMPLATE_INITIALIZATION_TEMPLATE;
		rep = gf_list_get(set->representations, i);
		ds = rep->playback.udta;

		//remove representations for streams muxed with others, but still open the output
		if (ds->muxed_base) {
			GF_DashStream *ds_set = set->udta;
			gf_list_rem(set->representations, i);
			i--;
			count--;
			gf_assert(ds_set->nb_rep);
			ds_set->nb_rep--;
			gf_assert(ctx->sigfrag || ds->muxed_base->dst_filter || ctx->from_index);
			gf_list_transfer(ds->muxed_base->rep->audio_channels, rep->audio_channels);
			gf_list_transfer(ds->muxed_base->rep->base_URLs, rep->base_URLs);
			gf_list_transfer(ds->muxed_base->rep->content_protection, rep->content_protection);
			gf_list_transfer(ds->muxed_base->rep->essential_properties, rep->essential_properties);
			gf_list_transfer(ds->muxed_base->rep->frame_packing, rep->frame_packing);
			if (rep->x_children) {
				if (!ds->muxed_base->rep->x_children) ds->muxed_base->rep->x_children = gf_list_new();
				gf_list_transfer(ds->muxed_base->rep->x_children, rep->x_children);
			}
			gf_list_transfer(ds->muxed_base->rep->supplemental_properties , rep->supplemental_properties);

			gf_mpd_representation_free(ds->rep);
			ds->rep = NULL;

			if (!gf_list_count(ds->set->content_component)) {
				dasher_set_content_components(ds->muxed_base);
			}
			dasher_set_content_components(ds);
			gf_assert(!multi_pids);
			//open PID
			dasher_open_pid(filter, ctx, ds, NULL, GF_FALSE);
			continue;
		}
		if (ds->template) {
			gf_strcpy(szTemplate, ds->template);
			if (ctx->sigfrag) {
				const GF_PropertyValue *p = gf_filter_pid_get_property_str(ds->ipid, "source_template");
				if (p && p->value.boolean)
					is_source_template = GF_TRUE;
			}
		} else {
			gf_strcpy(szTemplate, ctx->template ? ctx->template : "");
		}

		if (use_inband) {
			ds->inband_params = ctx->bs_switch==DASHER_BS_SWITCH_BOTH ? 3 : 1;
			if ((ds->codec_id==GF_CODECID_VVC) && (ctx->bs_switch==DASHER_BS_SWITCH_INBAND_PPS))
				ds->inband_params = 2;
		}

		if (!set_timescale) set_timescale = ds->timescale;

		if (ctx->timescale<0) ds->mpd_timescale = ds->timescale;
		else ds->mpd_timescale = set_timescale;

		if (ctx->sigfrag && gf_filter_pid_get_property_str(ds->ipid, "source_template")) {
			const GF_PropertyValue *p = gf_filter_pid_get_property_str(ds->ipid, "stl_timescale");
			if (p && p->value.uint) {
				ds->mpd_timescale = p->value.uint;
			}
		}

		//update startNumber based on first cts
		if (ctx->segcts) {
			GF_FilterPacket *pck = gf_filter_pid_get_packet(ds->ipid);
			if (pck) {
				u64 seg_dur = gf_timestamp_rescale(ds->dash_dur.num, ds->dash_dur.den, ds->timescale);
				u64 cdur = gf_timestamp_rescale(ctx->cdur.num, ctx->cdur.den, ds->timescale);
				u64 cts = gf_filter_pck_get_cts(pck);
				cts += ds->presentation_time_offset;
				if (ds->timescale != ds->mpd_timescale) {
					seg_dur = gf_timestamp_rescale(seg_dur, ds->timescale, ds->mpd_timescale);
					cdur = gf_timestamp_rescale(cdur, ds->timescale, ds->mpd_timescale);
					cts = gf_timestamp_rescale(cts, ds->timescale, ds->mpd_timescale);
				}

				//decide on start number
				const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_START_NUMBER);
				ds->startNumber = p ? p->value.uint : 0;
				ds->startNumber += (u32) gf_floor((Double)cts / seg_dur) + 1;

				//set the fragment sequence number
				ds->moof_sn = ds->startNumber;
				if (ctx->cdur.num>0 && ctx->cdur.den>0) {
					u32 chunk_per_segment = (u32) gf_floor((Double)seg_dur / cdur);
					ds->moof_sn = (ds->startNumber - 1) * chunk_per_segment + 1;

					//add the sn offset within the segment
					Float progress_in_seg = (Float) (cts % seg_dur) / (Float) seg_dur;
					ds->moof_sn += (u32) gf_floor(progress_in_seg * chunk_per_segment);
				}
			} else {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] failed to get first cts for PID %s\n", gf_filter_pid_get_name(ds->ipid)));
			}
		}

		if (ds->nb_repeat && !ctx->loop) {
			if (split_set_names) {
				sprintf(szDASHSuffix, "%sp%d_", szSetFileSuffix, ds->nb_repeat+1);
			} else {
				sprintf(szDASHSuffix, "p%d_", ds->nb_repeat);
			}
			use_dash_suffix = GF_TRUE;
		} else if (split_set_names) {
			gf_strcpy(szDASHSuffix, szSetFileSuffix);
			use_dash_suffix = GF_TRUE;
		}
		//we need dash suffix in template, but the template may be user-provided without dash suffix. If so add it
		//we don't add suffix if we have $RepresentationID or $Path set, we assume the user knows what (s)he's doing
		if (!ctx->tpl_force && use_dash_suffix && !strstr(szTemplate, "$FS$") && !strstr(szTemplate, "$RepresentationID$") && !strstr(szTemplate, "$Path=")) {
			gf_strcat(szTemplate, "$FS$");
		}

		//resolve segment template
		e = gf_filter_pid_resolve_file_template(ds->ipid, szTemplate, szDASHTemplate, 0, use_dash_suffix ? szDASHSuffix : NULL);
		if (e) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Cannot resolve template name %s, cannot derive output segment names, disabling rep %s\n", szTemplate, ds->src_url));
			gf_filter_pid_set_discard(ds->ipid, GF_TRUE);
			ds->done = 1;
			continue;
		}

		if (!ctx->tpl_force) {
			if (single_template && ds->split_set_names && !use_dash_suffix) {
				char szStrName[20];
				sprintf(szStrName, "_set%d", 1 + gf_list_find(ctx->current_period->period->adaptation_sets, set)  );
				gf_strcat(szDASHTemplate, szStrName);
			}
			else if (split_rep_names) {
				char szStrName[20];
				sprintf(szStrName, "_rep%d", 1 + gf_list_find(set->representations, ds->rep)  );
				gf_strcat(szDASHTemplate, szStrName);
			}
		}

		ds->rawmux = GF_FALSE;
		idx_ext = NULL;


		const char *def_ext = NULL;
		seg_ext = init_ext = NULL;

		if (ctx->muxtype==DASHER_MUX_TS) {
			def_ext = seg_ext = init_ext = "ts";
			if (!ctx->do_m3u8 && (ctx->subs_sidx>=0) )
				idx_ext = "idx";
		}
		else if (ctx->muxtype==DASHER_MUX_MKV) def_ext = "mkv";
		else if (ctx->muxtype==DASHER_MUX_WEBM) def_ext = "webm";
		else if (ctx->muxtype==DASHER_MUX_OGG) def_ext = "ogg";
		else if (ctx->muxtype==DASHER_MUX_RAW) {
			char *ext = (char *) gf_codecid_file_ext(ds->codec_id);
			if (ds->codec_id==GF_CODECID_RAW) {
				const GF_PropertyValue *p;
				if (ds->stream_type==GF_STREAM_VISUAL) {
					p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PIXFMT);
					if (p) ext = (char *) gf_pixel_fmt_sname(p->value.uint);
				}
				else if (ds->stream_type==GF_STREAM_AUDIO) {
					p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_AUDIO_FORMAT);
					if (p) ext = (char *) gf_audio_fmt_sname(p->value.uint);
				}
			}
			gf_strcpy(szRawExt, ext ? ext : "raw");
			ext = strchr(szRawExt, '|');
			if (ext) ext[0] = 0;
			def_ext = szRawExt;
		}

		if (!ds->muxed_base && ctx->rawsub && (ds->stream_type==GF_STREAM_TEXT) ) {
			char *ext_sub = (char *) gf_codecid_file_ext(ds->codec_id);
			if (ext_sub) {
				if (!strcmp(ext_sub, "subx"))
					ext_sub = "ttml";
				if (!strcmp(ext_sub, "tx3g"))
					ext_sub = "srt";

				gf_strcpy(szRawExt, ext_sub);
				ext_sub = strchr(szRawExt, '|');
				if (ext_sub) ext_sub[0] = 0;
				def_ext = szRawExt;
				skip_init_type = DASH_INITSEG_NONE;
				ds->rawmux = GF_TRUE;

				if (ds->rep->mime_type) gf_free(ds->rep->mime_type);
				const char *mime = gf_codecid_mime(ds->codec_id);
				if (!mime) mime = "text/plain";
				ds->rep->mime_type = gf_strdup(mime);

				if (ds->rep->codecs) {
					gf_free(ds->rep->codecs);
					ds->rep->codecs = NULL;
				}
			}
		}

		if (ctx->segext && !stricmp(ctx->segext, "null")) {
			seg_ext = NULL;
		} else {
			seg_ext = ctx->segext;
			if (!seg_ext) seg_ext = def_ext ? def_ext : "m4s";
		}
		if (ctx->initext && !stricmp(ctx->initext, "null")) {
			init_ext = NULL;
		} else {
			init_ext = ctx->initext;
			if (!init_ext) init_ext = def_ext ? def_ext : "mp4";
		}

		//source template is used, do not use any extensions, they are present in the template
		if (is_source_template) {
			def_ext = NULL;
			init_ext = NULL;
			seg_ext = NULL;
		}

		//DASH-IF Ingest prefers CMAF extensions
		if (ctx->profile == GF_DASH_PROFILE_DASHIF_INGEST) {
			def_ext = NULL;
			if (ds->rep->mime_type) gf_free(ds->rep->mime_type);
			switch (ds->stream_type) {
				case GF_STREAM_VISUAL:
					init_ext = seg_ext = "cmfv";
					ds->rep->mime_type = gf_strdup("video/mp4");
					break;
				case GF_STREAM_AUDIO:
					init_ext = seg_ext = "cmfa";
					ds->rep->mime_type = gf_strdup("audio/mp4");
					break;
				default:
					init_ext = seg_ext = "cmft";
					ds->rep->mime_type = gf_strdup("application/mp4");
					break;
			}
		}

		is_bs_switch = set->bitstream_switching;
		//only used to force _init in default templates
		if (ds->tile_base) is_bs_switch = GF_FALSE;


		//check we are not reusing an existing template from previous periods, if so append a suffix
		//we check the final init name
		if (!ds->skip_tpl_reuse) {
			//1- init will not work in tiling as the base track and the first rep could end up having the same
			//segment template since base uses "init" while tile tracks don't for the init template
			//2- because of that, all evaluated templates must be the segment ones, otherwise we may check the audio init template
			//against a tile segment template, which will not match even though they use the same base template...
			//ex: template: seg_ => seg_trackN_init.mp4 for non-tiled vs seg_trackN_$number$.m4s for tiled, resulting in same N
			//being used for 2 track
			//cf issue 1849
			//we however don't want to change templates if they are indeed reused but resolve to something different due to representationID
			//we therefore resolve the segment template with startNumber 0 time 0, use this resolved name as base check.

			gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_SEGMENT, is_bs_switch, szInitSegmentFilename, ds->rep_id, NULL, szDASHTemplate, is_source_template ? NULL : "mp4", 0, ds->bitrate, ds->startNumber, ds->stl, ctx->tpl_force);

			reused_template_idx = dasher_check_template_reuse(ctx, ds, szInitSegmentFilename);
			if (reused_template_idx) {
				char szExName[20];
				sprintf(szExName, "_r%d_", reused_template_idx);
				gf_strcat(szDASHTemplate, szExName);
				//force template at representation level if more than one rep and templates have been reused
				if (gf_list_count(ds->set->representations)>1)
					single_template = GF_FALSE;
			}
		}

		//get final segment template with path resolution - output file name is NULL, we already have solved this
		gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_TEMPLATE_WITH_PATH, is_bs_switch, szSegmentName, ds->rep_id, NULL, szDASHTemplate, seg_ext, 0, 0, 0, ds->stl, ctx->tpl_force);
		if (ds->seg_template) gf_free(ds->seg_template);
		ds->seg_template = gf_strdup(szSegmentName);

		//get final segment template - output file name is NULL, we already have solved this
		gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_TEMPLATE, is_bs_switch, szSegmentName, ds->rep_id, NULL, szDASHTemplate, seg_ext, 0, 0, 0, ds->stl, ctx->tpl_force);


		//get index templates
		if (idx_ext) {
			gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_REPINDEX_TEMPLATE_WITH_PATH, is_bs_switch, szIndexSegmentName, ds->rep_id, NULL, szDASHTemplate, idx_ext, 0, 0, 0, ds->stl, ctx->tpl_force);
			ds->idx_template = gf_strdup(szIndexSegmentName);

			gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_REPINDEX_TEMPLATE, is_bs_switch, szIndexSegmentName, ds->rep_id, NULL, szDASHTemplate, idx_ext, 0, 0, 0, ds->stl, ctx->tpl_force);
		}

		//get final init name - output file name is NULL, we already have solved this
		gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_INITIALIZATION, is_bs_switch, szInitSegmentFilename, ds->rep_id, NULL, szDASHTemplate, init_ext, 0, ds->bitrate, 0, ds->stl, ctx->tpl_force);

		//get final init template name - output file name is NULL, we already have solved this
		gf_media_mpd_format_segment_name(init_template_mode, is_bs_switch, szInitSegmentTemplate, ds->rep_id, NULL, szDASHTemplate, init_ext, 0, 0, 0, ds->stl, ctx->tpl_force);

		if (ctx->sigfrag) {
			if (ctx->template || ds->template) {
				 if (is_source_template) {
					const GF_PropertyValue *mpd_url = gf_filter_pid_get_property_str(ds->ipid, "manifest_url");
					gf_strcpy(szInitSegmentFilename, gf_file_basename(ds->src_url));

					if (ctx->out_path && mpd_url) {
						Bool keep_src = GF_FALSE;
						char *url, *mpd_out, *mpd_src_alloc=NULL;
						mpd_out = gf_file_basename(ctx->out_path);
						u32 len = (u32) (mpd_out - ctx->out_path);
						char *mpd_src = mpd_url->value.string;
						if (ctx->keep_src) {
							keep_src = GF_TRUE;
						}
						else if (!strncmp(ctx->out_path, mpd_url->value.string, len))
							mpd_src += len;
						else if (gf_url_is_relative(ctx->out_path) && gf_url_is_relative(mpd_src)) {
							char *opath=NULL, *ipath=NULL;
							if (ctx->out_path[0]!='.') gf_dynstrcat(&opath, "./", NULL);
							gf_dynstrcat(&opath, ctx->out_path, NULL);
							if (mpd_src[0]!='.') gf_dynstrcat(&ipath, "./", NULL);
							gf_dynstrcat(&ipath, mpd_src, NULL);

							mpd_src_alloc = gf_url_concatenate_parent(opath, ipath);
							mpd_src = mpd_src_alloc;
							if (opath) gf_free(opath);
							if (ipath) gf_free(ipath);
						} else {
							GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Non-relative URLs used in manifest generation mode, cannot determine output locations. Source URLs will be kept\n"));
							keep_src = GF_TRUE;
						}
						if (mpd_src && !strncmp(mpd_src, "./", 2)) mpd_src+=2;

						char *init_url=NULL;
						const GF_PropertyValue *p = gf_filter_pid_get_property_str(ds->ipid, "init_url");
						const GF_PropertyValue *hls_variant = gf_filter_pid_get_property_str(ds->ipid, "hls_variant_name");
						if (p) {
							if (hls_variant) {
								init_url = gf_url_concatenate(hls_variant->value.string, p->value.string);
							} else {
								init_url = gf_strdup(p->value.string);
							}
						}
						if (keep_src) {
							gf_strcpy(szInitSegmentFilename, init_url);
							gf_strcpy(szInitSegmentTemplate, init_url);
							gf_strcpy(szSegmentName, ds->template);
						} else {
							if (init_url) {
								url = gf_url_concatenate(mpd_src, init_url);
								gf_strcpy(szInitSegmentFilename, url);
								gf_strcpy(szInitSegmentTemplate, url);
								gf_free(url);
							} else {
								//no init segment URL
								gf_strcpy(szInitSegmentFilename, "");
								gf_strcpy(szInitSegmentTemplate, "");
							}

							if (hls_variant) {
								char *tpl_int = gf_url_concatenate(hls_variant->value.string, ds->template);
								url = gf_url_concatenate(mpd_src, tpl_int);
								gf_free(tpl_int);
							} else {
								url = gf_url_concatenate(mpd_src, ds->template);
							}
							gf_strcpy(szSegmentName, url);
							gf_free(url);
						}
						if (init_url) gf_free(init_url);
						if (mpd_src_alloc) gf_free(mpd_src_alloc);
					}
				 }
			} else {
				gf_strcpy(szInitSegmentFilename, gf_file_basename(ds->src_url));
				gf_strcpy(szSegmentName, gf_file_basename(ds->src_url));
			}
		}

		if (ctx->store_seg_states) {
			gf_assert(!ds->pending_segment_states);
			ds->pending_segment_states = gf_list_new();
		}
		/* baseURLs */
		nb_base = ds->p_base_url ? ds->p_base_url->value.string_list.nb_items : 0;
		for (j=0; j<nb_base; j++) {
			GF_MPD_BaseURL *base_url;
			char *url = ds->p_base_url->value.string_list.vals[j];
			GF_SAFEALLOC(base_url, GF_MPD_BaseURL);
			if (base_url) {
				base_url->URL = gf_strdup(url);
				gf_list_add(rep->base_URLs, base_url);
			}
		}

		force_init_seg_tpl = NULL;
#if 0
		force_init_seg_sl = NULL;
#endif
		if (ds->codec_id==GF_CODECID_HEVC_TILES) {
			tile_base_ds = get_base_ds(ctx, ds);
			skip_init_type = DASH_INITSEG_SKIP;
			if (tile_base_ds && tile_base_ds->rep && tile_base_ds->rep->segment_template) force_init_seg_tpl = tile_base_ds->rep->segment_template->initialization;
			if (!force_init_seg_tpl && tile_base_ds && tile_base_ds->set && tile_base_ds->set->segment_template) force_init_seg_tpl = tile_base_ds->set->segment_template->initialization;

#if 0
			if (tile_base_ds->rep->segment_list) force_init_seg_sl = tile_base_ds->rep->segment_list->initialization_segment;
			if (!force_init_seg_sl && tile_base_ds->set->segment_list) force_init_seg_sl = tile_base_ds->set->segment_list->initialization_segment;
#endif
		}
		if (ctx->muxtype==DASHER_MUX_RAW) skip_init_type = DASH_INITSEG_NONE;
		else if (ctx->muxtype==DASHER_MUX_TS) skip_init_type = DASH_INITSEG_NONE;
		else if (ctx->muxtype==DASHER_MUX_OGG) skip_init_type = DASH_INITSEG_NONE;


		//forward mode, change segment names
		if (ctx->forward_mode) {
			u32 k, nb_pids = gf_list_count(ctx->pids);
			char *src = NULL;
			const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_INIT_NAME);

			if (!p || !p->value.string) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't fetch source URL in forward mode, cannot forward\n"));
				ctx->in_error = GF_TRUE;
				return;
			}
			src = p->value.string;

			for (k=0; k<nb_pids; k++) {
				GF_DashStream *a_ds = gf_list_get(ctx->pids, k);
				if (ds == a_ds) continue;
				if (!a_ds->dst_filter) continue;

				p = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_INIT_NAME);
				if (!p || !p->value.string) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't fetch source URL in forward mode, cannot forward\n"));
					ctx->in_error = GF_TRUE;
					return;
				}
				//same init segment used (bs switching)
				if (!strcmp(p->value.string, src))
					skip_init_type = DASH_INITSEG_SKIP;
			}
			gf_strcpy(szInitSegmentFilename, src);
			gf_strcpy(szInitSegmentTemplate, src);

			if (ctx->tpl) {
				p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_TEMPLATE);
				if (!p || !p->value.string) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't fetch source template in forward mode, cannot forward\n"));
					ctx->in_error = GF_TRUE;
					return;
				}
				gf_strcpy(szSegmentName, p->value.string);
			}
		}

		if (ds->init_seg) gf_free(ds->init_seg);
		ds->init_seg = gf_strdup(szInitSegmentFilename);

		//we use segment template
		if (ctx->tpl) {
			Bool use_single_init, force_init_template=GF_FALSE;
			GF_MPD_SegmentTemplate *seg_template;
			u32 start_number = ds->startNumber ? ds->startNumber : 1;
			u64 seg_duration = (u64)(ds->dash_dur.num) * ds->mpd_timescale / ds->dash_dur.den;

			if (ds->inband_params && (ctx->bs_switch==DASHER_BS_SWITCH_INBAND_PPS)) {
				use_single_init = GF_FALSE;
				single_template = GF_FALSE;
			} else {
				use_single_init = (set->bitstream_switching || single_template) ? GF_TRUE : GF_FALSE;
				if (is_bs_switch && ctx->force_init) {
					use_single_init = GF_FALSE;
					single_template = GF_FALSE;
				}
			}

			//first rep in set and bs switching or single template, create segment template at set level
			if (!i && use_single_init ) {
				init_template_done = GF_TRUE;
				seg_template = NULL;
				if (!skip_init_type || force_init_seg_tpl || single_template) {
					GF_SAFEALLOC(seg_template, GF_MPD_SegmentTemplate);
					if (seg_template) {
						if (skip_init_type) {
							seg_template->initialization = force_init_seg_tpl ? dasher_cat_mpd_url(ctx, ds, force_init_seg_tpl) : NULL;
							seg_template->hls_init_name = force_init_seg_tpl ? tile_base_ds->init_seg : NULL;
						} else {
							//bs switching, if we have still template fields init segment template use resolved init file name - cf #2141
							if (!force_init_template && is_bs_switch && strchr(szInitSegmentTemplate, '$'))
								seg_template->initialization = dasher_cat_mpd_url(ctx, ds, szInitSegmentFilename);
							else
								seg_template->initialization = dasher_cat_mpd_url(ctx, ds, szInitSegmentTemplate);
							seg_template->hls_init_name = ds->init_seg;
						}
					}
				}
				set->segment_template = seg_template;

				dasher_open_destination(filter, ctx, rep, szInitSegmentFilename, skip_init_type);

				if (single_template) {
					seg_template->media = dasher_cat_mpd_url(ctx, ds, szSegmentName);
					if (ds->idx_template)
						seg_template->index = dasher_cat_mpd_url(ctx, ds, szIndexSegmentName);
					if (set->ssr_mode && !strstr(seg_template->media, "$SubNumber"))
						gf_dynstrcat(&seg_template->media, "$SubNumber$", ".");

					seg_template->timescale = ds->mpd_timescale;
					seg_template->start_number = start_number;
					seg_template->duration = seg_duration;

					if (ctx->asto>0) {
						seg_template->availability_time_offset = ctx->asto;
					}
				} else if (seg_template) {
					seg_template->start_number = (u32)-1;
				}
			}
			//non-first rep in set and single template, only open destination
			if (i && single_template) {
				dasher_open_destination(filter, ctx, rep, szInitSegmentFilename,
					(skip_init_type==DASH_INITSEG_NONE) ? DASH_INITSEG_NONE : (set->bitstream_switching ? DASH_INITSEG_SKIP : DASH_INITSEG_PRESENT));
			}
			//first rep in set and no bs switching or multiple templates, create segment template at rep level
			else if (i || !single_template) {
				GF_SAFEALLOC(seg_template, GF_MPD_SegmentTemplate);
				if (seg_template) {
					rep->segment_template = seg_template;
					if (!init_template_done) {
						if (skip_init_type) {
							seg_template->initialization = force_init_seg_tpl ? dasher_cat_mpd_url(ctx, ds, force_init_seg_tpl) : NULL;
							seg_template->hls_init_name = force_init_seg_tpl ? tile_base_ds->init_seg : NULL;
						} else {
							seg_template->initialization = dasher_cat_mpd_url(ctx, ds, szInitSegmentTemplate);
							seg_template->hls_init_name = ds->init_seg;
						}
						dasher_open_destination(filter, ctx, rep, szInitSegmentFilename, skip_init_type);
					} else if (i) {
						dasher_open_destination(filter, ctx, rep, szInitSegmentFilename,
							(skip_init_type==DASH_INITSEG_NONE) ? DASH_INITSEG_NONE : (set->bitstream_switching ? DASH_INITSEG_SKIP : DASH_INITSEG_PRESENT) );
					}
					seg_template->media = dasher_cat_mpd_url(ctx, ds, szSegmentName);
					if (ds->idx_template)
						seg_template->index = dasher_cat_mpd_url(ctx, ds, szIndexSegmentName);
					if (set->ssr_mode && !strstr(seg_template->media, "$SubNumber"))
						gf_dynstrcat(&seg_template->media, "$SubNumber$", ".");
					seg_template->duration = seg_duration;
					seg_template->timescale = ds->mpd_timescale;
					seg_template->start_number = start_number;
					if (ctx->asto > 0) {
						seg_template->availability_time_offset = ctx->asto;
					}
				}
			}
		}
		/*we are using a single file or segment, use base url*/
		else if (ctx->sseg || ctx->sfile) {
			GF_MPD_BaseURL *baseURL;

			if (ds->init_seg) gf_free(ds->init_seg);
			ds->init_seg = gf_strdup(szInitSegmentFilename);

			GF_SAFEALLOC(baseURL, GF_MPD_BaseURL);
			if (!baseURL) continue;

			if (!rep->base_URLs) rep->base_URLs = gf_list_new();
			gf_list_add(rep->base_URLs, baseURL);

			if (ctx->sseg) {
				GF_MPD_SegmentBase *segment_base;
				baseURL->URL = dasher_cat_mpd_url(ctx, ds, szInitSegmentFilename);
				baseURL->hls_vp_rel_url = ds->init_seg;
				GF_SAFEALLOC(segment_base, GF_MPD_SegmentBase);
				if (!segment_base) continue;
				rep->segment_base = segment_base;
				dasher_open_destination(filter, ctx, rep, szInitSegmentFilename, 0);
			} else {
				GF_MPD_SegmentList *seg_list;
				GF_SAFEALLOC(seg_list, GF_MPD_SegmentList);
				if (!seg_list) continue;
				GF_SAFEALLOC(seg_list->initialization_segment, GF_MPD_URL);
				if (!seg_list->initialization_segment) continue;
				seg_list->start_number = (u32) -1;
				baseURL->URL = dasher_cat_mpd_url(ctx, ds, szInitSegmentFilename);
				baseURL->hls_vp_rel_url = ds->init_seg;
				seg_list->dasher_segment_name = gf_strdup(szSegmentName);
				seg_list->timescale = ds->mpd_timescale;
				seg_list->duration = (u64) (ds->dash_dur.num) * ds->mpd_timescale / ds->dash_dur.den;
				seg_list->segment_URLs = gf_list_new();
				rep->segment_list = seg_list;
				ds->pending_segment_urls = gf_list_new();

				dasher_open_destination(filter, ctx, rep, szInitSegmentFilename, skip_init_type);
			}
		}
		//no template, no single file, we need a file list
		else {
			GF_MPD_SegmentList *seg_list;
			GF_SAFEALLOC(seg_list, GF_MPD_SegmentList);
			if (!seg_list) continue;

			if (!skip_init_type) {
				GF_SAFEALLOC(seg_list->initialization_segment, GF_MPD_URL);
				if (!seg_list->initialization_segment) continue;

				seg_list->initialization_segment->sourceURL = dasher_cat_mpd_url(ctx, ds, szInitSegmentFilename);
			}
			seg_list->dasher_segment_name = gf_strdup(szSegmentName);
			seg_list->timescale = ds->mpd_timescale;
			seg_list->segment_URLs = gf_list_new();
			seg_list->start_number = (u32) -1;
			seg_list->duration = (u64) (ds->dash_dur.num) * ds->mpd_timescale / ds->dash_dur.den;
			rep->segment_list = seg_list;
			ds->pending_segment_urls = gf_list_new();

			dasher_open_destination(filter, ctx, rep, szInitSegmentFilename, skip_init_type);
		}

		//open PID
		dasher_open_pid(filter, ctx, ds, multi_pids, skip_init_type ? GF_TRUE : GF_FALSE);
	}
}

static void dasher_purge_segment_timeline(GF_MPD_SegmentTimeline *stl, GF_DASH_SegmentContext *sctx, Bool is_active)
{
	GF_MPD_SegmentTimelineEntry *stl_e = gf_list_get(stl->entries, 0);
	if (!stl_e) return;

	if (stl_e->repeat_count) {
		stl_e->repeat_count--;
		stl_e->start_time += stl_e->duration;
	} else {
		u64 start_time = stl_e->start_time + stl_e->duration;
		gf_list_rem(stl->entries, 0);
		gf_free(stl_e);

		stl_e = gf_list_get(stl->entries, 0);
		if (!stl_e) {
			if (is_active) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] No timeline entry after currently removed segment, cannot update start time\n" ));
			}
			return;
		}

		if (!stl_e->start_time) stl_e->start_time = start_time;
		else if (stl_e->start_time != start_time) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Mismatch in segment timeline while purging, new start time "LLU" but entry indicates "LLU", keeping original one\n", start_time, stl_e->start_time ));
		}
	}
}

static void send_file_delete(GF_DasherCtx *ctx, GF_DashStream *ds, const char *filename, const char *filepath, s32 part_idx)
{
	GF_FilterEvent anevt;
	char szPath[GF_MAX_PATH];
	GF_FEVT_INIT(anevt, GF_FEVT_FILE_DELETE, ds->opid);

	//for gfio we signal the filename relative to the parent gfio manifest
	//we could build a gfio for the segment or part but that would require user apps to track too many gfio files
	//which we want to avoid
	if (!strncmp(filepath, "gfio://", 7)) {
		char *hls_sep = (ctx->do_m3u8 && ds->hls_vp_name) ? strrchr(ds->hls_vp_name, '/') : NULL;
		//special case for HLS variant in dedicated folder, the ctx filename is relative to the variant
		//but we need relative to the manifest
		if (hls_sep) {
			char *path = gf_url_concatenate(ds->hls_vp_name, filename);
			if (part_idx>=0)
				sprintf(szPath, "%s@%s.%u", ctx->out_path, path ? path : filename, part_idx);
			else
				sprintf(szPath, "%s@%s", ctx->out_path, path ? path : filename);
			if (path) gf_free(path);
		} else {
			if (part_idx>=0)
				sprintf(szPath, "%s@%s.%u", ctx->out_path, filename, part_idx);
			else
				sprintf(szPath, "%s@%s", ctx->out_path, filename);
		}
		anevt.file_del.url = szPath;
	} else {
		if (part_idx>=0)
			sprintf(szPath, "%s.%u", filepath, part_idx);
		else
			sprintf(szPath, "%s", filepath);
		anevt.file_del.url = szPath;
	}
	gf_filter_pid_send_event(ds->opid, &anevt);
}

static void dasher_set_tsb_first_entry(GF_MPD_Representation *rep, GF_MPD_AdaptationSet *owned_set, u32 state_idx)
{
	rep->tsb_first_entry = state_idx;
	if (rep->segment_template) rep->segment_template->tsb_first_entry = state_idx;
	if (rep->segment_list) rep->segment_list->tsb_first_entry = state_idx;

	if (owned_set) {
		if (owned_set->segment_template) owned_set->segment_template->tsb_first_entry = state_idx;
		if (owned_set->segment_list) owned_set->segment_list->tsb_first_entry = state_idx;
	}
}

static void dasher_purge_rep(GF_DasherCtx *ctx, GF_MPD_Representation *rep, GF_MPD_AdaptationSet *owned_set, u32 mpd_timescale, Double max_ptime, GF_DashStream *active_ds)
{
	//get a target for file delete events
	GF_DashStream *target_ds = active_ds;
	if (!target_ds)
		target_ds = gf_list_get(ctx->current_period->streams, 0);

	dasher_set_tsb_first_entry(rep, owned_set, 0);
	u32 state_idx=0;
	while (1) {
		Double time=0, dur=0;
		Bool seg_url_found = GF_FALSE;
		Bool has_seg_list = GF_FALSE;
		Bool keep_seg = GF_FALSE;
		GF_DASH_SegmentContext *sctx = gf_list_get(rep->state_seg_list, state_idx);
		if (!sctx) {
			keep_seg = GF_TRUE;
		}
		/*not yet flushed*/
		else if (active_ds && gf_list_find(active_ds->pending_segment_states, sctx)>=0) {
			keep_seg = GF_TRUE;
		} else {
			//segment times are not counted from the start of the period
			time = (Double) sctx->time + (Double) rep->period_shift;
			time /= mpd_timescale;
			//the duration is in the timescale of the stream
			dur = (Double) sctx->dur;
			dur /= rep->timescale ? rep->timescale : mpd_timescale;
			if (time + dur >= max_ptime)
				keep_seg = GF_TRUE;
		}
		//end of list or first segment to keep: remember the first entry still in the timeshift buffer
		//this must also be done when all segments have expired (end of list), otherwise the manifest
		//would re-advertise all expired segments with keep_segs - cf #4004
		if (keep_seg) {
			if (ctx->keep_segs)
				dasher_set_tsb_first_entry(rep, owned_set, state_idx);
			break;
		}
		//segment expired but we keep segments: hide it from manifest serialization and check next one

		if (ctx->keep_segs) {
			state_idx++;
			continue;
		}
		if (sctx->filepath) {
			GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] removing segment %s\n", sctx->filename ? sctx->filename : sctx->filepath));

			send_file_delete(ctx, target_ds, sctx->filename, sctx->filepath, -1);

			//purge LLHLS frags - index is always 0-based
			if (sctx->frags && (sctx->llhls_mode==GF_DASH_LL_HLS_SF || (owned_set && owned_set->ssr_mode))) {
				u32 k;
				for (k=0; k<sctx->nb_frags; k++) {
					send_file_delete(ctx, target_ds, sctx->filename, sctx->filepath, k);
				}
			}
			gf_free(sctx->filepath);
		}

		if (rep->segment_list) {
			GF_MPD_SegmentURL *surl = gf_list_pop_front(rep->segment_list->segment_URLs);
			has_seg_list = GF_TRUE;
			//can be NULL if we mutualize everything at AdaptationSet level
			if (surl) {
				gf_mpd_segment_url_free(surl);
				seg_url_found = GF_TRUE;
			}
		}
		//not an else due to inheritance
		if (owned_set && owned_set->segment_list) {
			GF_MPD_SegmentURL *surl = gf_list_pop_front(owned_set->segment_list->segment_URLs);
			has_seg_list = GF_TRUE;
			//can be NULL if we don't mutualize at AdaptationSet level
			if (surl) {
				gf_mpd_segment_url_free(surl);
				seg_url_found = GF_TRUE;
			}
		}
		//but we must have at least one segment URL entry
		if (has_seg_list && !seg_url_found) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] purging segment %s for AS %d rep %s but segment list is empty!\n",
												 sctx->filename ? sctx->filename : "", owned_set ? owned_set->id : 0, rep->id));
		}

		if (rep->segment_template) {
			if (rep->segment_template->segment_timeline) {
				dasher_purge_segment_timeline(rep->segment_template->segment_timeline, sctx, active_ds ? GF_TRUE : GF_FALSE);
			}
		}
		//not an else due to inheritance
		if (owned_set && owned_set->segment_template) {
			if (owned_set->segment_template->segment_timeline) {
				dasher_purge_segment_timeline(owned_set->segment_template->segment_timeline, sctx, active_ds ? GF_TRUE : GF_FALSE);
			}
		}
		if (active_ds) {
			active_ds->nb_segments_purged ++;
			active_ds->dur_purged += dur;
		}
		ctx->mpd->nb_past_discont += sctx->is_discontinuity ? 1 : 0;

		if (sctx->filename) gf_free(sctx->filename);
		if (sctx->hls_key_uri) gf_free(sctx->hls_key_uri);
		if (sctx->frags) gf_free(sctx->frags);
		if (sctx->llhas_template) gf_free(sctx->llhas_template);
		gf_dash_segment_event_associations_del(sctx);
		gf_free(sctx);
		gf_list_rem(rep->state_seg_list, 0);
	}
}

static void dasher_purge_segments(GF_DasherCtx *ctx, u64 *period_dur)
{
	Double min_valid_mpd_time_current, current_period_start_sec=0;
	u64 max_rem_dur = 0;
	u32 i, count;

	//non-static mode, purge segments
	if (ctx->dmode == GF_MPD_TYPE_STATIC) return;
	if (ctx->tsb<0) return;

	//compute mn valid MPD time in current period
	min_valid_mpd_time_current = (Double) *period_dur;
	min_valid_mpd_time_current /= 1000;
	min_valid_mpd_time_current -= ctx->tsb;
	//negative asto, we produce segments earlier but we don't want to delete them before the asto
	if (ctx->asto<0) {
		min_valid_mpd_time_current += ctx->asto;
	}

	count = gf_list_count(ctx->mpd->periods);
	if (count==1) {
		count = 0;
	}
	//we're in the period switch, don't purge
	else if ((count>1) && !ctx->current_period->period->start) {
		count = 0;
	} else {
		current_period_start_sec = ((Double) ctx->current_period->period->start)/1000;
	}
	for (i=0; i<count; i++) {
		GF_MPD_Period *p = gf_list_get(ctx->mpd->periods, i);
		if (p == ctx->current_period->period) break;
		Bool period_empty = GF_TRUE;
		Double max_ptime = (Double) p->duration;
		if (!p->duration) {
			GF_MPD_Period *p_next = gf_list_get(ctx->mpd->periods, i+1);
			gf_assert(p_next);
			max_ptime = p_next->start - p->start;
		}
		//get min valid MPD time in this period
		Double min_valid_mpd_time_prev = min_valid_mpd_time_current;
		min_valid_mpd_time_prev += current_period_start_sec;
		min_valid_mpd_time_prev -= ((Double) p->start)/1000;

		if (min_valid_mpd_time_prev<=0) break;

		max_ptime /= 1000;
		//we add half a bit to force purging last seg
		max_ptime += 0.2;
		if (min_valid_mpd_time_prev < max_ptime)
			max_ptime = min_valid_mpd_time_prev;

		u32 j=0;
		GF_MPD_AdaptationSet *set;
		while ( (set = gf_list_enum(p->adaptation_sets, &j))) {
			u32 k=0;
			GF_MPD_Representation *rep;
			while ( (rep = gf_list_enum(set->representations, &k))) {
				u32 mpd_timescale = 0;
				if (set->segment_template) mpd_timescale = set->segment_template->timescale;
				else if (set->segment_list) mpd_timescale = set->segment_list->timescale;
				if (!mpd_timescale) {
					if (rep->segment_template) mpd_timescale = rep->segment_template->timescale;
					else if (rep->segment_list) mpd_timescale = rep->segment_list->timescale;
				}
				if (!mpd_timescale) mpd_timescale = 1;

				dasher_purge_rep(ctx, rep, set, mpd_timescale, max_ptime, NULL);

				//with keep_segs, expired segment contexts are kept in the list but are no longer serializable
				if (gf_list_count(rep->state_seg_list) > (ctx->keep_segs ? rep->tsb_first_entry : 0))
					period_empty = GF_FALSE;
			}
		}
		if (period_empty) {
			if (ctx->keep_segs) {
				p->skip_serialize = GF_TRUE;
			} else {
				gf_list_rem(ctx->mpd->periods, i);
				gf_mpd_period_free(p);
				i--;
				count--;
			}
		}
	}
	if (min_valid_mpd_time_current<=0)
		return;

	count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (ds->muxed_base) continue;
		if (!ds->rep) continue;
		if (!ds->rep->state_seg_list) continue;

		Double max_ptime = (Double) dasher_get_period_end(ds);
		max_ptime /= 1000;
		//don't try to suppress last segment
		if (min_valid_mpd_time_current < max_ptime)
			max_ptime = min_valid_mpd_time_current;

		dasher_purge_rep(ctx, ds->rep, ds->owns_set ? ds->set : NULL, ds->mpd_timescale, max_ptime, ds);

		if (max_rem_dur < ds->dur_purged*1000) max_rem_dur = (u64) (ds->dur_purged * 1000);
		//final flush to static of live session: update start number
		if (ctx->dmode!=GF_MPD_TYPE_DYNAMIC) {
			//don't update an unset start number ((u32)-1), it would wrap around and be serialized
			if (ds->owns_set && ds->set && ds->set->segment_template) {
				if (ds->set->segment_template->start_number != (u32) -1)
					ds->set->segment_template->start_number += ds->nb_segments_purged;
			} else if (ds->rep && ds->rep->segment_template) {
				if (ds->rep->segment_template->start_number != (u32) -1)
					ds->rep->segment_template->start_number += ds->nb_segments_purged;
			}
			ds->nb_segments_purged = 0;
		}
	}
	//final flush to static of live session: update period duration
	if (ctx->dmode!=GF_MPD_TYPE_DYNAMIC) {
		if (max_rem_dur > *period_dur) *period_dur = 0;
		else *period_dur = *period_dur - max_rem_dur;
	}
}

//time of a presentation time in the period, in ms
static GFINLINE
u64 dasher_get_period_time(GF_DashStream *ds, u64 pts, u64 timescale)
{
	u64 a, b, pts_mul, pto_mul, scale;
	s64 secs, frac;
	//neither timescale may be able to express the other time: subtract the fractions of a second in their least common multiple
	a = timescale;
	b = ds->mpd_timescale;
	while (b) {
		u64 rem = a % b;
		a = b;
		b = rem;
	}
	pts_mul = ds->mpd_timescale / a;
	pto_mul = timescale / a;
	scale = timescale * pts_mul;
	secs = (s64) (pts / timescale) - (s64) (ds->period_pto / ds->mpd_timescale);
	frac = (s64) (pts % timescale * pts_mul) - (s64) (ds->period_pto % ds->mpd_timescale * pto_mul);
	if (frac < 0) {
		secs--;
		frac += scale;
	}
	return (secs >= 0) ? ((u64) secs * 1000 + (u64) frac * 1000 / scale) : 0;
}

//end of the last segment in the period, in ms
static GFINLINE
u64 dasher_get_period_end(GF_DashStream *ds)
{
	//no packet yet
	if (!ds->end_pts.den || !ds->mpd_timescale) return ds->max_period_dur;
	return dasher_get_period_time(ds, ds->end_pts.num, ds->end_pts.den);
}

static void dasher_update_period_duration(GF_DasherCtx *ctx, Bool is_period_switch)
{
	u32 i, count;
	u64 pdur = 0;
	u64 min_dur = 0;
	u64 p_start=0;
	Bool all_done=GF_TRUE;
	GF_MPD_Period *prev_p = NULL;
	ctx->current_period->period->skip_serialize = GF_FALSE;
	count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (ds->muxed_base) continue;
		if (!ds->done)
			all_done = GF_FALSE;

		if (ds->xlink && (ds->stream_type==GF_STREAM_FILE) ) {
			pdur = (u32) (1000*(s64)ds->period_dur.num / ds->period_dur.den);
		} else {
			u64 period_end = dasher_get_period_end(ds);
			u64 ds_dur = period_end;

			//we had to generate one extra segment to unlock looping, but we don't want to advertise it in the manifest duration
			//because other sets may not be ready for this time interval
			if (ds->subdur_forced_use_period_dur)
				ds_dur = ds->subdur_forced_use_period_dur;

			if (ds->clamped_dur.num && !ctx->loop) {
				u64 clamp_dur = (u64) (ds->clamped_dur.num * 1000);
				if (clamp_dur < ds->clamped_dur.den * ds_dur) ds_dur = clamp_dur / ds->clamped_dur.den;
			}

			if (ds->dur_purged && (ctx->mpd->type != GF_MPD_TYPE_DYNAMIC)) {
				u64 rem_dur = (u64) (ds->dur_purged * 1000);
				if (ds_dur>rem_dur) ds_dur -= rem_dur;
				else ds_dur = 0;
			}

			if (!min_dur || (min_dur > ds_dur)) min_dur = period_end;
			if (pdur < ds_dur) pdur = ds_dur;

			if (!ds->set || !ds->rep) continue;
			if (!ds->tpl_use_time || !ctx->stl) continue;
			GF_MPD_SegmentTimeline *stl = ds->set->segment_template ? ds->set->segment_template->segment_timeline : NULL;
			if (!stl) stl = ds->rep->segment_template ? ds->rep->segment_template->segment_timeline : NULL;
			if (!stl || !gf_list_count(stl->entries)) {
				ctx->current_period->period->skip_serialize = GF_TRUE;
			}
		}
	}

	if (!count) {
		if (ctx->current_period->period && ctx->current_period->period->duration)
			pdur = ctx->current_period->period->duration;
	}

	if (!ctx->check_dur && all_done) {
		s32 diff = (s32) ((s64) pdur - (s64) min_dur);
		if (ABS(diff)>2000) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Adaptation sets in period are of unequal duration min %g max %g seconds\n", ((Double)min_dur)/1000, ((Double)pdur)/1000));
		}
	}
	//if multiple reps and not done yet, use minimum duration as some reps could be ahead of others by one segment
	if (!all_done && (count>1))
		pdur = min_dur;
	dasher_purge_segments(ctx, &pdur);

	if (ctx->current_period->period && !ctx->index_media_duration) {
		ctx->current_period->period->duration = pdur;

		//update MPD duration in any case
		if (ctx->current_period->period->start) {
			ctx->mpd->media_presentation_duration = ctx->current_period->period->start + pdur;
		} else {
			u32 k, pcount = gf_list_count(ctx->mpd->periods);
			ctx->mpd->media_presentation_duration = 0;
			for (k=0; k<pcount; k++) {
				GF_MPD_Period *p = gf_list_get(ctx->mpd->periods, k);
				if (p->start)
					ctx->mpd->media_presentation_duration = p->start + p->duration;
				else
					ctx->mpd->media_presentation_duration += p->duration;
				if (p==ctx->current_period->period)
					break;
			}
		}
	}

	if (ctx->refresh<0)
		ctx->mpd->media_presentation_duration = (u32) ( (-ctx->refresh) * 1000 );

	//static mode, done
	if (ctx->dmode != GF_MPD_TYPE_DYNAMIC) {
		return;
	}
	if (!ctx->current_period->period) {
		gf_assert(0);
		return;
	}
	//dynamic mode only, reset durations

	ctx->mpd->gpac_mpd_time = ctx->mpd->media_presentation_duration;

	//not done yet for this period, keep duration to 0
	if (ctx->subdur_done) {
		if (ctx->mpd->media_presentation_duration > ctx->current_period->period->duration)
			ctx->mpd->media_presentation_duration -= ctx->current_period->period->duration;
		else
			ctx->mpd->media_presentation_duration = 0;
		ctx->current_period->period->duration = 0;
	}

	ctx->mpd->gpac_next_ntp_ms = ctx->mpd->gpac_init_ntp_ms + ctx->mpd->gpac_mpd_time;
	if (ctx->asto<0)
		ctx->mpd->gpac_next_ntp_ms -= (u64) (-ctx->asto * 1000);
	if (ctx->_p_gentime) (*ctx->_p_gentime) = ctx->mpd->gpac_next_ntp_ms;
	if (ctx->_p_mpdtime) (*ctx->_p_mpdtime) = ctx->mpd->gpac_mpd_time;

	GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] updated period %s duration "LLU" MPD time "LLU"\n", ctx->current_period->period->ID, pdur, ctx->mpd->gpac_mpd_time ));

	count = gf_list_count(ctx->mpd->periods);
	for (i=0; i<count; i++) {
		GF_MPD_Period *p = gf_list_get(ctx->mpd->periods, i);
		if (p->start) {
			p_start = p->start;
		} else {
			p->start = p_start;
		}
		if (prev_p && (prev_p->start + prev_p->duration == p_start)) {
			prev_p->duration = 0;
		}
		p_start += p->duration;
		prev_p = p;
	}
}

static void dasher_transfer_file(FILE *f, GF_FilterPid *opid, const char *name, GF_DashStream *ds, Bool is_rel_url)
{
	GF_FilterPacket *pck;
	u32 size, nb_read;
	u8 *output;

	size = (u32) gf_fsize(f);

	pck = gf_filter_pck_new_alloc(opid, size, &output);
	if (!pck) return;

	nb_read = (u32) gf_fread(output, size, f);
	if (nb_read != size) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Error reading temp MPD file, read %d bytes but file size is %d\n", nb_read, size ));
	}

	gf_filter_pck_set_framing(pck, GF_TRUE, GF_TRUE);
	gf_filter_pck_set_seek_flag(pck, GF_TRUE);
	if (name) {
		gf_filter_pck_set_property(pck, GF_PROP_PCK_FILENAME, &PROP_STRING(name) );
	}
	if (ds) {
		gf_filter_pck_set_property(pck, GF_PROP_PCK_HLS_REF, &PROP_LONGUINT( ds->hls_ref_id ) );
	}
	if (is_rel_url)
		gf_filter_pck_set_property(pck, GF_PROP_PCK_FILE_REL, &PROP_BOOL( GF_TRUE ) );
	gf_filter_pck_send(pck);
}


static u64 dasher_get_utc(GF_DasherCtx *ctx)
{
	return gf_net_get_utc() - ctx->utc_diff;
}

static void dasher_get_set_and_rep(GF_MPD_Period *period, const char *repid, GF_MPD_AdaptationSet **out_set, GF_MPD_Representation **out_rep)
{
	u32 i, nb_sets = gf_list_count(period->adaptation_sets);
	for (i=0; i<nb_sets; i++) {
		u32 j, nb_reps;
		GF_MPD_AdaptationSet *set = gf_list_get(period->adaptation_sets, i);
		nb_reps = gf_list_count(set->representations);
		for (j=0; j<nb_reps; j++) {
			GF_MPD_Representation *rep = gf_list_get(set->representations, j);
			if (rep->id && !strcmp(rep->id, repid)) {
				*out_set = set;
				*out_rep = rep;
				return;
			}
		}
	}
}

static Bool dasher_merge_rep(GF_DashStream *ds, GF_MPD_Representation *rep)
{
	Bool transcode_detected = GF_FALSE;
	Bool recompute_set = GF_FALSE;
	GF_MPD_Representation *n_rep = ds->rep;

	//TODO: copy other properties in case we transcode ?

#define CHECK_VAL(_name, _v) if (rep->_name != n_rep->_name) { rep->_name = n_rep->_name; transcode_detected = GF_TRUE; if (_v) recompute_set = GF_TRUE; }

#define CHECK_STR(_name) if (rep->_name && n_rep->_name && !strcmp(rep->_name, n_rep->_name)) {} \
	else if (!rep->_name && !n_rep->_name) {}\
	else { \
		if (rep->_name) gf_free(rep->_name); \
		rep->_name = n_rep->_name ? gf_strdup(n_rep->_name) : NULL; \
		transcode_detected = GF_TRUE; \
	}

//for frac, if not set on source PID, consider it unchanged
#define CHECK_FRAC(_name) if (rep->_name && n_rep->_name && (rep->_name->num * n_rep->_name->den == rep->_name->den * n_rep->_name->num)) {} \
	else if (!n_rep->_name) {}\
	else { \
		if (rep->_name) gf_free(rep->_name); \
		if (n_rep->_name) { rep->_name = gf_malloc(sizeof(GF_MPD_Fractional)); memcpy(rep->_name, n_rep->_name, sizeof(GF_MPD_Fractional)); } \
		else rep->_name = NULL; \
		transcode_detected = GF_TRUE; \
	}

	CHECK_STR(codecs)
	CHECK_STR(profiles)
	CHECK_STR(mime_type)
	CHECK_STR(segmentProfiles)
	CHECK_VAL(width, 1)
	CHECK_VAL(height, 1)
	CHECK_VAL(bandwidth, 0)
	CHECK_VAL(samplerate, 0)
	CHECK_VAL(scan_type, 0)
	CHECK_FRAC(sar)
	CHECK_FRAC(framerate)

	if (transcode_detected && !ds->transcode_detected) {
		ds->transcode_detected = GF_TRUE;
		GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Transcode detected in forward mode, not fully tested !\n"));
	}
#undef CHECK_VAL
#undef CHECK_STR
#undef CHECK_FRAC

	return recompute_set;
}
static void dasher_forward_manifest_raw(GF_DasherCtx *ctx, GF_DashStream *ds, const char *manifest, const char *manifest_name)
{
	GF_FilterPacket *pck;
	u32 size;
	u8 *output;

	size = (u32) strlen(manifest);

	pck = gf_filter_pck_new_alloc(ctx->opid, size+1, &output);
	if (!pck) return;

	memcpy(output, manifest, size);
	output[size] = 0;
	gf_filter_pck_set_framing(pck, GF_TRUE, GF_TRUE);
	gf_filter_pck_set_seek_flag(pck, GF_TRUE);
	if (manifest_name) {
		if (ctx->out_path) {
			char *url = gf_url_concatenate(ctx->out_path, manifest_name);
			gf_filter_pck_set_property(pck, GF_PROP_PCK_FILENAME, &PROP_STRING_NO_COPY(url) );
		} else {
			gf_filter_pck_set_property(pck, GF_PROP_PCK_FILENAME, &PROP_STRING(manifest_name) );
		}
		if (ds)
			gf_filter_pck_set_property(pck, GF_PROP_PCK_HLS_REF, &PROP_LONGUINT( ds->hls_ref_id ) );
	}
	gf_filter_pck_send(pck);
}


static void dasher_forward_mpd(GF_DasherCtx *ctx, const char *manifest)
{
	u32 i, count, nb_periods, nb_streams;
	GF_XMLAttribute *cenc_att = NULL;
	GF_XMLAttribute *xlink_att = NULL;
	GF_XMLAttribute *ck_att = NULL;
	FILE *tmp = NULL;
	GF_MPD *mpd = gf_mpd_new();
	GF_List *recompute_sets = NULL;
	GF_DOMParser *dom = gf_xml_dom_new();
	//only UTF8 allowed (comes from gpac GF_PropString)
	GF_Err e = gf_xml_dom_parse_string(dom, (char *)manifest);
	if (e) goto err_exit;

	e = gf_mpd_init_from_dom(gf_xml_dom_get_root(dom), mpd, NULL);
	if (e) goto err_exit;

	nb_streams = gf_list_count(ctx->pids);
	nb_periods = gf_list_count(mpd->periods);
	for (i=0; i<nb_periods; i++) {
		u32 j;
		GF_MPD_AdaptationSet *set = NULL;
		GF_MPD_Representation *rep = NULL;
		GF_MPD_Period *period = gf_list_get(mpd->periods, i);
		for (j=0; j<nb_streams; j++) {
			Bool invalidate_set;
			GF_DashStream *ds = gf_list_get(ctx->pids, j);
			if (ds->muxed_base) continue;
			const GF_PropertyValue *ps = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_DASH_PERIOD_START);
			const GF_PropertyValue *repid = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_REP_ID);
			if (!ps || !repid) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't fetch period start or rep ID in forward mode, cannot forward\n"));
				goto err_exit;
			}
			if (period->start != ps->value.longuint) continue;
			dasher_get_set_and_rep(period, repid->value.string, &set, &rep);
			if (!set || !rep) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't locate adaptation set and period in source manifest in forward mode, cannot forward\n"));
				goto err_exit;
			}
			//copy/reset common encryption
			if (set->content_protection) {
				gf_mpd_del_list(set->content_protection, gf_mpd_descriptor_free, 1);
			}
			if (rep->content_protection) {
				gf_mpd_del_list(rep->content_protection, gf_mpd_descriptor_free, 1);
			}
			if (gf_list_count(ds->rep->content_protection)) {
				gf_list_del(rep->content_protection);
				rep->content_protection = dasher_get_content_protection_desc(ctx, ds, NULL);
			}
			if (gf_list_count(ds->set->content_protection)) {
				gf_list_del(set->content_protection);
				set->content_protection = dasher_get_content_protection_desc(ctx, ds, ds->set);
			}
			invalidate_set = dasher_merge_rep(ds, rep);
			//wait until we are all done
			if (invalidate_set) {
				if (!recompute_sets) recompute_sets = gf_list_new();
				if (gf_list_find(recompute_sets, set)<0)
					gf_list_add(recompute_sets, set);
			}
		}
	}
	//update sets - TODO

	//insert xmlns if needed
	count = gf_list_count(mpd->x_attributes);
	for (i=0; i<count; i++) {
		GF_XMLAttribute * att = gf_list_get(mpd->x_attributes, i);
		if (!strcmp(att->name, "xmlns:cenc")) cenc_att = att;
		if (!strcmp(att->name, "xmlns:xlink")) xlink_att = att;
		if (!strcmp(att->name, "xmlns:ck")) ck_att = att;

	}
	if (ctx->use_cenc && !cenc_att) {
		cenc_att = gf_xml_dom_create_attribute("xmlns:cenc", "urn:mpeg:cenc:2013");
		gf_list_add(mpd->x_attributes, cenc_att);
	}
	if (ctx->use_xlink && !xlink_att) {
		xlink_att = gf_xml_dom_create_attribute("xmlns:xlink", "http://www.w3.org/1999/xlink");
		gf_list_add(mpd->x_attributes, xlink_att);
	}
	if (ctx->use_clearkey && !ck_att) {
		ck_att = gf_xml_dom_create_attribute("xmlns:ck", "http://dashif.org/guidelines/clearKey");
		gf_list_add(mpd->x_attributes, ck_att);
	}


	dasher_check_chaining(ctx, "urn:mpeg:dash:mpd-chaining:2016", ctx->chain);
	dasher_check_chaining(ctx, "urn:mpeg:dash:fallback:2016", ctx->chain_fbk);


	//and send
	tmp = gf_file_temp(NULL);
	mpd->xml_namespace = ctx->mpd->xml_namespace;
	mpd->publishTime = dasher_get_utc(ctx);
	e = gf_mpd_write(mpd, tmp, ctx->cmpd);
	if (e) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Error serializing manifest in forward mode: %s\n", gf_error_to_string(e) ));
		e = GF_OK;
		goto err_exit;
	}
	dasher_transfer_file(tmp, ctx->opid, NULL, NULL, GF_FALSE);

err_exit:
	if (tmp) gf_fclose(tmp);
	gf_mpd_del(mpd);
	gf_xml_dom_del(dom);
	gf_list_del(recompute_sets);
	if (e)
		ctx->in_error = GF_TRUE;
}

static GF_Err dasher_write_index(GF_DasherCtx *ctx, GF_FilterPid *opid)
{
	u8 *data;
	u32 i, pos, count = gf_list_count(ctx->pids);
	u32 nb_rep_pos, nb_reps=0;
	GF_BitStream *bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);

	gf_bs_write_u32(bs, GF_4CC('G','H','I','D'));
	gf_bs_write_u32(bs, 0); //for future ext ?
	gf_bs_write_u32 (bs, ctx->mpd->segment_duration);
	gf_bs_write_u32 (bs, ctx->mpd->max_segment_duration);
	gf_bs_write_u64 (bs, ctx->mpd->media_presentation_duration);
	gf_bs_write_u64(bs, ctx->current_period->period->duration);
	gf_bs_write_utf8(bs, ctx->mpd->segment_template);

	nb_rep_pos = (u32) gf_bs_get_position(bs);
	gf_bs_write_u32(bs, 0);

	for (i=0; i<count; i++) {
		u8 flags=0;
		u32 j, nb_segs, rep_start;
		u32 props_start;
		GF_MPD_SegmentURL *s;
		GF_DashStream *ds = gf_list_get(ctx->pids, i);
		if (!ds || !ds->rep || !ds->rep->res_url || !ds->rep->segment_list) continue;

		nb_reps++;
		rep_start = (u32) gf_bs_get_position(bs);
		gf_bs_write_u32(bs, 0);

		gf_bs_write_utf8(bs, ds->rep->id);
		gf_bs_write_utf8(bs, ds->rep->res_url);
		gf_bs_write_u32(bs, ds->rep->trackID);
		s = gf_list_get(ds->rep->segment_list->segment_URLs, 0);
		gf_bs_write_u32(bs, s ? (u32) s->frag_start_offset : 0);
		gf_bs_write_u32(bs, ds->timescale);
		gf_bs_write_u32(bs, ds->rep->segment_list->timescale);
		gf_bs_write_u32(bs, ds->rep->bandwidth);
		gf_bs_write_u32(bs, (ds->pts_minus_cts<0) ? (u32) (-ds->pts_minus_cts) : 0);
		gf_bs_write_u32(bs, ds->rep->segment_list->sample_duration);
		gf_bs_write_u32(bs, ds->rep->segment_list->first_cts_offset);
		gf_bs_write_u32(bs, gf_list_count(ds->rep->segment_list->segment_URLs) );

		GF_MPD_SegmentURL *surl = gf_list_last(ds->rep->segment_list->segment_URLs);
		gf_bs_write_u8(bs, ds->set ? ds->set->starts_with_sap : ds->rep->starts_with_sap);
		if (surl->first_tfdt>0xFFFFFFFFUL) {
			flags |= 1;
		}
		if (surl->first_pck_seq>0xFFFFFFFFUL) {
			flags |= 1<<1;
		}
		if (ds->frag_start_offset) {
			flags |= 1<<2;
			if (surl->frag_start_offset > 0xFFFFFFFFUL) {
				flags |= 1<<3;
			}
		}
		if (ds->frag_first_ftdt) {
			flags |= 1<<4;
			if (surl->frag_tfdt > 0xFFFFFFFFUL) {
				flags |= 1<<5;
			}
		}
		if (ds->rep->segment_list->use_split_dur) {
			flags |= 1<<6;
		}
		gf_bs_write_u8(bs, flags);
		gf_bs_write_u16(bs, 0);
		//serialize all props
		props_start = (u32) gf_bs_get_position(bs);
		gf_bs_write_u32(bs, 0);

		u32 idx=0;
		while (1) {
			u32 k;
			u32 p4cc;
			const char *pname;
			const GF_PropertyValue *p = gf_filter_pid_enum_properties(ds->ipid, &idx, &p4cc, &pname);
			if (!p) break;
			switch (p4cc) {
			case GF_PROP_PID_ID:
			case GF_PROP_PID_URL:
			case GF_PROP_PID_FILEPATH:
			case GF_PROP_PID_FILE_EXT:
			case GF_PROP_PID_FILE_CACHED:
			case GF_PROP_PID_DOWN_SIZE:
			case GF_PROP_PID_DOWNLOAD_SESSION:
			case GF_PROP_PID_TRACK_NUM:
			case GF_PROP_PID_MEDIA_DATA_SIZE:
			case GF_PROP_PID_MAX_FRAME_SIZE:
			case GF_PROP_PID_AVG_FRAME_SIZE:
			case GF_PROP_PID_MAX_TS_DELTA:
			case GF_PROP_PID_CONSTANT_DURATION:
			case GF_PROP_PID_PLAYBACK_MODE:
			case GF_PROP_PID_CHAP_TIMES:
			case GF_PROP_PID_CHAP_NAMES:
			case GF_PROP_PID_SEI_LOADED:
				continue;
			default:
				break;
			}
			if (p->type == GF_PROP_POINTER) continue;

			if (p4cc) gf_bs_write_u32(bs, p4cc);
			else {
				gf_bs_write_u32(bs, 0);
				gf_bs_write_utf8(bs, pname);
				gf_bs_write_u32(bs, p->type);
			}

			switch (p->type) {
			case GF_PROP_SINT:
			case GF_PROP_UINT:
			case GF_PROP_4CC:
				gf_bs_write_u32(bs, p->value.uint);
				break;
			case GF_PROP_LSINT:
			case GF_PROP_LUINT:
				gf_bs_write_u64(bs, p->value.longuint);
				break;
			case GF_PROP_BOOL:
				gf_bs_write_u8(bs, p->value.boolean ? 1 : 0);
				break;
			case GF_PROP_FRACTION:
				gf_bs_write_u32(bs, p->value.frac.num);
				gf_bs_write_u32(bs, p->value.frac.den);
				break;
			case GF_PROP_FRACTION64:
				gf_bs_write_u64(bs, p->value.lfrac.num);
				gf_bs_write_u64(bs, p->value.lfrac.den);
				break;
			case GF_PROP_FLOAT:
				gf_bs_write_float(bs, FIX2FLT(p->value.fnumber) );
				break;
			case GF_PROP_DOUBLE:
				gf_bs_write_double(bs, p->value.number);
				break;
			case GF_PROP_VEC2I:
				gf_bs_write_u32(bs, p->value.vec2i.x);
				gf_bs_write_u32(bs, p->value.vec2i.y);
				break;
			case GF_PROP_VEC2:
				gf_bs_write_double(bs, p->value.vec2.x);
				gf_bs_write_double(bs, p->value.vec2.y);
				break;
			case GF_PROP_VEC3I:
				gf_bs_write_u32(bs, p->value.vec3i.x);
				gf_bs_write_u32(bs, p->value.vec3i.y);
				gf_bs_write_u32(bs, p->value.vec3i.z);
				break;
			case GF_PROP_VEC4I:
				gf_bs_write_u32(bs, p->value.vec4i.x);
				gf_bs_write_u32(bs, p->value.vec4i.y);
				gf_bs_write_u32(bs, p->value.vec4i.z);
				gf_bs_write_u32(bs, p->value.vec4i.w);
				break;
			case GF_PROP_STRING:
			case GF_PROP_STRING_NO_COPY:
			case GF_PROP_NAME:
				if (p4cc == GF_PROP_PID_DECODER_CONFIG_ENHANCEMENT) {
					u32 len = (u32) strlen(p->value.string)+1;
					gf_bs_write_u32(bs, len);
					gf_bs_write_data(bs, p->value.string, len);
				} else {
					gf_bs_write_utf8(bs, p->value.string);
				}
				break;

			case GF_PROP_DATA:
			case GF_PROP_DATA_NO_COPY:
			case GF_PROP_CONST_DATA:
				gf_bs_write_u32(bs, p->value.data.size);
				gf_bs_write_data(bs, p->value.data.ptr, p->value.data.size);
				break;

			//string list: memory is ALWAYS duplicated
			case GF_PROP_STRING_LIST:
				gf_bs_write_u32(bs, p->value.string_list.nb_items);
				for (k=0; k<p->value.string_list.nb_items; k++) {
					const char *str = p->value.string_list.vals[k];
					gf_bs_write_utf8(bs, str);
				}
				break;

			case GF_PROP_UINT_LIST:
			case GF_PROP_SINT_LIST:
			case GF_PROP_4CC_LIST:
				gf_bs_write_u32(bs, p->value.uint_list.nb_items);
				for (k=0; k<p->value.uint_list.nb_items; k++) {
					gf_bs_write_u32(bs, p->value.uint_list.vals[k]);
				}
				break;
			case GF_PROP_VEC2I_LIST:
				gf_bs_write_u32(bs, p->value.v2i_list.nb_items);
				for (k=0; k<p->value.uint_list.nb_items; k++) {
					gf_bs_write_u32(bs, p->value.v2i_list.vals[k].x );
					gf_bs_write_u32(bs, p->value.v2i_list.vals[k].y );
				}
				break;
			default:
				break;
			}
		}
		//last prop
		gf_bs_write_u32(bs, 0xFFFFFFFF);

		pos = (u32) gf_bs_get_position(bs);
		u32 psize = pos - props_start;
		gf_bs_seek(bs, props_start);
		gf_bs_write_u32(bs, psize);
		gf_bs_seek(bs, pos);

		//serialize all segments
		nb_segs = gf_list_count(ds->rep->segment_list->segment_URLs);
		for (j=0; j<nb_segs; j++) {
			s = gf_list_get(ds->rep->segment_list->segment_URLs, j);

			if (flags & 1) gf_bs_write_u64(bs, s->first_tfdt);
			else gf_bs_write_u32(bs, (u32) s->first_tfdt);

			if (flags & (1<<1)) gf_bs_write_u64(bs, s->first_pck_seq);
			else gf_bs_write_u32(bs, (u32) s->first_pck_seq);

			gf_bs_write_u32(bs, (u32) s->duration);

			if (flags & (1<<2)) {
				if (flags & (1<<3)) gf_bs_write_u64(bs, s->frag_start_offset);
				else gf_bs_write_u32(bs, (u32) s->frag_start_offset);
			}
			if (flags & (1<<4)) {
				if (flags & (1<<5)) gf_bs_write_u64(bs, s->frag_tfdt);
				else gf_bs_write_u32(bs, (u32) s->frag_tfdt);
			}
			if (flags & (1<<6)) {
				gf_bs_write_u32(bs, s->split_first_dur);
				gf_bs_write_u32(bs, s->split_last_dur);
			}
		}

		pos = (u32) gf_bs_get_position(bs);
		psize = pos - rep_start;
		gf_bs_seek(bs, rep_start);
		gf_bs_write_u32(bs, psize);
		gf_bs_seek(bs, pos);
	}

	pos = (u32) gf_bs_get_position(bs);
	gf_bs_seek(bs, nb_rep_pos);
	gf_bs_write_u32(bs, nb_reps);
	gf_bs_seek(bs, pos);

	GF_FilterPacket *dst = gf_filter_pck_new_alloc(opid, 1, &data);
	gf_free(data);
	u32 osize;
	gf_bs_get_content(bs, &data, &osize);
	gf_filter_pck_check_realloc(dst, data, osize);
	gf_filter_pck_set_framing(dst, GF_TRUE, GF_TRUE);
	gf_filter_pck_send(dst);
	gf_bs_del(bs);
	ctx->mpd->segment_template = NULL;
	return GF_OK;
}


static GF_Err dasher_write_and_send_manifest(GF_DasherCtx *ctx, u64 last_period_dur, Bool do_m3u8, Bool m3u8_second_pass, GF_FilterPid *opid, char *alt_name)
{
	void *last_signature;
	u8 sig[GF_SHA1_DIGEST_SIZE];
	GF_Err e;
	FILE *tmp;

	ctx->mpd->segment_template = ctx->template;
	if (ctx->do_index==1) {
		return dasher_write_index(ctx, opid);
	}
	if (ctx->from_index)
		ctx->mpd->m3u8_use_repid = GF_TRUE;

	tmp = gf_file_temp(NULL);
	if (!tmp) return GF_IO_ERR;

	if (do_m3u8) {
		GF_M3U8WriteMode mode = GF_M3U8_WRITE_ALL;
		if (ctx->from_index==IDXMODE_MANIFEST) mode = GF_M3U8_WRITE_MASTER;
		else if (ctx->from_index==IDXMODE_CHILD) mode = GF_M3U8_WRITE_CHILD;

		ctx->mpd->m3u8_time = ctx->hlsc;
		ctx->mpd->nb_hls_ext_master = ctx->hlsx.nb_items;
		ctx->mpd->hls_ext_master = (const char **) ctx->hlsx.vals;
		ctx->mpd->llhls_preload = ctx->ll_preload_hint;
		ctx->mpd->llhls_rendition_reports = ctx->ll_rend_rep;
		ctx->mpd->llhls_part_holdback = ctx->ll_part_hb;
		ctx->mpd->hls_abs_url = ctx->hls_absu;
		ctx->mpd->hls_audio_primary = ctx->hls_ap;

		if (ctx->llhls==GF_DASH_LL_HLS_BRSF)
			ctx->mpd->force_llhls_mode = m3u8_second_pass ? 2 : 1;
		else
			ctx->mpd->force_llhls_mode = 0;

		char *opath = ctx->explicit_mode ? gf_file_basename(ctx->out_path) : ctx->out_path;
		e = gf_mpd_write_m3u8_master_playlist(ctx->mpd, tmp, opath, ctx->mpd->periods, mode);
	} else {
		e = gf_mpd_write(ctx->mpd, tmp, ctx->cmpd);
	}
	ctx->mpd->segment_template = NULL;

	if (e) {
		if (e!=GF_NOT_READY) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] failed to write %s file: %s\n", do_m3u8 ? "M3U8" : "MPD", gf_error_to_string(e) ));
		} else {
			e = GF_OK;
		}
		gf_fclose(tmp);
		if (ctx->current_period->period)
			ctx->current_period->period->duration = last_period_dur;
		return e;
	}

	if (ctx->profile == GF_DASH_PROFILE_HBBTV_1_5_ISOBMF_LIVE) {
		if (gf_ftell(tmp) > 100 * 1024)
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] manifest MPD is too big for HbbTV 1.5. Limit is 100kB, current size is "LLU"kB\n", gf_ftell(tmp) / 1024));
	}

	gf_sha1_file_ptr(tmp, sig);
	if (do_m3u8) {
		last_signature = (void *) m3u8_second_pass ? ctx->last_hls2_signature : ctx->last_hls_signature;
	} else {
		last_signature = (void *) ctx->last_mpd_signature;
	}

	if (memcmp(sig, last_signature, GF_SHA1_DIGEST_SIZE)) {
		memcpy(last_signature, sig, GF_SHA1_DIGEST_SIZE);

		if (ctx->from_index!=IDXMODE_CHILD)
			dasher_transfer_file(tmp, opid, alt_name, NULL, GF_FALSE);
	}
	gf_fclose(tmp);
	return GF_OK;
}

static void dasher_update_dyn_bitrates(GF_DasherCtx *ctx)
{
	u32 i, count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (ds->dyn_bitrate) dasher_update_bitrate(ctx, ds);
	}
}

GF_Err dasher_send_manifest(GF_Filter *filter, GF_DasherCtx *ctx, Bool for_mpd_only)
{
	GF_Err e;
	u32 i, max_opid;
	FILE *tmp;
	u64 store_mpd_dur=0;
	u64 max_seg_dur=0;
	u64 last_period_dur;

	//manifest forwarding
	if (ctx->forward_mode == DASHER_FWD_ALL)
		return GF_OK;

	if (ctx->from_index>=IDXMODE_INIT)
		return GF_OK;

	if (ctx->profile == GF_DASH_PROFILE_DASHIF_INGEST)
		return GF_OK;

	if (ctx->dyn_rate)
		dasher_update_dyn_bitrates(ctx);

	ctx->mpd->publishTime = dasher_get_utc(ctx);
	if (ctx->utc_timing_type==DASHER_UTCREF_INBAND) {
		GF_MPD_Descriptor *d = gf_list_get(ctx->mpd->utc_timings, 0);
		if (d) {
			time_t gtime;
			struct tm *t;
			u32 sec;
			u32 ms;
			char szTime[100];
			if (d->value) gf_free(d->value);

			gtime = ctx->mpd->publishTime / 1000;
			sec = (u32)(ctx->mpd->publishTime / 1000);
			ms = (u32)(ctx->mpd->publishTime - ((u64)sec) * 1000);

			t = gf_gmtime(&gtime);
			sec = t->tm_sec;
			//see issue #859, no clue how this happened...
			if (sec > 60)
				sec = 60;
			snprintf(szTime, 100, "%d-%02d-%02dT%02d:%02d:%02d.%03dZ", 1900 + t->tm_year, t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min, sec, ms);
			d->value = gf_strdup(szTime);
		}
	}

	dasher_update_mpd(ctx);
	ctx->mpd->write_context = GF_FALSE;
	ctx->mpd->was_dynamic = GF_FALSE;
	if (ctx->dmode==GF_DASH_DYNAMIC_LAST)
		ctx->mpd->was_dynamic = GF_TRUE;

	if ((ctx->refresh>=0) && (ctx->dmode==GF_DASH_DYNAMIC)) {
		store_mpd_dur= ctx->mpd->media_presentation_duration;
	}

	if (ctx->sseg && ctx->mpd->max_segment_duration) {
		max_seg_dur = ctx->mpd->max_subsegment_duration = ctx->mpd->max_segment_duration;
		ctx->mpd->max_segment_duration = 0;
	}

	last_period_dur = 0;
	if (ctx->current_period->period) {
		last_period_dur = ctx->current_period->period->duration;
		if (ctx->dmode==GF_DASH_DYNAMIC) {
			ctx->current_period->period->duration = 0;
			ctx->mpd->media_presentation_duration = 0;
		}
	}

	if (ctx->index_max_seg_dur) {
		ctx->mpd->max_segment_duration = ctx->index_max_seg_dur;
		ctx->mpd->allow_empty_reps = 1;
	}
	if (ctx->index_media_duration)
		ctx->mpd->media_presentation_duration = ctx->index_media_duration;

	max_opid = (ctx->dual && ctx->opid_alt) ? 2 : 1;
	for (i=0; i < max_opid; i++) {
		Bool do_m3u8 = GF_FALSE;
		GF_FilterPid *opid;

		if (i==0) {
			if (max_opid>1) {
				do_m3u8 = ctx->opid_alt_m3u8 ? GF_FALSE : GF_TRUE;
			} else {
				do_m3u8 = ctx->do_m3u8;
			}
			opid = ctx->opid;
		} else {
			do_m3u8 = ctx->opid_alt_m3u8;
			opid = ctx->opid_alt;
		}
		if (do_m3u8 && for_mpd_only) {
			continue;
		}
		if ((ctx->llhls==GF_DASH_LL_HLS_BRSF) && do_m3u8)
			ctx->mpd->force_llhls_mode = 1;
		e = dasher_write_and_send_manifest(ctx, last_period_dur, do_m3u8, GF_FALSE, opid, NULL);
		if (e) return e;

		ctx->mpd->force_llhls_mode = 0;
	}

	if (ctx->current_period->period)
		ctx->current_period->period->duration = last_period_dur;

	if (store_mpd_dur) {
		ctx->mpd->media_presentation_duration = store_mpd_dur;
	}

	if (max_seg_dur) {
		ctx->mpd->max_segment_duration = (u32) max_seg_dur;
		ctx->mpd->max_subsegment_duration = 0;
	}
	if (ctx->def_max_seg_dur)
		ctx->mpd->max_segment_duration = (u32) ctx->def_max_seg_dur;

	if (ctx->do_m3u8) {
		Bool m3u8_second_pass = GF_FALSE;
		u32 j;
		GF_MPD_Period *period = gf_list_last(ctx->mpd->periods);
		GF_MPD_AdaptationSet *as;
		GF_MPD_Representation *rep;
		GF_FilterPid *opid;
		gf_assert(period);
		if (ctx->opid_alt_m3u8) opid = ctx->opid_alt;
		else opid = ctx->opid;

resend:
		i=0;
		while ( (as = (GF_MPD_AdaptationSet *) gf_list_enum(period->adaptation_sets, &i))) {
			j=0;
			while ( (rep = (GF_MPD_Representation *) gf_list_enum(as->representations, &j))) {
				if (rep->m3u8_var_file) {
					GF_DashStream *ds;
					char *outfile = rep->m3u8_var_name;
					Bool do_free = GF_FALSE;

					if (rep->m3u8_name) {
						outfile = rep->m3u8_name;
						if (ctx->out_path && (ctx->from_index<=IDXMODE_ALL) && !ctx->explicit_mode) {
							outfile = gf_url_concatenate(ctx->out_path, rep->m3u8_name);
							do_free = GF_TRUE;
						}
					}
					if (m3u8_second_pass) {
						char *sep;
						char *new_name = gf_strdup(outfile);

						sep = gf_file_ext_start(new_name);
						if (sep) sep[0] = 0;
						gf_dynstrcat(&new_name, "_IF", NULL);
						sep = gf_file_ext_start(outfile);
						if (sep)
							gf_dynstrcat(&new_name, sep, NULL);

						if (do_free) gf_free(outfile);
						outfile = new_name;
						do_free = GF_TRUE;
					}
					ds = rep->playback.udta;
					dasher_transfer_file(rep->m3u8_var_file, opid, outfile, ds, ctx->explicit_mode ? GF_TRUE : GF_FALSE);
					gf_fclose(rep->m3u8_var_file);
					rep->m3u8_var_file = NULL;
					if (do_free) gf_free(outfile);
				}
			}
		}

		if ((ctx->llhls==GF_DASH_LL_HLS_BRSF) && !m3u8_second_pass && ctx->out_path) {
			char *sep;
			char szAltName[GF_MAX_PATH];
			gf_strcpy(szAltName, ctx->out_path);
			sep = gf_file_ext_start(szAltName);
			if (sep) sep[0] = 0;
			gf_strcat(szAltName, "_IF");
			sep = gf_file_ext_start(ctx->out_path);
			if (sep) gf_strcat(szAltName, sep);

			ctx->mpd->force_llhls_mode = 2;
			e = dasher_write_and_send_manifest(ctx, last_period_dur, GF_TRUE, GF_TRUE, ctx->opid, szAltName);
			if (e) return e;

			m3u8_second_pass = GF_TRUE;
			goto resend;

		}
	}


	if (ctx->state) {
		tmp = gf_fopen(ctx->state, "w");
		if (!tmp) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] failed to open context MPD %s for write\n", ctx->state ));
			return GF_IO_ERR;
		}
		ctx->mpd->write_context = GF_TRUE;
		e = gf_mpd_write(ctx->mpd, tmp, ctx->cmpd);
		gf_fclose(tmp);
		ctx->mpd->write_context = GF_FALSE;
		if (e) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] failed to write MPD file: %s\n", gf_error_to_string(e) ));
		}
	}

	if (ctx->def_max_seg_dur)
		ctx->mpd->max_segment_duration = 0;
	return GF_OK;
}

static void dasher_reset_stream(GF_Filter *filter, GF_DashStream *ds, Bool is_destroy)
{
	dasher_scte35_clear_schedule(ds);
	//we do not remove the destination filter, it will be removed automatically once all remove_pids are called
	//removing it explicitly will discard the upper chain and any packets not yet processed
	ds->dst_filter = NULL;
	if (ds->seg_template) gf_free(ds->seg_template);
	if (ds->idx_template) gf_free(ds->idx_template);
	if (ds->init_seg) gf_free(ds->init_seg);
	if (ds->multi_pids) gf_list_del(ds->multi_pids);
	ds->multi_pids = NULL;
	if (ds->multi_tracks) gf_list_del(ds->multi_tracks);
	ds->multi_tracks = NULL;

	if (ds->init_base_64) gf_free(ds->init_base_64);
	ds->init_base_64 = NULL;

	if (ds->pending_segment_urls) gf_list_del(ds->pending_segment_urls);
	ds->pending_segment_urls = NULL;
	if (ds->pending_segment_states) gf_list_del(ds->pending_segment_states);
	ds->pending_segment_states = NULL;

	if (is_destroy) {
		if (ds->cues) gf_free(ds->cues);
		gf_list_del(ds->complementary_streams);
		gf_free(ds->rep_id);
		//string properties are locally copied
#define RESET_PROP_STR(_prop) \
		if (_prop) gf_free(_prop);

		RESET_PROP_STR(ds->src_url)
		RESET_PROP_STR(ds->template)
		RESET_PROP_STR(ds->lang)
		RESET_PROP_STR(ds->hls_vp_name)
		RESET_PROP_STR(ds->xlink)
		RESET_PROP_STR(ds->period_id)
		RESET_PROP_STR(ds->period_continuity_id)

#undef RESET_PROP_STR

		if (ds->packet_queue) {
			while (gf_list_count(ds->packet_queue)) {
				GF_FilterPacket *pck = gf_list_pop_front(ds->packet_queue);
				gf_filter_pck_unref(pck);
			}
			gf_list_del(ds->packet_queue);
		}
#ifndef GPAC_DISABLE_CRYPTO
		if (ds->cinfo) gf_crypt_info_del(ds->cinfo);
#endif
		return;
	}
	ds->init_seg = ds->seg_template = ds->idx_template = NULL;
	ds->split_set_names = GF_FALSE;
	ds->nb_sap_3 = 0;
	ds->nb_sap_4 = 0;
	ds->pid_id = 0;
	ds->force_timescale = 0;
	ds->period_pto = 0;
	ds->current_end_pts.num = ds->end_pts.num = 0;
	ds->current_end_pts.den = ds->end_pts.den = 0;
	ds->set = NULL;
	ds->owns_set = GF_FALSE;
	ds->rep = NULL;
	ds->muxed_base = NULL;
	ds->nb_comp = ds->nb_comp_done = 0;
	gf_list_reset(ds->complementary_streams);
	ds->inband_params = 0;
	ds->seg_start_time = 0;
	u32 seg_number_at_disc = ds->seg_number;
	ds->seg_number = ds->startNumber;
	//if mid-stream discontinuity, try to use a continuous segment numbering
	if (seg_number_at_disc && !ds->done) {
		GF_DasherCtx *ctx = gf_filter_get_udta(filter);
		//in sigfrag (manifest regeneration), do not use this option
		if (!ctx->sigfrag)
			ds->startNumber = ds->seg_number = seg_number_at_disc;
	}
	ds->nb_segments_purged = 0;
	ds->dur_purged = 0;
	ds->moof_sn_inc = 0;
	ds->moof_sn = 0;
	ds->seg_done = 0;
	ds->last_dts = 0;
	ds->ts_check_reload = GF_FALSE;
	ds->subdur_done = 0;
	if (ds->packet_queue) {
		while (gf_list_count(ds->packet_queue)) {
			GF_FilterPacket *pck = gf_list_pop_front(ds->packet_queue);
			gf_filter_pck_unref(pck);
		}
		ds->nb_sap_in_queue = 0;
	}
	ds->forced_period_switch = GF_FALSE;
}

void dasher_context_update_period_end(GF_DasherCtx *ctx)
{
	u32 i, count;

	if (!ctx->mpd) return;

	count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (!ds->rep) continue;
		if (!ds->rep->dasher_ctx) continue;
		if (!ctx->sflush && (ds->done == 1)) {
			ds->rep->dasher_ctx->done = 1;
		} else {
			ds->rep->dasher_ctx->done = 0;
			//store all dynamic parameters of the rep
			ds->rep->dasher_ctx->last_pck_idx = ds->nb_pck;
			ds->seek_to_pck = ds->nb_pck;
			ds->rep->dasher_ctx->seg_number = ds->seg_number;
			ds->rep->dasher_ctx->next_seg_start = ds->next_seg_start;
			ds->rep->dasher_ctx->first_cts = ds->first_cts;
			ds->rep->dasher_ctx->first_dts = ds->first_dts;
			//before the first packet this holds the time of the dropped ones
			ds->rep->dasher_ctx->time_origin = ds->rep_init ? ds->presentation_time_offset : 0;
			ds->rep->dasher_ctx->ts_offset = ds->ts_offset;
			ds->rep->dasher_ctx->segs_purged = ds->nb_segments_purged;
			ds->rep->dasher_ctx->dur_purged = ds->dur_purged;
			ds->rep->dasher_ctx->moof_sn = ds->moof_sn;
			ds->rep->dasher_ctx->moof_sn_inc = ds->moof_sn_inc;
			ds->rep->dasher_ctx->subdur_forced = ds->subdur_forced_use_period_dur ? GF_TRUE : GF_FALSE;
		}
		if (ctx->subdur) {
			ds->rep->dasher_ctx->cumulated_subdur = ds->cumulated_subdur + ctx->subdur;
			ds->rep->dasher_ctx->cumulated_dur = ((Double)ds->cumulated_dur) / ds->timescale;

		}
		ds->rep->dasher_ctx->nb_repeat = ds->nb_repeat;
		ds->rep->dasher_ctx->est_next_dts = ds->est_next_dts;
		ds->rep->dasher_ctx->end_pts = ds->end_pts;
		ds->rep->dasher_ctx->source_pid = ds->id;
		ds->rep->dasher_ctx->mpd_timescale = ds->mpd_timescale;
		ds->rep->dasher_ctx->last_dyn_period_id = ctx->last_dyn_period_id;

		gf_assert(ds->rep->dasher_ctx->init_seg);
		gf_assert(ds->rep->dasher_ctx->src_url);
		gf_assert(ds->rep->dasher_ctx->template_seg);
	}
}

void dasher_context_update_period_start(GF_DasherCtx *ctx)
{
	u32 i, j, count;

	if (!ctx->mpd) return;
	count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (!ds->rep) continue;
		if (ds->rep->dasher_ctx) continue;

		//store all static parameters of the rep
		GF_SAFEALLOC(ds->rep->dasher_ctx, GF_DASH_SegmenterContext);
		if (!ds->rep->dasher_ctx) return;

		ds->rep->dasher_ctx->done = 0;

		gf_assert(ds->init_seg);
		ds->rep->dasher_ctx->init_seg = gf_strdup(ds->init_seg);
		gf_assert(ds->src_url);
		ds->rep->dasher_ctx->src_url = gf_strdup(ds->src_url);
		gf_assert(ds->seg_template);
		ds->rep->dasher_ctx->template_seg = gf_strdup(ds->seg_template);
		if (ds->idx_template)
			ds->rep->dasher_ctx->template_idx = gf_strdup(ds->idx_template);

		ds->rep->dasher_ctx->pid_id = ds->pid_id;
		ds->rep->dasher_ctx->dep_pid_id = ds->dep_pid_id;
		ds->rep->dasher_ctx->period_start = ds->period_start;
		ds->rep->dasher_ctx->period_duration = ds->period_dur;
		ds->rep->dasher_ctx->multi_pids = ds->multi_pids ? GF_TRUE : GF_FALSE;
		ds->rep->dasher_ctx->dash_dur = ds->dash_dur;

		if (strcmp(ds->period_id, DEFAULT_PERIOD_ID)) {
			ds->rep->dasher_ctx->period_id = gf_strdup(ds->period_id);
		}

		ds->rep->dasher_ctx->owns_set = (ds->set->udta == ds) ? GF_TRUE : GF_FALSE;

		if (ds->rep->dasher_ctx->mux_pids) gf_free(ds->rep->dasher_ctx->mux_pids);
		ds->rep->dasher_ctx->mux_pids = NULL;
		for (j=0; j<count; j++) {
			char szMuxPID[10];
			GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, j);
			if (a_ds==ds) continue;
			if (a_ds->muxed_base != ds) continue;

			if (ds->rep->dasher_ctx->mux_pids)
				sprintf(szMuxPID, " %d", a_ds->id);
			else
				sprintf(szMuxPID, "%d", a_ds->id);

			gf_dynstrcat(&ds->rep->dasher_ctx->mux_pids, szMuxPID, NULL);
		}
	}
}

static GF_DashStream *dasher_get_stream(GF_DasherCtx *ctx, const char *src_url, u32 original_pid, const char *original_period_id, const char *original_rep_id)
{
	GF_DashStream *possible_match = NULL;
	u32 i, count = gf_list_count(ctx->pids);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->pids, i);
		if (ds->id != original_pid) continue;
		const char *period_id = ds->period_id;
		if (ds->period_id && !strcmp(ds->period_id, DEFAULT_PERIOD_ID))
			period_id = NULL;

		if ((!period_id && !original_period_id)
			|| (period_id && original_period_id && !strcmp(period_id, original_period_id))
		) {
			const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_REP_ID);
			if (original_rep_id && p && p->value.string && !strcmp(original_rep_id, p->value.string)) {
				return ds;
			}
		}
		if (src_url && ds->src_url && !strcmp(ds->src_url, src_url) ) possible_match = ds;
	}
	return possible_match;
}

static GF_Err dasher_reload_muxed_comp(GF_DasherCtx *ctx, GF_DashStream *base_ds, GF_MPD_Representation *base_rep_ctx, Bool check_only)
{
	GF_Err e = GF_OK;
	char *mux_pids = base_rep_ctx->dasher_ctx->mux_pids;
	while (mux_pids) {
		u32 pid_id;
		GF_DashStream *ds;
		char *sep = strchr(mux_pids, ' ');
		if (sep) sep[0] = 0;

		pid_id = atoi(mux_pids);
		ds = dasher_get_stream(ctx, base_ds->src_url, pid_id, base_rep_ctx->dasher_ctx->period_id, base_rep_ctx->id);
		if (ds) {
			if (!check_only) {
				if (ds->rep) gf_mpd_representation_free(ds->rep);
				ds->rep = NULL;
				ds->set = base_ds->set;
				ds->muxed_base = base_ds;
				base_ds->nb_comp ++;
				ds->nb_comp = 1;
				ds->done = base_ds->done;
				ds->subdur_done = base_ds->subdur_done;
				ds->period = ctx->current_period;

				gf_list_del_item(ctx->next_period->streams, ds);
				gf_list_add(ctx->current_period->streams, ds);
			}
		} else {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't find muxed PID %d in source %s, did you modify the source ?\n", pid_id, base_ds->src_url));
			e = GF_BAD_PARAM;
		}

		if (!sep) break;
		sep[0] = ' ';
		mux_pids = sep+1;

		if (e) return e;
	}
	return GF_OK;
}

//restore where the period and the segment times start, and where the last complete segment ends
static void dasher_reload_times(GF_DashStream *ds, GF_MPD_Representation *rep, GF_MPD_AdaptationSet *set)
{
	GF_DASH_SegmenterContext *state = rep->dasher_ctx;
	u64 *pto;
	//versions that did not save these times could write a period start that wrapped around, when samples are skipped at time 0.
	//With a 32-bit timescale it is always beyond 2^32 seconds, and the period starts at 0
	while ((pto = dasher_find_pto(rep, set)) && ds->mpd_timescale && (*pto / ds->mpd_timescale > GF_UINT_MAX))
		*pto = 0;
	ds->period_pto = pto ? *pto : 0;

	ds->presentation_time_offset = state->time_origin;
	ds->end_pts = state->end_pts;
	//in a state of these versions, they follow from the first packet and the next DTS
	if (!state->end_pts.den && state->est_next_dts) {
		s64 first_pts = (s64) state->first_cts + ds->pts_minus_cts;
		ds->presentation_time_offset = dasher_get_time_origin(ds, (first_pts > 0) ? (u64) first_pts : 0);
		ds->end_pts.num = state->est_next_dts + ds->presentation_time_offset;
		ds->end_pts.den = ds->timescale;
		rep->period_shift = dasher_get_period_shift(ds);
		//purging needs it, also when no new segment sets it
		rep->timescale = ds->timescale;
	}
	ds->current_end_pts = ds->end_pts;
}

static GF_Err dasher_reload_context(GF_Filter *filter, GF_DasherCtx *ctx)
{
	GF_Err e;
	Bool last_period_active = GF_FALSE;
	u32 i, j, k, nb_p, nb_as, nb_rep, count;
	GF_DOMParser *mpd_parser;

	ctx->first_context_load = GF_FALSE;

	if (!gf_file_exists(ctx->state)) return GF_OK;

	/* parse the MPD */
	mpd_parser = gf_xml_dom_new();
	e = gf_xml_dom_parse(mpd_parser, ctx->state, NULL, NULL);

	if (e != GF_OK) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Cannot parse MPD state %s: %s\n", ctx->state, gf_xml_dom_get_error(mpd_parser) ));
		gf_xml_dom_del(mpd_parser);
		return GF_URL_ERROR;
	}
	if (ctx->mpd) gf_mpd_del(ctx->mpd);
	ctx->mpd = gf_mpd_new();
	e = gf_mpd_init_from_dom(gf_xml_dom_get_root(mpd_parser), ctx->mpd, ctx->state);
	gf_xml_dom_del(mpd_parser);
	//test mode, strip URL path
	if (gf_sys_is_test_mode()) {
		count = gf_list_count(ctx->mpd->program_infos);
		for (i=0; i<count; i++) {
			GF_MPD_ProgramInfo *info = gf_list_get(ctx->mpd->program_infos, i);
			if (info->title && strstr(info->title, "generated by GPAC")) {
				gf_free(info->title);
				char tmp[256];
				char *name = strrchr(ctx->out_path, '/');
				if (!name) name = strrchr(ctx->out_path, '\\');
				if (!name) name = ctx->out_path;
				else name++;
				sprintf(tmp, "%s generated by GPAC", name);
				info->title = gf_strdup(tmp);
			}
		}
	}

	if (!ctx->mpd->xml_namespace)
		ctx->mpd->xml_namespace = "urn:mpeg:dash:schema:mpd:2011";

	if (e != GF_OK) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Cannot reload MPD state %s: %s\n", ctx->state, gf_error_to_string(e) ));
		gf_mpd_del(ctx->mpd);
		ctx->mpd = NULL;
		return GF_URL_ERROR;
	}

	//do a first pass to detect any potential changes in input config, if so consider the period over.
	GF_MPD_Period *first_active_p = NULL;
	nb_p = gf_list_count(ctx->mpd->periods);
	for (i=0; i<nb_p; i++) {
		u32 nb_done_in_period = 0;
		u32 nb_remain_in_period = 0;
		GF_List *restore_streams = gf_list_new();
		GF_MPD_Period *p = gf_list_get(ctx->mpd->periods, i);
		nb_as = gf_list_count(p->adaptation_sets);
		for (j=0; j<nb_as; j++) {
			GF_MPD_AdaptationSet *set = gf_list_get(p->adaptation_sets, j);
			nb_rep = gf_list_count(set->representations);
			for (k=0; k<nb_rep; k++) {
				GF_DashStream *ds;
				char *p_id;
				GF_MPD_Representation *rep = gf_list_get(set->representations, k);
				if (! rep->dasher_ctx) continue;
				if (!rep->mime_type && set->mime_type)
					rep->mime_type = gf_strdup(set->mime_type);

				//ensure we have the same settings - if not consider the dash stream has been resetup for a new period
				ds = dasher_get_stream(ctx, rep->dasher_ctx->src_url, rep->dasher_ctx->source_pid, rep->dasher_ctx->period_id, rep->id);
				if (ds && (gf_list_find(restore_streams, ds)>=0)) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Input PID pointing to multiple representations when reloading context %s, invalid state\n", ctx->state));
					ds = NULL;
					ctx->in_error = GF_TRUE;
				}
				if (!ds) {
					rep->dasher_ctx->done = 1;
					nb_done_in_period++;
					if (rep->dasher_ctx->last_dyn_period_id > ctx->last_dyn_period_id)
						ctx->last_dyn_period_id = rep->dasher_ctx->last_dyn_period_id;
					continue;
				}
				gf_list_add(restore_streams, ds);

				if (rep->dasher_ctx->done) {
					nb_done_in_period++;
					ds->nb_repeat = rep->dasher_ctx->nb_repeat + 1;
					if (rep->dasher_ctx->last_dyn_period_id > ctx->last_dyn_period_id)
						ctx->last_dyn_period_id = rep->dasher_ctx->last_dyn_period_id;
					continue;
				}

				p_id = DEFAULT_PERIOD_ID;
				if (rep->dasher_ctx->period_id) p_id = rep->dasher_ctx->period_id;

				if (ds->period_id && p_id && !strcmp(ds->period_id, p_id)) {
				} else if (!ds->period_id && !rep->dasher_ctx->period_id) {
				} else {
					rep->dasher_ctx->done = 1;
					nb_done_in_period++;
					continue;
				}
				if (ds->period_start.num * rep->dasher_ctx->period_start.den != rep->dasher_ctx->period_start.num * ds->period_start.den) {
					rep->dasher_ctx->done = 1;
					nb_done_in_period++;
					continue;
				}
				if (ds->period_dur.num * rep->dasher_ctx->period_duration.den != rep->dasher_ctx->period_duration.num * ds->period_dur.den) {
					rep->dasher_ctx->done = 1;
					nb_done_in_period++;
					continue;
				}
				//check we can reload muxed components - if not consider this source as removed
				if (rep->dasher_ctx->mux_pids) {
					e = dasher_reload_muxed_comp(ctx, ds, rep, GF_TRUE);
					if (e) {
						rep->dasher_ctx->done = 1;
						nb_done_in_period++;
						continue;
					}
				}
				nb_remain_in_period++;
			}
		}
		gf_list_del(restore_streams);

		if (nb_remain_in_period) {
			last_period_active = GF_TRUE;
			if (!first_active_p) first_active_p = p;
		}
		else if (nb_done_in_period && ctx->subdur  ) {
			//we are done but we loop the entire streams
			for (j=0; j<gf_list_count(ctx->pids); j++) {
				GF_DashStream *ds = gf_list_get(ctx->pids, j);
				ds->done = 0;
				ds->segment_started = GF_FALSE;
				ds->seg_done = GF_FALSE;
				ds->cumulated_dur = 0;
				ds->cumulated_subdur = 0;
			}
		}
	}

	if (!last_period_active) return GF_OK;
	ctx->current_period->period = first_active_p;
	gf_list_reset(ctx->current_period->streams);
	gf_list_del(ctx->next_period->streams);
	ctx->next_period->streams = gf_list_clone(ctx->pids);

	if (ctx->current_period->period->duration) {
		//reset last period duration and cumulated dur of MPD
		if (ctx->mpd->media_presentation_duration>ctx->current_period->period->duration)
			ctx->mpd->media_presentation_duration -= ctx->current_period->period->duration;
		else
			ctx->mpd->media_presentation_duration = 0;
		ctx->current_period->period->duration = 0;
	}

	u32 as_idx;
	nb_as = gf_list_count(ctx->current_period->period->adaptation_sets);
	for (as_idx=0; as_idx<nb_as; as_idx++) {
		GF_DashStream *set_ds = NULL;
		GF_List *multi_pids = NULL;
		Bool use_multi_pid_init = GF_FALSE;
		GF_MPD_AdaptationSet *set = gf_list_get(ctx->current_period->period->adaptation_sets, as_idx);
		nb_rep = gf_list_count(set->representations);
		for (k=0; k<nb_rep; k++) {
			GF_DashStream *ds;
			GF_MPD_Representation *rep = gf_list_get(set->representations, k);
			if (! rep->dasher_ctx) continue;

			ds = dasher_get_stream(ctx, rep->dasher_ctx->src_url, rep->dasher_ctx->source_pid, rep->dasher_ctx->period_id, rep->id);
			if (!ds) continue;

			//restore everything
			ds->done = rep->dasher_ctx->done;
			ds->seg_number = rep->dasher_ctx->seg_number;

			if (ds->init_seg) gf_free(ds->init_seg);
			ds->init_seg = gf_strdup(rep->dasher_ctx->init_seg);

			if (ds->seg_template) gf_free(ds->seg_template);
			ds->seg_template = gf_strdup(rep->dasher_ctx->template_seg);

			if (ds->idx_template) gf_free(ds->idx_template);
			ds->idx_template = rep->dasher_ctx->template_idx ? gf_strdup(rep->dasher_ctx->template_idx) : NULL;

			if (rep->dasher_ctx->period_id) {
				if (ds->period_id) gf_free(ds->period_id);
				ds->period_id = gf_strdup(rep->dasher_ctx->period_id);
			}

			ds->period_start = rep->dasher_ctx->period_start;
			if (!ds->period_start.den) {
				ds->period_start.num = 0;
				ds->period_start.den = 1000;
			}
			ds->period_dur = rep->dasher_ctx->period_duration;
			if (!ds->period_dur.den) {
				ds->period_dur.num = 0;
				ds->period_dur.den = 1;
			}
			ds->pid_id = rep->dasher_ctx->pid_id;
			ds->dep_pid_id = rep->dasher_ctx->dep_pid_id;
			ds->seek_to_pck = rep->dasher_ctx->last_pck_idx;
			ds->dash_dur = rep->dasher_ctx->dash_dur;
			if (!ds->dash_dur.den) {
				ds->dash_dur.num = 0;
				ds->dash_dur.den = 1;
			}
			ds->next_seg_start = rep->dasher_ctx->next_seg_start;
			ds->adjusted_next_seg_start = ds->next_seg_start;
			ds->first_cts = rep->dasher_ctx->first_cts;
			ds->first_dts = rep->dasher_ctx->first_dts;
			ds->ts_offset = rep->dasher_ctx->ts_offset;
			ds->est_next_dts = rep->dasher_ctx->est_next_dts;
			//with keep_ts, timestamps are trusted to continue the previous timeline: seed last_dts with the
			//estimated next DTS so that time discontinuity detection (cf td_detect) also operates across context
			//reloads, and flag a strict continuity check on the first packet - any backward DTS means the new
			//input overlaps the already published timeline
			if (ctx->keep_ts && ctx->td_detect && ds->est_next_dts) {
				ds->last_dts = ds->est_next_dts;
				ds->ts_check_reload = GF_TRUE;
			}
			ds->mpd_timescale = rep->dasher_ctx->mpd_timescale;
			ds->cumulated_dur = (u64) (rep->dasher_ctx->cumulated_dur * ds->timescale);
			ds->cumulated_subdur = rep->dasher_ctx->cumulated_subdur;
			//seed max period duration with the reloaded timeline end, otherwise the period duration collapses
			//to 0 if the period ends before any new packet is processed (e.g. period switch at first packet)
			if (ds->est_next_dts && ds->timescale) {
				ds->max_period_dur = ds->current_max_period_dur = gf_timestamp_rescale(ds->est_next_dts, ds->timescale, 1000);
			}
			dasher_reload_times(ds, rep, set);
			ds->rep_init = GF_TRUE;
			ds->subdur_done = rep->dasher_ctx->subdur_forced ? GF_TRUE : GF_FALSE;
			ds->subdur_forced_use_period_dur = 0;
			ds->nb_pck = 0;
			if (!ctx->subdur) {
				ds->nb_pck = ds->seek_to_pck;
				ds->seek_to_pck = 0;
			}
			ds->nb_segments_purged = rep->dasher_ctx->segs_purged;
			ds->dur_purged = rep->dasher_ctx->dur_purged;
			ds->moof_sn = rep->dasher_ctx->moof_sn;
			ds->moof_sn_inc = rep->dasher_ctx->moof_sn_inc;
			ctx->last_dyn_period_id = rep->dasher_ctx->last_dyn_period_id;

			if (ctx->store_seg_states && !ds->pending_segment_states)
				ds->pending_segment_states = gf_list_new();

			if (rep->segment_list && !ds->pending_segment_urls)
				ds->pending_segment_urls = gf_list_new();

			ds->owns_set = rep->dasher_ctx->owns_set;
			if (ds->owns_set) set_ds = ds;

			if (rep->dasher_ctx->done) {
				ds->done = 1;
				if (ds->rep) gf_mpd_representation_free(ds->rep);
				ds->rep = NULL;
				continue;
			}

			ds->nb_comp = 1;

			if (ds->rep) gf_mpd_representation_free(ds->rep);
			ds->rep = rep;
			ds->discontinuity_id = rep->discontinuity_id;

			if (ds->rep_id) gf_free(ds->rep_id);
			ds->rep_id = gf_strdup(rep->id);

			ds->set = set;
			rep->playback.udta = ds;
			if (ds->owns_set)
				set->udta = ds;
			if (rep->dasher_ctx->multi_pids)
				use_multi_pid_init = GF_TRUE;

			ds->period = ctx->current_period;
			if ((ds->codec_id==GF_CODECID_MHAS) || (ds->codec_id==GF_CODECID_MPHA)) {
				const GF_PropertyValue *prop = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_MHA_COMPATIBLE_PROFILES);
				if (prop) {
					ds->set->nb_alt_mha_profiles = prop->value.uint_list.nb_items;
					ds->set->alt_mha_profiles = prop->value.uint_list.vals;
				}
			}


			gf_list_del_item(ctx->next_period->streams, ds);

			//non-muxed component or main comp of muxed goes first in the list
			if (ds->nb_comp>1) {
				gf_list_insert(ctx->current_period->streams, ds, 0);
			} else {
				gf_list_add(ctx->current_period->streams, ds);
			}

			if (rep->dasher_ctx->mux_pids) {
				e = dasher_reload_muxed_comp(ctx, ds, rep, GF_FALSE);
				if (e) return e;
			}
		}
		if (!set_ds) {
			//this may be null if one of the input is not in the same period
			//also in case some edits of the context broke everything, just ignore
			continue;
		}
		set_ds->nb_rep = gf_list_count(set->representations);

		//if multi PID init, gather pids
		if (use_multi_pid_init) {
			multi_pids = gf_list_new();
			for (i=0; i<nb_rep; i++) {
				GF_MPD_Representation *rep = gf_list_get(set->representations, i);
				GF_DashStream *ds = rep->playback.udta;
				if (ds->owns_set) ds->multi_pids = multi_pids;
				gf_list_add(multi_pids, ds->ipid);
			}
		}
		count = gf_list_count(ctx->current_period->streams);
		for (i=0; i<nb_rep; i++) {
			GF_MPD_Representation *rep = gf_list_get(set->representations, i);
			GF_DashStream *ds = rep->playback.udta;
			if (!ds || ds->done) continue;
			//happens when reloading context without closing the filter
			if (ds->dst_filter || ds->opid) continue;

			//open destination, trashing init
			gf_assert(!ds->muxed_base);
			dasher_open_destination(filter, ctx, rep, ds->init_seg, GF_TRUE);

			dasher_open_pid(filter, ctx, ds, multi_pids, GF_TRUE);

			for (j=0; j<count; j++) {
				GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, j);
				if (a_ds->muxed_base != ds) continue;

				dasher_open_pid(filter, ctx, a_ds, multi_pids, GF_TRUE);
			}
		}
	}

	return GF_OK;
}

static void dasher_udpate_periods_and_manifest(GF_Filter *filter, GF_DasherCtx *ctx)
{
	if (!ctx->subdur_done) {
		ctx->last_dyn_period_id++;
		ctx->next_pid_id_in_period = 0;
	}
	//update duration
	dasher_update_period_duration(ctx, GF_TRUE);

	if (ctx->state)
		dasher_context_update_period_end(ctx);

	//we have a MPD ready, flush it
	if (!ctx->gencues && ctx->mpd)
		dasher_send_manifest(filter, ctx, GF_FALSE);
}

typedef struct
{
	GF_Fraction64 period_start;
	const char *period_id;
} PeriodInfo;

static u32 dasher_period_count(GF_List *streams_in /*GF_DashStream*/)
{
	u32 nb_periods, i, j;
	PeriodInfo *info;
	GF_List *pinfos = gf_list_new();

	for (i=0; i < gf_list_count(streams_in); i++) {
		Bool same_period = GF_FALSE;
		GF_DashStream *ds = gf_list_get(streams_in, i);
		//check if we already have a period info with same ID or same start time
		nb_periods = gf_list_count(pinfos);
		for (j=0; j < nb_periods; j++) {
			info = gf_list_get(pinfos, j);
			if (info->period_start.num * ds->period_start.den == ds->period_start.num * info->period_start.den) {
				same_period = GF_TRUE;
				break;
			}
			if (info->period_id && ds->period_id && !strcmp(info->period_id, ds->period_id)) {
				same_period = GF_TRUE;
				break;
			}
		}
		//nope, register it
		if (!same_period) {
			GF_SAFEALLOC(info, PeriodInfo);
			if (info) {
				info->period_start = ds->period_start;
				info->period_id = ds->period_id;
				gf_list_add(pinfos, info);
			}
		}
	}
	nb_periods = gf_list_count(pinfos);
	while (1) {
		info = gf_list_pop_back(pinfos);
		if (!info) break;
		gf_free(info);
	}
	gf_list_del(pinfos);

	return nb_periods;
}

static void dasher_init_utc(GF_Filter *filter, GF_DasherCtx *ctx)
{
	u8 *data=NULL;
	u64 remote_utc;
#ifdef GPAC_USE_DOWNLOADER
	GF_Err e;
	const char *cache_name;
	u32 size;
#endif
	GF_DownloadManager *dm;
	char *url;
	DasherUTCTimingType def_type = DASHER_UTCREF_NONE;

	ctx->utc_initialized = GF_TRUE;
	ctx->utc_timing_type = DASHER_UTCREF_NONE;
	if (!ctx->utcs) {
		return;
	}
	url = ctx->utcs;
	if (!strncmp(url, "xsd@", 4)) {
		def_type = DASHER_UTCREF_XSDATE;
		url += 4;
	}

	if (!strcmp(ctx->utcs, "inband")) {
		ctx->utc_timing_type = DASHER_UTCREF_INBAND;
		return;
	}
#ifndef GPAC_USE_DOWNLOADER
	GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[DASH] No download manager, cannot sync to remote UTC clock\n"));
	ctx->utc_timing_type = DASHER_UTCREF_NONE;
	return;
#else
	//create session
	if (!ctx->utc_sess) {
		dm  = gf_filter_get_download_manager(filter);
		if (!dm) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[DASH] Failed to get download manager, cannot sync to remote UTC clock\n"));
			return;
		}
		ctx->utc_sess = gf_dm_sess_new(dm, url, GF_NETIO_SESSION_MEMORY_CACHE|GF_NETIO_SESSION_NO_PROXY, NULL, NULL, &e);
		if (e) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[DASH] Failed to create session for remote UTC source %s: %s - local clock will be used instead\n", url, gf_error_to_string(e) ));
			return;
		}
		e = gf_dm_sess_process(ctx->utc_sess);
		if (e==GF_IP_NETWORK_EMPTY) {
			ctx->utc_initialized = GF_FALSE;
			return;
		}
	}
	//check we are done
	GF_NetIOStatus status;
	e = gf_dm_sess_get_stats(ctx->utc_sess, NULL, NULL, NULL, NULL, NULL, &status);
	if (status==GF_NETIO_DATA_TRANSFERED) e = GF_OK;
	else if (status==GF_NETIO_DATA_EXCHANGE) e = GF_NOT_READY;
	else if (status==GF_NETIO_STATE_ERROR) {}
	else if ((status==GF_NETIO_DISCONNECTED) && (e>=GF_OK))
		e = GF_OK;
	else
		e = GF_NOT_READY;

	if (e==GF_NOT_READY) {
		ctx->utc_initialized = GF_FALSE;
		return;
	}
	if (e<0) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[DASH] Failed to fetch remote UTC source %s: %s\n", url, gf_error_to_string(e) ));
		gf_dm_sess_del(ctx->utc_sess);
		ctx->utc_sess = NULL;
		return;
	}
	cache_name = gf_dm_sess_get_cache_name(ctx->utc_sess);
	gf_blob_get(cache_name, &data, &size, NULL);

	if (data) {
		//xsDate or isoDate - we always signal using iso
		if (strchr(data, 'T')) {
			remote_utc = gf_net_parse_date(data);
			if (remote_utc)
				ctx->utc_timing_type = def_type ? def_type : DASHER_UTCREF_ISO;
		}
		//ntp
		else if (sscanf(data, LLU, &remote_utc) == 1) {
			//ntp value not counted since 1900, assume format is seconds till 1 jan 1970
			if (remote_utc<=GF_NTP_SEC_1900_TO_1970) {
				remote_utc = remote_utc*1000;
			} else {
				remote_utc = gf_net_ntp_to_utc(remote_utc);
			}
			if (remote_utc)
				ctx->utc_timing_type = DASHER_UTCREF_NTP;
		}
	}
	gf_blob_release(cache_name);

	//no match, try http date
	if (!ctx->utc_timing_type) {
		const char *hdr = gf_dm_sess_get_header(ctx->utc_sess, "Date");
		if (hdr) {
			//http-head
			remote_utc = gf_net_parse_date(hdr);
			if (remote_utc)
				ctx->utc_timing_type = DASHER_UTCREF_HTTP_HEAD;
		}
	}

	if (!ctx->utc_timing_type) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[DASH] Failed to parse response %s from remote UTC source %s\n", data, url ));
	} else {
		ctx->utc_diff = (s32) ( (s64) gf_net_get_utc() - (s64) remote_utc );
		if (ABS(ctx->utc_diff) > 3600000) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Diff between local clock and remote %s is %d, way too large! Assuming 0 ms UTC diff\n", url, ctx->utc_diff));
			ctx->utc_diff = 0;
		} else {
			GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] Synchronized clock to remote %s - UTC diff (local - remote) %d ms\n", url, ctx->utc_diff));
		}
	}
	gf_dm_sess_del(ctx->utc_sess);
#endif
}


static GF_Err dasher_switch_period(GF_Filter *filter, GF_DasherCtx *ctx)
{
	u32 i, count, nb_done;
	char *period_id;
	const char *remote_xlink = NULL;
	const char *period_xlink = NULL;
	u64 remote_dur = 0;
	GF_DasherPeriod *p;
	GF_Fraction64 period_start, next_period_start;
	GF_DashStream *first_in_period=NULL;
	p = ctx->current_period;

	if (!ctx->gencues) {
		if (!ctx->out_path) {
			dasher_ensure_outpath(ctx);
		}
		if (ctx->current_period->period) {
			if (ctx->dyn_rate)
				dasher_update_dyn_bitrates(ctx);

			dasher_udpate_periods_and_manifest(filter, ctx);
		}
	}

	if (ctx->subdur_done || (ctx->current_period->period && (ctx->dmode == GF_MPD_TYPE_DYNAMIC_LAST)) )
		return GF_EOS;

	ctx->has_pending_discontinuity = GF_FALSE;
	if (ctx->current_period->period) {
		GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] End of Period %s\n", ctx->current_period->period->ID ? ctx->current_period->period->ID : ""));
	}
	ctx->is_period_restore = GF_FALSE;
	ctx->is_empty_period = GF_FALSE;

	//safety check at period switch, probe each first packet in case we have a reconfigure pending
	count = gf_list_count(ctx->pids);
	for (i=0; i<count;i++) {
		GF_DashStream *ds = gf_list_get(ctx->pids, i);
		gf_filter_pid_get_packet(ds->ipid);
	}

	//reset - don't destroy, it is in the MPD
	ctx->current_period->period = NULL;
	//switch
	ctx->current_period = ctx->next_period;
	ctx->next_period = p;
	ctx->on_demand_done = GF_FALSE;
	ctx->min_segment_start_time = ctx->last_min_segment_start_time = 0;

	//reset input pids and detach output pids
	count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count;i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (ds->opid && !ctx->gencues) {
			gf_filter_pid_remove(ds->opid);
			ds->opid = NULL;
		}
		dasher_reset_stream(filter, ds, GF_FALSE);
		if (ds->reschedule) {
			ds->reschedule = GF_FALSE;
			ds->done = 0;
		}
	}

	//figure out next period
	count = gf_list_count(ctx->current_period->streams);
	ctx->period_idx = 0;
	period_start.num = -1;
	period_start.den = 1;
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);

		if (ds->done) continue;
		if (ds->period_start.num < 0) {
			s32 pstart = (s32) -ds->period_start.num;
			if (!ctx->period_idx || (pstart < ctx->period_idx)) ctx->period_idx = pstart;
		} else {
			if ((period_start.num<0) || (ds->period_start.num * period_start.den < period_start.num * ds->period_start.den)) {
				period_start = ds->period_start;
				gf_assert(ds->period_start.den);
			}
		}
	}

	if (period_start.num >= 0)
		ctx->period_idx = 0;

	if (ctx->first_context_load) {
		GF_Err e = dasher_reload_context(filter, ctx);
		if (e) {
			ctx->setup_failure = e;
			return e;
		}
		if (ctx->current_period->period) ctx->is_period_restore = GF_TRUE;

		if (ctx->dmode==GF_DASH_DYNAMIC_LAST) {
			dasher_udpate_periods_and_manifest(filter, ctx);
			count = gf_list_count(ctx->pids);
			for (i=0; i<count; i++) {
				GF_DashStream *ds = gf_list_get(ctx->pids, i);
				gf_filter_pid_set_discard(ds->ipid, GF_TRUE);
			}
			return GF_EOS;
		}
	}

	//filter out PIDs which don't belong to this period
	count = gf_list_count(ctx->current_period->streams);
	period_id = NULL;
	for (i=0; i<count; i++) {
		Bool in_period=GF_TRUE;
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);

		if (ds->done) {
			in_period=GF_FALSE;
		} else if (!period_id) {
			period_id = ds->period_id;
			first_in_period = ds;
		} else if (strcmp(period_id, ds->period_id)) {
			in_period = GF_FALSE;
		}
		if (in_period) {
			if ((period_start.num>=0) && (ds->period_start.num * period_start.den != period_start.num * ds->period_start.den))
				in_period = GF_FALSE;
			else if ((ctx->period_idx>0) && ((s32) -ds->period_start.num != ctx->period_idx))
				in_period = GF_FALSE;

			if (!in_period && (first_in_period == ds))
				period_id = NULL;
		}

		//if not in period, move to next period
		if (!in_period) {
			gf_list_rem(ctx->current_period->streams, i);
			i--;
			count--;
			ds->period = NULL;
			gf_list_add(ctx->next_period->streams, ds);
			continue;
		}
		if (ds->stream_type == GF_STREAM_FILE) {
			if (ds->xlink) remote_xlink = ds->xlink;
			else ctx->is_empty_period = GF_TRUE;
			remote_dur = 0;
			if (ds->period_dur.den)
				remote_dur = (u64) (ds->period_dur.num * 1000) / ds->period_dur.den;
		} else if (!ctx->is_period_restore) {
			if (ds->xlink)
				period_xlink = ds->xlink;

			if (ctx->post_play_events) {
				GF_FilterEvent evt;

				GF_FEVT_INIT(evt, GF_FEVT_STOP, ds->ipid);
				gf_filter_pid_send_event(ds->ipid, &evt);

				gf_filter_pid_set_discard(ds->ipid, GF_FALSE);

				dasher_send_transport_hints(ctx, ds);

				GF_FEVT_INIT(evt, GF_FEVT_PLAY, ds->ipid);
				evt.play.speed = 1.0;
				gf_filter_pid_send_event(ds->ipid, &evt);
			}
		}
	}
	ctx->post_play_events = GF_FALSE;

	count = gf_list_count(ctx->current_period->streams);
	if (!count) {
		count = gf_list_count(ctx->next_period->streams);
		nb_done = 0;
		for (i=0; i<count; i++)	 {
			GF_DashStream *ds = gf_list_get(ctx->next_period->streams, i);
			if (ds->done) nb_done++;
		}
		if (nb_done == count) {
			GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] End of MPD (no more active streams)\n"));
			ctx->on_demand_done = GF_TRUE;
			return GF_EOS;
		}
	}

	//we need a new period unless created during reload, create it
	if (!ctx->is_period_restore) {
		ctx->current_period->period = gf_mpd_period_new();
		if (!ctx->mpd) dasher_setup_mpd(ctx);
		gf_list_add(ctx->mpd->periods, ctx->current_period->period);
	}

	if (remote_xlink) {
		ctx->current_period->period->xlink_href = gf_strdup(remote_xlink);
		ctx->current_period->period->duration = remote_dur;
	}
	else if (period_xlink) {
		ctx->current_period->period->xlink_href = gf_strdup(period_xlink);
	}


	gf_assert(period_id);

	next_period_start.num = -1;
	next_period_start.den = 1;
	if (period_start.num >= 0) {
		ctx->current_period->period->start = (u64)(period_start.num*1000 / period_start.den);
		//check next period start
		count = gf_list_count(ctx->next_period->streams);
		for (i=0; i<count; i++)	 {
			GF_DashStream *ds = gf_list_get(ctx->next_period->streams, i);
			if (ds->done) continue;
			if (ds->period_start.num * period_start.den < period_start.num * ds->period_start.den) continue;
			if ((next_period_start.num<0) || (next_period_start.num * ds->period_start.den > ds->period_start.num * next_period_start.den)) {
				next_period_start = ds->period_start;
			}
		}
		//check current period dur
		count = gf_list_count(ctx->current_period->streams);
		for (i=0; i<count; i++)	 {
			GF_Fraction64 dur;
			GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
			if (!ds->period_dur.den) continue;
			dur = period_start;
			if (ds->period_dur.den) {
				if (dur.den != ds->period_dur.den)
					dur.num += ds->period_dur.num * dur.den / ds->period_dur.den;
				else
					dur.num += ds->period_dur.num;
			}

			if ((next_period_start.num < 0) || (next_period_start.num * dur.den > dur.num * next_period_start.den))
				next_period_start = dur;
		}
		if (next_period_start.num > 0) {
			u64 next = next_period_start.num;
			if (next_period_start.den != period_start.den) {
				next *= period_start.den;
				next /= next_period_start.den;
			}
			ctx->current_period->period->duration = (u32) ( (next - period_start.num) * 1000 / period_start.den);
		}
	}

	//assign period ID if none specified
	if (strcmp(period_id, DEFAULT_PERIOD_ID)) {
		if (ctx->current_period->period->ID) gf_free(ctx->current_period->period->ID);
		ctx->current_period->period->ID = gf_strdup(period_id);
	}
	//assign ID if dynamic - if dash_ctx also assign ID since we could have moved from dynamic to static
	else if (!ctx->current_period->period->ID && ((ctx->dmode != GF_MPD_TYPE_STATIC) || ctx->state) ) {
		char szPName[50];
		sprintf(szPName, "DID%d", ctx->last_dyn_period_id + 1);
		if (ctx->current_period->period->ID) gf_free(ctx->current_period->period->ID);
		ctx->current_period->period->ID = gf_strdup(szPName);
	}

	//check all streams are ready
	ctx->period_not_ready = GF_FALSE;
	count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		//assign force_rep_end
		if (next_period_start.num > 0) {
			u64 next = next_period_start.num;
			if (next_period_start.den != period_start.den) {
				next *= period_start.den;
				next /= next_period_start.den;
			}

			ds->force_rep_end = (u64) ((next - period_start.num) * ds->timescale / period_start.den);
		}
		if (ds->dcd_not_ready) {
			ctx->period_not_ready = GF_TRUE;
		}
	}
	//not all streams are ready, cannot setup period yet
	if (ctx->period_not_ready)
		return GF_OK;

	GF_Err e = dasher_setup_period(filter, ctx, NULL);
	//update previous period duration and current period start now, otherwise we may have a wrong AST on the first segment(s)
	//hence warnings and possible remove
	dasher_update_period_duration(ctx, GF_TRUE);
	return e;
}

//set SSR (sub-segment representation) related descriptors
static GF_Err dasher_setup_ssr(GF_DasherCtx *ctx)
{
	u32 i, count;
	GF_Err e=GF_OK;
	const GF_PropertyValue *p;
	struct ssr_map {
		u32 main_as;
		u32 tune_in_as;
	};
	GF_List *ssr_mappings = gf_list_new();
	if (!ssr_mappings) return GF_OUT_OF_MEM;

	count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (!ds->owns_set) continue;
		p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_SSR);
		if (p && p->value.sint >= 0) {
			struct ssr_map *map = gf_malloc(sizeof(struct ssr_map));
			if (!map) {
				e = GF_OUT_OF_MEM;
				break;
			}
			map->main_as = p->value.sint;
			map->tune_in_as = ds->as_id;
			gf_list_add(ssr_mappings, map);
			GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] Stream %s, tune-in ASID set to %d\n", ds->src_url, map->tune_in_as));
		}
	}
	if (e) count = 0;

	for (i=0; i<count; i++) {
		u32 j;
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (!ds->owns_set) continue;

		GF_MPD_Descriptor *desc_ssr = NULL;
		GF_MPD_Descriptor *desc_ass = NULL; // adaptation-set-switching

		// Check if this AS has tune-in AS
		struct ssr_map *map = NULL;
		for (j = 0; j < gf_list_count(ssr_mappings); j++) {
			map = gf_list_get(ssr_mappings, j);
			if (map->main_as == ds->as_id) break;
			else map = NULL;
		}

		char value[256];
		if (map != NULL) {
			sprintf(value, "%d", map->tune_in_as);
			desc_ass = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:adaptation-set-switching:2016", value);
			if (!desc_ass) e = GF_OUT_OF_MEM;
			GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] Stream %s, ASID %d is the main AS of %d\n", ds->src_url, ds->as_id, map->tune_in_as));
		}

		p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_SSR);
		if (p) {
			if (p->value.sint < 0) {
				ds->set->ssr_mode = 1;
				// LL-HLS compatibility mode
				desc_ssr = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:ssr:2023", NULL);
				if (!desc_ssr) e = GF_OUT_OF_MEM;
				GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] Stream %s, ASID %d is using SSR with LL-HLS compatibility mode\n", ds->src_url, ds->as_id));
			} else {
				ds->set->ssr_mode = 2;
				sprintf(value, "%d", p->value.sint);
				desc_ssr = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:ssr:2023", value);
				if (!desc_ssr) e = GF_OUT_OF_MEM;
				desc_ass = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:adaptation-set-switching:2016", value);
				if (!desc_ass) e = GF_OUT_OF_MEM;
				GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] Stream %s, ASID %d is the tune-in AS\n", ds->src_url, ds->as_id));
			}
		}

		if (desc_ssr != NULL) gf_list_add(ds->set->essential_properties, desc_ssr);
		if (desc_ass != NULL) gf_list_add(ds->set->supplemental_properties, desc_ass);

		if (desc_ssr)
			ctx->store_seg_states = GF_TRUE;

		if (e) break;
	}
	while (gf_list_count(ssr_mappings)) {
		struct ssr_map *map = gf_list_pop_back(ssr_mappings);
		gf_free(map);
	}
	gf_list_del(ssr_mappings);
	return e;
}

static GF_Err dasher_setup_period(GF_Filter *filter, GF_DasherCtx *ctx, GF_DashStream *inject_ds)
{
	u32 i, count, j, nb_sets;
	Bool has_muxed_bases=GF_FALSE;
	const char *remote_xlink = NULL;
	Bool has_as_id = GF_FALSE;
	Bool has_deps = GF_FALSE;
	const GF_PropertyValue *prop;
	GF_Fraction64 min_dur, min_adur, max_adur;
	u32 srd_rep_idx;

	ctx->dyn_rate = GF_FALSE;
	ctx->use_cues = GF_FALSE;
	min_dur.num = min_adur.num = max_adur.num = 0;
	min_dur.den = min_adur.den = max_adur.den = 1;
	srd_rep_idx = 2; //2 for compat with old arch
	ctx->min_cts_period.num = 0;
	ctx->min_cts_period.den = 0;

	count = gf_list_count(ctx->current_period->streams);
	//setup representations
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (inject_ds && (ds != inject_ds))
			continue;

		if (ds->stream_type == GF_STREAM_FILE) {
			if (ds->xlink) remote_xlink = ds->xlink;
		} else if (!ctx->is_period_restore) {
			//setup representation - the representation is created independently from the period
			dasher_setup_rep(ctx, ds, &srd_rep_idx);
		}
	}

	//setup representation dependency / components (muxed)
	for (i=0; i<count; i++) {
		Bool remove = GF_FALSE;
		GF_DashStream *ds_video=NULL;
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (inject_ds && (ds != inject_ds))
			continue;

		ds->period = ctx->current_period;
		ds->last_period = ds->period->period;

		if (ds->dyn_bitrate) ctx->dyn_rate = GF_TRUE;
		if (ds->inband_cues || ds->cues)
			ctx->use_cues = GF_TRUE;

		if (ctx->loop) {
			prop = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_DURATION);
			//only check true media dur
			if (prop && prop->value.lfrac.den && (prop->value.lfrac.num>0)) {
				GF_Fraction64 d;
				d.num = prop->value.lfrac.num;
				d.den = prop->value.lfrac.den;
				if (ds->clamped_dur.num && (ds->clamped_dur.num * d.den < d.num * ds->clamped_dur.den)) {
					d = ds->clamped_dur;
				}

				if (ds->stream_type == GF_STREAM_AUDIO) {
					if (d.num * max_adur.den > max_adur.num * d.den) max_adur = d;
					if (!min_adur.num || (d.num * min_adur.den < min_adur.num * d.den)) min_adur = d;
				} else {
					if (!min_dur.num || (d.num * min_dur.den < min_dur.num * d.den)) min_dur = d;
				}
			}
		}

		if (ds->stream_type == GF_STREAM_FILE) {
			remove = GF_TRUE;
		} else if (remote_xlink) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] period uses xlink but other media source %s, ignoring source\n", ds->src_url));
			remove = GF_TRUE;
		} else if (ctx->is_empty_period) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] empty period defined but other media source %s, ignoring source\n", ds->src_url));
			remove = GF_TRUE;
		}

		if (remove) {
			ds->done = 1;
			ds->period = NULL;
			gf_list_rem(ctx->current_period->streams, i);
			gf_list_add(ctx->next_period->streams, ds);
			i--;
			count--;
			continue;
		}

		if (ctx->gencues)
			ds->set_period_switch = GF_TRUE;

		if (ctx->is_period_restore) continue;

		//add period descriptors
		dasher_add_descriptors(&ctx->current_period->period->x_children, ds->p_period_desc);
		//add representation descriptors
		dasher_add_descriptors(&ds->rep->x_children, ds->p_rep_desc);

		if (ds->muxed_base) continue;

		if (ds->stream_type==GF_STREAM_VISUAL)
			ds_video = ds;

		ds->skip_tpl_reuse = GF_FALSE;
		// period resume (end of content replacement/splice/...): if using templates, check if period ID is used, if not force startNumber to resume
		prop = gf_filter_pid_get_property_str(ds->ipid, "period_resume");
		if (prop && prop->value.string && ctx->tpl && ds->mpd_timescale) {
			char *template = ds->template;
			if (!template) template = ctx->template;
			if (
				//undefined period name
				!prop->value.string[0]
				//template dor not resolve against period name
				|| (template && !strstr(template, "$Period$"))
			) {
				u64 seg_duration = (u64)(ds->dash_dur.num) * ds->mpd_timescale / ds->dash_dur.den;
				u64 period_start = ds->mpd_timescale * ctx->mpd->media_presentation_duration / 1000;
				u64 num = period_start / seg_duration;
				if (num * seg_duration < period_start)
					num++;
				ds->startNumber = (u32) (num+1);
				ds->skip_tpl_reuse = GF_TRUE;
			}
		}

		ds->nb_comp = 1;

		for (j=0; j<count; j++) {
			GF_DashStream *a_ds;
			if (i==j) continue;
			a_ds = gf_list_get(ctx->current_period->streams, j);
			if (a_ds->dep_id && (a_ds->src_id==ds->src_id) && (a_ds->dep_id==ds->id) ) {
				gf_list_add(ds->complementary_streams, a_ds);
				has_deps = GF_TRUE;
				if (!a_ds->rep->dependency_id) {
					a_ds->rep->dependency_id = gf_strdup(ds->rep->id);
				}
			}
			//check if this rep should be muxed: same rep ID, not raw format, not CMAF
			if (a_ds->muxed_base) {
				//happens when we switch base_ds to use video one
				if (a_ds->muxed_base == ds) ds->nb_comp++;
				continue;
			}
			if (ctx->muxtype==DASHER_MUX_RAW) continue;
			if (ctx->cmaf) continue;
			if (strcmp(a_ds->rep_id, ds->rep_id)) continue;
			else if (ctx->sigfrag) {
				if (a_ds->src_url && ds->src_url && strcmp(a_ds->src_url, ds->src_url)) continue;
			}
			if (a_ds->template && ds->template && strcmp(a_ds->template, ds->template)) continue;


			if (!ds_video && (a_ds->stream_type==GF_STREAM_VISUAL))
				ds_video = a_ds;

			a_ds->muxed_base = ds;
			a_ds->dash_dur = ds->dash_dur;
			has_muxed_bases = GF_TRUE;
			ds->nb_comp++;

			if (ctx->bs_switch==DASHER_BS_SWITCH_MULTI) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Bitstream Switching mode \"multi\" is not supported with multiplexed representations, disabling bitstream switching\n"));
				ctx->bs_switch = DASHER_BS_SWITCH_OFF;
			}
			if (!ds->rep->codecs || !strstr(ds->rep->codecs, a_ds->rep->codecs)) {
				gf_dynstrcat(&ds->rep->codecs, a_ds->rep->codecs, ",");
			}

			if (ctx->profile == GF_DASH_PROFILE_AVC264_LIVE) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Muxed representations not allowed in DASH-IF AVC264 live profile\n\tswitching to regular live profile\n"));
				ctx->profile = GF_DASH_PROFILE_LIVE;
			} else if (ctx->profile == GF_DASH_PROFILE_HBBTV_1_5_ISOBMF_LIVE) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Muxed representations not allowed in HbbTV 1.5 ISOBMFF live profile\n\tswitching to regular live profile\n"));
				ctx->profile = GF_DASH_PROFILE_LIVE;
			} else if (ctx->profile == GF_DASH_PROFILE_AVC264_ONDEMAND) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Muxed representations not allowed in DASH-IF AVC264 onDemand profile\n\tswitching to regular onDemand profile\n"));
				ctx->profile = GF_DASH_PROFILE_ONDEMAND;
			} else if (ctx->profile == GF_DASH_PROFILE_DASHIF_LL) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Muxed representations not allowed in DASH-IF Low Latency profile\n\tswitching to regular live profile\n"));
				ctx->profile = GF_DASH_PROFILE_LIVE;
			}
		}
		//use video as main stream for segmentation of muxed sources
		if (ds_video && (ds_video != ds)) {
			u32 nb_comp = ds->nb_comp;
			for (j=0; j<count; j++) {
				GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, j);
				if ((a_ds->muxed_base==ds) || (a_ds==ds)) {
					if (a_ds == ds_video) {
						a_ds->muxed_base = NULL;
						a_ds->nb_comp = nb_comp;
						if (a_ds->rep->codecs) gf_free(a_ds->rep->codecs);
						a_ds->rep->codecs = ds->rep->codecs;
						ds->rep->codecs = NULL;
					} else {
						a_ds->muxed_base = ds_video;
						a_ds->nb_comp = 1;
					}
				}
			}
		}

		if ((u32) ds->dash_dur.num * 1000 > ctx->def_max_seg_dur * ds->dash_dur.den )
			ctx->def_max_seg_dur = (u32) ((ds->dash_dur.num * 1000) / ds->dash_dur.den);
	}

	if (ctx->sigfrag) {
		Bool has_rep_conflict = GF_FALSE;
		//make sure all representations have unique ids
		for (i=0; i<count; i++) {
			u32 nb_changed=0;
			GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
			if (ds->muxed_base) continue;
			for (j=0; j<count; j++) {
				char szRep[20];
				GF_DashStream *a_ds;
				if (j == i) continue;
				a_ds = gf_list_get(ctx->current_period->streams, j);
				if (a_ds->muxed_base) continue;

				if (strcmp(ds->rep_id, a_ds->rep_id)) continue;
				if (ds->template && strstr(ds->template, "$RepresentationID$")) {
					has_rep_conflict = GF_TRUE;
					continue;
				}

				nb_changed++;
				sprintf(szRep, "%d", nb_changed);
				gf_free(a_ds->rep_id);
				a_ds->rep_id = NULL;
				gf_dynstrcat(&a_ds->rep_id, ds->rep_id, NULL);
				gf_dynstrcat(&a_ds->rep_id, "_", NULL);
				gf_dynstrcat(&a_ds->rep_id, szRep, NULL);
				gf_free(a_ds->rep->id);
				a_ds->rep->id = gf_strdup(a_ds->rep_id);
			}
		}
		if (has_rep_conflict && ctx->do_mpd) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Several representations with same ID and using $RepresentationID$ template, cannot change IDs. Resulting MPD is not strictly DASH compliant\n"));
		}
	}

	if (ctx->loop && max_adur.num) {
		if (max_adur.num * min_adur.den != min_adur.num * max_adur.den) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Audio streams in the period have different durations (min "LLU"/"LLD", max "LLU"/"LLD"), may result in bad synchronization while looping\n", min_adur.num, min_adur.den, max_adur.num, max_adur.den));
		}
		//if flush forced do NOT adjust clamp duration
		if (!ctx->sflush) {
			for (i=0; i<count; i++) {
				GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
				if (ds->duration.num * max_adur.den > max_adur.num * ds->duration.den) {
					GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Input %s: max audio duration "LLU"/"LLD" in the period is less than duration "LLU"/"LLD", clamping will happen\n", ds->src_url, max_adur.num, max_adur.den, ds->duration.num, ds->duration.den ));
				}
				ds->clamped_dur = max_adur;
			}
		}
	}


	if (ctx->is_period_restore) return GF_OK;

	if (has_deps) {
		for (i=0; i<count; i++) {
			GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
			//assign rep bitrates
			if (ds->dep_id)
				ds->rep->bandwidth = dasher_get_dep_bitrate(ctx, ds);

			if (gf_list_count(ds->complementary_streams)) {
				u32 nb_str = gf_list_count(ds->complementary_streams);
				ds->moof_sn_inc = 1+nb_str;
				ds->moof_sn = 1;
				for (j=0; j<nb_str; j++) {
					GF_DashStream *a_ds = gf_list_get(ds->complementary_streams, j);
					a_ds->moof_sn_inc = ds->moof_sn_inc;
					a_ds->moof_sn = ds->moof_sn + 1 + j;
				}
			}
		}
	}

	//moved all mux components after the base one, so that we do the segmentation on the main component
	if (has_muxed_bases) {
		//setup reps in adaptation sets
		for (i=0; i<count; i++) {
			GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
			if (!ds->muxed_base) continue;
			gf_list_rem(ctx->current_period->streams, i);
			gf_list_add(ctx->current_period->streams, ds);
		}
	}

	//setup reps in adaptation sets
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (ds->muxed_base) continue;
		//already setup
		if (ds->set) continue;

		//not setup, create new AS
		ds->set = gf_mpd_adaptation_set_new();
		ds->owns_set = GF_TRUE;
		//only set hls intra for visual stream if we know for sure
		if ((ds->stream_type==GF_STREAM_VISUAL) && (ds->sync_points_type==DASHER_SYNC_NONE)) {
			ds->set->intra_only = GF_TRUE;
		}
		if (ctx->llhls) {
			ds->set->use_hls_ll = GF_TRUE;
			const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_DASH_FDUR);
			if (p && p->value.frac.den)
				ds->set->hls_ll_target_frag_dur = ((Double)p->value.frac.num) / p->value.frac.den;
			else if (ctx->cdur.den)
				ds->set->hls_ll_target_frag_dur = ((Double)ctx->cdur.num) / ctx->cdur.den;
		}
		ds->set->udta = ds;
		if (ds->period_continuity_id) {
			GF_FilterPacket *pck = gf_filter_pid_get_packet(ds->ipid);
			if (pck && (gf_filter_pck_get_cts(pck) != ds->period_continuity_next_cts)) {
				gf_free(ds->period_continuity_id);
				ds->period_continuity_id = NULL;
			} else {
				GF_MPD_Descriptor *desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:period-continuity:2015", ds->period_continuity_id);
				gf_list_add(ds->set->supplemental_properties, desc);
			}
		}
		ds->period_continuity_next_cts = 0;
		prop = gf_filter_pid_get_property_str(ds->ipid, "start_with_sap");
		if (prop) ds->set->starts_with_sap = prop->value.uint;


		if (ctx->mha_compat && ((ds->codec_id==GF_CODECID_MHAS) || (ds->codec_id==GF_CODECID_MPHA))) {
			prop = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_MHA_COMPATIBLE_PROFILES);
			if (prop) {
				ds->set->nb_alt_mha_profiles = prop->value.uint_list.nb_items;
				ds->set->alt_mha_profiles = prop->value.uint_list.vals;
				ds->set->alt_mha_profiles_only = (ctx->mha_compat==DASHER_MPHA_COMP_ONLY) ? GF_TRUE : GF_FALSE;
			}
		}

		if (!ds->set->representations)
			ds->set->representations = gf_list_new();
		if (!ds->period->period->adaptation_sets)
			ds->period->period->adaptation_sets = gf_list_new();
		gf_list_add(ds->period->period->adaptation_sets, ds->set);

		gf_list_add(ds->set->representations, ds->rep);
		ds->nb_rep = 1;

		//add non-conditional adaptation set descriptors
		dasher_add_descriptors(&ds->set->x_children, ds->p_as_any_desc);
		//new AS, add conditional adaptation set descriptors
		dasher_add_descriptors(&ds->set->x_children, ds->p_as_desc);

		if (ds->as_id) has_as_id = GF_TRUE;
		//for each following, check if same AS is possible
		for (j=i+1; j<count; j++) {
			GF_DashStream *a_ds;
			a_ds = gf_list_get(ctx->current_period->streams, j);
			//we add to the adaptation set even if shared rep, we will remove it when assigning templates and pids
			if (dasher_same_adaptation_set(ctx, ds, a_ds)) {
				a_ds->set = ds->set;

				gf_list_add(ds->set->representations, a_ds->rep);
				ds->nb_rep++;
				//add non-conditional adaptation set descriptors
				dasher_add_descriptors(&ds->set->x_children, a_ds->p_as_any_desc);
			} else if (ds->as_id && (ds->as_id==a_ds->as_id)){
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[DASH] Streams not switchable (codec %s vs %s) but same ASID requested, ignoring ASID\n", gf_codecid_file_ext(ds->codec_id), gf_codecid_file_ext(a_ds->codec_id) ));
			}
		}
	}
	if (has_as_id) {
		for (i=0; i<count; i++) {
			GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
			if (!ds->owns_set) continue;
			for (j=i+1; j<count; j++) {
				GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, j);
				//avoid as id duplicates
				if (ds->owns_set && a_ds->owns_set && (a_ds->as_id == ds->as_id)) {
					a_ds->as_id = 0;
				}
			}
		}
	}

	//we need a pass on adaptation sets to figure out if they share the same source URL
	//in case we use file name in templates
	nb_sets = gf_list_count(ctx->current_period->period->adaptation_sets);
	for (i=0; i<nb_sets; i++) {
		GF_DashStream *ds;
		GF_MPD_Representation *rep;
		GF_MPD_AdaptationSet *set;

		if (ctx->sigfrag)
			break;

		set = gf_list_get(ctx->current_period->period->adaptation_sets, i);
		gf_assert(set);
		rep = gf_list_get(set->representations, 0);
		gf_assert(rep);
		ds = rep->playback.udta;

		if (inject_ds && (ds != inject_ds))
			continue;

		if (!dasher_template_use_source_url(ds->template ? ds->template : ctx->template))
			continue;

		for (j=i+1; j<nb_sets; j++) {
			Bool split_init = GF_FALSE;
			const GF_PropertyValue *p1, *p2;
			GF_DashStream *a_ds;

			set = gf_list_get(ctx->current_period->period->adaptation_sets, j);
			rep = gf_list_get(set->representations, 0);
			gf_assert(rep);
			a_ds = rep->playback.udta;

			if (!dasher_template_use_source_url(a_ds->template ? a_ds->template : ctx->template))
				continue;

			p1 = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_URL);
			p2 = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_URL);
			if (p1 && p2) {
				if (gf_props_equal(p1, p2)) split_init = GF_TRUE;
			} else {
				p1 = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_FILEPATH);
				p2 = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_FILEPATH);
				if (p1 && p2 && gf_props_equal(p1, p2)) split_init = GF_TRUE;
			}

			if (split_init) {
				ds->split_set_names = GF_TRUE;
				a_ds->split_set_names = GF_TRUE;
			}
		}
	}

	/*HbbTV 1.5 ISO live specific checks*/
	if (ctx->profile == GF_DASH_PROFILE_HBBTV_1_5_ISOBMF_LIVE) {
		u32 nb_periods = dasher_period_count(ctx->current_period->streams);
		if (nb_sets > 16) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[DASH] Max 16 adaptation sets in HbbTV 1.5 ISO live profile\n\tswitching to DASH AVC/264 live profile\n"));
			ctx->profile = GF_DASH_PROFILE_AVC264_LIVE;
		}
		if (nb_periods > 32) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[DASH] Max 32 periods in HbbTV 1.5 ISO live profile\n\tswitching to regular DASH AVC/264 live profile\n"));
			ctx->profile = GF_DASH_PROFILE_AVC264_LIVE;
		}
		if (ctx->segdur.num < (s32) ctx->segdur.den) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[DASH] Min segment duration 1s in HbbTV 1.5 ISO live profile\n\tcapping to 1s\n"));
			ctx->segdur.num = 1;
			ctx->segdur.den = 1;
		}
		if (ctx->segdur.num > 15 * (s32) ctx->segdur.den) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[DASH] Max segment duration 15s in HbbTV 1.5 ISO live profile\n\tcapping to 15s\n"));
			ctx->segdur.num = 15;
			ctx->segdur.den = 1;
		}
	}

	//init UTC reference time for dynamic
	if (!ctx->mpd->availabilityStartTime && (ctx->dmode!=GF_MPD_TYPE_STATIC) && !inject_ds) {
		u64 dash_start_date = ctx->ast ? (1+gf_net_parse_date(ctx->ast)) : 0;

		if (ctx->utc_timing_type != DASHER_UTCREF_NONE) {
			if (!gf_list_count(ctx->mpd->utc_timings) ) {
				Bool dashif_ok = GF_FALSE;
				GF_MPD_Descriptor *utc_t;
				char *url = ctx->utcs;
				if (!strncmp(url, "xsd@", 4)) url += 4;

				GF_SAFEALLOC(utc_t, GF_MPD_Descriptor);
				utc_t->value = gf_strdup(url);
				switch (ctx->utc_timing_type) {
				case DASHER_UTCREF_HTTP_HEAD:
					utc_t->scheme_id_uri = gf_strdup("urn:mpeg:dash:utc:http-head:2014");
					break;
				case DASHER_UTCREF_XSDATE:
					utc_t->scheme_id_uri = gf_strdup("urn:mpeg:dash:utc:http-xsdate:2014");
					dashif_ok = GF_TRUE;
					break;
				case DASHER_UTCREF_ISO:
					utc_t->scheme_id_uri = gf_strdup("urn:mpeg:dash:utc:http-iso:2014");
					dashif_ok = GF_TRUE;
					break;
				case DASHER_UTCREF_NTP:
					utc_t->scheme_id_uri = gf_strdup("urn:mpeg:dash:utc:http-ntp:2014");
					dashif_ok = GF_TRUE;
					break;
				case DASHER_UTCREF_INBAND:
					utc_t->scheme_id_uri = gf_strdup("urn:mpeg:dash:utc:direct:2014");
					break;
				default:
					break;
				}
				if (!dashif_ok && (ctx->profile==GF_DASH_PROFILE_DASHIF_LL)) {
					GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] UTC reference %s allowed in DASH-IF Low Latency profile\n\tswitching to regular live profile\n", utc_t->scheme_id_uri));
					ctx->profile = GF_DASH_PROFILE_LIVE;
				}
				if (!ctx->mpd->utc_timings)
					ctx->mpd->utc_timings = gf_list_new();
				gf_list_add(ctx->mpd->utc_timings, utc_t);
			}
		}

		//setup service description
		if (ctx->profile == GF_DASH_PROFILE_DASHIF_LL) {
			ctx->mpd->inject_service_desc = GF_TRUE;
		}

		ctx->mpd->gpac_init_ntp_ms = gf_net_get_ntp_ms();
		ctx->mpd->availabilityStartTime = dasher_get_utc(ctx);
		if (dash_start_date && (dash_start_date-1 < ctx->mpd->availabilityStartTime)) {
			u64 start_date_sec_ntp, secs;
			Double ms;
			dash_start_date -= 1;
			//recompute NTP init time matching the required ast
			secs = dash_start_date/1000;
			start_date_sec_ntp = (u32) secs;
			start_date_sec_ntp += GF_NTP_SEC_1900_TO_1970;
			ms = (Double) (dash_start_date - secs*1000);
			ms /= 1000.0;
			ctx->mpd->gpac_init_ntp_ms = (u64) (start_date_sec_ntp * 1000 + ms);
			//compute number of seconds to discard
			ctx->nb_secs_to_discard = (Double) (ctx->mpd->availabilityStartTime - dash_start_date);
			ctx->nb_secs_to_discard /= 1000;
			//don't discard TSB, this will be done automatically

			ctx->mpd->availabilityStartTime = dash_start_date;

		} else if (dash_start_date) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] specified AST %s seems in the future, ignoring it\n", ctx->ast));
		}
		GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] MPD Availability start time initialized to "LLU" ms\n", ctx->mpd->availabilityStartTime));
	}

	GF_Err e = dasher_setup_ssr(ctx);
	if (e) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] error setting up SSR: %s\n", ctx->ast));
		return e;
	}

	//set query parameters if requested
	for (i = 0; i < count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (!ds->owns_set) continue;
		prop = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_AS_QUERY);

		if (ctx->query || (prop && prop->value.string)) {
			GF_MPD_Descriptor *desc = gf_mpd_descriptor_new(NULL, "urn:mpeg:dash:urlparam:2014", NULL);
			if (!desc) continue;
			char *as_query = ctx->query;
			if (prop && prop->value.string) as_query = prop->value.string;

			desc->x_attributes = gf_list_new();
			desc->x_children = gf_list_new();

			if (desc->x_attributes) {
				GF_XMLAttribute *attr = gf_xml_dom_create_attribute("xmlns:up", "urn:mpeg:dash:schema:urlparam:2014");
				if (attr) gf_list_add(desc->x_attributes, attr);
			}

			if (desc->x_children) {
				GF_XMLNode *qinfo = gf_xml_dom_node_new("up", "UrlQueryInfo");
				if (qinfo) {
					qinfo->attributes = gf_list_new();
					if (qinfo->attributes) {
						GF_XMLAttribute *att;
						att = gf_xml_dom_create_attribute("queryTemplate", "$querypart$");
						if (att) gf_list_add(qinfo->attributes, att);
						att = gf_xml_dom_create_attribute("queryString", as_query);
						if (att) gf_list_add(qinfo->attributes, att);
					}
					gf_list_add(desc->x_children, qinfo);
				}
			}

			gf_list_add(ds->set->essential_properties, desc);
		}
	}

	//setup adaptation sets bitstream switching
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (!ds->owns_set) continue;
		if (inject_ds && (ds != inject_ds))
			continue;
		//check bitstream switching
		dasher_check_bitstream_switching(ctx, ds->set);
		//setup AS defaults, roles and co
		dasher_setup_set_defaults(ctx, ds->set);
		//setup sources, templates & co
		dasher_setup_sources(filter, ctx, ds->set);
	}

	while (gf_list_count(ctx->postponed_pids)) {
		GF_DashStream *ds = gf_list_get(ctx->postponed_pids, 0);
		dasher_open_pid(filter, ctx, ds, ds->multi_pids, GF_FALSE);
	}

	//good to go !
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (ctx->force_period_switch) return GF_OK;

		if (inject_ds && (ds != inject_ds))
			continue;
		//setup segmentation
		ds->rep_init = GF_FALSE;
		ds->presentation_time_offset = 0;
		ds->seg_done = GF_FALSE;
		ds->next_seg_start = (u32) ( ((u64) ds->dash_dur.num * ds->timescale) / ds->dash_dur.den);

		//in sbound=0 mode, if stream has sync and non-sync and uses skip samples, allow spliting
		//slightly before - typically needed for audio with sync points (usac, mpegh) where the segment duration is set
		//to the intra interval, we need to take into account the skip samples
		if (!ctx->sbound && !ds->cues && (ds->sync_points_type==DASHER_SYNC_PRESENT) && ds->stream_type==GF_STREAM_AUDIO
			&& (ds->pts_minus_cts<0) && (ds->next_seg_start > (u32) -ds->pts_minus_cts)
		) {
			ds->next_seg_start -= (u32) -ds->pts_minus_cts;
		}

		ds->adjusted_next_seg_start = ds->next_seg_start;
		ds->segment_started = GF_FALSE;
		ds->seg_number = ds->startNumber;
		ds->first_cts = ds->first_dts = ds->max_period_dur = ds->current_max_period_dur = 0;
		ds->period_pto = 0;
		ds->current_end_pts.num = ds->end_pts.num = 0;
		ds->current_end_pts.den = ds->end_pts.den = 0;

		//simulate N loops of the source
		if (ctx->nb_secs_to_discard) {
			u64 period_dur, seg_dur;
			u32 nb_skip=0;

			period_dur = (u64) (ctx->nb_secs_to_discard * ds->timescale);
			seg_dur = (u64) (ds->dash_dur.num) * ds->timescale / ds->dash_dur.den;

			nb_skip = (u32) (period_dur / seg_dur);
			ds->ts_offset += nb_skip*seg_dur;
			ds->seg_number += nb_skip;

			ds->max_period_dur = ds->current_max_period_dur = ds->cumulated_dur;
			ds->adjusted_next_seg_start += ds->ts_offset;
			ds->next_seg_start += ds->ts_offset;
		}
	}

	ctx->nb_secs_to_discard = 0;
	ctx->period_pck_sent = GF_FALSE;

	if (ctx->state)
		dasher_context_update_period_start(ctx);

	return GF_OK;
}

static void dasher_insert_timeline_entry(GF_DasherCtx *ctx, GF_DashStream *ds, Bool is_ll_anouncement)
{
	GF_MPD_SegmentTimelineEntry *s;
	u64 duration, pto, prev_patch_dur=0;
	Bool is_first = GF_FALSE;
	Bool seg_align = GF_FALSE;
	Bool stl_in_as = GF_FALSE;
	GF_MPD_SegmentTimeline *tl=NULL;

	//we only store segment timeline for the main component in the representation
	if (ds->muxed_base) return;


	if (ds->rep && ds->rep->state_seg_list && !is_ll_anouncement) {
		GF_DASH_SegmentContext *sctx = gf_list_last(ds->rep->state_seg_list);
		if (sctx) {
			sctx->dur = ds->first_cts_in_next_seg - ds->first_cts_in_seg;
		}
	}
	//we only use segment timeline with templates
	if (!ds->stl && !ctx->do_index) return;

	if (gf_list_find(ds->set->representations, ds->rep)==0)
		is_first = GF_TRUE;

	if (ds->first_cts_in_next_seg > ds->first_cts_in_seg) {
		duration = ds->first_cts_in_next_seg - ds->first_cts_in_seg;
	}
	//low latency live edge, use target duration
	else if (is_ll_anouncement) {
		duration = gf_timestamp_rescale(ds->dash_dur.num, ds->dash_dur.den, ds->mpd_timescale);
	} else {
		duration = 0;
	}

	//handle sap time adjustment (first_cts_in_seg is the SAP cts, we may have lower cts whith sap 2 or 3)
	if (!is_ll_anouncement && ds->min_cts_in_seg_plus_one && (ds->min_cts_in_seg_plus_one-1 < ds->first_cts_in_seg)) {
		prev_patch_dur = ds->first_cts_in_seg - (ds->min_cts_in_seg_plus_one-1);
		if (ds->timescale != ds->mpd_timescale)
			prev_patch_dur = gf_timestamp_rescale(prev_patch_dur, ds->timescale, ds->mpd_timescale);
		ds->first_cts_in_seg = ds->min_cts_in_seg_plus_one-1;
		duration += prev_patch_dur;
		ds->seg_start_time -= prev_patch_dur;
	}

	pto = ds->presentation_time_offset;
	if (ds->timescale != ds->mpd_timescale) {
		duration = gf_timestamp_rescale(duration, ds->timescale, ds->mpd_timescale);

		pto = gf_timestamp_rescale(pto, ds->timescale, ds->mpd_timescale);
	}
	if (ctx->do_index) {
		GF_MPD_SegmentURL *surl = gf_list_last(ds->rep->segment_list->segment_URLs);
		surl->duration = duration;
	}

	seg_align = (ds->set->segment_alignment || ds->set->subsegment_alignment) ? GF_TRUE : GF_FALSE;
	//not first and segment alignment, ignore
	if (!is_first && seg_align && !is_ll_anouncement) {
		return;
	}

	if (!ds->stl) return;

	//no segment alignment store in each rep
	if (!seg_align) {
		GF_MPD_SegmentTimeline **p_tl=NULL;
		if (!ds->rep) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] failed to store timeline entry, no representation assigned !\n"));
			return;
		}

		if (ctx->tpl) {
			p_tl = &ds->rep->segment_template->segment_timeline;
			ds->rep->segment_template->duration = 0;
		} else {
			p_tl = &ds->rep->segment_list->segment_timeline;
			ds->rep->segment_list->duration = 0;
		}
		if (! (*p_tl)) {
			(*p_tl) = gf_mpd_segmentimeline_new();
		}
		tl = (*p_tl);
	} else {
		Bool new_tl = GF_FALSE;
		GF_MPD_SegmentTimeline **p_tl=NULL;

		if (!ds->set) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] failed to store timeline entry, no AdpatationSet assigned !\n"));
			return;
		}
		gf_assert(ds->set);
		if (ctx->tpl) {
			//in case we had no template at set level
			if (!ds->set->segment_template) {
				GF_SAFEALLOC(ds->set->segment_template, GF_MPD_SegmentTemplate);
				if (ds->set->segment_template) {
					ds->set->segment_template->start_number = (u32) -1;
					ds->set->segment_template->timescale = ds->mpd_timescale;
					ds->set->segment_template->presentation_time_offset = ds->period_pto;
				}
				new_tl = GF_TRUE;
			}
			p_tl = &ds->set->segment_template->segment_timeline;
			ds->set->segment_template->duration = 0;
		} else {
			//in case we had no template at set level
			if (!ds->set->segment_list) {
				GF_SAFEALLOC(ds->set->segment_list, GF_MPD_SegmentList);
				if (ds->set->segment_list) {
					ds->set->segment_list->start_number = (u32) -1;
					ds->set->segment_list->timescale = ds->mpd_timescale;
					ds->set->segment_list->presentation_time_offset = ds->period_pto;
				}
				new_tl = GF_TRUE;
			}
			p_tl = &ds->set->segment_list->segment_timeline;
			ds->set->segment_list->duration = 0;
		}
		stl_in_as = GF_TRUE;
		if (! (*p_tl) ) {
			(*p_tl)  = gf_mpd_segmentimeline_new();
		}
		tl = (*p_tl);
		if (new_tl) {
			u32 i, count = gf_list_count(ds->set->representations);
			for (i=0; i<count; i++) {
				GF_MPD_Representation *arep = gf_list_get(ds->set->representations, i);
				if (arep && arep->segment_template) arep->segment_template->duration = 0;
				if (arep && arep->segment_list) arep->segment_list->duration = 0;
			}
		}
	}

	//live edge, always inject an entry and remember we just did
	if (is_ll_anouncement) {
		GF_MPD_SegmentTimelineEntry *prev;
		//is timeline is at set level, only inject entry for LL edge on the rep owning the set
		if (stl_in_as && !ds->owns_set)
			return;
		GF_SAFEALLOC(s, GF_MPD_SegmentTimelineEntry);
		if (!s) return;

		s->start_time = ds->seg_start_time + pto;
		s->duration = (u32) duration;

		//SSR part count is only known once segment is complete. So we use the last
		//segment as a guess so that live edge remains addressable through $SubNumber$
		//See https://github.com/gpac/gpac/issues/3959
		prev = gf_list_last(tl->entries);
		if (ds->set->ssr_mode && prev && !prev->is_ll_edge && (prev->duration == s->duration))
			s->nb_parts = prev->nb_parts;
		if (ds->set->ssr_mode && !s->nb_parts && ctx->cdur.num>0 && ctx->cdur.den>0) {
			u64 part_dur = gf_timestamp_rescale(ctx->cdur.num, ctx->cdur.den, ds->mpd_timescale);
			if (duration && part_dur)
				s->nb_parts = 1 + (u32) ((duration - 1) / part_dur);
		}

		s->is_ll_edge = GF_TRUE;
		gf_list_add(tl->entries, s);
		ds->last_stl_is_ll = GF_TRUE;
		return;
	}
	//purge live edge entry - might not be the last one if multiple reps and different encoding speed!
	else if (ds->last_stl_is_ll) {
		u32 i, nb_ent = gf_list_count(tl->entries);
		for (i=nb_ent; i>0; i--) {
			s = gf_list_get(tl->entries, i-1);
			if (!s->is_ll_edge) continue;
			gf_list_rem(tl->entries, i-1);
			gf_free(s);
			break;
		}
		ds->last_stl_is_ll = GF_FALSE;
	}

	//append to previous entry if possible
	s = gf_list_last(tl->entries);
	if (s && s->is_ll_edge) {
		u32 nb_ent = gf_list_count(tl->entries);
		s = nb_ent ? gf_list_get(tl->entries, nb_ent-1) : NULL;
	}

	if (s && prev_patch_dur) {
		u32 nb_ent = gf_list_count(tl->entries);
		//split entry
		if (s->repeat_count) {
			GF_MPD_SegmentTimelineEntry *next;
			s->repeat_count--;
			GF_SAFEALLOC(next, GF_MPD_SegmentTimelineEntry);
			if (!next) return;
			next->duration = (u32) (s->duration - prev_patch_dur);
			next->start_time = s->start_time + (s->repeat_count+1) * s->duration;
			gf_list_add(tl->entries, next);
			s = next;
		} else {
			//update entry
			s->duration -= (u32) prev_patch_dur;
			//merge with old one if possible
			if (!ctx->keep_segs) {
				GF_MPD_SegmentTimelineEntry *prev = (nb_ent>1) ? gf_list_get(tl->entries, nb_ent-2) : NULL;
				if (prev && (prev->duration==s->duration) && (prev->start_time + (prev->repeat_count+1) * prev->duration == s->start_time)) {
					prev->repeat_count++;
					gf_list_pop_back(tl->entries);
					gf_free(s);
					s=prev;
				}
			}
		}
	}

	GF_DASH_SegmentContext *sctx = gf_list_last(ds->rep->state_seg_list);

	//add to last entry ONLY if not keeping segments
	if (!ctx->keep_segs && s && (s->duration == duration) && (s->start_time + (s->repeat_count+1) * s->duration == ds->seg_start_time + pto)) {
		s->repeat_count++;
		if (sctx) {
			sctx->stl_start = s->start_time;
			sctx->stl_rcount = s->repeat_count;
		}
		return;
	}

	//nope, allocate
	GF_SAFEALLOC(s, GF_MPD_SegmentTimelineEntry);
	if (!s) return;
	s->start_time = ds->seg_start_time + pto;
	s->duration = (u32) duration;
	gf_list_add(tl->entries, s);
	if (sctx) {
		sctx->stl_start = s->start_time;
		sctx->stl_rcount = s->repeat_count;
	}
}

static void dasher_copy_segment_timelines(GF_DasherCtx *ctx, GF_MPD_AdaptationSet *set)
{
	GF_MPD_SegmentTimeline *src_tl = NULL;
	u32 i, j, count, nb_s;
	//get as level segment timeline, set it to NULL, reassign it to first rep and clone for other reps
	if (ctx->tpl) {
		src_tl = set->segment_template->segment_timeline;
		//may be already NULL when reloading context
		if (!src_tl) return;
		set->segment_template->segment_timeline = NULL;
	} else {
		src_tl = set->segment_list->segment_timeline;
		//may be already NULL when reloading context
		if (!src_tl) return;
		set->segment_list->segment_timeline = NULL;
	}
	nb_s = gf_list_count(src_tl->entries);

	count = gf_list_count(set->representations);
	for (i=0; i<count; i++) {
		GF_MPD_SegmentTimeline *tl = NULL;
		GF_MPD_Representation *rep = gf_list_get(set->representations, i);
		if (ctx->tpl) {
			if (!rep->segment_template) {
				GF_SAFEALLOC(rep->segment_template, GF_MPD_SegmentTemplate);
				if (!rep->segment_template) continue;
			}
			if (!i) {
				rep->segment_template->segment_timeline = src_tl;
				continue;
			}
			if (!rep->segment_template->segment_timeline) {
				rep->segment_template->segment_timeline = gf_mpd_segmentimeline_new();
			}
			tl = rep->segment_template->segment_timeline;
		} else {
			if (!rep->segment_list) {
				GF_SAFEALLOC(rep->segment_list, GF_MPD_SegmentList);
				if (!rep->segment_list) continue;
				rep->segment_list->start_number = (u32) -1;
			}
			if (!i) {
				rep->segment_list->segment_timeline = src_tl;
				continue;
			}
			if (!rep->segment_list->segment_timeline) {
				rep->segment_list->segment_timeline = gf_mpd_segmentimeline_new();
			}
			tl = rep->segment_list->segment_timeline;
		}
		gf_assert(tl);
		for (j=0; j<nb_s; j++) {
			GF_MPD_SegmentTimelineEntry *s;
			GF_MPD_SegmentTimelineEntry *src_s = gf_list_get(src_tl->entries, j);
			GF_SAFEALLOC(s, GF_MPD_SegmentTimelineEntry);
			if (!s) continue;

			s->duration = src_s->duration;
			s->repeat_count = src_s->repeat_count;
			s->start_time = src_s->start_time;
			s->nb_parts = src_s->nb_parts;
			gf_list_add(tl->entries, s);
		}
	}
}

static void dasher_set_timeline_parts(GF_DasherCtx *ctx, GF_DashStream *ds, GF_DASH_SegmentContext *sctx)
{
	if (!ds->set) return;
	if (!ds->set->segment_template && !ds->rep->segment_template) return;
	GF_MPD_SegmentTimeline *stl = ds->set->segment_template->segment_timeline;
	if (!stl) stl = ds->rep->segment_template->segment_timeline;
	u32 nb_parts = sctx->nb_frags;

	GF_MPD_SegmentTimelineEntry *ent = NULL;
	u32 i, nb_entries = gf_list_count(stl->entries);
	for (i=nb_entries; i>0; i--) {
		ent = gf_list_get(stl->entries, i-1);
		if (ent->start_time == sctx->stl_start) break;
		ent = NULL;
	}
	if (!ent)
		return;

	//live edge is inserted before the fragment size events are received
	//so keep estimated SSR part count in sync with the last seg so clients
	//can resolve $SubNumber$ at the edge (https://github.com/gpac/gpac/issues/3959)
	for (i=nb_entries; i>0; i--) {
		GF_MPD_SegmentTimelineEntry *ll_edge = gf_list_get(stl->entries, i-1);
		if (!ll_edge->is_ll_edge)
			continue;
		if (ll_edge->duration == ent->duration)
			ll_edge->nb_parts = nb_parts;
		break;
	}

	//first seg in timeline entry
	if (!ent->nb_parts) {
		ent->nb_parts = nb_parts;
		return;
	}
	//same as prev
	if (ent->nb_parts == nb_parts) {
		return;
	}
	//different parts, figure out if we must clone timelines:
	//if repeat_count is different from what we recorded when adding the entry, we have already edited the entry
	//and we need to split segment timelines
	// (unless a magic tool in the spec allows for same t, d, r but different k, couldn't find any)
	if (!ent->repeat_count || (ent->repeat_count != sctx->stl_rcount)) {
		if (stl == ds->rep->segment_template->segment_timeline) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Error in segmenter, timeline entry should not have parts set\n"));
			return;
		}
		dasher_copy_segment_timelines(ctx, ds->set);
		stl = ds->rep->segment_template->segment_timeline;
		gf_assert(stl);
		//locate entry in new list and reset all nb_parts of future ones
		nb_entries = gf_list_count(stl->entries);
		for (i=nb_entries; i>0; i--) {
			ent = gf_list_get(stl->entries, i-1);
			if (ent->start_time == sctx->stl_start) break;
			ent->nb_parts = 0;
			ent = NULL;
		}
		if (ent)
			ent->nb_parts = nb_parts;
		return;
	}

	GF_MPD_SegmentTimelineEntry *new_ent;
	GF_SAFEALLOC(new_ent, GF_MPD_SegmentTimelineEntry);
	new_ent->start_time = ent->start_time + ent->duration * (1+ent->repeat_count);
	new_ent->duration = ent->duration;
	ent->repeat_count--;
	new_ent->nb_parts = nb_parts;
	gf_list_add(stl->entries, new_ent);
}

static void dasher_flush_segment(GF_DasherCtx *ctx, GF_DashStream *ds, Bool is_last_in_period)
{
	u32 i, count;
	GF_DashStream *ds_done = NULL, *ds_not_done = NULL;
	GF_DashStream *set_ds = ds->set->udta;
	GF_DashStream *base_ds = ds->muxed_base ? ds->muxed_base : ds;
	Bool has_ds_done = GF_FALSE;
	u32 seg_dur_ms=0;
	GF_DashStream *ds_log = NULL;
	u64 first_cts_in_cur_seg=0;

	//these are ignored
	if (ds->merged_tile_dep)
		return;

	ctx->update_report = -1;

	if (ds->segment_started) {
		Double seg_duration;
		u64 seg_duration_unscale = base_ds->first_cts_in_next_seg - ds->first_cts_in_seg;
		//seg_duration /= base_ds->timescale;
		if (!seg_duration_unscale) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Segment %d is empty - pid end of stream %d\n", ds->seg_number, gf_filter_pid_is_eos(ds->ipid) ));
		}
		seg_dur_ms = (u32) (seg_duration_unscale*1000 / base_ds->timescale);
		if (seg_dur_ms * base_ds->timescale < seg_duration_unscale* 1000) seg_dur_ms++;

		first_cts_in_cur_seg = ds->first_cts_in_seg;
		if (ctx->mpd->max_segment_duration < seg_dur_ms)
			ctx->mpd->max_segment_duration = seg_dur_ms;
		ctx->def_max_seg_dur = 0;

		seg_duration = (Double) base_ds->first_cts_in_next_seg - ds->first_cts_in_seg;
		seg_duration /= base_ds->timescale;

		if (ctx->sigfrag) {
			if (ctx->do_index) {
				//if indexing in sigfrag mode, override the target segment duration with first segment done
				if (!ctx->mpd->segment_duration) {
					ctx->mpd->segment_duration = seg_duration*1000;
					GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] Index mode with sigfrag - estimated source segmentation duration %u ms\n", ctx->mpd->segment_duration));
				}
				ds->dash_dur.num = ctx->mpd->segment_duration;
				ds->dash_dur.den = 1000;
			}
			if (ds->no_seg_dur) {
				ds->gm_duration_total += seg_duration;
				ds->gm_nb_segments++;
				if (!ds->gm_duration_min || (ds->gm_duration_min>seg_duration) )
					ds->gm_duration_min = seg_duration;
				if (ds->gm_duration_max<seg_duration)
					ds->gm_duration_max = seg_duration;
				ds->dash_dur.num = (s32) (1000.0 * ds->gm_duration_total / ds->gm_nb_segments);
				ds->dash_dur.den = 1000;
				ds->rep->dash_dur = ds->dash_dur;
			}

			if (ds->rep->segment_list && (ds->rep->segment_list->duration * ds->dash_dur.den != ds->dash_dur.num) ) {
				ds->rep->segment_list->duration = (u64) (ds->dash_dur.num) * ds->rep->segment_list->timescale / ds->dash_dur.den;
			}
			if (ds->set->segment_list && (ds->set->segment_list->duration * ds->dash_dur.den != ds->dash_dur.num) ) {
				ds->set->segment_list->duration = (u64) (ds->dash_dur.num) * ds->set->segment_list->timescale / ds->dash_dur.den;
			}
			if (ds->rep->segment_template && (ds->rep->segment_template->duration * ds->dash_dur.den != ds->dash_dur.num) ) {
				ds->rep->segment_template->duration = (u64) (ds->dash_dur.num) * ds->rep->segment_template->timescale / ds->dash_dur.den;
			}
			if (ds->set && ds->set->segment_template && (ds->set->segment_template->duration * ds->dash_dur.den != ds->dash_dur.num) ) {
				ds->set->segment_template->duration = (u64) (ds->dash_dur.num) * ds->set->segment_template->timescale / ds->dash_dur.den;
			}
		}
		if (!base_ds->done && !base_ds->stl && ctx->tpl && !ctx->cues && !ctx->forward_mode && !is_last_in_period) {

			if (2 * seg_duration * ds->dash_dur.den < ds->dash_dur.num) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Segment %d duration %g less than half DASH duration, consider reencoding or using segment timeline\n", ds->seg_number, seg_duration));
			} else if (2 * seg_duration * ds->dash_dur.den > 3 * ds->dash_dur.num) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Segment %d duration %g more than 3/2 DASH duration, consider reencoding or using segment timeline\n", ds->seg_number, seg_duration));
			}
		}
		dasher_insert_timeline_entry(ctx, base_ds, GF_FALSE);

		//store max duration in period at end of segment
		ds->max_period_dur = ds->current_max_period_dur;
		ds->end_pts = ds->current_end_pts;

		if (ctx->do_m3u8 && !(ds->stream_type == GF_STREAM_TEXT && ctx->rawsub)) {
			u64 segdur = base_ds->first_cts_in_next_seg - ds->first_cts_in_seg;
			if (ctx->hls_tdur.num > 0 && ctx->hls_tdur.den) {
				if (gf_timestamp_greater(segdur, base_ds->timescale, ctx->hls_tdur.num, ctx->hls_tdur.den)) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] HLS fixed target duration exceeded: %g seconds\n", ((Double)segdur)/base_ds->timescale));
					ctx->in_error = GF_TRUE;
				}
			} else if (gf_timestamp_less(base_ds->rep->hls_max_seg_dur.num, base_ds->rep->hls_max_seg_dur.den, segdur, base_ds->timescale)) {
				s64 diff = gf_timestamp_rescale(base_ds->rep->hls_max_seg_dur.num, base_ds->rep->hls_max_seg_dur.den, 1000);
				diff -= gf_timestamp_rescale(segdur, base_ds->timescale, 1000);
				//allow 50ms variation
				if (diff < -50) {
					GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Changing HLS target duration from %u to %u, either increase the segment duration or re-encode the content\n",
							(u32) gf_ceil( ((Double) base_ds->rep->hls_max_seg_dur.num) / base_ds->rep->hls_max_seg_dur.den),
							(u32) gf_ceil( ((Double) segdur) / base_ds->timescale)
					));

					base_ds->rep->hls_max_seg_dur.num = (s32) segdur;
					base_ds->rep->hls_max_seg_dur.den = base_ds->timescale;
				}
			}
		}

		if (ctx->align) {
			if (!set_ds->nb_rep_done || !set_ds->set_seg_duration) {
				set_ds->set_seg_duration = seg_duration;
			} else {
				Double diff = set_ds->set_seg_duration - seg_duration;

				if (ABS(diff) > 0.001) {
					if (set_ds->set->segment_alignment || set_ds->set->subsegment_alignment) {
						GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Segments are not aligned across representations: first rep segment duration %g but new segment duration %g for the same segment %d\n", set_ds->set_seg_duration, seg_duration, set_ds->seg_number));
					}
					if (ctx->profile != GF_DASH_PROFILE_FULL) {
						set_ds->set->segment_alignment = GF_FALSE;
						set_ds->set->subsegment_alignment = GF_FALSE;
						ctx->profile = GF_DASH_PROFILE_FULL;
						GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] No segment alignment, switching to full profile\n"));

						if (set_ds->stl)
							dasher_copy_segment_timelines(ctx, set_ds->set);
					}
				}
			}
			set_ds->nb_rep_done++;
			if (set_ds->nb_rep_done < set_ds->nb_rep) {
				if (ctx->subdur && (ds->cumulated_dur >= 0.8 * (ds->cumulated_subdur + ctx->subdur) * ds->timescale))
					ds->subdur_done = GF_TRUE;
				return;
			}
			set_ds->set_seg_duration = 0;
			set_ds->nb_rep_done = 0;
		}

		ds_log = ds;
	} else {
		if (ctx->align) {
			set_ds->nb_rep_done++;
			if (set_ds->nb_rep_done < set_ds->nb_rep) return;

			set_ds->set_seg_duration = 0;
			set_ds->nb_rep_done = 0;
		}
	}

	if (ctx->subdur && (ds->cumulated_dur >= 0.8 * (ds->cumulated_subdur + ctx->subdur) * ds->timescale))
		ds->subdur_done = GF_TRUE;

	count = gf_list_count(ctx->current_period->streams);

	if (ctx->subdur) {
		u32 nb_sub_done=0;
		if (ctx->subdur_done) return;
		for (i=0; i<count; i++) {
			GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, i);
			if (a_ds->muxed_base) {
				if (a_ds->muxed_base->subdur_done) a_ds->subdur_done = GF_TRUE;
			}

			if (a_ds->subdur_done) {
				nb_sub_done++;
			}
		}
		// if one of the AS is done and we are at 30% of target subdur, abort
		if (nb_sub_done && !ds->subdur_done
		 	&& (ctx->subdur && (ds->cumulated_dur >= (0.7 * (ds->cumulated_subdur + ctx->subdur)) * ds->timescale))
		) {
			ds->subdur_done = GF_TRUE;
			nb_sub_done++;
		}
		if (nb_sub_done==count)
 			ctx->subdur_done = GF_TRUE;
	}

	//reset all streams from our rep or our set
	for (i=0; i<count; i++) {
		ds = gf_list_get(ctx->current_period->streams, i);
		//reset all in set if segment alignment
		if (ctx->align) {
			if (ds->set != set_ds->set) continue;
		} else {
			//otherwise reset only media components for this rep
			if ((ds->muxed_base != base_ds) && (ds != base_ds)) continue;
		}

		if (!ds->done) {
			ds->first_cts_in_next_seg = ds->first_cts_in_seg = ds->est_first_cts_in_next_seg = 0;
			ds->min_cts_in_seg_plus_one = 0;
		}

		if (ds->muxed_base) {
			if (!ds->done) {
				ds->segment_started = GF_FALSE;
				ds->seg_done = GF_FALSE;
			} else {
				has_ds_done = GF_TRUE;
			}
			continue;
		}
		base_ds = ds;

		if (base_ds->done)
			ds_done = base_ds;
		else if (base_ds->nb_comp_done==base_ds->nb_comp) ds_not_done = base_ds;

		//update next_seg_start/adjusted_next_seg_start/seg_number even if done, needed for dasher state context
		if (base_ds->seg_done) {
			base_ds->seg_done = GF_FALSE;
			base_ds->nb_comp_done = 0;

#ifndef GPAC_DISABLE_LOG
			if (ctx->dmode>=GF_DASH_DYNAMIC) {
				u32 asid;
				s64 ast_diff;
				u64 seg_ast = ctx->mpd->availabilityStartTime;
				seg_ast += ctx->current_period->period->start;
				seg_ast += gf_timestamp_rescale(base_ds->adjusted_next_seg_start, base_ds->timescale, 1000);

				//if theoretical AST of the segment is less than the current UTC, we are producing the segment too late.
				ast_diff = (s64) dasher_get_utc(ctx);
				ast_diff -= seg_ast;

				asid = base_ds->set->id;
				if (!asid)
					asid = gf_list_find(ctx->current_period->period->adaptation_sets, base_ds->set) + 1;

				if (ast_diff>10) {
					GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] AS%d Rep %s segment %d done TOO LATE by %d ms\n", asid, base_ds->rep->id, base_ds->seg_number, (s32) ast_diff));
				} else {
					GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] AS%d Rep %s segment %d done %d ms %s UTC due time\n", asid, base_ds->rep->id, base_ds->seg_number, ABS(ast_diff), (ast_diff<0) ? "before" : "after"));
				}
			}
#endif

			//it may happen that we get a reconfigure triggered while no segment is active
			if (base_ds->segment_started) {
				base_ds->segment_started = GF_FALSE;

				base_ds->next_seg_start += (u64) (base_ds->dash_dur.num) * base_ds->timescale / base_ds->dash_dur.den;
				while (base_ds->next_seg_start <= base_ds->adjusted_next_seg_start) {
					base_ds->next_seg_start += (u64) (base_ds->dash_dur.num) * base_ds->timescale / base_ds->dash_dur.den;
					if (ctx->skip_seg)
						base_ds->seg_number ++;
				}
				base_ds->adjusted_next_seg_start = base_ds->next_seg_start;
				base_ds->seg_number ++;
			}
		}
	}

	if (ds_log) {
		GF_LOG(GF_LOG_DEBUG, GF_LOG_DASH, ("[Dasher] Rep#%s flush seg %d start %g duration %g next seg end time %g\n", ds_log->rep->id, ds_log->seg_number-1, ((Double)first_cts_in_cur_seg)/ds_log->timescale, ((Double)seg_dur_ms)/1000, ((Double)ds_log->adjusted_next_seg_start)/ds_log->timescale));
	}

	//muxed representation with unaligned duration, report all done reps to number of components done
	if (has_ds_done) {
		base_ds->nb_comp_done = 0;
		for (i=0; i<count; i++) {
			ds = gf_list_get(ctx->current_period->streams, i);
			//otherwise reset only media components for this rep
			if ((ds->muxed_base != base_ds) && (ds != base_ds)) continue;

			if (ds->done && (base_ds->nb_comp_done < base_ds->nb_comp)) {
				base_ds->nb_comp_done++;
			}
		}
	}
	else if (ds->muxed_base) {
		//force reset if muxed base and no rep is over
		base_ds->nb_comp_done = 0;
	}

	//some reps are done, other not, force a max time on all AS in the period
	if (ds_done && ds_not_done) {
		for (i=0; i<count; i++) {
			ds = gf_list_get(ctx->current_period->streams, i);

			if (ds->done) {
				if (ds->set->udta == set_ds)
					set_ds->nb_rep_done++;
			} else if (ctx->check_dur && !ds->force_rep_end) {
				ds->force_rep_end = gf_timestamp_rescale(ds_done->first_cts_in_next_seg, ds_done->timescale, ds->timescale );
			}
		}
	}
}

//seg_name is relative to the source manifest (MPD or master HLS) for segments
static char *dasher_strip_base(GF_DasherCtx *ctx, GF_DashStream *ds, char *seg_url, char *seg_name)
{
	if (ctx->keep_src) return gf_strdup(seg_name);

	const GF_PropertyValue *mpd_url = gf_filter_pid_get_property_str(ds->ipid, "manifest_url");
	if (!mpd_url || !ctx->out_path) return gf_strdup(seg_url);

	Bool gf_url_is_relative(const char *pathName);
	char *url, *mpd_out, *mpd_src_alloc=NULL;
	mpd_out = gf_file_basename(ctx->out_path);
	u32 len = (u32) (mpd_out - ctx->out_path);
	char *mpd_src = mpd_url->value.string;

	if (!strncmp(ctx->out_path, mpd_url->value.string, len)) {
		mpd_src += len;
	} else if (gf_url_is_relative(ctx->out_path) && gf_url_is_relative(mpd_src)) {
		char *opath=NULL, *ipath=NULL;
		if (ctx->out_path[0]!='.') gf_dynstrcat(&opath, "./", NULL);
		gf_dynstrcat(&opath, ctx->out_path, NULL);
		if (mpd_src[0]!='.') gf_dynstrcat(&ipath, "./", NULL);
		gf_dynstrcat(&ipath, mpd_src, NULL);

		mpd_src_alloc = gf_url_concatenate_parent(opath, ipath);
		mpd_src = mpd_src_alloc;
		if (opath) gf_free(opath);
		if (ipath) gf_free(ipath);
	} else {
		return gf_strdup(seg_name);
	}

	url = gf_url_concatenate(mpd_src, seg_name);
	return url;
}

//with a skip, segment times count from the first DTS, or from the first presentation time when that one is earlier:
//in a stream joined after its start, the first samples are presented before their DTS
static GFINLINE
u64 dasher_get_skip_base(u64 first_cts, u64 first_dts, s64 pts_minus_cts)
{
	s64 first_pts = (s64) first_cts + pts_minus_cts;
	if (first_pts < 0) first_pts = 0;
	return MIN(first_dts, (u64) first_pts);
}

static GFINLINE
u64 dasher_translate_cts(GF_DashStream *ds, u64 cts)
{
	if (ds->cues) {
		cts -= ds->first_cts;
	} else if (cts < ds->first_dts) {
		cts = 0;
	} else if (ds->pts_minus_cts<0) {
		u64 base = dasher_get_skip_base(ds->first_cts, ds->first_dts, ds->pts_minus_cts);
		if ((s64) (cts - base) >= -ds->pts_minus_cts) {
			cts = cts - base + ds->pts_minus_cts;
		} else {
			cts = 0;
		}
	}
	/*special cases when pts offset is not signaled and SAP2 is used, first CTS is higher than the CTS of the few following frame
	we will still disptach withthe source cts, but we use 0 for these frames to avoid crazy timings */
	else if ((s64) cts <  (s64) ds->first_cts) {
		cts = 0;
	} else {
		cts -= ds->first_cts;
	}
	return cts;
}

//presentation time of a CTS once the skip (negative delay) is applied. The samples skipped at the start (audio priming)
//are before the start of the presentation, which cannot be negative: the stream then starts at 0
static GFINLINE
u64 dasher_apply_skip(u64 cts, s64 pts_minus_cts)
{
	if (pts_minus_cts >= 0) return cts;
	return (cts > (u64) -pts_minus_cts) ? (cts + pts_minus_cts) : 0;
}

//what to add to the times given by dasher_translate_cts to get presentation times. These times do not always start at 0
//(with a skip they count from the first DTS), so remove what they already hold of the first presentation time
static GFINLINE
u64 dasher_get_time_origin(GF_DashStream *ds, u64 first_pts)
{
	u64 first_time = dasher_translate_cts(ds, ds->first_cts);
	return (first_pts > first_time) ? (first_pts - first_time) : 0;
}

//streams muxed together do not start at the same time, their ends can only be compared as presentation times
static GFINLINE
void dasher_update_end_pts(GF_DashStream *base_ds, u64 end_pts, u32 timescale)
{
	if (!base_ds->current_end_pts.den
		|| gf_timestamp_greater(end_pts, timescale, base_ds->current_end_pts.num, base_ds->current_end_pts.den)
	) {
		base_ds->current_end_pts.num = end_pts;
		base_ds->current_end_pts.den = timescale;
	}
}

/* An SCTE section carries 33-bit source PTS in 90 kHz ticks. Unlike an MPD
 * segment timestamp, this is not yet relative to a representation's CTS
 * origin. Translate using the SAME function as the media packets. */
static u64 dasher_scte35_translate_event(u64 scte_pts90k, u32 source_timescale,
        u64 first_cts, u64 first_dts, s64 pts_minus_cts, u64 ts_offset,
        Bool cues, u32 mpd_timescale)
{
    u64 cts;
    if (!source_timescale || !mpd_timescale) return 0;
    cts = gf_timestamp_rescale(scte_pts90k, 90000, source_timescale);
    cts += ts_offset;
    if (cues) {
        cts = cts < first_cts ? 0 : cts - first_cts;
    } else if (cts < first_dts) {
        cts = 0;
    } else if (pts_minus_cts < 0) {
        u64 base = dasher_get_skip_base(first_cts, first_dts, pts_minus_cts);
        if ((s64)(cts - base) >= -pts_minus_cts)
            cts = cts - base + pts_minus_cts;
        else
            cts = 0;
    } else if (cts < first_cts) {
        cts = 0;
    } else {
        cts -= first_cts;
    }
    return gf_timestamp_rescale(cts, source_timescale, mpd_timescale);
}

/* A transition is placed on the first ACTUAL segment start at/after the
 * event. In particular it never belongs to the segment being closed. */
static Bool dasher_scte35_transition_at_segment(u64 event_in_mpd,
        u64 segment_start, Bool has_predecessor, u64 previous_start)
{
    return (segment_start >= event_in_mpd)
        && (!has_predecessor || previous_start < event_in_mpd);
}

static GF_Err dasher_scte35_map_one_event(GF_DashStream *ds,
    GF_MPD_EventStream *es, GF_MPD_EventStreamEntry *evt,
    GF_DASH_SegmentContext *sctx, GF_DASH_SegmentContext *prev)
{
    u32 j;
    u64 event_start, end90k;
    GF_DASH_SegmentEventAssociation *assoc;
    if (!ds->rep_init || !ds->timescale || !ds->mpd_timescale
        || evt->presentation_time < 0 || !es->timescale || !sctx->event_associations)
        return GF_OK;
    /* The SCTE parser returns 90k timestamps, regardless of packet scale. */
    event_start = dasher_scte35_translate_event((u64)evt->presentation_time,
        ds->timescale, ds->first_cts, ds->first_dts,
        ds->pts_minus_cts, ds->ts_offset, ds->cues ? GF_TRUE : GF_FALSE,
        ds->mpd_timescale);

    for (j=0; j<2; j++) {
        u64 stamp = event_start;
        u32 boundary = GF_DASH_SEGMENT_EVENT_START;
        u32 k=0;
        if (j) {
            /* A missing/unknown break duration has no synthesized return. */
            if (!evt->duration || evt->duration == (u32)-1) break;
            end90k = (u64)evt->presentation_time + evt->duration;
            stamp = dasher_scte35_translate_event(end90k, ds->timescale,
                ds->first_cts, ds->first_dts, ds->pts_minus_cts,
                ds->ts_offset, ds->cues ? GF_TRUE : GF_FALSE, ds->mpd_timescale);
            boundary = GF_DASH_SEGMENT_EVENT_END;
        }
        if (!dasher_scte35_transition_at_segment(stamp, sctx->time,
                prev ? GF_TRUE : GF_FALSE, prev ? prev->time : 0))
            continue;
        while ((assoc = gf_list_enum(sctx->event_associations, &k))) {
            if (assoc->boundary_type == boundary && assoc->id == evt->id
                && assoc->presentation_time == evt->presentation_time
                && !strcmp(assoc->scheme_id_uri, es->scheme_id_uri))
                break;
        }
        if (!assoc) {
            GF_Err e = gf_dash_segment_event_association_add(sctx,
                es->scheme_id_uri, evt->presentation_time, evt->id, boundary);
            if (e) return e;
        }
    }
    return GF_OK;
}

static GF_Err dasher_scte35_reconcile_segment(GF_DashStream *ds,
    GF_DASH_SegmentContext *seg, GF_DASH_SegmentContext *prev)
{
    GF_MPD_EventStream *es;
    u32 i=0;
    if (!ds->period || !ds->period->period || !ds->period->period->event_streams)
        return GF_OK;
    while ((es = gf_list_enum(ds->period->period->event_streams, &i))) {
        GF_MPD_EventStreamEntry *evt;
        u32 j=0;
        if (!es->scheme_id_uri || strcmp(es->scheme_id_uri, GF_SCTE35_SCHEME_URI_OUTBAND))
            continue;
        while ((evt=gf_list_enum(es->entries, &j))) {
            GF_Err e=dasher_scte35_map_one_event(ds, es, evt, seg, prev);
            if (e) return e;
        }
    }
    return GF_OK;
}

/* A section may arrive after another PID has created its segment context.
 * Reconcile retained boundaries when the Period first sees that event.
 * The association is idempotent and survives later manifest rewrites. */
static GF_Err dasher_scte35_reconcile_period(GF_DasherCtx *ctx)
{
    u32 i=0;
    GF_DashStream *ds;
    if (!ctx->current_period) return GF_OK;
    while ((ds = gf_list_enum(ctx->current_period->streams, &i))) {
        u32 j=0;
        GF_DASH_SegmentContext *seg, *prev=NULL;
        if (!ds->rep || !ds->rep->state_seg_list || ds->muxed_base) continue;
        while ((seg=gf_list_enum(ds->rep->state_seg_list, &j))) {
            GF_Err e=dasher_scte35_reconcile_segment(ds, seg, prev);
            if (e) return e;
            prev=seg;
        }
    }
    return GF_OK;
}

static void dasher_mark_segment_start(GF_DasherCtx *ctx, GF_DashStream *ds, GF_FilterPacket *pck, GF_FilterPacket *in_pck)
{
	Bool no_concat;
	GF_DASH_SegmentContext *seg_state=NULL;
	char szSegmentName[GF_MAX_PATH], szSegmentFullPath[GF_MAX_PATH], szIndexName[GF_MAX_PATH], szLLHASTemplate[GF_MAX_PATH];
	GF_DashStream *base_ds = ds->muxed_base ? ds->muxed_base : ds;

	if (ctx->forward_mode) {
		const GF_PropertyValue *p_fname, *p_manifest;

		p_fname = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_FILENAME);
		p_manifest = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_FILENUM);
		if (!p_fname || !p_fname->value.string || !p_manifest) {
			GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Couldn't fetch source URL / idx of segment in forward mode, cannot forward\n"));
			ctx->in_error = GF_TRUE;
			return;
		}
		gf_strcpy(szSegmentName, p_fname->value.string);
		//remove filename property
		if (pck)
			gf_filter_pck_set_property(pck, GF_PROP_PCK_FILENAME, NULL);

		//check for manifest update
		p_manifest = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_DASH_MANIFEST);
		if (p_manifest) {
			if (p_manifest->value.string) {
				if (strstr(p_manifest->value.string, "<MPD")) {
					if (ctx->do_m3u8) {
						GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Manifest forward mode got DASH MPD but output is HLS M3U8, cannot operate - change formats or dasher forward mode\n"));
						ctx->in_error = GF_TRUE;
						return;
					} else {
						dasher_forward_mpd(ctx, p_manifest->value.string);
					}
				} else {
					if (ctx->do_mpd) {
						GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Manifest forward mode got M3U8 but output is DASH MPD, cannot operate - change formats or dasher forward mode\n"));
						ctx->in_error = GF_TRUE;
						return;
					} else {
						dasher_forward_manifest_raw(ctx, ds, p_manifest->value.string, NULL);
					}
				}
			}
			if (pck)
				gf_filter_pck_set_property(pck, GF_PROP_PCK_DASH_MANIFEST, NULL);
		}

		//check for HLS child playlist update
		p_manifest = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_HLS_VARIANT);
		p_fname = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_HLS_VARIANT_NAME);
		if (p_manifest && p_fname && (p_fname->value.string_list.nb_items==p_manifest->value.string_list.nb_items)) {
			u32 i, count = p_fname->value.string_list.nb_items;
			for (i=0; i<count; i++)
				dasher_forward_manifest_raw(ctx, ds, p_manifest->value.string_list.vals[i], p_fname->value.string_list.vals[i]);
		}
		if (pck) {
			if (p_manifest)
				gf_filter_pck_set_property(pck, GF_PROP_PCK_HLS_VARIANT, NULL);
			if (p_fname)
				gf_filter_pck_set_property(pck, GF_PROP_PCK_HLS_VARIANT_NAME, NULL);
		}

		//we need to move from segment name to output name
		if (ctx->forward_mode==DASHER_FWD_ALL)
			goto send_packet;
	}

	if (pck) {
		if (ctx->ntp==DASHER_NTP_YES) {
			u64 ntpts = gf_net_get_ntp_ts();
			gf_filter_pck_set_property(pck, GF_PROP_PCK_SENDER_NTP, &PROP_LONGUINT(ntpts));
		} else if (ctx->ntp==DASHER_NTP_REM) {
			gf_filter_pck_set_property(pck, GF_PROP_PCK_SENDER_NTP, NULL);
		} else if (ctx->ntp==DASHER_NTP_KEEP) {
			const GF_PropertyValue *v = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_SENDER_NTP);
			if (v)
				gf_filter_pck_set_property(pck, GF_PROP_PCK_SENDER_NTP, v);
		}
		if (!ctx->gencues) {
			gf_filter_pck_set_property(pck, GF_PROP_PCK_FILENUM, NULL );
			gf_filter_pck_set_property(pck, GF_PROP_PCK_IDXFILENAME, NULL );
			gf_filter_pck_set_property(pck, GF_PROP_PCK_FILENAME, NULL );
		}

		gf_filter_pck_set_property(pck, GF_PROP_PCK_FILENUM, &PROP_UINT(base_ds->seg_number ) );
		if (base_ds->tpl_use_time)
			gf_filter_pck_set_property(pck, GF_PROP_PCK_MPD_SEGSTART, &PROP_FRAC64_INT(base_ds->seg_start_time, base_ds->mpd_timescale ) );

		if (ctx->gencues) {
			gf_filter_pck_set_property(pck, GF_PROP_PCK_CUE_START, &PROP_BOOL(GF_TRUE));
			if (ds->set_period_switch) {
				ds->set_period_switch = GF_FALSE;
				gf_filter_pck_set_property(pck, GF_PROP_PCK_DASH_PERIOD_START, &PROP_BOOL(GF_TRUE) );
			}
		}
	}

	//only signal file name & insert timelines on one stream for muxed representations
	if (ds->muxed_base) return;

	ds->seg_start_time = ds->first_cts_in_seg;
	if (ds->timescale != ds->mpd_timescale) {
		ds->seg_start_time = gf_timestamp_rescale(ds->seg_start_time, ds->timescale, ds->mpd_timescale);
	}
	ds->last_min_segment_start_time = ds->first_cts_in_seg;
	ds->last_min_segment_start_time *= 1000;
	ds->last_min_segment_start_time /= ds->timescale;

	if (ds->last_min_segment_start_time > ctx->min_segment_start_time)
		ctx->min_segment_start_time = ds->last_min_segment_start_time;

	if (ctx->asto>0)
		dasher_insert_timeline_entry(ctx, base_ds, GF_TRUE);

	if (ctx->store_seg_states) {
		char *kms_uri;
		const GF_PropertyValue *p;
		gf_assert(!ctx->gencues);
		if (!ds->rep->state_seg_list) {
			ds->rep->state_seg_list = gf_list_new();
		}
		if (!ds->rep->dash_dur.num) {
			ds->rep->timescale = ds->timescale;
			ds->rep->streamtype = ds->stream_type;
			ds->rep->timescale_mpd = ds->mpd_timescale;
			p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_HLS_GROUPID);
			if (p)
				ds->rep->groupID = p->value.string;
			p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_HLS_GROUP_REND);
			if (p) {
				ds->rep->nb_group_ids_rend = p->value.string_list.nb_items;
				ds->rep->group_ids_rend = (const char**) p->value.string_list.vals;
			}

			p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_HLS_FORCE_INF);
			if (p)
				ds->rep->hls_forced = p->value.string;

			ds->rep->dash_dur = ds->dash_dur;
			ds->rep->hls_max_seg_dur = (ctx->hls_tdur.num > 0 && ctx->hls_tdur.den) ? ctx->hls_tdur : ds->dash_dur;

			if (!ds->rep->hls_single_file_name) {
				switch (ctx->muxtype) {
				case DASHER_MUX_TS:
				case DASHER_MUX_OGG:
				case DASHER_MUX_RAW:
					break;
				default:
					//rawmux, don't inject init segment URI
					if (ds->rawmux)
						break;
					if (ds->set->bitstream_switching && ds->set->segment_template)
						ds->rep->hls_single_file_name = ds->set->segment_template->hls_init_name ? gf_strdup(ds->set->segment_template->hls_init_name) : NULL;
					else
						ds->rep->hls_single_file_name = ds->init_seg ? gf_strdup(ds->init_seg) : NULL;
				}
			}
			ds->rep->nb_chan = ds->nb_ch;

			// Dolby Digital Plus Online Delivery Playback System Development Guide version 1.5
			// For Dolby Atmos content, the number of decodable objects followed by a slash (/) and then JOC
			if (ds->codec_id == GF_CODECID_EAC3 && ds->atmos_complexity_type) {
				ds->rep->nb_chan = 0;
				sprintf(ds->rep->str_chan, "%d/JOC", ds->atmos_complexity_type);
			}

			if (ds->codec_id == GF_CODECID_AC4) {
				switch(ds->ac4_content_type) {
				// Dolby AC-4 and HTTP Live Streaming Specification 1 November 2021 4.3
				case AC4_IMMERSIVE_STEREO:
				case AC4_IMMERSIVE_STEREO_ATMOS:
					ds->rep->nb_chan = 0;
					sprintf(ds->rep->str_chan, "2/IMSA");
					break;
				case AC4_CHANNEL_BASED_IMMERSIVE_CONTENT:
					ds->rep->nb_chan = 0;
					sprintf(ds->rep->str_chan, "%d/IMSA", ds->nb_ch);
					break;
				case AC4_OBJECT_BASED_AJOC_CONTENT:
					ds->rep->nb_chan = 0;
					sprintf(ds->rep->str_chan, "%d/JOC", ds->nb_ch);
					break;
				default:
					break;
				}
			}

			//we need a copy when flushing MPD after a period switch
			if (ds->rep->m3u8_name) gf_free(ds->rep->m3u8_name);
			ds->rep->m3u8_name = ds->hls_vp_name ? gf_strdup(ds->hls_vp_name) : NULL;
			if (ds->fps.den) {
				ds->rep->fps = ds->fps.num;
				ds->rep->fps /= ds->fps.den;
			}
		}
		GF_SAFEALLOC(seg_state, GF_DASH_SegmentContext);
		if (!seg_state) return;
		seg_state->time = ds->seg_start_time;
		seg_state->seg_num = ds->seg_number;
		if (ctx->do_m3u8 && (ctx->scte35 == SCTE35_ALL
		    || ctx->scte35 == SCTE35_DASH_AUTO || ctx->scte35 == SCTE35_DASH_XML_BIN)) {
			GF_DASH_SegmentContext *prev = gf_list_last(ds->rep->state_seg_list);
			seg_state->event_associations = gf_list_new();
			if (!seg_state->event_associations) {
				gf_free(seg_state);
				ctx->in_error = GF_TRUE;
				return;
			}
			if (dasher_scte35_reconcile_segment(ds, seg_state, prev)) {
				gf_dash_segment_event_associations_del(seg_state);
				gf_free(seg_state);
				ctx->in_error = GF_TRUE;
				return;
			}
		}
		if (ctx->llhls) seg_state->llhls_mode = ctx->llhls;
		else if (ds->set->ssr_mode) seg_state->llhls_mode = GF_DASH_LL_HLS_BRSF;
		ds->current_seg_state = seg_state;
		seg_state->encrypted = GF_FALSE;

		p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_HLS_KMS);
		kms_uri = (p && p->value.string) ? p->value.string : NULL;
		if (ds->tci) {
			u32 s;
			ds->iv_low++;
			if (ds->iv_low == 0)
				ds->iv_high++;
			for (s=0; s<8; s++)
				seg_state->hls_iv[s] = (ds->iv_high >> 8*(7-s) ) & 0xFF;
			for (s=0; s<8; s++)
				seg_state->hls_iv[s+8] = (ds->iv_low >> 8*(7-s) ) & 0xFF;

			seg_state->encrypted = GF_TRUE;
			gf_cryptfout_push_key(ds->dst_filter, & ds->tci->keys[ds->key_idx].key, &seg_state->hls_iv);

			if (ds->tci->keys[ds->key_idx].hls_info)
				kms_uri = ds->tci->keys[ds->key_idx].hls_info;

			ds->nb_crypt_seg++;
			if (ds->tci->keyRoll) {
				if (ds->nb_crypt_seg == ds->tci->keyRoll) {
					ds->nb_crypt_seg = 0;
					ds->key_idx = (ds->key_idx+1) % ds->tci->nb_keys;
				}
			}
		}
		//we need a hard copy as the pid may reconfigure before we flush the segment
		if (kms_uri || ((ctx->muxtype==DASHER_MUX_TS) && (ds->rep->crypto_type!=3)) ) {
			//insert IV if not mp4
			if (!ds->tci && ctx->hlsiv && (!kms_uri || !strstr(kms_uri, "IV=")) && (ctx->muxtype!=DASHER_MUX_ISOM)) {
				p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_CENC_KEY_INFO);
				if (p && (p->value.data.size==37)) {
					char *kms_iv=NULL;
					u8 *iv=p->value.data.ptr + 21;
					char szIV[40];
					u32 i;
					gf_strcpy(szIV, "IV=0x");
					for (i=0; i<16; i++) {
						char szVal[3];
						sprintf(szVal, "%02X", iv[i]);
						gf_strcat(szIV, szVal);
					}
					if (kms_uri && !strstr(kms_uri, "URI=")) {
						gf_dynstrcat(&kms_iv, "URI=\"", NULL);
						gf_dynstrcat(&kms_iv, kms_uri, NULL);
						gf_dynstrcat(&kms_iv, "\"", NULL);
					} else if (kms_uri) {
						gf_dynstrcat(&kms_iv, kms_uri, NULL);
					} else {
						if (!ds->rep->def_kms_used) {
							ds->rep->def_kms_used = 1;
							GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[HLS] Missing key URI in one or more keys - will use dummy one URI=\"gpac:hls:key:locator:null\"\n"));
						}
						gf_dynstrcat(&kms_iv, "URI=\"gpac:hls:key:locator:null\"", NULL);
					}
					gf_dynstrcat(&kms_iv, szIV, ",");
					seg_state->hls_key_uri = kms_iv;
				}
			}
			if (kms_uri && !seg_state->hls_key_uri) {
				if (!strstr(kms_uri, "URI=")) {
					gf_dynstrcat(&seg_state->hls_key_uri, "URI=\"", NULL);
					gf_dynstrcat(&seg_state->hls_key_uri, kms_uri, NULL);
					gf_dynstrcat(&seg_state->hls_key_uri, "\"", NULL);
				} else {
					seg_state->hls_key_uri = gf_strdup(kms_uri);
				}
			}
		}

		if (in_pck && gf_filter_pck_get_mark(in_pck)) {
			gf_assert(seg_state->seg_num == ds->startNumber);
			seg_state->is_discontinuity = GF_TRUE;
		}

		gf_list_add(ds->rep->state_seg_list, seg_state);
		if (ctx->sigfrag) {
			const GF_PropertyValue *frag_range = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_FRAG_RANGE);
			const GF_PropertyValue *frag_url = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_SEG_URL);
			const GF_PropertyValue *frag_name = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_FILENAME);

			if (frag_url && frag_name) {
				seg_state->filename = dasher_strip_base(ctx, ds, frag_url->value.string, frag_name->value.string);
			} else if (frag_range) {
				seg_state->file_offset = frag_range->value.lfrac.num;
				seg_state->file_size = (u32) (frag_range->value.lfrac.den - seg_state->file_offset);

				if (ds->rep->segment_base && !ds->rep->segment_base->initialization_segment) {
					GF_MPD_URL *url;
					GF_SAFEALLOC(url, GF_MPD_URL);
					if (url) {
						GF_SAFEALLOC(url->byte_range, GF_MPD_ByteRange);
						if (url->byte_range) {
							url->byte_range->start_range = 0;
							url->byte_range->end_range = seg_state->file_offset-1;
						}
					}
					ds->rep->segment_base->initialization_segment = url;

					//first seg, remove sidx if present
					//our frag_range includes sidx
					const GF_PropertyValue *sidx_range = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_SIDX_RANGE);
					if (sidx_range) {
						u64 sidx_size = (u64)sidx_range->value.lfrac.den;
						sidx_size -= (u64) sidx_range->value.lfrac.num;
						seg_state->file_offset += sidx_size;
						seg_state->file_size -= (u32) sidx_size;
					}
				}
			} else {
				gf_list_del_item(ds->rep->state_seg_list, seg_state);
				gf_dash_segment_event_associations_del(seg_state);
				gf_free(seg_state);
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Manifest generation only but not fragment information in packet, source demux not properly configured\n"));
				ctx->in_error = GF_TRUE;
			}
		} else if (!ctx->index_media_duration) {
			gf_list_add(ds->pending_segment_states, seg_state);
			ctx->nb_seg_url_pending++;
		}
	}

	szIndexName[0] = 0;
	if (ds->idx_template) {
		//get final segment template - output file name is NULL, we already have solved this in source_setup
		gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_REPINDEX, ds->set->bitstream_switching, szIndexName, base_ds->rep_id, NULL, base_ds->idx_template, NULL, base_ds->seg_start_time, base_ds->rep->bandwidth, base_ds->seg_number, base_ds->stl, ctx->tpl_force);

		gf_strcpy(szSegmentFullPath, szIndexName);
		if (ctx->out_path && !ctx->explicit_mode) {
			char *rel = gf_url_concatenate(ctx->out_path, szIndexName);
			if (rel) {
				gf_strcpy(szSegmentFullPath, rel);
				gf_free(rel);
			}
		}
		if (pck)
			gf_filter_pck_set_property(pck, GF_PROP_PCK_IDXFILENAME, &PROP_STRING(szSegmentFullPath) );
	}

	if (ctx->sseg) {
		if (ctx->gencues) return;

		if (ctx->sigfrag) {
			Bool has_root_sidx = GF_TRUE;
			const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_VOD_SIDX_RANGE);
			if (!p) {
				p = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_SIDX_RANGE);
				has_root_sidx = GF_FALSE;
			}

			if (p) {
				if (ds->rep->segment_base && !ds->rep->segment_base->index_range) {
					GF_SAFEALLOC(ds->rep->segment_base->index_range, GF_MPD_ByteRange);
					if (ds->rep->segment_base->index_range) {
						ds->rep->segment_base->index_range->start_range = p->value.lfrac.num;
						ds->rep->segment_base->index_range->end_range = p->value.lfrac.den-1;
						ds->rep->segment_base->index_range_exact = GF_TRUE;
					}

					if (!ds->rep->segment_base->initialization_segment) {
						GF_SAFEALLOC(ds->rep->segment_base->initialization_segment, GF_MPD_URL);
					}
					if (ds->rep->segment_base->initialization_segment && !ds->rep->segment_base->initialization_segment->byte_range) {
						GF_SAFEALLOC(ds->rep->segment_base->initialization_segment->byte_range, GF_MPD_ByteRange);
						if (ds->rep->segment_base->initialization_segment->byte_range) {
							ds->rep->segment_base->initialization_segment->byte_range->start_range = 0;
							ds->rep->segment_base->initialization_segment->byte_range->end_range = p->value.lfrac.num-1;
						}
					}
				} else if (!has_root_sidx) {
					ctx->in_error = GF_TRUE;
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Several SIDX found but trying to regenerate an on-demand MPD, source file is not compatible. Try re-dashing the content or use main or full profiles\n"));
				}
			}
		}
		return;
	}

	if (ctx->sfile) { // single file for all segments
		GF_MPD_SegmentURL *seg_url;
		gf_assert(ds->rep->segment_list);

		if (ctx->gencues) return;

		GF_SAFEALLOC(seg_url, GF_MPD_SegmentURL);
		if (!seg_url) return;

		gf_list_add(ds->rep->segment_list->segment_URLs, seg_url);
		if (szIndexName[0])
			seg_url->index = dasher_cat_mpd_url(ctx, ds, szIndexName);

		if (ctx->sigfrag) {
			const GF_PropertyValue *frag_range = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_FRAG_RANGE);
			const GF_PropertyValue *frag_url = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_SEG_URL);
			const GF_PropertyValue *frag_name = gf_filter_pck_get_property(in_pck, GF_PROP_PCK_FILENAME);
			if (frag_url && frag_name) {
				seg_url->media = dasher_strip_base(ctx, ds, frag_url->value.string, frag_name->value.string);
				if (ds->rep->segment_list && ds->rep->segment_list->initialization_segment && !ds->rep->segment_list->initialization_segment->sourceURL) {

					frag_url = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_URL);
					frag_name = gf_filter_pid_get_property_str(ds->ipid, "init_url");
					if (frag_url && frag_name) {
						u32 j, nb_base;
						ds->rep->segment_list->initialization_segment->sourceURL = dasher_strip_base(ctx, ds, frag_url->value.string, frag_name->value.string);

						nb_base = gf_list_count(ds->rep->base_URLs);
						for (j=0; j<nb_base; j++) {
							GF_MPD_BaseURL *burl = gf_list_get(ds->rep->base_URLs, j);
							if (! strcmp(burl->URL, frag_url->value.string)) {
								gf_list_rem(ds->rep->base_URLs, j);
								gf_mpd_base_url_free(burl);
								break;
							}
						}
					}
				}
			}
			else if (frag_range) {
				GF_SAFEALLOC(seg_url->media_range, GF_MPD_ByteRange);
				if (seg_url->media_range) {
					seg_url->media_range->start_range = frag_range->value.lfrac.num;
					seg_url->media_range->end_range = frag_range->value.lfrac.den - 1;
				}
				if (ds->rep->segment_list && ds->rep->segment_list->initialization_segment && !ds->rep->segment_list->initialization_segment->byte_range) {
					GF_SAFEALLOC(ds->rep->segment_list->initialization_segment->byte_range, GF_MPD_ByteRange);
					if (ds->rep->segment_list->initialization_segment->byte_range) {
						ds->rep->segment_list->initialization_segment->byte_range->start_range = 0;
						ds->rep->segment_list->initialization_segment->byte_range->end_range = frag_range->value.lfrac.num-1;
					}
				}
			}
		} else {
			gf_list_add(ds->pending_segment_urls, seg_url);
			ctx->nb_seg_url_pending++;
		}
		return;
	}

	if (!ds->stl && !ctx->cues && !ctx->forward_mode && (pck || in_pck) ) {
		Double drift, seg_start = (Double) ds->seg_start_time;
		seg_start /= ds->mpd_timescale;
		drift = seg_start - ((Double)(ds->seg_number - ds->startNumber)) * ds->dash_dur.num / ds->dash_dur.den;

		if ((ds->dash_dur.num>0) && (ABS(drift) * 2 * ds->dash_dur.den > ds->dash_dur.num)) {
			u64 cts = 0;
			if (pck) {
				cts = dasher_translate_cts(ds, gf_filter_pck_get_cts(pck) );
			} else if (in_pck) {
				cts = gf_filter_pck_get_cts(in_pck);
			}
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] First CTS "LLU" in segment %d drifting by %g (more than half a segment duration) from segment time, consider reencoding or using segment timeline\n", cts, ds->seg_number,  drift));
		}
	}

	szLLHASTemplate[0] = 0;
	if (!ctx->forward_mode) {
		/*get final segment template - output file name is NULL, we already have solved this in source_setup
		segment time must be PTO-adjusted !*/
		u64 pto = ds->presentation_time_offset;
		if (base_ds->timescale != base_ds->mpd_timescale) {
			pto = gf_timestamp_rescale(pto, base_ds->timescale, base_ds->mpd_timescale);
		}

		gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_SEGMENT, ds->set->bitstream_switching, szSegmentName, base_ds->rep_id, NULL, base_ds->seg_template, NULL, base_ds->seg_start_time + pto, base_ds->rep->bandwidth, base_ds->seg_number, ds->stl, ctx->tpl_force);

		//generate LLHAS template for SubNumber even in LLHLS
		if (ds->set->ssr_mode || (ctx->llhls>1)) {
			gf_media_mpd_format_segment_name(GF_DASH_TEMPLATE_SEGMENT_SUBNUMBER, ds->set->bitstream_switching, szLLHASTemplate, base_ds->rep_id, NULL, base_ds->seg_template, NULL, base_ds->seg_start_time + pto, base_ds->rep->bandwidth, base_ds->seg_number, ds->stl, ctx->tpl_force);

			//no template used
			if (szLLHASTemplate[0] && !strstr(szLLHASTemplate, "$SubNumber"))
				szLLHASTemplate[0] = 0;
		}
	}


send_packet:

	no_concat=GF_FALSE;
	if (ctx->from_index==IDXMODE_SEG) {
		const GF_PropertyValue *p = gf_filter_pid_get_property_str(ds->ipid, "idx_out");
		if (p) {
			gf_strcpy(szSegmentName, p->value.string);
			gf_strcpy(szSegmentFullPath, p->value.string);
			no_concat = GF_TRUE;
		}
	}
	if (!no_concat)
		gf_strcpy(szSegmentFullPath, szSegmentName);

	if (ctx->explicit_mode) {

	}
	else if (!no_concat && ctx->out_path) {
		char *rel = NULL;
		if (ctx->do_m3u8 && ds->hls_vp_name && !ctx->forward_mode) {
			char *tmp = gf_url_concatenate(ctx->out_path, ds->hls_vp_name);
			if (tmp) {
				rel = gf_url_concatenate(tmp, szSegmentName);
				gf_free(tmp);
			}
		}
		if (!rel)
			rel = gf_url_concatenate(ctx->out_path, szSegmentName);

		if (rel) {
			gf_strcpy(szSegmentFullPath, rel);
			gf_free(rel);
		}
	}

	if (seg_state && !ctx->sigfrag) {
		seg_state->filepath = gf_strdup(szSegmentFullPath);
		seg_state->filename = gf_strdup(szSegmentName);
		if (szLLHASTemplate[0])
			seg_state->llhas_template = gf_strdup(szLLHASTemplate);
	}

	if (ds->rep->segment_list && (ctx->forward_mode!=DASHER_FWD_ALL) && !ctx->gencues) {
		GF_MPD_SegmentURL *seg_url;
		GF_SAFEALLOC(seg_url, GF_MPD_SegmentURL);
		if (seg_url) {
			gf_list_add(ds->rep->segment_list->segment_URLs, seg_url);
			if (!ctx->do_index) {
				seg_url->media = dasher_cat_mpd_url(ctx, ds, szSegmentName);
				if (!ctx->index_media_duration) {
					gf_list_add(ds->pending_segment_urls, seg_url);
					ctx->nb_seg_url_pending++;
				}
			} else {
				seg_url->first_tfdt = in_pck ? gf_filter_pck_get_dts(in_pck) : 0;
				seg_url->first_pck_seq = in_pck ? ds->nb_pck : 0;
				seg_url->frag_start_offset = ds->frag_start_offset;
				seg_url->frag_tfdt = ds->frag_first_ftdt;
				//set constant duration to first packet duration (as used by mp4mx to compute defaults)
				//this will avoid generating trex with different default duration if working with or without sample
				if (!ds->rep->segment_list->sample_duration) {
					if (in_pck) {
						ds->rep->segment_list->sample_duration = gf_filter_pck_get_duration(in_pck);
					} else {
						const GF_PropertyValue *p = gf_filter_pid_get_property(ds->ipid, GF_PROP_PID_CONSTANT_DURATION);
						if (p) ds->rep->segment_list->sample_duration = p->value.uint;
					}

					ds->rep->segment_list->index_mode = GF_TRUE;
					if (ds->pts_minus_cts<0)
						ds->rep->segment_list->pid_delay = (u32) (-ds->pts_minus_cts);
					ds->rep->segment_list->src_timescale = ds->timescale;
				}
			}
			if (szIndexName[0])
				seg_url->index = dasher_cat_mpd_url(ctx, ds, szIndexName);
		}
	}
	if (pck) {
		gf_filter_pck_set_property(pck, GF_PROP_PCK_FILENAME, &PROP_STRING(szSegmentFullPath) );
		if (szLLHASTemplate[0])
			gf_filter_pck_set_property(pck, GF_PROP_PCK_LLHAS_TEMPLATE, &PROP_STRING(szLLHASTemplate) );
	}
}

static Bool dasher_check_loop(GF_DasherCtx *ctx, GF_DashStream *ds)
{
	u32 i, count;
	u32 pmode = GF_PLAYBACK_MODE_NONE;
	u64 ts_offset, max_ts_offset, max_ts_scale;
	const GF_PropertyValue *p;
	if (!ds->src_url) return GF_FALSE;

	//loop requested
	if (ds->loop_state==2) return GF_TRUE;

	count = gf_list_count(ctx->current_period->streams);
	if (!ds->loop_state) {
		for (i=0; i<count; i++) {
			GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, i);

			p = gf_filter_pid_get_property(a_ds->ipid, GF_PROP_PID_PLAYBACK_MODE);
			if (p) pmode = p->value.uint;
			if (pmode == GF_PLAYBACK_MODE_NONE) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Loop requested in subdur mode, but source cannot seek, defaulting to multi period for all streams\n"));
				ctx->loop = GF_FALSE;
				return GF_FALSE;
			}
		}
		ds->loop_state = 1;
	}

	max_ts_offset = 0;
	max_ts_scale = 1;
	//check all input media durations
	for (i=0; i<count; i++) {
		GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, i);

		//one pid is waiting for loop while another has done its subdur and won't process any new segment until the next subdur call, which
		//will never happen since the first PID waits for loop. We must force early generation in this case
		if (a_ds->subdur_done && !ctx->sflush) {
			a_ds->subdur_done = GF_FALSE;
			//remember the max period dur before this forced segment generation
			a_ds->subdur_forced_use_period_dur = dasher_get_period_end(a_ds);
		}

		//wait for each input to query loop
		if (!a_ds->loop_state) {
			a_ds->done = 0;
			return GF_TRUE;
		}

		//get max duration
		ts_offset = a_ds->est_next_dts;

		if (gf_timestamp_less(max_ts_offset, max_ts_scale, ts_offset, a_ds->timescale)) {
			max_ts_offset = ts_offset;
			max_ts_scale = a_ds->timescale;
		}
	}

	//assign ts offset and send stop/play
	for (i=0; i<count; i++) {
		GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, i);

		//if we loop (subdur set and not done) we must update ts offset
		//if keep_ts is not set, we will get called with the same source so we also need to update the timestamp
		if (!ctx->keep_ts || (!a_ds->subdur_done && !a_ds->done && ctx->subdur) ) {
			ts_offset = gf_timestamp_rescale(max_ts_offset, max_ts_scale, a_ds->timescale);
			a_ds->ts_offset = ts_offset;
			//no loop if flushed is forced
			if (!ctx->sflush && (a_ds->ts_offset > a_ds->est_next_dts)) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Looping streams of unequal duration, inserting "LLU" us of timestamp delay in pid %s from %s\n", ((a_ds->ts_offset - a_ds->est_next_dts) * 1000000) / a_ds->timescale, gf_filter_pid_get_name(a_ds->ipid), a_ds->src_url));
			}
		}

		if (a_ds->subdur_done || a_ds->done) continue;

		a_ds->seek_to_pck = 0;
		a_ds->nb_pck = 0;
		a_ds->clamp_done = GF_FALSE;

		a_ds->loop_state = 2;

		if (ctx->subdur) {
			GF_FilterEvent evt;

			GF_FEVT_INIT(evt, GF_FEVT_STOP, a_ds->ipid);
			gf_filter_pid_send_event(a_ds->ipid, &evt);

			gf_filter_pid_set_discard(a_ds->ipid, GF_FALSE);

			dasher_send_transport_hints(ctx, ds);

			GF_FEVT_INIT(evt, GF_FEVT_PLAY, a_ds->ipid);
			evt.play.speed = 1.0;
			gf_filter_pid_send_event(a_ds->ipid, &evt);
		}
	}

	return GF_TRUE;
}

//depending on input formats, streams may be declared with or without DCD. For streams requiring the config, wait for it
static Bool dasher_check_period_ready(GF_DasherCtx *ctx, Bool is_session_end)
{
	u32 i=0;
	GF_DashStream *ds;
	ctx->period_not_ready = GF_FALSE;
	while ((ds = gf_list_enum(ctx->current_period->streams, &i))) {

		if (is_session_end)
			gf_filter_pid_set_discard(ds->ipid, GF_TRUE);

		if (ds->dcd_not_ready) {
			GF_FilterPacket *pck;
			u32 prev = ds->dcd_not_ready;
			ds->dcd_not_ready = 0;
			pck = gf_filter_pid_get_packet(ds->ipid);
			if (!pck) {
				u32 diff = gf_sys_clock() - prev;
				if (diff > 10000) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Failed to initialize PID %s, no packets after %d ms, aborting\n", gf_filter_pid_get_name(ds->ipid), diff));
					ctx->in_error = GF_TRUE;
					return GF_FALSE;
				}
				ds->dcd_not_ready = prev;
				ctx->period_not_ready = GF_TRUE;
				return GF_FALSE;
			}
		}
	}
	return GF_TRUE;
}

void dasher_format_report(GF_Filter *filter, GF_DasherCtx *ctx)
{
	u32 i, count, nb_pc=0;
	Double max_ts=0;
	u32 total_pc = 0;
	char szDS[200];
	char *szStatus = NULL;

	if (!gf_filter_reporting_enabled(filter))
		return;
	if (!ctx->update_report)
		return;
	//don't update at each packet, this would be too much
	if ((ctx->update_report>0) && (ctx->update_report < 20))
		return;

	ctx->update_report = 0;

	count = gf_list_count(ctx->current_period->streams);
	for (i=0; i<count; i++) {
		s32 pc=-1;
		Double mpdtime;
		u32 set_idx;
		u32 rep_idx;
		u8 stype;
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		if (ds->muxed_base) continue;

		set_idx = 1 + gf_list_find(ctx->current_period->period->adaptation_sets, ds->set);
		rep_idx = 1 + gf_list_find(ds->set->representations, ds->rep);
		if (ds->stream_type==GF_STREAM_VISUAL) stype='V';
		else if (ds->stream_type==GF_STREAM_AUDIO) stype='A';
		else if (ds->stream_type==GF_STREAM_TEXT) stype='T';
		else stype='M';

		if (ds->done || ds->subdur_done) {
			sprintf(szDS, "AS#%d.%d type=%c done seg=%u", set_idx, rep_idx, stype, ds->seg_number);
			pc = 10000;
		} else {
			Double done;
			s64 time_diff = ds->last_dts;
			time_diff -= ds->first_dts;
			if (time_diff<0) time_diff=0;

			if (ctx->cues) {
				snprintf(szDS, 200, "AS#%d.%d type=%c seg=%u time="LLD"/%u", set_idx, rep_idx, stype, ds->seg_number, time_diff, ds->timescale);
			} else {
				u32 ddur;
				s64 dur_done = ds->adjusted_next_seg_start;
				dur_done -= (Double) ds->last_dts;
				if (dur_done<0) dur_done=0;
				ddur = gf_timestamp_rescale(ds->dash_dur.num, ds->dash_dur.den, ds->timescale);
				dur_done = ddur - dur_done;
				//this may happen since we don't print info at segment start
				if (dur_done<0) dur_done=0;

				pc = (s32) (dur_done * 10000 / ds->timescale);
				snprintf(szDS, 200, "AS#%d.%d type=%c seg=%u prog="LLU"/%u time="LLD"/%u", set_idx, rep_idx, stype, ds->seg_number, dur_done, ddur, time_diff, ds->timescale);
			}

			mpdtime = (Double) time_diff;
			mpdtime /= ds->timescale;

			if (ds->duration.den && ds->duration.num) {
				done = mpdtime;

				done *= ds->duration.den;
				done /= ds->duration.num;
				pc = (u32) (10000*done);
			}
			if (max_ts<mpdtime)
				max_ts = mpdtime;
		}
		//don't use max, do an average
		total_pc += pc;
		nb_pc++;
		if (szStatus) {
			gf_dynstrcat(&szStatus, szDS, ", ");
		} else {
			gf_dynstrcat(&szStatus, "[", NULL);
			gf_dynstrcat(&szStatus, szDS, NULL);
		}
	}
	if (szStatus)
		gf_dynstrcat(&szStatus, "]", NULL);

	if (nb_pc)
		total_pc /= nb_pc;

	sprintf(szDS, " period=%s", ctx->current_period->period->ID ? ctx->current_period->period->ID : "1");
	gf_dynstrcat(&szStatus, szDS, NULL);
	if (total_pc!=10000) {
		sprintf(szDS, " time=%.2fs prog=%d", max_ts, total_pc/100);
		gf_dynstrcat(&szStatus, szDS, NULL);
	}
	gf_filter_update_status(filter, total_pc, szStatus);
	gf_free(szStatus);
}

static void dasher_drop_input(GF_DasherCtx *ctx, GF_DashStream *ds, Bool discard_all)
{
	if (ds->sbound) {
		while (gf_list_count(ds->packet_queue)) {
			GF_FilterPacket *pck = gf_list_pop_front(ds->packet_queue);
			if (gf_filter_pck_get_sap(pck)) {
				if (ds->nb_sap_in_queue)
					ds->nb_sap_in_queue --;
			}
			gf_filter_pck_unref(pck);
			if (!discard_all) break;
		}
	} else {
		gf_filter_pid_drop_packet(ds->ipid);
	}
	if (discard_all) {
		gf_filter_pid_set_discard(ds->ipid, GF_TRUE);
	}
}

static void dasher_inject_eods(GF_DasherCtx *ctx, GF_DashStream *ds, Bool forced)
{
	//in dynamic mode, send end of dash segment marker to flush segment right away, otherwise we will
	//flush the segment at next segment start which could be after the segment AST => 404
	//
	//if subdur no need to do so as we will close the muxer right after
	//if sigfrag no need to do so since we don't generate media packets
	if (!ctx->subdur && ((ctx->dmode>=GF_DASH_DYNAMIC) || forced) && !ctx->sigfrag && !ctx->do_index) {
		GF_FilterPacket *eods_pck;
		eods_pck = gf_filter_pck_new_alloc(ds->opid, 0, NULL);
		if (eods_pck) {
			gf_filter_pck_set_property(eods_pck, GF_PROP_PCK_EODS, &PROP_BOOL(GF_TRUE) );
			gf_filter_pck_send(eods_pck);
		}
	}
}

static const char *empty_ttml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<tt xmlns=\"http://www.w3.org/ns/ttml\" xml:lang=\"en\">\n<head/>\n<body/>\n</tt>";

static void dasher_send_empty_segment(GF_DasherCtx *ctx, GF_DashStream *ds)
{
	GF_FilterPacket *pck=NULL;
	u8 *data;

	if (ds->segment_started) {
		if (ds->nb_comp_done >= ds->nb_comp) {
			gf_assert(0);
			return;
		}
		u64 next_cts = ds->first_cts_in_seg + gf_timestamp_rescale(ds->dash_dur.num, ds->dash_dur.den, ds->timescale);
		ds->first_cts_in_next_seg = next_cts;
		ds->nb_comp_done ++;
		ds->split_dur_next = 0;
		ds->seg_done = GF_TRUE;

		dasher_inject_eods(ctx, ds, GF_FALSE);

		//force to be last rep in set to be done
		ds->nb_rep_done = ds->nb_rep-1;
		dasher_flush_segment(ctx, ds, GF_FALSE);

		ds->first_cts_in_seg = next_cts;
		ds->split_dur_next = 0;
	}

	if (ds->opid && (!ctx->from_index || (ctx->from_index==IDXMODE_SEG) )) {

		if (ds->codec_id == GF_CODECID_SUBS_XML) {
			//write empty TTML doc
			u32 len = (u32) strlen(empty_ttml);
			pck = gf_filter_pck_new_alloc(ds->opid, len+1, &data);
			memcpy(data, empty_ttml, len);
			data[len] = 0;
		} else if (ds->codec_id == GF_CODECID_WEBVTT) {
			//write empty cue box, 8 byte size of type vtte
			pck = gf_filter_pck_new_alloc(ds->opid, 8, &data);
			data[0] = data[1] = data[2] = 0; data[3] = 8;
			data[4] = 'v'; data[5] = 't'; data[6] = 't'; data[7] = 'e';
		} else if (ds->codec_id == GF_CODECID_TX3G) {
			//write empty tx3g sample, 2 bytes text len=0
			pck = gf_filter_pck_new_alloc(ds->opid, 2, &data);
			data[0] = data[1] = 0;
		} else {
			pck = gf_filter_pck_new_alloc(ds->opid, 0, &data);
		}

		gf_filter_pck_set_dts(pck, ds->first_cts_in_seg+ds->first_cts);
		gf_filter_pck_set_cts(pck, ds->first_cts_in_seg+ds->first_cts);
		gf_filter_pck_set_sap(pck, GF_FILTER_SAP_1);
		//we don't assign a duration

		GF_LOG(GF_LOG_DEBUG, GF_LOG_DASH, ("[Dasher] Sending empty text packet CTS "LLU"/%d\n", ds->first_cts_in_seg, ds->timescale));
	}

	dasher_mark_segment_start(ctx, ds, pck, NULL);
	ds->segment_started = GF_TRUE;
	if (pck) {
		gf_filter_pck_send(pck);
		ctx->period_pck_sent = GF_TRUE;
	}

	if (ctx->do_index) {
		GF_MPD_SegmentURL *s = gf_list_last(ds->rep->segment_list->segment_URLs);
		s->first_tfdt = ds->first_cts_in_seg;
	}

	ds->first_cts_in_next_seg = ds->first_cts_in_seg + gf_timestamp_rescale(ds->dash_dur.num, ds->dash_dur.den, ds->timescale);
	ds->est_first_cts_in_next_seg = ds->first_cts_in_next_seg;
}

static void dasher_set_pto(GF_DashStream *ds, u64 pto_adj)
{
	ds->period_pto = pto_adj;
	if (ds->rep->segment_list)
		ds->rep->segment_list->presentation_time_offset = pto_adj;
	else if (ds->rep->segment_template)
		ds->rep->segment_template->presentation_time_offset = pto_adj;
	else if (ds->set->segment_template)
		ds->set->segment_template->presentation_time_offset = pto_adj;
	else if (ds->set->segment_list)
		ds->set->segment_list->presentation_time_offset = pto_adj;
	else if (ds->rep->segment_base) {
		ds->rep->segment_base->presentation_time_offset = pto_adj;
		ds->rep->segment_base->timescale = ds->mpd_timescale;
	}
}

//start of the period as written in the MPD: what the representation does not set, it inherits from its set. NULL if not set
static u64 *dasher_find_pto(GF_MPD_Representation *rep, GF_MPD_AdaptationSet *set)
{
	u64 *pto = NULL;
	if (rep->segment_list) pto = &rep->segment_list->presentation_time_offset;
	else if (rep->segment_template) pto = &rep->segment_template->presentation_time_offset;
	else if (rep->segment_base) pto = &rep->segment_base->presentation_time_offset;
	if (pto && *pto) return pto;

	pto = NULL;
	if (set && set->segment_list) pto = &set->segment_list->presentation_time_offset;
	else if (set && set->segment_template) pto = &set->segment_template->presentation_time_offset;
	return (pto && *pto) ? pto : NULL;
}

//what to add to the segment times to count from the start of the period
static s64 dasher_get_period_shift(GF_DashStream *ds)
{
	return (s64) gf_timestamp_rescale(ds->presentation_time_offset, ds->timescale, ds->mpd_timescale) - (s64) ds->period_pto;
}

//remember where the segment times are in the period, purging needs it also when the period is over
static void dasher_update_period_shift(GF_DashStream *ds)
{
	if (ds->rep) ds->rep->period_shift = dasher_get_period_shift(ds);
}

static Bool dasher_scte35_boundary_due(u64 packet_cts, u32 packet_timescale, u32 sap_type, u64 boundary_time)
{
	if (!sap_type || !packet_timescale) return GF_FALSE;
	return gf_timestamp_greater_or_equal(packet_cts, packet_timescale, boundary_time, 90000);
}

/* Each visual representation schedules its own cuts before the period-global
 * MPD EventStream de-duplicates event IDs. Multiple future splice events may
 * arrive before the first RAP; one mutable pending slot loses later events. */
typedef struct {
	u32 event_id;
	u64 event_time;
	u64 event_end; /* retire only after the last planned cut is serviced */
} DasherScteSeenEvent;

typedef struct {
	u64 time; /* 90 kHz SCTE source clock */
} DasherSctePendingCut;

static void dasher_scte35_clear_schedule(GF_DashStream *ds)
{
	if (ds->scte35_pending_cuts) {
		while (gf_list_count(ds->scte35_pending_cuts)) gf_free(gf_list_pop_back(ds->scte35_pending_cuts));
		gf_list_del(ds->scte35_pending_cuts);
		ds->scte35_pending_cuts = NULL;
	}
	if (ds->scte35_seen_events) {
		while (gf_list_count(ds->scte35_seen_events)) gf_free(gf_list_pop_back(ds->scte35_seen_events));
		gf_list_del(ds->scte35_seen_events);
		ds->scte35_seen_events = NULL;
	}
	ds->scte35_completed_cut = 0;
}

static GF_Err dasher_scte35_insert_cut(GF_List *cuts, DasherSctePendingCut *cut)
{
	u32 i, count = gf_list_count(cuts);
	for (i=0; i<count; i++) {
		DasherSctePendingCut *existing = gf_list_get(cuts, i);
		if (existing->time == cut->time) {
			gf_free(cut);
			return GF_OK;
		}
		if (existing->time > cut->time) return gf_list_insert(cuts, cut, i);
	}
	return gf_list_add(cuts, cut);
}

/* Do not treat a second transmission of an already-consumed event as a new
 * splice. Identity is (event ID, source presentation time), per rendition. */
static GF_Err dasher_scte35_schedule_boundary(Bool needs_idr, u32 stream_type,
	u32 event_id, u64 splice_time, u64 duration, u64 completed_cut,
	GF_List **pending, GF_List **seen)
{
	DasherScteSeenEvent *record;
	DasherSctePendingCut *start, *end = NULL;
	u32 i;
	GF_Err e;
	if (!needs_idr || stream_type != GF_STREAM_VISUAL) return GF_OK;
	/* A replay whose nominal start precedes an already serviced RAP cannot
	 * request a second cut. Out-of-order FUTURE events are still accepted. */
	if (completed_cut && splice_time <= completed_cut) return GF_OK;
	if (!*seen) {
		*seen = gf_list_new();
		if (!*seen) return GF_OUT_OF_MEM;
	}
	if (!*pending) {
		*pending = gf_list_new();
		if (!*pending) return GF_OUT_OF_MEM;
	}
	for (i=0; i<gf_list_count(*seen); i++) {
		DasherScteSeenEvent *existing = gf_list_get(*seen, i);
		if ((existing->event_id == event_id) && (existing->event_time == splice_time))
			return GF_OK;
	}
	GF_SAFEALLOC(record, DasherScteSeenEvent);
	GF_SAFEALLOC(start, DasherSctePendingCut);
	if (!record || !start) {
		gf_free(record);
		gf_free(start);
		return GF_OUT_OF_MEM;
	}
	start->time = splice_time;
	if (duration && (duration != (u64)-1) && (splice_time <= ((u64)-1) - duration)) {
		GF_SAFEALLOC(end, DasherSctePendingCut);
		if (!end) { gf_free(record); gf_free(start); return GF_OUT_OF_MEM; }
		end->time = splice_time + duration;
	}
	record->event_id = event_id;
	record->event_time = splice_time;
	record->event_end = end ? end->time : splice_time;
	e = gf_list_add(*seen, record);
	if (e) { gf_free(record); gf_free(start); gf_free(end); return e; }
	e = dasher_scte35_insert_cut(*pending, start);
	if (e) { gf_list_del_item(*seen, record); gf_free(record); gf_free(start); gf_free(end); return e; }
	if (end) {
		e = dasher_scte35_insert_cut(*pending, end);
		if (e) return e;
	}
	return GF_OK;
}

/* Completed live events must not accumulate for the channel lifetime. Once
 * all planned cuts are past, remember only the monotonic serviced watermark:
 * it also rejects stale retransmissions after their per-event key is freed. */
static void dasher_scte35_prune_seen(GF_List *seen, u64 completed_cut)
{
	u32 i=0;
	if (!seen) return;
	while (i<gf_list_count(seen)) {
		DasherScteSeenEvent *record = gf_list_get(seen, i);
		if (record->event_end > completed_cut) { i++; continue; }
		gf_list_rem(seen, i);
		gf_free(record);
	}
}

static Bool dasher_scte35_next_cut(GF_List *pending, u64 *time)
{
	DasherSctePendingCut *cut = pending ? gf_list_get(pending, 0) : NULL;
	if (!cut) return GF_FALSE;
	*time = cut->time;
	return GF_TRUE;
}

/* A single RAP may satisfy several pending transitions: consume all due
 * times but create at most one segment cut at that physical boundary. */
static Bool dasher_scte35_consume_due(GF_List *pending, u64 cts, u32 timescale, u32 sap_type)
{
	Bool had_due = GF_FALSE;
	u64 when;
	if (!sap_type || !timescale) return GF_FALSE;
	while (dasher_scte35_next_cut(pending, &when)
		&& dasher_scte35_boundary_due(cts, timescale, sap_type, when)) {
		gf_free(gf_list_pop_front(pending));
		had_due = GF_TRUE;
	}
	return had_due;
}

/* SSAI is opt-in: ordinary DASH/HLS keeps its original independent
 * representation segmenter. Only un-muxed A/V streams take part. */
static void dasher_ssai_select_reference(GF_DasherCtx *ctx)
{
    u32 i, n;
    if (!ctx->ssai_align || !ctx->ssai_cut_times) return;
    if (ctx->ssai_ref && gf_list_find(ctx->current_period->streams, ctx->ssai_ref) >= 0)
        return;
    ctx->ssai_ref = NULL;
    while (gf_list_count(ctx->ssai_cut_times))
        gf_free(gf_list_pop_back(ctx->ssai_cut_times));
    n = gf_list_count(ctx->current_period->streams);
    for (i=0; i<n; i++) {
        GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
        ds->ssai_cut_index = 0;
        if (!ctx->ssai_ref && !ds->muxed_base && ds->stream_type == GF_STREAM_VISUAL)
            ctx->ssai_ref = ds;
    }
}

/* Bound the retained common-cut history after all active followers have
 * passed its oldest entry; no leak during long-running live channels. */
static void dasher_ssai_trim(GF_DasherCtx *ctx)
{
    u32 i, n;
    Bool all_seen = GF_TRUE;
    if (!ctx->ssai_ref || !gf_list_count(ctx->ssai_cut_times)) return;
    n = gf_list_count(ctx->current_period->streams);
    for (i=0; i<n; i++) {
        GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
        if (ds == ctx->ssai_ref || ds->done || ds->muxed_base) continue;
        if (ds->stream_type != GF_STREAM_VISUAL && ds->stream_type != GF_STREAM_AUDIO) continue;
        if (!ds->ssai_cut_index) { all_seen = GF_FALSE; break; }
    }
    if (!all_seen) return;
    gf_free(gf_list_pop_front(ctx->ssai_cut_times));
    for (i=0; i<n; i++) {
        GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
        if (ds->ssai_cut_index) ds->ssai_cut_index--;
    }
}

/* A cut belongs to the presentation clock, not a segment number. */
static Bool dasher_ssai_boundary_reached(u64 source_cts, u32 timescale, u64 cut90k)
{
    return gf_timestamp_greater_or_equal(source_cts, timescale, cut90k, 90000);
}

static GF_Err dasher_handle_scte35(GF_DasherCtx *ctx, GF_FilterPacket *pck, GF_DashStream *ds)
{
	GF_Err ret = GF_OK;
	const u8 *data = NULL;
	u32 size = 0;

	if (ctx->scte35 == SCTE35_NONE)
		return GF_OK;

	if (ds->codec_id == GF_CODECID_SCTE35) {
		data = gf_filter_pck_get_data(pck, &size);
		if (!data || !size) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] skipping SCTE-35 packet with no data: check your filter chain\n"));
			return GF_OK;
		}
	} else {
		const GF_PropertyValue *emsg = gf_filter_pck_get_property_str(pck, "scte35");
		if (!emsg) return GF_OK;
		data = emsg->value.data.ptr;
		size = emsg->value.data.size;
	}

	if (ctx->scte35 == SCTE35_INBAND || ctx->scte35 == SCTE35_ALL) {
		//check if we already have a SCTE-35 inband event
		GF_MPD_Inband_Event *event;
		u32 ibe = 0;
		Bool found = GF_FALSE;
		while ( (event = (GF_MPD_Inband_Event*) gf_list_enum(ds->set->inband_event, &ibe)) ) {
			if (!strcmp(event->scheme_id_uri, GF_SCTE35_SCHEME_URI_INBAND)) {
				found = GF_TRUE;
				break;
			}
		}

		if (!found) {
			GF_SAFEALLOC(event, GF_MPD_Inband_Event);
			if (!event) return GF_OUT_OF_MEM;
			event->scheme_id_uri = gf_strdup(GF_SCTE35_SCHEME_URI_INBAND);
			gf_list_add(ds->set->inband_event, event);
		}
	}

	if (ctx->scte35 == SCTE35_DASH_AUTO || ctx->scte35 == SCTE35_DASH_XML_BIN || ctx->scte35 == SCTE35_ALL) {
		//check if we already have an event stream
		GF_List *event_streams = ds->period->period->event_streams;
		GF_MPD_EventStream *es = NULL;
		GF_MPD_EventStreamEntry *evt = NULL;
		u32 esi = 0;
		while ( (es = (GF_MPD_EventStream*) gf_list_enum(event_streams, &esi)) ) {
			if (!strcmp(es->scheme_id_uri, GF_SCTE35_SCHEME_URI_OUTBAND))
				break;
			else
				es = NULL;
		}

		if (!es) {
			GF_SAFEALLOC(es, GF_MPD_EventStream);
			es->scheme_id_uri = gf_strdup(GF_SCTE35_SCHEME_URI_OUTBAND);
			if (!es->scheme_id_uri) goto fail;
			es->entries = gf_list_new();
			if (!es->entries) goto fail;
			gf_list_add(event_streams, es);
		}

		GF_SAFEALLOC(evt, GF_MPD_EventStreamEntry);
		if (!evt) goto fail;
		evt->xmlns = gf_strdup("http://www.scte.org/schemas/35/2016");
		if (!evt->xmlns) goto fail;

		Bool needs_idr = GF_FALSE;
		u64 dur = 0;
		if (scte35dec_get_timing(data, size, &evt->presentation_time, &dur, &evt->id, &needs_idr)) {
            /* SCTE may reach multiple video PIDs with the same event ID. */
            GF_DashStream *splice_ds = (ctx->ssai_align && ctx->ssai_ref) ? ctx->ssai_ref : ds;
            ret = dasher_scte35_schedule_boundary(needs_idr, splice_ds->stream_type,
                evt->id, evt->presentation_time, dur, splice_ds->scte35_completed_cut,
                &splice_ds->scte35_pending_cuts, &splice_ds->scte35_seen_events);
            if (ret) goto exit;
			Bool found = GF_FALSE;
			GF_MPD_EventStreamEntry *ese = NULL;
			u32 i = 0;
			while ( (ese = (GF_MPD_EventStreamEntry*) gf_list_enum(es->entries, &i)) ) {
				//remove duplicate IDs as they should convey redundant information
				if (ese != evt && ese->id == evt->id) {
					found = GF_TRUE;
					goto exit;
				}
			}

			if (!found) {
				evt->duration = (u32)dur;
				/* Raw SCTE-35 splice_time and break_duration use 90 kHz. */
				es->timescale = 90000;
				evt->message = gf_malloc(size);
				if (!evt->message) goto fail;
				memcpy(evt->message, data, size);
				evt->message_size = size;
				gf_list_add(es->entries, evt);
				/* Audio or another rendition may already have reached this
				 * boundary before the section arrived on the video PID. */
				return dasher_scte35_reconcile_period(ctx);
			}
		}

		goto exit;

fail:
		ret = GF_OUT_OF_MEM;
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Failed allocation in SCTE35 event, skipping\n"));
		if (es) {
			gf_free(es->entries);
			gf_free(es->scheme_id_uri);
			gf_free(es);
		}
exit:
		if (evt) {
			gf_free(evt->xmlns);
			gf_free(evt->message);
			gf_free(evt);
		}
	}

	return ret;
}



static GF_Err dasher_process(GF_Filter *filter)
{
	u32 i, count, nb_init, has_init, nb_reg_done;
	GF_DasherCtx *ctx = gf_filter_get_udta(filter);
	GF_Err e;
	Bool force_flush_manifest = GF_FALSE;
	u32 nb_seg_waiting = 0;
	u32 nb_seg_active = 0;

	ctx->has_pid_removed = GF_FALSE;
	if (ctx->in_error) {
		gf_filter_abort(filter);
		return GF_SERVICE_ERROR;
	}
	if (!ctx->utc_initialized) {
		dasher_init_utc(filter, ctx);
		if (!ctx->utc_initialized) return GF_OK;
	}

	//session regulation is on and we have a an MPD (setup done) and a next time (first seg processed)
	//check if we have reached the next time
	if (ctx->sreg && !ctx->state && ctx->mpd && ctx->mpd->gpac_next_ntp_ms) {
		s64 diff = (s64) ctx->mpd->gpac_next_ntp_ms;
		diff -= (s64) gf_net_get_ntp_ms();
		if (diff>100) {
			GF_LOG(GF_LOG_DEBUG, GF_LOG_DASH, ("[Dasher] Next generation scheduled in %d ms, nothing to do\n", diff));
			gf_filter_ask_rt_reschedule(filter, (u32) (diff*1000));
			return GF_OK;
		}
	}

	//streams in period are not all ready, wait for them
	if (ctx->period_not_ready) {
		Bool is_eos;
		//postpone until no pending connections, otherwise we may add input streams in the wrong period
		if (gf_filter_connections_pending(filter))
			return GF_OK;

		is_eos = gf_filter_end_of_session(filter);
		if (! dasher_check_period_ready(ctx, is_eos)) {
			return is_eos ? GF_SERVICE_ERROR : GF_OK;
		}
		e = dasher_setup_period(filter, ctx, NULL);
		if (e) return e;
	}
	if (ctx->check_connections) {
		if (gf_filter_connections_pending(filter))
			return GF_OK;
		ctx->check_connections = GF_FALSE;
	}

	if (ctx->is_eos)
		return GF_EOS;
	if (ctx->setup_failure)
		return ctx->setup_failure;

	dasher_ssai_select_reference(ctx);
	count = gf_list_count(ctx->current_period->streams);
	if (!ctx->min_cts_period.den) {
		u64 min_ts=0, min_timescale = 0;
		u32 num_ready=0, num_blocked=0;
		Bool wait_pck = GF_FALSE, blocking_ref = GF_FALSE;
		for (i=0; i<count; i++) {
			GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
			if (ctx->force_period_switch) {
				break;
			}
			GF_FilterPacket *pck = gf_filter_pid_get_packet(ds->ipid);
			if (ctx->has_pid_removed) return GF_OK;
			if (!pck) {
				//the period start is the smallest timestamp of all streams: wait for a packet on each stream
				//still running, or a live input whose streams do not arrive together gets the start of the
				//first one seen, and the others are shifted against it
				//sparse streams (text) may legitimately have no packet for a long time, do not wait for them
				if (!gf_filter_pid_is_eos(ds->ipid) && !gf_filter_pid_is_sparse(ds->ipid)) wait_pck = GF_TRUE;
				continue;
			}
			if (gf_filter_pck_is_blocking_ref(pck)) blocking_ref = GF_TRUE;

			u64 ts = gf_filter_pck_get_cts(pck);
			if (ts != GF_FILTER_NO_TS) {
				//only adjust if delay is negative (skip), otherwise (delay) keep min ts as is.
				//Not doing so will set the rep PTO to the delay, canceling the delay ...
				ts = dasher_apply_skip(ts, ds->pts_minus_cts);
				//a minimum of 0 is a valid one, check the timescale to know if a minimum is set
				if (!min_timescale || gf_timestamp_less(ts, ds->timescale, min_ts, min_timescale)) {
					min_ts = ts;
					min_timescale = ds->timescale;
				}
			}
			num_ready++;
			if (gf_filter_pid_would_block(ds->ipid)) num_blocked++;
		}
		//wait unless a packet we hold blocks its source, which may then never deliver the missing ones,
		//or the session is being closed (dynlast marks the streams done without using their packets)
		if (wait_pck && !blocking_ref && (ctx->dmode != GF_MPD_TYPE_DYNAMIC_LAST)) {
			//nothing to hold back yet, we are called again when a packet arrives
			if (!num_ready) return GF_OK;
			if (!ctx->min_cts_wait_start) ctx->min_cts_wait_start = MAX(gf_sys_clock(), 1);
			//same limit as the MP4 muxer: a stream may be declared and never sent, or its source blocked by the packets we hold
			if (gf_sys_clock() - ctx->min_cts_wait_start <= 10000) {
				//the packets we hold stay pending: without a delay we would be called again at once until the missing one arrives
				//(the scheduler counts in ms and runs a task due in less than 1 ms at once)
				gf_filter_ask_rt_reschedule(filter, 10000);
				return GF_OK;
			}
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] No packet on one or more streams after 10s, computing period start without them\n"));
		}
		if (count) {
			if (num_ready < num_blocked) return GF_OK;
		}
		ctx->min_cts_period.num = min_ts;
		ctx->min_cts_period.den = min_timescale;
		ctx->min_cts_wait_start = 0;

		if (ctx->force_period_switch)
			count = gf_list_count(ctx->current_period->streams);
	}

	nb_init = has_init = nb_reg_done = 0;

	for (i=0; i<count; i++) {
		GF_DashStream *base_ds;
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		gf_assert(ds);
		if (ds->done) continue;
		base_ds = ds->muxed_base ? ds->muxed_base : ds;
		//subdur mode abort, don't process
		if (ds->subdur_done) {
			continue;
		}
		if (ds->seg_done) {
			//if seg is done, consider we are done regulating this source for the time being
			if (ctx->sreg)
				nb_reg_done++;
			continue;
		}

		if (ctx->dmode == GF_MPD_TYPE_DYNAMIC_LAST) {
			if (!ds->done && ds->opid) gf_filter_pid_set_eos(ds->opid);
			ds->done = 1;
			continue;
		}

		dasher_setup_preselection(ctx, ds, ds->ipid);

		//flush as much as possible
		while (1) {
			u32 sap_type, dur, o_dur, split_dur;
			s32 check_dur;
			u64 cts, orig_cts, dts, split_dur_next, pcont_cts;
			Bool seg_over = GF_FALSE;
			Bool is_packet_split = GF_FALSE;
			Bool is_queue_flush = GF_FALSE;
			GF_FilterPacket *dst;
			GF_FilterPacket *pck = NULL;

			if (!ds->request_period_switch) {
				gf_assert(ds->period == ctx->current_period);
				pck = gf_filter_pid_get_packet(ds->ipid);
				if (pck && ds->is_discontinuity) {
					gf_filter_pck_set_mark(pck, GF_TRUE);
					ds->is_discontinuity = GF_FALSE;
				}

				//pid removal while fetching, abort current process
				if (ctx->has_pid_removed) return GF_OK;

				//we may change period after a packet fetch (reconfigure of input pid)
				if ((ds->period != ctx->current_period) || ds->request_period_switch) {
					//in closest mode, flush queue
					if (!ds->sbound || !gf_list_count(ds->packet_queue)) {
						gf_assert(gf_list_find(ctx->current_period->streams, ds)<0);
						count = gf_list_count(ctx->current_period->streams);
						i--;
						break;
					}
					is_queue_flush = GF_TRUE;
				}

				/*text streams, insert an empty segment if we are one segment behind last produced segment on other pids
				- we don't generate if behind this last time in case a next packet comes in
				- we only insert an empty segment if PID is done (eos) or if we generate for real-time

				We cannot apply this in non real-time before end of stream, as we would end up starting a segment while next packet could be in the past (previous seg)

				TODO: extend this to send empty segments for other streams (audio, video) in case of signal loss ??
				*/
				if (!pck
					&& (ds->stream_type==GF_STREAM_TEXT)
					&& !ds->muxed_base
					&& (gf_filter_pid_is_eos(ds->ipid) || (ctx->dmode==GF_MPD_TYPE_DYNAMIC))
				) {
					u64 ddur_ms = (1000*ds->dash_dur.num)/ds->dash_dur.den;
					while (ds->last_min_segment_start_time + ddur_ms < ctx->last_min_segment_start_time) {
						dasher_send_empty_segment(ctx, ds);
					}
				}
			} else {
				is_queue_flush = GF_TRUE;
			}
			if (ds->sbound && pck && gf_filter_pck_is_blocking_ref(pck)) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Cannot use `sbound` with blocking input packet references, disabling packet buffering for PID %s\n", gf_filter_pid_get_name(ds->ipid) ));
				ds->sbound = DASHER_BOUNDS_OUT;
			}

			//skipped merged tile base
			if (ds->merged_tile_dep) {
				if (pck) gf_filter_pid_drop_packet(ds->ipid);
				pck = NULL;
			}
			//queue mode
			else if (ds->sbound) {
				if (!is_queue_flush && pck) {
					gf_filter_pck_ref(&pck);
					gf_filter_pid_drop_packet(ds->ipid);
					gf_list_add(ds->packet_queue, pck);
					if (gf_filter_pck_get_sap(pck))
						ds->nb_sap_in_queue ++;
				}
				if (
					//we are flushing due to period switch
					is_queue_flush
					//we are flushing due to end of stream
					|| gf_filter_pid_is_eos(ds->ipid) || ds->clamp_done
				) {
					pck = gf_list_get(ds->packet_queue, 0);
					is_queue_flush = GF_TRUE;
				} else if (
					//if current segment is not started, always get packet from queue
					!ds->segment_started
					//wait until we have more than 2 saps to get packet from queue, to check if next sap will be closer or not
					|| (ds->nb_sap_in_queue>=2)
				) {
					pck = gf_list_get(ds->packet_queue, 0);
				} else {
					pck = NULL;
				}
			}


			if (!pck) {
				Bool ds_is_done=GF_FALSE;
				if (ds->request_period_switch) {
					e = dasher_stream_period_changed(filter, ctx, ds, (ds->request_period_switch==2) ? GF_TRUE : GF_FALSE);
					if (e < 0) {
						GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Period switch request failed.\n"));
						i--;
						break;
					}
					gf_assert(gf_list_find(ctx->current_period->streams, ds)<0);
					count = gf_list_count(ctx->current_period->streams);
					i--;
					break;
				} else if (ctx->has_pending_discontinuity) {
					//if we have pending discontinuity and no input packets, force a period switch for this stream
					//otherwise we could loop indefinitely if the input is waiting for the other streams to be released
					ds->request_period_switch = GF_TRUE;
					break;
				}

				if (ds->clamp_done) {
					ds_is_done=GF_TRUE;
				} else if (gf_filter_pid_is_eos(ds->ipid)) {
					if (gf_filter_pid_is_flush_eos(ds->ipid)) {
						if (ds->segment_started && !ds->seg_done) {
							ds->seg_done = GF_TRUE;
							ds->first_cts_in_next_seg = ds->est_first_cts_in_next_seg;
							ds->est_first_cts_in_next_seg = 0;
							if (base_ds->nb_comp_done < base_ds->nb_comp) {
								base_ds->nb_comp_done ++;
								if (base_ds->nb_comp_done == base_ds->nb_comp) {
									dasher_flush_segment(ctx, base_ds, GF_FALSE);
									dasher_inject_eods(ctx, base_ds, GF_TRUE);
								}
							} else {
								gf_assert(0);
							}
						}
 					} else {
						ds_is_done=GF_TRUE;
					}
				}
				if (ds_is_done) {
					u32 ds_done = 1;

					if (!ds->clamp_done && !ds->muxed_base && (ds->stream_type==GF_STREAM_TEXT)) {
						u32 s_idx;
						u64 ddur_ms;
						Bool over = GF_TRUE;
						for (s_idx=0; s_idx<count; s_idx++) {
							GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, s_idx);
							if (a_ds == ds) continue;
							if (a_ds->stream_type==GF_STREAM_TEXT) continue;
							if (!a_ds->done) {
								over = GF_FALSE;
								break;
							}
						}
						if (!over)
							break;

						//text streams, insert empty segments if we are one segment behind (and including) last produced segment on other pids
						ddur_ms = (1000*ds->dash_dur.num)/ds->dash_dur.den;
						while (ds->last_min_segment_start_time + ddur_ms <= ctx->min_segment_start_time) {
							dasher_send_empty_segment(ctx, ds);
						}
					}


					if ((ctx->loop || ctx->sflush) && dasher_check_loop(ctx, ds)) {
						if (ctx->subdur)
							break;
						//loop on the entire source, consider the stream not done for segment flush
						if (ctx->sflush != SFLUSH_END)
							ds_done = 0;
					}

					ds->clamp_done = GF_FALSE;

					ctx->update_report = -1;
					//opid may be NULL for skipped tile rep
					if (!ctx->sigfrag && ds->opid)
						gf_filter_pid_set_eos(ds->opid);

					if (!ds->done) ds->done = ds_done;
					ds->seg_done = GF_TRUE;
					force_flush_manifest = GF_TRUE;
					ds->first_cts_in_next_seg = ds->est_first_cts_in_next_seg;
					if ((ds->stream_type==GF_STREAM_TEXT) && !ds->muxed_base && (ds->first_cts_in_next_seg == ds->first_cts_in_seg)) {
						u64 segdur = gf_timestamp_rescale(ds->dash_dur.num, ds->dash_dur.den, ds->timescale);
						if (segdur) ds->first_cts_in_next_seg = ds->first_cts_in_seg + segdur;
					}
					ds->est_first_cts_in_next_seg = 0;
					if (base_ds->nb_comp_done < base_ds->nb_comp) {
						base_ds->nb_comp_done ++;
						if (base_ds->nb_comp_done == base_ds->nb_comp) {
							dasher_flush_segment(ctx, base_ds, GF_FALSE);
						}
					} else {
						gf_assert(0);
					}
					//loop on the entire source, mark as done for subdur and check if all other streams are done
					if (!ds->done) {
						u32 j;
						ds->done = 2;
						ds->subdur_done = GF_TRUE;
						u32 nb_sub_done=0;
						for (j=0; j<count; j++) {
							GF_DashStream *a_ds = gf_list_get(ctx->current_period->streams, j);
							if (a_ds->muxed_base) a_ds = a_ds->muxed_base;
							if (a_ds->subdur_done) {
								nb_sub_done++;
							}
						}
						if (nb_sub_done==count)
							ctx->subdur_done = GF_TRUE;
					} else if (ctx->reschedule && !ctx->loop && (ctx->dmode==GF_MPD_TYPE_DYNAMIC) && !strcmp(ds->period_id, DEFAULT_PERIOD_ID) ) {
						if (gf_list_find(ctx->next_period->streams, ds)<0) {
							gf_list_add(ctx->next_period->streams, ds);
						}
						ctx->post_play_events = GF_TRUE;
						ds->nb_repeat++;
						ds->reschedule = GF_TRUE;
						gf_filter_pid_discard_block(ds->opid);
					}
				}
				//no packet, muxed rep and base DS done, flush - required if no packet is present for the segment
				//typically for subs
				else if (ds->muxed_base && base_ds->seg_done && !ds->seg_done && !ds->is_av) {
					ds->seg_done = GF_TRUE;
					ds->first_cts_in_next_seg = ds->est_first_cts_in_next_seg;
					ds->est_first_cts_in_next_seg = 0;
					if (base_ds->nb_comp_done < base_ds->nb_comp) {
						base_ds->nb_comp_done ++;
						if (base_ds->nb_comp_done == base_ds->nb_comp) {
							dasher_flush_segment(ctx, base_ds, GF_FALSE);
						}
					} else {
						gf_assert(0);
					}
				}
				break;
			}
			if (ds->seek_to_pck) {
				u32 sn = gf_filter_pck_get_seq_num(pck);
				if (sn) {
					if (sn <= ds->seek_to_pck) {
						dasher_drop_input(ctx, ds, GF_FALSE);
						continue;
					}
					ds->nb_pck = sn-1;
				} else {
					//no sn signaled, this implies we played from the beginning
					if (ds->nb_pck < ds->seek_to_pck) {
						ds->nb_pck ++;
						dasher_drop_input(ctx, ds, GF_FALSE);
						continue;
					}
				}
			}
			sap_type = gf_filter_pck_get_sap(pck);
			ds->loop_state = 0;

			cts = gf_filter_pck_get_cts(pck);
			dts = gf_filter_pck_get_dts(pck);
			if (dts==GF_FILTER_NO_TS) dts = cts;

			if (!sap_type && (ds->sync_points_type != DASHER_SYNC_PRESENT)) {
				ds->sync_points_type = DASHER_SYNC_PRESENT;
				//cf setup_period: in sbound=0 mode, if stream has sync and non-sync and uses skip samples, allow splitting
				//slightly before - typically needed for audio with sync points (usac, mpegh) where the segment duration is set
				//to the intra interval, we need to take into account the skip samples
				if (!ctx->sbound && !ds->cues
					&& (ds->pts_minus_cts<0) && (ds->next_seg_start> (u32) -ds->pts_minus_cts)
				) {
					ds->next_seg_start -= (u32) -ds->pts_minus_cts;
				}
			}

			if ((ctx->strict_sap==DASHER_SAP_INTRA_ONLY) && (sap_type>=4))
				sap_type = 0;

			pcont_cts = cts;

			//out-of-band events
			GF_Err e = dasher_handle_scte35(ctx, pck, ds);
			if (e) return e;

			Bool scte35_splice_boundary = GF_FALSE;
			u64 scte35_next_cut = 0;
			if (dasher_scte35_next_cut(ds->scte35_pending_cuts, &scte35_next_cut))
				scte35_splice_boundary = dasher_scte35_boundary_due(cts, ds->timescale, sap_type, scte35_next_cut);

			if (!ds->rep_init) {
				u32 set_start_with_sap;
				u64 dropped_ts;
				u64 period_pto = 0;
				//for video, resync on sap 1 or 2 if not full profile
				if ((ds->stream_type==GF_STREAM_VISUAL) && (ctx->profile != GF_DASH_PROFILE_FULL)) {
					if ((sap_type!=GF_FILTER_SAP_1) && (sap_type!=GF_FILTER_SAP_2))
						sap_type = 0;
				}
				if (!sap_type) {
					//remember our timing
					if (!ds->presentation_time_offset)
						ds->presentation_time_offset = cts + 1;

					GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Representation not initialized, dropping non-SAP1/2 packet CTS "LLU"/%u\n", cts, ds->timescale));

					dasher_drop_input(ctx, ds, GF_FALSE);
					//reset ast until we get SAP if first period
					if (gf_list_count(ctx->mpd->periods)==1)
						ctx->mpd->availabilityStartTime = 0;
					break;
				}
				//ast was reset, resetup once we know where this packet is in the period
				Bool ast_reset = ctx->mpd->availabilityStartTime ? GF_FALSE : GF_TRUE;

				//segment times start at the first packet we keep, the period at the first packet received
				dropped_ts = ds->presentation_time_offset;
				ds->presentation_time_offset = ((s64) cts + ds->pts_minus_cts > 0) ? (cts + ds->pts_minus_cts) : 0;

				set_start_with_sap = ctx->sseg ? base_ds->set->subsegment_starts_with_sap : base_ds->set->starts_with_sap;
				if (!ds->muxed_base) {
					u64 check_ts;
					//force sap type to 1 for non-visual streams if strict_sap is set to off
					if ((ds->stream_type!=GF_STREAM_VISUAL) && (ctx->strict_sap==DASHER_SAP_OFF) ) {
						switch (ds->codec_id) {
						//MPEG-H requires saps
						case GF_CODECID_MPHA:
						case GF_CODECID_MHAS:
							break;
						default:
							sap_type = 1;
							break;
						}
					}
					//set AS sap type
					if (!set_start_with_sap) {
						//don't set SAP type if not a base rep - could be further checked
						//if (!gf_list_count(ds->complementary_streams) )
						{
							if (ctx->sseg) {
								ds->set->subsegment_starts_with_sap = sap_type;
							} else {
								ds->set->starts_with_sap = sap_type;
							}
						}
					}
					else if (set_start_with_sap != sap_type) {
						GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Segments do not start with the same SAP types: set initialized with %u but first packet got %u - bitstream will not be compliant\n", set_start_with_sap, sap_type));
					}

					check_ts = cts;
					//in case we dropped frames
					if (dropped_ts)
						check_ts = dropped_ts - 1;

					if ((s64) check_ts + ds->pts_minus_cts > 0) {
						//min PTS detected in period, or min cts in period if set
						period_pto = gf_timestamp_rescale(check_ts + ds->pts_minus_cts, ds->timescale, ds->mpd_timescale);
						if (ctx->min_cts_period.den)
							period_pto = gf_timestamp_rescale(ctx->min_cts_period.num, ctx->min_cts_period.den, ds->mpd_timescale);

						//check against period continuity
						if (ctx->period_switch_cts.den) {
							s64 last_pts = ctx->period_switch_cts.num;
							if (ds->prev_pts_minus_cts<0) last_pts += ds->prev_pts_minus_cts;

							u64 pts_at_switch = gf_timestamp_rescale(last_pts, ctx->period_switch_cts.den, ds->mpd_timescale);
							s64 pts_diff = (s64) period_pto - (s64) pts_at_switch;
							//if time discontinuity of less than threshold, compensate
							//if disc is negative (timestamps looping or disc), we cannot recompute exact timeline
							//if too high, we cannot risk considering this is the same timeline
							if (ctx->td_limit && (pts_diff>0) && (pts_diff < ctx->td_limit * ds->mpd_timescale))
								period_pto = pts_at_switch;
						}
						dasher_set_pto(ds, period_pto);
					}
					//period continuity, skip priming in new periods
					if (ds->period_continuity_id)
						ds->pts_minus_cts = 0;
				}

				//muxed streams: left to the main one if it has not started
				if (ast_reset && ((ds == base_ds) || base_ds->rep_init))
					ctx->mpd->availabilityStartTime = dasher_get_utc(ctx) - dasher_get_period_time(base_ds, ds->presentation_time_offset, ds->timescale);

				ds->first_cts = cts;
				ds->first_dts = dts;
				ds->presentation_time_offset = dasher_get_time_origin(ds, ds->presentation_time_offset);
				dasher_update_period_shift(ds);
				if (ctx->do_index) {
					ds->rep->segment_list->first_cts_offset = (s32) ((s64) ds->first_cts - (s64) ds->first_dts);
				}
				ds->rep_init = GF_TRUE;
				has_init++;
			}

			nb_init++;

			//special case for SAP2: for the first segment, keep probing min CTS as the first frame in decode order (sap2) is not
			//the first frame in presentation order, we need to adjust the PTO
			if ((ds->startNumber == ds->seg_number)
				&& (ds->set && ds->set->starts_with_sap == GF_FILTER_SAP_2)
				&& gf_timestamp_less(cts, ds->timescale, ctx->min_cts_period.num, ctx->min_cts_period.den)
			) {
				ctx->min_cts_period.num = cts;
				ctx->min_cts_period.den = ds->timescale;
				u64 pto = gf_timestamp_rescale(ctx->min_cts_period.num, ctx->min_cts_period.den, ds->mpd_timescale);
				if ((ds->pts_minus_cts<0) && (pto>=-ds->pts_minus_cts))
					pto -= -ds->pts_minus_cts;
				dasher_set_pto(ds, pto);
				dasher_update_period_shift(ds);
			}

			if (ds->ts_offset) {
				cts += ds->ts_offset;
				dts += ds->ts_offset;
			}

			//ready to write MPD for the first time in dynamic mode with template
			if (has_init && (nb_init==count) && (ctx->dmode==GF_MPD_TYPE_DYNAMIC) && ctx->tpl && ctx->do_mpd && !ctx->dyn_rate) {
				e = dasher_send_manifest(filter, ctx, GF_TRUE);
				if (e) return e;
			}

			u64 ssai_source_cts = cts;
			cts = dasher_translate_cts(ds, cts);
			dts -= ds->first_dts;
			/* Never advance a follower past the next uncommitted video cut.
			 * Leave this packet queued on its input PID until the reference
			 * stream supplies a decodable boundary. */
			if (ctx->ssai_align && ctx->ssai_ref && (ds != ctx->ssai_ref)
				&& ds->segment_started && ctx->ssai_ref->segment_started
				&& !ctx->ssai_ref->done && !gf_filter_pid_is_eos(ctx->ssai_ref->ipid)
				&& !ds->muxed_base && (ds->stream_type == GF_STREAM_VISUAL || ds->stream_type == GF_STREAM_AUDIO)
				&& ds->ssai_cut_index >= gf_list_count(ctx->ssai_cut_times)) {
				u64 next_ref_cut = gf_timestamp_rescale(
					ctx->ssai_ref->first_cts + ctx->ssai_ref->adjusted_next_seg_start,
					ctx->ssai_ref->timescale, 90000);
				/* An SCTE splice may insert a cut earlier than the regular
				 * cadence. Hold followers at the earlier boundary even if
				 * the reference video has not yet reached its RAP. */
				{
					u64 splice_cut = 0;
					if (dasher_scte35_next_cut(ctx->ssai_ref->scte35_pending_cuts, &splice_cut)
						&& (splice_cut < next_ref_cut)) next_ref_cut = splice_cut;
				}
				if (dasher_ssai_boundary_reached(ssai_source_cts, ds->timescale, next_ref_cut))
					break;
			}
			//check time discontinuities not explicitely signaled
			if (ds->last_dts && ctx->td_detect) {
				Bool is_disc = GF_FALSE;
				Bool strict_check = ds->ts_check_reload;
				ds->ts_check_reload = GF_FALSE;
				s64 diff = gf_timestamp_rescale_signed((s64) dts - (s64) ds->last_dts, ds->timescale, 1000);
				if (diff<0) {
					//some sources could have unreliable DTS assigned from CTS, checking for neg is not enough
					if (-diff > 1000*ctx->td_detect)
						is_disc = GF_TRUE;
					//first packet after a context reload with keep_ts: last_dts is the estimated next DTS,
					//any backward DTS means the new input overlaps the previously published timeline
					else if (strict_check) {
						is_disc = GF_TRUE;
						GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] PID %s: `keep_ts` set but new input does not continue the previous timeline (DTS "LLU" vs expected "LLU") - forcing new period\n", gf_filter_pid_get_name(ds->ipid), dts, ds->last_dts));
					}
				} else if (ctx->td_detect) {
					if  (diff > 1000*ctx->td_detect) {
						//stream is AV, introduce a time discontinuity
						if ((ds->stream_type==GF_STREAM_VISUAL) || (ds->stream_type==GF_STREAM_AUDIO)) {
							is_disc = GF_TRUE;
						} else {
							u32 s_i;
							//for text and non AV streams, we need to analyze other AV streams
							//browse all scheduled streams - if no AV, ignore discontinuity otherwise trigger if all set
							u32 nb_av_in_period_switch_pending = 0;
							u32 nb_av = 0;
							for (s_i=0; s_i<count; s_i++) {
								GF_DashStream *ads = gf_list_get(ctx->current_period->streams, s_i);
								if (ads==ds) continue;
								if (ads->done) continue;
								if ((ds->stream_type==GF_STREAM_VISUAL) || (ds->stream_type==GF_STREAM_AUDIO)) {
									nb_av++;
									if (ds->request_period_switch) nb_av_in_period_switch_pending++;
								}
							}
							//disable continuity if no av only
							if (!nb_av) diff = 0;
							else {
								if (nb_av_in_period_switch_pending==nb_av) is_disc = GF_TRUE;
								//at least one av stream is in discontinuity, wait until all are done
								else break;
							}
						}
					}
				}

				if (is_disc) {
					ds->request_period_switch = 1;
					gf_filter_pck_set_mark(pck, GF_TRUE);
					//remember we have pending discontinuity
					if (!ctx->has_pending_discontinuity) {
						ctx->has_pending_discontinuity = GF_TRUE;
						GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Discontinuous timing detected (DTS "LLU" vs last DTS "LLU"), requesting period switch\n", dts, ds->last_dts));
					}
					break;
				}
			}

			if (ctx->sreg && ctx->mpd->gpac_mpd_time && gf_timestamp_greater(dts, ds->timescale, ctx->mpd->gpac_mpd_time, 1000)) {
				if (!gf_filter_pid_has_seen_eos(ds->ipid)) {
					//if we're close to EOS, do not regulate as this could trigger a infinite wait between text streams and non-text streams
					nb_reg_done++;
					break;
				}
			}

			dur = o_dur = gf_filter_pck_get_duration(pck);
			if (dur > 600 * ds->timescale) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Packet with suspicious duration %g seconds, clamping to 10 min!\n", ((Double)o_dur)/ds->timescale ));
				dur = o_dur = ds->timescale;
			}
			pcont_cts += dur;
			if (ds->period_continuity_next_cts < pcont_cts)
				ds->period_continuity_next_cts = pcont_cts;

			split_dur = 0;
			split_dur_next = 0;

			//patch to align old arch with new
			//but if audio has sync frames, check_dur of sample duration would start the next segment one audio sample early
			check_dur = 0;
			if ((ds->stream_type==GF_STREAM_AUDIO) && (ds->sync_points_type!=DASHER_SYNC_PRESENT))
				check_dur = dur;

			//perform regulation of inputs to avoid dashing one stream faster than the others
			//this is needed when inputs are not realtime and we have text streams for which we must decide
			//if we insert empty segments
			if (!base_ds->segment_started && ctx->min_segment_start_time) {
				orig_cts = cts;
				if (ds->split_dur_next)
					cts += ds->split_dur_next;

				if (gf_timestamp_greater(cts, ds->timescale, ctx->min_segment_start_time, 1000)) {
					nb_seg_waiting++;
					break;
				}
				cts = orig_cts;
			}
			nb_seg_active++;

			//adjust duration and cts
			orig_cts = cts;
			if (ds->split_dur_next) {
				cts += ds->split_dur_next;
				gf_assert(dur > ds->split_dur_next);
				dur -= ds->split_dur_next;
				split_dur_next = ds->split_dur_next;
				ds->split_dur_next = 0;
				is_packet_split = GF_TRUE;
			}

			if (ds->splitable && !ds->split_dur_next && !ds->cues && !ds->inband_cues
				&& !(ctx->ssai_align && ctx->ssai_ref && (ds != ctx->ssai_ref))) {
				Bool do_split = GF_FALSE;
				//adding this sample would exceed the segment duration
				if (gf_sys_old_arch_compat()) {
					if (gf_timestamp_greater_or_equal(cts + dur, ds->timescale, base_ds->adjusted_next_seg_start, base_ds->timescale))
						do_split = GF_TRUE;
				} else {
					if ( gf_timestamp_greater(cts + dur, ds->timescale, base_ds->adjusted_next_seg_start, base_ds->timescale))
						do_split = GF_TRUE;
				}
				if (do_split) {
					//this sample starts in the current segment - split it
					if (gf_timestamp_less(cts, ds->timescale, base_ds->adjusted_next_seg_start, base_ds->timescale) ) {
						split_dur = (u32) (gf_timestamp_rescale(base_ds->adjusted_next_seg_start, base_ds->timescale, ds->timescale) - ds->last_cts);

						if (gf_sys_old_arch_compat() && (split_dur==dur))
							split_dur=0;

						if (split_dur>=dur)
							split_dur=0;
					}
				}
			}

			//mux rep, wait for a CTS more than our base if base not yet over
			if ((base_ds != ds) && !base_ds->seg_done && gf_timestamp_greater(cts, ds->timescale, base_ds->last_cts, base_ds->timescale) )
				break;

			if (ds->seek_to_pck) {
				ds->seek_to_pck = 0;
			}
			//base rep has been forced to another period, we switch asap
			else if (base_ds->forced_period_switch) {
				ds->seg_done = GF_TRUE;
				dasher_inject_eods(ctx, ds, GF_FALSE);
				force_flush_manifest = GF_TRUE;
				dasher_stream_period_changed(filter, ctx, ds, GF_FALSE);
				i--;
				count--;
				break;
			}
			//period switch in progress, do not dash more than requested
			else if (ctx->force_period_switch && ctx->period_switch_cts.den) {
				//period_switch_cts is in original cts (pcont_cts)
				if (gf_timestamp_greater_or_equal(pcont_cts, ds->timescale, ctx->period_switch_cts.num, ctx->period_switch_cts.den)) {
					dasher_stream_period_changed(filter, ctx, ds, GF_TRUE);
					i--;
					count--;
					break;
				}
			}
			//flush for entire input, segment is done upon eos
			else if (ctx->sflush==SFLUSH_SINGLE) {
			}
            /* A follower closes only at an actual reference-video cut. */
            else if (ctx->ssai_align && ctx->ssai_ref && (ds != ctx->ssai_ref)
                && !ds->muxed_base && !ctx->sigfrag && !ds->inband_cues && !ds->cues
                && ds->segment_started && (ds->stream_type == GF_STREAM_VISUAL || ds->stream_type == GF_STREAM_AUDIO)) {
                u64 *cut = gf_list_get(ctx->ssai_cut_times, ds->ssai_cut_index);
                if (cut && dasher_ssai_boundary_reached(ssai_source_cts, ds->timescale, *cut)) {
                    u64 cut_here = gf_timestamp_rescale(ssai_source_cts, ds->timescale, 90000);
                    u64 delta90 = cut_here >= *cut ? cut_here - *cut : *cut - cut_here;
                    u64 tolerance90 = (ds->stream_type == GF_STREAM_AUDIO) ? 3600 : 4500;
                    if ((ds->stream_type == GF_STREAM_VISUAL && !sap_type) || delta90 > tolerance90) {
                        GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] SSAI boundary could not align PID %s: cut "LLU" cts "LLU" /90k, SAP %u\n", gf_filter_pid_get_name(ds->ipid), *cut, cut_here, sap_type));
                        ctx->in_error = GF_TRUE;
                        return GF_NON_COMPLIANT_BITSTREAM;
                    }
                    seg_over = GF_TRUE;
                    ds->adjusted_next_seg_start = cts;
                    ds->ssai_cut_index++;
                    dasher_ssai_trim(ctx);
                }
            }
			/* SCTE-35 adds a boundary without replacing normal duration-based
			 * segmentation. The cue timestamp may fall slightly before an IDR,
			 * so cut at the first SAP at or after the requested splice time. */
			else if (scte35_splice_boundary && !ctx->sigfrag && !ds->inband_cues && !ds->cues) {
				if (dasher_scte35_consume_due(ds->scte35_pending_cuts, ssai_source_cts, ds->timescale, sap_type)) {
					u64 cut90k = gf_timestamp_rescale(ssai_source_cts, ds->timescale, 90000);
					if (cut90k > ds->scte35_completed_cut) ds->scte35_completed_cut = cut90k;
					dasher_scte35_prune_seen(ds->scte35_seen_events, ds->scte35_completed_cut);
				}

				if (ds->segment_started) {
					seg_over = GF_TRUE;
					if (ds == base_ds) {
						/* Re-anchor the regular cadence at the splice boundary. The
						 * regular segment-duration update will advance from here. */
						base_ds->next_seg_start = cts;
						base_ds->adjusted_next_seg_start = cts;
					}
				}
			}
			//source-driven fragmentation check for segment start
			else if (ctx->sigfrag) {
				const GF_PropertyValue *p = gf_filter_pck_get_property(pck, GF_PROP_PCK_FRAG_START);
				if (p && (p->value.uint>=1) && base_ds->segment_started) {
					seg_over = GF_TRUE;
					if (ds == base_ds) {
						base_ds->adjusted_next_seg_start = cts;
					}
				}
			}
			//inband-cue based segmentation
			else if (ds->inband_cues) {
				const GF_PropertyValue *p = gf_filter_pck_get_property(pck, GF_PROP_PCK_CUE_START);
				if (p && p->value.boolean) {
					u32 size;
					gf_filter_pck_get_data(pck, &size);
					if (ds->segment_started) {
						seg_over = GF_TRUE;
						if (ds == base_ds) {
							base_ds->adjusted_next_seg_start = cts;
						}
					}
					//packet with no size, used by GHI demuxer:
					//- if seek flag is set, this is a dummy packet sent to generate segment timeline / child HLS
					//- if seek flag is not set, this is an empty segment for sparse streams
					else if (!size) {
						if (!gf_filter_pck_get_seek_flag(pck) ) {
							ds->first_cts_in_seg = gf_filter_pck_get_cts(pck);
							dasher_send_empty_segment(ctx, ds);
							dasher_drop_input(ctx, ds, GF_TRUE);
							continue;
						}
					}
					p = gf_filter_pck_get_property(pck, GF_PROP_PCK_SPLIT_START);
					if (p && (dur > p->value.uint)) {
						cts += p->value.uint;
						dur -= p->value.uint;
						split_dur_next = p->value.uint;
						ds->split_dur_next = 0;
						is_packet_split = GF_TRUE;
					}
				}
				p = gf_filter_pck_get_property(pck, GF_PROP_PCK_SPLIT_END);
				if (p && (dur > p->value.uint)) {
					dur -= p->value.uint;
				}
			}
			//cue-list based segmentation
			else if (ds->cues) {
				u32 cidx;
				GF_DASHCueInfo *cue=NULL;
				Bool is_cue_split = GF_FALSE;
				s32 has_mismatch = -1;

				for (cidx=0;cidx<ds->nb_cues; cidx++) {
					cue = &ds->cues[cidx];
					if (cue->sample_num) {
						if (cue->sample_num == ds->nb_pck + 1) {
							is_cue_split = GF_TRUE;
							break;
						} else if (cue->sample_num < ds->nb_pck) {
							has_mismatch = cidx;
						} else {
							break;
						}
					}
					else if (cue->dts) {
						u64 ts = (cue->dts - ds->cues_ts_offset) * ds->timescale;
						u64 ts2 = dts * ds->cues_timescale;
						if (ts == ts2) {
							is_cue_split = GF_TRUE;
							break;
						} else if (ts < ts2) {
							has_mismatch = cidx;
						} else {
							break;
						}
					}
					else if (cue->cts) {
						s64 ts = (cue->cts - ds->cues_ts_offset) * ds->timescale;
						s64 ts2 = (cts + ds->first_cts) * ds->cues_timescale;

						//cues are given in track timeline (presentation time), subtract the media time to pres time offset
						if (ds->cues_use_edits) {
							ts2 += (s64) (ds->pts_minus_cts) * ds->cues_timescale;
						}
						if (ts == ts2) {
							is_cue_split = GF_TRUE;
							break;
						} else if (ts < ts2) {
							has_mismatch = cidx;
						} else {
							break;
						}
					}
				}
				//start of first segment
				if (is_cue_split && !ds->segment_started) {
					memmove(ds->cues, &ds->cues[cidx+1], (ds->nb_cues-cidx-1) * sizeof(GF_DASHCueInfo));
					ds->nb_cues -= cidx+1;
					is_cue_split = 0;
				}

				if (is_cue_split) {
					Bool switch_frame = gf_filter_pck_get_switch_frame(pck);
					if (!sap_type && !switch_frame) {
						GF_LOG(ctx->strict_cues ?  GF_LOG_ERROR : GF_LOG_WARNING, GF_LOG_DASH, ("[DASH] cue found (sn %d - dts "LLD" - cts "LLD") for PID %s but packet %d is not a RAP nor a switch frame!\n", cue->sample_num, cue->dts, cue->cts, gf_filter_pid_get_name(ds->ipid), ds->nb_pck));
						if (ctx->strict_cues) {
							gf_filter_pid_drop_packet(ds->ipid);
							gf_filter_pid_set_discard(ds->ipid, GF_TRUE);
							return GF_BAD_PARAM;
						}
					}
					memmove(ds->cues, &ds->cues[cidx+1], (ds->nb_cues-cidx-1) * sizeof(GF_DASHCueInfo));
					ds->nb_cues -= cidx+1;

					if (sap_type==3)
						ds->nb_sap_3 ++;
					else if (sap_type>3)
						ds->nb_sap_4 ++;

					/*check requested profiles can be generated, or adjust them*/
					if (
						(ds->nb_sap_4 || (ds->nb_sap_3 > 1))
						&& (ctx->profile != GF_DASH_PROFILE_FULL)
						/*TODO: store at DS level whether the usage of sap4 is ok or not (eg roll info for AAC is OK, not for xHEAAC-v2)
						for now we only complain for video*/
						&& ((ds->stream_type==GF_STREAM_VISUAL) || (ctx->strict_sap==DASHER_SAP_ON) )
					) {
						GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] WARNING! Max SAP type %d detected - switching to FULL profile\n", ds->nb_sap_4 ? 4 : 3));
						ctx->profile = GF_DASH_PROFILE_FULL;
						if (ctx->sseg)
							ds->set->subsegment_starts_with_sap = sap_type;
						else
							ds->set->starts_with_sap = sap_type;
					}

					seg_over = GF_TRUE;
					if (ds == base_ds) {
						base_ds->adjusted_next_seg_start = cts;
					}
				}

				if (has_mismatch>=0) {
					cue = &ds->cues[has_mismatch];
					GF_LOG(ctx->strict_cues ?  GF_LOG_ERROR : GF_LOG_WARNING, GF_LOG_DASH, ("[DASH] found cue (sn %d - dts "LLD" - cts "LLD") in stream %s before current packet (sn %d - dts "LLD" - cts "LLD") , buggy source cues ?\n", cue->sample_num, cue->dts, cue->cts, gf_filter_pid_get_name(ds->ipid), ds->nb_pck+1, dts + ds->first_cts, cts + ds->first_cts));
					if (ctx->strict_cues) {
						gf_filter_pid_drop_packet(ds->ipid);
						gf_filter_pid_set_discard(ds->ipid, GF_TRUE);
						return GF_BAD_PARAM;
					}
				}
			}
			//forcing max time
			else if (
				(base_ds->force_rep_end && gf_timestamp_greater_or_equal(cts, ds->timescale, base_ds->force_rep_end, base_ds->timescale) )
				|| (base_ds->clamped_dur.num && (cts + o_dur > ds->ts_offset + base_ds->clamped_dur.num * ds->timescale / base_ds->clamped_dur.den))
				//for non-audio stream, also check by duration (mostly for sap2 visual streams with broken timing)
				|| ((base_ds->clamped_dur.num && ds->stream_type!=GF_STREAM_AUDIO) && (dts - ds->ts_offset >= base_ds->clamped_dur.num * ds->timescale / base_ds->clamped_dur.den))
			) {
				if (!base_ds->period->period->duration && base_ds->force_rep_end) {
					GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Inputs duration do not match, %s truncated to %g duration\n", ds->src_url, ((Double)base_ds->force_rep_end)/base_ds->timescale ));
				}
				dasher_drop_input(ctx, ds, GF_TRUE);
				ds->clamp_done = GF_TRUE;
				continue;
			}
			//we have a SAP and we work in closest mode: check the next SAP in the queue, and decide if we
			//split the segment at this SAP or wait for the next one
			else if (ds->segment_started && ds->sbound && sap_type) {
				u32 idx, nb_queued, nb_pck = gf_list_count(ds->packet_queue);
				nb_queued = nb_pck;
				if (is_queue_flush) nb_queued += 1;

				for (idx=1; idx<nb_queued; idx++) {
					GF_FilterPacket *next;
					if (idx==nb_pck) {
						next = gf_list_last(ds->packet_queue);
					} else {
						next = gf_list_get(ds->packet_queue, idx);
						u32 sap_next = gf_filter_pck_get_sap(next);
						if (!sap_next) continue;
					}
					u32 next_dur = gf_filter_pck_get_duration(next);
					//compute cts next
					u64 cts_next = gf_filter_pck_get_cts(next);
					if (ds->ts_offset) {
						cts_next += ds->ts_offset;
					}
					cts_next = dasher_translate_cts(ds, cts_next);

					if ((idx==nb_pck) && ctx->last_seg_merge) {
						u64 next_seg_dur = (cts_next + next_dur - cts);
						if (next_seg_dur * ds->dash_dur.den < (u64) ds->dash_dur.num * ds->timescale / 2)
							continue;
					}

					//same rule as above
					if (gf_timestamp_greater_or_equal(cts_next + next_dur, ds->timescale, base_ds->adjusted_next_seg_start, base_ds->timescale)) {
						Bool force_seg_flush = GF_FALSE;
						s64 diff_next = gf_timestamp_rescale(cts_next, ds->timescale, base_ds->timescale);
						diff_next -= base_ds->adjusted_next_seg_start;
						//bounds at closest: if this SAP is closer to the target next segment start than the next SAP, split at this packet
						if (ds->sbound==DASHER_BOUNDS_CLOSEST) {
							s64 diff = gf_timestamp_rescale(cts, ds->timescale, base_ds->timescale);
							diff -= base_ds->adjusted_next_seg_start;
							//this one may be negative, but we always want diff_next positive (next SAP in next segment)
							if (diff<0)
								diff = -diff;
							//old arch was only using closest for tracks with sync points
							if (gf_sys_old_arch_compat() && (base_ds->sync_points_type==DASHER_SYNC_NONE) ) {
								if (diff_next > 0) {
									force_seg_flush = GF_TRUE;
								}
							}
							else if (diff<diff_next) {
								force_seg_flush = GF_TRUE;
							}
						}
						//bounds always in: if the next SAP is strictly greater than the target next segment start, split at this packet
						else {
							if (diff_next > 0) {
								force_seg_flush = GF_TRUE;
							}
						}
						if (force_seg_flush) {
							seg_over = GF_TRUE;
							if (ds == base_ds) {
								base_ds->adjusted_next_seg_start = cts;
							}
							break;
						}
					}
				}
			}
			//we exceed segment duration - if segment was started, check if we need to stop segment
			//if segment was not started we insert the packet anyway
			else if (!ds->sbound && ds->segment_started
				&& gf_timestamp_greater_or_equal(cts + check_dur, ds->timescale, base_ds->adjusted_next_seg_start, base_ds->timescale)
			) {

				//we have a base (muxed rep) and it is not yet done, and we exceed estimated next seg start on base
				//wait for the base to be done as the next seg estimate may change if next segment duration is quite
				//different from requested duration - cf #2488
				if ((ds != base_ds) && !base_ds->seg_done) {
					break;
				}

				//no sap, segment is over
				if (! ctx->sap) {
					seg_over = GF_TRUE;
				}
				else if (ds->skip_sap && gf_timestamp_equal(cts + check_dur, ds->timescale, base_ds->adjusted_next_seg_start, base_ds->timescale)
				) {

				}
				// sap, segment is over
				else if (sap_type) {

					if (sap_type==3)
						ds->nb_sap_3 ++;
					else if (sap_type>3)
						ds->nb_sap_4 ++;

					/*check requested profiles can be generated, or adjust them*/
					if ((ctx->profile != GF_DASH_PROFILE_FULL)
						&& (ds->nb_sap_4 || (ds->nb_sap_3 > 1))
						/*TODO: store at DS level whether the usage of sap4 is ok or not (eg roll info for AAC is OK, not for xHEAAC-v2)
						for now we only complain for video*/
						&& ((ds->stream_type==GF_STREAM_VISUAL) || (ctx->strict_sap==DASHER_SAP_ON) )
					) {
						if ((sap_type == GF_FILTER_SAP_3)
							&& (ds->codec_id==GF_CODECID_VVC)
							&& (ds->inband_params==2)
						) {
							if (ds->set->starts_with_sap<3) {
								GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Using VVC with SAP type 3 and inband PPS, profile not yet defined\n", ds->nb_sap_4 ? 4 : 3));
							}
						} else {
							GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] WARNING! Max SAP type %d detected - switching to FULL profile\n", ds->nb_sap_4 ? 4 : 3));
							ctx->profile = GF_DASH_PROFILE_FULL;
						}
						if (ctx->sseg)
							ds->set->subsegment_starts_with_sap = sap_type;
						else
							ds->set->starts_with_sap = sap_type;
					}

					//if sap2, silently move startWithSAP to 2 if previously 0, 1 or 2
					if (sap_type == GF_FILTER_SAP_2) {
						if (ctx->sseg)
							ds->set->subsegment_starts_with_sap = MAX(ds->set->subsegment_starts_with_sap, sap_type);
						else
							ds->set->starts_with_sap = MAX(ds->set->starts_with_sap, sap_type);
					}

					seg_over = GF_TRUE;
					if (ds == base_ds) {
						base_ds->adjusted_next_seg_start = cts;
					}
				}
			}


			if (ds->muxed_base && ds->muxed_base->done) {
				seg_over = GF_FALSE;
			}
			//if flushing now will result in a one sample fragment afterwards
			//because this is the before-last sample, don't flush unless:
			//- we have an asto set (low latency)
			//- this is not an audio stream or all samples are SAPs
			//- we use cues
			//- we use strict_sap=intra mode
			else if (seg_over && ds->nb_samples_in_source && !ctx->loop
				&& (ds->nb_pck+1 == ds->nb_samples_in_source)
				&& !ds->inband_cues && !ds->cues
				&& !ctx->asto
				&& ! ((ds->sync_points_type==DASHER_SYNC_NONE) && (ds->stream_type!=GF_STREAM_AUDIO))
				&& (ctx->strict_sap!=DASHER_SAP_INTRA_ONLY)
			) {
				seg_over = GF_FALSE;
			}
			//if dur=0 (some text streams), don't flush segment
			if (seg_over && dur) {
				if (ctx->ssai_align && (ds == ctx->ssai_ref) && ds->segment_started) {
					u64 *cut = gf_malloc(sizeof(u64));
					if (!cut) return GF_OUT_OF_MEM;
					*cut = gf_timestamp_rescale(ssai_source_cts, ds->timescale, 90000);
					if (gf_list_add(ctx->ssai_cut_times, cut) != GF_OK) { gf_free(cut); return GF_OUT_OF_MEM; }
				}

				gf_assert(!ds->seg_done);

				if (ds->request_period_switch && !gf_list_count(ds->packet_queue)) {
					e = dasher_stream_period_changed(filter, ctx, ds, (ds->request_period_switch==2) ? GF_TRUE : GF_FALSE);
					if (e < 0) {
						GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Period switch request failed.\n"));
						break;
					}
					gf_assert(gf_list_find(ctx->current_period->streams, ds)<0);
					count = gf_list_count(ctx->current_period->streams);
					i--;
					break;
				}

				ds->seg_done = GF_TRUE;
				if (split_dur_next && ctx->do_index) {
					GF_MPD_SegmentURL *s = gf_list_last(ds->rep->segment_list->segment_URLs);
					s->split_last_dur = dur;
					gf_assert(gf_filter_pck_get_duration(pck) > dur);
					ds->rep->segment_list->use_split_dur = GF_TRUE;
				}

				dasher_inject_eods(ctx, ds, GF_FALSE);

				ds->first_cts_in_next_seg = cts;
				if (base_ds->nb_comp_done < base_ds->nb_comp) {
					base_ds->nb_comp_done ++;
				} else {
					gf_assert(0);
				}

				if (split_dur_next)
					ds->split_dur_next = (u32) split_dur_next;

				if (base_ds->nb_comp_done == base_ds->nb_comp) {
					dasher_flush_segment(ctx, base_ds, GF_FALSE);
					//do not flush manifest in DASH+ssr until we get at least one fragment
					if (!base_ds->set->ssr_mode)
						force_flush_manifest = GF_TRUE;
				}
				break;
			}

			if (cts==GF_FILTER_NO_TS) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] WARNING! Source packet has no timestamp !\n"));

				cts = ds->last_cts;
				dts = ds->last_dts;
			} else {
				u64 ncts = cts + (split_dur ? split_dur : dur);
				if (ncts>ds->est_first_cts_in_next_seg)
					ds->est_first_cts_in_next_seg = ncts;

				dasher_update_end_pts(base_ds, ncts + ds->presentation_time_offset, ds->timescale);

				ncts = gf_timestamp_rescale(ncts, ds->timescale, 1000);
				if (ncts > base_ds->current_max_period_dur)
					base_ds->current_max_period_dur = ncts;

				ds->last_cts = cts + (split_dur ? split_dur : dur);
				ds->last_dts = dts;
				ds->est_next_dts = dts + o_dur;
			}

			if (!is_packet_split)
				ds->nb_pck ++;

			if (!ds->min_cts_in_seg_plus_one)
				ds->min_cts_in_seg_plus_one = cts+1;
			else if (ds->min_cts_in_seg_plus_one - 1 > cts)
				ds->min_cts_in_seg_plus_one = cts+1;


			//check indexing mode before sigfrag which could be used together with ghi
			if (ctx->do_index && (ctx->sigfo || ctx->sigfrag)) {
				//frag range may be set for TS and other sources
				const GF_PropertyValue *p = gf_filter_pck_get_property(pck, GF_PROP_PCK_FRAG_RANGE);
				if (p) {
					ds->frag_start_offset = p->value.lfrac.num;
					//frag start only for fmp4
					p = gf_filter_pck_get_property(pck, GF_PROP_PCK_FRAG_START);
					if (p && p->value.boolean) {
						p = gf_filter_pck_get_property(pck, GF_PROP_PCK_FRAG_TFDT);
						if (p)
							ds->frag_first_ftdt = p->value.longuint;
					}
				}
			}

			if (ctx->sigfrag) {
				if (!ds->segment_started) {
					ds->first_cts_in_seg = cts;
					dasher_mark_segment_start(ctx, ds, NULL, pck);
					ds->segment_started = GF_TRUE;
				}

				ds->cumulated_dur += dur;

				//drop packet if not splitting
				if (!ds->split_dur_next)
					gf_filter_pid_drop_packet(ds->ipid);

				if (ctx->in_error) {
					gf_filter_pid_set_discard(ds->ipid, GF_TRUE);
					gf_filter_pid_set_eos(ctx->opid);
					return GF_BAD_PARAM;
				}
				continue;
			}

			//create new ref to input
			dst = NULL;
			if (!ctx->do_index && !ctx->index_media_duration) {
				dst = gf_filter_pck_new_ref(ds->opid, 0, 0, pck);
				if (!dst) {
					if (ds && ds->rep) {
						if (ds->set)
							gf_list_del_item(ds->set->representations, ds->rep);
						gf_mpd_representation_free(ds->rep);
						ds->rep = NULL;
					}
					return GF_OUT_OF_MEM;
				}

				//merge all props
				gf_filter_pck_merge_properties(pck, dst);
				//we have ts offset, use computed cts and dts
				if (ds->ts_offset) {
					gf_filter_pck_set_cts(dst, gf_filter_pck_get_cts(pck) + ds->ts_offset);
					gf_filter_pck_set_dts(dst, gf_filter_pck_get_dts(pck) + ds->ts_offset);
				}

				if (gf_sys_old_arch_compat() && ds->clamped_dur.num && ctx->loop
					&& (cts + 2*o_dur >= ds->ts_offset + base_ds->clamped_dur.num * ds->timescale / base_ds->clamped_dur.den)
				) {
					u32 _dur = dur;
					/* simple round with (int)+.5 to avoid trucating .99999 to 0 */
					dur = (u32) (ds->clamped_dur.num * ds->timescale / ds->clamped_dur.den - (dts - ds->ts_offset) + 0.5);
					//it may happen that the sample duration is 0 if the clamp duration is right after the sample DTS and timescale is not big enough to express it - force to 1
					if (dur==0)
						dur=1;

					gf_filter_pck_set_duration(dst, dur);
					ds->est_next_dts += (s32) dur - (s32) _dur;
				}
			}

			if (!ds->segment_started) {
				ds->first_cts_in_seg = cts;
				if (split_dur_next && (ctx->from_index==IDXMODE_SEG)) {
					ds->first_cts_in_seg -= split_dur_next;
				}
				dasher_mark_segment_start(ctx, ds, dst, pck);
				ds->segment_started = GF_TRUE;
				if (split_dur_next && ctx->do_index) {
					GF_MPD_SegmentURL *s = gf_list_last(ds->rep->segment_list->segment_URLs);
					s->split_first_dur = (u32) split_dur_next;
					gf_assert(gf_filter_pck_get_duration(pck) > split_dur_next);
					ds->rep->segment_list->use_split_dur = GF_TRUE;
				}
				//low latency live edge has been added, flush MPD
				if (ds->stl && ctx->asto)
					force_flush_manifest = GF_TRUE;
			}
			//prev packet was split
			if (is_packet_split) {
				u64 diff=0;
				u8 dep_flags = gf_filter_pck_get_dependency_flags(pck);
				u64 ts = gf_filter_pck_get_cts(pck);

				if (ts != GF_FILTER_NO_TS) {
					//add ts_offset as cts already has ts_offset included (when using state)
					ts += ds->ts_offset;
					cts += ds->first_cts;
					gf_assert(cts >= ts);
					diff = cts - ts;
				} else {
					cts = ds->last_cts;
				}
				if (dst) {
					GF_Fraction pck_orig_dur;
					pck_orig_dur.num = (s32) split_dur_next;
					pck_orig_dur.den = split_dur ? gf_filter_pck_get_duration(pck) : 0;
					gf_filter_pck_set_property(dst, GF_PROP_PCK_ORIG_DUR, &PROP_FRAC(pck_orig_dur));

					gf_filter_pck_set_cts(dst, cts);

					ts = gf_filter_pck_get_dts(pck);
					if (ts != GF_FILTER_NO_TS)
						gf_filter_pck_set_dts(dst, ts + diff + ds->ts_offset);

					//add sample is redundant flag
					dep_flags |= 0x1;
					gf_filter_pck_set_dependency_flags(dst, dep_flags);
					//this one might be incorrect of this split packet is also split, but we update the duration right below
					gf_filter_pck_set_duration(dst, dur);
				}

				//undo cts shift, we use it just below to compute cumulated dur using orig_cts (stored before shift)
				if (diff)
					cts -= ds->first_cts;
			}

			//if split, adjust duration - this may happen on a split packet, if it covered 3 or more segments
			if (split_dur) {
				GF_Fraction pck_orig_dur;
				u32 cumulated_split_dur = split_dur;
				if (dst) {
					gf_filter_pck_set_duration(dst, split_dur);

					//original dur
					pck_orig_dur.num = ds->split_dur_next;
					pck_orig_dur.den = dur;
					gf_filter_pck_set_property(dst, GF_PROP_PCK_ORIG_DUR, &PROP_FRAC(pck_orig_dur));
				}

				//adjust dur
				cumulated_split_dur += (u32) (cts - orig_cts);
				gf_assert( dur > split_dur);
				gf_assert( cumulated_split_dur <= gf_filter_pck_get_duration(pck) );
				ds->split_dur_next = cumulated_split_dur;
				dur = split_dur;
			}

			//remove NTP
			if (dst && (ctx->ntp == DASHER_NTP_REM))
				gf_filter_pck_set_property(dst, GF_PROP_PCK_SENDER_NTP, NULL);

			//change packet times
			if (ds->force_timescale && dst) {
				u64 ats;
				ats = gf_filter_pck_get_dts(dst);
				if (ats!=GF_FILTER_NO_TS) {
					ats = gf_timestamp_rescale(ats, ds->timescale, ds->force_timescale);
					gf_filter_pck_set_dts(dst, ats);
				}
				ats = gf_filter_pck_get_cts(dst);
				if (ats!=GF_FILTER_NO_TS) {
					ats = gf_timestamp_rescale(ats, ds->timescale, ds->force_timescale);
					gf_filter_pck_set_cts(dst, ats);
				}
				ats = (u64) gf_filter_pck_get_duration(dst);
				if (ats) {
					ats = gf_timestamp_rescale(ats, ds->timescale, ds->force_timescale);
					gf_filter_pck_set_duration(dst, (u32) ats);
				}
			}

			ds->cumulated_dur += dur;

			if (ds->current_seg_state && gf_filter_pck_get_crypt_flags(pck))
				ds->current_seg_state->encrypted = GF_TRUE;
			//TODO check drift between MPD start time and min CTS in segment (not just first CTS in segment)

			if (ctx->gxns && dst && !ds->rep->first_tfdt_plus_one && !ds->muxed_base) {
				ds->rep->first_tfdt_plus_one = 1 + gf_filter_pck_get_dts(dst);
				ds->rep->first_tfdt_timescale = ds->timescale;
			}

			//send packet
			if (dst) {
				gf_filter_pck_send(dst);
				ctx->period_pck_sent = GF_TRUE;
			}

			if (ctx->update_report>=0)
				ctx->update_report++;

			if (ds->dyn_bitrate) {
				u32 dsize;
				u64 rdts = gf_filter_pck_get_dts(pck);
				gf_filter_pck_get_data(pck, &dsize);
				if (!ds->rate_first_dts_plus_one)
					ds->rate_first_dts_plus_one = 1 + rdts;
				ds->rate_last_dts = rdts;
				ds->rate_media_size += dsize;
			}

			//drop packet if not splitting
			if (!ds->split_dur_next)
				dasher_drop_input(ctx, ds, GF_FALSE);

		}
	}

	if (nb_seg_waiting && !nb_seg_active) {
		ctx->last_min_segment_start_time = ctx->min_segment_start_time;
		ctx->min_segment_start_time = 0;
		return GF_OK;
	}

	nb_init = 0;
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
		//if (ds->muxed_base) ds = ds->muxed_base;
		if (ds->done || ds->subdur_done) nb_init++;
		else if (ds->seg_done && ctx->force_period_switch) nb_init++;
		else if (ds->seg_done && ds->muxed_base && ds->muxed_base->done) {
			nb_init++;
			if (!ds->done && ds->opid) gf_filter_pid_set_eos(ds->opid);
			ds->done = 1;
		}
	}

	if (nb_reg_done && (nb_reg_done == count)) {
		ctx->mpd->gpac_mpd_time = 0;
	}

	dasher_format_report(filter, ctx);

	if (force_flush_manifest) {
		Bool update_period = GF_FALSE;
		Bool update_manifest = GF_FALSE;
		if (ctx->purge_segments) update_period = GF_TRUE;
		if (ctx->mpd) {
			if (ctx->dmode>=GF_DASH_DYNAMIC) {
				//publish time not set, we never send the manifest, do it
				//segment timeline used, always update manifest
				if (!ctx->mpd->publishTime || ctx->stl) {
					update_manifest = GF_TRUE;
				}
				//whenever we have a new seg in HLS, push new manifest
				else if (ctx->do_m3u8) {
					update_manifest = GF_TRUE;
				}
				//we have a minimum update period
				else if (ctx->mpd->minimum_update_period) {
					u64 diff = dasher_get_utc(ctx) - ctx->mpd->publishTime;
					if (diff >= ctx->mpd->minimum_update_period)
						update_manifest = GF_TRUE;
				}
			}
			if (update_period)
				dasher_update_period_duration(ctx, GF_FALSE);

			if (update_manifest)
				dasher_send_manifest(filter, ctx, GF_FALSE);
		}
	} else if (ctx->force_hls_ll_manifest) {
		ctx->force_hls_ll_manifest = GF_FALSE;
		dasher_send_manifest(filter, ctx, GF_FALSE);
	}

	//still some running streams in period - do not ask for reschedule, wait for input packets to be available
	if (count && (nb_init<count)) {
		return GF_OK;
	}

	//in subdur mode once we are done, flush output pids and discard all input packets
	//this is done at the end to be able to resume dashing when loop is requested
	if (ctx->subdur) {
		for (i=0; i<count; i++) {
			GF_FilterPacket *eods_pck;
			GF_DashStream *ds = gf_list_get(ctx->current_period->streams, i);
			if (ds->done) continue;
			eods_pck = gf_filter_pck_new_alloc(ds->opid, 0, NULL);
			if (!eods_pck) return GF_OUT_OF_MEM;
			ds->done = 2;
			ds->subdur_done = GF_TRUE;
			gf_filter_pck_set_property(eods_pck, GF_PROP_PCK_EODS, &PROP_BOOL(GF_TRUE) );
			gf_filter_pck_send(eods_pck);

			dasher_drop_input(ctx, ds, GF_TRUE);
		}
	}

	//we need to wait for full flush of packets before switching periods in order to get the
	//proper segment size for segment_list+byte_range mode
	if (ctx->nb_seg_url_pending) {
		u64 diff;
		if (!ctx->last_evt_check_time) {
			ctx->last_evt_check_time = gf_sys_clock_high_res();
			gf_filter_prevent_blocking(filter, GF_TRUE);
		}

		diff = gf_sys_clock_high_res() - ctx->last_evt_check_time;
		if (diff < 10000000) {
			gf_filter_ask_rt_reschedule(filter, 1000);
			return GF_OK;
		}
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] timeout %d segment info still pending but no event from muxer after "LLU" us, aborting\n", ctx->nb_seg_url_pending, diff));
		ctx->nb_seg_url_pending = 0;
		return GF_SERVICE_ERROR;
	}
	if (ctx->sseg && !ctx->on_demand_done && !ctx->sigfrag && !ctx->do_index && !ctx->index_media_duration) {
		return GF_OK;
	}
	gf_filter_prevent_blocking(filter, GF_FALSE);
	ctx->force_period_switch = GF_FALSE;
	//done with this period, do period switch - this will update the MPD if needed
	e = dasher_switch_period(filter, ctx);
	//no more periods
	if (e==GF_EOS) {
		if (!ctx->is_eos) {
			if (ctx->move_to_static) {
				ctx->dmode = GF_MPD_TYPE_DYNAMIC_LAST;
				if (ctx->mpd) {
					ctx->mpd->type = ctx->dmode;
					GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] EOS, flushing manifest as static\n"));
					dasher_send_manifest(filter, ctx, GF_FALSE);
				}
				ctx->move_to_static = GF_FALSE;
			}
			ctx->is_eos = GF_TRUE;
			gf_filter_pid_set_eos(ctx->opid);

			//Warn if no packets emitted but only on regular modes:
			//no GHI generation
			//no manifest-only generation
			//no init-seg or manifest generation from GHI
			if (!ctx->period_pck_sent && !ctx->do_index && !ctx->sigfrag
				&& (!ctx->from_index || (ctx->from_index==IDXMODE_SEG))
			) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Error: EOS found but no data sent\n"));
			}
		}
	}
	return e;
}


static void dasher_resume_subdur(GF_Filter *filter, GF_DasherCtx *ctx)
{
	GF_FilterEvent evt;
	u32 i, count;
	Bool is_last = (ctx->dmode == GF_MPD_TYPE_DYNAMIC_LAST) ? GF_TRUE : GF_FALSE;
	if (!ctx->state) return;

	count = gf_list_count(ctx->pids);
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->pids, i);
		ds->rep = NULL;
		if ((ds->done==1) && !ctx->subdur && ctx->loop) {}
		else if (ds->reschedule) {
			//we possibly dispatched end of stream on all outputs, we need to force unblocking to get called again
			gf_filter_pid_discard_block(ds->opid);
			continue;
		}
		else if (ds->done != 2) continue;

		if (is_last) continue;

		gf_filter_pid_set_discard(ds->ipid, GF_FALSE);

		//send stop and play
		GF_FEVT_INIT(evt, GF_FEVT_STOP, ds->ipid);
		gf_filter_pid_send_event(ds->ipid, &evt);

		dasher_send_transport_hints(ctx, ds);
		GF_FEVT_INIT(evt, GF_FEVT_PLAY, ds->ipid);
		evt.play.speed = 1.0;
		if (!ctx->subdur || !ctx->loop) {
			ds->seek_to_pck = 0;
		} else {
			//request start after the last packet we processed
			evt.play.from_pck = (u32) ds->seek_to_pck+1;
		}
		gf_filter_pid_send_event(ds->ipid, &evt);

		//full stream looping
		if (ds->subdur_done && !ctx->subdur) {
			ds->loop_state = 0;
			//mark as subdur done to force a context reload through period switch
			ds->done = 2;
			ds->seg_done = GF_FALSE;
			ds->subdur_done = GF_FALSE;
		}
	}

	ctx->subdur_done = GF_FALSE;
	ctx->is_eos = GF_FALSE;
	if (!ctx->post_play_events && !is_last) {
		ctx->current_period->period = NULL;
		ctx->first_context_load = GF_TRUE;
		ctx->post_play_events = GF_TRUE;
	}
	gf_filter_post_process_task(filter);
}

static void dasher_process_hls_ll(GF_DasherCtx *ctx, const GF_FilterEvent *evt)
{
	u32 i, count = gf_list_count(ctx->pids);
	GF_DASH_SegmentContext *sctx;
	GF_DashStream *ds = NULL;

	if (ctx->forward_mode)
		return;

	if (!ctx->store_seg_states) {
		GF_LOG(ctx->do_m3u8 ? GF_LOG_ERROR : GF_LOG_DEBUG, GF_LOG_DASH, ("[Dasher] Received LL-HLS fragment size info event but no segment state\n"));
		return;
	}
	for (i=0; i<count; i++) {
		ds = gf_list_get(ctx->pids, i);
		if (ds->opid == evt->base.on_pid) break;
		ds = NULL;
	}
	if (!ds) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Received fragment size info event but no associated pid\n"));
		return;
	}
	if (ds->muxed_base)
		ds = ds->muxed_base;

	sctx = gf_list_get(ds->pending_segment_states, 0);
	if (!sctx || !ctx->nb_seg_url_pending) {
		GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Received segment size info event but no pending segments\n"));
		return;
	}
	void *new_frags = gf_realloc(sctx->frags, sizeof (GF_DASH_FragmentContext) * (sctx->nb_frags+1));
	if (!new_frags) {
		gf_free(sctx->frags);
		sctx->frags = NULL;
		sctx->nb_frags = 0;
		return;
	}
	sctx->frags = (GF_DASH_FragmentContext *)new_frags;
	sctx->frags[sctx->nb_frags].size = evt->frag_size.size;
	sctx->frags[sctx->nb_frags].offset = evt->frag_size.offset;
	if (evt->frag_size.duration.den) {
		sctx->frags[sctx->nb_frags].duration = (u32) ((u64) evt->frag_size.duration.num * ds->rep->timescale / evt->frag_size.duration.den);
	} else {
		sctx->frags[sctx->nb_frags].duration = 0;
	}

	sctx->frags[sctx->nb_frags].independent = evt->frag_size.independent;
	sctx->nb_frags++;

	if (evt->frag_size.is_last) {
		sctx->llhls_done = GF_TRUE;
		// SSR mode, set @k to the number of parts
		if (ds->set->ssr_mode) {
			if (ctx->stl) {
				dasher_set_timeline_parts(ctx, ds, sctx);
			} else {
				GF_MPD_SegmentTemplate *tpl = ds->set->segment_template ? ds->set->segment_template : ds->rep->segment_template;
				if (tpl) {
					if (!tpl->nb_parts || (tpl->nb_parts != sctx->nb_frags)) {
						if (tpl->nb_parts && !ds->done) {
							GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] PID %s uses SSR but varying number of sub-segments %d vs %d previously, consider re-encoding or using segment timeline\n", gf_filter_pid_get_name(ds->ipid), tpl->nb_parts, sctx->nb_frags));
						}
						tpl->nb_parts = MAX(tpl->nb_parts, sctx->nb_frags);
					}
				}
			}
		}
		ctx->force_hls_ll_manifest = GF_TRUE;
	}
	//if HLS or DASH without SSR, flush now. If dash with ssr we wait for last subsegment
	else if (!ds->set->ssr_mode || ctx->do_m3u8) {
		ctx->force_hls_ll_manifest = GF_TRUE;
	}
}

static Bool dasher_process_event(GF_Filter *filter, const GF_FilterEvent *evt)
{
	u32 i, count;
	Bool flush_mpd = GF_FALSE;
	GF_DasherCtx *ctx = gf_filter_get_udta(filter);

	ctx->last_evt_check_time = 0;

	if (evt->base.type == GF_FEVT_RESUME) {
		//only process resume event when coming from main output PID, but always cancel it
		//this is needed in case the output filter where the resume event was initiated consumes both
		//manifest and segment PIDs, as is the case with httpout
		if (evt->base.on_pid == ctx->opid)
			dasher_resume_subdur(filter, ctx);
		return GF_TRUE;
	}
	if (evt->base.type == GF_FEVT_CONNECT_FAIL) {
		ctx->in_error = GF_TRUE;
		gf_filter_pid_set_eos(ctx->opid);
		if (ctx->opid_alt)
			gf_filter_pid_set_eos(ctx->opid_alt);
		return GF_TRUE;
	}

	if (evt->base.type == GF_FEVT_NETWORK_HINT) {
		if (evt->net_hint.sink_type == GF_4CC('M','A','B','R')) {
			ctx->use_mabr = GF_TRUE;
		}
	}

	if (evt->base.type == GF_FEVT_PLAY) {
		ctx->nb_playing++;
		if (ctx->nb_playing>1) return GF_TRUE;

		//send transport hints even if segment timeline is used
		count = gf_list_count(ctx->pids);
		for (i=0; i<count; i++) {
			GF_DashStream *ds = gf_list_get(ctx->pids, i);
			dasher_send_transport_hints(ctx, ds);
		}
		return GF_FALSE;
	}
	if (evt->base.type == GF_FEVT_STOP) {
		ctx->nb_playing--;
		if (ctx->nb_playing) return GF_TRUE;
		return GF_FALSE;
	}

	if (evt->base.type == GF_FEVT_FRAGMENT_SIZE) {
		dasher_process_hls_ll(ctx, evt);
		return GF_TRUE;
	}
	if (evt->base.type != GF_FEVT_SEGMENT_SIZE) return GF_FALSE;

	if (ctx->forward_mode==DASHER_FWD_ALL)
		return GF_TRUE;

	count = gf_list_count(ctx->pids);
	for (i=0; i<count; i++) {
		u64 r_start, r_end;
		GF_DashStream *ds = gf_list_get(ctx->pids, i);
		if (ds->opid != evt->base.on_pid) continue;

		if (ds->muxed_base)
			ds = ds->muxed_base;

		if (evt->seg_size.is_init && evt->seg_size.base64_version) {
			if (!ds->init_base_64) {
				ds->init_base_64 = gf_strdup(evt->seg_size.base64_version);
				u32 k;
				for (k=0; k<count; k++) {
					GF_DashStream *a_ds = gf_list_get(ctx->pids, k);
					if (!a_ds->rep) continue;
					if ((a_ds != ds) && (a_ds->muxed_base != ds)) continue;
					a_ds->rep->init_base64 = ds->init_base_64;

					char **init_url_ptr = NULL;
					if (a_ds->set->segment_template && a_ds->set->segment_template->initialization) {
						init_url_ptr = &a_ds->set->segment_template->initialization;
					} else if (a_ds->rep->segment_template && a_ds->rep->segment_template->initialization) {
						init_url_ptr = &a_ds->rep->segment_template->initialization;
					}
					if (init_url_ptr) {
						gf_free(*init_url_ptr);
						*init_url_ptr = gf_strdup("data:");
						gf_dynstrcat(init_url_ptr, a_ds->rep->mime_type ? a_ds->rep->mime_type : "video/mp4" , NULL);
						gf_dynstrcat(init_url_ptr, ";base64,", NULL);
						gf_dynstrcat(init_url_ptr, ds->init_base_64, NULL);
					}
				}
			}
		}

		if (ctx->store_seg_states && !evt->seg_size.is_init) {
			GF_DASH_SegmentContext *sctx = gf_list_pop_front(ds->pending_segment_states);
			if (!sctx || !ctx->nb_seg_url_pending) {
				GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Broken muxer (PID#%u %s), received segment size info event but no pending segments\n", i, gf_filter_pid_get_name(ds->ipid)));
				return GF_TRUE;
			}
			ctx->nb_seg_url_pending--;

			gf_filter_post_process_task(filter);
			sctx->file_size = 1 + (u32) (evt->seg_size.media_range_end - evt->seg_size.media_range_start);
			sctx->file_offset = evt->seg_size.media_range_start;
			sctx->index_size = 1 + (u32) (evt->seg_size.idx_range_end - evt->seg_size.idx_range_start);
			sctx->index_offset = evt->seg_size.idx_range_start;

			GF_LOG(GF_LOG_DEBUG, GF_LOG_DASH, ("[Dasher] Got segment size event for %s\n", sctx->filename));

			if (sctx->llhls_mode) {
				sctx->llhls_done = GF_TRUE;
				//reset frags of past segments
				s32 idx, reset_until = gf_list_find(ds->rep->state_seg_list, sctx);
				for (idx=reset_until-4; idx>=0; idx--) {
					GF_DASH_SegmentContext *prev_sctx = gf_list_get(ds->rep->state_seg_list, idx);
					if (!prev_sctx->llhls_mode)
						break;

					//send parts file delete events - index is always 0-based
					if (prev_sctx->llhls_mode==GF_DASH_LL_HLS_SF) {
						u32 k;
						for (k=0; k<prev_sctx->nb_frags; k++) {
							send_file_delete(ctx, ds, prev_sctx->filename, prev_sctx->filepath, k);
						}
					}
					prev_sctx->llhls_mode = GF_DASH_LL_HLS_OFF;
				}
				ctx->force_hls_ll_manifest = GF_TRUE;
			}
		}

		//in state mode we store everything
		//don't set segment sizes in template mode
		if (ctx->tpl) continue;
		//only set size/index size for init segment when doing onDemand/single index
		if (ctx->sseg && !evt->seg_size.is_init) continue;

		if (evt->seg_size.media_range_end) {
			r_start = evt->seg_size.media_range_start;
			r_end = evt->seg_size.media_range_end;
		} else {
			r_start = evt->seg_size.idx_range_start;
			r_end = evt->seg_size.idx_range_end;
		}
		//init segment or representation index, set it in on demand and main single source
		if ((ctx->sfile || ctx->sseg) && (evt->seg_size.is_init==1))  {
			GF_MPD_URL *url, **s_url;

			if (evt->seg_size.is_shift) {
				u32 j, nb_segs = gf_list_count(ds->rep->state_seg_list);
				//we assume the shifted index start range is the previous init segment end range
				//which is always the case for isobmf muxer (the only one using is_shift)
				u64 diff = 1 + (u32) (evt->seg_size.idx_range_end - evt->seg_size.idx_range_start);

				for (j=0; j<nb_segs; j++) {
					GF_DASH_SegmentContext *sctx = gf_list_get(ds->rep->state_seg_list, j);
					sctx->file_offset += diff;
				}
			}

			if (ds->rep->segment_list) {
				if (!evt->seg_size.media_range_start && !evt->seg_size.media_range_end) {
					if (ds->rep->segment_list->initialization_segment) {
						gf_mpd_url_free(ds->rep->segment_list->initialization_segment);
						ds->rep->segment_list->initialization_segment = NULL;
					}
					continue;
				}
			}

			if (ds->rep->segment_base && !evt->seg_size.media_range_end) {
				if (! ds->rep->segment_base->index_range) {
					GF_SAFEALLOC(ds->rep->segment_base->index_range, GF_MPD_ByteRange);
				}
				if (ds->rep->segment_base->index_range) {
					ds->rep->segment_base->index_range->start_range = r_start;
					ds->rep->segment_base->index_range->end_range = r_end;
					ds->rep->segment_base->index_range_exact = GF_TRUE;
				}
				flush_mpd = GF_TRUE;
				continue;
			}

			GF_SAFEALLOC(url, GF_MPD_URL);
			if (!url) return GF_TRUE;

			GF_SAFEALLOC(url->byte_range, GF_MPD_ByteRange);
			if (!url->byte_range) return GF_TRUE;
			url->byte_range->start_range = r_start;
			url->byte_range->end_range = r_end;

			s_url = NULL;
			if (ds->rep->segment_base) {
				if (evt->seg_size.media_range_end) s_url = &ds->rep->segment_base->initialization_segment;
			} else {
				gf_assert(ds->rep->segment_list);
				if (evt->seg_size.media_range_end) s_url = &ds->rep->segment_list->initialization_segment;
				else s_url = &ds->rep->segment_list->representation_index;
			}
			gf_assert(s_url);
			if (*s_url) gf_mpd_url_free(*s_url);
			*s_url = url;
		} else if (ds->rep->segment_list && !evt->seg_size.is_init) {
			GF_MPD_SegmentURL *url = gf_list_pop_front(ds->pending_segment_urls);
			if (!url || !ctx->nb_seg_url_pending) {
				if (!ds->done) {
					GF_LOG(GF_LOG_ERROR, GF_LOG_DASH, ("[Dasher] Broken muxer (PID#%u %s), received segment size info event but no pending segments\n", i, gf_filter_pid_get_name(ds->ipid)));
				}
				return GF_TRUE;
			}
			ctx->nb_seg_url_pending--;

			if (!url->media && ctx->sfile) {
				GF_SAFEALLOC(url->media_range, GF_MPD_ByteRange);
				if (url->media_range) {
					url->media_range->start_range = evt->seg_size.media_range_start;
					url->media_range->end_range = evt->seg_size.media_range_end;
				}
			}
			//patch in test mode, old arch was not generating the index size for segment lists
			if (evt->seg_size.idx_range_end && (!gf_sys_old_arch_compat() || ctx->sfile) ) {
				GF_SAFEALLOC(url->index_range, GF_MPD_ByteRange);
				if (url->index_range) {
					url->index_range->start_range = evt->seg_size.idx_range_start;
					url->index_range->end_range = evt->seg_size.idx_range_end;
				}
			}
		}
	}
	if (!ctx->sseg || !flush_mpd) return GF_TRUE;

	flush_mpd = GF_TRUE;
	for (i=0; i<count; i++) {
		GF_DashStream *ds = gf_list_get(ctx->pids, i);
		if (!ds->rep) continue;
		if (! ds->rep->segment_base) continue;
		if (ds->rep->segment_base->index_range) continue;
		flush_mpd = GF_FALSE;
		break;
	}
	if (flush_mpd) {
		ctx->on_demand_done = GF_TRUE;
		gf_filter_post_process_task(filter);
	}
	return GF_TRUE;
}

static GF_Err dasher_setup_profile(GF_DasherCtx *ctx)
{
	switch (ctx->profile) {
	case GF_DASH_PROFILE_AVC264_LIVE:
	case GF_DASH_PROFILE_AVC264_ONDEMAND:
	case GF_DASH_PROFILE_DASHIF_LL:
		if (ctx->cp == GF_DASH_CPMODE_REPRESENTATION) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] ERROR! The selected DASH profile (DASH-IF IOP) requires the ContentProtection element to be present in the AdaptationSet element, updating.\n"));
			ctx->cp = GF_DASH_CPMODE_ADAPTATION_SET;
		}
	default:
		break;
	}
	if (ctx->muxtype==DASHER_MUX_TS) {
		switch (ctx->profile) {
		case GF_DASH_PROFILE_HBBTV_1_5_ISOBMF_LIVE:
		case GF_DASH_PROFILE_AVC264_LIVE:
		case GF_DASH_PROFILE_DASHIF_LL:
			ctx->profile = GF_DASH_PROFILE_LIVE;
			break;
		case GF_DASH_PROFILE_ONDEMAND:
		case GF_DASH_PROFILE_AVC264_ONDEMAND:
			ctx->profile = GF_DASH_PROFILE_ONDEMAND;
			break;
		}
	}

	/*adjust params based on profiles*/
	switch (ctx->profile) {
	case GF_DASH_PROFILE_LIVE:
		ctx->sseg = ctx->sfile = GF_FALSE;
		ctx->tpl = ctx->align = ctx->sap = GF_TRUE;
		break;
	case GF_DASH_PROFILE_HBBTV_1_5_ISOBMF_LIVE:
		ctx->check_main_role = GF_TRUE;
		ctx->bs_switch = DASHER_BS_SWITCH_MULTI;
		//FALLTHROUGH
	case GF_DASH_PROFILE_AVC264_LIVE:
		ctx->sseg = ctx->sfile = GF_FALSE;
		ctx->no_fragments_defaults = ctx->align = ctx->tpl = ctx->sap = GF_TRUE;
		break;
	case GF_DASH_PROFILE_AVC264_ONDEMAND:
		ctx->tpl = GF_FALSE;
		ctx->no_fragments_defaults = ctx->align = ctx->sseg = ctx->sap = GF_TRUE;
		break;
	case GF_DASH_PROFILE_ONDEMAND:
		ctx->sseg = ctx->align = ctx->sap = ctx->sfile = GF_TRUE;
		ctx->tpl = GF_FALSE;

		if (ctx->muxtype==DASHER_MUX_TS) {
			ctx->sseg = GF_FALSE;
			ctx->tpl = GF_TRUE;
			ctx->profile = GF_DASH_PROFILE_MAIN;
		} else {
			if ((ctx->bs_switch != DASHER_BS_SWITCH_DEF) && (ctx->bs_switch != DASHER_BS_SWITCH_OFF)) {
				GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] onDemand profile, bitstream switching mode cannot be used, defaulting to off.\n"));
			}
		}
		/*BS switching is meaningless in onDemand profile*/
		ctx->bs_switch = DASHER_BS_SWITCH_OFF;
		break;
	case GF_DASH_PROFILE_MAIN:
		ctx->align = ctx->sap = GF_TRUE;
		ctx->sseg = ctx->tpl = GF_FALSE;
		break;
	case GF_DASH_PROFILE_DASHIF_LL:
		ctx->sseg = ctx->sfile = GF_FALSE;
		ctx->no_fragments_defaults = ctx->align = ctx->tpl = ctx->sap = GF_TRUE;
		if (!ctx->utcs) {
			const char *default_utc_timing_server = "https://time.akamai.com/?iso&ms";
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] DASH-IF LL requires UTCTiming but none specified, using %s \n", default_utc_timing_server));
			ctx->utcs = gf_strdup(default_utc_timing_server);
		}
		break;
	case GF_DASH_PROFILE_DASHIF_INGEST:
		ctx->sseg = ctx->sfile = GF_FALSE;
		ctx->cmaf = DASHER_CMAF_CMF2;
		ctx->no_fragments_defaults = ctx->align = ctx->tpl = ctx->sap = ctx->segcts = GF_TRUE;
		ctx->template = gf_strdup("Streams($RepresentationID$)/$Init=init$$Segment=sequence$$Number$");
		break;
	default:
		break;
	}

	if ((ctx->bs_switch == DASHER_BS_SWITCH_MULTI) && (ctx->pswitch == DASHER_PSWITCH_STSD)) {
		GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Cannot use `stsd` period switch with `multi` bitstream switching, disabling pswitch\n"));
		ctx->pswitch = DASHER_PSWITCH_SINGLE;
	}

	if (ctx->sseg)
		ctx->tpl = GF_FALSE;

	if (ctx->bs_switch == DASHER_BS_SWITCH_DEF) {
		ctx->bs_switch = DASHER_BS_SWITCH_ON;
	}

	if (ctx->cmaf) {
		ctx->align = GF_TRUE;
		ctx->sap = GF_TRUE;
	}

	if (! ctx->align) {
		if (ctx->profile != GF_DASH_PROFILE_FULL) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Segments are not time-aligned in each representation of each period\n\tswitching to FULL profile\n"));
			ctx->profile = GF_DASH_PROFILE_FULL;
		}
		//commented out, this does not seem correct since BS switching is orthogonal to segment alignment
		//one could have inband params working even in non time-aligned setup
#if 0
		if (ctx->bs_switch != DASHER_BS_SWITCH_OFF) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Segments are not time-aligned in each representation of each period\n\tdisabling bitstream switching\n"));
			ctx->bs_switch = DASHER_BS_SWITCH_OFF;
		}
#endif

	}

	//check we have a segment template
	if (!ctx->template) {
		if (!ctx->sigfrag) {
			ctx->template = gf_strdup( ctx->sfile ? "$File$$FS$_dash" : (ctx->stl ? "$File$_dash$FS$$Time$" : "$File$_dash$FS$$Number$") );
			GF_LOG(GF_LOG_INFO, GF_LOG_DASH, ("[Dasher] No template assigned, using %s\n", ctx->template));
			ctx->def_template = 1;
		}

		if (ctx->profile == GF_DASH_PROFILE_FULL) {
			ctx->sfile = GF_TRUE;
		}
	}
	//backward compatibility with old arch using %s
	else {
		char *sep = strstr(ctx->template, "%s");
		if (sep) {
			char *new_template = NULL;
			sep[0] = 0;
			gf_dynstrcat(&new_template, ctx->template, NULL);
			gf_dynstrcat(&new_template, "$File$", NULL);
			gf_dynstrcat(&new_template, sep+2, NULL);
			gf_free(ctx->template);
			ctx->template = new_template;
		}

	}
	return GF_OK;
}

static GF_Err dasher_initialize(GF_Filter *filter)
{
	GF_Err e;
	GF_DasherCtx *ctx = gf_filter_get_udta(filter);
	gf_filter_set_max_extra_input_pids(filter, -1);

	if (ctx->mname && !strcmp(ctx->mname, "m3u8")) {
		gf_free(ctx->mname);
		ctx->mname = NULL;
		ctx->do_m3u8 = GF_TRUE;
	}

	ctx->explicit_mode = !gf_filter_is_dynamic(filter);
	ctx->pids = gf_list_new();
	if (ctx->ssai_align) ctx->ssai_cut_times = gf_list_new();
	ctx->postponed_pids = gf_list_new();
	ctx->tpl_records = gf_list_new();
	if (!ctx->initext && (ctx->muxtype==DASHER_MUX_AUTO))
		ctx->muxtype = DASHER_MUX_ISOM;

	if (ctx->force_flush) {
		ctx->sflush = SFLUSH_SINGLE;
		GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] Option `force_flush` is deprecated and will soon be removed, use `sflush=single` instead\n"));
	}
	if ((ctx->segdur.num <= 0) || !ctx->segdur.den) {
		ctx->segdur.num = 1;
		ctx->segdur.den = 1;
		ctx->no_seg_dur = GF_TRUE;
	}
	if (ctx->dmode==GF_DASH_DYNAMIC_LAST+1) {
		ctx->dmode = GF_DASH_DYNAMIC;
		ctx->move_to_static = GF_TRUE;
	}

	e = dasher_setup_profile(ctx);
	if (e) return e;

	if (ctx->sfile && ctx->tpl)
		ctx->tpl = GF_FALSE;

	ctx->current_period = dasher_new_period();
	ctx->next_period = dasher_new_period();
	ctx->on_demand_done = GF_TRUE;

	if (ctx->state) {
		ctx->first_context_load = GF_TRUE;
	}
	if (ctx->subdur && !ctx->state) {
		GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] subdur mode specified but no context set, will only dash %g seconds of media\n", ctx->subdur));
	}
	//we build manifest from input frag/seg, always use single frag
	if (ctx->sigfrag) {
		if (ctx->tpl) {
			ctx->sseg = GF_FALSE;
			ctx->sfile = GF_FALSE;
		} else {
			if (!ctx->sseg)
				ctx->sfile = GF_TRUE;
		}
		if (ctx->gencues) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] `sigfrag` and `gencues` options cannot be used together, disabling gencues\n"));
			ctx->gencues = GF_FALSE;
		}
	}

	if (!ctx->sap || ctx->sigfrag || ctx->cues)
		ctx->sbound = DASHER_BOUNDS_OUT;

	if ((ctx->tsb>=0) && (ctx->dmode!=GF_DASH_STATIC))
		ctx->purge_segments = GF_TRUE;

	if (ctx->state && ctx->sreg) {
		u32 diff;
		u64 next_gen_ntp;
		GF_Err dash_state_check_timing(const char *dash_state, u64 *next_gen_ntp_ms, u32 *next_time_ms);

		e = dash_state_check_timing(ctx->state, &next_gen_ntp, &diff);
		if (e<0) return e;
		if (e==GF_EOS) {
			GF_LOG(GF_LOG_WARNING, GF_LOG_DASH, ("[Dasher] generation called too early by %d ms\n", (s32) diff));
			return e;
		}
	}


	dasher_init_utc(filter, ctx);

#ifdef GPAC_CONFIG_EMSCRIPTEN
	//we need to read the state file so we must run on main thread
	if (ctx->state)
		gf_filter_force_main_thread(filter, GF_TRUE);
#endif


	gf_filter_add_status_metric(filter, "seg=Segment Number");
	gf_filter_add_status_metric(filter, "period=Period ID;i=ID of DASH period;t=str");
	return GF_OK;
}


static void dasher_finalize(GF_Filter *filter)
{
	GF_DasherCtx *ctx = gf_filter_get_udta(filter);

	while (gf_list_count(ctx->pids)) {
		GF_DashStream *ds = gf_list_pop_back(ctx->pids);
		dasher_reset_stream(filter, ds, GF_TRUE);
		gf_free(ds);
	}
	gf_list_del(ctx->pids);
	if (ctx->ssai_cut_times) {
		while (gf_list_count(ctx->ssai_cut_times)) gf_free(gf_list_pop_back(ctx->ssai_cut_times));
		gf_list_del(ctx->ssai_cut_times);
	}
	if (ctx->mpd) gf_mpd_del(ctx->mpd);

	while (gf_list_count(ctx->tpl_records)) {
		DashTemplateRecord *tr = gf_list_pop_back(ctx->tpl_records);
		gf_free(tr->tpl);
		gf_free(tr);
	}
	gf_list_del(ctx->tpl_records);

	if (ctx->next_period->period) gf_mpd_period_free(ctx->next_period->period);
	gf_list_del(ctx->current_period->streams);
	gf_free(ctx->current_period);
	gf_list_del(ctx->next_period->streams);
	gf_free(ctx->next_period);
	if (ctx->out_path) gf_free(ctx->out_path);
	if (ctx->out_path_alt) gf_free(ctx->out_path_alt);
	gf_list_del(ctx->postponed_pids);
#ifndef GPAC_DISABLE_CRYPTO
	if (ctx->cinfo) gf_crypt_info_del(ctx->cinfo);
#endif
}

#define MPD_EXTS "mpd|m3u8|3gm|ism|ghix|ghi"
#define MPD_MIMES "application/dash+xml|video/vnd.3gpp.mpd|audio/vnd.3gpp.mpd|video/vnd.mpeg.dash.mpd|audio/vnd.mpeg.dash.mpd|audio/mpegurl|video/mpegurl|application/vnd.ms-sstr+xml|application/x-gpac-ghi|application/x-gpac-ghix"

static const GF_FilterCapability DasherCaps[] =
{
	//we accept files as input, but only for NULL file (no source)
	CAP_UINT(GF_CAPS_INPUT,  GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
	//only with no source
	CAP_STRING(GF_CAPS_INPUT_EXCLUDED, GF_PROP_PID_URL, "*"),
	CAP_STRING(GF_CAPS_INPUT_EXCLUDED, GF_PROP_PID_FILEPATH, "*"),

	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
	CAP_STRING(GF_CAPS_OUTPUT, GF_PROP_PID_FILE_EXT, MPD_EXTS),
	CAP_STRING(GF_CAPS_OUTPUT, GF_PROP_PID_MIME, MPD_MIMES),
	{0},
	//anything AV pid framed result in manifest PID
	CAP_UINT(GF_CAPS_INPUT,  GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
	CAP_UINT(GF_CAPS_INPUT,  GF_PROP_PID_STREAM_TYPE, GF_STREAM_AUDIO),
	CAP_UINT(GF_CAPS_INPUT_EXCLUDED, GF_PROP_PID_CODECID, GF_CODECID_NONE),
	CAP_BOOL(GF_CAPS_INPUT_EXCLUDED, GF_PROP_PID_UNFRAMED, GF_TRUE),

	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
	CAP_STRING(GF_CAPS_OUTPUT, GF_PROP_PID_FILE_EXT, MPD_EXTS),
	CAP_STRING(GF_CAPS_OUTPUT, GF_PROP_PID_MIME, MPD_MIMES),
	{0},
	//anything else (not file, not AV and framed) in compressed format results in manifest PID
	//we cannot handle RAW format for such streams as these are in-memory data (scene graph, decoded text, etc ..)
	CAP_UINT(GF_CAPS_INPUT_EXCLUDED,  GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
	CAP_UINT(GF_CAPS_INPUT_EXCLUDED,  GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
	CAP_UINT(GF_CAPS_INPUT_EXCLUDED,  GF_PROP_PID_STREAM_TYPE, GF_STREAM_AUDIO),
	CAP_UINT(GF_CAPS_INPUT_EXCLUDED, GF_PROP_PID_CODECID, GF_CODECID_RAW),
	CAP_BOOL(GF_CAPS_INPUT_EXCLUDED, GF_PROP_PID_UNFRAMED, GF_TRUE),

	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
	CAP_STRING(GF_CAPS_OUTPUT, GF_PROP_PID_FILE_EXT, MPD_EXTS),
	CAP_STRING(GF_CAPS_OUTPUT, GF_PROP_PID_MIME, MPD_MIMES),
	{0},
	//anything else (not file and framed) results in media pids not file
	CAP_UINT(GF_CAPS_INPUT_EXCLUDED | GF_CAPFLAG_LOADED_FILTER,  GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
	CAP_UINT(GF_CAPS_INPUT_EXCLUDED | GF_CAPFLAG_LOADED_FILTER, GF_PROP_PID_CODECID, GF_CODECID_NONE),
	CAP_BOOL(GF_CAPS_INPUT_EXCLUDED | GF_CAPFLAG_LOADED_FILTER, GF_PROP_PID_UNFRAMED, GF_TRUE),
	CAP_UINT(GF_CAPS_OUTPUT_EXCLUDED | GF_CAPFLAG_LOADED_FILTER, GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),

};


#define OFFS(_n)	#_n, offsetof(GF_DasherCtx, _n)
static const GF_FilterArgs DasherArgs[] =
{
	{ OFFS(segdur), "target segment duration in seconds. A value less than or equal to 0 defaults to 1.0 second", GF_PROP_FRACTION, "0/0", NULL, 0},
	{ OFFS(hls_tdur), "optional fixed HLS target duration in seconds; signal error if a segment exceeds it (0: legacy behavior)", GF_PROP_FRACTION, "0/0", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(tpl), "use template mode (multiple segment, template URLs)", GF_PROP_BOOL, "true", NULL, 0},
	{ OFFS(stl), "use segment timeline (ignored in on_demand mode)", GF_PROP_BOOL, "false", NULL, 0},
	{ OFFS(dmode), "dash content mode\n"
		"- static: static content\n"
		"- dynamic: live generation\n"
		"- dynlast: last call for live, will turn the MPD into static\n"
		"- dynauto: live generation and move to static manifest upon end of stream"
		"", GF_PROP_UINT, "static", "static|dynamic|dynlast|dynauto", GF_FS_ARG_UPDATE},
	{ OFFS(sseg), "single segment is used", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(sfile), "use a single file for all segments (default in on_demand)", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(align), "enable segment time alignment between representations", GF_PROP_BOOL, "true", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(ssai_align), "opt-in strict A/V segment-cut coordination for HLS SSAI (video RAP is reference; incompatible video RAPs abort rather than drift)", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(sap), "enable splitting segments at SAP boundaries", GF_PROP_BOOL, "true", NULL, 0},
	{ OFFS(mix_codecs), "enable mixing different codecs in an adaptation set", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(ntp), "insert/override NTP clock at the beginning of each segment\n"
	"- rem: removes NTP from all input packets\n"
	"- yes: inserts NTP at each segment start\n"
	"- keep: leaves input packet NTP untouched", GF_PROP_UINT, "rem", "rem|yes|keep", GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(no_sar), "do not check for identical sample aspect ratio for adaptation sets", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(bs_switch), "bitstream switching mode (single init segment)\n"
	"- def: resolves to off for onDemand and inband for live\n"
	"- off: disables BS switching\n"
	"- on: enables it if same decoder configuration is possible\n"
	"- inband: moves decoder config inband if possible\n"
	"- both: inband and outband parameter sets\n"
	"- pps: moves PPS and APS inband, keep VPS, SPS and DCI out of band (used for VVC RPR)\n"
	"- force: enables it even if only one representation\n"
	"- multi: uses multiple stsd entries in ISOBMFF", GF_PROP_UINT, "def", "def|off|on|inband|pps|both|force|multi", GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(template), "template string to use to generate segment name", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(segext), "file extension to use for segments", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(initext), "file extension to use for the init segment", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(muxtype), "muxtype to use for the segments\n"
		"- mp4: uses ISOBMFF format\n"
		"- ts: uses MPEG-2 TS format\n"
		"- mkv: uses Matroska format\n"
		"- webm: uses WebM format\n"
		"- ogg: uses OGG format\n"
		"- raw: uses raw media format (disables multiplexed representations)\n"
		"- auto: guesses format based on extension, defaults to mp4 if no extension is provided", GF_PROP_UINT, "auto", "mp4|ts|mkv|webm|ogg|raw|auto", 0},
	{ OFFS(rawsub), "use raw subtitle format instead of encapsulating in container", GF_PROP_BOOL, "no", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(asto), "availabilityTimeOffset to use in seconds. A negative value simply increases the AST, a positive value sets the ASToffset to representations", GF_PROP_DOUBLE, "0", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(profile), "target DASH profile. This will set default option values to ensure conformance to the desired profile. For MPEG-2 TS, only main and live are used, others default to main\n"
		"- auto: turns profile to live for dynamic and full for non-dynamic\n"
		"- live: DASH live profile, using segment template\n"
		"- onDemand: MPEG-DASH live profile\n"
		"- main: MPEG-DASH main profile, using segment list\n"
		"- full: MPEG-DASH full profile\n"
		"- hbbtv1.5.live: HBBTV 1.5 DASH profile\n"
		"- dashavc264.live: DASH-IF live profile\n"
		"- dashavc264.onDemand: DASH-IF onDemand profile\n"
		"- dashif.ll: DASH IF low-latency profile (set UTC server to time.akamai.com if none set)"
		"- dashif.ingest: DASH-IF CMAF ingest profile (inherits dashif.ll and enforces CMAF, template, and segcts)"
		"", GF_PROP_UINT, "auto", "auto|live|onDemand|main|full|hbbtv1.5.live|dashavc264.live|dashavc264.onDemand|dashif.ll|dashif.ingest", 0 },
	{ OFFS(profX), "list of profile extensions, as used by DASH-IF and DVB. The string will be colon-concatenated with the profile used. If starting with `+`, the profile string by default is erased and `+` is skipped", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_ADVANCED },
	{ OFFS(query), "query parameters to append for segment requests (Annex I)", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_ADVANCED },
	{ OFFS(cp), "content protection element location\n"
	"- set: in adaptation set element\n"
	"- rep: in representation element\n"
	"- both: in both adaptation set and representation elements"
	"", GF_PROP_UINT, "set", "set|rep|both", GF_FS_ARG_HINT_ADVANCED },
	{ OFFS(pssh), "storage mode for PSSH box\n"
	"- f: stores in movie fragment only\n"
	"- v: stores in movie only, or movie and fragments if key roll is detected\n"
	"- m: stores in mpd only\n"
	"- mf: stores in mpd and movie fragment\n"
	"- mv: stores in mpd and movie\n"
	"- n: discard pssh from mpd and segments", GF_PROP_UINT, "v", "v|f|mv|mf|m|n", GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(buf), "min buffer duration in ms. negative value means percent of segment duration (e.g. -150 = 1.5*seg_dur)", GF_PROP_SINT, "-100", NULL, 0},
	{ OFFS(spd), "suggested presentation delay in ms", GF_PROP_SINT, "0", NULL, 0},
	{ OFFS(timescale), "set timescale for timeline and segment list/template. A value of 0 picks up the first timescale of the first stream in an adaptation set. A negative value forces using stream timescales for each timed element (multiplication of segment list/template/timelines). A positive value enforces the MPD timescale", GF_PROP_SINT, "0", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(check_dur), "check duration of sources in period, trying to have roughly equal duration. Enforced whenever period start times are used", GF_PROP_BOOL, "true", NULL, 0},
	{ OFFS(skip_seg), "increment segment number whenever an empty segment would be produced - NOT DASH COMPLIANT", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(title), "MPD title", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(source), "MPD Source", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(info), "MPD info url", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(cprt), "MPD copyright string", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(lang), "language of MPD Info", GF_PROP_STRING, NULL, NULL, 0},
	{ OFFS(location), "set MPD locations to given URL", GF_PROP_STRING_LIST, NULL, NULL, 0},
	{ OFFS(base), "set base URLs of MPD", GF_PROP_STRING_LIST, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(refresh), "refresh rate for dynamic manifests, in seconds (a negative value sets the MPD duration, value 0 uses dash duration)", GF_PROP_DOUBLE, "0", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(tsb), "time-shift buffer depth in seconds (a negative value means infinity)", GF_PROP_DOUBLE, "30", NULL, 0},
	{ OFFS(keep_segs), "do not delete segments no longer in time-shift buffer", GF_PROP_BOOL, "false", NULL, 0},
	{ OFFS(ast), "set start date (as xs:date, e.g. YYYY-MM-DDTHH:MM:SSZ) for live mode. Default is now. !! Do not use with multiple periods, nor when DASH duration is not a multiple of GOP size !!", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(state), "path to file used to store/reload state info when simulating live. This is stored as a valid MPD with GPAC XML extensions", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(keep_ts), "do not shift timestamp when reloading a context", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(loop), "loop sources when dashing with subdur and state. If not set, a new period is created once the sources are over", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(subdur), "maximum duration of the input file to be segmented. This does not change the segment duration, segmentation stops once segments produced exceeded the duration", GF_PROP_DOUBLE, "0", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(split), "enable cloning samples for text/metadata/scene description streams, marking further clones as redundant", GF_PROP_BOOL, "true", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(hlsc), "insert clock reference in variant playlist in live HLS", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(cues), "set cue file", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(strict_cues), "strict mode for cues, complains if splitting is not on SAP type 1/2/3 or if unused cue is found", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(strict_sap), "strict mode for sap\n"
	"- off: ignore SAP types for PID other than video, enforcing `AdaptationSet@startsWithSAP=1`\n"
	"- sig: same as `-off` but keep `AdaptationSet@startsWithSAP` to the true SAP value\n"
	"- on: warn if any PID uses SAP 3 or 4 and switch to FULL profile\n"
	"- intra: ignore SAP types greater than 3 on all media types"
	, GF_PROP_UINT, "off", "off|sig|on|intra", GF_FS_ARG_HINT_EXPERT},

	{ OFFS(subs_sidx), "number of subsegments per sidx. Negative value disables sidx. Only used to inherit sidx option of destination", GF_PROP_SINT, "-1", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(cmpd), "skip line feed and spaces in MPD XML for compactness", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(styp), "indicate the 4CC to use for styp boxes when using ISOBMFF output", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(dual), "indicate to produce both MPD and M3U files", GF_PROP_BOOL, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(segcts), "compute the segment number by dividing the first CTS by [-segdur]()", GF_PROP_BOOL, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(sigfrag), "use manifest generation only mode", GF_PROP_BOOL, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(_p_gentime), "pointer to u64 holding the ntp clock in ms of next DASH generation in live mode", GF_PROP_POINTER, NULL, NULL, GF_FS_ARG_HINT_HIDE},
	{ OFFS(_p_mpdtime), "pointer to u64 holding the mpd time in ms of the last generated segment", GF_PROP_POINTER, NULL, NULL, GF_FS_ARG_HINT_HIDE},
	{ OFFS(sbound), "indicate how the theoretical segment start `TSS (= segment_number * duration)` should be handled\n"
				"- out: segment split as soon as `TSS` is exceeded (`TSS` <= segment_start)\n"
				"- closest: segment split at closest SAP to theoretical bound\n"
				"- in: `TSS` is always in segment (`TSS` >= segment_start)", GF_PROP_UINT, "out", "out|closest|in", GF_FS_ARG_HINT_EXPERT},
	{ OFFS(reschedule), "reschedule sources with no period ID assigned once done (dynamic mode only)", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(sreg), "regulate the session\n"
	"- when using subdur and context, only generate segments from the past up to live edge\n"
	"- otherwise in dynamic mode without context, do not generate segments ahead of time", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(scope_deps), "scope PID dependencies to be within source. If disabled, PID dependencies will be checked across all input PIDs regardless of their sources", GF_PROP_BOOL, "true", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(utcs), "URL to use as time server / UTCTiming source. Special value `inband` enables inband UTC (same as publishTime), special prefix `xsd@` uses xsDateTime schemeURI rather than ISO", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(sflush), "segment flush mode - see filter help:\n"
	"- off: no specific actions\n"
	"- single: force generating a single segment for each input\n"
	"- end: skip loop detection and clamp duration adjustment at end of input, used for state mode", GF_PROP_UINT, "off", "off|single|end", GF_FS_ARG_HINT_EXPERT},
	{ OFFS(last_seg_merge), "force merging last segment if less than half the target duration", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(mha_compat), "adaptation set generation mode for compatible MPEG-H Audio profile\n"
		"- no: only generate the adaptation set for the main profile\n"
		"- comp: only generate the adaptation sets for all compatible profiles\n"
		"- all: generate the adaptation set for the main profile and all compatible profiles"
		, GF_PROP_UINT, "no", "no|comp|all", GF_FS_ARG_HINT_EXPERT},
	{ OFFS(mname), "output manifest name for ATSC3 multiplexing (using 'm3u8' only toggles HLS generation)", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(llhls), "HLS low latency type\n"
		"- off: do not use LL-HLS\n"
		"- br: use LL-HLS with byte-range for segment parts, pointing to full segment (DASH-LL compatible)\n"
		"- sf: use separate files for segment parts (post-fixed .1, .2 etc.)\n"
		"- brsf: generate two sets of manifest, one for byte-range and one for files (`_IF` added before extension of manifest)", GF_PROP_UINT, "off", "off|br|sf|brsf", GF_FS_ARG_HINT_EXPERT},
	{ OFFS(cdur), "chunk duration for fragmentation modes", GF_PROP_FRACTION, "-1/1", NULL, GF_FS_ARG_HINT_HIDE},
	{ OFFS(hlsdrm), "cryp file info for HLS full segment encryption", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(hlsx), "list of string to append to master HLS header before variants with `['#foo','#bar=val']` added as `#foo \\n #bar=val`", GF_PROP_STRING_LIST, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(hlsiv), "inject IV in variant HLS playlist`", GF_PROP_BOOL, "true", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(ll_preload_hint), "inject preload hint for LL-HLS", GF_PROP_BOOL, "true", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(ll_rend_rep), "inject rendition reports for LL-HLS", GF_PROP_BOOL, "true", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(ll_part_hb), "user-defined part hold-back for LLHLS, negative value means 3 times max part duration in session", GF_PROP_DOUBLE, "-1", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(ckurl), "set the ClearKey URL common to all encrypted streams (overridden by `CKUrl` pid property)", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(laurl), "set the License Acquisition URL common to all encrypted streams (overridden by `LAUrl` pid property)", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(certurl), "set the Certificate URL for Apple FairPlay (overridden by `CertUrl` pid property)", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_EXPERT},

	{ OFFS(hls_absu), "use absolute url in HLS generation using first URL in [base]()\n"
	"- no: do not use absolute URL\n"
	"- var: use absolute URL only in variant playlists\n"
	"- mas: use absolute URL only in master playlist\n"
	"- both: use absolute URL everywhere"
		, GF_PROP_UINT, "no", "no|var|mas|both", GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(hls_ap), "use audio as primary media instead of video when generating playlists", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(seg_sync), "control how waiting on last packet P of fragment/segment to be written impacts segment injection in manifest\n"
	"- no: do not wait for P\n"
	"- yes: wait for P\n"
	"- auto: wait for P if HLS is used"
	, GF_PROP_UINT, "auto", "no|yes|auto", GF_FS_ARG_HINT_EXPERT},

	{ OFFS(cmaf), "use cmaf guidelines\n"
		"- no: CMAF not enforced\n"
		"- cmfc: use CMAF `cmfc` guidelines\n"
		"- cmf2: use CMAF `cmf2` guidelines"
		, GF_PROP_UINT, "no", "no|cmfc|cmf2", GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(pswitch), "period switch control mode\n"
		"- single: change period if PID configuration changes\n"
		"- force: force period switch at each PID reconfiguration instead of absorbing PID reconfiguration (for splicing or ad insertion not using periodID)\n"
		"- stsd: change period if PID configuration changes unless new configuration was advertised in initial config", GF_PROP_UINT, "single", "single|force|stsd", GF_FS_ARG_HINT_EXPERT},
	{ OFFS(kpswitch), "force a new period when CENC key info changes, including encrypted/clear transitions", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(chain), "URL of next MPD for regular chaining", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(chain_fbk), "URL of fallback MPD", GF_PROP_STRING, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(gencues), "only insert segment boundaries and do not generate manifests", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(force_init), "force init segment creation in bitstream switching mode", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(keep_src), "keep source URLs in manifest generation mode", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(gxns), "insert some gpac extensions in manifest (for now, only tfdt of first segment)", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(dkid), "control injection of default KID in MPD\n"
		"- off: default KID not injected\n"
		"- on: default KID always injected\n"
		"- auto: default KID only injected if no key roll is detected (as per DASH-IF guidelines)"
		, GF_PROP_UINT, "auto", "off|on|auto", GF_FS_ARG_HINT_EXPERT},
	{ OFFS(tpl_force), "use template string as is without trying to add extension or solve conflicts in names", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(inband_event), "insert inband event in the DASH manifest described as triplets {schemeIdUri,value,streamType}\n"
		"with streamType being \"audio\", \"video\", \"text\", or \"all\""
		, GF_PROP_STRING_LIST, NULL, NULL, GF_FS_ARG_HINT_EXPERT },
	{ OFFS(ttml_agg), "force aggregation of TTML samples of a DASH segment into a single sample", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(evte_agg), "force aggregation of Event Track samples of a DASH segment into a single sample", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_EXPERT},
	SCTE35_ARG,
	//{ OFFS(scte35_hls), "HLS SCTE-35 signalling", GF_PROP_UINT, "cue", "daterange|oatcls|splicepoint|cue", GF_FS_ARG_HINT_EXPERT },

	{ OFFS(force_flush), "deprecated - use sflush instead", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_HIDE},
	{ OFFS(base64), "embed init segments in manifests as base64", GF_PROP_BOOL, "false", NULL, GF_FS_ARG_HINT_ADVANCED},
	{ OFFS(td_limit), "number of seconds below which a time discontinuity is considered normal (eg loss) - 0 disables checking", GF_PROP_UINT, "5", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(td_detect), "number of seconds between DTS above which a discontinuity is triggered - 0 disables checking (may produce non-compliant streams)", GF_PROP_UINT, "5", NULL, GF_FS_ARG_HINT_EXPERT},
	{ OFFS(sigfo), "use fragment offsets if available when generating index (implicit if sigfrag is used)", GF_PROP_BOOL, NULL, NULL, GF_FS_ARG_HINT_ADVANCED},
	{0}
};


#ifndef GPAC_DASHER_UNIT_TEST

GF_FilterRegister DasherRegister = {
	.name = "dasher",
	GF_FS_SET_DESCRIPTION("DASH & HLS segmenter")
	GF_FS_SET_HELP(
"This filter provides segmentation and manifest generation for MPEG-DASH and HLS formats.\n"
"The segmenter currently supports:\n"
"- MPD and m3u8 generation (potentially in parallel)\n"
"- ISOBMFF, MPEG-2 TS, MKV and raw bitstream segment formats\n"
"- override of profiles and levels in manifest for codecs\n"
"- most MPEG-DASH profiles\n"
"- static and dynamic (live) manifest offering\n"
"- context store and reload for batch processing of live/dynamic sessions\n"
"\n"
"The filter does perform per-segment real-time regulation using [-sreg]().\n"
"If you need per-frame real-time regulation on non-real-time inputs, insert a [reframer](reframer) before to perform real-time regulation.\n"
"EX gpac -i file.mp4 reframer:rt=on -o live.mpd:dmode=dynamic\n"
"## Template strings\n"
"The segmenter uses templates to derive output file names and folder, regardless of the DASH mode (even when templates are not used). "
"The default one is `$File$_dash` for ondemand and single file modes, and `$File$_$Number$` for separate segment files\n"
"EX template=Great_$File$_$Width$_$Number$\n"
"If input is `foo.mp4` with `640x360` video resolution, this will resolve in `Great_foo_640_$Number$` for the DASH template.\n"
"EX template=Great_$File$_$Width$\n"
"If input is `foo.mp4` with `640x360` video resolution, this will resolve in `Great_foo_640.mp4` for onDemand case.\n"
"\n"
"Standard DASH replacement strings: \n"
"- $Number[%%0Nd]$: replaced by the segment number, possibly prefixed with 0\n"
"- $RepresentationID$: replaced by representation name\n"
"- $Time$: replaced by segment start time\n"
"- $Bandwidth$: replaced by representation bandwidth.\n"
"- $SubNumber[%%0Nd]$: replaced by the segment number in the segment sequence, possibly prefixed with 0\n"
"Note: these strings are not replaced in the manifest templates elements.\n"
"\n"
"Additional replacement strings (not DASH, not generic GPAC replacements but may occur multiple times in template):\n"
"- $Init=NAME$: replaced by NAME for init segment, ignored otherwise\n"
"- $XInit=NAME$: complete replace by NAME for init segment, ignored otherwise\n"
"- $InitExt=EXT$: replaced by EXT for init segment file extensions, ignored otherwise\n"
"- $Index=NAME$: replaced by NAME for index segments, ignored otherwise\n"
"- $Path=PATH$: replaced by PATH when creating segments, ignored otherwise\n"
"- $Segment=NAME$: replaced by NAME for media segments, ignored for init segments\n"
"- $SegExt=EXT$: replaced by EXT for media segment file extensions, ignored for init segments\n"
"- $FS$ (FileSuffix): replaced by `_trackN` in case the input is an AV multiplex, or kept empty otherwise\n"
"Note: these strings are replaced in the manifest templates elements.\n"
"\n"
"Other properties can also be set, see below.\n"
"\n"
"## PID assignment and configuration\n"
"To assign PIDs into periods and adaptation sets and configure the session, the segmenter looks for the following properties on each input PID:\n"
"- `Representation`: assigns representation ID to input PID. If not set, the default behavior is to have each media component in different adaptation sets. Setting the `Representation` allows explicit multiplexing of the source(s)\n"
"- `Period`: assigns period ID to input PID. If not set, the default behavior is to have all media in the same period with the same start time\n"
"- `PStart`: assigns period start. If not set, 0 is assumed, and periods appear in the Period ID declaration order. If negative, this gives the period order (-1 first, then -2 ...). If positive, this gives the true start time and will abort DASHing at period end\n"
"Note: When both positive and negative values are found, the by-order periods (negative) will be inserted AFTER the timed period (positive)\n"
"- `ASID`: assigns parent adaptation set ID. If not 0, only sources with same AS ID will be in the same adaptation set\n"
"Note: If multiple streams in source, only the first stream will have an AS ID assigned\n"
"- `xlink`: for remote periods, only checked for null PID\n"
"- `Role`, `PDesc`, `ASDesc`, `ASCDesc`, `RDesc`: various descriptors to set for period, AS or representation\n"
"- `BUrl`: overrides segmenter [-base] with a set of BaseURLs to use for the PID (per representation)\n"
"- `Template`: overrides segmenter [-template]() for this PID\n"
"- `DashDur`: overrides segmenter segment duration for this PID\n"
"- `StartNumber`: sets the start number for the first segment in the PID, default is 1\n"
"- `IntraOnly`: indicates input PID follows HLS EXT-X-I-FRAMES-ONLY guidelines\n"
"- `CropOrigin`: indicates x and y coordinates of video for SRD (size is video size)\n"
"- `SRD`: indicates SRD position and size of video for SRD, ignored if `CropOrigin` is set\n"
"- `SRDRef`: indicates global width and height of SRD, ignored if `CropOrigin` is set\n"
"- `HLSPL`: name of variant playlist, can use templates\n"
"- `HLSMExt`: list of extensions to add to master playlist entries, ['foo','bar=val'] added as `,foo,bar=val`\n"
"- `HLSVExt`: list of extensions to add to variant playlist, ['#foo','#bar=val'] added as `#foo \\n #bar=val`\n"
"- `Discontinuity`: indicate a time discontinuity in source, triggering a new period\n"
"- Non-dash properties: `Bitrate`, `SAR`, `Language`, `Width`, `Height`, `SampleRate`, `NumChannels`, `Language`, `ID`, `DependencyID`, `FPS`, `Interlaced`, `Codec`. These properties are used to setup each representation and can be overridden on input PIDs using the general PID property settings (cf global help).\n"
"  \n"
"EX gpac -i test.mp4:#Bitrate=1M -o test.mpd\n"
"This will force declaring a bitrate of 1M for the representation, regardless of actual input bitrate.\n"
"EX gpac -i muxav.mp4 -o test.mpd\n"
"This will create un-multiplexed DASH segments.\n"
"EX gpac -i muxav.mp4:#Representation=1 -o test.mpd\n"
"This will create multiplexed DASH segments.\n"
"EX gpac -i m1.mp4 -i m2.mp4:#Period=Yep -o test.mpd\n"
"This will put src `m1.mp4` in first period, `m2.mp4` in second period.\n"
"EX gpac -i m1.mp4:#BUrl=http://foo/bar -o test.mpd\n"
"This will assign a baseURL to src `m1.mp4`.\n"
"EX gpac -i m1.mp4:#ASCDesc=<ElemName val=\"attval\">text</ElemName> -o test.mpd\n"
"This will assign the specified XML descriptor to the adaptation set.\n"
"Note:  this can be used to inject most DASH descriptors not natively handled by the segmenter.\n"
"The segmenter handles the XML descriptor as a string and does not attempt to validate it. Descriptors, as well as some segmenter filter arguments, are string lists (comma-separated by default), so that multiple descriptors can be added:\n"
"EX gpac -i m1.mp4:#RDesc=<Elem attribute=\"1\"/>,<Elem2>text</Elem2> -o test.mpd\n"
"This will insert two descriptors in the representation(s) of `m1.mp4`.\n"
"EX gpac -i video.mp4:#Template=foo$Number$ -i audio.mp4:#Template=bar$Number$ -o test.mpd\n"
"This will assign different templates to the audio and video sources.\n"
"EX gpac -i null:#xlink=http://foo/bar.xml:#PDur=4 -i m.mp4:#PStart=-1 -o test.mpd\n"
"This will insert an create an MPD with first a remote period then a regular one.\n"
"EX gpac -i null:#xlink=http://foo/bar.xml:#PStart=6 -i m.mp4 -o test.mpd\n"
"This will create an MPD with first a regular period, dashing only 6s of content, then a remote one.\n"
"EX gpac -i v1:#SRD=0x0x1280x360:#SRDRef=1280x720 -i v2:#SRD=0x360x1280x360 -o test.mpd\n"
"This will layout the `v2` below `v1` using a global SRD size of 1280x720.\n"
"\n"
"The segmenter will create multiplexing filter chains for each representation and will reassign PID IDs so that each media component (video, audio, ...) in an adaptation set has the same ID.\n"
"\n"
"For HLS, the output manifest PID will deliver the master playlist **and** the variant playlists.\n"
"The default variant playlist are $NAME_$N.m3u8, where $NAME is the radical of the output file name and $N is the 1-based index of the variant.\n"
"\n"
"When HLS mode is enabled, the segment [-template]() is relative to the variant playlist file, which can also be templated.\n"
"EX gpac -i av.mp4:#HLSPL=$Type$/index.m3u8 -o dash/live.m3u8:dual:template='$Number$'\n"
"This will put video segments and playlist in `dash/video/` and audio segments and playlist in `dash/audio/`\n"
"\n"
"## Segmentation\n"
"The default behavior of the segmenter is to estimate the theoretical start time of each segment based on target segment duration, and start a new segment when a packet with SAP type 1,2,3 or 4 with time greater than the theoretical time is found.\n"
"This behavior can be changed to find the best SAP packet around a segment theoretical boundary using [-sbound]():\n"
"- `closest` mode: the segment will start at the closest SAP of the theoretical boundary\n"
"- `in` mode: the segment will start at or before the theoretical boundary\n"
"Warning: These modes will introduce delay in the segmenter (typically buffering of one GOP) and should not be used for low-latency modes.\n"
"The segmenter can also be configured to:\n"
"- completely ignore SAP when segmenting using [-sap]().\n"
"- ignore SAP on non-video streams when segmenting using [-strict_sap]().\n"
"\n"
"When [-seg_sync]() is disabled, the segmenter will by default announce a new segment in the manifest(s) as soon as its size/offset is known or its name is known, but the segment (or part in LL-HLS) may still not be completely written/sent.\n"
"This may result in temporary mismatches between segment/part size currently received versus size as advertized in manifest.\n"
"When [-seg_sync]() is enabled, the segmenter will wait for the last byte of the fragment/segment to be pushed before announcing a new segment in the manifest(s). This can however slightly increase the latency in MPEG-DASH low-latency.\n"
"\n"
"When [-sflush]() is set to `single`, segmentation is skipped and a single segment is generated per input.\n"
"\n"
"## Dynamic (real-time live) Mode\n"
"The dasher does not perform real-time regulation by default.\n"
"For regular segmentation, you should enable segment regulation [-sreg]() if your sources are not real-time.\n"
"EX gpac -i source.mp4 -o live.mpd:segdur=2:profile=live:dmode=dynamic:sreg\n"
"\n"
"For low latency segmentation with fMP4, you will need to specify the following options:\n"
"- cdur: set the fMP4 fragment duration\n"
"- asto: set the availability time offset for DASH. This value should be equal or slightly greater than segment duration minus cdur\n"
"- llhls: enable low latency for HLS\n"
"\n"
"Note: [-llhls]() does not force `cmaf` mode to allow for multiplexed media in segments but it enforces to `tfdt_traf` in the muxer.\n"
"\n"
"If your sources are not real-time, insert a reframer filter with real-time regulation\n"
"EX gpac -i source.mp4 reframer:rt=on -o live.mpd:segdur=2:cdur=0.2:asto=1.8:profile=live:dmode=dynamic\n"
"This will create DASH segments of 2 seconds made of fragments of 200 ms and indicate to the client that requests can be made 1.8 seconds earlier than segment complete availability on server.\n"
"EX gpac -i source.mp4 reframer:rt=on -o live.m3u8:segdur=2:cdur=0.2:llhls=br:dmode=dynamic\n"
"This will create DASH segments of 2 seconds made of fragments of 200 ms and produce HLS low latency parts using byte ranges in the final segment.\n"
"EX gpac -i source.mp4 reframer:rt=on -o live.m3u8:segdur=2:cdur=0.2:llhls=sf:dmode=dynamic\n"
"This will create DASH segments of 2 seconds made of fragments of 200 ms and produce HLS low latency parts using dedicated files.\n"
"\n"
"You can combine LL-HLS and DASH-LL generation:\n"
"EX gpac -i source.mp4 reframer:rt=on -o live.mpd:dual:segdur=2:cdur=0.2:asto=1.8:llhls=br:profile=live:dmode=dynamic\n"
"\n"
"For DASH, the filter will use the local clock for UTC anchor points in DASH.\n"
"The filter can fetch and signal clock in other ways using [-utcs]().\n"
"EX [opts]:utcs=inband\n"
"This will use the local clock and insert in the MPD a UTCTiming descriptor containing the local clock.\n"
"EX [opts]::utcs=http://time.akamai.com[::opts]\n"
"This will fetch time from `http://time.akamai.com`, use it as the UTC reference for segment generation and insert in the MPD a UTCTiming descriptor containing the time server URL.\n"
"Note: if not set as a global option using `--utcs=`, you must escape the url using double `::` or use other separators.\n"
"\n"
"## Cue-driven segmentation\n"
"The segmenter can take a list of instructions, or Cues, to use for the segmentation process, in which case only these are used to derive segment boundaries. Cues can be set through XML files or injected in input packets.\n"
"\n"
"Cue files can be specified for the entire segmenter, or per PID using `DashCue` property.\n"
"Cues are given in an XML file with a root element called <DASHCues>, with currently no attribute specified. The children are one or more <Stream> elements, with attributes:\n"
"- id: integer for stream/track/PID ID\n"
"- timescale: integer giving the units of following timestamps\n"
"- mode: if present and value is `edit`, the timestamp are in presentation time (edit list applied) otherwise they are in media time\n"
"- ts_offset: integer giving a value (in timescale) to subtract to the DTS/CTS values listed\n"
"\nThe children of <Stream> are one or more <Cue> elements, with attributes:\n"
"- sample: integer giving the sample/frame number of a sample at which splitting shall happen\n"
"- dts: long integer giving the decoding time stamp of a sample at which splitting shall happen\n"
"- cts: long integer giving the composition / presentation time stamp of a sample at which splitting shall happen\n"
"Warning: Cues shall be listed in decoding order.\n"
"\n"
"If the `DashCue` property of a PID equals `inband`, the PID will be segmented according to the `CueStart` property of input packets.\n"
"This feature is typically combined with a list of files as input:\n"
"EX gpac -i list.m3u:sigcues -o res/live.mpd\n"
"This will load the `flist` filter in cue mode, generating continuous timelines from the sources and injecting a `CueStart` property at each new file.\n"
"\n"
"If the [-cues]() option equals `none`, the `DashCue` property of input PIDs will be ignored.\n"
"\n"
"## Manifest Generation only mode\n"
"The segmenter can be used to generate manifests from already fragmented ISOBMFF inputs using [-sigfrag]().\n"
"In this case, segment boundaries are attached to each packet starting a segment and used to drive the segmentation.\n"
"This can be used with single-track ISOBMFF sources, either single file or multi file.\n"
"For single file source:\n"
"- if onDemand [-profile]() is requested, sources have to be formatted as a DASH self-initializing media segment with the proper sidx.\n"
"- templates are disabled.\n"
"- [-sseg]() is forced for all profiles except onDemand ones.\n"
"For multi files source:\n"
"- input shall be a playlist containing the initial file followed by the ordered list of segments.\n"
"- if no [-template]() is provided, the full or main [-profile]() will be used\n"
"- if [-template]() is provided, it shall be correct: the filter will not try to guess one from the input file names and will not validate it either.\n"
"\n"
"The manifest generation-only mode supports both MPD and HLS generation.\n"
"\n"
"EX gpac -i ondemand_src.mp4 -o dash.mpd:sigfrag:profile=onDemand\n"
"This will generate a DASH manifest for onDemand Profile based on the input file.\n"
"EX gpac -i ondemand_src.mp4 -o dash.m3u8:sigfrag\n"
"This will generate a HLS manifest based on the input file.\n"
"EX gpac -i seglist.txt -o dash.mpd:sigfrag\n"
"This will generate a DASH manifest in Main Profile based on the input files.\n"
"EX gpac -i seglist.txt:Template=$XInit=init$$q1/$Number$ -o dash.mpd:sigfrag:profile=live\n"
"This will generate a DASH manifest in live Profile based on the input files. The input file will contain `init.mp4`, `q1/1.m4s`, `q1/2.m4s`...\n"
"\n"
"## Cue Generation only mode\n"
"The segmenter can be used to only generate segment boundaries from a set of inputs using [-gencues](), without generating manifests or output files.\n"
"In this mode, output PIDs are declared directly rather than redirected to media segment files.\n"
"The segmentation logic is not changed, and packets are forwarded with the same information and timing as in regular mode.\n"
"\n"
"Output PIDs are forwarded with `DashCue=inband` property, so that any subsequent dasher follows the same segmentation process (see above).\n"
"\n"
"The first packet in a segment has:\n"
"- property `FileNumber` (and, if multiple files, `FileName`) set as usual\n"
"- property `CueStart` set\n"
"- property `DFPStart=0` set if this is the first packet in a period\n"
"\n"
"This mode can be used to pre-segment the streams for later processing that must take place before final dashing.\n"
"EX gpac -i source.mp4 dasher:gencues cecrypt:cfile=roll_seg.xml -o live.mpd\n"
"This will allow the encrypter to locate dash boundaries and roll keys at segment boundaries.\n"
"EX gpac -i s1.mp4 -i s2.mp4:#CryptInfo=clear:#Period=2 -i s3.mp4:#Period=3 dasher:gencues cecrypt:cfile=roll_period.xml -o live.mpd\n"
"If the DRM file uses `keyRoll=period`, this will generate:\n"
"- first period crypted with one key\n"
"- second period clear\n"
"- third period crypted with another key\n"
"When period signaling is not explicit, [-kpswitch]() can be used to force a new period whenever CENC key information changes.\n"
"\n"
"## Forced-Template mode\n"
"When [-tpl_force]() is set, the [-template]() string is not analyzed nor modified for missing elements.\n"
"This is typically used to redirect segments to a given destination regardless of the dash profile.\n"
"EX gpac -i SRC -o null:ext=mpd:tpl_force --template=pipe://mypipe\n"
"This will trash the manifest and open `mypipe` as destination for the muxer result.\n"
"Warning: Options for segment destination cannot be set through the [-template](), global options must be used.\n"
"\n"
"## Inband and outband events\n"
"Inband events syntax is a list of triplets {scheme_id_uri,value,stream_type} separated by '@'.\n"
"EX gpac -i SRC -o dash.mpd::inband_event=https://aomedia.org/emsg/ID3@https://aomedia.org/emsg/ID3@audio,https://aomedia.org/emsg/ID3@www.nielsen.com:id3:v1@audio\n"
"The doubled colon (::) is used to avoid escaping the colons in the nielsen.com value.\n"
"\n"
"## Batch Operations\n"
"The segmentation can be performed in multiple calls using a DASH context set with [-state]().\n"
"Between calls, the PIDs are reassigned by checking that the PID ID match between the calls and:\n"
"- the input file names match between the calls\n"
"- or the representation ID (and period ID if specified) match between the calls\n"
"\n"
"If a PID is not matched, it will be assigned to a new period.\n"
"\n"
"The default behaviour assume that the same inputs are used for segmentation and rebuilds a contiguous timeline at each new file start.\n"
"If the inputs change but form a continuous timeline, [-keep_ts])() must be used to skip timeline reconstruction.\n"
"\n"
"The inputs will be segmented for a duration of [-subdur]() if set, otherwise the input media duration.\n"
"When inputs are over, they are restarted if [-loop]() is set otherwise a new period is created.\n"
"To avoid this behaviour, the [-sflush]() option should be set to `end` or `single`, indicating that further sources for the same representations will be added in subsequent calls. When [-sflush]() is not `off`, the [-loop]() option is ignored.\n"
"\n"
"EX gpac -i SRC -o dash.mpd:segdur=2:state=CTX && gpac -i SRC -o dash.mpd:segdur=2:state=CTX\n"
"This will generate all dash segments for `SRC` (last one possibly shorter) and create a new period at end of input.\n"
"EX gpac -i SRC -o dash.mpd:segdur=2:state=CTX:loop && gpac -i SRC -o dash.mpd:segdur=2:state=CTX:loop\n"
"This will generate all dash segments for `SRC` and restart `SRC` to fill-up last segment.\n"
"EX gpac -i SRC -o dash.mpd:segdur=2:state=CTX:sflush=end && gpac -i SRC -o dash.mpd:segdur=2:state=CTX:sflush=end\n"
"This will generate all dash segments for `SRC` without looping/closing the period at end of input. Timestamps in the second call will be rewritten to be contiguous with timestamp at end of first call.\n"
"EX gpac -i SRC1 -o dash.mpd:segdur=2:state=CTX:sflush=end:keep_ts && gpac -i SRC2 -o dash.mpd:segdur=2:state=CTX:sflush=end:keep_ts\n"
"This will generate all dash segments for `SRC1` without looping/closing the period at end of input, then for `SRC2`. Timestamps of the sources will not be rewritten.\n"
"\n"
"If [-keep_ts]() is set but the new input does not continue the previous timeline, timestamps are not rewritten and a new period is created, as for in-session time discontinuities. Setting [-td_detect]() to 0 disables this detection.\n"
"\n"
"Note: The default behaviour of MP4Box `-dash-ctx` option is to set the [-loop]() to true.\n"
"\n"
"## Output redirecting\n"
"When loaded implicitly during link resolution, the dasher will only link its outputs to the target sink\n"
"EX gpac -i SRC -o URL1:OPTS1 -o URL2:OPTS1\n"
"This will create one dasher (with options OPTS1) for the URL1 and one dasher (with options OPTS1) for URL2.\n"
"This allows dashing to multiple outputs with different formats, dash durations, etc.\n"
"\n"
"It can be useful to redirect all the filter outputs to several sinks, for example to push through ROUTE and through HTTP the same segments.\n"
"In order to do this, the filter MUST be explicitly loaded and all options related to dash and MP4 must be set either globally or on the dasher filter.\n"
"EX gpac -i SRC dasher:cmfc:segdur=2 -o URL1 -o URL2\n"
"This will create a single dasher whose outputs (manifests and segments) will be redirected to the given URLs.\n"
"When explicitly loading the filter, the [-dual]() option will be disabled unless [-mname]() is set to the alternate output name.\n"
"\n"
"## Multiplexer development considerations\n"
"Output multiplexers allowing segmented output must obey the following:\n"
"- inspect packet properties\n"
" - FileNumber: if set, indicate the start of a new DASH segment\n"
" - FileName: if set, indicate the file name. If not present, output shall be a single file. This is only set for packet carrying the `FileNumber` property, and only on one PID (usually the first) for multiplexed outputs\n"
" - IDXName: gives the optional index name. If not present, index shall be in the same file as dash segment. Only used for MPEG-2 TS for now\n"
" - EODS: property is set on packets with no payload and no timestamp to signal the end of a DASH segment. This is only used when stopping/resuming the segmentation process, in order to flush segments without dispatching an EOS (see [-subdur]() )\n"
"- for each segment done, send a downstream event on the first connected PID signaling the size of the segment and the size of its index if any\n"
"- for multiplexers with init data, send a downstream event signaling the size of the init and the size of the global index if any\n"
"- the following filter options are passed to multiplexers, which should declare them as arguments:\n"
" - noinit: disables output of init segment for the multiplexer (used to handle bitstream switching with single init in DASH)\n"
" - frag: indicates multiplexer shall use fragmented format (used for ISOBMFF mostly)\n"
" - subs_sidx=0: indicates an SIDX shall be generated - only added if not already specified by user\n"
" - xps_inband=all|no|both: indicates AVC/HEVC/... parameter sets shall be sent inband, out of band, or both\n"
" - nofragdef: indicates fragment defaults should be set in each segment rather than in init segment\n"
"\n"
"The segmenter adds the following properties to the output PIDs:\n"
"- DashMode: identifies VoD (single file with global index) or regular DASH mode used by segmenter\n"
"- DashDur: identifies target DASH segment duration - this can be used to estimate the SIDX size for example\n"
"- LLHLS: identifies LLHLS is used; the multiplexer must send fragment size events back to the dasher, and set `LLHLSFragNum` on the first packet of each fragment\n"
"- SegSync: indicates that fragments/segments must be completely flushed before sending back size events\n"
"- InitBase64: indicates that the base64-encoded init segment must be set in the init segment size event\n"
			)
	.private_size = sizeof(GF_DasherCtx),
	.args = DasherArgs,
	.initialize = dasher_initialize,
	.finalize = dasher_finalize,
	SETCAPS(DasherCaps),
	.flags = GF_FS_REG_REQUIRES_RESOLVER,
	.configure_pid = dasher_configure_pid,
	.process = dasher_process,
	.process_event = dasher_process_event,
	.hint_class_type = GF_FS_CLASS_NETWORK_IO
};


const GF_FilterRegister *dasher_register(GF_FilterSession *session)
{
	return &DasherRegister;
}
#endif // GPAC_DASHER_UNIT_TEST

#else // GPAC_DISABLE_DASHER

const GF_FilterRegister *dasher_register(GF_FilterSession *session)
{
	return NULL;
}

#endif // GPAC_DISABLE_DASHER
