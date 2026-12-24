#include "tests.h"
#include <gpac/filters.h>

static void media_test_write(const char *path, const u8 *data, u32 size)
{
	FILE *f = gf_fopen(path, "wb");
	if (!f) return;
	gf_fwrite(data, size, f);
	gf_fclose(f);
}

static GF_Err media_test_inspect(const char *src, const char *output)
{
	char args[256];
	GF_Err e = GF_OK;
	GF_FilterSession *fs = gf_fs_new_defaults(0);
	GF_Filter *source, *inspect;
	if (!fs) return GF_OUT_OF_MEM;
	source = gf_fs_load_source(fs, src, NULL, NULL, &e);
	snprintf(args, sizeof(args), "inspect:deep:analyze=on:log=%s", output);
	inspect = e ? NULL : gf_fs_load_filter(fs, args, &e);
	if (!e) e = gf_filter_set_source(inspect, source, NULL);
	if (!e) {
		e = gf_fs_run(fs);
		if (e == GF_EOS) e = GF_OK;
	}
	if (!e) e = gf_fs_get_last_connect_error(fs);
	if (!e) e = gf_fs_get_last_process_error(fs);
	gf_fs_del(fs);
	return e;
}

static char *media_test_read(const char *path)
{
	u64 size;
	char *data;
	FILE *f = gf_fopen(path, "rb");
	if (!f) return NULL;
	gf_fseek(f, 0, SEEK_END);
	size = gf_ftell(f);
	gf_fseek(f, 0, SEEK_SET);
	data = gf_malloc((size_t) size + 1);
	if (data) {
		gf_fread(data, (size_t) size, f);
		data[size] = 0;
	}
	gf_fclose(f);
	return data;
}

unittest(vp9_superframe_keeps_first_key_flag)
{
	static const u8 ivf[] = {
		0x44,0x4b,0x49,0x46,0x00,0x00,0x20,0x00,0x56,0x50,0x39,0x30,0x80,0x00,0x80,0x00,
		0x19,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
		0x1c,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
		0x82,0x49,0x83,0x42,0x20,0x07,0xf0,0x07,0xf0,0x00,0x00,0x00,0x00,0x00,
		0x86,0x00,0x00,0x02,0x40,0x00,0x00,0x00,0x00,0x00,0xc1,0x0e,0x0a,0xc1
	};
	char *output;
	media_test_write("ut-vp9-superframe.ivf", ivf, sizeof(ivf));
	assert_equal(media_test_inspect("ut-vp9-superframe.ivf", "ut-vp9-superframe.xml"), GF_OK, "%d");
	output = media_test_read("ut-vp9-superframe.xml");
	assert_not_null(output);
	if (output) assert_not_null(strstr(output, "sap=\"1\""));
	gf_free(output);
	gf_file_delete("ut-vp9-superframe.ivf");
	gf_file_delete("ut-vp9-superframe.xml");
}

unittest(mp3_keeps_last_complete_frame)
{
	u8 mp3[56] = {0};
	char *output, *pos;
	u32 packets = 0;
	mp3[0]=mp3[26]=0xff;
	mp3[1]=mp3[27]=0xf3;
	mp3[2]=mp3[28]=0x10;
	mp3[3]=mp3[29]=0xc0;
	media_test_write("ut-last-frame.mp3", mp3, sizeof(mp3));
	assert_equal(media_test_inspect("ut-last-frame.mp3", "ut-last-frame.xml"), GF_OK, "%d");
	output = media_test_read("ut-last-frame.xml");
	assert_not_null(output);
	pos = output;
	while (pos && (pos = strstr(pos, "<Packet "))) {
		packets++;
		pos++;
	}
	assert_equal(packets, (u32) 2, "%u");
	gf_free(output);
	gf_file_delete("ut-last-frame.mp3");
	gf_file_delete("ut-last-frame.xml");
}

unittest(prores_picture_count)
{
	static const u8 prores[] = {
		0x00,0x00,0x00,0x1b,0x69,0x63,0x70,0x66,0x00,0x13,0x01,0x41,0x50,0x43,
		0x48,0x00,0x40,0x00,0x40,0x80,0x13,0x01,0x02,0x06,0x00,0x00,0x00
	};
	char *output;
	media_test_write("ut-prores.prores", prores, sizeof(prores));
	assert_equal(media_test_inspect("ut-prores.prores", "ut-prores.xml"), GF_OK, "%d");
	output = media_test_read("ut-prores.xml");
	assert_not_null(output);
	if (output) assert_not_null(strstr(output, "numPictures=\"1\""));
	gf_free(output);
	gf_file_delete("ut-prores.prores");
	gf_file_delete("ut-prores.xml");
}

unittest(nhml_properties_match_stream)
{
	static const char aux[] = "<?xml version=\"1.0\"?><NHNTStream mediaType=\"subt\" mediaSubType=\"stpp\" auxiliaryMimeTypes=\"image/png\"/>";
	static const char video[] = "<?xml version=\"1.0\"?><NHNTStream streamType=\"4\" objectTypeIndication=\"33\" width=\"16\" height=\"16\"/>";
	char *output;
	media_test_write("ut-aux.nhml", (const u8 *) aux, sizeof(aux)-1);
	assert_equal(media_test_inspect("ut-aux.nhml", "ut-aux.xml"), GF_OK, "%d");
	output = media_test_read("ut-aux.xml");
	assert_not_null(output);
	if (output) {
		assert_not_null(strstr(output, "image/png"));
		assert_true(strstr(output, "auxiliaryMimeTypes") == NULL);
	}
	gf_free(output);
	media_test_write("ut-video.nhml", (const u8 *) video, sizeof(video)-1);
	assert_equal(media_test_inspect("ut-video.nhml", "ut-video.xml"), GF_OK, "%d");
	output = media_test_read("ut-video.xml");
	assert_not_null(output);
	if (output) assert_true(strstr(output, "AudioFormat") == NULL);
	gf_free(output);
	gf_file_delete("ut-aux.nhml");
	gf_file_delete("ut-aux.xml");
	gf_file_delete("ut-video.nhml");
	gf_file_delete("ut-video.xml");
}
