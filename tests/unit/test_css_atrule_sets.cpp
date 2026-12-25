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
 * The at-rule set (css_atrule_set.h): collection through conditions and layers, cascade order, and the finds.
 */

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_cascade_test_support.h"
#include "../css_counter_style_predefined_text.h"
#include "../css_test_support.h"

using cas::R;

namespace {

struct Conds {
  GMARK_CSS_Conditions * c = nullptr;
  explicit Conds(double width = 1280) {
    GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(nullptr);
    env.viewport.width = width;
    GMARK_CSS_Conditions_Options o = gmark_css_conditions_options_default();
    o.media = &env;
    EXPECT_EQ(gmark_css_conditions_new(R(), &o, &c), GMARK_CSS_OK);
  }
  Conds(const Conds &) = delete;
  Conds & operator=(const Conds &) = delete;
  ~Conds() {
    gmark_css_conditions_free(c);
  }
};

struct Sheets {
  std::vector<css_test::Parsed *> trees;
  GMARK_CSS_Atrule_Set * set = nullptr;
  GMARK_CSS_Status add_status = GMARK_CSS_OK;
  Sheets(std::initializer_list<const char *> css, const GMARK_CSS_Conditions * conds) {
    GMARK_CSS_Atrule_Set_Options o = gmark_css_atrule_set_options_default();
    o.conditions = conds;
    EXPECT_EQ(gmark_css_atrule_set_new(R(), &o, &set), GMARK_CSS_OK);
    for (const char * c : css) {
      auto * p = new css_test::Parsed();
      css_test::parse_into(*p, gmark_css_parse_stylesheet, c);
      trees.push_back(p);
      const GMARK_CSS_Status st = gmark_css_atrule_set_add_tree(set, p->tree);
      if (st != GMARK_CSS_OK) {
        add_status = st;
      }
    }
    if (add_status == GMARK_CSS_OK) {
      EXPECT_EQ(gmark_css_atrule_set_freeze(set), GMARK_CSS_OK);
    }
  }
  Sheets(const Sheets &) = delete;
  Sheets & operator=(const Sheets &) = delete;
  ~Sheets() {
    gmark_css_atrule_set_free(set);
    for (auto * p : trees) {
      delete p;
    }
  }
};

std::string S(const GMARK_CSS_String & s) {
  return s.data ? std::string(s.data, s.length) : std::string();
}

}  // namespace

TEST(CssAtruleSet, KeyframesLastInHighestLayerWins) {
  Conds cd;
  Sheets s({"@layer a, b; @layer b { @keyframes k { from { color: red } } } @layer a { @keyframes k { from { color: blue } } } @keyframes k { from { color: green } }"}, cd.c);
  const GMARK_CSS_Keyframes * k = gmark_css_atrule_set_keyframes(s.set, "k", 1);
  ASSERT_NE(k, nullptr);
  ASSERT_EQ(k->frame_count, 1u);
  EXPECT_EQ(S(k->frames[0].properties[0].text), "green");  // unlayered beats every layer
  EXPECT_EQ(gmark_css_atrule_set_keyframes(s.set, "other", 5), nullptr);
}

TEST(CssAtruleSet, LayerOrderBeatsDocumentOrder) {
  Conds cd;
  Sheets s({"@layer a, b; @layer b { @keyframes k { from { color: red } } } @layer a { @keyframes k { from { color: blue } } }"}, cd.c);
  const GMARK_CSS_Keyframes * k = gmark_css_atrule_set_keyframes(s.set, "k", 1);
  ASSERT_NE(k, nullptr);
  EXPECT_EQ(S(k->frames[0].properties[0].text), "red");  // b is declared after a, so it is the higher layer though it appears first
}

TEST(CssAtruleSet, ConditionsGateRules) {
  Conds narrow(400);
  Sheets s({"@media (min-width: 800px) { @keyframes k { from { color: red } } } @media (max-width: 800px) { @keyframes j { from { color: blue } } }"}, narrow.c);
  EXPECT_EQ(gmark_css_atrule_set_keyframes(s.set, "k", 1), nullptr);
  EXPECT_NE(gmark_css_atrule_set_keyframes(s.set, "j", 1), nullptr);
}

TEST(CssAtruleSet, FalseGroupDeclaresNoLayer) {
  Conds narrow(400);
  Sheets s({"@media (min-width: 800px) { @layer z { } } @layer a { @keyframes k { from { color: red } } }"}, narrow.c);
  EXPECT_EQ(gmark_css_layer_find(gmark_css_atrule_set_layers(s.set), GMARK_CSS_ORIGIN_AUTHOR, GMARK_CSS_LAYER_NONE, "z", 1), GMARK_CSS_LAYER_NONE);
  EXPECT_NE(gmark_css_layer_find(gmark_css_atrule_set_layers(s.set), GMARK_CSS_ORIGIN_AUTHOR, GMARK_CSS_LAYER_NONE, "a", 1), GMARK_CSS_LAYER_NONE);
}

TEST(CssAtruleSet, NoConditionsIsUnsupportedNeverAGuess) {
  Sheets s({"@media screen { @keyframes k { from { color: red } } }"}, nullptr);
  EXPECT_EQ(s.add_status, GMARK_CSS_E_UNSUPPORTED);
  // a group with nothing the set collects is no problem
  Sheets t({"@media screen { a { color: red } }"}, nullptr);
  EXPECT_EQ(t.add_status, GMARK_CSS_OK);
}

TEST(CssAtruleSet, FontFacesInCascadeOrder) {
  Conds cd;
  Sheets s({"@font-face { font-family: A; src: local(x); font-weight: 400 }", "@font-face { font-family: a; src: local(y); font-weight: 700 } @font-face { font-family: B; src: local(z) } "
            "@font-face { font-family: A }"}, cd.c);
  char key[16];
  const size_t kn = gmark_css_atrule_set_family_key("A", 1, key, sizeof key);
  const GMARK_CSS_Font_Face * faces[4];
  ASSERT_EQ(gmark_css_atrule_set_font_faces(s.set, key, kn, faces, 4), 2u);  // the face without src is not defined
  EXPECT_EQ(faces[0]->weight_min, 400);
  EXPECT_EQ(faces[1]->weight_min, 700);
  EXPECT_EQ(gmark_css_atrule_set_font_faces(s.set, "nope", 4, faces, 4), 0u);
}

TEST(CssAtruleSet, FeatureValuesMerge) {
  Conds cd;
  Sheets s({"@font-feature-values A { @styleset { nice: 1; keep: 5 } }", "@font-feature-values A, B { @styleset { nice: 2 } @swash { s: 3 } }"}, cd.c);
  const GMARK_CSS_Feature_Values * v = gmark_css_atrule_set_feature_values(s.set, "a", 1);
  ASSERT_NE(v, nullptr);
  ASSERT_EQ(v->value_count[GMARK_CSS_FEATURE_STYLESET], 2u);
  // sorted by name: keep, nice (the later nice replaced the earlier)
  EXPECT_EQ(S(v->values[GMARK_CSS_FEATURE_STYLESET][0].name), "keep");
  EXPECT_EQ(v->values[GMARK_CSS_FEATURE_STYLESET][1].values[0], 2u);
  EXPECT_EQ(v->value_count[GMARK_CSS_FEATURE_SWASH], 1u);
  const GMARK_CSS_Feature_Values * b = gmark_css_atrule_set_feature_values(s.set, "b", 1);
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(b->value_count[GMARK_CSS_FEATURE_STYLESET], 1u);
}

TEST(CssAtruleSet, PaletteAndProfile) {
  Conds cd;
  Sheets s({"@font-palette-values --p { font-family: A; base-palette: 1 } @font-palette-values --p { font-family: A; base-palette: 2 } @color-profile --c { src: url(a.icc) }"}, cd.c);
  const GMARK_CSS_Palette_Values * p = gmark_css_atrule_set_palette_values(s.set, "--p", 3, "a", 1);
  ASSERT_NE(p, nullptr);
  EXPECT_EQ(p->base_index, 2u);
  EXPECT_EQ(gmark_css_atrule_set_palette_values(s.set, "--p", 3, "b", 1), nullptr);
  EXPECT_NE(gmark_css_atrule_set_color_profile(s.set, "--c", 3), nullptr);
}

