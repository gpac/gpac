#include "tests.h"
#include <gpac/filters.h>
#include <gpac/thread.h>

//the pipe is fed from a second thread
#if !defined(GPAC_DISABLE_PIN) && !defined(GPAC_DISABLE_THREADS) && !defined(WIN32) && !defined(GPAC_CONFIG_EMSCRIPTEN)
#define PIN_STDIN_UT
#include <unistd.h>

//data written to stdin, then a pause before the next write or before closing
typedef struct {
	const char *data;
	u32 size, pause_ms;
} StdinWrite;

static struct {
	int writer;
	const StdinWrite *writes;
	u32 nb_writes;
	u32 received, before_close, first_size;
	u32 closed;
	Bool is_mp4;
	char data[6000];
} stdin_test;

static u32 stdin_ut_write(void *par)
{
	u32 i;
	for (i=0; i<stdin_test.nb_writes; i++) {
		const StdinWrite *w = &stdin_test.writes[i];
		if (write(stdin_test.writer, w->data, w->size) != (ssize_t) w->size) break;
		if (w->pause_ms) gf_sleep(w->pause_ms);
	}
	safe_int_inc(&stdin_test.closed);
	close(stdin_test.writer);
	return 0;
}

static GF_Err stdin_ut_configure(GF_Filter *filter, GF_FilterPid *pid, Bool remove)
{
	GF_FilterEvent evt;
	const GF_PropertyValue *p;
	if (remove) return GF_OK;
	p = gf_filter_pid_get_property(pid, GF_PROP_PID_MIME);
	stdin_test.is_mp4 = (p && p->value.string && !strcmp(p->value.string, "video/mp4")) ? GF_TRUE : GF_FALSE;
	GF_FEVT_INIT(evt, GF_FEVT_PLAY, pid);
	gf_filter_pid_send_event(pid, &evt);
	return GF_OK;
}

static GF_Err stdin_ut_process(GF_Filter *filter)
{
	u32 size;
	GF_FilterPid *pid = gf_filter_get_ipid(filter, 0);
	GF_FilterPacket *pck = pid ? gf_filter_pid_get_packet(pid) : NULL;
	if (!pck) return (pid && gf_filter_pid_is_eos(pid)) ? GF_EOS : GF_OK;

	const u8 *data = gf_filter_pck_get_data(pck, &size);
	if (stdin_test.received + size <= sizeof(stdin_test.data))
		memcpy(stdin_test.data + stdin_test.received, data, size);
	if (!stdin_test.received) stdin_test.first_size = size;
	stdin_test.received += size;
	if (!safe_int_add(&stdin_test.closed, 0))
		stdin_test.before_close += size;
	gf_filter_pid_drop_packet(pid);
	return GF_OK;
}

static const GF_FilterCapability stdin_ut_caps[] = {
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE)
};
static const GF_FilterRegister stdin_ut_sink = {
	.name = "stdin_ut_sink", SETCAPS(stdin_ut_caps),
	.configure_pid = stdin_ut_configure, .process = stdin_ut_process
};

static void stdin_ut_session(const char *source, const StdinWrite *writes, u32 nb_writes, const char *expected, u32 expected_size)
{
	int fds[2], saved = dup(STDIN_FILENO);
	GF_Err e;
	GF_Filter *src, *sink;
	GF_Thread *th = gf_th_new("stdin_ut");
	GF_FilterSession *session = gf_fs_new(0, GF_FS_SCHEDULER_LOCK_FREE, 0, NULL);

	memset(&stdin_test, 0, sizeof(stdin_test));
	assert_equal(pipe(fds), 0, "%d");
	//the read end may already be stdin if stdin was closed
	if (fds[0] != STDIN_FILENO) {
		dup2(fds[0], STDIN_FILENO);
		close(fds[0]);
	}
	stdin_test.writer = fds[1];
	stdin_test.writes = writes;
	stdin_test.nb_writes = nb_writes;

	gf_fs_add_filter_register(session, &stdin_ut_sink);
	src = gf_fs_load_source(session, source, NULL, NULL, &e);
	assert_equal(e, GF_OK, "%d");
	sink = gf_fs_load_filter(session, "stdin_ut_sink", &e);
	assert_equal(e, GF_OK, "%d");
	assert_equal(gf_filter_set_source(sink, src, NULL), GF_OK, "%d");
	gf_th_run(th, stdin_ut_write, NULL);
	gf_fs_run(session);
	gf_fs_del(session);
	gf_th_del(th);

	if (saved >= 0) {
		dup2(saved, STDIN_FILENO);
		close(saved);
	} else {
		close(STDIN_FILENO);
	}
	clearerr(stdin);
	assert_equal(stdin_test.received, expected_size, "%u");
	assert_equal_mem(stdin_test.data, expected, expected_size);
}
#endif

