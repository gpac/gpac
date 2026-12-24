#include "tests.h"
#include "../inspect.c"

static size_t inspect_test_read(FILE *stream, char *buffer, size_t capacity)
{
	size_t size;
	fflush(stream);
	rewind(stream);
	size = fread(buffer, 1, capacity-1, stream);
	buffer[size] = 0;
	return size;
}

unittest(inspect_xml_text_escaping)
{
	char output[256];
	FILE *stream = tmpfile();

	assert_not_null(stream);
	if (!stream) return;

	inspect_dump_xml_string(stream, "A&B<\"'>");
	inspect_test_read(stream, output, sizeof(output));
	assert_equal_str(output, "A&amp;B&lt;&quot;&apos;&gt;");
	fclose(stream);
}

unittest(inspect_xml_property_name_and_value)
{
	char output[256];
	GF_InspectCtx ctx;
	GF_PropertyValue value = PROP_STRING("A&B");
	FILE *stream = tmpfile();

	assert_not_null(stream);
	if (!stream) return;
	memset(&ctx, 0, sizeof(ctx));
	ctx.xml = GF_TRUE;

	inspect_dump_property(&ctx, stream, 0, "meta:xmlns", &value, NULL);
	inspect_test_read(stream, output, sizeof(output));
	assert_equal_str(output, " meta_xmlns=\"A&amp;B\"");
	fclose(stream);
}

unittest(inspect_cenc_key_info_bounds)
{
	u8 valid_data[21] = {0};
	u8 truncated_data[20] = {0};
	GF_PropertyValue valid = PROP_DATA(valid_data, sizeof(valid_data));
	GF_PropertyValue truncated = PROP_DATA(truncated_data, sizeof(truncated_data));

	assert_true(inspect_validate_cenc_key_info(&valid));
	assert_false(inspect_validate_cenc_key_info(&truncated));
}

unittest(inspect_cdata_end_marker)
{
	char output[256];
	const u8 text[] = "a]]>b";
	FILE *stream = tmpfile();

	assert_not_null(stream);
	if (!stream) return;

	inspect_dump_cdata(stream, text, sizeof(text)-1);
	inspect_test_read(stream, output, sizeof(output));
	assert_equal_str(output, "<![CDATA[a]]]]><![CDATA[>b]]>\n");
	fclose(stream);
}

unittest(inspect_short_unregistered_sei)
{
	const u8 data[] = { 0 };
	GF_BitStream *bs = gf_bs_new(data, sizeof(data), GF_BITSTREAM_READ);
	FILE *dump = tmpfile();
	assert_not_null(bs);
	assert_not_null(dump);
	if (bs && dump) dump_unregistered_sei(dump, bs, 1);
	if (dump) fclose(dump);
	if (bs) gf_bs_del(bs);
}
