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
 * `:link-to()` and `@location` (CSS Navigation Matching): the argument's grammar and serialization, what a link's address is (the document URL, `base`), the three kinds of
 * argument, and that a change of an address or of a rule is seen.
 */

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

#include <ghoti.io/markup/css/css_location.h>

using namespace cc;

namespace {

/// An allocator that refuses the `fail`th allocation and every one after it.
struct Failing {
  size_t made = 0, fail = SIZE_MAX;
  GMARK_Allocator a{};
  Failing() {
    a.ctx = this;
    a.malloc_fn = [](void * c, size_t n) -> void * { return static_cast<Failing *>(c)->ok() ? std::malloc(n ? n : 1) : nullptr; };
    a.calloc_fn = [](void * c, size_t k, size_t n) -> void * { return static_cast<Failing *>(c)->ok() ? std::calloc(k ? k : 1, n ? n : 1) : nullptr; };
    a.realloc_fn = [](void * c, void * p, size_t n) -> void * { return static_cast<Failing *>(c)->ok() ? std::realloc(p, n ? n : 1) : nullptr; };
    a.free_fn = [](void *, void * p) { std::free(p); };
  }
  bool ok() {
    return made++ < fail;
  }
};

/// The selector as it is written back, or "invalid".
std::string canonical(const std::string & text) {
  GMARK_CSS_Selector_List * list = nullptr;
  const GMARK_CSS_Status st = gmark_css_selector_parse(text.data(), text.size(), nullptr, &list, nullptr);
  if (st != GMARK_CSS_OK || !list) {
    return "invalid";
  }
  std::string s;
  const GMARK_Tree_Sink sink = {&css_test::string_sink, &s};
  EXPECT_EQ(gmark_css_selector_serialize(list, &sink), GMARK_CSS_OK);
  gmark_css_selector_list_free(list);
  return s;
}

/// A page with a base, a style sheet and links; the ids of the links that are green.
std::string green(const std::string & css, const std::string & links, const std::string & base = "<base href='https://example.test/dir/page.html'>") {
  Cs m("<!DOCTYPE html><html><head>" + base + "<style>" + css + "</style></head><body>" + links + "</body></html>");
  std::string out;
  for (GMARK_Tree_Node * e : m.page->all("[id]")) {
    GMARK_Tree_Attribute a;
    EXPECT_TRUE(gmark_tree_element_get_attribute(e, nullptr, "id", &a));
    const std::string id(a.value, a.value_length);
    if (m.value(("#" + id).c_str(), "--x") == "y") {
      out += out.empty() ? id : " " + id;
    }
  }
  return out;
}

const char * kLinks = "<a id=a href='other.html'>x</a><a id=b href='sub/other.html'>x</a><a id=c href='https://else.test/dir/other.html'>x</a>"
                      "<area id=d href='/dir/other.html#top'><a id=e>x</a><p id=f href='other.html'>x</p>";

TEST(CssLinkTo, TheArgumentIsAUrlANameOrAPattern) {
  EXPECT_EQ(canonical(":link-To( --loc )"), ":link-to(--loc)");
  EXPECT_EQ(canonical(":link-to( url-Pattern( '/:foo/*' ) )"), ":link-to(url-pattern(\"/:foo/*\"))");
  EXPECT_EQ(canonical(":link-To( Url( /foo/ ) )"), ":link-to(url(\"/foo/\"))");
  EXPECT_EQ(canonical(":link-to(url('/foo/'))"), ":link-to(url(\"/foo/\"))");
  for (const char * bad : {":link-to()", ":link-to(--loc garbage)", ":link-to(rgb(255 0 0))", ":link-to(url(255 0 0))", ":link-to(loc)", ":link-to(\"x\")",
           ":link-to(url-pattern(x))", ":link-to(url-pattern('a' 'b'))", ":link-to"}) {
    EXPECT_EQ(canonical(bad), "invalid") << bad;
  }
}

TEST(CssLinkTo, APatternMatchesTheAddressResolvedAgainstTheBase) {
  EXPECT_EQ(green(":link-to(url-pattern('/*/other.html')){--x:y}", kLinks), "a b d");
  EXPECT_EQ(green(":link-to(url-pattern('https://else.test/*')){--x:y}", kLinks), "c");
  EXPECT_EQ(green("a:not(:link-to(url-pattern('/*/other.html'))){--x:y}", kLinks), "c e");
  /* without a document URL or a base, only an absolute address is one, and a relative pattern is none */
  EXPECT_EQ(green(":link-to(url-pattern('/*/other.html')){--x:y}", kLinks, ""), "");
  EXPECT_EQ(green(":link-to(url-pattern('https://else.test/*')){--x:y}", kLinks, ""), "c");
  /* a base that does not parse leaves none */
  EXPECT_EQ(green(":link-to(url-pattern('/*/other.html')){--x:y}", kLinks, "<base href='http://['>"), "");
}

TEST(CssLinkTo, AUrlIsComparedWithItsFragment) {
  EXPECT_EQ(green(":link-to(url(other.html)){--x:y}", kLinks), "a");
  EXPECT_EQ(green(":link-to(url('/dir/other.html#top')){--x:y}", kLinks), "d");
}

TEST(CssLinkTo, APatternThatIsRefusedMatchesNothing) {
  EXPECT_EQ(green(":link-to(url-pattern('(')){--x:y}", kLinks), "");
  EXPECT_EQ(green(":link-to(url-pattern('(')){--x:y} a:link-to(url-pattern('*://*/*')){--x:y}", kLinks), "a b c");
}

TEST(CssLinkTo, AnAreaAnSvgLinkAndTheTreeAroundOne) {
  EXPECT_EQ(green(":link-to(url(other.html)) span{--x:y}", "<a href=other.html><span id=s>x</span></a><a href=no.html><span id=t>x</span></a>"), "s");
  EXPECT_EQ(green(":link-to(url(other.html)){--x:y}", "<svg><a id=g href=other.html></a><a id=h xlink:href=other.html></a></svg>"), "g h");
}

TEST(CssLinkTo, ALocationNamesAPattern) {
  const std::string rule = ":link-to(--r){--x:y}";
  EXPECT_EQ(green("@location --r { pathname: '/*/other.html' }" + rule, kLinks), "a b d"); /* the host is the base's */
  EXPECT_EQ(green("@location --r { pattern: url-pattern('/dir/:n') }" + rule, kLinks), "a d");
  EXPECT_EQ(green("@location --r { pathname: '/nowhere' } @location --r { pattern: url-pattern('/dir/:n') }" + rule, kLinks), "a d"); /* the last one */
  EXPECT_EQ(green("@location --r { pathname: '/nowhere'; pathname: '/dir/other.html' }" + rule, kLinks), "a d");
  EXPECT_EQ(green("@location --r { protocol: 'https'; hostname: 'else.test' }" + rule, kLinks), "c");
  EXPECT_EQ(green("@location --r { pathname: '/dir/*'; base-url: url('https://else.test/') }" + rule, kLinks), "c");
  EXPECT_EQ(green("@location --r { pathname: '/dir/:n'; base-url: document }" + rule, kLinks), "a d");
  /* both kinds of descriptor: the rule is ignored, and an earlier one stands */
  EXPECT_EQ(green("@location --r { pathname: '/dir/*'; pattern: url-pattern('/*') }" + rule, kLinks), "");
  EXPECT_EQ(green("@location --r { pathname: '/dir/:n' } @location --r { pathname: '/x'; pattern: url-pattern('/*') }" + rule, kLinks), "a d");
  /* invalid descriptors are ignored; a name not dashed and a name not defined match nothing */
  EXPECT_EQ(green("@location --r { pathname: '/dir/other.html'; username: 'u'; port: 3; hash: url('x') }" + rule, kLinks), "a d");
  EXPECT_EQ(green("@location r { pathname: '/*' }" + rule, kLinks), "");
  EXPECT_EQ(green(rule, kLinks), "");
}

TEST(CssLinkTo, AChangeOfAnAddressOrOfARuleIsSeen) {
  Cs m("<!DOCTYPE html><html><head><base href='https://example.test/dir/page.html'><style>:link-to(--r){--x:y}</style></head><body><a id=a href=wait>x</a></body></html>");
  EXPECT_EQ(m.value("#a", "--x"), "");
  set_attr(m.el("#a"), "href", "other.html");
  EXPECT_EQ(m.value("#a", "--x"), "");
  GMARK_Tree_Node * style = make_style(m.markup(), "@location --r { pathname: '/dir/other.html' }");
  append(m.el("head"), style);
  EXPECT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#a", "--x"), "y");
  set_attr(m.el("#a"), "href", "elsewhere.html");
  EXPECT_EQ(m.value("#a", "--x"), "");
  set_attr(m.el("#a"), "href", "other.html");
  EXPECT_EQ(m.value("#a", "--x"), "y");
  set_attr(m.el("base"), "href", "https://example.test/moved/page.html");
  EXPECT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#a", "--x"), "");
}

TEST(CssLinkTo, ACallerThatMatchesItselfGivesTheDocumentAndTheNames) {
  const std::string html = "<!DOCTYPE html><a id=a href=other.html>x</a>";
  GMARK_Tree_Document * markup = nullptr;
  GMARK_HTML_Result hr;
  std::memset(&hr, 0, sizeof hr);
  ASSERT_EQ(gmark_html_parse(html.data(), html.size(), nullptr, &markup, &hr), GMARK_HTML_OK);
  gmark_html_result_free(&hr);
  GMARK_CSS_Markup_Options options{};
  options.document_url = "https://example.test/dir/page.html";
  GMARK_CSS_Markup_Adapter * adapter = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(markup, &options, &adapter), GMARK_CSS_OK);
  const GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(adapter);
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  ASSERT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(adapter), &mo, &ctx), GMARK_CSS_OK);

  css_test::Parsed p;
  css_test::parse_into(p, gmark_css_parse_stylesheet, std::string("@location --r { pathname: '/dir/*' }"));
  GMARK_CSS_Locations * locations = nullptr;
  ASSERT_EQ(gmark_css_locations_new(nullptr, &locations), GMARK_CSS_OK);
  const GMARK_CSS_Rule * rule = &p.tree->rules[0];
  ASSERT_EQ(gmark_css_locations_add_rules(locations, &rule, 1, nullptr), GMARK_CSS_OK);

  GMARK_Tree_Node ** nodes = nullptr;
  size_t count = 0;
  ASSERT_EQ(gmark_tree_query_selector_all(gmark_tree_document_root(markup), "#a", 2, nullptr, &nodes, &count, nullptr), GMARK_TREE_OK);
  ASSERT_EQ(count, 1u);
  GMARK_Tree_Node * a = nodes[0];
  gmark_tree_query_free(nullptr, nodes);
  auto matches = [&](const char * selector) {
    GMARK_CSS_Selector_List * list = nullptr;
    EXPECT_EQ(gmark_css_selector_parse(selector, std::strlen(selector), nullptr, &list, nullptr), GMARK_CSS_OK);
    GMARK_CSS_Selector_Match_Result result;
    EXPECT_EQ(gmark_css_selector_match(list, ctx, gmark_css_markup_handle(a), nullptr, &result), GMARK_CSS_OK);
    gmark_css_selector_list_free(list);
    gmark_css_selector_match_reset(ctx);
    return result.matched;
  };
  EXPECT_TRUE(matches(":link-to(url-pattern('https://example.test/dir/*'))"));
  EXPECT_FALSE(matches(":link-to(--r)"));
  gmark_css_selector_match_set_locations(ctx, locations);
  EXPECT_TRUE(matches(":link-to(--r)"));

  gmark_css_selector_match_context_free(ctx);
  gmark_css_locations_free(locations);
  gmark_css_markup_adapter_free(adapter);
  gmark_tree_document_free(markup);
}