TEST(CssAtruleSet, CounterStyleChains) {
  Conds cd;
  Sheets s({"@counter-style a { system: extends b; suffix: \"1\" } @counter-style b { system: extends c } @counter-style c { system: alphabetic; symbols: x y } "
            "@counter-style p { system: extends q } @counter-style q { system: extends p } @counter-style r { system: extends p } "
            "@counter-style f1 { system: cyclic; symbols: a; fallback: f2 } @counter-style f2 { system: cyclic; symbols: a; fallback: f1 } "
            "@counter-style u { system: extends nowhere }"}, cd.c);
  const GMARK_CSS_Counter_Style * a = gmark_css_atrule_set_counter_style(s.set, "a", 1);
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(a->resolved_system, GMARK_CSS_COUNTER_ALPHABETIC);
  ASSERT_NE(a->base, nullptr);
  EXPECT_EQ(S(a->base->name), "c");
  EXPECT_FALSE(a->extends_cycle);
  const GMARK_CSS_Counter_Style * p = gmark_css_atrule_set_counter_style(s.set, "p", 1);
  EXPECT_TRUE(p->extends_cycle);
  EXPECT_EQ(p->resolved_system, GMARK_CSS_COUNTER_NUMERIC);
  const GMARK_CSS_Counter_Style * r = gmark_css_atrule_set_counter_style(s.set, "r", 1);
  EXPECT_FALSE(r->extends_cycle);  // it extends a style in a cycle, which extends decimal
  EXPECT_EQ(r->resolved_system, GMARK_CSS_COUNTER_NUMERIC);
  const GMARK_CSS_Counter_Style * f1 = gmark_css_atrule_set_counter_style(s.set, "f1", 2);
  EXPECT_TRUE(f1->fallback_cycle);
  /* "it is not necessarily an error to specify fallback loops": each names the other, and whoever follows them watches for the loop */
  const GMARK_CSS_Counter_Style * f2 = gmark_css_atrule_set_counter_style(s.set, "f2", 2);
  EXPECT_EQ(f1->fallback_style, f2);
  EXPECT_EQ(f2->fallback_style, f1);
  const GMARK_CSS_Counter_Style * u = gmark_css_atrule_set_counter_style(s.set, "u", 1);
  EXPECT_EQ(u->resolved_system, GMARK_CSS_COUNTER_NUMERIC);
  EXPECT_EQ(u->base, gmark_css_counter_style_predefined("decimal", 7));
}

TEST(CssAtruleSet, ViewTransitionAndPositionTry) {
  Conds cd;
  Sheets s({"@view-transition { navigation: auto } @view-transition { navigation: none } @position-try --a { top: 0 } @position-try --a { top: 1px }"}, cd.c);
  const GMARK_CSS_Atrule * vt = gmark_css_atrule_set_view_transition(s.set);
  ASSERT_NE(vt, nullptr);
  GMARK_CSS_Atrule_Descriptor d;
  ASSERT_TRUE(gmark_css_atrule_descriptor_find(vt, "navigation", 10, &d));
  EXPECT_EQ(S(d.text), "none");
  const GMARK_CSS_Atrule * t = gmark_css_atrule_set_position_try(s.set, "--a", 3);
  ASSERT_NE(t, nullptr);
  ASSERT_TRUE(gmark_css_atrule_descriptor_find(t, "top", 3, &d));
  EXPECT_EQ(S(d.text), "1px");
}

TEST(CssAtruleSet, PageCollectSpecificityOrder) {
  Conds cd;
  Sheets s({"@page { margin: 1px } @page :first { margin: 2px } @page :left { margin: 3px } @page named:first { margin: 4px } @page :first { margin: 5px }"}, cd.c);
  GMARK_CSS_Page_Context pc;
  pc.name.data = "named";
  pc.name.length = 5;
  pc.first = true;
  pc.blank = false;
  pc.side = GMARK_CSS_PAGE_SIDE_RIGHT;
  GMARK_CSS_Page_Match m[8];
  const size_t n = gmark_css_atrule_set_page_collect(s.set, &pc, m, 8);
  ASSERT_EQ(n, 4u);  // not :left
  GMARK_CSS_Atrule_Descriptor d;
  std::vector<std::string> margins;
  for (size_t i = 0; i < n; i++) {
    ASSERT_TRUE(gmark_css_atrule_descriptor_find(m[i].rule, "margin", 6, &d));
    margins.push_back(S(d.text));
  }
  // least specific first: (0,0,0) 1px, (0,1,0) 2px then 5px by order, (1,1,0) 4px last
  EXPECT_EQ((std::vector<std::string>{"1px", "2px", "5px", "4px"}), margins);
  pc.name.data = nullptr;
  pc.name.length = 0;
  pc.first = false;
  pc.side = GMARK_CSS_PAGE_SIDE_LEFT;
  EXPECT_EQ(gmark_css_atrule_set_page_collect(s.set, &pc, m, 8), 2u);
}

TEST(CssAtruleSet, EntriesAndLimits) {
  Conds cd;
  Sheets s({"@keyframes a { from { color: red } } @layer l { @keyframes b { from { color: red } } }"}, cd.c);
  ASSERT_EQ(gmark_css_atrule_set_count(s.set), 2u);
  GMARK_CSS_Atrule_Entry e0, e1;
  ASSERT_TRUE(gmark_css_atrule_set_entry(s.set, 0, &e0));
  ASSERT_TRUE(gmark_css_atrule_set_entry(s.set, 1, &e1));
  EXPECT_LT(e0.layer_rank, e1.layer_rank);  // the layered rule first, the unlayered last
  EXPECT_FALSE(gmark_css_atrule_set_entry(s.set, 2, &e0));
  // adds after freeze are refused
  css_test::Parsed p;
  css_test::parse_into(p, gmark_css_parse_stylesheet, "@keyframes z { from { color: red } }");
  EXPECT_EQ(gmark_css_atrule_set_add_tree(s.set, p.tree), GMARK_CSS_E_INVALID);
  // the rule limit
  GMARK_CSS_Atrule_Set_Options o = gmark_css_atrule_set_options_default();
  o.conditions = cd.c;
  o.max_rules = 1;
  GMARK_CSS_Atrule_Set * set = nullptr;
  ASSERT_EQ(gmark_css_atrule_set_new(R(), &o, &set), GMARK_CSS_OK);
  css_test::Parsed q;
  css_test::parse_into(q, gmark_css_parse_stylesheet, "@keyframes a { from { color: red } } @keyframes b { from { color: red } }");
  EXPECT_EQ(gmark_css_atrule_set_add_tree(set, q.tree), GMARK_CSS_E_LIMIT_DESCRIPTORS);
  gmark_css_atrule_set_free(set);
}

// Deep nesting does not recurse: the depth limit is a status, and a deep legal nest works.
TEST(CssAtruleSet, DeepNesting) {
  Conds cd;
  std::string css;
  const int depth = 200;
  for (int i = 0; i < depth; i++) {
    css += "@media all { ";
  }
  css += "@keyframes k { from { color: red } }";
  for (int i = 0; i < depth; i++) {
    css += " }";
  }
  Sheets s({css.c_str()}, cd.c);
  ASSERT_EQ(s.add_status, GMARK_CSS_OK);
  EXPECT_NE(gmark_css_atrule_set_keyframes(s.set, "k", 1), nullptr);
}

