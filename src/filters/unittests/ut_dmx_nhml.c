#include "tests.h"
#include <gpac/filters.h>
#include <gpac/isomedia.h>

#if !defined(GPAC_DISABLE_NHMLR) && !defined(GPAC_DISABLE_ISOM_WRITE)

// Regression test for the DIMS sample post-processing heap overflow: a DIMSUnit
// whose sample data is shorter than the 3-byte DIMS header must be rejected, not
// processed. Before the fix, strstr(samp_buffer + 3) read and samp_buffer[2] wrote
// past the heap allocation.

//src -> dst, the way `gpac -i src -o dst` links them
static GF_Err nhml_run(const char *src, const char *dst)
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
	if (!e) e = gf_fs_get_last_connect_error(fs);
	if (!e) e = gf_fs_get_last_process_error(fs);
	gf_fs_del(fs);
	return e;
}

static void nhml_write_file(const char *path, const char *content)
{
	FILE *f = gf_fopen(path, "w");
	if (!f) return;
	gf_fprintf(f, "%s", content);
	gf_fclose(f);
}

unittest(nhmldmx_dims_short_sample)
{
	const char *media = "ut-nhml-dims-media.xml";
	const char *dims_short = "ut-nhml-dims-short.dims";
	const char *dims_valid = "ut-nhml-dims-valid.dims";
	const char *out = "ut-nhml-dims-out.mp4";

	// extraction of zero bytes: xmlFrom and xmlTo resolve to the same position
	nhml_write_file(media, "<r><a id=\"x\"/></r>\n");
	nhml_write_file(dims_short,
		"<?xml version=\"1.0\"?>\n"
		"<DIMSStream baseMediaFile=\"ut-nhml-dims-media.xml\">\n"
		"<DIMSUnit xmlFrom=\"x.end\" xmlTo=\"x.end\"/>\n"
		"</DIMSStream>\n");

	// the malformed sample must be rejected; before the fix this corrupts the heap
	GF_Err e = nhml_run(dims_short, out);
	assert_true(e != GF_OK);

	// control: a well-formed extraction of 16 bytes imports and muxes one sample
	nhml_write_file(media, "<r><a id=\"x\">ABCDEFGHIJKLMNOP</a></r>\n");
	nhml_write_file(dims_valid,
		"<?xml version=\"1.0\"?>\n"
		"<DIMSStream baseMediaFile=\"ut-nhml-dims-media.xml\">\n"
		"<DIMSUnit xmlFrom=\"x.start\" xmlTo=\"x.end\"/>\n"
		"</DIMSStream>\n");

	e = nhml_run(dims_valid, out);
	assert_equal(e, GF_OK, "%d");
	GF_ISOFile *file = gf_isom_open(out, GF_ISOM_OPEN_READ, NULL);
	assert_true(file != NULL);
	if (file) {
		assert_true(gf_isom_get_sample_count(file, 1) >= 1);
		gf_isom_delete(file);
	}

	gf_file_delete(media);
	gf_file_delete(dims_short);
	gf_file_delete(dims_valid);
	gf_file_delete(out);
}

#else
unittest_disabled(nhmldmx_dims_short_sample, "NHML reader or ISO write disabled")
#endif
