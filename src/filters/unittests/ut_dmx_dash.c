#include "tests.h"

#if !defined(GPAC_DISABLE_DASHIN)

#include "../dmx_dash.c"

static Bool probed_as_dash(const char *doc)
{
	// the prober writes into the buffer while scanning it
	char buf[512];
	GF_FilterProbeScore score = GF_FPROBE_NOT_SUPPORTED;
	u32 len = (u32) gf_strlcpy(buf, doc, sizeof(buf));
	const char *mime = dashdmx_probe_data((u8 *) buf, len, &score);
	return mime && !strcmp(mime, "application/dash+xml") && (score == GF_FPROBE_SUPPORTED);
}

unittest(dashdmx_probe_start_tag_whitespace)
{
	// element names followed by a newline, tab or CRLF, as some packagers write them
	assert_true(probed_as_dash("<?xml version=\"1.0\"?>\n<MPD\n  xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"dynamic\">\n<Period\n  id=\"1\">\n</Period>\n</MPD>\n"));
	assert_true(probed_as_dash("<MPD\txmlns=\"urn:mpeg:dash:schema:mpd:2011\"></MPD>"));
	assert_true(probed_as_dash("<Period\r\n id=\"1\"></Period>"));
	// controls: a space still matches, longer element names do not
	assert_true(probed_as_dash("<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\"></MPD>"));
	assert_false(probed_as_dash("<MPDx a=\"1\"/><Periods a=\"1\"/>"));
}

// Allocates exactly like gf_file_load_data_filep() does for a real manifest: a
// buffer of strlen+1 bytes, no slack. process_base_url() must never write past it.
static u8 *payload_like_loaded_file(const char *content, u32 *out_len)
{
	u32 len = (u32) strlen(content);
	u8 *buf = gf_malloc((size_t) len + 1);
	memcpy(buf, content, len + 1);
	*out_len = len;
	return buf;
}

unittest(dashdmx_process_base_url_inject_grows_buffer)
{
	// a single, well-formed, minimal manifest - no malformed input needed
	u32 len;
	u8 *payload = payload_like_loaded_file("<MPD><Period><BaseURL></BaseURL></Period></MPD>", &len);

	// longer than the 9-byte-plus-nothing slack the old code assumed: this used
	// to overflow the heap allocation on the very first <BaseURL> tag
	const char *relative_url = "http://cache.example.local:8080/segs/";
	process_base_url((u8 **) &payload, &len, BURL_INJECT, relative_url);

	assert_equal_str((char *) payload, "<MPD><Period><BaseURL>http://cache.example.local:8080/segs/</BaseURL></Period></MPD>");
	assert_equal(len, (u32) strlen((char *) payload), "%u");
	gf_free(payload);
}

unittest(dashdmx_process_base_url_inject_multiple_tags)
{
	u32 len;
	u8 *payload = payload_like_loaded_file(
		"<MPD><Period><BaseURL></BaseURL></Period><Period><BaseURL></BaseURL></Period></MPD>", &len);

	process_base_url((u8 **) &payload, &len, BURL_INJECT, "./live/");

	assert_equal_str((char *) payload,
		"<MPD><Period><BaseURL>./live/</BaseURL></Period><Period><BaseURL>./live/</BaseURL></Period></MPD>");
	assert_equal(len, (u32) strlen((char *) payload), "%u");
	gf_free(payload);
}

unittest(dashdmx_process_base_url_inject_keeps_existing_value)
{
	// the injected text goes before the existing value, which must survive
	u32 len;
	u8 *payload = payload_like_loaded_file(
		"<MPD><BaseURL>http://cdn.example/</BaseURL>\n<Period><BaseURL></BaseURL><BaseURL>b/</BaseURL></Period></MPD>", &len);

	process_base_url((u8 **) &payload, &len, BURL_INJECT, "./x/");

	assert_equal_str((char *) payload,
		"<MPD><BaseURL>./x/http://cdn.example/</BaseURL>\n<Period><BaseURL>./x/</BaseURL><BaseURL>./x/b/</BaseURL></Period></MPD>");
	assert_equal(len, (u32) strlen((char *) payload), "%u");
	gf_free(payload);

	// nothing to inject, or no tag: content and length unchanged
	payload = payload_like_loaded_file("<MPD><BaseURL>a/</BaseURL></MPD>", &len);
	process_base_url((u8 **) &payload, &len, BURL_INJECT, "");
	assert_equal_str((char *) payload, "<MPD><BaseURL>a/</BaseURL></MPD>");
	gf_free(payload);

	payload = payload_like_loaded_file("<MPD><Period></Period></MPD>", &len);
	process_base_url((u8 **) &payload, &len, BURL_INJECT, "./x/");
	assert_equal_str((char *) payload, "<MPD><Period></Period></MPD>");
	assert_equal(len, (u32) strlen((char *) payload), "%u");
	gf_free(payload);
}

unittest(dashdmx_process_base_url_strip_and_keep)
{
	u32 len;
	u8 *payload = payload_like_loaded_file("<MPD><Period><BaseURL>http://orig/</BaseURL></Period></MPD>", &len);
	process_base_url((u8 **) &payload, &len, BURL_STRIP, "./");
	assert_equal_str((char *) payload, "<MPD><Period></Period></MPD>");
	assert_equal(len, (u32) strlen((char *) payload), "%u");
	gf_free(payload);

	payload = payload_like_loaded_file("<MPD><Period><BaseURL>http://orig/</BaseURL></Period></MPD>", &len);
	u32 len_before = len;
	u8 *ptr_before = payload;
	process_base_url((u8 **) &payload, &len, BURL_KEEP, "./");
	assert_true(payload == ptr_before);
	assert_equal(len, len_before, "%u");
	gf_free(payload);
}

#else
unittest_disabled(dashdmx_probe_start_tag_whitespace, "DASH input disabled")
unittest_disabled(dashdmx_process_base_url_inject_grows_buffer, "DASH input disabled")
unittest_disabled(dashdmx_process_base_url_inject_multiple_tags, "DASH input disabled")
unittest_disabled(dashdmx_process_base_url_inject_keeps_existing_value, "DASH input disabled")
unittest_disabled(dashdmx_process_base_url_strip_and_keep, "DASH input disabled")
#endif
