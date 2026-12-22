#include "tests.h"

#ifndef GPAC_DISABLE_DASHER

#include "../dasher.c"

//ssr live edge must advertise part count before it is known
unittest(dasher_ssr_live_edge_estimate)
{
	static const struct {
		Bool ssr, previous, previous_edge;
		u32 previous_duration, previous_parts;
		GF_Fraction cdur;
		u32 expected_parts;
	} cases[] = {
		{GF_TRUE, GF_TRUE , GF_FALSE, 2000, 7, {1, 2}, 7}, /* reuse actual count */
		{GF_TRUE, GF_FALSE, GF_FALSE,    0, 0, {1, 2}, 4}, /* first segment */
		{GF_TRUE, GF_FALSE, GF_FALSE,    0, 0, {3, 4}, 3}, /* round up */
		{GF_TRUE, GF_TRUE , GF_FALSE, 1000, 7, {1, 2}, 4}, /* duration mismatch */
		{GF_TRUE, GF_TRUE , GF_TRUE , 2000, 7, {1, 2}, 4}, /* previous edge */
		{GF_TRUE, GF_TRUE , GF_FALSE, 2000, 0, {1, 2}, 4}, /* unknown count */
		{GF_FALSE, GF_TRUE, GF_FALSE, 2000, 7, {1, 2}, 0},
		{GF_TRUE, GF_FALSE, GF_FALSE,    0, 0, {0, 1}, 0},
		{GF_TRUE, GF_FALSE, GF_FALSE,    0, 0, {1, 0}, 0},
		{GF_TRUE, GF_FALSE, GF_FALSE,    0, 0, {1, 10000}, 0} /* rescaled to zero */
	};

	u32 i;
	for (i=0; i<GF_ARRAY_LENGTH(cases); i++) {
		GF_DasherCtx ctx = {0};
		GF_DashStream ds = {0};
		GF_MPD_AdaptationSet set = {0};
		GF_MPD_Representation rep = {0};
		GF_MPD_SegmentTemplate tpl = {0};
		GF_MPD_SegmentTimeline tl = {0};
		GF_MPD_SegmentTimelineEntry prev = {0}, *edge;
		tl.entries = gf_list_new();
		set.representations = gf_list_new();
		gf_list_add(set.representations, &rep);
		set.ssr_mode = cases[i].ssr;
		rep.segment_template = &tpl;
		tpl.segment_timeline = &tl;
		ctx.tpl = GF_TRUE;
		ctx.cdur = cases[i].cdur;
		ds.set = &set;
		ds.rep = &rep;
		ds.stl = GF_TRUE;
		ds.timescale = ds.mpd_timescale = 1000;
		ds.dash_dur = (GF_Fraction) {2, 1};
		ds.seg_start_time = 2000;
		if (cases[i].previous) {
			prev.duration = cases[i].previous_duration;
			prev.nb_parts = cases[i].previous_parts;
			prev.is_ll_edge = cases[i].previous_edge;
			gf_list_add(tl.entries, &prev);
		}

		dasher_insert_timeline_entry(&ctx, &ds, GF_TRUE);
		assert_equal(gf_list_count(tl.entries), (cases[i].previous ? 2u : 1u), "%u");
		edge = gf_list_last(tl.entries);
		assert_not_null(edge);
		if (edge && edge != &prev) {
			assert_true(edge->is_ll_edge);
			assert_true(ds.last_stl_is_ll);
			assert_equal(edge->start_time, (u64)2000, LLU);
			assert_equal(edge->duration, 2000u, "%u");
			assert_equal(edge->nb_parts, cases[i].expected_parts, "%u");
			gf_free(edge);
		}
		gf_list_del(tl.entries);
		gf_list_del(set.representations);
	}
}