// A layer name may hold an escaped dot, and a CSS-wide keyword is no layer: neither is an error of the set.
TEST(CssAtruleSet, LayerNamesWithEscapesAndKeywords) {
  Conds cd;
  Sheets s({"@layer \\.b { @layer a.b { @keyframes k { from { color: red } } } } @layer initial { @keyframes j { from { color: red } } } @layer a, revert;"}, cd.c);
  EXPECT_EQ(s.add_status, GMARK_CSS_OK);
  EXPECT_NE(gmark_css_atrule_set_keyframes(s.set, "k", 1), nullptr);
}

namespace {

/// An allocator that overwrites a block with 0xA5 as it frees it, so a read of freed memory reads garbage in an ordinary build rather than whatever happened to be left
/// there. Each block carries its size in a 16-byte header.
struct PoisoningAllocator {
  GMARK_Allocator allocator{};
  static constexpr size_t kHeader = 16;
  static void * grab(size_t size) {
    unsigned char * p = static_cast<unsigned char *>(std::malloc(kHeader + size));
    if (!p) {
      return nullptr;
    }
    std::memcpy(p, &size, sizeof size);
    return p + kHeader;
  }
  static void poison_and_free(void * memory) {
    if (!memory) {
      return;
    }
    unsigned char * p = static_cast<unsigned char *>(memory) - kHeader;
    size_t size;
    std::memcpy(&size, p, sizeof size);
    std::memset(p, 0xA5, kHeader + size);
    std::free(p);
  }
  PoisoningAllocator() {
    allocator.ctx = this;
    allocator.malloc_fn = [](void *, size_t size) -> void * { return grab(size ? size : 1); };
    allocator.calloc_fn = [](void *, size_t count, size_t size) -> void * {
      if (size && count > (SIZE_MAX - kHeader) / size) {
        return nullptr;
      }
      const size_t n = count && size ? count * size : 1;
      void * p = grab(n);
      if (p) {
        std::memset(p, 0, n);
      }
      return p;
    };
    allocator.realloc_fn = [](void *, void * old, size_t size) -> void * {
      void * p = grab(size ? size : 1);
      if (p && old) {
        size_t was;
        std::memcpy(&was, static_cast<unsigned char *>(old) - kHeader, sizeof was);
        std::memcpy(p, old, was < size ? was : size);
        poison_and_free(old);
      }
      return p;
    };
    allocator.free_fn = [](void *, void * memory) { poison_and_free(memory); };
  }
};

}  // namespace

// The set only reads the trees it is given: what it collects is its own, so a tree may be freed as soon as it is added. A test harness kept its tree for the life of the
// process on the opposite belief. Asked with an allocator that poisons what it frees, so that a set still pointing into the tree reads 0xA5 rather than the old bytes.
TEST(CssAtruleSet, ASetDoesNotBorrowFromItsTrees) {
  PoisoningAllocator poison;
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = &poison.allocator;
  const char css[] = "@keyframes spin { from { color: red; width: 0 } to { color: blue; width: 100px } } @layer a { @keyframes \"quoted\" { 50% { opacity: .5 } } }";
  GMARK_CSS_Tree * tree = nullptr;
  ASSERT_EQ(gmark_css_parse_stylesheet(css, sizeof css - 1, &po, &tree, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Atrule_Set_Options o = gmark_css_atrule_set_options_default();
  GMARK_CSS_Atrule_Set * set = nullptr;
  ASSERT_EQ(gmark_css_atrule_set_new(R(), &o, &set), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_atrule_set_add_tree(set, tree), GMARK_CSS_OK);
  gmark_css_tree_free(tree);
  ASSERT_EQ(gmark_css_atrule_set_freeze(set), GMARK_CSS_OK);

  const GMARK_CSS_Keyframes * k = gmark_css_atrule_set_keyframes(set, "spin", 4);
  ASSERT_NE(k, nullptr);
  EXPECT_EQ(S(k->name), "spin");
  ASSERT_EQ(k->frame_count, 2u);
  ASSERT_EQ(k->frames[0].property_count, 2u);
  EXPECT_EQ(S(k->frames[0].properties[0].name), "color");
  EXPECT_EQ(S(k->frames[0].properties[0].text), "red");
  EXPECT_EQ(S(k->frames[1].properties[1].name), "width");
  EXPECT_EQ(S(k->frames[1].properties[1].text), "100px");
  size_t length = 0;
  const char * at = gmark_css_atrule_name(k->rule, &length);
  EXPECT_EQ(std::string(at, length), "keyframes");

  const GMARK_CSS_Keyframes * q = gmark_css_atrule_set_keyframes(set, "quoted", 6);
  ASSERT_NE(q, nullptr);
  EXPECT_TRUE(q->name_is_string);
  ASSERT_EQ(q->frame_count, 1u);
  EXPECT_EQ(q->frames[0].offset, 0.5);
  EXPECT_EQ(S(q->frames[0].properties[0].text), "0.5");
  gmark_css_atrule_set_free(set);
}

/* ---- tree scopes ---------------------------------------------------------------------------------------------------------------------------------------- */

// CSS Shadow Module 1, "Tree-Scoped Names and References": for a global name, "first search only the tree-scoped names associated with the same root as the tree-scoped reference. If no relevant
// tree-scoped name is found, and the root is a shadow root, then repeat this search in the root's host's node tree (recursively)". A set for each tree scope, linked to the one above it.
TEST(CssAtruleSetScoped, AnAnimationNameIsLookedUpInTheSetOfItsTreeAndThenThoseAbove) {
  Conds cd;
  const char * doc_css = "@keyframes k { from { color: red } } @keyframes only-doc { from { color: red } }";
  const char * mid_css = "@keyframes k { from { color: blue } } @keyframes only-mid { from { color: blue } }";
  const char * low_css = "@keyframes only-low { from { color: green } }";
  auto make = [&](const char * css, uint32_t context, std::vector<css_test::Parsed *> & keep) {
    GMARK_CSS_Atrule_Set_Options o = gmark_css_atrule_set_options_default();
    o.conditions = cd.c;
    o.context = context;
    GMARK_CSS_Atrule_Set * set = nullptr;
    EXPECT_EQ(gmark_css_atrule_set_new(R(), &o, &set), GMARK_CSS_OK);
    auto * p = new css_test::Parsed();
    css_test::parse_into(*p, gmark_css_parse_stylesheet, css);
    keep.push_back(p);
    EXPECT_EQ(gmark_css_atrule_set_add_tree(set, p->tree), GMARK_CSS_OK);
    EXPECT_EQ(gmark_css_atrule_set_freeze(set), GMARK_CSS_OK);
    return set;
  };
  std::vector<css_test::Parsed *> keep;
  GMARK_CSS_Atrule_Set * doc = make(doc_css, 0, keep);
  GMARK_CSS_Atrule_Set * mid = make(mid_css, 3, keep);
  GMARK_CSS_Atrule_Set * low = make(low_css, 7, keep);
  EXPECT_EQ(gmark_css_atrule_set_context(low), 7u);
  EXPECT_EQ(gmark_css_atrule_set_context(nullptr), 0u);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(mid, doc), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(low, mid), GMARK_CSS_OK);
  uint32_t context = 99;
  EXPECT_NE(gmark_css_atrule_set_keyframes_in(low, "only-low", 8, &context), nullptr);
  EXPECT_EQ(context, 7u) << "its own";
  EXPECT_NE(gmark_css_atrule_set_keyframes_in(low, "only-mid", 8, &context), nullptr);
  EXPECT_EQ(context, 3u) << "the tree above";
  EXPECT_NE(gmark_css_atrule_set_keyframes_in(low, "only-doc", 8, &context), nullptr);
  EXPECT_EQ(context, 0u) << "and the one above that";
  const GMARK_CSS_Keyframes * k = gmark_css_atrule_set_keyframes_in(low, "k", 1, &context);
  ASSERT_NE(k, nullptr);
  EXPECT_EQ(context, 3u) << "the nearest tree that has the name";
  EXPECT_EQ(k, gmark_css_atrule_set_keyframes(mid, "k", 1));
  EXPECT_EQ(gmark_css_atrule_set_keyframes(doc, "only-low", 8), nullptr) << "not downwards";
  EXPECT_EQ(gmark_css_atrule_set_keyframes(mid, "only-low", 8), nullptr);
  EXPECT_EQ(gmark_css_atrule_set_keyframes(low, "nothing", 7), nullptr);
  EXPECT_NE(gmark_css_atrule_set_keyframes(low, "k", 1), nullptr);
  EXPECT_NE(gmark_css_atrule_set_keyframes(low, "k", 1), gmark_css_atrule_set_keyframes(doc, "k", 1));
  /* a tree is not nested in itself or in what is nested in it */
  EXPECT_EQ(gmark_css_atrule_set_set_parent(doc, doc), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_atrule_set_set_parent(doc, low), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_atrule_set_set_parent(nullptr, doc), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_atrule_set_set_parent(low, nullptr), GMARK_CSS_OK) << "no parent ends the search";
  EXPECT_EQ(gmark_css_atrule_set_keyframes(low, "only-mid", 8), nullptr);
  gmark_css_atrule_set_free(low);
  gmark_css_atrule_set_free(mid);
  gmark_css_atrule_set_free(doc);
  for (auto * p : keep) {
    delete p;
  }
}

// The other global names of CSS Shadow Module 1's list ("@font-face, @font-feature-values, @counter-style, @color-profile, @font-palette-values") are looked up the same way as `@keyframes`:
// the tree scope's own names first, then those of the scopes above it; a name the nearer tree has hides the one above whatever it holds.
namespace {

struct Scopes {
  Conds cd;
  std::vector<css_test::Parsed *> keep;
  std::vector<GMARK_CSS_Atrule_Set *> sets;
  GMARK_CSS_Atrule_Set * make(const char * css, uint32_t context, bool freeze = true) {
    GMARK_CSS_Atrule_Set_Options o = gmark_css_atrule_set_options_default();
    o.conditions = cd.c;
    o.context = context;
    GMARK_CSS_Atrule_Set * set = nullptr;
    EXPECT_EQ(gmark_css_atrule_set_new(R(), &o, &set), GMARK_CSS_OK);
    auto * p = new css_test::Parsed();
    css_test::parse_into(*p, gmark_css_parse_stylesheet, css);
    keep.push_back(p);
    EXPECT_EQ(gmark_css_atrule_set_add_tree(set, p->tree), GMARK_CSS_OK);
    if (freeze) {
      EXPECT_EQ(gmark_css_atrule_set_freeze(set), GMARK_CSS_OK);
    }
    sets.push_back(set);
    return set;
  }
  ~Scopes() {
    for (auto * s : sets) {
      gmark_css_atrule_set_free(s);
    }
    for (auto * p : keep) {
      delete p;
    }
  }
};

}  // namespace

TEST(CssAtruleSetScoped, AFontFamilyIsLookedUpInTheNearestTreeThatDefinesItAndTheFacesAreNotMerged) {
  Scopes sc;
  GMARK_CSS_Atrule_Set * doc = sc.make("@font-face { font-family: foo; src: local(doc); font-weight: 400 } @font-face { font-family: only-doc; src: local(d) }", 0);
  GMARK_CSS_Atrule_Set * mid = sc.make("@font-face { font-family: foo; src: local(mid); font-weight: 700 } @font-face { font-family: only-mid; src: local(m) }", 3);
  GMARK_CSS_Atrule_Set * low = sc.make("@font-face { font-family: only-low; src: local(l) }", 7);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(mid, doc), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(low, mid), GMARK_CSS_OK);
  char key[32];
  const GMARK_CSS_Font_Face * faces[4];
  uint32_t context = 99;
  size_t kn = gmark_css_atrule_set_family_key("foo", 3, key, sizeof key);
  ASSERT_EQ(gmark_css_atrule_set_font_faces_in(low, key, kn, faces, 4, &context), 1u);
  EXPECT_EQ(faces[0]->weight_min, 700) << "the nearest tree that has the family: the middle one's face, not the document's";
  EXPECT_EQ(context, 3u);
  ASSERT_EQ(gmark_css_atrule_set_font_faces_in(doc, key, kn, faces, 4, &context), 1u);
  EXPECT_EQ(faces[0]->weight_min, 400);
  EXPECT_EQ(context, 0u);
  kn = gmark_css_atrule_set_family_key("only-doc", 8, key, sizeof key);
  ASSERT_EQ(gmark_css_atrule_set_font_faces_in(low, key, kn, faces, 4, &context), 1u);
  EXPECT_EQ(context, 0u) << "two trees up";
  EXPECT_EQ(gmark_css_atrule_set_font_faces(low, key, kn, nullptr, 0), 1u) << "the plain find searches the same way, and a NULL buffer only counts";
  kn = gmark_css_atrule_set_family_key("only-low", 8, key, sizeof key);
  EXPECT_EQ(gmark_css_atrule_set_font_faces(doc, key, kn, faces, 4), 0u) << "not downwards";
  context = 99;
  EXPECT_EQ(gmark_css_atrule_set_font_faces_in(low, "nope", 4, faces, 4, &context), 0u);
  EXPECT_EQ(context, 99u) << "the context is written when something is found";
}

