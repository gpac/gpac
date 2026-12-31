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

//samples skipped at the start of a stream must not wrap the period minimum
unittest(dasher_period_minimum_with_skipped_samples)
{
	assert_equal(dasher_apply_skip(0, -312), (u64)0, LLU); /* Opus priming */
	assert_equal(dasher_apply_skip(312, -312), (u64)0, LLU);
	assert_equal(dasher_apply_skip(6000, -4080), (u64)1920, LLU); /* video starting 1920 after the audio */
	assert_equal(dasher_apply_skip(6000, 0), (u64)6000, LLU);
	assert_equal(dasher_apply_skip(6000, 175920), (u64)6000, LLU); /* a delay is not applied */
}

//first presentation time = segment time + origin, whatever the segment times are counted from
unittest(dasher_time_origin_counts_first_pts_once)
{
	static const struct {
		u64 first_cts, first_dts;
		s64 pts_minus_cts;
		u64 expected_origin;
	} cases[] = {
		{ 6000, 0,  -6000, 0},      /* edit equal to the composition offset */
		{ 6000, 0,  -4080, 0},      /* shorter edit, presented at 1920 */
		{ 6000, 0, 175920, 181920}, /* delay */
		{    0, 0,   -312, 0},      /* audio priming */
		{96000, 90000, -6000, 90000},
		{96000, 90000,     0, 96000},
		{96000, 96000,  -312, 95688}, /* joined after its start, first sample presented before its DTS */
		{ 6000, 3000,  -1000,  3000}  /* skip shorter than the composition offset, not starting at 0 */
	};
	u32 i;
	for (i=0; i<GF_ARRAY_LENGTH(cases); i++) {
		GF_DashStream ds = {0};
		s64 pts = (s64) cases[i].first_cts + cases[i].pts_minus_cts;
		u64 first_pts = (pts>0) ? (u64) pts : 0;
		u64 origin;
		ds.first_cts = cases[i].first_cts;
		ds.first_dts = cases[i].first_dts;
		ds.pts_minus_cts = cases[i].pts_minus_cts;
		origin = dasher_get_time_origin(&ds, first_pts);
		assert_equal(origin, cases[i].expected_origin, LLU);
		assert_equal(dasher_translate_cts(&ds, ds.first_cts) + origin, first_pts, LLU);
		//and it holds for the samples that follow
		if (pts>=0)
			assert_equal(dasher_translate_cts(&ds, ds.first_cts + 96000) + origin, first_pts + 96000, LLU);
	}
}

//a period lasts until the end of its last segment, whatever the segment times are counted from
unittest(dasher_period_end_from_period_start)
{
	static const struct {
		u64 first_cts, first_dts;
		s64 pts_minus_cts;
		u64 period_pto_ms;
		u64 expected_end_ms;
	} cases[] = {
		{10080, 10000,  -40, 10000, 5040}, /* joined period, skip shorter than the composition offset */
		{10080, 10000,  -80, 10000, 5000}, /* skip equal to the composition offset */
		{10080, 10000,    0, 10000, 5080},
		{10000, 10000,  -20,  9980, 5000}, /* first sample presented before its DTS */
		{   80,     0,  -40,    40, 5000}, /* period starting with the stream, at 40 ms */
		{ 1960,  1960,    0,    40, 6920}  /* stream starting 1920 ms after the period */
	};
	//same as the source timescale, and different
	static const u32 mpd_timescales[] = {12000, 1000, 90000};
	u32 i, j;
	for (i=0; i<GF_ARRAY_LENGTH(cases); i++) {
		for (j=0; j<GF_ARRAY_LENGTH(mpd_timescales); j++) {
			GF_DashStream ds = {0};
			ds.timescale = 12000;
			ds.mpd_timescale = mpd_timescales[j];
			ds.first_cts = cases[i].first_cts * 12;
			ds.first_dts = cases[i].first_dts * 12;
			ds.pts_minus_cts = cases[i].pts_minus_cts * 12;
			ds.presentation_time_offset = dasher_get_time_origin(&ds, ds.first_cts + ds.pts_minus_cts);
			ds.period_pto = gf_timestamp_rescale(cases[i].period_pto_ms, 1000, ds.mpd_timescale);
			//5 s of media
			dasher_update_end_pts(&ds, dasher_translate_cts(&ds, ds.first_cts + 60000) + ds.presentation_time_offset, ds.timescale);
			ds.end_pts = ds.current_end_pts;
			assert_equal(dasher_get_period_end(&ds), cases[i].expected_end_ms, LLU);
		}
	}
}