unittest(dasher_ssr_live_edge_fragment_count)
{
	u32 i;
	for (i=0; i<2; i++) {
		GF_DasherCtx ctx = {0};
		GF_DashStream ds = {0};
		GF_DASH_SegmentContext sctx = {0};
		GF_MPD_AdaptationSet set = {0};
		GF_MPD_SegmentTemplate tpl = {0};
		GF_MPD_SegmentTimeline tl = {0};
		GF_MPD_SegmentTimelineEntry completed = {0}, edge = {0}, later = {0};
		ctx.tpl = GF_TRUE;
		ds.set = &set;
		set.ssr_mode = GF_TRUE;
		set.segment_template = &tpl;
		tpl.segment_timeline = &tl;
		tl.entries = gf_list_new();
		completed.duration = 2000;
		edge.start_time = 2000;
		edge.duration = i ? 1000 : 2000;
		edge.is_ll_edge = GF_TRUE;
		edge.nb_parts = 4;
		later.start_time = 4000;
		later.duration = 2000;
		gf_list_add(tl.entries, &completed);
		gf_list_add(tl.entries, &edge);
		/* Other representations can insert entries after the live edge. */
		gf_list_add(tl.entries, &later);
		sctx.stl_start = completed.start_time;
		sctx.nb_frags = 6;

		dasher_set_timeline_parts(&ctx, &ds, &sctx);
		assert_equal(completed.nb_parts, 6u, "%u");
		assert_equal(edge.nb_parts, (i ? 4u : 6u), "%u");
		assert_true(edge.is_ll_edge);
		assert_equal(later.nb_parts, 0u, "%u");
		assert_equal(gf_list_count(tl.entries), 3u, "%u");
		gf_list_del(tl.entries);
	}
}

unittest(dasher_scte35_boundary_uses_first_sap_at_or_after_splice)
{
	const u64 splice_time_90k = 6330602;

	/* A predictive packet after the cue cannot start an independently decodable
	 * HLS segment. */
	assert_false(dasher_scte35_boundary_due(6332400, 90000, GF_FILTER_SAP_NONE, splice_time_90k));

	/* A SAP before the requested splice point is still too early. */
	assert_false(dasher_scte35_boundary_due(6330000, 90000, GF_FILTER_SAP_1, splice_time_90k));

	/* Exact and slightly-later SAPs are valid boundaries. The latter models the
	 * real broadcast sample where the cue is about 20 ms before the IDR. */
	assert_true(dasher_scte35_boundary_due(6330602, 90000, GF_FILTER_SAP_1, splice_time_90k));
	assert_true(dasher_scte35_boundary_due(6332400, 90000, GF_FILTER_SAP_1, splice_time_90k));

	/* Comparison is timescale-safe. 70.36 s in a 1 kHz stream is after the
	 * 70.340022 s SCTE splice time. */
	assert_true(dasher_scte35_boundary_due(70360, 1000, GF_FILTER_SAP_1, splice_time_90k));
	assert_false(dasher_scte35_boundary_due(70300, 1000, GF_FILTER_SAP_1, splice_time_90k));
}

/* Multiple future SCTE breaks must be queued, not discarded while the
 * first break's start/end boundaries are pending. */
static void test_scte35_del_list(GF_List *list)
{
    if (!list) return;
    while (gf_list_count(list)) gf_free(gf_list_pop_front(list));
    gf_list_del(list);
}

