#include "tests.h"
#include <gpac/internal/isomedia_dev.h>
#include <gpac/tools.h>

#ifndef GPAC_DISABLE_ISOM

typedef struct {
	u8 *buf;
	GF_FileIO *io;
	GF_ISOFile *mov;
	u32 prev_log_level;
	Bool log_muted;
} MetaTestFixture;

static void cleanup_meta_fixture(void *ptr)
{
	MetaTestFixture *fx = (MetaTestFixture *) ptr;
	if (!fx) return;
	if (fx->log_muted)
		gf_log_set_tool_level(GF_LOG_CONTAINER, (GF_LOG_Level) fx->prev_log_level);
	if (fx->mov) gf_isom_delete(fx->mov);
	if (fx->io) gf_fclose((FILE *) fx->io);
	if (fx->buf) gf_free(fx->buf);
	gf_free(fx);
}

static MetaTestFixture *make_meta_fixture(Bool mute_container_log)
{
	MetaTestFixture *fx;
	GF_SAFEALLOC(fx, MetaTestFixture);
	assert_not_null(fx);
	if (!fx) return NULL;
	test_defer(cleanup_meta_fixture, fx);
	if (mute_container_log) {
		fx->prev_log_level = gf_log_get_tool_level(GF_LOG_CONTAINER);
		gf_log_set_tool_level(GF_LOG_CONTAINER, GF_LOG_QUIET);
		fx->log_muted = GF_TRUE;
	}
	return fx;
}

static void write_mdta_hdlr(GF_BitStream *bs)
{
	/* 33-byte 'hdlr' FullBox with handler_type = 'mdta' and empty name */
	gf_bs_write_u32(bs, 33);
	gf_bs_write_u32(bs, GF_ISOM_BOX_TYPE_HDLR);
	gf_bs_write_u32(bs, 0); /* version + flags */
	gf_bs_write_u32(bs, 0); /* pre_defined */
	gf_bs_write_u32(bs, GF_ISOM_HANDLER_TYPE_MDTA);
	gf_bs_write_u32(bs, 0); /* reserved[0] */
	gf_bs_write_u32(bs, 0); /* reserved[1] */
	gf_bs_write_u32(bs, 0); /* reserved[2] */
	gf_bs_write_u8(bs, 0);  /* name "" */
}

/*
 * Builds a 'meta' box whose ISO FullBox pass parses a valid 'keys' child
 * and then fails on a truncated sibling header, triggering meta_box_read()'s
 * QuickTime fallback (meta_reset() + reparse from payload start).
 *
 * In the QuickTime pass, bytes 0..23 parse as a 24-byte unknown box followed
 * by a valid 'mdta' handler box (and optionally a trailing 'keys' box).
 */
static void write_qt_fallback_meta(GF_BitStream *bs, const char *trailing_key)
{
	u32 trailing_keys_size = 0;
	u32 key_len = 0;
	u32 meta_size;

	if (trailing_key) {
		key_len = (u32) strlen(trailing_key);
		/* header(8) + fullbox(4) + nb_keys(4) + entry(size(4) + ns(4) + data) */
		trailing_keys_size = 16 + 8 + key_len;
	}

	/* header(8) + 24-byte dual-parse prefix + 33-byte hdlr + optional keys */
	meta_size = 8 + 24 + 33 + trailing_keys_size;
	gf_bs_write_u32(bs, meta_size);
	gf_bs_write_u32(bs, GF_ISOM_BOX_TYPE_META);

	/*
	 * Bytes 0..3: ISO pass reads FullBox version/flags (0x00000018);
	 *             QT pass reads child #1 size = 24.
	 */
	gf_bs_write_u32(bs, 24);
	/*
	 * Bytes 4..7: qt_type probe sees 0x00000010 (not in QT probe switch);
	 *             ISO pass reads child #1 size = 16;
	 *             QT pass reads child #1 type = 0x00000010 (unknown box).
	 */
	gf_bs_write_u32(bs, 16);
	/* Bytes 8..19: ISO pass parses a valid 16-byte 'keys' box (nb_keys = 0). */
	gf_bs_write_u32(bs, GF_ISOM_BOX_TYPE_KEYS);
	gf_bs_write_u32(bs, 0); /* version + flags */
	gf_bs_write_u32(bs, 0); /* nb_keys = 0 */
	/* Bytes 20..23: ISO pass sees child #2 size = 5 (< 8) and fails. */
	gf_bs_write_u32(bs, 5);

	/* Bytes 24..56: QT pass parses a valid 'mdta' handler box. */
	write_mdta_hdlr(bs);

	if (trailing_key) {
		gf_bs_write_u32(bs, trailing_keys_size);
		gf_bs_write_u32(bs, GF_ISOM_BOX_TYPE_KEYS);
		gf_bs_write_u32(bs, 0); /* version + flags */
		gf_bs_write_u32(bs, 1); /* nb_keys = 1 */
		gf_bs_write_u32(bs, 8 + key_len);
		gf_bs_write_u32(bs, GF_ISOM_HANDLER_TYPE_MDTA);
		gf_bs_write_data(bs, (const u8 *) trailing_key, key_len);
	}
}

