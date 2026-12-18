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
 * The processor time a test has used, for the tests that bound how much work
 * something takes.
 *
 * A seed replay or a linearity test that reads a wall clock is held to the
 * host as much as to the library: on a loaded host the process waits for a
 * processor, the wait is counted, and a replay that did no more work than
 * usual fails (`make test` under -j on a build host did exactly that). The
 * hazard these bounds stand guard over is work that grows faster than its
 * input - a quadratic walk, a retry that never ends - and that shows in the
 * processor time the process spent, which a wait does not add to. So the
 * bound is on that: user and system time, of every thread of the process.
 *
 * No single count of steps would do instead: the replays call a dozen
 * different parts of the library through their fuzzers' entry points, and the
 * work counters some of them keep (the HTML tree builder's, the CSS limits')
 * are not reachable from there or are not the same unit. The quadratic
 * hazards themselves have gates that count work (check-html-quadratic, the
 * cost tests); this bound is the backstop for the ones nobody has named.
 *
 * A wait that is the point of a test (a thread that must be seen within a
 * time) is a wall-clock question and keeps its clock.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CPU_TIME_H
#define GHOTI_IO_GMARK_TESTS_CPU_TIME_H

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#if defined(_WIN32)
/* without these, windows.h defines min and max as macros, and every std::min in a test that includes this is a syntax error */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace test_cpu {

/// The factor by which this run is slower than a native one for a known reason that is not the library (an emulator, or valgrind, which
/// make test-valgrind sets): GMARK_TEST_SLOWDOWN, 1 when it is not set or is not a factor from 1 to 1000. A bound on processor time is
/// multiplied by it.
inline double slowdown() {
  if (const char * slow = std::getenv("GMARK_TEST_SLOWDOWN")) {
    const double factor = std::atof(slow);
    if (factor >= 1.0 && factor <= 1000.0) {
      return factor;
    }
  }
  return 1.0;
}

/// Processor seconds this process has used so far. Only a difference of two readings means anything. A host on which the clock cannot be
/// read stops the test rather than reading zero, which would pass every bound.
inline double seconds() {
#if defined(_WIN32)
  FILETIME created, exited, kernel, user;
  if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
    std::fprintf(stderr, "cpu_time.h: GetProcessTimes failed\n");
    std::abort();
  }
  ULARGE_INTEGER k, u;
  k.LowPart = kernel.dwLowDateTime;
  k.HighPart = kernel.dwHighDateTime;
  u.LowPart = user.dwLowDateTime;
  u.HighPart = user.dwHighDateTime;
  return static_cast<double>(k.QuadPart + u.QuadPart) / 1e7;   // 100 ns units
#else
  struct timespec ts;
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
    std::fprintf(stderr, "cpu_time.h: clock_gettime(CLOCK_PROCESS_CPUTIME_ID) failed\n");
    std::abort();
  }
  return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1e9;
#endif
}

/// The step this clock is seen to move by, measured once by spinning until a reading changes, three times over: well under a microsecond
/// on Linux, a scheduler tick (10 to 16 ms) for a Windows process clock. A run shorter than a few of these reads as no time at all, so a
/// test that compares the times of two runs makes the shorter one longer than that first. A clock that does not move while it is spun on
/// stops the test, as one that cannot be read does.
inline double granularity() {
  static const double step = [] {
    double largest = 0.0;
    for (int i = 0; i < 3; i++) {
      const double t0 = seconds();
      double t1 = t0;
      for (long spins = 0; t1 == t0; spins++) {
        if (spins > 2000000000L) {
          std::fprintf(stderr, "cpu_time.h: the processor clock did not move\n");
          std::abort();
        }
        t1 = seconds();
      }
      largest = std::max(largest, t1 - t0);
    }
    return largest;
  }();
  return step;
}

}  // namespace test_cpu

#endif  // GHOTI_IO_GMARK_TESTS_CPU_TIME_H
