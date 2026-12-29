#include "tests.h"
#include <gpac/filters.h>
#include <gpac/constants.h>

#if !defined(GPAC_DISABLE_ISOM_WRITE) && !defined(GPAC_DISABLE_MP4MX) && !defined(GPAC_DISABLE_ISOM_FRAGMENTS)

//a source with a video PID that has no decoder configuration at first, and optionally a complete audio PID
#define UT_MP4MX_NB_AUDIO	10
#define UT_MP4MX_NB_VIDEO	4
enum
{
	//the PID ends without packet nor configuration
	UT_MP4MX_VIDEO_ENDS = 0,
	//the PID sends packets and never gets a configuration
	UT_MP4MX_VIDEO_NO_CONFIG,
	//the PID gets its configuration after two packets
	UT_MP4MX_VIDEO_LATE_CONFIG,
	//same, the first two packets are sent alone and the muxer runs before the next ones
	UT_MP4MX_VIDEO_LATE_CONFIG_CALL,
};
static struct
{
	GF_FilterPid *video, *audio;
	Bool with_audio, video_done, timeout;
	u32 video_mode, nb_calls, nb_sent, nb_bytes, nb_tracks, nb_video;
	u8 audio_data[100];
} ut_mp4mx;

static GF_Err ut_mp4mx_source_init(GF_Filter *filter)
{
	static const u8 aac_dsi[] = { 0x11, 0x90 };
	ut_mp4mx.video = gf_filter_pid_new(filter);
	gf_filter_pid_set_property(ut_mp4mx.video, GF_PROP_PID_ID, &PROP_UINT(1));
	gf_filter_pid_set_property(ut_mp4mx.video, GF_PROP_PID_STREAM_TYPE, &PROP_UINT(GF_STREAM_VISUAL));
	gf_filter_pid_set_property(ut_mp4mx.video, GF_PROP_PID_CODECID, &PROP_UINT(GF_CODECID_AVC));
	gf_filter_pid_set_property(ut_mp4mx.video, GF_PROP_PID_TIMESCALE, &PROP_UINT(90000));

	if (ut_mp4mx.with_audio) {
		ut_mp4mx.audio = gf_filter_pid_new(filter);
		gf_filter_pid_set_property(ut_mp4mx.audio, GF_PROP_PID_ID, &PROP_UINT(2));
		gf_filter_pid_set_property(ut_mp4mx.audio, GF_PROP_PID_STREAM_TYPE, &PROP_UINT(GF_STREAM_AUDIO));
		gf_filter_pid_set_property(ut_mp4mx.audio, GF_PROP_PID_CODECID, &PROP_UINT(GF_CODECID_AAC_MPEG4));
		gf_filter_pid_set_property(ut_mp4mx.audio, GF_PROP_PID_TIMESCALE, &PROP_UINT(48000));
		gf_filter_pid_set_property(ut_mp4mx.audio, GF_PROP_PID_SAMPLE_RATE, &PROP_UINT(48000));
		gf_filter_pid_set_property(ut_mp4mx.audio, GF_PROP_PID_NUM_CHANNELS, &PROP_UINT(2));
		gf_filter_pid_set_property(ut_mp4mx.audio, GF_PROP_PID_DECODER_CONFIG, &PROP_DATA((u8 *) aac_dsi, sizeof(aac_dsi)));
	}
	gf_filter_post_process_task(filter);
	return GF_OK;
}

static const u8 ut_mp4mx_nal[] = { 0x00, 0x00, 0x00, 0x02, 0x65, 0x88 };

static GF_Err ut_mp4mx_send_video(u32 first, u32 last)
{
	static const u8 avc_dsi[] = { 0x01, 0x42, 0xC0, 0x1E, 0xFF, 0xE1, 0x00, 0x0A, 0x67, 0x42, 0xC0, 0x1E, 0xD9, 0x00, 0xA0, 0x47,
		0xFE, 0xC8, 0x01, 0x00, 0x04, 0x68, 0xCE, 0x3C, 0x80 };
	u32 i;
	for (i=first; i<last; i++) {
		u8 *data;
		GF_FilterPacket *pck;
		if ((i==2) && (ut_mp4mx.video_mode >= UT_MP4MX_VIDEO_LATE_CONFIG))
			gf_filter_pid_set_property(ut_mp4mx.video, GF_PROP_PID_DECODER_CONFIG, &PROP_DATA((u8 *) avc_dsi, sizeof(avc_dsi)));
		pck = gf_filter_pck_new_alloc(ut_mp4mx.video, sizeof(ut_mp4mx_nal), &data);
		if (!pck) return GF_OUT_OF_MEM;
		memcpy(data, ut_mp4mx_nal, sizeof(ut_mp4mx_nal));
		gf_filter_pck_set_framing(pck, GF_TRUE, GF_TRUE);
		gf_filter_pck_set_dts(pck, 3600 * i);
		gf_filter_pck_set_cts(pck, 3600 * i);
		gf_filter_pck_set_duration(pck, 3600);
		gf_filter_pck_set_sap(pck, GF_FILTER_SAP_1);
		gf_filter_pck_send(pck);
	}
	return GF_OK;
}