unittest(dasher_scte35_multi_break_ordering_dedup_and_renditions)
{
    GF_List *a=NULL, *seen_a=NULL, *b=NULL, *seen_b=NULL;
    u64 when = 0;
    /* Both events are announced before the first splice RAP. */
    assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_VISUAL, 100, 180000, 90000, 0, &a, &seen_a), GF_OK, "%d");
    assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_VISUAL, 101, 360000, 180000, 0, &a, &seen_a), GF_OK, "%d");
    assert_equal(gf_list_count(a), 4, "%d");
    /* Events may arrive out of timestamp order on another representation. */
    assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_VISUAL, 101, 360000, 180000, 0, &b, &seen_b), GF_OK, "%d");
    assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_VISUAL, 100, 180000, 90000, 0, &b, &seen_b), GF_OK, "%d");
    assert_equal(gf_list_count(b), 4, "%d");
    /* Repeated event, even after its start has been consumed, cannot re-arm. */
    assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_VISUAL, 100, 180000, 90000, 0, &a, &seen_a), GF_OK, "%d");
    assert_equal(gf_list_count(a), 4, "%d");
    assert_true(dasher_scte35_next_cut(a, &when));
    assert_equal(when, (u64)180000, LLU);
    assert_false(dasher_scte35_consume_due(a, 180000, 90000, GF_FILTER_SAP_NONE));
    assert_false(dasher_scte35_consume_due(a, 179999, 90000, GF_FILTER_SAP_1));
    assert_true(dasher_scte35_consume_due(a, 180000, 90000, GF_FILTER_SAP_1));
    assert_true(dasher_scte35_next_cut(a, &when));
    assert_equal(when, (u64)270000, LLU);
    assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_VISUAL, 100, 180000, 90000, 0, &a, &seen_a), GF_OK, "%d");
    assert_equal(gf_list_count(a), 3, "%d");
    assert_true(dasher_scte35_consume_due(a, 270000, 90000, GF_FILTER_SAP_1));
    assert_true(dasher_scte35_next_cut(a, &when));
    assert_equal(when, (u64)360000, LLU);
    assert_true(dasher_scte35_consume_due(a, 360000, 90000, GF_FILTER_SAP_1));
    assert_true(dasher_scte35_next_cut(a, &when));
    assert_equal(when, (u64)540000, LLU);
    assert_true(dasher_scte35_consume_due(a, 540000, 90000, GF_FILTER_SAP_1));
    assert_false(dasher_scte35_next_cut(a, &when));

    /* If several transitions occur before the same SAP, only one cut. */
    assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_VISUAL, 102, 630000, 5000, 0, &a, &seen_a), GF_OK, "%d");
    assert_true(dasher_scte35_consume_due(a, 640000, 90000, GF_FILTER_SAP_1));
    assert_false(dasher_scte35_next_cut(a, &when));
    /* Audio never independently schedules video RAP cuts. */
    assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_AUDIO, 100, 180000, 90000, 0, &a, &seen_a), GF_OK, "%d");
    assert_false(dasher_scte35_next_cut(a, &when));
    test_scte35_del_list(a); test_scte35_del_list(seen_a);
    test_scte35_del_list(b); test_scte35_del_list(seen_b);
}

unittest(dasher_ssai_common_cut_clock_and_audio_sample_tolerance)
{
	const u64 cut = 6332400;
	assert_false(dasher_ssai_boundary_reached(6332399, 90000, cut));
	assert_true(dasher_ssai_boundary_reached(6332400, 90000, cut));
	assert_true(dasher_ssai_boundary_reached(3377280, 48000, cut));
	assert_false(dasher_ssai_boundary_reached(3377279, 48000, cut));
}

unittest(dasher_scte35_live_history_bounded_and_stale_replay)
{
    GF_List *pending=NULL, *seen=NULL;
    u64 watermark=0;
    u32 i;
    /* Long-lived channel: after each completed break, history is reclaimed. */
    for (i=0; i<4096; i++) {
        u64 at = 180000ULL + 360000ULL*i;
        assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_VISUAL,
            i+1, at, 90000, watermark, &pending, &seen), GF_OK, "%d");
        assert_equal(gf_list_count(pending), 2, "%u");
        assert_true(dasher_scte35_consume_due(pending, at, 90000, GF_FILTER_SAP_1));
        watermark=at;
        dasher_scte35_prune_seen(seen, watermark);
        assert_equal(gf_list_count(seen), 1, "%u");
        assert_true(dasher_scte35_consume_due(pending, at+90000, 90000, GF_FILTER_SAP_1));
        watermark=at+90000;
        dasher_scte35_prune_seen(seen, watermark);
        assert_equal(gf_list_count(pending), 0, "%u");
        assert_equal(gf_list_count(seen), 0, "%u");
        /* Repeated copies arriving after retirement must not re-arm. */
        assert_equal(dasher_scte35_schedule_boundary(GF_TRUE, GF_STREAM_VISUAL,
            i+1, at, 90000, watermark, &pending, &seen), GF_OK, "%d");
        assert_equal(gf_list_count(pending), 0, "%u");
    }
    test_scte35_del_list(pending);
    test_scte35_del_list(seen);
}

