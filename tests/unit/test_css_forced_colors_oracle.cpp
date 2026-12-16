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
 * Forced colors mode against Chromium: the rows of tools/oracle/css_forced_cases.tsv, which tools/oracle/css_forced_record.py holds to what Chromium 156 reports with the forced-colors
 * media feature emulated (its palette is Color Adjust 1's emulation palette of the light theme). `ours` is held to this library; a row marked `=` is also held to Chromium's answer, a
 * row marked `!` to a difference that is the draft's (it keeps the computed value of a color and forces its used value; Chromium reports the forced color).
 */

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_compute_test_support.h"

using namespace cmp;

namespace {

std::string find_file(const std::string & relative) {
  const std::string here = __FILE__;
  const size_t slash = here.rfind('/');
  for (const std::string & root : {slash == std::string::npos ? std::string(".") : here.substr(0, slash) + "/..", std::string("tests"), std::string("..")}) {
    const std::string path = root + "/" + relative;
    std::ifstream in(path, std::ios::binary);
    if (in) {
      return path;
    }
  }
  return "";
}

}  // namespace

TEST(CssForcedColorsOracle, TheRowsAreWhatTheLibraryComputesAndWhatChromiumReports) {
  const std::string path = find_file("../tools/oracle/css_forced_cases.tsv");
  ASSERT_NE(path, "") << "tools/oracle/css_forced_cases.tsv is not where the tests can find it";
  std::ifstream in(path);
  std::string line;
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.forced_colors = GMARK_CSS_FORCED_COLORS_LIGHT;
  size_t rows = 0, agree = 0, differ = 0;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') {
      continue;
    }
    std::vector<std::string> f;
    std::stringstream ss(line);
    std::string cell;
    while (std::getline(ss, cell, '\t')) {
      f.push_back(cell);
    }
    if (line.back() == '\t') {
      f.push_back("");
    }
    ASSERT_EQ(f.size(), 7u) << line;
    const std::string ours = computed(f[1], f[2], f[3], &env);
    EXPECT_EQ(ours, f[4]) << f[0] << " " << f[3];
    rows++;
    if (f[6] == "=") {
      EXPECT_EQ(f[4], f[5]) << f[0] << " " << f[3] << ": a row marked `=` has the same value in both columns";
      agree++;
    }
    else {
      EXPECT_EQ(f[6], "!") << f[0];
      EXPECT_NE(f[4], f[5]) << f[0] << " " << f[3] << ": a row marked `!` differs";
      differ++;
    }
  }
  EXPECT_GE(rows, 20u);
  EXPECT_GT(agree, differ);
  EXPECT_GE(differ, 3u);
}
