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
 * The container-query dependency report when memory runs out (css_condition.h, "What an element read of its containers"): every allocation the conditions object and its call
 * make while the report grows is failed in turn. A report that is missing a read would send the caller's invalidation past an element, so the computation must fail rather than
 * hand back a report that says it is whole: the computation returns an out of memory status, the accessors say the report is incomplete, and a retry after the reset gives the
 * report a run with no failure gives. Nothing leaks and nothing is freed twice.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_container_reads_test_support.h"
#include "../tree_test_support.h"

using rd::Doc;
using rd::Lines;

namespace {

/// A document that makes the report grow past its first capacity: many readers of a few containers by every kind of read, units, a failed condition, a style() with a wide keyword and a
/// cq unit in a feature value (the reads kept aside with an answer), and a pseudo-element.
void fill(Doc & d, int leaves, rd::Units mode) {
  d.units = mode;
  const int a = d.add(0, "div", "a");
  const int b = d.add(a, "div", "b");
  for (int i = 0; i < leaves; i++) {
    d.add(i % 2 ? a : b, "p", "", {"x"});
  }
  d.own[a] = "container-type: size; --v: 1; color: blue";
  d.own[b] = "container-type: inline-size; --v: 2; color: red; container-name: n";
  d.boxes[a] = {800, 400};
  d.boxes[b] = {300, 200};
  d.sheets = {{".x { width: 3cqw; margin-top: 2cqh } .x::before { padding-left: 1cqi } "
               "@container n (min-width: 100px) { .x { color: green } } @container (min-width: 5000px) { .x { margin-left: 1px } } "
               "@container style(--v: 2) { .x { padding-top: 2px } } @container style(color: inherit) { .x { margin-right: 1px } } "
               "@container (min-width: 20cqw) { .x { padding-right: 1px } }"}};
  d.pseudos = {"::before"};
}

void sweep(rd::Units mode, int leaves) {
  Lines want;
  size_t total = 0;
  {
    FaultAllocator fa;
    Doc d;
    d.alloc = &fa.alloc;
    fill(d, leaves, mode);
    d.build();
    ASSERT_EQ(d.status, GMARK_CSS_OK);
    fa.arm(0);
    ASSERT_EQ(d.compute_all(), GMARK_CSS_OK) << d.last_detail;
    total = fa.calls;
    want = d.lines();
    ASSERT_GT(want.size(), static_cast<size_t>(leaves)) << "one line at least for each leaf";
    if (leaves > 64) {
      ASSERT_GT(want.size(), 64u) << "the report must outgrow its first capacity";
    }
  }
  ASSERT_GT(total, 20u);
  size_t failed_runs = 0, report_failures = 0, completed = 0;
  for (size_t n = 1; n <= total + 8; n++) {
    FaultAllocator fa;
    {
      Doc d;
      d.alloc = &fa.alloc;
      fill(d, leaves, mode);
      d.build();
      ASSERT_EQ(d.status, GMARK_CSS_OK) << "n " << n;
      fa.arm(n);
      const GMARK_CSS_Status st = d.compute_all();
      const bool injected = fa.failed;
      fa.disarm();
      if (!injected) {
        ASSERT_EQ(st, GMARK_CSS_OK) << "n " << n;
        EXPECT_EQ(d.lines(), want) << "n " << n << ": a run with no failure gives the report";
        completed++;
        continue;
      }
      failed_runs++;
      EXPECT_EQ(st, GMARK_CSS_E_OOM) << "n " << n << ": an allocation was refused and the computation went on";
      GMARK_CSS_Status rs = GMARK_CSS_OK;
      const Lines got = d.lines(&rs);
      if (rs != GMARK_CSS_OK) {
        EXPECT_EQ(rs, GMARK_CSS_E_OOM) << "n " << n;
        EXPECT_TRUE(got.empty());
        report_failures++;
      }
      // (a computation that failed for another allocation leaves what it read until then; the caller resets the call, as it does for any failed computation)
      // the retry after the reset, with memory, gives the report
      gmark_css_condition_call_reset(&d.call);
      d.free_styles();
      ASSERT_EQ(d.compute_all(), GMARK_CSS_OK) << "n " << n << " " << d.last_detail;
      EXPECT_EQ(d.lines(), want) << "n " << n << ": the retry";
    }
    EXPECT_TRUE(fa.live.empty()) << "n " << n << ": " << fa.live.size() << " blocks were not freed";
    EXPECT_EQ(fa.bad_frees, 0u) << "n " << n;
    if (::testing::Test::HasFailure()) {
      return;
    }
  }
  EXPECT_GT(failed_runs, 20u);
  EXPECT_GT(report_failures, 3u) << "the sweep must reach the report's own growth (the first capacity, the index and the side pool)";
  EXPECT_GT(completed, 0u) << "the sweep ends with a run that fails nothing";
}

}  // namespace

TEST(CssContainerReadsOom, EveryAllocationOfTheReportFailedInTurnFailsTheComputationOrChangesNothing) {
  sweep(rd::Units::Helper, 90);
}

TEST(CssContainerReadsOom, TheSameWhenTheCallbackHoldsNoCallAndTheLibraryMakesOneForEveryLength) {
  // The environment's container_size is a bool callback: an allocation refused inside the library's answer reaches the report of the open computation, not the caller.
  sweep(rd::Units::HelperNoCall, 6);
}

TEST(CssContainerReadsOom, AFailureInTheReportOfAnElementThatOnlyReadsUnitsIsNamedInTheDetail) {
  // A unit read is the one the style computation makes with no condition in sight; the computation that could not keep it says so.
  size_t named = 0;
  for (size_t n = 1; n <= 64; n++) {
    FaultAllocator fa;
    Doc d;
    d.alloc = &fa.alloc;
    const int c = d.add(0, "div", "c");
    d.add(c, "p", "l");
    d.own[c] = "container-type: size";
    d.boxes[c] = {300, 200};
    d.sheets = {{"#l { width: 1cqw }"}};
    d.pseudos.clear();
    d.build();
    fa.arm(n);
    const GMARK_CSS_Status st = d.compute_all();
    if (!fa.failed) {
      EXPECT_EQ(st, GMARK_CSS_OK);
      break;
    }
    EXPECT_EQ(st, GMARK_CSS_E_OOM) << "n " << n;
    if (d.last_detail == "a container read could not be kept in the dependency report") {
      named++;
      GMARK_CSS_Status rs = GMARK_CSS_OK;
      d.lines(&rs);
      EXPECT_EQ(rs, GMARK_CSS_E_OOM) << "the report says it is incomplete";
    }
  }
  EXPECT_GT(named, 0u);
}