unittest(dasher_scte35_f16_independent_rendition_origins)
{
    /* F16 source SCTE event PTS, independent video/audio media origins.
     * Both next physical boundaries follow the same 90k event. */
    const u64 event90k = 8076794552ULL;
    const u64 vstart = 8076796350ULL;
    const u64 astart = 8076797417ULL;
    const u64 vfirst = 8070463950ULL;
    const u64 afirst = 8070192137ULL;
    const u64 vevt = dasher_scte35_translate_event(event90k, 90000, vfirst, vfirst, 0, 0, GF_FALSE, 90000);
    const u64 aevt = dasher_scte35_translate_event(event90k, 90000, afirst, afirst, 0, 0, GF_FALSE, 90000);
    const u64 vnext = vstart-vfirst, anext = astart-afirst;
    assert_equal(vevt, (u64)6330602, LLU);
    assert_equal(aevt, (u64)6602415, LLU);
    assert_true(dasher_scte35_transition_at_segment(vevt, vnext, GF_TRUE, vnext-228000));
    assert_true(dasher_scte35_transition_at_segment(aevt, anext, GF_TRUE, anext-226800));
    assert_false(dasher_scte35_transition_at_segment(aevt, anext-226800, GF_TRUE, anext-453600));
}

unittest(dasher_scte35_mpd_scale_and_no_duplicate_boundary)
{
    const u64 evt = dasher_scte35_translate_event(8076794552ULL, 90000,
        8070192137ULL, 8070192137ULL, 0, 0, GF_FALSE, 1000);
    assert_equal(evt, (u64)73360, LLU);
    assert_true(dasher_scte35_transition_at_segment(100, 100, GF_TRUE, 90));
    assert_false(dasher_scte35_transition_at_segment(100, 101, GF_TRUE, 100));
    assert_true(dasher_scte35_transition_at_segment(10, 12, GF_FALSE, 0));
}
/* with a segment timeline, the first S element is the segment numbered startNumber: when the first entries
leave the manifest (dasher_purge_segments), startNumber must move with them, in dynamic mode too, and the final
flush to static must not move it again; without a timeline startNumber stays during the live session, since the
numbers follow from the period start. With keep_segs the move to static lists the hidden segments again
(dasher_update_mpd) and startNumber goes back to the first one. When the state is reloaded
(dasher_reload_timeline_start_number), startNumber is the number of the first segment in the state */
static void startnum_list_del(void *list)
{
	gf_list_del(list);
}

static void startnum_free(void *ptr)
{
	gf_free(ptr);
}

static void startnum_free_all(void *list)
{
	while (gf_list_count(list)) gf_free(gf_list_pop_back(list));
	gf_list_del(list);
}

/* three 2 s segments, 0-2 s, 2-4 s and 4-6 s, numbered from first_num, without files (manifest-only) */
static GF_List *startnum_segments(u32 first_num)
{
	u32 i;
	GF_List *list = gf_list_new();
	test_defer(startnum_free_all, list);
	for (i=0; i<3; i++) {
		GF_DASH_SegmentContext *sctx;
		GF_SAFEALLOC(sctx, GF_DASH_SegmentContext);
		assert_not_null(sctx);
		sctx->time = 2000*i;
		sctx->dur = 2000;
		sctx->seg_num = first_num + i;
		gf_list_add(list, sctx);
	}
	return list;
}

