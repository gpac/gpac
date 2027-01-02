#include "tests.h"

#if !defined(GPAC_DISABLE_ISOM) && !defined(GPAC_DISABLE_ISOM_WRITE)

#include <gpac/internal/isomedia_dev.h>

/* stsz->alloc_size must always describe the capacity of stsz->sizes:
   stbl_AddSize() only grows the table when sampleCount == alloc_size
   before writing sizes[sampleCount]. A stale larger alloc_size left
   behind by a collapse to a constant size (gf_isom_refresh_size_info)
   must not survive the compact-to-vector transitions. */
unittest(stsz_alloc_size_tracks_sizes_capacity)
{
	GF_SampleSizeBox stsz = {0};

	/* Constant size with a stale larger capacity, as after a refresh
	   collapse freed a bigger table. Appending a byte rewrites the
	   table with exactly sampleCount entries. */
	stsz.sampleCount = 4;
	stsz.sampleSize = 10;
	stsz.alloc_size = 8;
	assert_equal(stbl_SampleSizeAppend(&stsz, 1), GF_OK, "%d");
	assert_not_null(stsz.sizes);
	assert_equal(stsz.alloc_size, 4, "%u");
	assert_equal(stsz.sizes[3], 11, "%u");

	/* Adding a sample must grow the table, not write past it. */
	assert_equal(stbl_AddSize(&stsz, 5, 10, 1), GF_OK, "%d");
	assert_equal(stsz.sampleCount, 5, "%u");
	assert_greater_equal(stsz.alloc_size, 5, "%u");
	assert_equal(stsz.sizes[4], 10, "%u");
	gf_free(stsz.sizes);

	/* Rewriting a constant-size table in stbl_SetSampleSize has the
	   same exact-size allocation. */
	memset(&stsz, 0, sizeof(stsz));
	stsz.sampleCount = 3;
	stsz.sampleSize = 10;
	stsz.alloc_size = 8;
	assert_equal(stbl_SetSampleSize(&stsz, 2, 11), GF_OK, "%d");
	assert_not_null(stsz.sizes);
	assert_equal(stsz.alloc_size, 3, "%u");
	assert_equal(stsz.sizes[1], 11, "%u");
	gf_free(stsz.sizes);

	/* Removing the last sample frees the table and its capacity. */
	memset(&stsz, 0, sizeof(stsz));
	{
		GF_SampleTableBox stbl = {0};
		stbl.SampleSize = &stsz;
		stsz.sampleCount = 1;
		stsz.alloc_size = 8;
		stsz.sizes = (u32 *) gf_malloc(sizeof(u32));
		assert_not_null(stsz.sizes);
		stsz.sizes[0] = 10;
		assert_equal(stbl_RemoveSize(&stbl, 1, 1), GF_OK, "%d");
		assert_true(stsz.sizes == NULL);
		assert_equal(stsz.alloc_size, 0, "%u");
		assert_equal(stsz.sampleCount, 0, "%u");
	}
}

#else
unittest_disabled(stsz_alloc_size_tracks_sizes_capacity, "ISO media write disabled")
#endif
