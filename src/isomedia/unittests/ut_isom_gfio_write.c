#include "tests.h"
#include <gpac/isomedia.h>
#include <gpac/tools.h>

#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE)

/* Regression test for #4167: gf_isom_datamap_new() mapped gfio:// resources to
GF_ISOM_DATA_MAP_READ regardless of the requested mode, so a GF_FileIO opened
with GF_ISOM_OPEN_WRITE received an "rb" open mode and the first ISOBMFF write
terminated the process on the fatal assert in gf_bs_write_u32(). */

#define UT_GFIO_FILE "ut-isom-gfio.mp4"
#define UT_NB_SAMPLES 4
#define UT_SAMPLE_SIZE 512

typedef struct {
	GF_FileIO *io;
	FILE *file;
	GF_ISOFile *movie;
	/* mode of the first data open (ignoring ref/unref/close/probe/url control modes) */
	char first_open_mode[16];
} GfioFixture;

static void free_gfio_fixture(void *ptr)
{
	GfioFixture *fx = (GfioFixture *) ptr;
	if (!fx) return;
	if (fx->movie) gf_isom_delete(fx->movie);
	if (fx->io) gf_fileio_del(fx->io);
	if (fx->file) fclose(fx->file);
	gf_free(fx);
}

static GF_FileIO *gfio_open(GF_FileIO *io, const char *url, const char *mode, GF_Err *e)
{
	GfioFixture *fx = (GfioFixture *) gf_fileio_get_udta(io);
	*e = GF_OK;
	if (!strcmp(mode, "ref") || !strcmp(mode, "unref")) return io;
	if (!strcmp(mode, "close")) {
		if (fx->file) fclose(fx->file);
		fx->file = NULL;
		return io;
	}
	if (!strcmp(mode, "probe")) return NULL;
	if (!strcmp(mode, "url")) {
		*e = GF_NOT_SUPPORTED;
		return NULL;
	}
	if (!fx->first_open_mode[0]) {
		gf_strlcpy(fx->first_open_mode, mode, sizeof(fx->first_open_mode));
	}
	if (fx->file) fclose(fx->file);
	fx->file = fopen(UT_GFIO_FILE, mode);
	if (!fx->file) {
		*e = GF_IO_ERR;
		return NULL;
	}
	return io;
}

static GF_Err gfio_seek(GF_FileIO *io, u64 off, s32 whence)
{
	GfioFixture *fx = (GfioFixture *) gf_fileio_get_udta(io);
	return fseek(fx->file, (long) off, whence) ? GF_IO_ERR : GF_OK;
}

static u32 gfio_read(GF_FileIO *io, u8 *p, u32 n)
{
	GfioFixture *fx = (GfioFixture *) gf_fileio_get_udta(io);
	return (u32) fread(p, 1, n, fx->file);
}

static u32 gfio_write(GF_FileIO *io, u8 *p, u32 n)
{
	GfioFixture *fx = (GfioFixture *) gf_fileio_get_udta(io);
	if (!n) {
		fflush(fx->file);
		return 0;
	}
	return (u32) fwrite(p, 1, n, fx->file);
}

static s64 gfio_tell(GF_FileIO *io)
{
	GfioFixture *fx = (GfioFixture *) gf_fileio_get_udta(io);
	return ftell(fx->file);
}

static Bool gfio_eof(GF_FileIO *io)
{
	GfioFixture *fx = (GfioFixture *) gf_fileio_get_udta(io);
	return feof(fx->file) ? GF_TRUE : GF_FALSE;
}