/* the timeline of these segments as the dasher stores it: one entry with a repeat count, or one entry per
segment with keep_segs (dasher_insert_timeline_entry does not merge them, so that they can be hidden one by one) */
static void startnum_timeline(GF_MPD_SegmentTimeline *timeline, Bool per_segment)
{
	u32 i;
	timeline->entries = gf_list_new();
	test_defer(startnum_free_all, timeline->entries);
	for (i=0; i<(per_segment ? 3 : 1); i++) {
		GF_MPD_SegmentTimelineEntry *entry;
		GF_SAFEALLOC(entry, GF_MPD_SegmentTimelineEntry);
		assert_not_null(entry);
		entry->start_time = 2000*i;
		entry->duration = 2000;
		entry->repeat_count = per_segment ? 0 : 2;
		gf_list_add(timeline->entries, entry);
	}
}

/* startNumber and the first S element of the manifest as a client gets it (without line breaks): with a timeline,
the first S element must be the segment numbered startNumber */
static void startnum_check_print(GF_MPD *mpd, u32 start_number, const char *first_s)
{
	char buf[4096], szStart[50], *s;
	size_t size;
	FILE *f = gf_file_temp(NULL);
	assert_not_null(f);
	assert_equal(gf_mpd_write(mpd, f, GF_TRUE), GF_OK, "%d");
	size = (size_t) gf_ftell(f);
	gf_fseek(f, 0, SEEK_SET);
	if (size >= sizeof(buf)) size = sizeof(buf) - 1;
	size = gf_fread(buf, size, f);
	gf_fclose(f);
	buf[size] = 0;
	sprintf(szStart, "startNumber=\"%u\"", start_number);
	assert_not_null(strstr(buf, szStart));
	s = strstr(buf, "<S ");
	assert_not_null(s);
	assert_true(!strncmp(s, first_s, strlen(first_s)));
}

enum {
	STARTNUM_NO_TIMELINE = 0,
	/* timeline and start number in the set's template */
	STARTNUM_SET,
	/* timeline in the set's template, start number in the representation's (one template per representation) */
	STARTNUM_REP,
};

