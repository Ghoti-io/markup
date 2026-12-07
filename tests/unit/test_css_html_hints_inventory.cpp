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
 * The probes of the inventory of the presentational hints (tools/css/html_hints_inventory.tsv; tools/css/check-html-hints-inventory.py holds the inventory to the pinned source): each one's
 * page is computed with the hints registered and says the value the row says, and without them says another, so that a probe cannot pass on a value that was there anyway.
 *
 * A probe's page may begin `quirks:` (no doctype), `ua:` (the Standard's user-agent sheet is registered in both runs) or `user:<css>|` (a sheet of the user origin in both runs).
 */

#include <fstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

struct Probe {
  std::string row, property, expected, page;
};

std::vector<Probe> probes() {
  std::vector<Probe> out;
  std::ifstream in("tools/css/html_hints_inventory.tsv");
  std::string line;
  while (std::getline(in, line)) {
    if (line.compare(0, 6, "probe\t")) {
      continue;
    }
    std::vector<std::string> f;
    size_t at = 0;
    for (size_t tab = line.find('\t'); tab != std::string::npos; tab = line.find('\t', at)) {
      f.push_back(line.substr(at, tab - at));
      at = tab + 1;
    }
    f.push_back(line.substr(at));
    EXPECT_EQ(f.size(), 5u) << line;
    if (f.size() == 5) {
      out.push_back({f[1], f[2], f[3], f[4]});
    }
  }
  return out;
}

std::string run(const Probe & p, bool hints) {
  std::string page = p.page, user;
  bool quirks = false, ua = false;
  if (page.compare(0, 7, "quirks:") == 0) {
    quirks = true;
    page.erase(0, 7);
  }
  if (page.compare(0, 3, "ua:") == 0) {
    ua = true;
    page.erase(0, 3);
  }
  if (page.compare(0, 5, "user:") == 0) {
    const size_t bar = page.find('|');
    user = page.substr(5, bar - 5);
    page.erase(0, bar + 1);
  }
  Cs m((quirks ? "" : "<!DOCTYPE html>") + page);
  if (ua) {
    EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr), GMARK_CSS_OK);
  }
  if (!user.empty()) {
    GMARK_CSS_Tree * tree = nullptr;
    GMARK_CSS_Sheet * sheet = nullptr;
    EXPECT_EQ(gmark_css_parse_stylesheet(user.data(), user.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(gmark_css_sheet_compile(tree, R(), nullptr, &sheet, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(gmark_cssom_document_register_sheet(m.d(), GMARK_CSS_ORIGIN_USER, sheet, nullptr), GMARK_CSS_OK);
    gmark_css_sheet_free(sheet);
    gmark_css_tree_free(tree);
  }
  if (hints) {
    EXPECT_EQ(gmark_cssom_document_register_html_presentational_hints(m.d(), nullptr, nullptr), GMARK_CSS_OK);
  }
  return m.value("#x", p.property);
}

TEST(HtmlHintsInventory, EveryProbeSaysItsValueWithTheHintsAndAnotherWithout) {
  const std::vector<Probe> all = probes();
  ASSERT_GE(all.size(), 150u) << "the inventory was not read (the test runs from the repository's root)";
  for (const Probe & p : all) {
    EXPECT_EQ(run(p, true), p.expected) << p.row << ": " << p.property << " of " << p.page;
    EXPECT_NE(run(p, false), p.expected) << p.row << " discriminates nothing: " << p.property << " of " << p.page;
  }
}

}  // namespace