TEST(CssAtruleSetScoped, FeatureValuesPalettesAndProfilesAreLookedUpInTheNearestTree) {
  Scopes sc;
  GMARK_CSS_Atrule_Set * doc = sc.make("@font-feature-values A { @styleset { nice: 1; doc: 9 } } @font-palette-values --p { font-family: A; base-palette: 1 } "
                                       "@color-profile --c { src: url(a.icc) } @color-profile --d { src: url(d.icc) } @font-feature-values Z { @swash { z: 1 } }", 0);
  GMARK_CSS_Atrule_Set * mid = sc.make("@font-feature-values A { @styleset { nice: 2 } } @font-palette-values --p { font-family: A; base-palette: 2 } @color-profile --c { src: url(b.icc) }", 3);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(mid, doc), GMARK_CSS_OK);
  uint32_t context = 99;
  const GMARK_CSS_Feature_Values * v = gmark_css_atrule_set_feature_values_in(mid, "a", 1, &context);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(context, 3u);
  ASSERT_EQ(v->value_count[GMARK_CSS_FEATURE_STYLESET], 1u) << "the document's `doc` is not merged into the nearer tree's values";
  EXPECT_EQ(v->values[GMARK_CSS_FEATURE_STYLESET][0].values[0], 2u);
  v = gmark_css_atrule_set_feature_values_in(mid, "z", 1, &context);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(context, 0u);
  const GMARK_CSS_Palette_Values * p = gmark_css_atrule_set_palette_values_in(mid, "--p", 3, "a", 1, &context);
  ASSERT_NE(p, nullptr);
  EXPECT_EQ(p->base_index, 2u);
  EXPECT_EQ(context, 3u);
  EXPECT_EQ(gmark_css_atrule_set_palette_values(doc, "--p", 3, "a", 1)->base_index, 1u);
  EXPECT_EQ(gmark_css_atrule_set_palette_values_in(mid, "--p", 3, "b", 1, &context), nullptr) << "the family is part of the key";
  const GMARK_CSS_Color_Profile * c = gmark_css_atrule_set_color_profile_in(mid, "--c", 3, &context);
  ASSERT_NE(c, nullptr);
  EXPECT_EQ(context, 3u);
  EXPECT_NE(c, gmark_css_atrule_set_color_profile(doc, "--c", 3));
  ASSERT_NE(gmark_css_atrule_set_color_profile_in(mid, "--d", 3, &context), nullptr);
  EXPECT_EQ(context, 0u);
  EXPECT_EQ(gmark_css_atrule_set_color_profile(doc, "--nope", 6), nullptr);
}