/*
 * Builds a minimal in-memory MP4 (ftyp + moov(mvhd + udta(meta))) to
 * exercise the gf_isom_open() + gf_isom_enum_udta_keys() path.
 */
static u32 build_mp4_with_fallback_meta(u8 **out_buf, const char *trailing_key)
{
	GF_BitStream *bs;
	u8 *meta_buf = NULL;
	u32 meta_size = 0;
	u32 udta_size, mvhd_size, moov_size, out_size = 0;

	bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	assert_not_null(bs);
	if (!bs) return 0;
	write_qt_fallback_meta(bs, trailing_key);
	gf_bs_get_content(bs, &meta_buf, &meta_size);
	gf_bs_del(bs);
	assert_not_null(meta_buf);
	if (!meta_buf) return 0;

	udta_size = 8 + meta_size;
	mvhd_size = 108;
	moov_size = 8 + mvhd_size + udta_size;

	bs = gf_bs_new(NULL, 0, GF_BITSTREAM_WRITE);
	assert_not_null(bs);
	if (!bs) {
		gf_free(meta_buf);
		return 0;
	}

	/* ftyp (20 bytes) */
	gf_bs_write_u32(bs, 20);
	gf_bs_write_u32(bs, GF_ISOM_BOX_TYPE_FTYP);
	gf_bs_write_u32(bs, GF_ISOM_BRAND_ISOM);
	gf_bs_write_u32(bs, 0);
	gf_bs_write_u32(bs, GF_ISOM_BRAND_ISOM);

	/* moov */
	gf_bs_write_u32(bs, moov_size);
	gf_bs_write_u32(bs, GF_ISOM_BOX_TYPE_MOOV);

	/* mvhd v0 (108 bytes) */
	gf_bs_write_u32(bs, mvhd_size);
	gf_bs_write_u32(bs, GF_ISOM_BOX_TYPE_MVHD);
	gf_bs_write_u32(bs, 0);          /* version + flags */
	gf_bs_write_u32(bs, 0);          /* creation_time */
	gf_bs_write_u32(bs, 0);          /* modification_time */
	gf_bs_write_u32(bs, 1000);       /* timescale */
	gf_bs_write_u32(bs, 0);          /* duration */
	gf_bs_write_u32(bs, 0x00010000); /* rate */
	gf_bs_write_u16(bs, 0x0100);     /* volume */
	gf_bs_write_byte(bs, 0, 10);     /* reserved */
	gf_bs_write_u32(bs, 0x00010000); /* identity matrix */
	gf_bs_write_u32(bs, 0);
	gf_bs_write_u32(bs, 0);
	gf_bs_write_u32(bs, 0);
	gf_bs_write_u32(bs, 0x00010000);
	gf_bs_write_u32(bs, 0);
	gf_bs_write_u32(bs, 0);
	gf_bs_write_u32(bs, 0);
	gf_bs_write_u32(bs, 0x40000000);
	gf_bs_write_byte(bs, 0, 24);     /* pre_defined */
	gf_bs_write_u32(bs, 1);          /* next_track_ID */

	/* udta -> meta */
	gf_bs_write_u32(bs, udta_size);
	gf_bs_write_u32(bs, GF_ISOM_BOX_TYPE_UDTA);
	gf_bs_write_data(bs, meta_buf, meta_size);
	gf_free(meta_buf);

	gf_bs_get_content(bs, out_buf, &out_size);
	gf_bs_del(bs);
	return out_size;
}

/*
 * meta_reset() must clear ptr->keys when freeing child_boxes during QuickTime
 * fallback; otherwise gf_isom_enum_udta_keys() dereferences freed memory and
 * meta_box_size() passes a stale pointer to gf_isom_check_position().
 */
unittest(meta_qt_fallback_clears_keys)
{
	MetaTestFixture *fx = make_meta_fixture(GF_TRUE);
	GF_QT_UDTAKey udta_key;
	GF_MetaBox *meta;
	u32 mp4_size;
	GF_Err e;

	if (!fx) return;

	mp4_size = build_mp4_with_fallback_meta(&fx->buf, NULL);
	assert_true(mp4_size > 0);
	assert_not_null(fx->buf);
	if (!fx->buf || !mp4_size) return;

	fx->io = gf_fileio_from_mem("ut-meta-qt-fallback.mp4", fx->buf, mp4_size);
	assert_not_null(fx->io);
	if (!fx->io) return;

	fx->mov = gf_isom_open(gf_fileio_url(fx->io), GF_ISOM_OPEN_READ, NULL);
	assert_not_null(fx->mov);
	if (!fx->mov) return;

	memset(&udta_key, 0, sizeof(udta_key));
	e = gf_isom_enum_udta_keys(fx->mov, 0, &udta_key);
	assert_equal(e, GF_URL_ERROR, "%d");

	meta = (GF_MetaBox *) gf_isom_get_meta_extensions(fx->mov, 2);
	assert_not_null(meta);
	if (!meta) return;
	assert_equal(meta->is_qt, GF_TRUE, "%u");
	assert_true(meta->keys == NULL);
#ifndef GPAC_DISABLE_ISOM_WRITE
	e = gf_isom_box_size((GF_Box *) meta);
	assert_equal(e, GF_OK, "%d");
#endif
}

