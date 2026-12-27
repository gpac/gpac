#include "tests.h"
#include <string.h>
#include <gpac/internal/media_dev.h>
#include <gpac/filters.h>
#include <gpac/isomedia.h>

#ifndef GPAC_DISABLE_VTT
typedef struct
{
	char *header;
	u32 header_count;
} WebVTTHeaderTest;

static GF_Err webvtt_header_test_report(void *user, GF_Err error, char *message, const char *line)
{
	(void) user;
	(void) message;
	(void) line;
	return error;
}

static void webvtt_header_test_sample(void *user, GF_WebVTTSample *sample)
{
	(void) user;
	gf_webvtt_sample_del(sample);
}

static void webvtt_header_test_capture(void *user, const char *header)
{
	WebVTTHeaderTest *test = (WebVTTHeaderTest *) user;
	if (test->header) gf_free(test->header);
	test->header = gf_strdup(header);
	test->header_count++;
}

static Bool webvtt_header_test_append(FILE *stream, const char *data)
{
	long position = ftell(stream);
	size_t size = strlen(data);
	if ((position < 0) || (fseek(stream, 0, SEEK_END) != 0)) return GF_FALSE;
	if ((fwrite(data, 1, size, stream) != size) || (fflush(stream) != 0)) return GF_FALSE;
	return (fseek(stream, position, SEEK_SET) == 0) ? GF_TRUE : GF_FALSE;
}

unittest(webvtt_header_across_input_chunks)
{
	WebVTTHeaderTest test = {0};
	GF_WebVTTParser *parser = gf_webvtt_parser_new();
	FILE *stream = tmpfile();

	assert_true(parser != NULL);
	assert_true(stream != NULL);
	if (!parser || !stream) goto exit;

	assert_equal(gf_webvtt_parser_init(parser, &stream, 1, GF_FALSE, &test,
		webvtt_header_test_report, webvtt_header_test_sample, webvtt_header_test_capture), GF_OK, "%d");
	assert_true(webvtt_header_test_append(stream, "WEBVTT\r\n"));
	rewind(stream);
	assert_equal(gf_webvtt_parser_parse_ext(parser, stream, GF_FALSE), GF_OK, "%d");
	assert_equal(test.header_count, 0, "%u");

	assert_true(webvtt_header_test_append(stream, "X-TIMESTAMP-MAP=LOCAL:00:00:00.000,"));
	assert_equal(gf_webvtt_parser_parse_ext(parser, stream, GF_FALSE), GF_OK, "%d");
	assert_equal(test.header_count, 0, "%u");

	assert_true(webvtt_header_test_append(stream, "MPEGTS:324000000\r\n"));
	assert_equal(gf_webvtt_parser_parse_ext(parser, stream, GF_FALSE), GF_OK, "%d");
	assert_equal(test.header_count, 0, "%u");

	assert_true(webvtt_header_test_append(stream, "\r\n"));
	{
		GF_Err e = gf_webvtt_parser_parse_ext(parser, stream, GF_FALSE);
		assert_true((e == GF_OK) || (e == GF_EOS));
	}
	assert_equal(test.header_count, 1, "%u");
	assert_true(test.header && strstr(test.header, "WEBVTT"));
	assert_true(test.header && strstr(test.header, "X-TIMESTAMP-MAP=LOCAL:00:00:00.000,MPEGTS:324000000"));

exit:
	if (parser) gf_webvtt_parser_del(parser);
	if (stream) fclose(stream);
	if (test.header) gf_free(test.header);
}
#endif

#if !defined(GPAC_DISABLE_TXTIN) && !defined(GPAC_DISABLE_ISOM_WRITE)
unittest(ttml_import_keeps_escapes)
{
	const char *src = "ut-text-loaders-escapes.ttml";
	const char *dst = "ut-text-loaders-escapes.mp4";
	const char *cue = "<p begin=\"00:00:00.000\" end=\"00:00:01.000\" >Tom &amp; Jerry &lt;3</p>";
	GF_Err e = GF_OK;
	u32 di;

	FILE *f = gf_fopen(src, "w");
	assert_not_null(f);
	gf_fprintf(f, "<tt xmlns=\"http://www.w3.org/ns/ttml\"><body><div>%s</div></body></tt>", cue);
	gf_fclose(f);

	GF_FilterSession *fs = gf_fs_new_defaults(0);
	assert_not_null(fs);
	gf_fs_load_source(fs, src, NULL, NULL, &e);
	if (!e) gf_fs_load_destination(fs, dst, NULL, NULL, &e);
	if (!e) e = gf_fs_run(fs);
	gf_fs_del(fs);
	assert_true((e == GF_OK) || (e == GF_EOS));

	GF_ISOFile *file = gf_isom_open(dst, GF_ISOM_OPEN_READ, NULL);
	assert_not_null(file);
	GF_ISOSample *sample = gf_isom_get_sample(file, 1, 1, &di);
	char *text = NULL;
	if (sample) {
		text = gf_malloc(sample->dataLength + 1);
		memcpy(text, sample->data, sample->dataLength);
		text[sample->dataLength] = 0;
		gf_isom_sample_del(&sample);
	}
	gf_isom_delete(file);
	gf_file_delete(src);
	gf_file_delete(dst);
	check_true(text && strstr(text, cue));
	if (text) gf_free(text);
}
#else
unittest_disabled(ttml_import_keeps_escapes, "text import or ISO write disabled")
#endif