/* nb_old_purged: segments purged before the state was saved by a version that moved startNumber only at the flush
to static: the state has startNumber 1, the segments in its list are numbered from 1+nb_old_purged and segsPurged
has the count */
static void purge_start_number_case(u32 mode, Bool keep_segs, u32 nb_old_purged, u32 expected_live, u32 expected_static)
{
	GF_DasherCtx ctx = {0};
	GF_DasherPeriod period = {0};
	GF_MPD mpd = {0};
	GF_MPD_Period mpd_period = {0};
	GF_DashStream ds = {0};
	GF_MPD_Representation rep = {0};
	GF_DASH_SegmenterContext rep_ctx = {0};
	GF_MPD_AdaptationSet set = {0};
	GF_MPD_SegmentTemplate set_template = {0}, rep_template = {0}, *numbered;
	GF_MPD_SegmentTimeline timeline = {0};
	u64 period_dur;
	/* keep_segs keeps the expired segments in the list */
	u32 nb_kept = keep_segs ? 3 : 1;
	Bool has_tl = (mode != STARTNUM_NO_TIMELINE) ? GF_TRUE : GF_FALSE;
	/* the S elements: the third segment after the purge, the second and third once the flush to static lists the
	second one again with keep_segs, all three after the move to static */
	const char *s_third = "<S t=\"4000\" d=\"2000\"/>";
	const char *s_static = keep_segs ? "<S t=\"2000\" d=\"2000\" r=\"1\"/>" : s_third;

	/* the lists are freed when the test ends, also when an assertion aborts it */
	period.streams = gf_list_new();
	test_defer(startnum_list_del, period.streams);
	gf_list_add(period.streams, &ds);
	period.period = &mpd_period;
	mpd.periods = gf_list_new();
	test_defer(startnum_list_del, mpd.periods);
	gf_list_add(mpd.periods, &mpd_period);
	mpd.type = GF_MPD_TYPE_DYNAMIC;
	mpd.xml_namespace = "urn:mpeg:dash:schema:mpd:2011";
	mpd_period.adaptation_sets = gf_list_new();
	test_defer(startnum_list_del, mpd_period.adaptation_sets);
	gf_list_add(mpd_period.adaptation_sets, &set);
	set.representations = gf_list_new();
	test_defer(startnum_list_del, set.representations);
	gf_list_add(set.representations, &rep);
	ctx.current_period = &period;
	ctx.mpd = &mpd;
	ctx.dmode = GF_MPD_TYPE_DYNAMIC;
	ctx.tsb = 3;
	ctx.keep_segs = keep_segs;

	set.segment_template = &set_template;
	set_template.timescale = 1000;
	numbered = &set_template;
	if (has_tl) {
		startnum_timeline(&timeline, keep_segs);
		set_template.segment_timeline = &timeline;
	}
	if (mode == STARTNUM_REP) {
		set_template.start_number = (u32) -1;
		rep.segment_template = &rep_template;
		rep_template.start_number = (u32) -1;
		numbered = &rep_template;
	}
	numbered->start_number = 1;
	rep.id = "1";
	rep.dasher_ctx = &rep_ctx;
	rep_ctx.segs_purged = nb_old_purged;
	rep.state_seg_list = startnum_segments(1 + nb_old_purged);
	ds.set = &set;
	ds.owns_set = GF_TRUE;
	ds.rep = &rep;
	ds.mpd_timescale = 1000;
	ds.max_period_dur = 6000;

	/* the state is reloaded, then dasher_reload_context gives the count to the stream */
	dasher_reload_timeline_start_number(&mpd);
	assert_equal(numbered->start_number, (has_tl ? 1 + nb_old_purged : 1), "%u");
	assert_equal(rep_ctx.segs_purged, (has_tl ? 0 : nb_old_purged), "%u");
	ds.nb_segments_purged = rep_ctx.segs_purged;

	/* 8 s into the period with a 3 s timeshift buffer: the two segments ending before 5 s expire */
	period_dur = 8000;
	dasher_purge_segments(&ctx, &period_dur);
	assert_equal(gf_list_count(rep.state_seg_list), nb_kept, "%u");
	assert_equal(numbered->start_number, expected_live, "%u");
	if (has_tl) startnum_check_print(&mpd, expected_live, s_third);

	/* the state saved now and reloaded before the period ends: the reload does not count anything again, and
	neither does the next purge with keep_segs, whose hidden segments are back in the list after the reload */
	if (has_tl) {
		assert_equal(rep_ctx.segs_purged, 0, "%u");
		dasher_set_tsb_first_entry(&rep, &set, 0);
		dasher_reload_timeline_start_number(&mpd);
		assert_equal(numbered->start_number, (keep_segs ? 1 + nb_old_purged : expected_live), "%u");
		ds.nb_segments_purged = rep_ctx.segs_purged;
	}

	/* nothing more expires at the next manifest update */
	period_dur = 8000;
	dasher_purge_segments(&ctx, &period_dur);
	assert_equal(numbered->start_number, expected_live, "%u");
	if (has_tl) startnum_check_print(&mpd, expected_live, s_third);
	if (mode == STARTNUM_REP)
		assert_equal(set_template.start_number, (u32) -1, "%u");

	/* final flush to static, nothing more expires */
	ctx.dmode = GF_MPD_TYPE_DYNAMIC_LAST;
	period_dur = 6000;
	dasher_purge_segments(&ctx, &period_dur);
	assert_equal(numbered->start_number, expected_static, "%u");
	if (has_tl) startnum_check_print(&mpd, expected_static, s_static);
	if (keep_segs && has_tl)
		assert_equal(numbered->start_number, 1 + nb_old_purged + rep.tsb_first_entry, "%u");

	if (keep_segs) {
		/* end of a dmode=dynauto session: the static manifest lists all the segments again */
		ctx.move_to_static = GF_TRUE;
		dasher_update_mpd(&ctx);
		test_defer(startnum_free, mpd.profiles);
		assert_equal(rep.tsb_first_entry, 0, "%u");
		assert_equal(set_template.tsb_first_entry, 0, "%u");
		assert_equal(numbered->start_number, 1 + nb_old_purged, "%u");
		if (has_tl) startnum_check_print(&mpd, 1 + nb_old_purged, "<S t=\"0\" d=\"2000\" r=\"2\"/>");
	}
}

