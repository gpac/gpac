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

static void test_mpd_del(void *mpd)
{
	gf_mpd_del(mpd);
}

static void test_dom_del(void *dom)
{
	gf_xml_dom_del(dom);
}

static void test_file_close(void *file)
{
	gf_fclose(file);
}

static GF_MPD *dasher_test_mpd_from_string(const char *xml, GF_DOMParser *dom)
{
	GF_MPD *mpd;
	assert_equal(gf_xml_dom_parse_string(dom, (char *) xml), GF_OK, "%d");
	mpd = gf_mpd_new();
	test_defer(test_mpd_del, mpd);
	assert_equal(gf_mpd_init_from_dom(gf_xml_dom_get_root(dom), mpd, NULL), GF_OK, "%d");
	return mpd;
}

//a Period restored from a context, written again: mimeType on the AdaptationSet or on the
//Representations, never on both (ISO/IEC 23009-1 5.3.3.1)
unittest(dasher_reload_mime_type_on_one_level)
{
	static const char *state =
		"<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"dynamic\" profiles=\"urn:mpeg:dash:profile:isoff-live:2011\">"
		"<Period id=\"p1\" duration=\"PT6S\">"
		//shared by all representations: the writer moved it to the set
		"<AdaptationSet id=\"1\" mimeType=\"video/mp4\">"
		"<Representation id=\"v1\" bandwidth=\"1000\"/>"
		"<Representation id=\"v2\" bandwidth=\"2000\"/>"
		"</AdaptationSet>"
		//a representation with its own value keeps it
		"<AdaptationSet id=\"2\" mimeType=\"audio/mp4\">"
		"<Representation id=\"a1\" bandwidth=\"100\"/>"
		"<Representation id=\"a2\" bandwidth=\"200\" mimeType=\"audio/webm\"/>"
		"</AdaptationSet>"
		"</Period>"
		"</MPD>";
	GF_DOMParser *dom = gf_xml_dom_new();
	GF_DOMParser *dom_out = gf_xml_dom_new();
	GF_MPD *mpd, *written;
	GF_MPD_Period *period;
	GF_MPD_AdaptationSet *set;
	FILE *out;
	char text[4096];
	size_t len;
	u32 i, j;

	test_defer(test_dom_del, dom);
	test_defer(test_dom_del, dom_out);
	mpd = dasher_test_mpd_from_string(state, dom);
	period = gf_list_get(mpd->periods, 0);
	assert_not_null(period);
	for (i=0; i<gf_list_count(period->adaptation_sets); i++)
		dasher_reload_set_mime_type(gf_list_get(period->adaptation_sets, i));

	out = gf_file_temp(NULL);
	assert_not_null(out);
	test_defer(test_file_close, out);
	assert_equal(gf_mpd_write(mpd, out, GF_FALSE), GF_OK, "%d");
	gf_fseek(out, 0, SEEK_SET);
	len = gf_fread(text, sizeof(text)-1, out);
	text[len] = 0;

	written = dasher_test_mpd_from_string(text, dom_out);
	period = gf_list_get(written->periods, 0);
	assert_not_null(period);
	assert_equal(gf_list_count(period->adaptation_sets), 2u, "%u");
	for (i=0; i<2; i++) {
		set = gf_list_get(period->adaptation_sets, i);
		for (j=0; j<gf_list_count(set->representations); j++) {
			GF_MPD_Representation *rep = gf_list_get(set->representations, j);
			assert_false(set->mime_type && rep->mime_type);
		}
	}

	set = gf_list_get(period->adaptation_sets, 0);
	assert_not_null(set->mime_type);
	assert_equal_str(set->mime_type, "video/mp4");

	set = gf_list_get(period->adaptation_sets, 1);
	assert_true(set->mime_type == NULL);
	assert_equal_str(((GF_MPD_Representation *) gf_list_get(set->representations, 0))->mime_type, "audio/mp4");
	assert_equal_str(((GF_MPD_Representation *) gf_list_get(set->representations, 1))->mime_type, "audio/webm");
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
unittest_disabled(dasher_reload_mime_type_on_one_level, "DASH segmenter disabled")
#endif // GPAC_DISABLE_DASHER
