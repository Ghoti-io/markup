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

/*
 * getComputedStyle() of every element of a deep tree: what is asked of the caller's tree (the steps up it) and the styles computed grow with the number of elements and not with their number
 * times their depth, with the cache large enough and too small for the chain; and what is kept about an element's ancestors (connected, hidden, the highlight above) is dropped when the tree
 * changes.
 */

#include "../cssom_computed_test_support.h"

#include <set>

namespace {

using namespace cc;

/// The steps up the tree the engine asked for, counted on the way to the Markup adapter's answer.
struct Counting {
  static GMARK_CSS_Element_Interface table;
  static const GMARK_CSS_Element_Interface * real;
  static uint64_t ups;
  static GMARK_CSS_Element_Handle parent(void * user, GMARK_CSS_Element_Handle e) {
    ups++;
    return real->parent(user, e);
  }
  static const GMARK_CSS_Element_Interface * over(const GMARK_CSS_Element_Interface * iface) {
    real = iface;
    table = *iface;
    table.parent = &Counting::parent;
    EXPECT_EQ(iface->inheritance_parent, nullptr) << "the walks up the inheritance parents are counted by `parent`";
    return &table;
  }
};
GMARK_CSS_Element_Interface Counting::table;
const GMARK_CSS_Element_Interface * Counting::real;
uint64_t Counting::ups;

std::string deep(size_t depth, const char * sheet, const char * at_top = "") {
  std::string html = "<!DOCTYPE html><style>";
  html += sheet;
  html += "</style><body><div id=top ";
  html += at_top;
  html += ">";
  for (size_t i = 1; i < depth; i++) {
    html += "<div>";
  }
  return html + "<span id=leaf>x</span>";
}

struct Work {
  uint64_t ups, computes;
};

/* every <div> read once, top down: a property that is computed, and one that asks whether a box is made at all */
Work read_all(size_t depth, size_t bound, const char * pseudo, const char * sheet = "div{color:red} ::selection{color:blue}") {
  Cs m(deep(depth, sheet, "class=a"), [bound](GMARK_CSSOM_Config & c) {
    c.max_cached_styles = bound;
    c.element_interface = Counting::over(c.element_interface);
  });
  const std::vector<GMARK_Tree_Node *> divs = m.page->all("div");
  EXPECT_EQ(divs.size(), depth);
  Counting::ups = 0;
  const uint64_t before = m.dc().computed_computes;
  for (GMARK_Tree_Node * e : divs) {
    GMARK_CSSOM_Decl * d = nullptr;
    EXPECT_EQ(gmark_cssom_computed_style(m.doc->d, gmark_css_markup_handle(e), pseudo, pseudo ? std::strlen(pseudo) : 0, &d), GMARK_CSS_OK);
    Decl decl(d);
    EXPECT_EQ(get(decl.d, "color"), pseudo && std::strcmp(pseudo, "::selection") == 0 ? "rgb(0, 0, 255)" : "rgb(255, 0, 0)");
    EXPECT_NE(get(decl.d, "width"), "<none>");
    EXPECT_NE(get(decl.d, "margin-left"), "<none>");
  }
  return {Counting::ups, m.dc().computed_computes - before};
}

TEST(CssomComputedDepth, EveryElementOfADeepTreeCostsTheSameAsOneOfAShallowTree) {
  for (const size_t bound : {static_cast<size_t>(0), static_cast<size_t>(16)}) { /* the default, and one far below the depth */
    for (const char * pseudo : {static_cast<const char *>(nullptr), "::selection", "::before"}) {
      SCOPED_TRACE(std::string(pseudo ? pseudo : "element") + " bound " + std::to_string(bound));
      const Work a = read_all(100, bound, pseudo);
      const Work b = read_all(400, bound, pseudo);
      /* four times the elements: about four times the work, never sixteen */
      EXPECT_LE(b.ups, a.ups * 5);
      EXPECT_LE(b.ups, 400u * 40);
      EXPECT_LE(b.computes, a.computes * 5);
      EXPECT_LE(b.computes, 400u * 4);
    }
  }
}

TEST(CssomComputedDepth, AScopeRuleCostsTheSameForEveryElementOfADeepTree) {
  const char * const sheet = "@scope (.a) to (.b){div{color:red}} @scope (body){> div{color:red} div div{top:0}} @scope (div){div:not(div){top:0}} ::selection{color:blue}";
  const Work a = read_all(100, 0, nullptr, sheet);
  const Work b = read_all(400, 0, nullptr, sheet);
  EXPECT_LE(b.ups, a.ups * 5);
  EXPECT_LE(b.ups, 400u * 60);
}

TEST(CssomComputedDepth, TheAnswersAreThoseOfAnUnboundedCache) {
  const std::string html = "<!DOCTYPE html><style>#top{color:red} div div div{color:green} .h{display:none} ::selection{color:inherit} .s::selection{color:blue}</style>"
                           "<body><div id=top><div><div class=s><div><details open><summary>s</summary><div><div class=h><div id=in>x</div></div></div></details>"
                           "<div><div><div id=low>y</div></div></div></div></div></div></div>";
  const char * const names[] = {"color", "display", "width", "margin-left"};
  std::vector<std::string> want;
  for (const size_t bound : {static_cast<size_t>(0), static_cast<size_t>(1), static_cast<size_t>(3)}) {
    Cs m(html, [bound](GMARK_CSSOM_Config & c) { c.max_cached_styles = bound; });
    std::vector<std::string> got;
    const std::vector<GMARK_Tree_Node *> all = m.page->all("*");
    for (size_t k = 0; k < all.size() * 3; k++) {
      GMARK_Tree_Node * e = all[(k * 7 + k / all.size()) % all.size()];
      for (const char * pseudo : {static_cast<const char *>(nullptr), "::selection"}) {
        GMARK_CSSOM_Decl * d = nullptr;
        ASSERT_EQ(gmark_cssom_computed_style(m.doc->d, gmark_css_markup_handle(e), pseudo, pseudo ? std::strlen(pseudo) : 0, &d), GMARK_CSS_OK);
        Decl decl(d);
        for (const char * name : names) {
          got.push_back(get(decl.d, name));
        }
      }
    }
    if (want.empty()) {
      want = got;
    }
    else {
      EXPECT_EQ(got, want) << bound;
    }
  }
}

/* The version of a style hashes what it has not hashed for another: a chain that declares one new custom property a level gives the element at depth i all i of them, and they are digested once
 * each (with the part of the map each element remakes), not once for every element below. */
TEST(CssomComputedDepth, TheVersionsOfAChainThatDeclaresACustomPropertyALevelDigestEachOnce) {
  uint64_t work[2] = {0, 0};
  const size_t depths[2] = {100, 400};
  for (int k = 0; k < 2; k++) {
    std::string html = "<!DOCTYPE html><body>";
    for (size_t i = 0; i < depths[k]; i++) {
      html += "<div style='--p" + std::to_string(i) + ":" + std::to_string(i) + "'>";
    }
    Cs m(html);
    std::set<uint64_t> versions;
    for (GMARK_Tree_Node * e : m.page->all("div")) {
      uint64_t v = 0;
      ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), gmark_css_markup_handle(e), nullptr, 0, &v), GMARK_CSS_OK);
      versions.insert(v);
    }
    EXPECT_EQ(versions.size(), depths[k]);
    work[k] = m.dc().computed_version_digests;
  }
  EXPECT_GT(work[0], 100u);
  /* a value and the path of its name, about twice the logarithm of the names: some 6,000 for 400 names, where each element digesting all it has would be 80,000. The map's shape is made from a
     random seed, so the bound is between the two and no ratio of the counts is asked */
  EXPECT_LE(work[1], 400u * 40);
}