unittest(dasher_purge_moves_timeline_start_number)
{
	/* timeline: the first listed segment is the third one, live and after the flush */
	purge_start_number_case(STARTNUM_SET, GF_FALSE, 0, 3, 3);
	purge_start_number_case(STARTNUM_REP, GF_FALSE, 0, 3, 3);
	/* no timeline: start number moved only at the flush to static, as before */
	purge_start_number_case(STARTNUM_NO_TIMELINE, GF_FALSE, 0, 1, 3);
	purge_start_number_case(STARTNUM_NO_TIMELINE, GF_TRUE, 0, 1, 1);
}

unittest(dasher_purge_keep_segs_timeline_start_number)
{
	/* keep_segs hides the expired segments from the manifest instead of removing them: at the flush the
	period is 6 s long, the timeshift buffer starts at 3 s and the second segment is listed again */
	purge_start_number_case(STARTNUM_SET, GF_TRUE, 0, 3, 2);
	purge_start_number_case(STARTNUM_REP, GF_TRUE, 0, 3, 2);
}

unittest(dasher_reload_state_with_purge_count)
{
	/* four segments purged before, counted in a state saved by an older version with startNumber 1 */
	purge_start_number_case(STARTNUM_SET, GF_FALSE, 4, 7, 7);
	purge_start_number_case(STARTNUM_REP, GF_TRUE, 4, 7, 6);
	/* no timeline: the count is added at the flush to static, as before */
	purge_start_number_case(STARTNUM_NO_TIMELINE, GF_FALSE, 4, 1, 7);
}

