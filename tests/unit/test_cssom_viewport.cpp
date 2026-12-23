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
 * The viewport of a document that is laid out in pages: gmark_cssom_document_set_viewport() and gmark_cssom_document_root_style_at_viewport(). What is held is that a style made for one viewport
 * is never the answer for another, wherever the document keeps styles.
 */

#include <cmath>
#include <functional>
#include <string>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

/// Every way a value holds a viewport: a unit of each of the three, calc() with an absolute part, a font size and a line height that are inherited, `em` and `rem` of them, a registered
/// custom property (a value, and an initial value), an unregistered one, and a container unit with no container, which is of the small viewport.
const char * const kCss = "@property --reg { syntax: '<length>'; inherits: true; initial-value: 0px }"
    "@property --init { syntax: '<length>'; inherits: false; initial-value: 10vw }"
    "html { font-size: 5vw; line-height: 10vh; --reg: 25vw; --plain: 30vw }"
    "#t { width: 50vw; height: 50vh; margin-left: 10svw; margin-right: 10lvw; margin-top: 10dvh; padding-left: calc(10vw + 7px); padding-right: 10cqw; border-spacing: 10vmin 10vmax }"
    "#c { width: var(--reg); height: var(--plain); margin-left: 2em; margin-right: 2rem; padding-left: var(--init); padding-top: 1lh }";

std::string page(const std::string & css = kCss) {
  return "<!DOCTYPE html><html><head><style>" + css + "</style></head><body><div id=t><span id=c>x</span></div></body></html>";
}

std::string all(const Cs & p) {
  std::string out;
  for (const char * name : {"width", "height", "margin-left", "margin-right", "margin-top", "padding-left", "padding-right", "padding-top", "border-spacing", "font-size", "line-height"}) {
    out += std::string(name) + ":" + p.value("#t", name) + "/" + p.value("#c", name) + "; ";
  }
  return out;
}

/// The answers of a document that was made with this viewport and never had another.
std::string fresh(double width, double height, const std::string & css = kCss) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.small_viewport = env.large_viewport = env.dynamic_viewport = GMARK_CSS_Size{width, height};
  Cs p(page(css), [&](GMARK_CSSOM_Config & c) { c.environment = &env; });
  return all(p);
}

GMARK_CSS_Status set_viewport(const Cs & p, double width, double height) {
  const GMARK_CSS_Size size = {width, height};
  return gmark_cssom_document_set_viewport(p.d(), &size);
}

double px(const GMARK_CSS_Computed_Style * style, const char * name) {
  const GMARK_CSS_Value * v = gmark_css_computed_root(style, gmark_css_registry_find_property(R(), name, std::strlen(name)));
  return v && v->kind == GMARK_CSS_VAL_DIMENSION ? v->number : v && v->kind == GMARK_CSS_VAL_ZERO ? 0.0 : std::nan("");
}

struct At {
  GMARK_CSS_Computed_Style * style = nullptr;
  const GMARK_CSS_Compute_Context * context = nullptr;
  GMARK_CSS_Status status;
  At(const Cs & p, double width, double height, const char * root = "html") {
    const GMARK_CSS_Size size = {width, height};
    status = gmark_cssom_document_root_style_at_viewport(p.d(), p.handle(root), &size, &style, &context);
  }
  At(const At &) = delete;
  At & operator=(const At &) = delete;
  ~At() { gmark_css_computed_free(style); }
};

}  // namespace

TEST(CssomViewport, AViewportThatIsReplacedGivesWhatADocumentMadeWithItGives) {
  const std::string initial = fresh(1280, 800), small = fresh(400, 300), wide = fresh(600, 200);
  ASSERT_NE(small, wide);
  EXPECT_NE(small.find("width:200px/100px; height:150px/120px;"), std::string::npos) << small;
  Cs p(page());
  EXPECT_EQ(all(p), initial);
  ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
  EXPECT_EQ(all(p), small);
  ASSERT_EQ(set_viewport(p, 600, 200), GMARK_CSS_OK);
  EXPECT_EQ(all(p), wide);
  ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
  EXPECT_EQ(all(p), small);
  ASSERT_EQ(gmark_cssom_document_set_viewport(p.d(), nullptr), GMARK_CSS_OK);
  EXPECT_EQ(all(p), initial);
}

TEST(CssomViewport, AViewportSetBeforeAnythingIsReadIsTheOneOfTheFirstRead) {
  Cs p(page());
  ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
  EXPECT_EQ(all(p), fresh(400, 300));
}

TEST(CssomViewport, ADeclarationReadBeforeReadsItsValuesAgain) {
  Cs p(page());
  Decl d = p.computed("#t");
  EXPECT_EQ(get(d.d, "width"), "640px");
  ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
  EXPECT_EQ(get(d.d, "width"), "200px");
}

