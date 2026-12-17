//Tests the -ntp-shift arithmetic of the UTC and NTP clocks. gf_net_set_ntp_shift
//is internal and the CLI parser only runs once per session, so the shift is set
//directly from the implementation.
#include "tests.h"
#include "../os_divers.c"

//commented out as too long for unit tests
#if !defined(GPAC_DISABLE_NETWORK)

//Samples the UTC clock for slightly more than one second and compares it with
//the raw clock plus the shift. Also counts the samples where the sub-second
//addition overflows a second, which is the only case the shift can carry into.
static void check_utc_shift(s64 shift_us, const char *label)
{
	u64 start, wrap_samples = 0, checked = 0, bad = 0, first_us = 0;
	s64 first_err = 0;
	s32 shift_us_rem = (s32) (shift_us % 1000000);

	gf_net_set_ntp_shift(shift_us);
	//sample the (possibly scaled) wall clock, the same one the UTC/NTP clocks use
	start = gf_wall_clock_us();

	while ((gf_wall_clock_us() - start) < 1100000) {
		u64 now = gf_wall_clock_us();
		u32 sec = 0, msec = 0;
		s64 got, expected, err;

		gf_utc_time_since_1970(&sec, &msec);
		got = ((s64) sec) * 1000 + msec;
		//expected result of adding the full shift to the same clock reading
		expected = ((s64) now + shift_us) / 1000;
		//the function reads the clock again, so allow a few ms of drift
		err = got - expected;
		checked++;

		//did the microsecond part of now plus the shift cross a second?
		if (shift_us_rem >= 0) {
			if ((now % 1000000) >= (u64) (1000000 - shift_us_rem))
				wrap_samples++;
		} else if ((now % 1000000) < (u64) (-shift_us_rem)) {
			wrap_samples++;
		}

		if (err < -5 || err > 5) {
			//remember where in the second the first failure happened
			if (! bad) {
				first_us = now % 1000000;
				first_err = err;
			}
			bad++;
		}
	}

	//a shift with no sub-second part cannot exercise the carry
	if (shift_us_rem)
		check_true(wrap_samples > 0);

	if (bad) {
		check_true(! bad);
		printf("\n  %s: %llu/%llu samples off by %lld ms (now %% 1s = %llu us, %llu in carry range)",
			label, (unsigned long long) bad, (unsigned long long) checked,
			(long long) (bad ? first_err : 0), (unsigned long long) first_us,
			(unsigned long long) wrap_samples);
	}
}

//The NTP clock applies the same shift through a different code path; it must
//stay consistent with the UTC one.
static void check_ntp_matches_utc(const char *label)
{
	u32 u_sec = 0, u_msec = 0, n_sec = 0, n_frac = 0;
	s64 utc_ms, ntp_ms, diff;

	gf_utc_time_since_1970(&u_sec, &u_msec);
	gf_net_get_ntp(&n_sec, &n_frac);

	utc_ms = ((s64) u_sec) * 1000 + u_msec;
	ntp_ms = ((s64) n_sec - (s64) GF_NTP_SEC_1900_TO_1970) * 1000;
	ntp_ms += ((s64) n_frac) * 1000 / 0xFFFFFFFF;
	diff = utc_ms - ntp_ms;

	if (diff < -5 || diff > 5) {
		check_true(! diff);
		printf("\n  %s: UTC and NTP disagree by %lld ms", label, (long long) diff);
	}
}

unittest(ntp_shift_subsecond_carry)
{
	//run the wall clock at 100x (GF_CLOCK_SPEED_MAX) so each 1.1s sampling
	//window takes ~11ms real time; the +-5ms tolerance is in scaled units and
	//the real drift between the two clock reads stays orders of magnitude below it
	GF_Fraction speed = {100, 1};
	gf_sys_set_clock_speed(&speed);
	gf_sys_scale_wall_clock(GF_TRUE);

	//+/- half a second: the sub-second part wraps over half of every second
	check_utc_shift(500000, "+1/2");
	check_ntp_matches_utc("+1/2");
	check_utc_shift(-500000, "-1/2");
	check_ntp_matches_utc("-1/2");
	//3/4 s wraps over a quarter of every second
	check_utc_shift(750000, "+3/4");
	check_ntp_matches_utc("+3/4");
	//control: a whole second never wraps the sub-second part
	check_utc_shift(1000000, "+1");
	check_ntp_matches_utc("+1");
	//control: no shift at all
	check_utc_shift(0, "0");
	check_ntp_matches_utc("0");

	//leave the clocks unshifted and at nominal speed for the other tests
	gf_net_set_ntp_shift(0);
	gf_sys_scale_wall_clock(GF_FALSE);
	speed.num = 1; speed.den = 1;
	gf_sys_set_clock_speed(&speed);
}

#else
unittest_disabled(ntp_shift_subsecond_carry, "network support disabled")
#endif