static GfioFixture *make_gfio_fixture(void)
{
	GfioFixture *fx;
	GF_SAFEALLOC(fx, GfioFixture);
	assert_not_null(fx);
	if (!fx) return NULL;
	test_defer(free_gfio_fixture, fx);
	fx->file = fopen(UT_GFIO_FILE, "wb");
	assert_not_null(fx->file);
	if (!fx->file) return NULL;
	fclose(fx->file);
	fx->file = NULL;
	fx->io = gf_fileio_new(UT_GFIO_FILE, fx, gfio_open, gfio_seek, gfio_read, gfio_write, gfio_tell, gfio_eof, NULL);
	assert_not_null(fx->io);
	if (!fx->io) return NULL;
	return fx;
}

/* gf_isom_open(GF_ISOM_OPEN_WRITE) on a gfio:// URL must open the resource in a
writable mode. Pre-patch the datamap forced GF_ISOM_DATA_MAP_READ and the open
mode was "rb". */
unittest(isom_gfio_write_opens_writable)
{
	GfioFixture *fx = make_gfio_fixture();
	GF_ISOFile *mov;

	assert_not_null(fx);
	if (!fx) return;
	mov = gf_isom_open(gf_fileio_url(fx->io), GF_ISOM_OPEN_WRITE, NULL);
	assert_not_null(mov);
	if (!mov) return;
	assert_equal(fx->first_open_mode[0], 'w', "%c");
	gf_isom_close(mov);
}

/* Full round trip: write a track with samples through the writable GFIO, close,
reopen for read and verify the sample payloads byte for byte. */
unittest(isom_gfio_write_round_trip)
{
	GfioFixture *fx = make_gfio_fixture();
	GF_ISOFile *mov;
	GF_GenericSampleDescription desc = {0};
	u8 data[UT_SAMPLE_SIZE];
	u32 track = 0, desc_index = 0, i;
	GF_Err e;

	assert_not_null(fx);
	if (!fx) return;
	mov = gf_isom_open(gf_fileio_url(fx->io), GF_ISOM_OPEN_WRITE, NULL);
	assert_not_null(mov);
	if (!mov) return;

	track = gf_isom_new_track(mov, 0, GF_ISOM_MEDIA_VISUAL, 1000);
	assert_true(track != 0);
	if (!track) return;
	desc.codec_tag = GF_4CC('t', 'e', 's', 't');
	e = gf_isom_new_generic_sample_description(mov, track, NULL, NULL, &desc, &desc_index);
	assert_equal(e, GF_OK, "%d");
	if (e) return;

	for (i=0; i<UT_NB_SAMPLES; i++) {
		GF_ISOSample samp = {0};
		memset(data, (int) i + 1, sizeof(data));
		samp.data = data;
		samp.dataLength = UT_SAMPLE_SIZE;
		samp.DTS = i * 32;
		samp.IsRAP = RAP;
		e = gf_isom_add_sample(mov, track, desc_index, &samp);
		assert_equal(e, GF_OK, "%d");
		if (e) return;
	}

	e = gf_isom_close(mov);
	assert_equal(e, GF_OK, "%d");
	if (e) return;

	mov = gf_isom_open(gf_fileio_url(fx->io), GF_ISOM_OPEN_READ, NULL);
	assert_not_null(mov);
	if (!mov) return;
	assert_equal(gf_isom_get_track_count(mov), 1, "%u");
	assert_equal(gf_isom_get_sample_count(mov, track), UT_NB_SAMPLES, "%u");
	for (i=0; i<UT_NB_SAMPLES; i++) {
		GF_ISOSample *samp = gf_isom_get_sample(mov, track, i + 1, NULL);
		assert_not_null(samp);
		if (!samp) return;
		assert_equal(samp->dataLength, UT_SAMPLE_SIZE, "%u");
		memset(data, (int) i + 1, sizeof(data));
		assert_equal_mem(samp->data, data, UT_SAMPLE_SIZE);
		gf_isom_sample_del(&samp);
	}
	gf_isom_close(mov);
}

#else
unittest_disabled(isom_gfio_write_opens_writable, "ISO media write disabled")
unittest_disabled(isom_gfio_write_round_trip, "ISO media write disabled")
#endif