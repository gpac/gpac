#include "tests.h"
#include <gpac/filters.h>

//the test runs file input, the PCM reframer, the dasher, the MP4 muxer and file output
#if !defined(GPAC_DISABLE_DASHER) && !defined(GPAC_DISABLE_ISOM_WRITE) && !defined(GPAC_DISABLE_ISOM_FRAGMENTS) \
	&& !defined(GPAC_DISABLE_FIN) && !defined(GPAC_DISABLE_FOUT) && !defined(GPAC_DISABLE_RFPCM) && !defined(GPAC_DISABLE_MP4MX)

/* Regression test for #4208: a live session saved with the state option, then the dmode=dynlast call that turns its
manifest static. When the previous session ended its period (the input reached its end), no period is open after the
context reload, and the dasher crashed updating its duration. The final manifest must be static and keep the saved
duration and segment timeline. A session stopped with subdur (period still open) is the control. */

#define UT_DL_DIR "ut-dasher-dynlast"
#define UT_DL_WAV UT_DL_DIR "/silence.wav"
#define UT_DL_MPD UT_DL_DIR "/live.mpd"
#define UT_DL_STATE UT_DL_DIR "/state.xml"

static GF_Err dl_run(const char *src, const char *dst)
{
	GF_Err e = GF_OK;
	GF_FilterSession *fs = gf_fs_new_defaults(0);
	if (!fs) return GF_OUT_OF_MEM;
	GF_Filter *f_src = gf_fs_load_source(fs, src, NULL, NULL, &e);
	GF_Filter *f_dst = e ? NULL : gf_fs_load_destination(fs, dst, NULL, NULL, &e);
	if (!e) e = gf_filter_set_source(f_dst, f_src, NULL);
	if (!e) {
		e = gf_fs_run(fs);
		if (e == GF_EOS) e = GF_OK;
	}
	if (!e) e = gf_fs_get_last_connect_error(fs);
	if (!e) e = gf_fs_get_last_process_error(fs);
	gf_fs_del(fs);
	return e;
}

/* 6 s of silence, 8 kHz mono 16-bit PCM */
static void dl_write_wav(const char *path)
{
	u32 nb_bytes = 8000 * 2 * 6;
	u8 hdr[44] = {'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 1,0,
		0x40,0x1F,0,0, 0x80,0x3E,0,0, 2,0, 16,0, 'd','a','t','a', 0,0,0,0};
	u8 zero[1600] = {0};
	u32 i, riff = 36 + nb_bytes;
	FILE *f;
	for (i=0; i<4; i++) {
		hdr[4+i] = (riff >> (8*i)) & 0xFF;
		hdr[40+i] = (nb_bytes >> (8*i)) & 0xFF;
	}
	f = gf_fopen(path, "wb");
	if (!f) return;
	gf_fwrite(hdr, 44, f);
	for (i=0; i<nb_bytes/sizeof(zero); i++) gf_fwrite(zero, sizeof(zero), f);
	gf_fclose(f);
}

/* value of the first att="..." in the file, or NULL */
static char *dl_get_att(const char *path, const char *att)
{
	u8 *data = NULL;
	u32 size = 0;
	char *res = NULL, *start, *end;
	if (gf_file_load_data(path, &data, &size) != GF_OK) return NULL;
	start = strstr((char *) data, att);
	if (start) {
		start += strlen(att);
		end = strchr(start, '"');
		if (end) {
			end[0] = 0;
			res = gf_strdup(start);
		}
	}
	gf_free(data);
	return res;
}

/* all SegmentTimeline entries of the file (<S .../> elements, in order), or NULL */
static char *dl_timeline(const char *path)
{
	u8 *data = NULL;
	u32 size = 0;
	char *res = NULL, *p, *end;
	if (gf_file_load_data(path, &data, &size) != GF_OK) return NULL;
	p = (char *) data;
	while ((p = strstr(p, "<S "))) {
		end = strstr(p, "/>");
		if (!end) break;
		end[2] = 0;
		gf_dynstrcat(&res, p, NULL);
		p = end + 3;
		if (p > (char *) data + size) break;
	}
	gf_free(data);
	return res;
}

static void dl_free(void *ptr)
{
	gf_free(ptr);
}

static void dl_remove_dir(void *unused)
{
	gf_dir_cleanup(UT_DL_DIR);
	gf_rmdir(UT_DL_DIR);
}

/* freed when the test ends, also when an assertion aborts it */
static char *dl_keep(char *str)
{
	if (str) test_defer(dl_free, str);
	return str;
}

static void dl_session(Bool open_period)
{
	char dst[GF_MAX_PATH];
	char *state_dur, *state_tl, *mpd_type, *mpd_dur, *mpd_tl;
	GF_Err e;
	const char *opts = open_period ? ":subdur=2" : "";

	dl_remove_dir(NULL);
	e = gf_mkdir(UT_DL_DIR);
	assert_equal(e, GF_OK, "%d");
	/* removed when the test ends, also when an assertion aborts it */
	test_defer(dl_remove_dir, NULL);
	dl_write_wav(UT_DL_WAV);

	/* the live session, run to the end of the input (or stopped after 2 s for the control) */
	sprintf(dst, UT_DL_MPD ":dmode=dynamic:segdur=2:stl:profile=live:state=" UT_DL_STATE "%s", opts);
	e = dl_run(UT_DL_WAV, dst);
	assert_equal(e, GF_OK, "%d");
	state_dur = dl_keep(dl_get_att(UT_DL_STATE, "mediaPresentationDuration=\""));
	state_tl = dl_keep(dl_timeline(UT_DL_STATE));
	assert_not_null(state_tl);
	if (!open_period) assert_not_null(state_dur);

	/* the call that ends the live session */
	sprintf(dst, UT_DL_MPD ":dmode=dynlast:segdur=2:stl:profile=live:state=" UT_DL_STATE "%s", opts);
	e = dl_run(UT_DL_WAV, dst);
	assert_equal(e, GF_OK, "%d");

	mpd_type = dl_keep(dl_get_att(UT_DL_MPD, "type=\""));
	mpd_dur = dl_keep(dl_get_att(UT_DL_MPD, "mediaPresentationDuration=\""));
	mpd_tl = dl_keep(dl_timeline(UT_DL_MPD));
	assert_not_null(mpd_type);
	assert_equal_str(mpd_type, "static");
	assert_not_null(mpd_dur);
	/* the saved duration is kept when the period was closed */
	if (!open_period) assert_equal_str(mpd_dur, state_dur);
	/* the saved timeline entries are kept, values included */
	assert_not_null(mpd_tl);
	assert_equal_str(mpd_tl, state_tl);
}

unittest(dasher_dynlast_reload_closed_period)
{
	dl_session(GF_FALSE);
}

unittest(dasher_dynlast_reload_open_period)
{
	dl_session(GF_TRUE);
}

#else

unittest_disabled(dasher_dynlast_reload_closed_period, "file input or output, PCM reframer, DASH segmenter or MP4 fragment muxer disabled")
unittest_disabled(dasher_dynlast_reload_open_period, "file input or output, PCM reframer, DASH segmenter or MP4 fragment muxer disabled")

#endif