TEST(CssAtruleSetScoped, ACounterStyleAndTheNamesItExtendsAreLookedUpInTheTreeAndThoseAbove) {
  Scopes sc;
  GMARK_CSS_Atrule_Set * doc = sc.make("@counter-style base { system: alphabetic; symbols: x y } @counter-style hop { system: extends base } @counter-style loop-a { system: extends loop-b } "
                                       "@counter-style loop-b { system: extends loop-a } @counter-style plain { system: cyclic; symbols: o; fallback: base }", 0);
  /* a shadow tree's `extends` and `fallback` name styles it does not define: those of the document, as a reference is searched up the trees */
  GMARK_CSS_Atrule_Set * mid = sc.make("@counter-style up { system: extends hop; suffix: \"!\" } @counter-style fb { system: cyclic; symbols: a; fallback: plain } "
                                       "@counter-style local { system: extends mine } @counter-style mine { system: numeric; symbols: 0 1 } @counter-style base { system: fixed; symbols: q }"
                                       " @counter-style shadows { system: extends base } @counter-style nowhere { system: extends not-defined-anywhere }", 3);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(mid, doc), GMARK_CSS_OK);
  uint32_t context = 99;
  const GMARK_CSS_Counter_Style * up = gmark_css_atrule_set_counter_style_in(mid, "up", 2, &context);
  ASSERT_NE(up, nullptr);
  EXPECT_EQ(context, 3u);
  EXPECT_EQ(up->resolved_system, GMARK_CSS_COUNTER_ALPHABETIC) << "extends hop, a style of the document, which extends the document's base";
  ASSERT_NE(up->base, nullptr);
  EXPECT_EQ(S(up->base->name), "base");
  EXPECT_EQ(up->base, gmark_css_atrule_set_counter_style(doc, "base", 4)) << "the document's base: `hop` was resolved in the document's tree";
  const GMARK_CSS_Counter_Style * fb = gmark_css_atrule_set_counter_style(mid, "fb", 2);
  ASSERT_NE(fb, nullptr);
  EXPECT_EQ(fb->fallback_style, gmark_css_atrule_set_counter_style(doc, "plain", 5));
  const GMARK_CSS_Counter_Style * local = gmark_css_atrule_set_counter_style(mid, "local", 5);
  ASSERT_NE(local, nullptr);
  EXPECT_EQ(local->resolved_system, GMARK_CSS_COUNTER_NUMERIC);
  const GMARK_CSS_Counter_Style * decimal = gmark_css_counter_style_predefined("decimal", 7);
  EXPECT_EQ(gmark_css_atrule_set_counter_style(mid, "mine", 4), nullptr) << "`0 1` are numbers, not symbols: the rule defines nothing";
  EXPECT_EQ(local->base, decimal);
  const GMARK_CSS_Counter_Style * shadows = gmark_css_atrule_set_counter_style(mid, "shadows", 7);
  ASSERT_NE(shadows, nullptr);
  EXPECT_EQ(shadows->resolved_system, GMARK_CSS_COUNTER_FIXED) << "a name the nearer tree defines hides the document's";
  EXPECT_EQ(shadows->base, gmark_css_atrule_set_counter_style(mid, "base", 4));
  const GMARK_CSS_Counter_Style * nowhere = gmark_css_atrule_set_counter_style(mid, "nowhere", 7);
  ASSERT_NE(nowhere, nullptr);
  EXPECT_EQ(nowhere->resolved_system, GMARK_CSS_COUNTER_NUMERIC);
  EXPECT_EQ(nowhere->base, decimal);
  EXPECT_EQ(gmark_css_atrule_set_counter_style_in(mid, "loop-a", 6, &context), gmark_css_atrule_set_counter_style(doc, "loop-a", 6));
  EXPECT_EQ(context, 0u);
  EXPECT_TRUE(gmark_css_atrule_set_counter_style(doc, "loop-a", 6)->extends_cycle);
  /* the parent given after the freeze resolves what the set names above it; giving none again takes it back */
  ASSERT_EQ(gmark_css_atrule_set_set_parent(mid, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_atrule_set_counter_style(mid, "up", 2)->resolved_system, GMARK_CSS_COUNTER_NUMERIC) << "no parent: `hop` is not defined";
  EXPECT_EQ(gmark_css_atrule_set_counter_style(mid, "up", 2)->base, decimal);
  EXPECT_EQ(gmark_css_atrule_set_counter_style(mid, "fb", 2)->fallback_style, decimal);
  EXPECT_EQ(gmark_css_atrule_set_counter_style(mid, "shadows", 7)->resolved_system, GMARK_CSS_COUNTER_FIXED);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(mid, doc), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_atrule_set_counter_style(mid, "up", 2)->resolved_system, GMARK_CSS_COUNTER_ALPHABETIC);
  /* a set that is not frozen has no names and the search goes on to its parent */
  GMARK_CSS_Atrule_Set * raw = sc.make("@counter-style hidden { system: cyclic; symbols: z }", 9, false);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(raw, mid), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_atrule_set_counter_style(raw, "hidden", 6), nullptr);
  EXPECT_EQ(gmark_css_atrule_set_counter_style(raw, "up", 2), gmark_css_atrule_set_counter_style(mid, "up", 2));
}

// ---- the predefined counter styles ------------------------------------------------------------------------------------------------------------

namespace {

const GMARK_CSS_Counter_Style * UA(const char * name) {
  return gmark_css_counter_style_predefined(name, std::strlen(name));
}

const GMARK_CSS_Counter_Style * Found(const GMARK_CSS_Atrule_Set * set, const char * name) {
  return gmark_css_atrule_set_counter_style(set, name, std::strlen(name));
}

std::string Sym(const GMARK_CSS_Counter_Symbol & s) {
  return S(s.text) + (s.string ? "|s" : "|i");
}

std::string Ranges(const GMARK_CSS_Counter_Style * c) {
  std::string out = c->range_auto ? "auto" : "";
  for (size_t i = 0; i < c->range_count; i++) {
    out += (c->ranges[i].lower_infinite ? std::string("inf") : std::to_string(c->ranges[i].lower)) + ".." + (c->ranges[i].upper_infinite ? std::string("inf") : std::to_string(c->ranges[i].upper)) + ";";
  }
  return out;
}

/// Every member a layout reads or a rule writes, but for `speak-as` and the algorithm, which the draft says in words. `rename` takes the "x-" off the names a rule of the draft could not keep.
std::string Describe(const GMARK_CSS_Counter_Style * c) {
  std::string out = "system " + std::to_string(c->system) + " resolved " + std::to_string(c->resolved_system) + " first " + std::to_string(c->fixed_first) + " extends " + S(c->extends_name);
  out += " negative " + std::to_string(c->has_negative) + Sym(c->negative_prefix) + "," + S(c->negative_suffix.text);
  out += " prefix " + std::to_string(c->has_prefix) + S(c->prefix.text) + " suffix " + std::to_string(c->has_suffix) + Sym(c->suffix);
  out += " range " + std::to_string(c->has_range) + Ranges(c) + " pad " + std::to_string(c->has_pad) + std::to_string(c->pad_length) + S(c->pad_symbol.text);
  out += " fallback " + std::to_string(c->has_fallback) + S(c->fallback) + " -> " + (c->fallback_style ? S(c->fallback_style->name) : std::string("NULL"));
  out += " base " + (c->base ? S(c->base->name) : std::string("-")) + " symbols";
  for (size_t i = 0; i < c->symbol_count; i++) {
    out += " " + Sym(c->symbols[i]);
  }
  out += " additive";
  for (size_t i = 0; i < c->additive_count; i++) {
    out += " " + std::to_string(c->additive[i].weight) + Sym(c->additive[i].symbol);
  }
  return out;
}

bool NonOverridable(const std::string & name) {
  return name == "decimal" || name == "disc" || name == "circle" || name == "square" || name == "disclosure-open" || name == "disclosure-closed";
}

bool Has(const char * const * list, size_t n, const std::string & name) {
  for (size_t i = 0; i < n; i++) {
    if (name == list[i]) {
      return true;
    }
  }
  return false;
}

/// The Japanese and Korean longhand styles: the draft writes rules for the limited range, and the predefined styles are the algorithm of the extended one (test_css_counter_text.cpp
/// holds the two to each other, value by value).
const char * const kLonghandWithRules[] = {"japanese", "japanese-formal", "korean-hangul", "korean-hanja", "korean-hanja-formal"};

const char * const kLonghandRange = "-9999999999999999..9999999999999999;";

}  // namespace