static void ut_mp4mx_audio_release(GF_Filter *filter, GF_FilterPid *pid, GF_FilterPacket *pck)
{
}

static GF_Err ut_mp4mx_source_process(GF_Filter *filter)
{
	if (ut_mp4mx.video_mode == UT_MP4MX_VIDEO_LATE_CONFIG_CALL) {
		if (!ut_mp4mx.nb_calls) {
			ut_mp4mx.nb_calls++;
			//let the muxer run
			gf_filter_ask_rt_reschedule(filter, 50000);
			return ut_mp4mx_send_video(0, 2);
		}
	}
	if (!ut_mp4mx.video_done) {
		ut_mp4mx.video_done = GF_TRUE;
		if (ut_mp4mx.video_mode != UT_MP4MX_VIDEO_ENDS) {
			GF_Err e = ut_mp4mx_send_video((ut_mp4mx.video_mode == UT_MP4MX_VIDEO_LATE_CONFIG_CALL) ? 2 : 0, UT_MP4MX_NB_VIDEO);
			if (e) return e;
		}
		gf_filter_pid_set_eos(ut_mp4mx.video);
	}
	while (ut_mp4mx.with_audio && (ut_mp4mx.nb_sent < UT_MP4MX_NB_AUDIO)) {
		//with packets using the memory of the source, the muxer does not wait 10 seconds for the missing configuration
		GF_FilterPacket *pck = gf_filter_pck_new_shared(ut_mp4mx.audio, ut_mp4mx.audio_data, sizeof(ut_mp4mx.audio_data), ut_mp4mx_audio_release);
		if (!pck) return GF_OUT_OF_MEM;
		gf_filter_pck_set_framing(pck, GF_TRUE, GF_TRUE);
		gf_filter_pck_set_dts(pck, 1024 * ut_mp4mx.nb_sent);
		gf_filter_pck_set_cts(pck, 1024 * ut_mp4mx.nb_sent);
		gf_filter_pck_set_duration(pck, 1024);
		gf_filter_pck_set_sap(pck, GF_FILTER_SAP_1);
		gf_filter_pck_send(pck);
		ut_mp4mx.nb_sent++;
	}
	if (ut_mp4mx.with_audio) gf_filter_pid_set_eos(ut_mp4mx.audio);
	return GF_EOS;
}

static GF_Err ut_mp4mx_sink_configure(GF_Filter *filter, GF_FilterPid *pid, Bool is_remove)
{
	GF_FilterEvent evt;
	if (is_remove) return GF_OK;
	GF_FEVT_INIT(evt, GF_FEVT_PLAY, pid);
	gf_filter_pid_send_event(pid, &evt);
	return GF_OK;
}

static GF_Err ut_mp4mx_sink_process(GF_Filter *filter)
{
	u32 i, size;
	const u8 *data;
	GF_FilterPid *pid = gf_filter_get_ipid(filter, 0);
	GF_FilterPacket *pck;
	if (!pid) return GF_EOS;
	while ((pck = gf_filter_pid_get_packet(pid))) {
		data = gf_filter_pck_get_data(pck, &size);
		ut_mp4mx.nb_bytes += size;
		for (i=0; i+4<=size; i++) {
			if (!memcmp(data+i, "trak", 4)) ut_mp4mx.nb_tracks++;
			if ((i+sizeof(ut_mp4mx_nal)<=size) && !memcmp(data+i, ut_mp4mx_nal, sizeof(ut_mp4mx_nal))) ut_mp4mx.nb_video++;
		}
		gf_filter_pid_drop_packet(pid);
	}
	return gf_filter_pid_is_eos(pid) ? GF_EOS : GF_OK;
}

static const GF_FilterCapability ut_mp4mx_source_caps[] = {
	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_CODECID, GF_CODECID_AVC),
	{0},
	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_AUDIO),
	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_CODECID, GF_CODECID_AAC_MPEG4),
};
static const GF_FilterCapability ut_mp4mx_sink_caps[] = {
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
};

static const GF_FilterRegister ut_mp4mx_source = {
	.name = "mp4mx_ut_source",
	.initialize = ut_mp4mx_source_init,
	.process = ut_mp4mx_source_process,
	SETCAPS(ut_mp4mx_source_caps)
};
static const GF_FilterRegister ut_mp4mx_sink = {
	.name = "mp4mx_ut_sink",
	.configure_pid = ut_mp4mx_sink_configure,
	.process = ut_mp4mx_sink_process,
	SETCAPS(ut_mp4mx_sink_caps)
};

