#include "tests.h"
#include <gpac/filters.h>
#include <gpac/thread.h>

#if !defined(GPAC_DISABLE_PIN) && !defined(WIN32) && !defined(GPAC_CONFIG_EMSCRIPTEN)
#include <unistd.h>

#define STDIN_UT_DATA "0123456789"

static struct {
	int writer;
	u32 received, before_close;
	volatile u32 closed;
	char data[64];
} stdin_test;

//keeps the pipe open for a second after the data was written, then closes it
static u32 stdin_ut_close(void *par)
{
	gf_sleep(1000);
	stdin_test.closed = 1;
	close(stdin_test.writer);
	return 0;
}

static GF_Err stdin_ut_configure(GF_Filter *filter, GF_FilterPid *pid, Bool remove)
{
	GF_FilterEvent evt;
	if (remove) return GF_OK;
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
	stdin_test.received += size;
	if (!stdin_test.closed)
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

static void stdin_ut_session(const char *source)
{
	int fds[2], saved = dup(STDIN_FILENO);
	u32 size = (u32) strlen(STDIN_UT_DATA);
	GF_Err e;
	GF_Filter *src, *sink;
	GF_Thread *th = gf_th_new("stdin_ut");
	GF_FilterSession *session = gf_fs_new(0, GF_FS_SCHEDULER_LOCK_FREE, 0, NULL);

	memset(&stdin_test, 0, sizeof(stdin_test));
	assert_equal(pipe(fds), 0, "%d");
	dup2(fds[0], STDIN_FILENO);
	close(fds[0]);
	stdin_test.writer = fds[1];
	assert_equal((u32) write(fds[1], STDIN_UT_DATA, size), size, "%u");

	gf_fs_add_filter_register(session, &stdin_ut_sink);
	src = gf_fs_load_source(session, source, NULL, NULL, &e);
	assert_equal(e, GF_OK, "%d");
	sink = gf_fs_load_filter(session, "stdin_ut_sink", &e);
	assert_equal(e, GF_OK, "%d");
	assert_equal(gf_filter_set_source(sink, src, NULL), GF_OK, "%d");
	gf_th_run(th, stdin_ut_close, NULL);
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
	assert_equal(stdin_test.received, size, "%u");
	assert_equal_mem(stdin_test.data, STDIN_UT_DATA, size);
}
#endif

//data shorter than the block size is sent while the other end of the pipe is still open
unittest(pin_stdin_sends_available_data)
{
#if !defined(GPAC_DISABLE_PIN) && !defined(WIN32) && !defined(GPAC_CONFIG_EMSCRIPTEN)
	stdin_ut_session("-:ext=raw");
	assert_equal(stdin_test.before_close, stdin_test.received, "%u");
	stdin_ut_session("-:ext=raw:blk");
	assert_equal(stdin_test.before_close, stdin_test.received, "%u");
	//with a buffer over 8192 bytes the filter reads again before sending
	stdin_ut_session("-:ext=raw:block_size=20000");
	assert_equal(stdin_test.before_close, stdin_test.received, "%u");
#endif
}
