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
 * The computed values CSS Positioned Layout 4, "Top Layer Styling" changes, read through `getComputedStyle()` and from the style a layout takes.
 */

#include <set>
#include <string>

#include <gtest/gtest.h>

#include "../cssom_transition_test_support.h"

using namespace cc;

namespace {

/* The elements the tests below say are in the top layer. */
std::set<const void *> g_top_layer;

std::function<void(GMARK_CSSOM_Config &)> with_top_layer() {
  return [](GMARK_CSSOM_Config & c) {
    static GMARK_CSS_Element_Interface table;
    table = *c.element_interface;
    table.top_layer = [](void *, GMARK_CSS_Element_Handle e) { return g_top_layer.count(static_cast<const void *>(e)) != 0; };
    c.element_interface = &table;
  };
}

std::string boxes(Tr & t, const char * selector, const char * pseudo = nullptr) {
  return t.width(selector, pseudo, "position") + " " + t.width(selector, pseudo, "display") + " " + t.width(selector, pseudo, "float");
}

/* Positioned Layout 4, "Top Layer Styling", of an element rendered in the top layer (one whose computed `overlay` is `auto`): "If its specified display property is display/contents,
   it computes to display/block. If its specified position property is not absolute or fixed, it computes to position: absolute." Both pinned browsers answer so through
   getComputedStyle(); what follows from `position` (no float, a blockified display) follows. */
TEST(CssomTopLayer, AnElementRenderedInTheTopLayerComputesItsPositionAndDisplay) {
  struct Row {
    const char * style;
    const char * outside; ///< position, display and float out of the top layer
    const char * inside;  ///< and in it
  };
  const Row rows[] = {
      {"", "static block none", "absolute block none"},
      {"position: static; float: left", "static block left", "absolute block none"},
      {"position: relative; display: inline", "relative inline none", "absolute block none"},
      {"position: sticky; display: inline-flex", "sticky inline-flex none", "absolute flex none"},
      {"position: fixed", "fixed block none", "fixed block none"},
      {"position: absolute; display: contents", "absolute contents none", "absolute block none"},
      {"display: contents", "static contents none", "absolute block none"},
      {"position: initial", "static block none", "absolute block none"},
      {"position: inherit", "relative block none", "absolute block none"},
      {"position: unset; float: right", "static block right", "absolute block none"},
      {"--p: static; position: var(--p)", "static block none", "absolute block none"},
      {"display: none", "static none none", "absolute none none"},
      {"overlay: none !important", "static block none", "absolute block none"},
  };
  for (const Row & row : rows) {
    SCOPED_TRACE(row.style);
    g_top_layer.clear();
    Tr t(page("div { display: block } #p { position: relative } #c { position: inherit; float: inherit } #t::before { content: 'x' }",
             std::string("<div id=p><div id=t style=\"") + row.style + "\"><div id=c></div></div></div>"),
        false, nullptr, true, with_top_layer());
    EXPECT_EQ(boxes(t, "#t"), row.outside);
    g_top_layer.insert(t.m.handle("#t"));
    gmark_cssom_document_tree_changed(t.m.d());
    EXPECT_EQ(boxes(t, "#t"), row.inside);
    EXPECT_EQ(t.width("#t", nullptr, "overlay"), "auto");
    /* a child inherits the computed value; a pseudo-element of the element is not in the top layer */
    EXPECT_EQ(t.width("#c", nullptr, "position"), std::string(row.inside).substr(0, std::string(row.inside).find(' ')));
    EXPECT_EQ(t.width("#t", "::before", "position"), "static");
    g_top_layer.clear();
    gmark_cssom_document_tree_changed(t.m.d());
    EXPECT_EQ(boxes(t, "#t"), row.outside);
  }
}

/* Positioned Layout 4: the same qualities are the `::backdrop`'s. For an element that is not rendered in the top layer, which has no `::backdrop` box, both pinned browsers answer
   getComputedStyle() with the same values, and so does this. A replaced element that `contents` makes `none` stays so; its position is still computed. */
TEST(CssomTopLayer, ABackdropComputesItsPositionAndDisplayToo) {
  g_top_layer.clear();
  Tr t(page("#t::backdrop { position: static; display: contents; float: left } #u::backdrop { position: relative; display: inline } #f::backdrop { position: fixed } "
            "#t::before { content: 'x'; overlay: auto !important }",
           "<div id=t></div><div id=u></div><div id=f></div><br id=r style=\"display: contents\">"),
      false, nullptr, true, with_top_layer());
  for (const bool in : {false, true}) {
    SCOPED_TRACE(in);
    if (in) {
      for (const char * id : {"#t", "#u", "#f", "#r"}) {
        g_top_layer.insert(t.m.handle(id));
      }
      gmark_cssom_document_tree_changed(t.m.d());
    }
    EXPECT_EQ(boxes(t, "#t", "::backdrop"), "absolute block none");
    EXPECT_EQ(boxes(t, "#u", "::backdrop"), "absolute block none");
    EXPECT_EQ(t.width("#f", "::backdrop", "position"), "fixed");
    EXPECT_EQ(t.width("#t", "::backdrop", "overlay"), "none");
    EXPECT_EQ(t.width("#t", "::before", "overlay"), "none") << "the user agent's rule is the element's, and no author sets overlay";
    EXPECT_EQ(t.width("#r", nullptr, "display"), "none");
    EXPECT_EQ(t.width("#r", nullptr, "position"), in ? "absolute" : "static");
  }
}

/* "Rendered in the top layer" is in the top layer and `overlay: auto`: an exit transition of `overlay` holds the element's position and display until it ends (Chromium 156.0.8078.47
   answers `absolute` for a closing dialog), for getComputedStyle() and for the style a layout takes. */
TEST(CssomTopLayer, AnExitTransitionOfOverlayKeepsTheTopLayerStyles) {
  g_top_layer.clear();
  Tr t(page("#t { float: left; transition: overlay 1s linear allow-discrete }"), true, nullptr, true, with_top_layer());
  g_top_layer.insert(t.m.handle("#t"));
  t.flush("#t");
  EXPECT_EQ(boxes(t, "#t"), "absolute block none");
  g_top_layer.clear();
  gmark_cssom_document_tree_changed(t.m.d());
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "overlay"), "auto");
  EXPECT_EQ(boxes(t, "#t"), "absolute block none");
  t.at(1001);
  EXPECT_EQ(boxes(t, "#t"), "static block left");
}

