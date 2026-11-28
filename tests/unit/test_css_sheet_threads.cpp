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
 * A compiled sheet and a frozen index are shared between threads: eight threads collect, cascade and retain from one sheet and one index over one Markup document, each with an
 * adapter and a match context of its own, and every thread's answer is the single-threaded answer. It runs in the ThreadSanitizer build with the other tests.
 */

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>
#include <ghoti.io/markup/tree/tree_query.h>

#include "../css_cascade_test_support.h"
#include "../css_test_support.h"

using namespace cas;

namespace {

std::string answers(const GMARK_Tree_Document * doc, const GMARK_CSS_Rule_Index * index) {
  GMARK_CSS_Markup_Adapter * adapter = nullptr;
  EXPECT_EQ(gmark_css_markup_adapter_new(doc, nullptr, &adapter), GMARK_CSS_OK);
  GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(adapter);
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  EXPECT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(adapter), &mo, &ctx), GMARK_CSS_OK);
  GMARK_Tree_Node ** all = nullptr;
  size_t n = 0;
  EXPECT_EQ(gmark_tree_query_selector_all(gmark_tree_document_root(doc), "*", 1, nullptr, &all, &n, nullptr), GMARK_TREE_OK);
  std::string out;
  for (size_t i = 0; i < n; i++) {
    Set set(nullptr);
    EXPECT_EQ(gmark_css_rules_collect(index, ctx, gmark_css_markup_handle(all[i]), nullptr, set.s, nullptr, nullptr), GMARK_CSS_OK);
    Out o(set);
    out += o.value("color") + "/" + o.value("margin-top") + "/" + o.value("background-color") + ";";
  }
  gmark_tree_query_free(nullptr, all);
  gmark_css_selector_match_context_free(ctx);
  gmark_css_markup_adapter_free(adapter);
  return out;
}

}  // namespace

TEST(CssSheetThreads, OneSheetAndOneIndexServeEightThreadsAndEveryAnswerIsTheSingleThreadedOne) {
  std::string html = "<!DOCTYPE html><div class=card id=c>";
  for (int i = 0; i < 40; i++) {
    html += "<section class=s" + std::to_string(i % 5) + "><p class=lead>x</p><p>y</p><span id=i" + std::to_string(i) + ">z</span></section>";
  }
  html += "</div>";
  GMARK_Tree_Document * doc = nullptr;
  GMARK_HTML_Result hr;
  std::memset(&hr, 0, sizeof hr);
  ASSERT_EQ(gmark_html_parse(html.data(), html.size(), nullptr, &doc, &hr), GMARK_HTML_OK);
  gmark_html_result_free(&hr);
  css_test::Parsed p;
  css_test::parse_into(p, gmark_css_parse_stylesheet,
      "p { color: red } .card > section > .lead { color: green } section:nth-child(odd) p { margin-top: 3px } @layer a, b { } @layer b { span { background-color: blue } } "
      "@scope (.s1) { p { margin-top: 9px } } .s2 { & p { color: orange; &:first-child { margin-top: 1px } } } span:not(#i3) { margin-top: 5px }");
  GMARK_CSS_Sheet_Options so = gmark_css_sheet_options_default();
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_css_sheet_compile(p.tree, R(), &so, &sheet, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Rule_Index_Options io = gmark_css_rule_index_options_default();
  io.html_document = true;
  GMARK_CSS_Rule_Index * index = nullptr;
  ASSERT_EQ(gmark_css_rule_index_new(R(), &io, &index), GMARK_CSS_OK);
  GMARK_CSS_Sheet_Registration reg;
  std::memset(&reg, 0, sizeof reg);
  reg.origin = GMARK_CSS_ORIGIN_AUTHOR;
  ASSERT_EQ(gmark_css_rule_index_add_sheet(index, sheet, &reg, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_rule_index_freeze(index, nullptr), GMARK_CSS_OK);
  const std::string want = answers(doc, index);
  ASSERT_NE(want.find("green"), std::string::npos);
  std::atomic<int> bad{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < 8; t++) {
    threads.emplace_back([&] {
      for (int round = 0; round < 3; round++) {
        GMARK_CSS_Sheet * extra = gmark_css_sheet_retain(sheet);
        if (answers(doc, index) != want) {
          bad++;
        }
        gmark_css_sheet_free(extra);
      }
    });
  }
  for (auto & t : threads) {
    t.join();
  }
  EXPECT_EQ(bad.load(), 0);
  gmark_css_rule_index_free(index);
  gmark_css_sheet_free(sheet);
  gmark_tree_document_free(doc);
}