//stops the session if it does not end by itself
static Bool ut_mp4mx_watchdog(GF_FilterSession *session, void *udta, u32 *reschedule_ms)
{
	u64 *deadline = udta;
	if (gf_fs_is_last_task(session)) return GF_FALSE;
	if (gf_sys_clock_high_res() < *deadline) {
		*reschedule_ms = 10;
		return GF_TRUE;
	}
	ut_mp4mx.timeout = GF_TRUE;
	gf_fs_abort(session, GF_FS_FLUSH_NONE);
	return GF_FALSE;
}

static void test_mp4mx_pid_without_config(const char *mux_args, u32 video_mode, Bool with_audio, u32 nb_tracks, u32 nb_video)
{
	GF_Err e;
	GF_Filter *source, *mux, *sink;
	u64 deadline;
	GF_FilterSession *session = gf_fs_new(0, GF_FS_SCHEDULER_LOCK_FREE, 0, NULL);
	assert_true(session != NULL);
	memset(&ut_mp4mx, 0, sizeof(ut_mp4mx));
	memset(ut_mp4mx.audio_data, 0x21, sizeof(ut_mp4mx.audio_data));
	ut_mp4mx.with_audio = with_audio;
	ut_mp4mx.video_mode = video_mode;
	gf_fs_add_filter_register(session, &ut_mp4mx_source);
	gf_fs_add_filter_register(session, &ut_mp4mx_sink);
	source = gf_fs_load_filter(session, "mp4mx_ut_source", &e);
	assert_equal(e, GF_OK, "%d");
	mux = gf_fs_load_filter(session, mux_args, &e);
	assert_equal(e, GF_OK, "%d");
	sink = gf_fs_load_filter(session, "mp4mx_ut_sink", &e);
	assert_equal(e, GF_OK, "%d");
	assert_equal(gf_filter_set_source(mux, source, NULL), GF_OK, "%d");
	assert_equal(gf_filter_set_source(sink, mux, NULL), GF_OK, "%d");

	deadline = gf_sys_clock_high_res() + 5000000;
	gf_fs_post_user_task(session, ut_mp4mx_watchdog, &deadline, "mp4mx_ut_watchdog");
	gf_fs_run(session);
	assert_false(ut_mp4mx.timeout);
	assert_equal(ut_mp4mx.nb_tracks, nb_tracks, "%u");
	assert_equal(ut_mp4mx.nb_video, nb_video, "%u");
	//the audio is written, nothing is written if there is no track
	if (with_audio) assert_true(ut_mp4mx.nb_bytes > 100*UT_MP4MX_NB_AUDIO);
	else if (!nb_tracks) assert_equal(ut_mp4mx.nb_bytes, 0, "%u");
	gf_fs_del(session);
}

unittest(mp4mx_frag_pid_ends_without_config)
{
	test_mp4mx_pid_without_config("mp4mx:store=frag", UT_MP4MX_VIDEO_ENDS, GF_TRUE, 1, 0);
	test_mp4mx_pid_without_config("mp4mx:store=frag", UT_MP4MX_VIDEO_ENDS, GF_FALSE, 0, 0);
}

unittest(mp4mx_frag_pid_without_config)
{
	test_mp4mx_pid_without_config("mp4mx:store=frag", UT_MP4MX_VIDEO_NO_CONFIG, GF_TRUE, 1, 0);
}

unittest(mp4mx_frag_pid_late_config)
{
	test_mp4mx_pid_without_config("mp4mx:store=frag", UT_MP4MX_VIDEO_LATE_CONFIG, GF_TRUE, 2, UT_MP4MX_NB_VIDEO-2);
}

//without tsalign the muxer does not wait for the configurations before setting up the movie
unittest(mp4mx_frag_pid_late_config_next_call)
{
	test_mp4mx_pid_without_config("mp4mx:store=frag:tsalign=false", UT_MP4MX_VIDEO_LATE_CONFIG_CALL, GF_TRUE, 2, UT_MP4MX_NB_VIDEO-2);
	test_mp4mx_pid_without_config("mp4mx:store=frag:tsalign=false", UT_MP4MX_VIDEO_LATE_CONFIG_CALL, GF_FALSE, 1, UT_MP4MX_NB_VIDEO-2);
}

#else
unittest_disabled(mp4mx_frag_pid_ends_without_config, "MP4 muxer or fragments disabled")
unittest_disabled(mp4mx_frag_pid_without_config, "MP4 muxer or fragments disabled")
unittest_disabled(mp4mx_frag_pid_late_config, "MP4 muxer or fragments disabled")
unittest_disabled(mp4mx_frag_pid_late_config_next_call, "MP4 muxer or fragments disabled")
#endif
