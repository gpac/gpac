#include "tests.h"

#ifdef GPAC_ENABLE_DSMCC

#include "../dsmcc.c"

/* Builds one DownloadDataBlock download data message for module 1 version 5
   downloadId 7. block_number must match the module's current section_number,
   data_len payload bytes are appended. messageLength is set to 6 + data_len
   so that dataBlocksize = messageLength - 6 = data_len, as on the wire. */
static u32 build_ddb(u8 *out, u16 block_number, u32 data_len)
{
	u8 *p = out;
	/* download data header, mode 1 */
	*p++ = 0x11; /* protocolDiscriminator */
	*p++ = 0x03; /* dsmccType: download */
	*p++ = (u8)(DOWNLOAD_DATA_BLOCK >> 8);
	*p++ = (u8)(DOWNLOAD_DATA_BLOCK & 0xFF);
	*p++ = 0; *p++ = 0; *p++ = 0; *p++ = 7; /* downloadId */
	*p++ = 0xFF; /* reserved */
	*p++ = 0; /* adaptationLength */
	{
		u16 messageLength = (u16)(6 + data_len);
		*p++ = (u8)(messageLength >> 8);
		*p++ = (u8)(messageLength & 0xFF);
	}
	/* payload header */
	*p++ = 0; *p++ = 1; /* moduleId */
	*p++ = 5; /* moduleVersion */
	*p++ = 0xFF; /* reserved */
	*p++ = (u8)(block_number >> 8);
	*p++ = (u8)(block_number & 0xFF);
	memset(p, 0x41, data_len);
	p += data_len;
	return (u32)(p - out);
}

static GF_M2TS_DSMCC_OVERLORD *setup_overlord(u32 module_size, u32 block_size)
{
	GF_M2TS_DSMCC_OVERLORD *overlord = gf_m2ts_init_dsmcc_overlord(1);
	GF_M2TS_DSMCC_MODULE *module;
	GF_SAFEALLOC(module, GF_M2TS_DSMCC_MODULE);
	module->moduleId = 1;
	module->version_number = 5;
	module->downloadId = 7;
	module->size = module_size;
	module->block_size = block_size;
	module->buffer = (char *)gf_calloc(module_size ? module_size : 1, sizeof(char));
	module->byte_sift = 0;
	module->section_number = 0;
	gf_list_add(overlord->dsmcc_modules, module);
	GF_SAFEALLOC(overlord->ServiceGateway, GF_M2TS_DSMCC_SERVICE_GATEWAY);
	overlord->Got_ServiceGateway = 1;
	return overlord;
}

static GF_Err feed_ddb(GF_M2TS_DSMCC_OVERLORD *overlord, GF_M2TS_DSMCC_SECTION *dsmcc, u16 block_number, u32 data_len)
{
	u8 buf[512];
	u32 len = build_ddb(buf, block_number, data_len);
	u32 shift = 0;
	GF_BitStream *bs = gf_bs_new((char *)buf, len, GF_BITSTREAM_READ);
	GF_Err e = gf_m2ts_dsmcc_download_data(overlord, dsmcc, (char *)buf, bs, &shift);
	gf_bs_del(bs);
	return e;
}

static void free_overlord(GF_M2TS_DSMCC_OVERLORD *overlord)
{
	while (gf_list_count(overlord->dsmcc_modules)) {
		GF_M2TS_DSMCC_MODULE *module = (GF_M2TS_DSMCC_MODULE *)gf_list_get(overlord->dsmcc_modules, 0);
		gf_list_rem(overlord->dsmcc_modules, 0);
		if (module->buffer) gf_free(module->buffer);
		gf_free(module);
	}
	gf_list_del(overlord->dsmcc_modules);
	if (overlord->ServiceGateway) gf_free(overlord->ServiceGateway);
	gf_free(overlord);
}