/* The roots of most `@scope` rules are found once for the elements of a tree. A limit written `:scope > x` makes each ancestor be tried in turn instead, so adding one that matches nothing
 * asks the same questions the long way. */
TEST(CssomComputedDepth, TheShortWayThroughAScopeAnswersAsTheRootByRootWay) {
  /* a start, a limit and a rule; the margin each sets tells them apart */
  const char * const rules[][3] = {{".a", ".b", "div"}, {".c", "", "> div"}, {".d", ".c", "div"}, {".a", ".a .d", ".c"}, {".c", ".d, .b", ".a"}, {".a", ":scope .b", "div"},
      {"", ".c", ".d"}, {".a", "", "div .c"}, {".c", ".b", "div > .a"}, {".d", ":scope .a", ".b div"}, {".a", ".d", ".c .b"}, {".b", "", ".a + div"}, {".a", ".b", ":scope.a div"},
      {".a", ":scope .b", "div .c"}, {".a", ":scope .c", "div div"}};
  uint32_t state = 5;
  const auto next = [&state](uint32_t n) {
    state = state * 1103515245u + 12345u;
    return (state >> 16) % n;
  };
  for (int tree = 0; tree < 12; tree++) {
    std::string body = "<body>";
    std::vector<int> open;
    for (int i = 0; i < 80; i++) {
      while (!open.empty() && next(4) == 0) {
        body += "</div>";
        open.pop_back();
      }
      static const char * const classes[] = {"a", "b", "c", "d", "a b", "a c", "", "", ""};
      body += std::string("<div class='") + classes[next(9)] + "'>";
      open.push_back(i);
    }
    for (const auto & rule : rules) {
      std::vector<std::string> answers[2];
      for (int f = 0; f < 2; f++) {
        const std::string start = rule[0][0] ? std::string("(") + rule[0] + ")" : "";
        std::string limit = rule[1];
        if (f) {
          limit += std::string(limit.empty() ? "" : ", ") + ":scope > nothing";
        }
        Cs m("<!DOCTYPE html><style>@scope " + start + (limit.empty() ? "" : " to (" + limit + ")") + " {" + rule[2] + "{margin-left:1px}}</style>" + body);
        for (GMARK_Tree_Node * e : m.page->all("div")) {
          GMARK_CSSOM_Decl * decl = nullptr;
          ASSERT_EQ(gmark_cssom_computed_style(m.doc->d, gmark_css_markup_handle(e), nullptr, 0, &decl), GMARK_CSS_OK);
          Decl held(decl);
          answers[f].push_back(get(held.d, "margin-left"));
        }
      }
      EXPECT_EQ(answers[0], answers[1]) << "tree " << tree << ": " << rule[0] << " to " << rule[1] << " { " << rule[2] << " }";
    }
  }
}

