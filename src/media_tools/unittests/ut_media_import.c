#include "tests.h"
#include <gpac/isomedia.h>
#include <gpac/media_tools.h>

#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE) && !defined(GPAC_DISABLE_MEDIA_IMPORT)

#include "../media_import.c"

/* Regression test for #4124: gf_media_import_chapters_file() copied from
sL + 1 where sL = strchr(sL, ',') was unchecked. A ZoomPlayer 'AddChapter' or
'AddChapterBySecond' line without a comma (eg "AddChapter(1)") made sL NULL
and gf_strcpy read from address 0x1. Malformed lines must be skipped or
imported with their sscanf-derived values instead of crashing. */

#define UT_CHAP_FILE "ut-media-import.chap"
#define UT_MOV_FILE "ut-media-import.mp4"

/* Run the chapters import on the given file content into a new writable
movie. The caller checks the result and closes the movie. */
static GF_ISOFile *import_from_content(const char *content, GF_ISOFile **out_mov)
{
	FILE *f = gf_fopen(UT_CHAP_FILE, "wt");
	GF_ISOFile *mov = NULL;
	GF_MediaImporter import = {0};
	GF_Err e;

	assert_not_null(f);
	if (!f) return NULL;
	fwrite(content, 1, strlen(content), f);
	gf_fclose(f);

	mov = gf_isom_open(UT_MOV_FILE, GF_ISOM_OPEN_WRITE, NULL);
	assert_not_null(mov);
	if (!mov) return NULL;
	*out_mov = mov;

	import.dest = mov;
	import.in_name = UT_CHAP_FILE;
	/* fixed fps avoids the track-scan guess on an empty movie */
	import.video_fps.num = 25;
	import.video_fps.den = 1;
	e = gf_media_import_chapters_file(&import);
	assert_equal(e, GF_OK, "%d");
	return mov;
}

static void del_files(void *ptr)
{
	(void) ptr;
	gf_file_delete(UT_CHAP_FILE);
	gf_file_delete(UT_MOV_FILE);
}

/* 'AddChapter(1)' has no comma: pre-patch this read from 0x1 (SEGV under ASan) */
unittest(media_import_chapters_add_chapter_missing_comma)
{
	GF_ISOFile *mov = NULL;

	test_defer(del_files, NULL);
	mov = import_from_content("AddChapter(1)\n", &mov);
	if (!mov) return;
	assert_equal(gf_isom_get_chapter_count(mov, 0), 1, "%u");
	gf_isom_close(mov);
}

/* same defect in the AddChapterBySecond branch */
unittest(media_import_chapters_add_chapter_by_second_missing_comma)
{
	GF_ISOFile *mov = NULL;

	test_defer(del_files, NULL);
	mov = import_from_content("AddChapterBySecond(2)\n", &mov);
	if (!mov) return;
	assert_equal(gf_isom_get_chapter_count(mov, 0), 1, "%u");
	gf_isom_close(mov);
}

/* valid ZoomPlayer chapter lines with a comma must keep their titles */
unittest(media_import_chapters_zoomplayer_valid)
{
	GF_ISOFile *mov = NULL;
	u64 ts = 0;
	const char *name = NULL;
	GF_Err e;

	test_defer(del_files, NULL);
	mov = import_from_content("AddChapter(0,Intro)\nAddChapterBySecond(3,Three)\nAddChapterByTime(0,0,4,Four)\n", &mov);
	if (!mov) return;
	assert_equal(gf_isom_get_chapter_count(mov, 0), 3, "%u");
	e = gf_isom_get_chapter(mov, 0, 1, &ts, &name);
	assert_equal(e, GF_OK, "%d");
	assert_equal(ts, (u64) 0, "%llu");
	assert_equal_str(name, "Intro");
	e = gf_isom_get_chapter(mov, 0, 2, &ts, &name);
	assert_equal(e, GF_OK, "%d");
	assert_equal(ts, (u64) 3000, "%llu");
	assert_equal_str(name, "Three");
	e = gf_isom_get_chapter(mov, 0, 3, &ts, &name);
	assert_equal(e, GF_OK, "%d");
	assert_equal(ts, (u64) 4000, "%llu");
	assert_equal_str(name, "Four");
	gf_isom_close(mov);
}

#else
unittest_disabled(media_import_chapters_add_chapter_missing_comma, "isom write or media import disabled")
unittest_disabled(media_import_chapters_add_chapter_by_second_missing_comma, "isom write or media import disabled")
unittest_disabled(media_import_chapters_zoomplayer_valid, "isom write or media import disabled")
#endif