/* two sequential blocks that each fit the declared block_size but whose
   accumulated size exceeds the declared module size must be rejected before
   the memcpy into the module buffer */
unittest(dsmcc_ddb_overflowing_module_size_rejected)
{
	GF_M2TS_DSMCC_SECTION dsmcc;
	GF_M2TS_DSMCC_OVERLORD *overlord = setup_overlord(100, 64);
	GF_M2TS_DSMCC_MODULE *module = (GF_M2TS_DSMCC_MODULE *)gf_list_get(overlord->dsmcc_modules, 0);
	GF_Err e;
	u32 old_level = gf_log_get_tool_level(GF_LOG_CONTAINER);
	gf_log_set_tool_level(GF_LOG_CONTAINER, GF_LOG_QUIET);
	memset(&dsmcc, 0, sizeof(dsmcc));
	dsmcc.last_section_number = 100; /* keep completion out of scope */

	e = feed_ddb(overlord, &dsmcc, 0, 60);
	assert_equal(e, GF_OK, "%d");
	assert_equal(module->byte_sift, 60, "%d");

	/* 60 > 100 - 60: the second block must not be appended */
	e = feed_ddb(overlord, &dsmcc, 1, 60);
	assert_equal(e, GF_CORRUPTED_DATA, "%d");
	assert_equal(module->byte_sift, 60, "%d");

	gf_log_set_tool_level(GF_LOG_CONTAINER, old_level);
	free_overlord(overlord);
}

/* blocks exactly filling the declared module size remain valid */
unittest(dsmcc_ddb_exact_module_size_accepted)
{
	GF_M2TS_DSMCC_SECTION dsmcc;
	GF_M2TS_DSMCC_OVERLORD *overlord = setup_overlord(100, 64);
	GF_M2TS_DSMCC_MODULE *module = (GF_M2TS_DSMCC_MODULE *)gf_list_get(overlord->dsmcc_modules, 0);
	GF_Err e;
	u32 old_level = gf_log_get_tool_level(GF_LOG_CONTAINER);
	gf_log_set_tool_level(GF_LOG_CONTAINER, GF_LOG_QUIET);
	memset(&dsmcc, 0, sizeof(dsmcc));
	dsmcc.last_section_number = 100;

	e = feed_ddb(overlord, &dsmcc, 0, 60);
	assert_equal(e, GF_OK, "%d");
	e = feed_ddb(overlord, &dsmcc, 1, 40);
	assert_equal(e, GF_OK, "%d");
	assert_equal(module->byte_sift, 100, "%d");
	assert_equal(module->buffer[0], 0x41, "%d");
	assert_equal(module->buffer[99], 0x41, "%d");

	gf_log_set_tool_level(GF_LOG_CONTAINER, old_level);
	free_overlord(overlord);
}

/* a single first block larger than the whole module is rejected as well */
unittest(dsmcc_ddb_single_oversized_block_rejected)
{
	GF_M2TS_DSMCC_SECTION dsmcc;
	GF_M2TS_DSMCC_OVERLORD *overlord = setup_overlord(100, 128);
	GF_M2TS_DSMCC_MODULE *module = (GF_M2TS_DSMCC_MODULE *)gf_list_get(overlord->dsmcc_modules, 0);
	GF_Err e;
	u32 old_level = gf_log_get_tool_level(GF_LOG_CONTAINER);
	gf_log_set_tool_level(GF_LOG_CONTAINER, GF_LOG_QUIET);
	memset(&dsmcc, 0, sizeof(dsmcc));
	dsmcc.last_section_number = 100;

	e = feed_ddb(overlord, &dsmcc, 0, 101);
	assert_equal(e, GF_CORRUPTED_DATA, "%d");
	assert_equal(module->byte_sift, 0, "%d");

	gf_log_set_tool_level(GF_LOG_CONTAINER, old_level);
	free_overlord(overlord);
}

#endif /* GPAC_ENABLE_DSMCC */
