/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.
 *
 * Ghoti.io Markup is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Markup is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file
 *
 * Scroll and view progress timelines (animation/timeline.h) against Scroll-driven Animations 1, the normalization of an effect's timing for a progress-based timeline (Web Animations 2, "Animations"), and
 * the Animation on such a timeline (the attachment range, the auto-aligned start time, the time a scroll offset gives). The geometry of the numbers is that of a pinned probe of Chromium 156 (a 100px
 * scroller with 500px of content, a subject of 50px at 200px): the expected values are what it answered for `animation-timeline: scroll()` and `view()` with the same ranges.
 */

#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "../tree_test_support.h"

#include <ghoti.io/markup/animation.h>

namespace {

GMARK_Anim_Time T(double v) {
  return GMARK_Anim_Time{true, v};
}

const GMARK_Anim_Time kNone{false, 0};

/* the probe's scroller: 100 px of scrollport over 500 px of content (400 px of scroll), at an offset */
GMARK_Anim_Scroll_Geometry scroller(double offset) {
  GMARK_Anim_Scroll_Geometry g{};
  g.scrollable = true;
  g.scroll_offset = offset;
  g.scrollable_size = 500;
  g.container_size = 100;
  return g;
}

GMARK_Anim_Timeline scroll_tl(double offset) {
  GMARK_Anim_Timeline t{};
  t.kind = GMARK_ANIM_TIMELINE_SCROLL;
  t.geometry.scroller = scroller(offset);
  return t;
}

/* the probe's subject: 50 px at 200 px from the start of the content, no insets */
GMARK_Anim_Timeline view_tl(double offset, double inset_start = 0, double inset_end = 0) {
  GMARK_Anim_Timeline t{};
  t.kind = GMARK_ANIM_TIMELINE_VIEW;
  t.geometry.scroller = scroller(offset);
  t.geometry.has_subject = true;
  t.geometry.subject_start = 200;
  t.geometry.subject_size = 50;
  t.geometry.inset_start = inset_start;
  t.geometry.inset_end = inset_end;
  return t;
}

/* the geometry of a view timeline, kept alive for the call (a temporary's address is no argument) */
const GMARK_Anim_View_Geometry * vg(double offset, double inset_start = 0, double inset_end = 0) {
  static thread_local GMARK_Anim_Timeline keep[4];
  static thread_local int n = 0;
  keep[n % 4] = view_tl(offset, inset_start, inset_end);
  return &keep[n++ % 4].geometry;
}

const GMARK_Anim_Timeline * tl(const GMARK_Anim_Timeline & t) {
  static thread_local GMARK_Anim_Timeline keep[4];
  static thread_local int n = 0;
  keep[n % 4] = t;
  return &keep[n++ % 4];
}

double pct(const GMARK_Anim_Timeline & t) {
  const GMARK_Anim_Time c = gmark_anim_timeline_time(&t);
  return c.resolved ? c.ms : std::nan("");
}

GMARK_Anim_Range_Offset off(GMARK_Anim_Range_Name name, double percent, double length = 0) {
  GMARK_Anim_Range_Offset o{};
  o.name = name;
  o.percent = percent;
  o.length = length;
  return o;
}

const GMARK_Anim_Range_Offset kNormal = [] {
  GMARK_Anim_Range_Offset o{};
  o.normal = true;
  return o;
}();

}  // namespace

/* ---- scroll progress timelines ---- */

TEST(AnimTimeline, AScrollTimelineIsTheScrollOffsetOverTheScrollableDistance) {
  EXPECT_DOUBLE_EQ(pct(scroll_tl(0)), 0.0);
  EXPECT_DOUBLE_EQ(pct(scroll_tl(100)), 25.0);
  EXPECT_DOUBLE_EQ(pct(scroll_tl(200)), 50.0);
  EXPECT_DOUBLE_EQ(pct(scroll_tl(400)), 100.0);
  EXPECT_DOUBLE_EQ(pct(scroll_tl(500)), 125.0) << "the model does not clamp what the host measured (an overscroll)";
}

TEST(AnimTimeline, AScrollTimelineIsInactiveWithoutAScrollContainerOrWithoutOverflow) {
  GMARK_Anim_Timeline t = scroll_tl(10);
  t.geometry.scroller.scrollable = false;
  EXPECT_FALSE(gmark_anim_timeline_time(&t).resolved) << "not a scroll container in the axis";
  t = scroll_tl(0);
  t.geometry.scroller.scrollable_size = 100;
  EXPECT_FALSE(gmark_anim_timeline_time(&t).resolved) << "the 0% and 100% positions coincide";
  t.geometry.scroller.scrollable_size = 50;
  EXPECT_FALSE(gmark_anim_timeline_time(&t).resolved) << "content smaller than the container: nothing to scroll";
  t = scroll_tl(0);
  t.geometry.scroller.scroll_offset = std::numeric_limits<double>::infinity();
  EXPECT_FALSE(gmark_anim_timeline_time(&t).resolved) << "an offset that is not a number is no geometry";
  EXPECT_FALSE(gmark_anim_timeline_time(nullptr).resolved);
}

/* ---- view progress timelines ---- */

