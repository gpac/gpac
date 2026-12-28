#include "tests.h"

#ifndef GPAC_DISABLE_INSPECT

#include "../inspect.c"

//flags of the tmcd sample description
enum {
	TMCD_DROP = 1,
	TMCD_NEG = 1<<2,
	TMCD_COUNTER = 1<<3
};

//a whole day takes minutes with --enable-sanitizer, and drop-frame repeats every 10 minutes
#ifdef ASAN_ENABLED
#define TMCD_TEST_HOURS	1
#else
#define TMCD_TEST_HOURS	24
#endif

static char tmcd_test_label[100];

static const char *tmcd_test_format(u32 value, u32 flags, u32 fps_num, u32 fps_den, u32 fpt)
{
	u8 data[4];
	data[0] = (u8) (value>>24);
	data[1] = (u8) (value>>16);
	data[2] = (u8) (value>>8);
	data[3] = (u8) value;
	gf_inspect_format_timecode(data, 4, flags, fps_num, fps_den, fpt, tmcd_test_label);
	return tmcd_test_label;
}

static void tmcd_test_set_digits(char *str, u32 val)
{
	str[0] = '0' + val/10;
	str[1] = '0' + val%10;
}

//compare each frame to labels counted one by one, without any formula. Returns the number of frames
static u32 tmcd_test_drop_frame(u32 fps_num, u32 fps_den, u32 fpt, u32 nb_skipped)
{
	u32 h, m, s, f, frame=0;
	char expected[] = "hh:mm:ss;ff";
	for (h=0; h<TMCD_TEST_HOURS; h++) {
		tmcd_test_set_digits(expected, h);
		for (m=0; m<60; m++) {
			tmcd_test_set_digits(expected+3, m);
			for (s=0; s<60; s++) {
				tmcd_test_set_digits(expected+6, s);
				for (f = (!s && (m%10)) ? nb_skipped : 0; f<fpt; f++) {
					tmcd_test_set_digits(expected+9, f);
					//only assert on mismatch, millions of checks would hide the other ones in the summary
					if (strcmp(tmcd_test_format(frame, TMCD_DROP, fps_num, fps_den, fpt), expected)) {
						printf("\nframe %u at %u frames per tick", frame, fpt);
						assert_equal_str(tmcd_test_label, expected);
					}
					frame++;
				}
			}
		}
	}
	return frame;
}

unittest(inspect_tmcd_drop_frame_30)
{
	//01:00:00;00 is frame 107892
	assert_equal(tmcd_test_drop_frame(30000, 1001, 30, 2), TMCD_TEST_HOURS*107892U, "%u");
}

unittest(inspect_tmcd_drop_frame_60)
{
	assert_equal(tmcd_test_drop_frame(60000, 1001, 60, 4), TMCD_TEST_HOURS*215784U, "%u");
}

unittest(inspect_tmcd_frame_number)
{
	//0x00000708 is also a valid packed 00:00:07:08
	assert_equal_str(tmcd_test_format(1800, 0, 30000, 1001, 30), "00:01:00:00");
	assert_equal_str(tmcd_test_format(1800, TMCD_DROP, 30000, 1001, 30), "00:01:00;02");
	assert_equal_str(tmcd_test_format(1500, 0, 25, 1, 25), "00:01:00:00");
	assert_equal_str(tmcd_test_format(86400, 0, 24000, 1001, 24), "01:00:00:00");
	assert_equal_str(tmcd_test_format(107999, 0, 30000, 1001, 30), "00:59:59:29");
	assert_equal_str(tmcd_test_format(108000, 0, 30000, 1001, 30), "01:00:00:00");
	assert_equal_str(tmcd_test_format(5183999, 0, 60, 1, 60), "23:59:59:59");

	//drop-frame is only defined for multiples of 30
	assert_equal_str(tmcd_test_format(90000, TMCD_DROP, 25, 1, 25), "01:00:00;00");
}

unittest(inspect_tmcd_negative)
{
	assert_equal_str(tmcd_test_format((u32) -1, TMCD_NEG, 25, 1, 25), "-00:00:00:01");
	assert_equal_str(tmcd_test_format((u32) -1800, TMCD_NEG|TMCD_DROP, 30000, 1001, 30), "-00:01:00;02");
	assert_equal_str(tmcd_test_format(1800, TMCD_NEG, 30000, 1001, 30), "00:01:00:00");
}

unittest(inspect_tmcd_counter)
{
	//the sample is a number of ticks
	assert_equal_str(tmcd_test_format(60, TMCD_COUNTER, 30000, 1001, 30), "00:01:00:00");
	assert_equal_str(tmcd_test_format(1800, TMCD_COUNTER, 30, 1, 1), "00:30:00:00");
	assert_equal_str(tmcd_test_format(60, TMCD_COUNTER|TMCD_DROP, 30000, 1001, 30), "00:01:00;02");
	assert_equal_str(tmcd_test_format(3599, TMCD_COUNTER|TMCD_DROP, 60000, 1001, 60), "01:00:02;36");
	assert_equal_str(tmcd_test_format(1800, TMCD_COUNTER|TMCD_DROP, 30000, 1001, 30), "00:30:01;24");
}

unittest(inspect_tmcd_fftmcd)
{
	//the option reads the same sample as a frame number
	const u8 data[4] = {0, 0, 0x07, 0x08};
	inspect_format_tmcd_internal(data, 4, TMCD_COUNTER|TMCD_DROP, 30000, 1001, 30, tmcd_test_label, NULL, GF_TRUE, NULL);
	assert_equal_str(tmcd_test_label, "00:01:00;02");
}

#else
unittest_disabled(inspect_tmcd_drop_frame_30, "inspect filter disabled")
unittest_disabled(inspect_tmcd_drop_frame_60, "inspect filter disabled")
unittest_disabled(inspect_tmcd_frame_number, "inspect filter disabled")
unittest_disabled(inspect_tmcd_negative, "inspect filter disabled")
unittest_disabled(inspect_tmcd_counter, "inspect filter disabled")
unittest_disabled(inspect_tmcd_fftmcd, "inspect filter disabled")
#endif // GPAC_DISABLE_INSPECT