/* What is kept about an element's ancestors goes with the change of any of them. */
TEST(CssomComputedDepth, AChangeAboveIsSeenBelow) {
  for (const size_t bound : {static_cast<size_t>(0), static_cast<size_t>(4)}) {
    SCOPED_TRACE(bound);
    Cs m(deep(40, "div{width:50%} .gone{display:none} .blue::selection{color:blue} #leaf{margin-left:auto}"), [bound](GMARK_CSSOM_Config & c) { c.max_cached_styles = bound; });
    GMARK_Tree_Node * top = m.el("#top");
    GMARK_Tree_Node * leaf = m.el("#leaf");
    ASSERT_TRUE(top && leaf);
    const auto read = [&](const char * pseudo, const char * property) {
      GMARK_CSSOM_Decl * d = nullptr;
      EXPECT_EQ(gmark_cssom_computed_style(m.doc->d, gmark_css_markup_handle(leaf), pseudo, pseudo ? std::strlen(pseudo) : 0, &d), GMARK_CSS_OK);
      Decl decl(d);
      return get(decl.d, property);
    };
    const std::string black = read("::selection", "color");
    EXPECT_EQ(read(nullptr, "display"), "inline");
    EXPECT_NE(read(nullptr, "margin-left"), "0px") << "a box is made: the value is the computed one";
    ASSERT_EQ(gmark_tree_element_set_attribute(top, nullptr, nullptr, "class", "blue", 4), GMARK_TREE_OK);
    ASSERT_EQ(m.sync(), GMARK_CSS_OK);
    EXPECT_EQ(read("::selection", "color"), "rgb(0, 0, 255)");
    ASSERT_EQ(gmark_tree_element_set_attribute(top, nullptr, nullptr, "class", "gone", 4), GMARK_TREE_OK);
    ASSERT_EQ(m.sync(), GMARK_CSS_OK);
    EXPECT_EQ(read("::selection", "color"), black);
    /* out of the document: no style; back: a style again */
    GMARK_Tree_Node * body = gmark_tree_node_parent(top);
    ASSERT_EQ(gmark_tree_remove(top), GMARK_TREE_OK);
    ASSERT_EQ(m.sync(), GMARK_CSS_OK);
    EXPECT_EQ(read(nullptr, "display"), "");
    ASSERT_EQ(gmark_tree_append_child(body, top), GMARK_TREE_OK);
    ASSERT_EQ(m.sync(), GMARK_CSS_OK);
    EXPECT_EQ(read(nullptr, "display"), "inline");
  }
}

/* A declaration block held for an element in between keeps its record when the sheets change, and with it nothing that was found above it. */
TEST(CssomComputedDepth, AChangeOfTheSheetsAboveAHeldElementIsSeenBelow) {
  Cs m(deep(40, ".flex{display:flex}"));
  GMARK_Tree_Node * leaf = m.el("#leaf");
  ASSERT_TRUE(leaf);
  ASSERT_EQ(gmark_tree_element_set_attribute(gmark_tree_node_parent(leaf), nullptr, nullptr, "class", "flex", 4), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  GMARK_Tree_Node * mid = leaf;
  for (int i = 0; i < 20; i++) {
    mid = gmark_tree_node_parent(mid);
  }
  GMARK_CSSOM_Decl * held = nullptr;
  ASSERT_EQ(gmark_cssom_computed_style(m.doc->d, gmark_css_markup_handle(mid), nullptr, 0, &held), GMARK_CSS_OK);
  Decl kept(held);
  const auto read = [&] {
    GMARK_CSSOM_Decl * d = nullptr;
    EXPECT_EQ(gmark_cssom_computed_style(m.doc->d, gmark_css_markup_handle(leaf), nullptr, 0, &d), GMARK_CSS_OK);
    Decl decl(d);
    return get(decl.d, "min-width");
  };
  EXPECT_EQ(read(), "auto") << "a flex item";
  EXPECT_EQ(get(kept.d, "min-width"), "0px");
  GMARK_CSSOM_Sheet * sheet = m.sheet(m.el("style"));
  ASSERT_NE(sheet, nullptr);
  const char * const rule = "#top{display:none}";
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, rule, std::strlen(rule), 0, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(read(), "0px") << "no box is made";
  gmark_cssom_sheet_release(sheet);
}

}  // namespace
