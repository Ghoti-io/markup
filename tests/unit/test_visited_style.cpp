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
 * GMARK_CSS_VISITED_RESTRICTED: what a `:visited` rule gives an element, in the style it is drawn with and in the style a program reads.
 */

#include <gtest/gtest.h>

#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/html.h>

#include "../cssom_markup_test_support.h"

using namespace com;

namespace {

/// A document whose links with `href="/seen"` are in the history.
struct Visited {
  GMARK_Tree_Document * markup = nullptr;
  GMARK_CSS_Markup_Adapter * adapter = nullptr;
  GMARK_CSS_Selector_Match_Options mo{};
  std::unique_ptr<Doc> doc;
  GMARK_CSSOM_Markup_Binding * binding = nullptr;
  std::string seen = "/seen";

  explicit Visited(const std::string & html) {
    GMARK_HTML_Parse_Options po = gmark_html_parse_options_default();
    EXPECT_EQ(gmark_html_parse(html.data(), html.size(), &po, &markup, nullptr), GMARK_HTML_OK);
    GMARK_CSS_Markup_Options o = {};
    o.user = this;
    o.visited = [](void * user, const GMARK_Tree_Node * link) {
      GMARK_Tree_Attribute h;
      return gmark_tree_element_get_attribute(link, nullptr, "href", &h) && std::string(h.value, h.value_length) == static_cast<Visited *>(user)->seen;
    };
    EXPECT_EQ(gmark_css_markup_adapter_new(markup, &o, &adapter), GMARK_CSS_OK);
    mo = gmark_css_markup_match_options(adapter);
    doc = std::make_unique<Doc>([&](GMARK_CSSOM_Config & c) {
      c.element_interface = gmark_css_markup_interface(adapter);
      c.match_options = &mo;
      c.tree_version = &gmark_cssom_markup_tree_version;
      c.tree_version_user = markup;
    });
    GMARK_CSSOM_Markup_Options bo = gmark_cssom_markup_options_default();
    EXPECT_EQ(gmark_cssom_markup_binding_new(doc->d, gmark_cssom_document_scope(doc->d), markup, &bo, &binding), GMARK_CSS_OK);
    EXPECT_EQ(gmark_cssom_markup_sync(binding, nullptr), GMARK_CSS_OK);
  }
  ~Visited() {
    gmark_cssom_markup_binding_free(binding);
    doc.reset();
    gmark_css_markup_adapter_free(adapter);
    gmark_tree_document_free(markup);
  }
  static GMARK_Tree_Node * find(const GMARK_Tree_Node * top, const std::string & id) {
    for (GMARK_Tree_Node * n = gmark_tree_node_first_child(top); n; n = gmark_tree_node_next_sibling(n)) {
      GMARK_Tree_Attribute a;
      if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT && gmark_tree_element_get_attribute(n, nullptr, "id", &a) && id == std::string(a.value, a.value_length)) {
        return n;
      }
      if (GMARK_Tree_Node * f = find(n, id)) {
        return f;
      }
    }
    return nullptr;
  }
  static std::string text(const GMARK_CSS_Computed_Style * style, const char * property) {
    const GMARK_CSS_Value_Set * set = nullptr;
    if (gmark_css_computed_get_by_name(style, property, std::strlen(property), &set, nullptr) != GMARK_CSS_OK || !gmark_css_value_set_root(set)) {
      return "-";
    }
    GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
    char * buf = nullptr;
    size_t n = 0;
    EXPECT_EQ(gmark_css_serialize_value_buffer(gmark_css_value_set_root(set), &so, &buf, &n), GMARK_CSS_OK);
    std::string out(buf, n);
    gmark_css_serialize_buffer_free(&so, buf);
    return out;
  }
  /// What a program reads of the element's property, then what it is drawn with where that differs.
  std::string value(const char * id, const char * property, const char * pseudo = nullptr) {
    GMARK_CSS_Computed_Style * s = nullptr;
    EXPECT_EQ(gmark_cssom_document_computed_style(doc->d, gmark_css_markup_handle(find(gmark_tree_document_root(markup), id)), pseudo, pseudo ? std::strlen(pseudo) : 0, &s), GMARK_CSS_OK);
    if (!s) {
      return "no style";
    }
    const std::string read = text(s, property), drawn = text(gmark_css_computed_painted(s), property);
    gmark_css_computed_free(s);
    return read == drawn ? read : read + " | " + drawn;
  }
  uint64_t version(const char * id) {
    uint64_t v = 0;
    EXPECT_EQ(gmark_cssom_document_computed_style_version(doc->d, gmark_css_markup_handle(find(gmark_tree_document_root(markup), id)), nullptr, 0, &v), GMARK_CSS_OK);
    return v;
  }
};

