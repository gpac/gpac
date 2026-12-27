#include "tests.h"
#include <gpac/filters.h>

#if !defined(GPAC_DISABLE_TXTIN) && !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_DUMP)

//characters outside the basic multilingual plane use two UTF-16 code units, which must be converted together

#define PARTY "\xF0\x9F\x8E\x89"

static void check_tx3g_dump(const char *dst, const char *expected)
{
	const char *src = "ut-write-tx3g.srt";
	GF_Err e = GF_OK;
	u8 *data = NULL;
	u32 size = 0;

	FILE *f = gf_fopen(src, "w");
	assert_not_null(f);
	gf_fprintf(f, "1\n00:00:00,000 --> 00:00:01,000\n%s <b>%s</b> \xC3\xA9 <i>end</i>\n\n", PARTY, PARTY);
	gf_fclose(f);

	GF_FilterSession *fs = gf_fs_new_defaults(0);
	assert_not_null(fs);
	gf_fs_load_source(fs, src, NULL, NULL, &e);
	if (!e) gf_fs_load_destination(fs, dst, NULL, NULL, &e);
	if (!e) e = gf_fs_run(fs);
	gf_fs_del(fs);
	if (!e || (e == GF_EOS)) e = gf_file_load_data(dst, &data, &size);
	gf_file_delete(src);
	gf_file_delete(dst);
	check_true(e == GF_OK);
	check_true(data && strstr((char *) data, expected));
	if (data) gf_free(data);
}

unittest(tx3g_dump_surrogates_vtt)
{
	check_tx3g_dump("ut-write-tx3g.vtt", PARTY " <b>" PARTY "</b> \xC3\xA9 <i>end</i>");
}

unittest(tx3g_dump_surrogates_ttml)
{
	check_tx3g_dump("ut-write-tx3g.ttml", ">" PARTY " <span tts:fontWeight=\"bold\" >" PARTY "</span> \xC3\xA9 <span tts:fontStyle=\"italic\" >end</span></p>");
}

unittest(tx3g_dump_surrogates_ttxt)
{
	check_tx3g_dump("ut-write-tx3g.ttxt", ">" PARTY " " PARTY " &#233; end<Style");
}

#else
unittest_disabled(tx3g_dump_surrogates_vtt, "text import or ISO dump disabled")
unittest_disabled(tx3g_dump_surrogates_ttml, "text import or ISO dump disabled")
unittest_disabled(tx3g_dump_surrogates_ttxt, "text import or ISO dump disabled")
#endif