// The generated data against the library's own reading of the draft's rules: the generator has a reader of its own, and this is the other one.
TEST(CssCounterStylePredefined, TheDataIsWhatTheLibraryReadsInTheRulesOfTheDraft) {
  std::string css = kCounterStyleDraftRules;
  for (const char * name : {"decimal", "disc", "circle", "square"}) {
    const std::string head = std::string("@counter-style ") + name + " {";
    const size_t at = css.find(head);
    ASSERT_NE(at, std::string::npos) << name;
    css.replace(at, head.size(), std::string("@counter-style x-") + name + " {");
  }
  Conds cd;
  Sheets s({css.c_str()}, cd.c);
  ASSERT_EQ(s.add_status, GMARK_CSS_OK);
  size_t compared = 0;
  for (const char * name : kCounterStyleNames) {
    if (Has(kCounterStyleProseNames, std::size(kCounterStyleProseNames), name) || std::strncmp(name, "disclosure-", 11) == 0 || Has(kLonghandWithRules, std::size(kLonghandWithRules), name)) {
      continue;
    }
    const bool renamed = NonOverridable(name);
    const GMARK_CSS_Counter_Style * mine = Found(s.set, (renamed ? std::string("x-") + name : std::string(name)).c_str());
    const GMARK_CSS_Counter_Style * ua = UA(name);
    ASSERT_NE(mine, nullptr) << name;
    ASSERT_NE(ua, nullptr) << name;
    ASSERT_NE(mine->rule, nullptr) << name << ": the rule's reading, not the data again";
    std::string want = Describe(mine);
    if (renamed && mine->fallback_style == mine) {
      want.replace(want.find("-> x-"), 5, "-> ");
    }
    EXPECT_EQ(Describe(ua), want) << name;
    EXPECT_EQ(S(ua->name), name);
    compared++;
  }
  EXPECT_GE(compared, 41u);
}

TEST(CssCounterStylePredefined, EveryNameIsFoundAndResolved) {
  Conds cd;
  Sheets s({""}, cd.c);
  const GMARK_CSS_Counter_Style * decimal = UA("decimal");
  ASSERT_NE(decimal, nullptr);
  EXPECT_EQ(decimal->fallback_style, decimal);
  size_t count = 0;
  for (const char * name : kCounterStyleNames) {
    std::string upper = name;
    for (char & c : upper) {
      c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    const GMARK_CSS_Counter_Style * ua = UA(name);
    ASSERT_NE(ua, nullptr) << name;
    EXPECT_EQ(UA(upper.c_str()), ua) << name;
    EXPECT_EQ(Found(s.set, name), ua) << name;
    EXPECT_EQ(Found(s.set, upper.c_str()), ua) << name;
    EXPECT_TRUE(ua->valid);
    EXPECT_EQ(ua->rule, nullptr);
    EXPECT_NE(ua->fallback_style, nullptr) << name;
    EXPECT_EQ(ua->system == GMARK_CSS_COUNTER_EXTENDS, ua->base != nullptr) << name;
    EXPECT_NE(ua->resolved_system, GMARK_CSS_COUNTER_EXTENDS) << name;
    count++;
  }
  EXPECT_EQ(count, 61u);
  EXPECT_EQ(UA("lower-klingon"), nullptr);
  EXPECT_EQ(UA("lower-roma"), nullptr);
  EXPECT_EQ(UA("lower-romans"), nullptr);
  EXPECT_EQ(UA(""), nullptr);
  EXPECT_EQ(gmark_css_counter_style_predefined(nullptr, 0), nullptr);
  EXPECT_EQ(Found(s.set, "lower-klingon"), nullptr);
  EXPECT_EQ(Found(s.set, "Foo"), nullptr);
  gmark_css_counter_style_free(const_cast<GMARK_CSS_Counter_Style *>(decimal));  // constant data: ignored
  EXPECT_EQ(S(decimal->name), "decimal");
}

// Ready-made Counter Styles, which the draft requires beside its own: the same two readers, over the pinned document's rules.
TEST(CssCounterStylePredefined, TheReadyMadeStylesAreWhatTheLibraryReadsInTheirRules) {
  Conds cd;
  Sheets s({kCounterStyleReadyRules}, cd.c);
  ASSERT_EQ(s.add_status, GMARK_CSS_OK);
  Sheets empty({""}, cd.c);
  size_t compared = 0;
  for (const char * name : kCounterStyleReadyNames) {
    const GMARK_CSS_Counter_Style * mine = Found(s.set, name);
    const GMARK_CSS_Counter_Style * ua = UA(name);
    ASSERT_NE(mine, nullptr) << name;
    ASSERT_NE(ua, nullptr) << name;
    ASSERT_NE(mine->rule, nullptr) << name << ": the rule's reading, not the data again";
    EXPECT_EQ(Describe(ua), Describe(mine)) << name;
    EXPECT_EQ(S(ua->name), name);
    EXPECT_EQ(Found(empty.set, name), ua) << name;
    EXPECT_TRUE(ua->valid);
    EXPECT_NE(ua->fallback_style, nullptr) << name;
    // The draft lowercases only the names it defines itself: these are case-sensitive.
    std::string upper = name;
    upper[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(upper[0])));
    EXPECT_EQ(UA(upper.c_str()), nullptr) << upper;
    EXPECT_EQ(Found(empty.set, upper.c_str()), nullptr) << upper;
    compared++;
  }
  EXPECT_EQ(compared, 134u);
}