/* What an address or a pattern may cost is bounded, and running out of memory or over a bound is said, never answered with "no". */
TEST(CssLinkTo, AFailedAllocationAndAnOverlongAddressAreErrors) {
  Cs m("<!DOCTYPE html><html><head><base href='https://example.test/'></head><body><a id=a href=other.html>x</a></body></html>");
  const std::string text = "a:link-to(--r), :link-to(url(other.html)):link-to(url-pattern('/:n'))";
  GMARK_CSS_Selector_List * list = nullptr;
  ASSERT_EQ(gmark_css_selector_parse(text.data(), text.size(), nullptr, &list, nullptr), GMARK_CSS_OK);
  css_test::Parsed p;
  css_test::parse_into(p, gmark_css_parse_stylesheet, std::string("@location --r { pathname: '/:n' }"));
  const GMARK_CSS_Rule * rule = &p.tree->rules[0];
  auto run = [&](Failing & f, bool * matched) {
    GMARK_CSS_Locations * locations = nullptr;
    GMARK_CSS_Status st = gmark_css_locations_new(&f.a, &locations);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_locations_add_rules(locations, &rule, 1, "https://example.test/sheet.css");
    }
    GMARK_CSS_Selector_Match_Options mo = m.page->mo;
    mo.allocator = &f.a;
    GMARK_CSS_Selector_Match_Context * ctx = nullptr;
    if (st == GMARK_CSS_OK) {
      st = gmark_css_selector_match_context_new(gmark_css_markup_interface(m.page->adapter), &mo, &ctx);
    }
    if (st == GMARK_CSS_OK) {
      gmark_css_selector_match_set_locations(ctx, locations);
      GMARK_CSS_Selector_Match_Result result;
      st = gmark_css_selector_match(list, ctx, m.handle("#a"), nullptr, &result);
      *matched = result.matched;
    }
    gmark_css_selector_match_context_free(ctx);
    gmark_css_locations_free(locations);
    return st;
  };
  size_t failures = 0;
  for (size_t n = 0;; n++) {
    Failing f;
    f.fail = n;
    bool matched = false;
    const GMARK_CSS_Status st = run(f, &matched);
    if (st == GMARK_CSS_OK) {
      EXPECT_TRUE(matched);
      break;
    }
    ASSERT_EQ(st, GMARK_CSS_E_OOM) << n;
    failures++;
  }
  EXPECT_GT(failures, 10u);

  set_attr(m.el("#a"), "href", std::string(70000, 'a'));
  Failing f;
  bool matched = false;
  EXPECT_EQ(run(f, &matched), GMARK_CSS_E_LIMIT_MATCH_WORK);
  gmark_css_selector_list_free(list);
}

}  // namespace