//streams muxed together: the period lasts until the end of the one that ends last
unittest(dasher_period_end_of_muxed_streams)
{
	GF_DashStream ds = {0};
	ds.timescale = 12800;
	ds.mpd_timescale = 12800;
	//video from 2 s to 7 s
	dasher_update_end_pts(&ds, 7*12800, 12800);
	//audio from 0 s to 7 s, then the same with a longer audio
	dasher_update_end_pts(&ds, 7*48000, 48000);
	ds.end_pts = ds.current_end_pts;
	assert_equal(dasher_get_period_end(&ds), (u64)7000, LLU);
	dasher_update_end_pts(&ds, 8*48000, 48000);
	//only what is in a complete segment counts
	assert_equal(dasher_get_period_end(&ds), (u64)7000, LLU);
	ds.end_pts = ds.current_end_pts;
	assert_equal(dasher_get_period_end(&ds), (u64)8000, LLU);
	//exact when neither timescale can express the other time: 12.5 s in 1/20 s, from 1.04 s in 1/25 s
	ds.end_pts.num = 250;
	ds.end_pts.den = 20;
	ds.mpd_timescale = 25;
	ds.period_pto = 0;
	assert_equal(dasher_get_period_end(&ds), (u64)12500, LLU);
	ds.period_pto = 26;
	assert_equal(dasher_get_period_end(&ds), (u64)11460, LLU);
	//high timescales
	ds.end_pts.num = (u64) 7*4000000 + 3840000;
	ds.end_pts.den = 4000000;
	ds.mpd_timescale = 4000000;
	ds.period_pto = 4000000;
	assert_equal(dasher_get_period_end(&ds), (u64)6960, LLU);
	ds.end_pts.num = (s64) 1000000000 * 3600 + 500000000;
	ds.end_pts.den = 1000000000;
	ds.mpd_timescale = 90000;
	ds.period_pto = 0;
	assert_equal(dasher_get_period_end(&ds), (u64)3600500, LLU);
	//the highest timescales, without a common divisor: 1.5 s, from 0.25 s
	ds.end_pts.num = (u64) 0xFFFFFFFF + 0x7FFFFFFF;
	ds.end_pts.den = 0xFFFFFFFF;
	ds.mpd_timescale = 0xFFFFFFFE;
	ds.period_pto = 0;
	assert_equal(dasher_get_period_end(&ds), (u64)1499, LLU);
	ds.period_pto = 0x3FFFFFFF;
	assert_equal(dasher_get_period_end(&ds), (u64)1250, LLU);
	//a period cannot end before it starts
	ds.end_pts.num = 250;
	ds.end_pts.den = 20;
	ds.mpd_timescale = 25;
	ds.period_pto = 25*13;
	assert_equal(dasher_get_period_end(&ds), (u64)0, LLU);
}

//the end of the last complete segment is saved as it is: it cannot be computed from the next DTS
unittest(dasher_period_end_kept_in_state)
{
	GF_DasherCtx ctx = {0};
	GF_DasherPeriod period = {0};
	GF_DashStream ds = {0}, reloaded = {0};
	GF_MPD mpd = {0};
	GF_MPD_Representation rep = {0};
	GF_MPD_SegmentTemplate tpl = {0};
	GF_DASH_SegmenterContext state = {0};
	period.streams = gf_list_new();
	gf_list_add(period.streams, &ds);
	ctx.mpd = &mpd;
	ctx.current_period = &period;
	state.init_seg = state.src_url = state.template_seg = (char *) "";
	rep.dasher_ctx = &state;

	//first sample at CTS 10.08 s and DTS 10 s, skip of 40 ms, period starting at 10 s
	ds.rep = &rep;
	ds.rep_init = GF_TRUE;
	ds.timescale = ds.mpd_timescale = 1000;
	ds.first_cts = 10080;
	ds.first_dts = 10000;
	ds.pts_minus_cts = -40;
	ds.period_pto = 10000;
	ds.presentation_time_offset = dasher_get_time_origin(&ds, 10040);
	//5 s of media
	dasher_update_end_pts(&ds, dasher_translate_cts(&ds, 15080) + ds.presentation_time_offset, ds.timescale);
	ds.end_pts = ds.current_end_pts;
	ds.est_next_dts = 5000;
	assert_equal(dasher_get_period_end(&ds), (u64)5040, LLU);
	dasher_context_update_period_end(&ctx);

	reloaded.timescale = reloaded.mpd_timescale = 1000;
	reloaded.first_cts = state.first_cts;
	reloaded.first_dts = state.first_dts;
	reloaded.pts_minus_cts = -40;
	rep.segment_template = &tpl;
	tpl.presentation_time_offset = 10000;
	dasher_reload_times(&reloaded, &rep, NULL);
	assert_equal(reloaded.presentation_time_offset, ds.presentation_time_offset, LLU);
	assert_equal(dasher_get_period_end(&reloaded), (u64)5040, LLU);

	//a longer stream muxed with this one
	dasher_update_end_pts(&ds, (u64) 16*48000, 48000);
	ds.end_pts = ds.current_end_pts;
	dasher_context_update_period_end(&ctx);
	dasher_reload_times(&reloaded, &rep, NULL);
	assert_equal(dasher_get_period_end(&reloaded), (u64)6000, LLU);

	//state written by a version that did not save these times: close to the end of the media, not 0
	state.time_origin = 0;
	state.end_pts.num = 0;
	state.end_pts.den = 0;
	dasher_reload_times(&reloaded, &rep, NULL);
	assert_equal(reloaded.presentation_time_offset, ds.presentation_time_offset, LLU);
	assert_equal(dasher_get_period_end(&reloaded), (u64)5000, LLU);

	//nor the place of the segment times in the period: with this one, the first segment is 40 ms after its start
	rep.period_shift = 1;
	dasher_reload_times(&reloaded, &rep, NULL);
	assert_equal(rep.timescale, reloaded.timescale, "%u");
	assert_equal((s64) dasher_translate_cts(&reloaded, 10080) + rep.period_shift, (s64)40, LLD);
	//a period starting 6 s earlier
	tpl.presentation_time_offset = 4000;
	dasher_reload_times(&reloaded, &rep, NULL);
	assert_equal((s64) dasher_translate_cts(&reloaded, 10080) + rep.period_shift, (s64)6040, LLD);
	//a period start that wrapped around, saved by these versions: the period starts at 0
	tpl.presentation_time_offset = (u64) -312;
	dasher_reload_times(&reloaded, &rep, NULL);
	assert_equal(tpl.presentation_time_offset, (u64)0, LLU);
	assert_equal((s64) dasher_translate_cts(&reloaded, 10080) + rep.period_shift, (s64)10040, LLD);
	assert_equal(dasher_get_period_end(&reloaded), (u64)15000, LLU);
	gf_list_del(period.streams);
}

