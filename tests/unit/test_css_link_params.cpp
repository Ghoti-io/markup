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

/// @file Link parameters (CSS Linked Parameters 1): what an element passes to a document it embeds.

#include <gtest/gtest.h>

#include <string>

#include <ghoti.io/markup/css/css_link_params.h>

#include "../css_compute_test_support.h"

using namespace cmp;
using reg::find;

namespace {

struct Link {
  Context ctx{R()};
  Style parent, style;
  GMARK_CSS_Link_Parameters list{};
  explicit Link(const std::string & decls, const std::string & of_parent = "color: rgb(1, 2, 3)") {
    Block p(R(), of_parent), b(R(), decls);
    EXPECT_TRUE(b.rejected.empty()) << (b.rejected.empty() ? "" : b.rejected[0]);
    parent.compute(ctx, &p);
    style.compute(ctx, &b, &parent);
    EXPECT_EQ(style.status, GMARK_CSS_OK);
    gmark_css_link_parameters_init(&list, nullptr);
  }
  Link(const Link &) = delete;
  Link & operator=(const Link &) = delete;
  ~Link() {
    gmark_css_link_parameters_clear(&list);
  }
  GMARK_CSS_Status element() {
    return gmark_css_link_parameters_add_element(&list, style.s);
  }
  GMARK_CSS_Status fragment(const std::string & text) {
    return gmark_css_link_parameters_add_fragment(&list, style.s, text.data(), text.size());
  }
  GMARK_CSS_Status property(const std::string & name) {
    return gmark_css_link_parameters_add_value(&list, style.s, gmark_css_computed_root(style.s, find(R(), name)));
  }
  std::string text() const {
    std::string out;
    for (size_t i = 0; i < list.count; i++) {
      EXPECT_EQ(list.items[i].name.data[list.items[i].name.length], '\0');
      EXPECT_EQ(list.items[i].value.data[list.items[i].value.length], '\0');
      out += (i ? "; " : "") + std::string(list.items[i].name.data, list.items[i].name.length) + "=" + std::string(list.items[i].value.data, list.items[i].value.length);
    }
    return out;
  }
};

/// What an element of `decls` passes by its `link-parameters: <value>`.
std::string passed(const std::string & value, const std::string & decls = "") {
  Link l(decls + "; link-parameters: " + value);
  EXPECT_EQ(l.element(), GMARK_CSS_OK) << value;
  return l.text();
}

std::string directive(const std::string & fragment, const std::string & decls = "color: rgb(1, 2, 3)") {
  Link l(decls);
  EXPECT_EQ(l.fragment(fragment), GMARK_CSS_OK) << fragment;
  return l.text();
}

} // namespace

TEST(CssLinkParams, AnUntypedValueIsPassedAsItIsWritten) {
  EXPECT_EQ(passed("none"), "");
  EXPECT_EQ(passed("param(--x: 2em)"), "--x=2em");
  EXPECT_EQ(passed("param(--x: currentcolor), param(--y: a, b)"), "--x=currentcolor; --y=a, b");
  EXPECT_EQ(passed("param(--x:)"), "--x=");
}

TEST(CssLinkParams, OfTwoWithOneNameTheLastIsUsed) {
  EXPECT_EQ(passed("param(--x: 1), param(--y: 2), param(--x: 3)"), "--y=2; --x=3");
}

TEST(CssLinkParams, WithNoValueItIsTheElementsOwn) {
  EXPECT_EQ(passed("param(--x), param(--none)", "--x: 4px"), "--x=4px") << "a custom property that is not there leaves the list";
  EXPECT_EQ(passed("param(color)", "color: rgb(1, 2, 3)"), "color=rgb(1, 2, 3)");
  EXPECT_EQ(passed("param(color)"), "color=rgb(1, 2, 3)") << "inherited";
}

TEST(CssLinkParams, ATypedValueIsComputedAgainstTheElement) {
  EXPECT_EQ(passed("param(--x <length>: 2em)", "font-size: 10px"), "--x=20px");
  EXPECT_EQ(passed("param(--x <color>: currentcolor)", "color: rgb(1, 2, 3)"), "--x=rgb(1, 2, 3)");
  EXPECT_EQ(passed("param(color: currentcolor)"), "color=rgb(1, 2, 3)");
  EXPECT_EQ(passed("param(--x type(<length> | <number>): 5)"), "--x=5");
  EXPECT_EQ(passed("param(--x type(*): 2em)"), "--x=2em");
}

TEST(CssLinkParams, AValueThatIsNotOfItsTypeLeavesTheList) {
  EXPECT_EQ(passed("param(--x: 1), param(--x <length>: red)"), "--x=1");
  EXPECT_EQ(passed("param(color: 4px)"), "");
}

TEST(CssLinkParams, TheDirectivesOfAFragment) {
  EXPECT_EQ(directive("#a:~:param(--x:green)&param(--y:2)"), "--x=green; --y=2");
  EXPECT_EQ(directive(":~:param(--x:%23a0b0c0)&text=word&param(--y:%261)"), "--x=#a0b0c0; --y=&1") << "each directive is decoded after it is split off";
  EXPECT_EQ(directive(":~:param(--x:%zz1)&param(--y:1)&&"), "--x=%zz1; --y=1");
  EXPECT_EQ(directive(":~:param(color:currentcolor)"), "color=rgb(1, 2, 3)");
  EXPECT_EQ(directive(":~:param(--x:1"), "--x=1") << "a function is closed at the end of the text";
  EXPECT_EQ(directive(":~:param(4)&param()&param(other:1)&param"), "");
  EXPECT_EQ(directive("param(--x:1)"), "") << "no directive";
  EXPECT_EQ(directive(""), "");
  EXPECT_EQ(directive(":~:"), "");
}

TEST(CssLinkParams, ASubstitutionInAFragmentIsRefused) {
  Link l("--y: 1");
  EXPECT_EQ(l.fragment(":~:param(--x:var(--y))"), GMARK_CSS_E_UNSUPPORTED);
}

TEST(CssLinkParams, TheModifiersOfAUrlComeAfterTheRest) {
  Link l("link-parameters: param(--x: 1), param(--y: 1), param(--z: 1); list-style-image: url('a.svg' param(--z: 3))");
  ASSERT_EQ(l.element(), GMARK_CSS_OK);
  ASSERT_EQ(l.fragment(":~:param(--y:2)&param(--z:2)"), GMARK_CSS_OK);
  ASSERT_EQ(l.property("list-style-image"), GMARK_CSS_OK);
  EXPECT_EQ(l.text(), "--x=1; --y=2; --z=3");
}

TEST(CssLinkParams, Arguments) {
  Link l("color: red");
  EXPECT_EQ(gmark_css_link_parameters_add_element(nullptr, l.style.s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_link_parameters_add_element(&l.list, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_link_parameters_add_value(&l.list, nullptr, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_link_parameters_add_value(&l.list, l.style.s, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_link_parameters_add_fragment(&l.list, nullptr, "", 0), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_link_parameters_add_fragment(&l.list, l.style.s, nullptr, 0), GMARK_CSS_OK);
  gmark_css_link_parameters_clear(nullptr);
  EXPECT_EQ(l.list.count, 0u);
}