TEST(CssCounterStylePredefined, WhatTheDraftSaysInWords) {
  const struct {
    const char * name;
    const char * alias;
    GMARK_CSS_Counter_Algorithm algorithm;
    const char * negative;
  } chinese[] = {
      {"simp-chinese", "simp-chinese-informal", GMARK_CSS_COUNTER_ALGORITHM_SIMP_CHINESE, "\xE8\xB4\x9F"},
      {"simp-chinese-formal", nullptr, GMARK_CSS_COUNTER_ALGORITHM_SIMP_CHINESE_FORMAL, "\xE8\xB4\x9F"},
      {"trad-chinese", "trad-chinese-informal", GMARK_CSS_COUNTER_ALGORITHM_TRAD_CHINESE, "\xE8\xB2\xA0"},
      {"trad-chinese", "cjk-ideographic", GMARK_CSS_COUNTER_ALGORITHM_TRAD_CHINESE, "\xE8\xB2\xA0"},
      {"trad-chinese-formal", nullptr, GMARK_CSS_COUNTER_ALGORITHM_TRAD_CHINESE_FORMAL, "\xE8\xB2\xA0"},
  };
  for (const auto & c : chinese) {
    for (const char * name : {c.name, c.alias}) {
      if (!name) {
        continue;
      }
      const GMARK_CSS_Counter_Style * s = UA(name);
      ASSERT_NE(s, nullptr) << name;
      EXPECT_EQ(S(s->name), name);
      EXPECT_EQ(s->resolved_system, GMARK_CSS_COUNTER_ALGORITHMIC) << name;
      EXPECT_EQ(s->algorithm, c.algorithm) << name;
      EXPECT_EQ(S(s->negative_prefix.text), c.negative) << name;
      EXPECT_EQ(S(s->suffix.text), "\xE3\x80\x81") << name;
      EXPECT_EQ(Ranges(s), kLonghandRange) << name;
      EXPECT_EQ(s->fallback_style, UA("cjk-decimal")) << name;
      EXPECT_EQ(S(s->speak_as), "numbers") << name;
    }
  }
  const GMARK_CSS_Counter_Style * ethiopic = UA("ethiopic-numeric");
  EXPECT_EQ(ethiopic->algorithm, GMARK_CSS_COUNTER_ALGORITHM_ETHIOPIC_NUMERIC);
  EXPECT_EQ(ethiopic->resolved_system, GMARK_CSS_COUNTER_ALGORITHMIC);
  EXPECT_EQ(Ranges(ethiopic), "1..inf;");
  EXPECT_EQ(S(ethiopic->suffix.text), "/ ");
  EXPECT_EQ(ethiopic->fallback_style, UA("decimal"));
  const GMARK_CSS_Counter_Style * nko = UA("nko-ordinal");
  EXPECT_EQ(nko->resolved_system, GMARK_CSS_COUNTER_NUMERIC);
  EXPECT_EQ(nko->algorithm, GMARK_CSS_COUNTER_ALGORITHM_NKO_ORDINAL);
  EXPECT_EQ(nko->symbol_count, 10u);
  EXPECT_EQ(S(nko->suffix.text), " - ");
  const struct {
    const char * name;
    GMARK_CSS_Counter_Algorithm algorithm;
    const char * suffix;
  } others[] = {
      {"japanese", GMARK_CSS_COUNTER_ALGORITHM_JAPANESE_INFORMAL, "\xE3\x80\x81"},
      {"japanese-formal", GMARK_CSS_COUNTER_ALGORITHM_JAPANESE_FORMAL, "\xE3\x80\x81"},
      {"korean-hangul", GMARK_CSS_COUNTER_ALGORITHM_KOREAN_HANGUL_FORMAL, ", "},
      {"korean-hanja", GMARK_CSS_COUNTER_ALGORITHM_KOREAN_HANJA_INFORMAL, ", "},
      {"korean-hanja-formal", GMARK_CSS_COUNTER_ALGORITHM_KOREAN_HANJA_FORMAL, ", "},
  };
  for (const auto & c : others) {
    const GMARK_CSS_Counter_Style * s = UA(c.name);
    ASSERT_NE(s, nullptr) << c.name;
    EXPECT_EQ(s->resolved_system, GMARK_CSS_COUNTER_ALGORITHMIC) << c.name;
    EXPECT_EQ(s->algorithm, c.algorithm) << c.name;
    EXPECT_EQ(s->additive_count, 0u) << c.name;
    EXPECT_EQ(s->symbol_count, 0u) << c.name;
    EXPECT_EQ(S(s->suffix.text), c.suffix) << c.name;
    EXPECT_EQ(s->fallback_style, UA("cjk-decimal")) << c.name;
    EXPECT_EQ(Ranges(s), kLonghandRange) << c.name;
    EXPECT_EQ(S(s->speak_as), "numbers") << c.name;
  }
  for (const auto & pair : {std::make_pair("japanese", "japanese-informal"), std::make_pair("korean-hangul", "korean-hangul-formal"), std::make_pair("korean-hanja", "korean-hanja-informal")}) {
    EXPECT_EQ(Describe(UA(pair.first)), Describe(UA(pair.second))) << pair.second;
  }
  EXPECT_EQ(UA("disclosure-open")->algorithm, GMARK_CSS_COUNTER_ALGORITHM_DISCLOSURE_OPEN);
  EXPECT_EQ(UA("disclosure-closed")->algorithm, GMARK_CSS_COUNTER_ALGORITHM_DISCLOSURE_CLOSED);
  ASSERT_EQ(UA("disclosure-open")->symbol_count, 1u);
  ASSERT_EQ(UA("disclosure-closed")->symbol_count, 1u);
  EXPECT_EQ(S(UA("disclosure-open")->symbols[0].text), "\xE2\x96\xBE");
  EXPECT_EQ(S(UA("disclosure-closed")->symbols[0].text), "\xE2\x96\xB8");
}

TEST(CssCounterStylePredefined, AnExtendingStyleTakesWhatItDoesNotWrite) {
  Conds cd;
  Sheets s({"@counter-style r { system: extends UPPER-ROMAN; } @counter-style zh { system: extends simp-chinese-informal; range: 1 1; } @counter-style d { system: extends DISC; }"
            "@counter-style base { system: fixed 3; symbols: a b; negative: '(' ')'; prefix: '<'; suffix: '>'; range: 2 9; pad: 4 '*'; fallback: lower-greek; speak-as: spell-out; }"
            "@counter-style all { system: extends base; } @counter-style none-of { system: extends base; negative: '~'; prefix: '['; suffix: ']'; range: auto; pad: 0 'x'; fallback: disc; speak-as: bullets; }"
            "@counter-style twice { system: extends none-of; } @counter-style lz { system: extends decimal-leading-zero; }"},
      cd.c);
  const GMARK_CSS_Counter_Style * r = Found(s.set, "r");
  ASSERT_NE(r, nullptr);
  EXPECT_EQ(r->base, UA("upper-roman"));
  EXPECT_EQ(r->resolved_system, GMARK_CSS_COUNTER_ADDITIVE);
  EXPECT_EQ(Ranges(r), "1..3999;");
  EXPECT_FALSE(r->has_range);
  const GMARK_CSS_Counter_Style * zh = Found(s.set, "zh");
  EXPECT_EQ(zh->resolved_system, GMARK_CSS_COUNTER_ALGORITHMIC);
  EXPECT_EQ(zh->algorithm, GMARK_CSS_COUNTER_ALGORITHM_SIMP_CHINESE);
  EXPECT_EQ(Ranges(zh), "1..1;");
  EXPECT_EQ(zh->fallback_style, UA("cjk-decimal"));
  EXPECT_EQ(S(zh->suffix.text), "\xE3\x80\x81");
  const GMARK_CSS_Counter_Style * d = Found(s.set, "d");
  EXPECT_EQ(d->base, UA("disc"));
  EXPECT_EQ(S(d->suffix.text), " ");
  const GMARK_CSS_Counter_Style * base = Found(s.set, "base");
  const GMARK_CSS_Counter_Style * all = Found(s.set, "all");
  EXPECT_EQ(all->base, base);
  EXPECT_EQ(all->fixed_first, 3);
  EXPECT_EQ(S(all->negative_prefix.text) + S(all->negative_suffix.text) + S(all->prefix.text) + S(all->suffix.text), "()<>");
  EXPECT_EQ(Ranges(all), "2..9;");
  EXPECT_EQ(all->pad_length, 4u);
  EXPECT_EQ(S(all->pad_symbol.text), "*");
  EXPECT_EQ(all->fallback_style, UA("lower-greek"));
  EXPECT_EQ(S(all->speak_as), "spell-out");
  for (const char * name : {"none-of", "twice"}) {
    const GMARK_CSS_Counter_Style * c = Found(s.set, name);
    EXPECT_EQ(c->base, base) << name;
    EXPECT_EQ(S(c->negative_prefix.text) + S(c->negative_suffix.text) + S(c->prefix.text) + S(c->suffix.text), "~[]") << name;
    EXPECT_EQ(Ranges(c), "auto") << name;
    EXPECT_EQ(c->pad_length, 0u) << name;
    EXPECT_EQ(c->fallback_style, UA("disc")) << name;
    EXPECT_EQ(S(c->speak_as), "bullets") << name;
  }
  const GMARK_CSS_Counter_Style * lz = Found(s.set, "lz");
  EXPECT_EQ(lz->base, UA("decimal"));
  EXPECT_EQ(lz->pad_length, 2u);
}