TEST(CssomViewport, TheVersionsMoveWithTheValuesAndOnlyWithThem) {
  Cs p(page("#t { width: 50vw } #c { width: 50px }"));
  uint64_t t1 = 0, t2 = 0, c1 = 0, c2 = 0, d1 = 0, d2 = 0, d3 = 0;
  const auto of = [&](const char * element, uint64_t * out) { return gmark_cssom_document_computed_style_version(p.d(), p.handle(element), nullptr, 0, out); };
  ASSERT_EQ(of("#t", &t1), GMARK_CSS_OK);
  ASSERT_EQ(of("#c", &c1), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_computed_style_document_version(p.d(), &d1), GMARK_CSS_OK);
  ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_computed_style_document_version(p.d(), &d2), GMARK_CSS_OK);
  EXPECT_NE(d1, d2);
  ASSERT_EQ(of("#t", &t2), GMARK_CSS_OK);
  ASSERT_EQ(of("#c", &c2), GMARK_CSS_OK);
  EXPECT_NE(t1, t2);
  EXPECT_EQ(c1, c2);
  const uint64_t computes = p.dc().computed_computes;
  ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_computed_style_document_version(p.d(), &d3), GMARK_CSS_OK);
  EXPECT_EQ(d2, d3) << "the viewport that is set is set again";
  EXPECT_EQ(p.value("#t", "width"), "200px");
  EXPECT_EQ(p.dc().computed_computes, computes);
}

TEST(CssomViewport, TwoDocumentsWithDifferentViewportsDoNotDisturbOneAnother) {
  Cs p(page()), q(page());
  ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
  ASSERT_EQ(set_viewport(q, 600, 200), GMARK_CSS_OK);
  EXPECT_EQ(all(p), fresh(400, 300));
  EXPECT_EQ(all(q), fresh(600, 200));
  EXPECT_EQ(all(p), fresh(400, 300));
}

TEST(CssomViewport, TheRestOfTheEnvironmentStays) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.default_font_size = 20;
  Cs p(page("#t { width: 2em; height: 50vh }"), [&](GMARK_CSSOM_Config & c) { c.environment = &env; });
  ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
  EXPECT_EQ(p.value("#t", "width"), "40px");
  EXPECT_EQ(p.value("#t", "height"), "150px");
}

TEST(CssomViewport, WhatIsNotAViewportIsRefused) {
  Cs p(page());
  EXPECT_EQ(gmark_cssom_document_set_viewport(nullptr, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(set_viewport(p, 0, 300), GMARK_CSS_E_INVALID);
  EXPECT_EQ(set_viewport(p, 400, -1), GMARK_CSS_E_INVALID);
  EXPECT_EQ(set_viewport(p, HUGE_VAL, 300), GMARK_CSS_E_INVALID);
  EXPECT_EQ(set_viewport(p, 400, std::nan("")), GMARK_CSS_E_INVALID);
  EXPECT_EQ(all(p), fresh(1280, 800));
}

TEST(CssomViewport, AContextOfTheCallerKeepsItsOwnViewport) {
  Cs p(page("html { font-size: 5vw } #t { width: 50vw }"));
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.small_viewport = env.large_viewport = env.dynamic_viewport = GMARK_CSS_Size{400, 300};
  GMARK_CSS_Compute_Options options = gmark_css_compute_options_default();
  options.elements = gmark_css_markup_interface(p.page->adapter);
  GMARK_CSS_Compute_Context * mine = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), &env, &options, &mine, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_compute_context(p.d(), mine), GMARK_CSS_OK);
  EXPECT_EQ(set_viewport(p, 600, 200), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK) << "it is the size already";
  EXPECT_EQ(p.value("#t", "width"), "200px");
  {
    At other(p, 600, 200), same(p, 400, 300);
    EXPECT_EQ(other.status, GMARK_CSS_E_UNSUPPORTED);
    EXPECT_EQ(other.style, nullptr);
    ASSERT_EQ(same.status, GMARK_CSS_OK);
    EXPECT_EQ(same.context, mine);
    EXPECT_EQ(px(same.style, "font-size"), 20);
  }
  ASSERT_EQ(gmark_cssom_document_set_compute_context(p.d(), nullptr), GMARK_CSS_OK);
  EXPECT_EQ(p.value("#t", "width"), "640px");
  gmark_css_compute_context_free(mine);
}

TEST(CssomViewport, TheRootOfAnotherViewportLeavesTheDocumentAlone) {
  Cs p(page());
  ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
  const std::string before = all(p);
  uint64_t v1 = 0, v2 = 0;
  ASSERT_EQ(gmark_cssom_document_computed_style_document_version(p.d(), &v1), GMARK_CSS_OK);
  At at(p, 480, 288);
  ASSERT_EQ(at.status, GMARK_CSS_OK);
  ASSERT_NE(at.style, nullptr);
  EXPECT_EQ(px(at.style, "font-size"), 24);
  ASSERT_EQ(gmark_cssom_document_computed_style_document_version(p.d(), &v2), GMARK_CSS_OK);
  EXPECT_EQ(v1, v2);
  EXPECT_EQ(p.value("html", "font-size"), "20px");
  EXPECT_EQ(all(p), before);
}