/* The initial `position` of an element rendered in the top layer computes to `absolute` too (gmark_css_computed_is_initial()); its display without position and float
   (gmark_css_computed_static_display()) is still the one the box would have had. */
TEST(CssomTopLayer, TheInitialPositionThereIsAbsolute) {
  g_top_layer.clear();
  Tr t(page("#i { display: inline } #a { position: absolute }", "<div id=i></div><div id=a></div>"), false, nullptr, true, with_top_layer());
  g_top_layer.insert(t.m.handle("#i"));
  g_top_layer.insert(t.m.handle("#a"));
  const GMARK_CSS_Property_Id position = gmark_css_registry_find_property(R(), "position", 8);
  const GMARK_CSS_Property_Id display = gmark_css_registry_find_property(R(), "display", 7);
  for (const char * id : {"#i", "#a"}) {
    SCOPED_TRACE(id);
    GMARK_CSS_Computed_Style * s = nullptr;
    ASSERT_EQ(gmark_cssom_document_computed_style(t.m.d(), t.m.handle(id), nullptr, 0, &s), GMARK_CSS_OK);
    EXPECT_TRUE(gmark_css_computed_is_initial(s, position));
    if (std::string(id) == "#i") {
      EXPECT_TRUE(gmark_css_computed_is_initial(s, display)) << "the initial display, blockified, is what `inline` computes to here";
      EXPECT_NE(gmark_css_computed_static_display(s), nullptr);
    }
    gmark_css_computed_free(s);
  }
}

} // namespace