// "the predefined ones always lose in the cascade": a rule of the name replaces the style, for the user agent's own references too.
TEST(CssCounterStylePredefined, AnAuthorRuleReplacesTheStyleAndThePredefinedStylesThatNameIt) {
  Conds cd;
  Sheets s({"@counter-style lower-roman { system: cyclic; symbols: r; } @counter-style Lower-Alpha { system: cyclic; symbols: q; suffix: '!'; }"
            "@counter-style cjk-decimal { system: cyclic; symbols: w; } @counter-style disc { system: cyclic; symbols: z; } @counter-style upper-roman { system: cyclic; }"},
      cd.c);
  const GMARK_CSS_Counter_Style * roman = Found(s.set, "LOWER-ROMAN");
  ASSERT_NE(roman, nullptr);
  EXPECT_NE(roman->rule, nullptr);
  EXPECT_EQ(roman->resolved_system, GMARK_CSS_COUNTER_CYCLIC);
  EXPECT_EQ(Found(s.set, "disc"), UA("disc")) << "`disc` cannot be defined";
  EXPECT_EQ(Found(s.set, "upper-roman"), UA("upper-roman")) << "a rule that defines nothing replaces nothing";
  const GMARK_CSS_Counter_Style * alpha = Found(s.set, "lower-alpha");
  ASSERT_NE(alpha->rule, nullptr);
  const GMARK_CSS_Counter_Style * latin = Found(s.set, "lower-latin");
  ASSERT_NE(latin, nullptr);
  EXPECT_NE(latin, UA("lower-latin"));
  EXPECT_EQ(latin->rule, nullptr);
  EXPECT_EQ(latin->base, alpha);
  EXPECT_EQ(S(latin->suffix.text), "!");
  EXPECT_EQ(latin->resolved_system, GMARK_CSS_COUNTER_CYCLIC);
  const GMARK_CSS_Counter_Style * branch = Found(s.set, "cjk-earthly-branch");
  EXPECT_NE(branch, UA("cjk-earthly-branch"));
  EXPECT_EQ(branch->fallback_style, Found(s.set, "cjk-decimal"));
  EXPECT_NE(branch->fallback_style->rule, nullptr);
  EXPECT_EQ(Found(s.set, "japanese-informal")->fallback_style, Found(s.set, "cjk-decimal"));
  EXPECT_EQ(Found(s.set, "trad-chinese")->fallback_style, Found(s.set, "cjk-decimal"));
  EXPECT_EQ(Found(s.set, "upper-latin"), UA("upper-latin")) << "nothing it names was replaced";
  EXPECT_EQ(UA("lower-latin")->base, UA("lower-alpha")) << "the constant data is not written";

  /* a cycle through a predefined style is a cycle */
  Sheets loop({"@counter-style lower-alpha { system: extends lower-latin; }"}, cd.c);
  EXPECT_TRUE(Found(loop.set, "lower-alpha")->extends_cycle);
  EXPECT_TRUE(Found(loop.set, "lower-latin")->extends_cycle);
  EXPECT_EQ(Found(loop.set, "lower-latin")->base, UA("decimal"));
  /* the set put below another tree: the user agent's `lower-latin` no longer means its rules, and the cycle is gone */
  Sheets above({""}, cd.c);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(loop.set, above.set), GMARK_CSS_OK);
  EXPECT_FALSE(Found(loop.set, "lower-alpha")->extends_cycle);
  EXPECT_EQ(Found(loop.set, "lower-alpha")->base, UA("lower-alpha"));
  EXPECT_EQ(Found(loop.set, "lower-latin"), UA("lower-latin"));
  ASSERT_EQ(gmark_css_atrule_set_set_parent(loop.set, nullptr), GMARK_CSS_OK);
  EXPECT_TRUE(Found(loop.set, "lower-alpha")->extends_cycle);
}

TEST(CssCounterStylePredefined, TreeScopes) {
  Scopes sc;
  GMARK_CSS_Atrule_Set * doc = sc.make("@counter-style doc-only { system: extends lower-greek; fallback: mark; } @counter-style mark { system: cyclic; symbols: d; } @counter-style khmer { system: cyclic; symbols: k; }", 0);
  GMARK_CSS_Atrule_Set * shadow = sc.make("@counter-style lower-alpha { system: cyclic; symbols: s; } @counter-style cjk-decimal { system: cyclic; symbols: c; } @counter-style mark { system: cyclic; symbols: m; }"
                                          "@counter-style up { system: extends doc-only; } @counter-style branch { system: extends cjk-earthly-branch; } @counter-style own { system: extends khmer; }", 4);
  ASSERT_EQ(gmark_css_atrule_set_set_parent(shadow, doc), GMARK_CSS_OK);
  uint32_t context = 99;
  EXPECT_EQ(gmark_css_atrule_set_counter_style_in(shadow, "lower-latin", 11, &context), UA("lower-latin")) << "the user agent's references do not see a shadow tree's rules";
  EXPECT_EQ(context, 0u);
  EXPECT_NE(gmark_css_atrule_set_counter_style_in(shadow, "lower-alpha", 11, &context)->rule, nullptr);
  EXPECT_EQ(context, 4u);
  EXPECT_EQ(gmark_css_atrule_set_counter_style_in(doc, "lower-alpha", 11, &context), UA("lower-alpha"));
  EXPECT_EQ(gmark_css_atrule_set_counter_style_in(shadow, "khmer", 5, &context), Found(doc, "khmer")) << "the document's rule over the predefined style";
  EXPECT_EQ(Found(shadow, "own")->base, Found(doc, "khmer"));
  /* the fallback of an author's rule above is a name of that rule's tree... */
  EXPECT_EQ(Found(shadow, "up")->fallback_style, Found(doc, "mark"));
  EXPECT_EQ(Found(shadow, "up")->base, UA("lower-greek"));
  /* ...and the user agent's is a name for the rule that extends it, as browsers do */
  EXPECT_EQ(Found(shadow, "branch")->fallback_style, Found(shadow, "cjk-decimal"));
  EXPECT_EQ(Found(shadow, "cjk-earthly-branch"), UA("cjk-earthly-branch"));
}

TEST(CssCounterStylePredefined, AnAllocationFailureIsAStatus) {
  css_test::Parsed p;
  css_test::parse_into(p, gmark_css_parse_stylesheet, "@counter-style cjk-decimal { system: cyclic; symbols: w; } @counter-style x { system: extends cjk-earthly-branch; }");
  Conds cd;
  struct Failing {
    long left = 0;
    GMARK_Allocator a{};
  } f;
  f.a.ctx = &f;
  f.a.malloc_fn = [](void * c, size_t n) -> void * { return static_cast<Failing *>(c)->left-- > 0 ? std::malloc(n ? n : 1) : nullptr; };
  f.a.calloc_fn = [](void * c, size_t n, size_t m) -> void * { return static_cast<Failing *>(c)->left-- > 0 ? std::calloc(n ? n : 1, m ? m : 1) : nullptr; };
  f.a.realloc_fn = [](void * c, void * q, size_t n) -> void * { return static_cast<Failing *>(c)->left-- > 0 ? std::realloc(q, n ? n : 1) : nullptr; };
  f.a.free_fn = [](void *, void * q) { std::free(q); };
  bool done = false;
  long n = 0;
  for (; n < 2000 && !done; n++) {
    f.left = n;
    GMARK_CSS_Atrule_Set_Options o = gmark_css_atrule_set_options_default();
    o.conditions = cd.c;
    o.allocator = &f.a;
    GMARK_CSS_Atrule_Set * set = nullptr;
    GMARK_CSS_Status st = gmark_css_atrule_set_new(R(), &o, &set);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_atrule_set_add_tree(set, p.tree);
    }
    if (st == GMARK_CSS_OK) {
      st = gmark_css_atrule_set_freeze(set);
    }
    if (st == GMARK_CSS_OK) {
      const GMARK_CSS_Counter_Style * x = Found(set, "x");
      ASSERT_NE(x, nullptr);
      EXPECT_EQ(x->fallback_style, Found(set, "cjk-decimal"));
      done = true;
    }
    else {
      EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
    }
    gmark_css_atrule_set_free(set);
  }
  EXPECT_TRUE(done);
  EXPECT_GT(n, 10);
}