/* The declarations of a page rule: what they say in viewport units, in `em` and `rem` of the root, and in a registered custom property is of the one size. */
TEST(CssomViewport, TheContextOfAnotherViewportComputesWhatInheritsFromTheRoot) {
  Cs p(page());
  EXPECT_EQ(p.value("html", "font-size"), "64px");
  At at(p, 480, 288);
  ASSERT_EQ(at.status, GMARK_CSS_OK);
  const std::string text = "margin: 10vw 1em 1rem var(--init); padding-left: var(--reg)";
  GMARK_CSS_Style_Entry entry{};
  entry.keys.origin = GMARK_CSS_ORIGIN_AUTHOR;
  entry.text.data = text.data();
  entry.text.length = text.size();
  const GMARK_CSS_Style_Options options{}; // the entries alone: a page has no attributes
  GMARK_CSS_Computed_Style * style = nullptr;
  ASSERT_EQ(gmark_css_style_compute(at.context, nullptr, at.style, &entry, 1, &options, &style, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(px(style, "margin-top"), 48);
  EXPECT_EQ(px(style, "margin-right"), 24);
  EXPECT_EQ(px(style, "margin-bottom"), 24);
  EXPECT_EQ(px(style, "margin-left"), 48);
  EXPECT_EQ(px(style, "padding-left"), 120);
  gmark_css_computed_free(style);
}

TEST(CssomViewport, TheContextIsKeptForASizeAndGoesWithTheRegistrations) {
  Cs p(page());
  const GMARK_CSS_Compute_Context * first = nullptr;
  {
    At one(p, 480, 288), two(p, 480, 288);
    ASSERT_EQ(two.status, GMARK_CSS_OK);
    EXPECT_EQ(one.context, two.context);
    first = one.context;
    ASSERT_EQ(set_viewport(p, 480, 288), GMARK_CSS_OK);
    ASSERT_EQ(set_viewport(p, 400, 300), GMARK_CSS_OK);
    At three(p, 480, 288);
    EXPECT_EQ(three.context, first) << "the viewport of the document is another matter";
    At other(p, 200, 100);
    ASSERT_EQ(other.status, GMARK_CSS_OK);
    EXPECT_NE(other.context, first);
    EXPECT_EQ(px(other.style, "font-size"), 10);
    EXPECT_EQ(px(one.style, "font-size"), 24) << "a style outlives the context's place in the document";
  }
}

TEST(CssomViewport, OnlyARootIsAnswered) {
  Cs p(page());
  At inner(p, 480, 288, "#t");
  EXPECT_EQ(inner.status, GMARK_CSS_E_INVALID);
  EXPECT_EQ(inner.style, nullptr);
  At flat(p, 480, 0);
  EXPECT_EQ(flat.status, GMARK_CSS_E_INVALID);
  GMARK_CSS_Computed_Style * style = nullptr;
  const GMARK_CSS_Compute_Context * context = nullptr;
  EXPECT_EQ(gmark_cssom_document_root_style_at_viewport(p.d(), p.handle("html"), nullptr, &style, &context), GMARK_CSS_E_INVALID);
}

/* A callback of the call that reads the document would read, and leave in its cache, styles of the other viewport. */
TEST(CssomViewport, ACallbackCannotReadTheDocumentMeanwhile) {
  struct Reader {
    GMARK_CSS_Environment env = gmark_css_environment_default();
    const Cs * page = nullptr;
    GMARK_CSS_Status status = GMARK_CSS_OK;
    size_t calls = 0;
    static bool font(void * user, GMARK_CSS_System_Font, GMARK_CSS_System_Font_Description *) {
      Reader * self = static_cast<Reader *>(user);
      if (self->page) {
        GMARK_CSS_Computed_Style * style = nullptr;
        self->calls++;
        self->status = gmark_cssom_document_computed_style(self->page->d(), self->page->handle("#t"), nullptr, 0, &style);
        gmark_css_computed_free(style);
      }
      return false;
    }
  } reader;
  reader.env.user = &reader;
  reader.env.system_font = &Reader::font;
  Cs p(page("html { font: menu } #t { width: 50vw }"), [&](GMARK_CSSOM_Config & c) { c.environment = &reader.env; });
  EXPECT_EQ(p.value("html", "font-style"), "normal");
  reader.page = &p;
  {
    At at(p, 480, 288);
    ASSERT_EQ(at.status, GMARK_CSS_OK);
  }
  EXPECT_GT(reader.calls, 0u);
  EXPECT_EQ(reader.status, GMARK_CSS_E_REENTRANT);
  reader.page = nullptr;
  EXPECT_EQ(p.value("#t", "width"), "640px");
}