/* a past period whose set has two representations sharing the set's timeline: the timeline loses one
entry per expired segment, not one per segment of each representation, and startNumber moves once.
nb_old_purged: as in purge_start_number_case, the period was the current one when an older version saved the
state, which the new period reloads */
static void past_period_case(u32 nb_old_purged)
{
	GF_DasherCtx ctx = {0};
	GF_DasherPeriod period = {0};
	GF_MPD mpd = {0};
	GF_MPD_Period past_period = {0}, current_period = {0};
	GF_DashStream ds = {0};
	GF_MPD_Representation rep1 = {0}, rep2 = {0};
	GF_DASH_SegmenterContext rep1_ctx = {0}, rep2_ctx = {0};
	GF_MPD_AdaptationSet set = {0};
	GF_MPD_SegmentTemplate set_template = {0};
	GF_MPD_SegmentTimeline timeline = {0};
	GF_MPD_SegmentTimelineEntry *entry;
	u64 period_dur;

	period.streams = gf_list_new();
	test_defer(startnum_list_del, period.streams);
	/* a stream of the current period without segments yet */
	gf_list_add(period.streams, &ds);
	period.period = &current_period;
	mpd.periods = gf_list_new();
	test_defer(startnum_list_del, mpd.periods);
	gf_list_add(mpd.periods, &past_period);
	gf_list_add(mpd.periods, &current_period);
	mpd.type = GF_MPD_TYPE_DYNAMIC;
	mpd.xml_namespace = "urn:mpeg:dash:schema:mpd:2011";
	ctx.current_period = &period;
	ctx.mpd = &mpd;
	ctx.dmode = GF_MPD_TYPE_DYNAMIC;
	ctx.tsb = 3;

	past_period.duration = 6000;
	current_period.start = 6000;
	/* the current period has nothing to print yet */
	current_period.skip_serialize = GF_TRUE;
	past_period.adaptation_sets = gf_list_new();
	test_defer(startnum_list_del, past_period.adaptation_sets);
	gf_list_add(past_period.adaptation_sets, &set);
	set.representations = gf_list_new();
	test_defer(startnum_list_del, set.representations);
	gf_list_add(set.representations, &rep1);
	gf_list_add(set.representations, &rep2);
	startnum_timeline(&timeline, GF_FALSE);
	set_template.segment_timeline = &timeline;
	set_template.timescale = 1000;
	set_template.start_number = 1;
	set.segment_template = &set_template;
	rep1.id = "1";
	rep2.id = "2";
	rep1.dasher_ctx = &rep1_ctx;
	rep2.dasher_ctx = &rep2_ctx;
	rep1_ctx.segs_purged = rep2_ctx.segs_purged = nb_old_purged;
	rep1.state_seg_list = startnum_segments(1 + nb_old_purged);
	rep2.state_seg_list = startnum_segments(1 + nb_old_purged);

	dasher_reload_timeline_start_number(&mpd);
	assert_equal(set_template.start_number, 1 + nb_old_purged, "%u");
	assert_equal(rep1_ctx.segs_purged, 0, "%u");
	assert_equal(rep2_ctx.segs_purged, 0, "%u");

	/* 2 s into the current period with a 3 s timeshift buffer: the past period's segments ending
	before its 5 s mark expire, its last segment stays */
	period_dur = 2000;
	dasher_purge_segments(&ctx, &period_dur);
	assert_equal(gf_list_count(mpd.periods), 2, "%u");
	assert_equal(gf_list_count(rep1.state_seg_list), 1, "%u");
	assert_equal(gf_list_count(rep2.state_seg_list), 1, "%u");
	assert_equal(gf_list_count(timeline.entries), 1, "%u");
	entry = gf_list_get(timeline.entries, 0);
	assert_not_null(entry);
	assert_equal(entry->repeat_count, 0, "%u");
	assert_equal((u32) entry->start_time, 4000, "%u");
	assert_equal(set_template.start_number, 3 + nb_old_purged, "%u");
	startnum_check_print(&mpd, 3 + nb_old_purged, "<S t=\"4000\" d=\"2000\"/>");

	/* saved and reloaded: nothing is counted again */
	dasher_reload_timeline_start_number(&mpd);
	assert_equal(set_template.start_number, 3 + nb_old_purged, "%u");
}

unittest(dasher_purge_past_period_shared_timeline)
{
	past_period_case(0);
	past_period_case(2);
}

#else
unittest_disabled(dasher_ssr_live_edge_estimate, "DASH segmenter disabled")
unittest_disabled(dasher_ssr_live_edge_fragment_count, "DASH segmenter disabled")
unittest_disabled(dasher_scte35_boundary_uses_first_sap_at_or_after_splice, "DASH segmenter disabled")
unittest_disabled(dasher_scte35_multi_break_ordering_dedup_and_renditions, "DASH segmenter disabled")
unittest_disabled(dasher_ssai_common_cut_clock_and_audio_sample_tolerance, "DASH segmenter disabled")
unittest_disabled(dasher_scte35_live_history_bounded_and_stale_replay, "DASH segmenter disabled")
unittest_disabled(dasher_scte35_f16_independent_rendition_origins, "DASH segmenter disabled")
unittest_disabled(dasher_scte35_mpd_scale_and_no_duplicate_boundary, "DASH segmenter disabled")
unittest_disabled(dasher_purge_moves_timeline_start_number, "DASH segmenter disabled")
unittest_disabled(dasher_purge_keep_segs_timeline_start_number, "DASH segmenter disabled")
unittest_disabled(dasher_reload_state_with_purge_count, "DASH segmenter disabled")
unittest_disabled(dasher_purge_past_period_shared_timeline, "DASH segmenter disabled")
#endif // GPAC_DISABLE_DASHER
