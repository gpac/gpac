#include "tests.h"
#include <gpac/filters.h>
#include <gpac/isomedia.h>
#include <gpac/xml.h>

#if !defined(GPAC_DISABLE_TTMLCONV) && !defined(GPAC_DISABLE_ISOM_WRITE)

// Regression tests for TTML samples whose XML document has no root element:
// gf_xml_dom_get_root() returns NULL and ttml_parse_root() dereferenced it,
// crashing `gpac -i stpp.mp4 -o out.srt` (ttmlconv).

GF_Err ttml_parse_root(GF_XMLNode *root, const char **lang, u32 *tick_rate, u32 *ttml_fps_num, u32 *ttml_fps_den, u32 *ttml_sfps);

unittest(ttml_parse_root_without_root)
{
	const char *lang = "x";
	u32 tick_rate = 1, fps_num = 1, fps_den = 1, sfps = 1;
	GF_Err e = ttml_parse_root(NULL, &lang, &tick_rate, &fps_num, &fps_den, &sfps);
	assert_true(e == GF_NON_COMPLIANT_BITSTREAM);
	assert_true(lang == NULL);
	assert_equal(tick_rate, 0, "%u");
}

static GF_Err ttmlconv_ut_write_stpp(const char *path, const char *sample_text)
{
	GF_ISOSample samp;
	u32 di = 0;
	GF_Err e;
	GF_ISOFile *file = gf_isom_open(path, GF_ISOM_OPEN_WRITE, NULL);
	if (!file) return GF_IO_ERR;
	u32 tk = gf_isom_new_track(file, 1, GF_ISOM_MEDIA_SUBT, 1000);
	gf_isom_set_track_enabled(file, tk, GF_TRUE);
	e = gf_isom_new_xml_subtitle_description(file, tk, "http://www.w3.org/ns/ttml", NULL, NULL, &di);
	if (!e) {
		memset(&samp, 0, sizeof(samp));
		samp.data = (u8 *) sample_text;
		samp.dataLength = (u32) strlen(sample_text);
		samp.IsRAP = RAP;
		e = gf_isom_add_sample(file, tk, di, &samp);
	}
	if (!e) e = gf_isom_set_last_sample_duration(file, tk, 1000);
	if (e) {
		gf_isom_delete(file);
		return e;
	}
	return gf_isom_close(file);
}

static GF_Err ttmlconv_ut_run(const char *src, const char *dst)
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
	gf_fs_del(fs);
	return e;
}

unittest(ttmlconv_sample_without_root)
{
	const char *src = "ut-ttmlconv-noroot.mp4";
	const char *dst = "ut-ttmlconv-noroot.srt";

	// XML declaration only: parses, but the document has no root element
	GF_Err e = ttmlconv_ut_write_stpp(src, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>  ");
	assert_equal(e, GF_OK, "%d");
	// before the fix, this crashed in ttml_parse_root()
	ttmlconv_ut_run(src, dst);

	// control: a valid TTML sample is converted
	e = ttmlconv_ut_write_stpp(src,
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
		"<tt xmlns=\"http://www.w3.org/ns/ttml\" xml:lang=\"en\"><body><div>"
		"<p begin=\"00:00:00.000\" end=\"00:00:01.000\">hello</p>"
		"</div></body></tt>\n");
	assert_equal(e, GF_OK, "%d");
	e = ttmlconv_ut_run(src, dst);
	assert_equal(e, GF_OK, "%d");
	u8 *srt = NULL;
	u32 srt_size = 0;
	e = gf_file_load_data(dst, &srt, &srt_size);
	assert_equal(e, GF_OK, "%d");
	Bool found = (srt && strstr((char *) srt, "hello")) ? GF_TRUE : GF_FALSE;
	gf_free(srt);
	assert_true(found);

	gf_file_delete(src);
	gf_file_delete(dst);
}

#else
unittest_disabled(ttml_parse_root_without_root, "TTML converter or ISO write disabled")
unittest_disabled(ttmlconv_sample_without_root, "TTML converter or ISO write disabled")
#endif