/*
 * A QuickTime fallback containing a real 'keys' box must attach it cleanly
 * instead of failing with ERROR_ON_DUPLICATED_BOX against stale meta->keys.
 */
unittest(meta_qt_fallback_reparse_with_keys)
{
	MetaTestFixture *fx = make_meta_fixture(GF_TRUE);
	GF_QT_UDTAKey udta_key;
	u32 mp4_size;
	GF_Err e;

	if (!fx) return;

	mp4_size = build_mp4_with_fallback_meta(&fx->buf, "com.example.title");
	assert_true(mp4_size > 0);
	assert_not_null(fx->buf);
	if (!fx->buf || !mp4_size) return;

	fx->io = gf_fileio_from_mem("ut-meta-qt-fallback-keys.mp4", fx->buf, mp4_size);
	assert_not_null(fx->io);
	if (!fx->io) return;

	fx->mov = gf_isom_open(gf_fileio_url(fx->io), GF_ISOM_OPEN_READ, NULL);
	assert_not_null(fx->mov);
	if (!fx->mov) return;

	memset(&udta_key, 0, sizeof(udta_key));
	e = gf_isom_enum_udta_keys(fx->mov, 0, &udta_key);
	assert_equal(e, GF_OK, "%d");
	assert_equal_str(udta_key.name, "com.example.title");
	assert_equal(udta_key.ns, GF_ISOM_HANDLER_TYPE_MDTA, "%u");
}

#else
unittest_disabled(meta_qt_fallback_clears_keys, "ISO media disabled")
unittest_disabled(meta_qt_fallback_reparse_with_keys, "ISO media disabled")
#endif /* GPAC_DISABLE_ISOM */

#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE)

/*
 * gf_isom_set_qt_key(mov, NULL) frees the 'keys' box and must clear
 * meta->keys whenever the enclosing meta box stays alive.
 */
unittest(meta_set_qt_key_clear_resets_keys)
{
	MetaTestFixture *fx = make_meta_fixture(GF_FALSE);
	GF_QT_UDTAKey in_key;
	GF_QT_UDTAKey out_key;
	GF_MetaBox *meta;
	GF_Err e;

	if (!fx) return;

	fx->mov = gf_isom_open("ut-meta-qt-keys.mp4", GF_ISOM_WRITE_EDIT, NULL);
	assert_not_null(fx->mov);
	if (!fx->mov) return;

	memset(&in_key, 0, sizeof(in_key));
	in_key.ns = GF_ISOM_HANDLER_TYPE_MDTA;
	in_key.name = "com.example.title";
	in_key.type = GF_QT_KEY_UTF8;
	in_key.value.string = "hello";
	e = gf_isom_set_qt_key(fx->mov, &in_key);
	assert_equal(e, GF_OK, "%d");

	memset(&out_key, 0, sizeof(out_key));
	e = gf_isom_enum_udta_keys(fx->mov, 0, &out_key);
	assert_equal(e, GF_OK, "%d");
	assert_equal_str(out_key.name, "com.example.title");
	assert_equal(out_key.type, GF_QT_KEY_UTF8, "%u");
	assert_equal_str(out_key.value.string, "hello");

	e = gf_isom_set_qt_key(fx->mov, NULL);
	assert_equal(e, GF_OK, "%d");

	meta = (GF_MetaBox *) gf_isom_get_meta_extensions(fx->mov, 2);
	assert_true(!meta || meta->keys == NULL);

	memset(&out_key, 0, sizeof(out_key));
	e = gf_isom_enum_udta_keys(fx->mov, 0, &out_key);
	assert_equal(e, GF_URL_ERROR, "%d");

	/* Re-adding a key after clearing should succeed cleanly. */
	in_key.name = "com.example.author";
	in_key.value.string = "world";
	e = gf_isom_set_qt_key(fx->mov, &in_key);
	assert_equal(e, GF_OK, "%d");

	memset(&out_key, 0, sizeof(out_key));
	e = gf_isom_enum_udta_keys(fx->mov, 0, &out_key);
	assert_equal(e, GF_OK, "%d");
	assert_equal_str(out_key.name, "com.example.author");
	assert_equal_str(out_key.value.string, "world");
}

#else
unittest_disabled(meta_set_qt_key_clear_resets_keys, "ISO media write disabled")
#endif /* !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE) */