//the representation inherits the presentationTimeOffset of its set when it has none
unittest(dasher_period_start_inherited_from_set)
{
	GF_MPD_AdaptationSet set = {0};
	GF_MPD_Representation rep = {0};
	GF_MPD_SegmentTemplate set_tpl = {0}, rep_tpl = {0};
	GF_MPD_SegmentList set_list = {0}, rep_list = {0};
	assert_true(dasher_find_pto(&rep, &set) == NULL);

	set.segment_template = &set_tpl;
	assert_true(dasher_find_pto(&rep, &set) == NULL);
	set_tpl.presentation_time_offset = 1000;
	assert_true(dasher_find_pto(&rep, &set) == &set_tpl.presentation_time_offset);
	rep.segment_template = &rep_tpl;
	assert_true(dasher_find_pto(&rep, &set) == &set_tpl.presentation_time_offset);
	rep_tpl.presentation_time_offset = 2000;
	assert_true(dasher_find_pto(&rep, &set) == &rep_tpl.presentation_time_offset);

	set.segment_template = rep.segment_template = NULL;
	set.segment_list = &set_list;
	rep.segment_list = &rep_list;
	set_list.presentation_time_offset = 3000;
	assert_true(dasher_find_pto(&rep, &set) == &set_list.presentation_time_offset);
	rep_list.presentation_time_offset = 4000;
	assert_true(dasher_find_pto(&rep, &set) == &rep_list.presentation_time_offset);
}

//the time of a segment is in the MPD timescale and counts from the start of its stream, its duration is in the timescale of the stream
unittest(dasher_purge_uses_period_time)
{
	GF_DasherCtx ctx = {0};
	GF_DasherPeriod period = {0};
	GF_MPD mpd = {0};
	GF_MPD_Representation rep = {0};
	u32 i;
	period.streams = gf_list_new();
	ctx.mpd = &mpd;
	ctx.current_period = &period;
	//10 segments of 2 s, in a stream that starts 6 s after the period
	rep.timescale = 90000;
	rep.period_shift = 6000;
	rep.state_seg_list = gf_list_new();
	for (i=0; i<10; i++) {
		GF_DASH_SegmentContext *sctx;
		GF_SAFEALLOC(sctx, GF_DASH_SegmentContext);
		assert_true(sctx != NULL);
		sctx->time = 2000*i;
		sctx->dur = 180000;
		gf_list_add(rep.state_seg_list, sctx);
	}
	//the first one ends at 8 s
	dasher_purge_rep(&ctx, &rep, NULL, 1000, 8, NULL);
	assert_equal(gf_list_count(rep.state_seg_list), 10, "%u");
	dasher_purge_rep(&ctx, &rep, NULL, 1000, 14.5, NULL);
	assert_equal(gf_list_count(rep.state_seg_list), 6, "%u");
	while (gf_list_count(rep.state_seg_list))
		gf_free(gf_list_pop_back(rep.state_seg_list));
	gf_list_del(rep.state_seg_list);
	gf_list_del(period.streams);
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
unittest_disabled(dasher_period_minimum_with_skipped_samples, "DASH segmenter disabled")
unittest_disabled(dasher_time_origin_counts_first_pts_once, "DASH segmenter disabled")
unittest_disabled(dasher_period_end_from_period_start, "DASH segmenter disabled")
unittest_disabled(dasher_period_end_of_muxed_streams, "DASH segmenter disabled")
unittest_disabled(dasher_period_end_kept_in_state, "DASH segmenter disabled")
unittest_disabled(dasher_period_start_inherited_from_set, "DASH segmenter disabled")
unittest_disabled(dasher_purge_uses_period_time, "DASH segmenter disabled")
#endif // GPAC_DISABLE_DASHER