TEST(AnimTimeline, AViewTimelineIsTheCoverRangeOfTheSubject) {
  /* cover: 100 .. 250 px (the box's start edge meets the end of the scrollport; its end edge meets the start): the probe's F lines */
  double lo, hi;
  ASSERT_TRUE(gmark_anim_view_range(vg(0), GMARK_ANIM_RANGE_COVER, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 100);
  EXPECT_DOUBLE_EQ(hi, 250);
  EXPECT_NEAR(pct(view_tl(0)), -66.6667, 1e-3);
  EXPECT_NEAR(pct(view_tl(50)), -33.3333, 1e-3);
  EXPECT_DOUBLE_EQ(pct(view_tl(100)), 0.0);
  EXPECT_NEAR(pct(view_tl(150)), 33.3333, 1e-3);
  EXPECT_NEAR(pct(view_tl(200)), 66.6667, 1e-3);
  EXPECT_DOUBLE_EQ(pct(view_tl(250)), 100.0);
  EXPECT_NEAR(pct(view_tl(400)), 200.0, 1e-9) << "a view timeline goes past 100% when the subject has left";
}

TEST(AnimTimeline, TheNamedRangesOfAViewTimelineAreWhereTheSpecificationPutsTheirEdges) {
  /* the scrollport is [0,100], the box [200,250] - p: its start meets the end of the scrollport at p = 100, the end edge meets its end at 150, the start edges meet at 200, the box's end meets the start at 250 */
  struct { GMARK_Anim_Range_Name name; double lo, hi; } expect[] = {
    {GMARK_ANIM_RANGE_ENTIRE, 100, 250},
    {GMARK_ANIM_RANGE_COVER, 100, 250},
    {GMARK_ANIM_RANGE_CONTAIN, 150, 200},
    {GMARK_ANIM_RANGE_ENTRY, 100, 150},
    {GMARK_ANIM_RANGE_EXIT, 200, 250},
    {GMARK_ANIM_RANGE_ENTRY_CROSSING, 100, 150},
    {GMARK_ANIM_RANGE_EXIT_CROSSING, 200, 250},
  };
  for (const auto & e : expect) {
    double lo = -1, hi = -1;
    ASSERT_TRUE(gmark_anim_view_range(vg(0), e.name, &lo, &hi)) << e.name;
    EXPECT_DOUBLE_EQ(lo, e.lo) << e.name;
    EXPECT_DOUBLE_EQ(hi, e.hi) << e.name;
  }
}

TEST(AnimTimeline, ContainIsTheEarliestToTheLatestOfTheTwoPositionsWhereASubjectLargerThanTheScrollportCoversIt) {
  /* a 300 px subject at 200 in a 100 px scrollport: the end edges meet at 400, the start edges at 200: contain runs from the earliest (200) to the latest (400), and entry and entry-crossing differ */
  GMARK_Anim_Timeline t = view_tl(0);
  t.geometry.subject_size = 300;
  double lo, hi;
  ASSERT_TRUE(gmark_anim_view_range(&t.geometry, GMARK_ANIM_RANGE_CONTAIN, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 200);
  EXPECT_DOUBLE_EQ(hi, 400);
  ASSERT_TRUE(gmark_anim_view_range(&t.geometry, GMARK_ANIM_RANGE_ENTRY, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 100);
  EXPECT_DOUBLE_EQ(hi, 200);
  ASSERT_TRUE(gmark_anim_view_range(&t.geometry, GMARK_ANIM_RANGE_ENTRY_CROSSING, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 100);
  EXPECT_DOUBLE_EQ(hi, 400) << "the end edge of the box crosses the end of the scrollport last";
  ASSERT_TRUE(gmark_anim_view_range(&t.geometry, GMARK_ANIM_RANGE_EXIT_CROSSING, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 200);
  EXPECT_DOUBLE_EQ(hi, 500);
}

TEST(AnimTimeline, TheInsetsMoveTheVisibilityRange) {
  double lo, hi;
  ASSERT_TRUE(gmark_anim_view_range(vg(0, 10, 20), GMARK_ANIM_RANGE_COVER, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 120) << "an end inset of 20 makes the box meet the end of the range 20 px sooner: s - c + b";
  EXPECT_DOUBLE_EQ(hi, 240) << "a start inset of 10: s + z - a";
  EXPECT_TRUE(gmark_anim_view_range(vg(0, -50, -50), GMARK_ANIM_RANGE_COVER, &lo, &hi)) << "an outset";
  EXPECT_DOUBLE_EQ(lo, 50);
  EXPECT_DOUBLE_EQ(hi, 300);
}

TEST(AnimTimeline, AViewTimelineIsInactiveWithoutASubjectAScrollContainerOrAnExtent) {
  GMARK_Anim_Timeline t = view_tl(0);
  t.geometry.has_subject = false;
  EXPECT_FALSE(gmark_anim_timeline_time(&t).resolved);
  t = view_tl(0);
  t.geometry.scroller.scrollable = false;
  EXPECT_FALSE(gmark_anim_timeline_time(&t).resolved);
  t = view_tl(0);
  t.geometry.scroller.scrollable_size = 100;
  EXPECT_FALSE(gmark_anim_timeline_time(&t).resolved);
  t = view_tl(0);
  t.geometry.subject_size = -150 + 0;
  t.geometry.inset_start = 0;
  t.geometry.subject_size = 0;
  t.geometry.inset_end = 0;
  t.geometry.subject_start = 100;
  /* a box of no size at 100 with the scrollport of 100: cover is [0, 100]... the range itself is not empty */
  EXPECT_TRUE(gmark_anim_timeline_time(&t).resolved);
  t.geometry.inset_start = 0;
  t.geometry.inset_end = 100;
  t.geometry.subject_start = 100;
  t.geometry.subject_size = 0;
  /* cover start = s - c + b = 100, cover end = s + z - a = 100: the two positions coincide */
  EXPECT_FALSE(gmark_anim_timeline_time(&t).resolved);
  double lo, hi;
  EXPECT_FALSE(gmark_anim_view_range(vg(0), (GMARK_Anim_Range_Name)99, &lo, &hi));
}

TEST(AnimTimeline, AScrollTimelineHasTheWholeTimelineAsItsOnlyRange) {
  double lo, hi;
  ASSERT_TRUE(gmark_anim_timeline_range(tl(scroll_tl(0)), GMARK_ANIM_RANGE_ENTIRE, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 0);
  EXPECT_DOUBLE_EQ(hi, 400);
  EXPECT_FALSE(gmark_anim_timeline_range(tl(scroll_tl(0)), GMARK_ANIM_RANGE_COVER, &lo, &hi));
}

/* ---- the attachment range ---- */

TEST(AnimTimeline, AnAttachmentRangeOfPercentagesOfAScrollTimelineIsThosePercentages) {
  double s, e;
  ASSERT_TRUE(gmark_anim_timeline_attachment_range(tl(scroll_tl(0)), nullptr, nullptr, &s, &e));
  EXPECT_DOUBLE_EQ(s, 0);
  EXPECT_DOUBLE_EQ(e, 100);
  const GMARK_Anim_Range_Offset a = off(GMARK_ANIM_RANGE_ENTIRE, 20), b = off(GMARK_ANIM_RANGE_ENTIRE, 80);
  ASSERT_TRUE(gmark_anim_timeline_attachment_range(tl(scroll_tl(0)), &a, &b, &s, &e));
  EXPECT_DOUBLE_EQ(s, 20) << "the probe's E: animation-range: 20% 80%";
  EXPECT_DOUBLE_EQ(e, 80);
  const GMARK_Anim_Range_Offset px = off(GMARK_ANIM_RANGE_ENTIRE, 0, 100);
  ASSERT_TRUE(gmark_anim_timeline_attachment_range(tl(scroll_tl(0)), &px, &kNormal, &s, &e));
  EXPECT_DOUBLE_EQ(s, 25) << "a length is a distance of scrolling: 100 px of 400";
  const GMARK_Anim_Range_Offset back_a = off(GMARK_ANIM_RANGE_ENTIRE, 80), back_b = off(GMARK_ANIM_RANGE_ENTIRE, 20);
  ASSERT_TRUE(gmark_anim_timeline_attachment_range(tl(scroll_tl(0)), &back_a, &back_b, &s, &e));
  EXPECT_DOUBLE_EQ(s, 80);
  EXPECT_DOUBLE_EQ(e, 80) << "an end before the start is a range of no length at the start";
}

TEST(AnimTimeline, AnAttachmentRangeOfNamedRangesIsMeasuredInThePercentOfTheWholeTimeline) {
  double s, e;
  /* the probe's G: animation-range: entry, which is `entry 0% entry 100%`: 0% .. 33.3333% of the cover range */
  const GMARK_Anim_Range_Offset a = off(GMARK_ANIM_RANGE_ENTRY, 0), b = off(GMARK_ANIM_RANGE_ENTRY, 100);
  ASSERT_TRUE(gmark_anim_timeline_attachment_range(tl(view_tl(0)), &a, &b, &s, &e));
  EXPECT_DOUBLE_EQ(s, 0);
  EXPECT_NEAR(e, 33.3333, 1e-3);
  /* the probe's H: animation-range: contain 10px exit 50%: 40% .. 83.3333% */
  const GMARK_Anim_Range_Offset h1 = off(GMARK_ANIM_RANGE_CONTAIN, 0, 10), h2 = off(GMARK_ANIM_RANGE_EXIT, 50);
  ASSERT_TRUE(gmark_anim_timeline_attachment_range(tl(view_tl(0)), &h1, &h2, &s, &e));
  EXPECT_DOUBLE_EQ(s, 40);
  EXPECT_NEAR(e, 83.3333, 1e-3);
  /* a named range a scroll timeline does not have is `normal` */
  ASSERT_TRUE(gmark_anim_timeline_attachment_range(tl(scroll_tl(0)), &a, &b, &s, &e));
  EXPECT_DOUBLE_EQ(s, 0);
  EXPECT_DOUBLE_EQ(e, 100);
  GMARK_Anim_Timeline off_tl = view_tl(0);
  off_tl.geometry.has_subject = false;
  EXPECT_FALSE(gmark_anim_timeline_attachment_range(&off_tl, &a, &b, &s, &e)) << "an inactive timeline has no range";
}

/* ---- normalizing the timing ---- */

TEST(AnimTimeline, TheTimingOfAnEffectOnAProgressBasedTimelineFillsTheTimeline) {
  GMARK_Anim_Effect_Timing t = gmark_anim_timing_default(), n;
  t.duration_auto = false;
  t.duration = 1000;
  t.delay = 200;
  ASSERT_EQ(gmark_anim_timing_normalize(&t, 100, &n), GMARK_ANIM_OK);
  EXPECT_NEAR(n.duration, 83.3333, 1e-3) << "the probe's B: 1s with a delay of 200ms is 83.3333% after 16.6667%";
  EXPECT_NEAR(n.delay, 16.6667, 1e-3);
  EXPECT_DOUBLE_EQ(n.end_delay, 0);
  EXPECT_FALSE(n.duration_auto);
  t = gmark_anim_timing_default();
  t.duration_auto = false;
  t.duration = 3000;
  t.delay = 1000;
  ASSERT_EQ(gmark_anim_timing_normalize(&t, 100, &n), GMARK_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 75) << "the probe's J";
  EXPECT_DOUBLE_EQ(n.delay, 25);
  t = gmark_anim_timing_default();
  t.duration_auto = false;
  t.duration = 1000;
  t.delay = 200;
  t.end_delay = 300;
  t.iterations = 2;
  ASSERT_EQ(gmark_anim_timing_normalize(&t, 100, &n), GMARK_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.delay, 200.0 / 2500 * 100);
  EXPECT_DOUBLE_EQ(n.duration, 1000.0 / 2500 * 100);
  EXPECT_DOUBLE_EQ(n.end_delay, 300.0 / 2500 * 100);
  EXPECT_DOUBLE_EQ(n.iterations, 2);
}

TEST(AnimTimeline, AnAutoDurationIsTheRangeDividedByTheIterationCountAndTheDelaysAreDropped) {
  GMARK_Anim_Effect_Timing t = gmark_anim_timing_default(), n;
  t.delay = 200;
  t.end_delay = 50;
  t.iterations = 2;
  ASSERT_EQ(gmark_anim_timing_normalize(&t, 60, &n), GMARK_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 30) << "the probe's C (two iterations) in a range of 60%";
  EXPECT_DOUBLE_EQ(n.delay, 0) << "\"it is not possible to mix time and proportions\"";
  EXPECT_DOUBLE_EQ(n.end_delay, 0);
  t.iterations = std::numeric_limits<double>::infinity();
  ASSERT_EQ(gmark_anim_timing_normalize(&t, 100, &n), GMARK_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 0) << "the probe's D: an infinite count makes each iteration and the active duration zero";
  t.iterations = 0;
  ASSERT_EQ(gmark_anim_timing_normalize(&t, 100, &n), GMARK_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 0);
}

TEST(AnimTimeline, ATimingWithNoProportionIsZeroAndABadDurationIsInvalid) {
  GMARK_Anim_Effect_Timing t = gmark_anim_timing_default(), n;
  t.duration_auto = false;
  t.duration = 1000;
  t.iterations = std::numeric_limits<double>::infinity();
  t.delay = 10;
  ASSERT_EQ(gmark_anim_timing_normalize(&t, 100, &n), GMARK_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 0) << "an infinite end time has no proportion";
  EXPECT_DOUBLE_EQ(n.delay, 0);
  t.iterations = 1;
  t.duration = 0;
  t.delay = 0;
  ASSERT_EQ(gmark_anim_timing_normalize(&t, 100, &n), GMARK_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 0) << "zero over zero";
  EXPECT_EQ(gmark_anim_timing_normalize(&t, -1, &n), GMARK_ANIM_INVALID);
  EXPECT_EQ(gmark_anim_timing_normalize(&t, std::nan(""), &n), GMARK_ANIM_INVALID);
  EXPECT_EQ(gmark_anim_timing_normalize(nullptr, 100, &n), GMARK_ANIM_INVALID);
}

/* ---- an Animation on a progress-based timeline ---- */

namespace {

struct P {
  GMARK_Anim_Animation * a = nullptr;
  explicit P(double duration = 1000, double iterations = 1) {
    EXPECT_EQ(gmark_anim_animation_new(nullptr, GMARK_ANIM_TIMELINE_PROGRESS, &a), GMARK_ANIM_OK);
    GMARK_Anim_Effect_Timing t = gmark_anim_timing_default();
    if (duration >= 0) {
      t.duration_auto = false;
      t.duration = duration;
    }
    t.fill = GMARK_ANIM_FILL_BOTH;
    t.iterations = iterations;
    EXPECT_EQ(gmark_anim_animation_set_effect(a, &t, kNone), GMARK_ANIM_OK);
  }
  ~P() {
    gmark_anim_animation_free(a);
  }
  P(const P &) = delete;
  P & operator=(const P &) = delete;
  GMARK_Anim_Animation_State st(GMARK_Anim_Time now) const {
    GMARK_Anim_Animation_State s;
    EXPECT_EQ(gmark_anim_animation_state(a, now, &s), GMARK_ANIM_OK);
    return s;
  }
  /* the host's frame for this animation: the timeline's time is `now`; the animation aligns its start time and then runs its pending task */
  void frame(double now) {
    ASSERT_EQ(gmark_anim_animation_auto_align(a, T(now)), GMARK_ANIM_OK);
    ASSERT_EQ(gmark_anim_animation_run_pending(a, T(now)), GMARK_ANIM_OK);
  }
  void play(double now) {
    ASSERT_EQ(gmark_anim_animation_play(a, T(now)), GMARK_ANIM_OK);
    frame(now);
  }
};

std::string g(const GMARK_Anim_Time & t) {
  if (!t.resolved) {
    return "null";
  }
  char b[48];
  snprintf(b, sizeof b, "%g", std::round(t.ms * 1000) / 1000 + 0.0);
  return b;
}

std::string state(const P & p, double now) {
  const auto s = p.st(T(now));
  const char * names[] = {"idle", "running", "paused", "finished"};
  return std::string(names[s.play_state]) + " cur=" + g(s.current_time) + " start=" + g(s.start_time);
}

}  // namespace

TEST(AnimTimeline, ARunningScrollAnimationFollowsTheTimelineAndFinishesAtItsEnd) {
  /* the probe's A: duration auto fills the timeline: 0%, 25%, 50% and a finished animation at 100% */
  P p(-1);
  p.play(0);
  EXPECT_EQ(state(p, 0), "running cur=0 start=0");
  EXPECT_EQ(state(p, 25), "running cur=25 start=0");
  EXPECT_EQ(state(p, 50), "running cur=50 start=0");
  EXPECT_EQ(p.st(T(50)).effect_end, 100.0);
  EXPECT_EQ(state(p, 100), "finished cur=100 start=0");
  EXPECT_DOUBLE_EQ(p.st(T(50)).overall_progress, 0.5);
}

TEST(AnimTimeline, AFinishedScrollAnimationHoldsItsEndWhenTheTimelineGoesOnPastIt) {
  /* a view timeline reaches 200%: the probe's F at scrollTop 400 answers a current time of 100% */
  P p(-1);
  p.play(0);
  ASSERT_EQ(gmark_anim_animation_update_finished(p.a, T(66.667)), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_update_finished(p.a, T(200)), GMARK_ANIM_OK);
  EXPECT_EQ(state(p, 200), "finished cur=100 start=0");
  ASSERT_EQ(gmark_anim_animation_update_finished(p.a, T(300)), GMARK_ANIM_OK);
  p.frame(300);
  EXPECT_EQ(state(p, 300), "finished cur=100 start=0") << "aligning again does not lose the held end";
}

TEST(AnimTimeline, PlayingAFinishedScrollAnimationDoesNotRewindItOnAProgressBasedTimeline) {
  /* the previous current time is the hold time ("Set the animation's hold time to previous current time"), and no seek: the animation stays at the end the timeline is still at */
  P p(-1);
  p.play(0);
  EXPECT_EQ(state(p, 100), "finished cur=100 start=0");
  ASSERT_EQ(gmark_anim_animation_play(p.a, T(100)), GMARK_ANIM_OK);
  EXPECT_TRUE(p.st(T(100)).pending);
  EXPECT_EQ(state(p, 100), "finished cur=100 start=null") << "the hold time of the end, and no rewind";
  p.frame(100);
  EXPECT_EQ(state(p, 100), "finished cur=100 start=0");
  EXPECT_FALSE(p.st(T(100)).pending);
  /* and when the timeline has gone back, it is at the timeline's own place again */
  ASSERT_EQ(gmark_anim_animation_play(p.a, T(30)), GMARK_ANIM_OK);
  p.frame(30);
  EXPECT_EQ(state(p, 30), "running cur=30 start=0");
}

TEST(AnimTimeline, AnAttachmentRangeShiftsTheStartTimeAndNarrowsTheEffect) {
  /* the probe's E: animation-range: 20% 80% gives a start time of 20%, a current time of -20% at the top and a finished animation at 60% */
  P p(-1);
  ASSERT_EQ(gmark_anim_animation_set_attachment_range(p.a, 20, 80, T(0)), GMARK_ANIM_OK);
  p.play(0);
  EXPECT_EQ(state(p, 0), "running cur=-20 start=20");
  EXPECT_EQ(p.st(T(0)).effect_end, 60.0);
  EXPECT_EQ(state(p, 5 + 20), "running cur=5 start=20");
  EXPECT_EQ(state(p, 50), "running cur=30 start=20");
  EXPECT_EQ(state(p, 80), "finished cur=60 start=20");
  GMARK_Anim_Effect_Timing u;
  ASSERT_EQ(gmark_anim_animation_used_timing(p.a, &u), GMARK_ANIM_OK);
  EXPECT_DOUBLE_EQ(u.duration, 60) << "the effect plays over the range";
  GMARK_Anim_Effect_Timing specified;
  ASSERT_EQ(gmark_anim_animation_get_timing(p.a, &specified), GMARK_ANIM_OK);
  EXPECT_TRUE(specified.duration_auto) << "getTiming() is what the author gave";
}

TEST(AnimTimeline, ANegativePlaybackRateAlignsTheStartTimeWithTheEndOfTheRange) {
  P p(-1);
  ASSERT_EQ(gmark_anim_animation_set_attachment_range(p.a, 20, 80, T(0)), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_set_playback_rate(p.a, -1, T(0)), GMARK_ANIM_OK);
  p.play(0);
  EXPECT_EQ(p.st(T(0)).start_time.ms, 80.0) << "scroll-timelines/play-animation.html: a negative playback rate aligns with the end";
}

TEST(AnimTimeline, TheDelaysOfAScriptEffectAreProportionsOfTheRange) {
  /* the probe's B at a scroll position of 50%: (50 - 16.6667) / 83.3333 = 0.4 of the way through the effect */
  P p(1000);
  GMARK_Anim_Effect_Timing t = gmark_anim_timing_default();
  t.duration_auto = false;
  t.duration = 1000;
  t.delay = 200;
  t.fill = GMARK_ANIM_FILL_BOTH;
  ASSERT_EQ(gmark_anim_animation_set_effect(p.a, &t, kNone), GMARK_ANIM_OK);
  p.play(0);
  GMARK_Anim_Effect_Timing u;
  ASSERT_EQ(gmark_anim_animation_used_timing(p.a, &u), GMARK_ANIM_OK);
  GMARK_Anim_Computed_Timing c;
  ASSERT_EQ(gmark_anim_computed_timing(&u, p.st(T(50)).current_time, 1, false, &c), GMARK_ANIM_OK);
  EXPECT_NEAR(c.progress, 0.4, 1e-9);
  EXPECT_NEAR(p.st(T(50)).effect_end, 100.0, 1e-9);
}

TEST(AnimTimeline, APausedScrollAnimationKeepsItsTimeAndAnAnimationThatPlaysAgainAlignsAgain) {
  /* the probe's p1 lines: a pause at 50% holds 50%; play() again is pending and, once the timeline updates, the start time is the start of the range again */
  P p(-1);
  p.play(0);
  ASSERT_EQ(gmark_anim_animation_pause(p.a, T(50)), GMARK_ANIM_OK);
  EXPECT_EQ(state(p, 50), "paused cur=50 start=0") << "a pause-pending animation still has its start time";
  p.frame(50);
  EXPECT_EQ(state(p, 50), "paused cur=50 start=null");
  ASSERT_EQ(gmark_anim_animation_play(p.a, T(50)), GMARK_ANIM_OK);
  EXPECT_EQ(state(p, 50), "running cur=50 start=null");
  EXPECT_TRUE(p.st(T(50)).pending);
  p.frame(50);
  EXPECT_EQ(state(p, 50), "running cur=50 start=0");
  EXPECT_FALSE(p.st(T(50)).pending);
}

TEST(AnimTimeline, TheTimelineMovingWhileAPausedAnimationPlaysAgainIsAlignedToTheRangeNotToTheHeldTime) {
  /* paused at 50%, the timeline goes to 10%, play(): the pending task makes a start time of 10 - 50 (WA1), the alignment makes it 0: the current time becomes the timeline's own, 10% */
  P p(-1);
  p.play(0);
  ASSERT_EQ(gmark_anim_animation_pause(p.a, T(50)), GMARK_ANIM_OK);
  p.frame(50);
  ASSERT_EQ(gmark_anim_animation_play(p.a, T(10)), GMARK_ANIM_OK);
  p.frame(10);
  EXPECT_EQ(state(p, 10), "running cur=10 start=0");
}

TEST(AnimTimeline, FinishAndReverseOnAProgressBasedTimelineAreTheProbesNumbers) {
  /* from the probe: reverse at 50% is pending, then the start time is 100% (the ready time minus the held time over the negative rate), and finish() ends the effect at 0% with a start time of 50% */
  P p(-1);
  p.play(0);
  ASSERT_EQ(gmark_anim_animation_pause(p.a, T(50)), GMARK_ANIM_OK);
  p.frame(50);
  ASSERT_EQ(gmark_anim_animation_play(p.a, T(50)), GMARK_ANIM_OK);
  p.frame(50);
  ASSERT_EQ(gmark_anim_animation_reverse(p.a, T(50)), GMARK_ANIM_OK);
  EXPECT_TRUE(p.st(T(50)).pending);
  ASSERT_EQ(gmark_anim_animation_run_pending(p.a, T(50)), GMARK_ANIM_OK);
  EXPECT_EQ(state(p, 50), "running cur=50 start=100");
  ASSERT_EQ(gmark_anim_animation_finish(p.a, T(50)), GMARK_ANIM_OK);
  EXPECT_EQ(state(p, 50), "finished cur=0 start=50");
  ASSERT_EQ(gmark_anim_animation_cancel(p.a, T(50)), GMARK_ANIM_OK);
  EXPECT_EQ(state(p, 50), "idle cur=null start=null");
  EXPECT_FALSE(p.st(T(50)).auto_align);
}

TEST(AnimTimeline, SettingTheStartTimeOrTheCurrentTimeEndsTheAutoAlignment) {
  P p(-1);
  ASSERT_EQ(gmark_anim_animation_play(p.a, T(0)), GMARK_ANIM_OK);
  ASSERT_TRUE(p.st(T(0)).auto_align);
  ASSERT_EQ(gmark_anim_animation_set_start_time(p.a, T(10), T(0)), GMARK_ANIM_OK) << "scroll-timelines/play-animation.html: a start time set while play is pending is kept";
  EXPECT_FALSE(p.st(T(0)).auto_align);
  p.frame(0);
  EXPECT_EQ(state(p, 0), "running cur=-10 start=10");
  P q(-1);
  ASSERT_EQ(gmark_anim_animation_play(q.a, T(0)), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_set_current_time(q.a, T(10), T(0)), GMARK_ANIM_OK);
  EXPECT_FALSE(q.st(T(0)).auto_align);
  q.frame(0);
  EXPECT_EQ(state(q, 0), "running cur=10 start=-10") << "a current time set while play is pending is kept";
}

TEST(AnimTimeline, AnInactiveTimelineKeepsTheAnimationPendingAndAlignsNothing) {
  P p(-1);
  ASSERT_EQ(gmark_anim_animation_play(p.a, kNone), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_auto_align(p.a, kNone), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_run_pending(p.a, kNone), GMARK_ANIM_OK);
  EXPECT_TRUE(p.st(kNone).pending);
  EXPECT_FALSE(p.st(kNone).start_time.resolved);
  EXPECT_EQ(p.st(kNone).play_state, GMARK_ANIM_PLAY_RUNNING);
  p.frame(0);
  EXPECT_FALSE(p.st(T(0)).pending) << "the timeline became active";
}

TEST(AnimTimeline, MovingAnAnimationToAProgressBasedTimelineAlignsItAndKeepsItsProgress) {
  /* a running animation on the document timeline moves to a scroll timeline: it has a pending play task and no start time until the update; a finished one the same */
  GMARK_Anim_Animation * a = nullptr;
  ASSERT_EQ(gmark_anim_animation_new(nullptr, GMARK_ANIM_TIMELINE_DOCUMENT, &a), GMARK_ANIM_OK);
  GMARK_Anim_Effect_Timing t = gmark_anim_timing_default();
  t.duration_auto = false;
  t.duration = 1000;
  ASSERT_EQ(gmark_anim_animation_set_effect(a, &t, kNone), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_play(a, T(0)), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_run_pending(a, T(0)), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_set_timeline_at(a, GMARK_ANIM_TIMELINE_PROGRESS, false, T(300), T(40)), GMARK_ANIM_OK);
  GMARK_Anim_Animation_State s;
  ASSERT_EQ(gmark_anim_animation_state(a, T(40), &s), GMARK_ANIM_OK);
  EXPECT_TRUE(s.pending);
  EXPECT_TRUE(s.auto_align);
  EXPECT_FALSE(s.start_time.resolved);
  EXPECT_EQ(s.timeline, GMARK_ANIM_TIMELINE_PROGRESS);
  EXPECT_EQ(s.effect_end, 100.0);
  ASSERT_EQ(gmark_anim_animation_auto_align(a, T(40)), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_run_pending(a, T(40)), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_state(a, T(40), &s), GMARK_ANIM_OK);
  EXPECT_EQ(s.current_time.ms, 40.0);
  EXPECT_EQ(s.start_time.ms, 0.0);
  /* the same timeline again is no change (same object); another timeline of the kind is one */
  ASSERT_EQ(gmark_anim_animation_set_timeline_at(a, GMARK_ANIM_TIMELINE_PROGRESS, true, T(40), T(70)), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_state(a, T(70), &s), GMARK_ANIM_OK);
  EXPECT_EQ(s.start_time.ms, 0.0);
  ASSERT_EQ(gmark_anim_animation_set_timeline_at(a, GMARK_ANIM_TIMELINE_PROGRESS, false, T(40), T(70)), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_state(a, T(70), &s), GMARK_ANIM_OK);
  EXPECT_FALSE(s.start_time.resolved) << "another scroll timeline: aligned again";
  EXPECT_TRUE(s.pending);
  gmark_anim_animation_free(a);
}

TEST(AnimTimeline, AnAnimationKeepsTheAddressOfItsTimelineAndFollowsItsGeometryWithoutBeingTold) {
  GMARK_Anim_Timeline tl = scroll_tl(0);
  GMARK_Anim_Animation * a = nullptr;
  ASSERT_EQ(gmark_anim_animation_new(nullptr, GMARK_ANIM_TIMELINE_NONE, &a), GMARK_ANIM_OK);
  GMARK_Anim_Effect_Timing t = gmark_anim_timing_default();
  t.duration_auto = false;
  t.duration = 1000;
  ASSERT_EQ(gmark_anim_animation_set_effect(a, &t, kNone), GMARK_ANIM_OK);
  EXPECT_EQ(gmark_anim_animation_progress_timeline(a), nullptr);
  ASSERT_EQ(gmark_anim_animation_attach_timeline(a, &tl, nullptr, nullptr, kNone), GMARK_ANIM_OK);
  EXPECT_EQ(gmark_anim_animation_progress_timeline(a), &tl) << "`animation.timeline` is the object that was given";
  ASSERT_EQ(gmark_anim_animation_play(a, kNone), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_timeline_updated(a), GMARK_ANIM_OK);
  ASSERT_EQ(gmark_anim_animation_run_pending(a, kNone), GMARK_ANIM_OK);
  tl.geometry.scroller.scroll_offset = 100;
  GMARK_Anim_Animation_State s;
  ASSERT_EQ(gmark_anim_animation_state(a, kNone, &s), GMARK_ANIM_OK) << "the `now` of the caller is not read";
  EXPECT_EQ(s.current_time.ms, 25.0);
  EXPECT_EQ(s.play_state, GMARK_ANIM_PLAY_RUNNING);
  tl.geometry.scroller.scrollable = false;
  ASSERT_EQ(gmark_anim_animation_state(a, T(7), &s), GMARK_ANIM_OK);
  EXPECT_FALSE(s.current_time.resolved) << "an inactive timeline has no current time";
  ASSERT_EQ(gmark_anim_animation_detach_timeline(a, GMARK_ANIM_TIMELINE_NONE, kNone), GMARK_ANIM_OK);
  EXPECT_EQ(gmark_anim_animation_progress_timeline(a), nullptr);
  EXPECT_EQ(gmark_anim_animation_attach_timeline(a, nullptr, nullptr, nullptr, kNone), GMARK_ANIM_INVALID);
  gmark_anim_animation_free(a);
}

TEST(AnimTimeline, ATimeThatIsNotThePercentageOfAProgressBasedTimelineIsATypeError) {
  P p;
  EXPECT_EQ(gmark_anim_animation_validate_time(p.a, true), GMARK_ANIM_OK);
  EXPECT_EQ(gmark_anim_animation_validate_time(p.a, false), GMARK_ANIM_TYPE_ERROR);
  GMARK_Anim_Animation * d = nullptr;
  ASSERT_EQ(gmark_anim_animation_new(nullptr, GMARK_ANIM_TIMELINE_DOCUMENT, &d), GMARK_ANIM_OK);
  EXPECT_EQ(gmark_anim_animation_validate_time(d, false), GMARK_ANIM_OK);
  EXPECT_EQ(gmark_anim_animation_validate_time(d, true), GMARK_ANIM_TYPE_ERROR);
  EXPECT_EQ(gmark_anim_animation_validate_time(nullptr, true), GMARK_ANIM_INVALID);
  gmark_anim_animation_free(d);
}

TEST(AnimTimeline, TheOverallProgressIsTheCurrentTimeOverTheEffectEndClamped) {
  P p(-1);
  GMARK_Anim_Animation_State s = p.st(T(0));
  EXPECT_FALSE(s.has_overall_progress) << "no current time: null";
  p.play(0);
  EXPECT_DOUBLE_EQ(p.st(T(25)).overall_progress, 0.25);
  P z(0);
  z.play(0);
  EXPECT_EQ(p.st(T(0)).has_overall_progress, true);
  EXPECT_DOUBLE_EQ(z.st(T(0)).overall_progress, 1.0) << "an effect end of zero is 1 for a time that is not negative";
  P q(-1, 2);
  ASSERT_EQ(gmark_anim_animation_set_attachment_range(q.a, 0, 100, T(0)), GMARK_ANIM_OK);
  q.play(0);
  EXPECT_DOUBLE_EQ(q.st(T(100)).overall_progress, 1.0);
}

/* ---- the lookup of a named timeline ---- */

namespace {

/* a tree: 0 is the root; 1 and 2 are its children; 3 and 4 are the children of 1; the timelines are what each node defines, the scope what each scopes */
struct Tree {
  int parent[6] = {-1, 0, 0, 1, 1, 2};
  std::string defines[6];
  std::string scopes[6];
};

const void * node(intptr_t i) {
  return reinterpret_cast<const void *>(i + 1);
}
intptr_t index_of(const void * p) {
  return reinterpret_cast<intptr_t>(p) - 1;
}

GMARK_Anim_Scope_Host host_of(Tree & t) {
  GMARK_Anim_Scope_Host h{};
  h.host = &t;
  h.parent = [](void * ctx, const void * e) -> const void * {
    const int p = static_cast<Tree *>(ctx)->parent[index_of(e)];
    return p < 0 ? nullptr : node(p);
  };
  h.defines = [](void * ctx, const void * e, const char * n, size_t l) { return static_cast<Tree *>(ctx)->defines[index_of(e)] == std::string(n, l); };
  h.scopes = [](void * ctx, const void * e, const char * n, size_t l) { return static_cast<Tree *>(ctx)->scopes[index_of(e)] == std::string(n, l); };
  h.last_defined_below = [](void * ctx, const void * e, const char * n, size_t l) -> const void * {
    Tree * t = static_cast<Tree *>(ctx);
    const void * found = nullptr;
    for (int i = 0; i < 6; i++) {
      for (int p = t->parent[i]; p >= 0; p = t->parent[p]) {
        if (p == index_of(e) && t->defines[i] == std::string(n, l)) {
          found = node(i);   /* the nodes are numbered in flat tree order here */
        }
      }
    }
    return found;
  };
  return h;
}

}  // namespace

TEST(AnimTimeline, ANamedTimelineIsFoundOnTheElementItselfFirst) {
  Tree t;
  t.defines[3] = "--a";
  t.defines[4] = "--a";
  const GMARK_Anim_Scope_Host h = host_of(t);
  EXPECT_EQ(index_of(gmark_anim_timeline_lookup(&h, node(3), "--a", 3)), 3);
  EXPECT_EQ(index_of(gmark_anim_timeline_lookup(&h, node(4), "--a", 3)), 4);
}

TEST(AnimTimeline, ANamedTimelineIsGlobalByDefaultAndTheLastOneInTreeOrderWins) {
  Tree t;
  t.defines[3] = "--a";
  t.defines[5] = "--a";
  const GMARK_Anim_Scope_Host h = host_of(t);
  /* element 4 defines nothing: it asks its parent (1), then the root, the document element, which takes the last defined in flat tree order among all its descendants */
  EXPECT_EQ(index_of(gmark_anim_timeline_lookup(&h, node(4), "--a", 3)), 5);
  EXPECT_EQ(index_of(gmark_anim_timeline_lookup(&h, node(2), "--a", 3)), 5);
  EXPECT_EQ(gmark_anim_timeline_lookup(&h, node(4), "--b", 3), nullptr) << "no timeline of that name: an inactive timeline";
}

TEST(AnimTimeline, TimelineScopeLimitsAnElementsNameToItsOwnSubtree) {
  Tree t;
  t.defines[3] = "--a";
  t.defines[5] = "--a";
  t.scopes[1] = "--a";
  const GMARK_Anim_Scope_Host h = host_of(t);
  EXPECT_EQ(index_of(gmark_anim_timeline_lookup(&h, node(4), "--a", 3)), 3) << "the lookup of node 4 ends at node 1, which scopes the name";
  EXPECT_EQ(index_of(gmark_anim_timeline_lookup(&h, node(2), "--a", 3)), 5) << "the other branch still finds the last one of the document";
  Tree u;
  u.defines[5] = "--a";
  u.scopes[1] = "--a";
  const GMARK_Anim_Scope_Host g = host_of(u);
  EXPECT_EQ(gmark_anim_timeline_lookup(&g, node(4), "--a", 3), nullptr) << "a scoped name is not looked for outside the scope";
}

TEST(AnimTimeline, TheLookupRefusesWhatItCannotAnswer) {
  Tree t;
  const GMARK_Anim_Scope_Host h = host_of(t);
  EXPECT_EQ(gmark_anim_timeline_lookup(nullptr, node(1), "--a", 3), nullptr);
  EXPECT_EQ(gmark_anim_timeline_lookup(&h, nullptr, "--a", 3), nullptr);
  EXPECT_EQ(gmark_anim_timeline_lookup(&h, node(1), nullptr, 0), nullptr);
  GMARK_Anim_Scope_Host broken = h;
  broken.parent = nullptr;
  EXPECT_EQ(gmark_anim_timeline_lookup(&broken, node(1), "--a", 3), nullptr);
}

/* ---- sticky positioning ------------------------------------------------------------------------------------------------------------------------------------------------------------------------- */

namespace {

/* One sticky box's offset at a scroll offset `v` of what is left to it (GMARK_Anim_Sticky_Box): the definition, to hold the solution to. */
double sticky_offset(const GMARK_Anim_Sticky_Box & b, double v) {
  return std::fmin(std::fmax(v - b.start_from, 0.0), b.start_to - b.start_from) - std::fmin(std::fmax(b.end_to - v, 0.0), b.end_to - b.end_from);
}

/* Where the subject is in the scrollable overflow area at the scroll offset `s`, the chain outermost first: each box sticks by what is left of the scroll after the boxes around it took theirs */
double sticky_place(double natural, const std::vector<GMARK_Anim_Sticky_Box> & chain, double s) {
  double left = s, total = 0.0;
  for (const auto & b : chain) {
    const double offset = sticky_offset(b, left);
    total += offset;
    left -= offset;
  }
  return natural + total;
}

}  // namespace

/* "For sticky-positioned boxes the 0% and 100% progress conditions can sometimes be satisfied by a range of scroll positions rather than just one. Each range therefore indicates whether to use the earliest or
   latest qualifying position." A header at 100 with a top inset of 0 that its container lets travel 300 px: it meets the end of the scrollport before it sticks, and leaves the start of it only after being let go. */
TEST(AnimTimeline, AStickySubjectTakesTheEarliestOrTheLatestPositionOfEachRange) {
  GMARK_Anim_Timeline t = view_tl(0);
  t.geometry.scroller.scrollable_size = 1000;
  t.geometry.scroller.container_size = 200;
  t.geometry.subject_start = 250;
  t.geometry.subject_size = 20;
  const GMARK_Anim_Sticky_Box header = {250, 550, 0, 0};
  ASSERT_TRUE(gmark_anim_view_geometry_set_sticky(&t.geometry, &header, 1));
  const struct {
    GMARK_Anim_Range_Name name;
    double lo, hi;
  } expect[] = {
    {GMARK_ANIM_RANGE_COVER, 50, 570},             /* 250 - 200, and 270 + the 300 it was held */
    {GMARK_ANIM_RANGE_CONTAIN, 70, 550},           /* the end edges first meet at 70; the start edges meet over the whole stretch 250..550 */
    {GMARK_ANIM_RANGE_ENTRY, 50, 70},
    {GMARK_ANIM_RANGE_EXIT, 550, 570},
    {GMARK_ANIM_RANGE_ENTRY_CROSSING, 50, 70},
    {GMARK_ANIM_RANGE_EXIT_CROSSING, 550, 570},
  };
  for (const auto & e : expect) {
    double lo = -1, hi = -1;
    ASSERT_TRUE(gmark_anim_view_range(&t.geometry, e.name, &lo, &hi)) << e.name;
    EXPECT_DOUBLE_EQ(lo, e.lo) << e.name;
    EXPECT_DOUBLE_EQ(hi, e.hi) << e.name;
  }
  t.geometry.scroller.scroll_offset = 310;
  const GMARK_Anim_Time now = gmark_anim_timeline_time(&t);
  ASSERT_TRUE(now.resolved);
  EXPECT_DOUBLE_EQ(now.ms, 50.0) << "the time is read in the cover range, with no new call for a new scroll offset";
  ASSERT_TRUE(gmark_anim_view_geometry_set_sticky(&t.geometry, nullptr, 0));
  double lo, hi;
  ASSERT_TRUE(gmark_anim_view_range(&t.geometry, GMARK_ANIM_RANGE_COVER, &lo, &hi));
  EXPECT_DOUBLE_EQ(hi, 270) << "no boxes: the box stands where the flow put it";
}

/* every range of chains of sticky boxes, each with either inset or both, against the definition: the box's place is evaluated at every whole scroll offset, and the earliest and latest offset at which each
   pair of edges coincides is the answer */
TEST(AnimTimeline, StickyRangesAreWhereTheEdgesMeet) {
  uint32_t seed = 7u;
  auto next = [&](int n) {
    seed = seed * 1103515245u + 12345u;
    return static_cast<int>((seed >> 16) % static_cast<uint32_t>(n));
  };
  for (int round = 0; round < 400; round++) {
    std::vector<GMARK_Anim_Sticky_Box> chain;
    const int depth = 1 + next(3);
    for (int i = 0; i < depth; i++) {
      const int kind = next(3); /* a start inset, an end inset, both */
      const double end_from = next(600), end_to = kind == 0 ? end_from : end_from + next(150);
      const double start_from = kind == 2 ? end_to + next(3) * next(100) : next(600);
      const double start_to = kind == 1 ? start_from : start_from + next(150);
      chain.push_back({start_from, start_to, kind == 0 ? 0 : end_from, kind == 0 ? 0 : end_to});
    }
    GMARK_Anim_Timeline t = view_tl(0, next(4) * 5, next(4) * 5);
    t.geometry.scroller.scrollable_size = 2000;
    t.geometry.scroller.container_size = 200;
    t.geometry.subject_start = 100 + next(500);
    t.geometry.subject_size = 10 + next(30) * 10;
    ASSERT_TRUE(gmark_anim_view_geometry_set_sticky(&t.geometry, chain.data(), chain.size()));
    const GMARK_Anim_View_Geometry & g = t.geometry;
    const double c = g.scroller.container_size, z = g.subject_size;
    /* (first, last) offsets at which the start border edge is at `at` in the scrollport */
    auto meets = [&](double at) {
      std::pair<double, double> found{1e9, -1e9};
      for (int s = -2000; s <= 4000; s++) {
        if (sticky_place(g.subject_start, chain, s) - s == at) {
          found.first = std::fmin(found.first, s);
          found.second = s;
        }
      }
      return found;
    };
    const auto start_end = meets(c - g.inset_end), end_start = meets(g.inset_start - z), starts = meets(g.inset_start), ends = meets(c - g.inset_end - z);
    const struct {
      GMARK_Anim_Range_Name name;
      double lo, hi;
    } expect[] = {
      {GMARK_ANIM_RANGE_COVER, start_end.second, end_start.first},
      {GMARK_ANIM_RANGE_CONTAIN, std::fmin(starts.first, ends.first), std::fmax(starts.second, ends.second)},
      {GMARK_ANIM_RANGE_ENTRY, start_end.second, std::fmin(starts.first, ends.first)},
      {GMARK_ANIM_RANGE_EXIT, std::fmax(starts.second, ends.second), end_start.first},
      {GMARK_ANIM_RANGE_ENTRY_CROSSING, start_end.second, ends.first},
      {GMARK_ANIM_RANGE_EXIT_CROSSING, starts.second, end_start.first},
    };
    for (const auto & e : expect) {
      double lo = -1, hi = -1;
      ASSERT_TRUE(gmark_anim_view_range(&g, e.name, &lo, &hi));
      ASSERT_DOUBLE_EQ(lo, e.lo) << "round " << round << " range " << e.name;
      ASSERT_DOUBLE_EQ(hi, e.hi) << "round " << round << " range " << e.name;
    }
  }
}

TEST(AnimTimeline, StickyBoxesThatCannotBeAreRefused) {
  GMARK_Anim_Timeline t = view_tl(0);
  const GMARK_Anim_Sticky_Box good = {100, 200, 0, 0};
  ASSERT_TRUE(gmark_anim_view_geometry_set_sticky(&t.geometry, &good, 1));
  const GMARK_Anim_Sticky_Shift before = t.geometry.sticky;
  const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
  const GMARK_Anim_Sticky_Box bad[] = {{200, 100, 0, 0}, {0, 0, 200, 100}, {nan, 0, 0, 0}, {0, inf, 0, 0}, {0, 0, -inf, 0}, {0, 0, 0, nan}};
  for (const auto & b : bad) {
    EXPECT_FALSE(gmark_anim_view_geometry_set_sticky(&t.geometry, &b, 1));
  }
  EXPECT_FALSE(gmark_anim_view_geometry_set_sticky(nullptr, &good, 1));
  EXPECT_FALSE(gmark_anim_view_geometry_set_sticky(&t.geometry, nullptr, 1));
  EXPECT_EQ(std::memcmp(&before, &t.geometry.sticky, sizeof before), 0) << "a refused call changes nothing";
  t.geometry.subject_start = inf;
  EXPECT_FALSE(gmark_anim_view_geometry_set_sticky(&t.geometry, &good, 1));
  /* the two stretches of one box meeting within rounding: the start side holds */
  const GMARK_Anim_Sticky_Box touching = {100, 200, 50, 100.0000001};
  t.geometry.subject_start = 200;
  EXPECT_TRUE(gmark_anim_view_geometry_set_sticky(&t.geometry, &touching, 1));
}