const char * kRed = "rgb(255, 0, 0)";
const char * kBoth = "rgb(255, 0, 0) | rgb(0, 128, 0)";

std::string page(const std::string & css, const std::string & body = "<a id=a href=/seen>x<i id=in></i></a><i id=next></i><a id=b href=/new>y</a><p id=p><a href=/seen></a></p>") {
  return "<!DOCTYPE html><style>" + css + "</style><body>" + body;
}

}  // namespace

TEST(VisitedStyle, AColorIsDrawnAndNeverRead) {
  const char * properties[] = {"color", "background-color", "border-top-color", "border-left-color", "outline-color", "column-rule-color", "text-decoration-color",
      "text-emphasis-color", "-webkit-text-fill-color", "-webkit-text-stroke-color", "caret-color", "fill", "stroke"};
  for (const char * p : properties) {
    Visited v(page(std::string("#a,#b{") + p + ":red}#a:visited,#b:visited{" + p + ":green}"));
    EXPECT_EQ(v.value("a", p), kBoth) << p;
    EXPECT_EQ(v.value("b", p), kRed) << p << ": not in the history";
  }
}

TEST(VisitedStyle, NothingButColorsIsTaken) {
  Visited v(page("#a{--c:red;width:1px;border:2px solid red;box-shadow:0 0 red;background-color:blue}#a:visited{width:9px;border:10px dashed green;box-shadow:0 0 green;--c:green;color-scheme:dark;"
                 "background-color:var(--c)}"));
  EXPECT_EQ(v.value("a", "width"), "1px");
  EXPECT_EQ(v.value("a", "border-top-width"), "2px");
  EXPECT_EQ(v.value("a", "border-top-style"), "solid");
  EXPECT_EQ(v.value("a", "box-shadow-color"), kRed);
  EXPECT_EQ(v.value("a", "color-scheme"), "normal");
  EXPECT_EQ(v.value("a", "border-top-color"), kBoth);
  EXPECT_EQ(v.value("a", "background-color"), "rgb(0, 0, 255) | rgb(255, 0, 0)") << "var() reads the unvisited custom property";
}

TEST(VisitedStyle, TheAlphaIsTheUnvisitedOne) {
  Visited v(page("#a{background-color:rgba(255,0,0,.5);outline-color:red}#a:visited{background-color:blue;outline-color:rgba(0,128,0,.25)}"));
  EXPECT_EQ(v.value("a", "background-color"), "rgba(255, 0, 0, 0.5) | color(srgb 0 0 1 / 0.5)");
  EXPECT_EQ(v.value("a", "outline-color"), "rgb(255, 0, 0) | color(srgb 0 0.501961 0)");
}

TEST(VisitedStyle, TransparentNoneAndListsChangeNothing) {
  Visited v(page("#a{background-color:red;fill:none;stroke:red;column-rule-color:red}#a:visited{background-color:transparent;fill:green;stroke:none;column-rule-color:green,blue}"));
  EXPECT_EQ(v.value("a", "background-color"), kRed);
  EXPECT_EQ(v.value("a", "fill"), "none");
  EXPECT_EQ(v.value("a", "stroke"), kRed);
  EXPECT_EQ(v.value("a", "column-rule-color"), "rgb(255, 0, 0) | currentcolor") << "a list from `:visited` leaves the current color, as Chromium draws it";
}

