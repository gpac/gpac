#include "tests.h"

#ifndef GPAC_DISABLE_RFFLAC

/* flac_dmx_is_frame_sync is static: include the implementation instead of
exporting it for testing (see unittests/README.md). */
#include "../reframe_flac.c"

unittest(flac_frame_sync_requires_both_bytes)
{
	/* valid FLAC frame sync: 14 sync bits followed by reserved 0 and
	   blocking-strategy bit, i.e. 0xFF 0xF8..0xFB */
	const u8 valid[] = { 0xFF, 0xF8 };
	const u8 valid_var[] = { 0xFF, 0xFB };
	/* garbage matching only one sync byte must resync, not be emitted
	   as a frame (regression: the check used && instead of ||) */
	const u8 junk_first[] = { 0xFF, 0x00 };
	const u8 junk_second[] = { 0x00, 0xF8 };
	const u8 garbage[] = { 0x00, 0x00 };

	assert_true(flac_dmx_is_frame_sync(valid));
	assert_true(flac_dmx_is_frame_sync(valid_var));
	assert_true(!flac_dmx_is_frame_sync(junk_first));
	assert_true(!flac_dmx_is_frame_sync(junk_second));
	assert_true(!flac_dmx_is_frame_sync(garbage));
}

#endif /* GPAC_DISABLE_RFFLAC */
