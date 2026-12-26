#include "tests.h"
#include <gpac/filters.h>

/*
 * Inspect short files and check what is reported for them. The files only hold
 * what is needed to reach the tested code, media payloads are dummy.
 */

static char *inspect_data(const char *name, const u8 *data, u32 size)
{
	char args[200];
	char *output = NULL;
	u64 out_size;
	GF_Err e = GF_OK;
	GF_FilterSession *fs;
	GF_Filter *source, *inspect;
	FILE *f = gf_fopen(name, "wb");
	if (!f) return NULL;
	gf_fwrite(data, size, f);
	gf_fclose(f);

	fs = gf_fs_new_defaults(0);
	source = fs ? gf_fs_load_source(fs, name, NULL, NULL, &e) : NULL;
	inspect = NULL;
	if (source) {
		snprintf(args, sizeof(args), "inspect:deep:analyze=bs:log=%s.xml", name);
		inspect = gf_fs_load_filter(fs, args, &e);
	}
	if (inspect) {
		gf_filter_set_source(inspect, source, NULL);
		//errors are expected for invalid files
		gf_fs_run(fs);
	}
	if (fs) gf_fs_del(fs);
	gf_file_delete(name);

	snprintf(args, sizeof(args), "%s.xml", name);
	f = gf_fopen(args, "rb");
	if (!f) return NULL;
	out_size = gf_fsize(f);
	output = gf_malloc((size_t) out_size + 1);
	if (output) {
		out_size = gf_fread(output, (size_t) out_size, f);
		output[out_size] = 0;
	}
	gf_fclose(f);
	gf_file_delete(args);
	return output;
}

static void free_output(void *data)
{
	gf_free(data);
}

//check for text that must (not) be in the output, NULL if not checked
static void check_inspect(const char *name, const u8 *data, u32 size, const char *expected, const char *unexpected)
{
	char *output = inspect_data(name, data, size);
	assert_not_null(output);
	test_defer(free_output, output);
	if (expected && !strstr(output, expected))
		fprintf(stderr, "%s: \"%s\" not found in:\n%s\n", name, expected, output);
	if (expected) assert_not_null(strstr(output, expected));
	if (unexpected) assert_true(strstr(output, unexpected) == NULL);
}

#define CHECK_INSPECT(_name, _data, _expected, _unexpected) \
	check_inspect(_name, _data, sizeof(_data), _expected, _unexpected)

#ifndef GPAC_DISABLE_AV_PARSERS

unittest(avc_invalid_sps_values)
{
	//cropping larger than the picture
	static const u8 crop[] = {
		0x00,0x00,0x00,0x01,0x67,0x42,0x00,0x1e,0xf4,0xf8,0x57,0xa0,0x00,0x00,0x00,0x01,
		0x68,0xce,0x38,0x80
	};
	//log2_max_frame_num_minus4 is 4294967294
	static const u8 frame_num[] = {
		0x00,0x00,0x00,0x01,0x67,0x42,0x00,0x1e,0x80,0x00,0x00,0x03,0x00,0xff,0xff,0xff,
		0xff,0xd3,0xc8,0x00,0x00,0x00,0x01,0x68,0xce,0x38,0x80
	};
	//log2_max_poc_lsb_minus4 is 4294967294
	static const u8 poc_lsb[] = {
		0x00,0x00,0x00,0x01,0x67,0x42,0x00,0x1e,0xe0,0x00,0x00,0x03,0x00,0x3f,0xff,0xff,
		0xff,0xd3,0xc8,0x00,0x00,0x00,0x01,0x68,0xce,0x38,0x80
	};
	CHECK_INSPECT("ut-crop.264", crop, NULL, "Width=\"4294967272\"");
	CHECK_INSPECT("ut-framenum.264", frame_num, NULL, "Width=\"16\"");
	CHECK_INSPECT("ut-poclsb.264", poc_lsb, NULL, "Width=\"16\"");
}

unittest(hevc_invalid_poc_lsb_size)
{
	//log2_max_pic_order_cnt_lsb_minus4 is 252
	static const u8 hevc[] = {
		0x00,0x00,0x00,0x01,0x40,0x01,0x00,0x00,0xff,0xff,0x01,0x00,0x00,0x03,0x00,0x00,
		0x03,0x00,0x00,0x03,0x00,0x00,0x03,0x00,0x00,0x03,0x00,0x70,0x24,0x00,0x00,0x00,
		0x01,0x42,0x01,0x00,0x01,0x00,0x00,0x03,0x00,0x00,0x03,0x00,0x00,0x03,0x00,0x00,
		0x03,0x00,0x00,0x03,0x00,0xa0,0x80,0x41,0x80,0xfd,0x7f,0xc2,0x08,0x00,0x00,0x00,
		0x01,0x44,0x01,0xc0,0x71,0x80,0x12
	};
	CHECK_INSPECT("ut-poclsb.hvc", hevc, NULL, "Width=\"15\"");
}

#else
unittest_disabled(avc_invalid_sps_values, "AV parsers disabled")
unittest_disabled(hevc_invalid_poc_lsb_size, "AV parsers disabled")
#endif //GPAC_DISABLE_AV_PARSERS