TEST(VisitedStyle, TheLinkStateOfTheUnvisitedPassDoesNotReachTheColors) {
  Visited v(page("#a:link{color:red !important;width:1px}a:visited{color:green}"));
  EXPECT_EQ(v.value("a", "color"), kBoth) << "`:link` matches no visited link where the colors are cascaded";
  EXPECT_EQ(v.value("a", "width"), "1px") << "and matches it everywhere else";
}

TEST(VisitedStyle, DescendantsInheritWhatIsDrawn) {
  Visited v(page("#a{color:red;background-color:red}#a:visited{color:green;background-color:green}#in{background-color:inherit;border-top-color:currentcolor}#a::before{content:'';color:red}#a:visited::before{color:green}"));
  EXPECT_EQ(v.value("in", "color"), kBoth);
  EXPECT_EQ(v.value("in", "background-color"), kBoth);
  EXPECT_EQ(v.value("a", "color", "::before"), kBoth);
}

TEST(VisitedStyle, OnlyTheRelevantLinkMatches) {
  // beside a sibling combinator only what is right of it may be :visited, and :has() never matches it
  Visited v(page("#next,#in,#p,#a{color:red}#a:visited+#next{color:green}#a:link+#next{background-color:green}#a:visited>#in{color:green}#p:has(:visited){color:green}"
                 "#p:has(:link){background-color:green}body>:visited{outline-color:green}"));
  EXPECT_EQ(v.value("next", "color"), kRed);
  EXPECT_EQ(v.value("next", "background-color"), "rgb(0, 128, 0)");
  EXPECT_EQ(v.value("in", "color"), kBoth);
  EXPECT_EQ(v.value("p", "color"), kRed);
  EXPECT_EQ(v.value("p", "background-color"), "rgb(0, 128, 0)");
  EXPECT_NE(v.value("a", "outline-color").find("|"), std::string::npos);
  Visited w(page("#a i+b{color:red}#a:visited i+b{color:green}b+#c{color:red}b+#c:visited{color:green}", "<a id=a href=/seen><i></i><b id=in></b></a><b></b><a id=c href=/seen></a>"));
  EXPECT_EQ(w.value("in", "color"), kRed) << "nothing left of a sibling combinator is visited";
  EXPECT_EQ(w.value("c", "color"), kBoth);
}

TEST(VisitedStyle, SelectorsAProgramAsksWithSeeNoVisitedLink) {
  Visited v(page(""));
  const GMARK_CSS_Element_Interface * i = gmark_css_markup_interface(v.adapter);
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  ASSERT_EQ(gmark_css_selector_match_context_new(i, &v.mo, &ctx), GMARK_CSS_OK);
  for (const char * text : {":visited", ":link"}) {
    GMARK_CSS_Selector_List * list = nullptr;
    ASSERT_EQ(gmark_css_selector_parse(text, std::strlen(text), nullptr, &list, nullptr), GMARK_CSS_OK);
    GMARK_CSS_Selector_Match_Result r = {};
    ASSERT_EQ(gmark_css_selector_match(list, ctx, gmark_css_markup_handle(Visited::find(gmark_tree_document_root(v.markup), "a")), nullptr, &r), GMARK_CSS_OK);
    EXPECT_EQ(r.matched, std::string(text) == ":link") << text;
    gmark_css_selector_list_free(list);
  }
  gmark_css_selector_match_context_free(ctx);
}

TEST(VisitedStyle, TheVersionChangesWithWhatIsDrawn) {
  Visited v(page("#a{color:red}#a:visited{color:green}"));
  const uint64_t before = v.version("a");
  v.seen = "/other";
  gmark_cssom_document_tree_changed(v.doc->d);   // the history moved, not the tree
  EXPECT_NE(v.version("a"), before);
  EXPECT_EQ(v.value("a", "color"), kRed);
}