//data shorter than the block size is sent while the other end of the pipe is still open
unittest(pin_stdin_sends_available_data)
{
#ifdef PIN_STDIN_UT
	const StdinWrite w[] = { {"0123456789", 10, 1000} };
	stdin_ut_session("-:mime=application/x-ut", w, 1, "0123456789", 10);
	assert_equal(stdin_test.before_close, 10, "%u");
	stdin_ut_session("-:mime=application/x-ut:blk", w, 1, "0123456789", 10);
	assert_equal(stdin_test.before_close, 10, "%u");
	//with a buffer over 8192 bytes the filter reads again before sending
	stdin_ut_session("-:mime=application/x-ut:block_size=20000", w, 1, "0123456789", 10);
	assert_equal(stdin_test.before_close, 10, "%u");
#endif
}

//the first data is collected for format probing, and sent without waiting for a full block or for the end
unittest(pin_stdin_collects_first_data)
{
#ifdef PIN_STDIN_UT
	const char ftyp[] = "\0\0\0\x14" "ftypisom" "\0\0\0\0" "isom";
#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_MP4DMX)
	const StdinWrite w[] = { {ftyp, 4, 50}, {ftyp+4, 8, 50}, {ftyp+12, 8, 2000} };
	stdin_ut_session("-:ext=mp4", w, 3, ftyp, 20);
	assert_equal(stdin_test.before_close, 20, "%u");
	assert_equal(stdin_test.first_size, 20, "%u");
	assert_true(stdin_test.is_mp4);
#endif
	//a possible start of a marker is collected as well
	const StdinWrite w2[] = { {"0123G", 5, 50}, {"56789", 5, 0} };
	stdin_ut_session("-:ext=raw:marker", w2, 2, "0123G56789", 10);
	assert_equal(stdin_test.first_size, 10, "%u");
#endif
}

//data following a marker is sent when the input ends, including a possible start of a marker
unittest(pin_stdin_marker_at_end)
{
#ifdef PIN_STDIN_UT
	char in[5000], out[4992];
	memset(in, 'x', sizeof(in));
	memcpy(in+1000, "GPACPIF\n", 8);
	in[4999] = 'G';
	memcpy(out, in, 1000);
	memcpy(out+1000, in+1008, 3992);
	const StdinWrite w[] = { {in, 5000, 0} };
	stdin_ut_session("-:mime=application/x-ut:marker", w, 1, out, 4992);
#endif
}

//small writes keep the input active also when the filter reads again before sending
unittest(pin_stdin_small_writes_no_timeout)
{
#ifdef PIN_STDIN_UT
	const StdinWrite w[] = { {"01", 2, 300}, {"23", 2, 300}, {"45", 2, 300}, {"67", 2, 300}, {"89", 2, 300} };
	stdin_ut_session("-:mime=application/x-ut:block_size=20000:timeout=1000", w, 5, "0123456789", 10);
#endif
}

//the timeout ends the input also while a possible start of a marker is held, and the held data is sent
unittest(pin_stdin_timeout_sends_held_data)
{
#ifdef PIN_STDIN_UT
	const StdinWrite w[] = { {"0123456789GPA", 13, 3000} };
	stdin_ut_session("-:mime=application/x-ut:marker:timeout=500", w, 1, "0123456789GPA", 13);
	assert_equal(stdin_test.before_close, 13, "%u");
#endif
}
