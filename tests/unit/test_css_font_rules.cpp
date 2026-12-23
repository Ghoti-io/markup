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
 * The typed views for the font at-rules, counter styles and keyframes (css_font_rules.h, css_counter_style.h, css_keyframes.h).
 */

#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_cascade_test_support.h"
#include "../css_test_support.h"

using cas::R;

namespace {

struct Rule {
  css_test::Parsed p;
  GMARK_CSS_Atrule * a = nullptr;
  explicit Rule(const std::string & css, GMARK_CSS_Atrule_Parent parent = GMARK_CSS_ATRULE_PARENT_TOP) {
    css_test::parse_into(p, gmark_css_parse_stylesheet, css);
    GMARK_CSS_Atrule_Options o = gmark_css_atrule_options_default();
    o.parent = parent;
    GMARK_CSS_Atrule_Result res;
    EXPECT_EQ(gmark_css_atrule_parse(R(), &p.tree->rules[0], &o, &a, &res), GMARK_CSS_OK);
  }
  Rule(const Rule &) = delete;
  Rule & operator=(const Rule &) = delete;
  ~Rule() {
    gmark_css_atrule_free(a);
  }
};

std::string S(const GMARK_CSS_String & s) {
  return s.data ? std::string(s.data, s.length) : std::string();
}

}  // namespace

TEST(CssFontRules, AFormatStringHasTheEffectOfItsKeyword) {
  // css-fonts-4 #font-face-src-parsing: the table of strings and their equivalent syntax, and a string that is not in it.
  const struct {
    const char * string;
    uint32_t format, tech;
  } rows[] = {{"woff2", GMARK_CSS_FONT_FORMAT_WOFF2, 0}, {"woff", GMARK_CSS_FONT_FORMAT_WOFF, 0},
      {"truetype", GMARK_CSS_FONT_FORMAT_TRUETYPE, 0}, {"opentype", GMARK_CSS_FONT_FORMAT_OPENTYPE, 0},
      {"collection", GMARK_CSS_FONT_FORMAT_COLLECTION, 0}, {"TrueType", GMARK_CSS_FONT_FORMAT_TRUETYPE, 0},
      {"woff2-variations", GMARK_CSS_FONT_FORMAT_WOFF2, GMARK_CSS_FONT_TECH_VARIATIONS},
      {"woff-variations", GMARK_CSS_FONT_FORMAT_WOFF, GMARK_CSS_FONT_TECH_VARIATIONS},
      {"truetype-variations", GMARK_CSS_FONT_FORMAT_TRUETYPE, GMARK_CSS_FONT_TECH_VARIATIONS},
      {"opentype-variations", GMARK_CSS_FONT_FORMAT_OPENTYPE, GMARK_CSS_FONT_TECH_VARIATIONS}, {"none-such", 0, 0}};
  for (const auto & row : rows) {
    Rule r(std::string("@font-face { font-family: f; src: url(a) format(\"") + row.string + "\") }");
    GMARK_CSS_Font_Face * f = nullptr;
    ASSERT_EQ(gmark_css_font_face_from_atrule(r.a, &f), GMARK_CSS_OK);
    ASSERT_EQ(f->src_count, 1u) << row.string;
    EXPECT_TRUE(f->src[0].has_format) << row.string;
    EXPECT_EQ(S(f->src[0].format), row.string);
    EXPECT_EQ(f->src[0].format_bit, row.format) << row.string;
    EXPECT_EQ(f->src[0].tech, row.tech) << row.string;
    gmark_css_font_face_free(f);
  }
}

TEST(CssFontRules, FontStretchIsTheOldNameOfFontWidth) {
  // css-fonts-4 #font-stretch-desc: a legacy name alias; of the two names the one declared last counts.
  const struct {
    const char * block;
    double lo, hi;
  } rows[] = {{"font-stretch: condensed", 75, 75}, {"font-stretch: 150% 50%", 50, 150}, {"font-width: expanded; font-stretch: condensed", 75, 75},
      {"font-stretch: condensed; font-width: expanded", 125, 125}, {"FONT-STRETCH: 90%", 90, 90}};
  for (const auto & row : rows) {
    Rule r(std::string("@font-face { font-family: f; src: url(a); ") + row.block + " }");
    GMARK_CSS_Font_Face * f = nullptr;
    ASSERT_EQ(gmark_css_font_face_from_atrule(r.a, &f), GMARK_CSS_OK);
    EXPECT_TRUE(f->present & GMARK_CSS_FACE_HAS_WIDTH) << row.block;
    EXPECT_FALSE(f->width_auto) << row.block;
    EXPECT_EQ(f->width_min, row.lo) << row.block;
    EXPECT_EQ(f->width_max, row.hi) << row.block;
    gmark_css_font_face_free(f);
  }
}

TEST(CssFontRules, FaceDescriptors) {
  Rule r("@font-face { font-family: \"My Font\"; src: url(a.woff2) format(woff2) tech(variations), local(\"A b\"); font-weight: 400 700; font-style: oblique 10deg 20deg; "
         "unicode-range: U+25-FF, U+4??, U+30-40; font-feature-settings: \"liga\" 1, \"kern\"; font-variation-settings: \"wght\" 300; font-display: swap; "
         "ascent-override: 90% 80%; size-adjust: 110%; font-width: 75% 100%; font-size: 10 20 }");
  GMARK_CSS_Font_Face * f = nullptr;
  ASSERT_EQ(gmark_css_font_face_from_atrule(r.a, &f), GMARK_CSS_OK);
  EXPECT_TRUE(gmark_css_font_face_defined(f));
  EXPECT_EQ(S(f->family), "My Font");
  EXPECT_EQ(S(f->family_key), "my font");
  ASSERT_EQ(f->src_count, 2u);
  EXPECT_EQ(f->src[0].kind, GMARK_CSS_FONT_SRC_URL);
  EXPECT_EQ(S(f->src[0].url), "a.woff2");
  EXPECT_TRUE(f->src[0].has_format);
  EXPECT_NE(f->src[0].format_bit, 0u);
  EXPECT_NE(f->src[0].tech, 0u);
  EXPECT_EQ(f->src[1].kind, GMARK_CSS_FONT_SRC_LOCAL);
  EXPECT_EQ(S(f->src[1].local), "A b");
  EXPECT_FALSE(f->weight_auto);
  EXPECT_EQ(f->weight_min, 400);
  EXPECT_EQ(f->weight_max, 700);
  EXPECT_EQ(f->style, GMARK_CSS_FACE_STYLE_OBLIQUE);
  EXPECT_EQ(f->oblique_min, 10);
  EXPECT_EQ(f->oblique_max, 20);
  // 25-FF, 30-40 (inside) and 400-4FF: merged, sorted, non-overlapping
  ASSERT_EQ(f->range_count, 2u);
  EXPECT_EQ(f->ranges[0].first, 0x25u);
  EXPECT_EQ(f->ranges[0].last, 0xFFu);
  EXPECT_EQ(f->ranges[1].first, 0x400u);
  EXPECT_EQ(f->ranges[1].last, 0x4FFu);
  ASSERT_EQ(f->feature_count, 2u);
  EXPECT_STREQ(f->features[0].tag, "liga");
  EXPECT_EQ(f->features[0].value, 1);
  EXPECT_EQ(f->features[1].value, 1);
  ASSERT_EQ(f->variation_count, 1u);
  EXPECT_EQ(f->variations[0].value, 300);
  EXPECT_EQ(f->display, GMARK_CSS_FONT_DISPLAY_SWAP);
  EXPECT_EQ(f->ascent[0].kind, 2);
  EXPECT_EQ(f->ascent[0].percent, 90);
  EXPECT_EQ(f->ascent[1].percent, 80);
  EXPECT_EQ(f->size_adjust, 110);
  EXPECT_FALSE(f->width_auto);
  EXPECT_EQ(f->width_min, 75);
  EXPECT_EQ(f->width_max, 100);
  EXPECT_FALSE(f->font_size_auto);
  EXPECT_EQ(f->font_size_max, 20);
  EXPECT_TRUE(f->present & GMARK_CSS_FACE_HAS_DISPLAY);
  EXPECT_FALSE(f->present & GMARK_CSS_FACE_HAS_NAMED_INSTANCE);
  gmark_css_font_face_free(f);
}

TEST(CssFontRules, ASourceSaysWhatItsUrlAsksOfTheRequest) {
  Rule r("@font-face { font-family: A; src: url(\"a.woff2\" cross-origin(use-credentials) integrity(\"sha384-\\41 b= sha256-c\") "
         "referrer-policy(NO-Referrer)) format(woff2), src(\"b.woff2\" cross-origin(anonymous)), url(c.woff2), url(\"d\" integrity(\"\")), "
         "url(\"e\" integrity(\"sha256-old\") integrity(\"sha256-old\")) }");
  GMARK_CSS_Font_Face * f = nullptr;
  ASSERT_EQ(gmark_css_font_face_from_atrule(r.a, &f), GMARK_CSS_OK);
  ASSERT_EQ(f->src_count, 4u) << "a source with a modifier written twice is dropped";
  EXPECT_EQ(S(f->src[0].url), "a.woff2");
  EXPECT_TRUE(f->src[0].request.has_integrity);
  EXPECT_EQ(S(f->src[0].request.integrity), "sha384-Ab= sha256-c");
  EXPECT_EQ(f->src[0].request.cross_origin, GMARK_CSS_CROSS_ORIGIN_USE_CREDENTIALS);
  EXPECT_STREQ(f->src[0].request.referrer_policy, "no-referrer");
  EXPECT_NE(f->src[0].format_bit, 0u);
  EXPECT_EQ(S(f->src[1].url), "b.woff2");
  EXPECT_EQ(f->src[1].request.cross_origin, GMARK_CSS_CROSS_ORIGIN_ANONYMOUS);
  EXPECT_FALSE(f->src[1].request.has_integrity);
  EXPECT_FALSE(f->src[2].request.has_integrity);
  EXPECT_EQ(f->src[2].request.cross_origin, GMARK_CSS_CROSS_ORIGIN_UNSET);
  EXPECT_EQ(f->src[2].request.referrer_policy, nullptr);
  EXPECT_TRUE(f->src[3].request.has_integrity);  // written, with nothing in it
  EXPECT_EQ(f->src[3].request.integrity.length, 0u);
  gmark_css_font_face_free(f);
}

TEST(CssFontRules, FaceDefaults) {
  Rule r("@font-face { font-family: A; src: local(A) }");
  GMARK_CSS_Font_Face * f = nullptr;
  ASSERT_EQ(gmark_css_font_face_from_atrule(r.a, &f), GMARK_CSS_OK);
  EXPECT_TRUE(f->weight_auto);
  EXPECT_TRUE(f->width_auto);
  EXPECT_EQ(f->style, GMARK_CSS_FACE_STYLE_AUTO);
  ASSERT_EQ(f->range_count, 1u);
  EXPECT_EQ(f->ranges[0].first, 0u);
  EXPECT_EQ(f->ranges[0].last, 0x10FFFFu);
  EXPECT_EQ(f->size_adjust, 100);
  EXPECT_EQ(f->present, GMARK_CSS_FACE_HAS_FAMILY | GMARK_CSS_FACE_HAS_SRC);
  gmark_css_font_face_free(f);
}

TEST(CssFontRules, FaceNotDefinedWithoutSrc) {
  Rule r("@font-face { font-family: A }");
  GMARK_CSS_Font_Face * f = nullptr;
  ASSERT_EQ(gmark_css_font_face_from_atrule(r.a, &f), GMARK_CSS_OK);
  EXPECT_FALSE(gmark_css_font_face_defined(f));
  gmark_css_font_face_free(f);
}

// Full case folding: the family key of a name is the folded name.
TEST(CssFontRules, FamilyKeyFolds) {
  Rule r("@font-face { font-family: \"Stra\\DF e\"; src: local(A) }");
  GMARK_CSS_Font_Face * f = nullptr;
  ASSERT_EQ(gmark_css_font_face_from_atrule(r.a, &f), GMARK_CSS_OK);
  EXPECT_EQ(S(f->family_key), "strasse");
  char buf[64];
  const size_t n = gmark_css_atrule_set_family_key("STRASSE", 7, buf, sizeof buf);
  EXPECT_EQ(std::string(buf, n), "strasse");
  gmark_css_font_face_free(f);
}

TEST(CssFontRules, WrongKindRefused) {
  Rule r("@keyframes k { from { color: red } }");
  GMARK_CSS_Font_Face * f = nullptr;
  EXPECT_EQ(gmark_css_font_face_from_atrule(r.a, &f), GMARK_CSS_E_INVALID);
  EXPECT_EQ(f, nullptr);
  GMARK_CSS_Counter_Style * c = nullptr;
  EXPECT_EQ(gmark_css_counter_style_from_atrule(r.a, &c), GMARK_CSS_E_INVALID);
}

TEST(CssFontRules, FeatureValues) {
  Rule r("@font-feature-values A, \"B c\" { font-display: swap; @styleset { nice: 12 3; other: 4 } @swash { s: 1 } @styleset { nice: 9 } }");
  GMARK_CSS_Feature_Values * v = nullptr;
  ASSERT_EQ(gmark_css_feature_values_from_atrule(r.a, &v), GMARK_CSS_OK);
  ASSERT_EQ(v->family_count, 2u);
  EXPECT_EQ(S(v->families[1]), "B c");
  EXPECT_EQ(S(v->family_keys[1]), "b c");
  EXPECT_TRUE(v->has_display);
  ASSERT_EQ(v->value_count[GMARK_CSS_FEATURE_STYLESET], 2u);
  EXPECT_EQ(S(v->values[GMARK_CSS_FEATURE_STYLESET][0].name), "nice");
  // a later block of the same type replaces a name
  ASSERT_EQ(v->values[GMARK_CSS_FEATURE_STYLESET][0].value_count, 1u);
  EXPECT_EQ(v->values[GMARK_CSS_FEATURE_STYLESET][0].values[0], 9u);
  ASSERT_EQ(v->value_count[GMARK_CSS_FEATURE_SWASH], 1u);
  gmark_css_feature_values_free(v);
}

TEST(CssFontRules, PaletteValues) {
  Rule r("@font-palette-values --x { font-family: Bixa, \"Foo Bar\"; base-palette: 1; override-colors: 0 red, 3 #00f }");
  GMARK_CSS_Palette_Values * v = nullptr;
  ASSERT_EQ(gmark_css_palette_values_from_atrule(r.a, &v), GMARK_CSS_OK);
  EXPECT_EQ(S(v->name), "--x");
  ASSERT_EQ(v->family_count, 2u);
  EXPECT_EQ(S(v->family_keys[1]), "foo bar");
  EXPECT_EQ(v->base_kind, GMARK_CSS_BASE_PALETTE_INDEX);
  EXPECT_EQ(v->base_index, 1u);
  ASSERT_EQ(v->override_count, 2u);
  EXPECT_EQ(v->overrides[0].index, 0u);
  EXPECT_EQ(S(v->overrides[0].color), "red");
  EXPECT_EQ(S(v->overrides[1].color), "rgb(0, 0, 255)");
  gmark_css_palette_values_free(v);
}

TEST(CssFontRules, PaletteIndicesMayBeCalculated) {
  Rule r("@font-palette-values --x { font-family: A; base-palette: calc(1 + 0.5); override-colors: calc(99999) red, calc(2 + sign(100em - 1px)) #00f, calc(-4) lime, 5 red }");
  GMARK_CSS_Palette_Values * v = nullptr;
  ASSERT_EQ(gmark_css_palette_values_from_atrule(r.a, &v), GMARK_CSS_OK);
  EXPECT_EQ(v->base_kind, GMARK_CSS_BASE_PALETTE_INDEX);
  EXPECT_EQ(v->base_index, 2u);  // the nearest integer, a tie upwards
  ASSERT_EQ(v->override_count, 4u);
  EXPECT_EQ(v->overrides[0].index, 99999u);
  EXPECT_EQ(v->overrides[1].index, 3u);  // font-relative lengths of the initial font
  EXPECT_EQ(S(v->overrides[1].color), "rgb(0, 0, 255)");
  EXPECT_EQ(v->overrides[2].index, 0u);  // out of range: clamped
  EXPECT_EQ(v->overrides[3].index, 5u);
  gmark_css_palette_values_free(v);
}

TEST(CssFontRules, ColorProfile) {
  Rule r("@color-profile --p { src: url(a.icc); rendering-intent: perceptual; components: a, b }");
  GMARK_CSS_Color_Profile * v = nullptr;
  ASSERT_EQ(gmark_css_color_profile_from_atrule(r.a, &v), GMARK_CSS_OK);
  EXPECT_EQ(S(v->name), "--p");
  EXPECT_EQ(S(v->src), "a.icc");
  EXPECT_EQ(v->intent, GMARK_CSS_INTENT_PERCEPTUAL);
  EXPECT_EQ(v->component_count, 2u);
  gmark_css_color_profile_free(v);
}

TEST(CssCounterStyle, Descriptors) {
  Rule r("@counter-style x { system: fixed 5; symbols: a \"b\" c; range: 1 3, infinite 0; pad: 3 \"0\"; negative: \"-\" \"!\"; prefix: \"<\"; fallback: y; speak-as: words }");
  GMARK_CSS_Counter_Style * c = nullptr;
  ASSERT_EQ(gmark_css_counter_style_from_atrule(r.a, &c), GMARK_CSS_OK);
  EXPECT_EQ(S(c->name), "x");
  EXPECT_EQ(c->system, GMARK_CSS_COUNTER_FIXED);
  EXPECT_EQ(c->fixed_first, 5);
  ASSERT_EQ(c->symbol_count, 3u);
  EXPECT_FALSE(c->symbols[0].string);
  EXPECT_TRUE(c->symbols[1].string);
  EXPECT_FALSE(c->range_auto);
  ASSERT_EQ(c->range_count, 2u);
  EXPECT_EQ(c->ranges[0].lower, 1);
  EXPECT_EQ(c->ranges[0].upper, 3);
  EXPECT_TRUE(c->ranges[1].lower_infinite);
  EXPECT_EQ(c->pad_length, 3u);
  EXPECT_EQ(S(c->pad_symbol.text), "0");
  EXPECT_EQ(S(c->negative_suffix.text), "!");
  EXPECT_EQ(S(c->prefix.text), "<");
  EXPECT_EQ(S(c->fallback), "y");
  EXPECT_EQ(S(c->speak_as), "words");
  EXPECT_TRUE(c->valid);
  gmark_css_counter_style_free(c);
}

TEST(CssCounterStyle, ValidityByCounts) {
  struct { const char * css; bool valid; } rows[] = {
    {"@counter-style x { system: cyclic; symbols: a }", true},
    {"@counter-style x { system: alphabetic; symbols: a }", false},
    {"@counter-style x { system: alphabetic; symbols: a b }", true},
    {"@counter-style x { system: additive; additive-symbols: 2 b, 1 a }", true},
    {"@counter-style x { system: additive; additive-symbols: 1 b, 2 a }", false},
    {"@counter-style x { system: extends decimal }", true},
  };
  for (const auto & row : rows) {
    Rule r(row.css);
    if (!r.a) {
      EXPECT_FALSE(row.valid) << row.css;
      continue;
    }
    GMARK_CSS_Counter_Style * c = nullptr;
    ASSERT_EQ(gmark_css_counter_style_from_atrule(r.a, &c), GMARK_CSS_OK);
    EXPECT_EQ(c->valid, row.valid) << row.css;
    gmark_css_counter_style_free(c);
  }
}

TEST(CssKeyframes, Normalized) {
  Rule r("@keyframes \"k\" { to { color: blue } 50% { color: red; width: 1px } from { color: green } 50% { width: 2px } 0%, 100% { height: 3px } }");
  GMARK_CSS_Keyframes * k = nullptr;
  ASSERT_EQ(gmark_css_keyframes_from_atrule(r.a, &k), GMARK_CSS_OK);
  EXPECT_EQ(S(k->name), "k");
  EXPECT_TRUE(k->name_is_string);
  EXPECT_EQ(k->block_count, 5u);
  ASSERT_EQ(k->frame_count, 3u);
  EXPECT_EQ(k->frames[0].offset, 0);
  EXPECT_EQ(k->frames[1].offset, 0.5);
  EXPECT_EQ(k->frames[2].offset, 1);
  // 0%: from { color: green } then 0%, 100% { height }
  EXPECT_EQ(k->frames[0].property_count, 2u);
  // 50%: color, width (the later width replaces the earlier)
  ASSERT_EQ(k->frames[1].property_count, 2u);
  EXPECT_EQ(S(k->frames[1].properties[1].text), "2px");
  gmark_css_keyframes_free(k);
}

TEST(CssKeyframes, ImportantIsInvalidInAKeyframe) {
  /* Animations 1, 3.1: "properties qualified with !important are invalid and ignored" in a keyframe: the declaration is dropped and the others of its block stay. */
  Rule r("@keyframes k { from { color: red !important; width: 1px } to { color: blue } }");
  GMARK_CSS_Keyframes * k = nullptr;
  ASSERT_EQ(gmark_css_keyframes_from_atrule(r.a, &k), GMARK_CSS_OK);
  ASSERT_EQ(k->frame_count, 2u);
  ASSERT_EQ(k->frames[0].property_count, 1u);
  EXPECT_EQ(S(k->frames[0].properties[0].name), "width");
  EXPECT_EQ(k->frames[1].property_count, 1u);
  gmark_css_keyframes_free(k);
}

TEST(CssFontRules, UnicodeRangesAreMergedWhenTheyTouchAndNotWhenAGapSeparatesThem) {
  /* Fonts 4, 4.5: the set of code points is the union of the ranges; U+0-10 and U+11-20 touch (one range), U+0-10 and U+12-20 leave U+11 out (two). */
  struct Case { const char * ranges; size_t count; uint32_t first, last; } cases[] = {
    {"U+0-10, U+11-20", 1, 0, 0x20},
    {"U+0-10, U+12-20", 2, 0, 0x10},
    {"U+12-20, U+0-10", 2, 0, 0x10},
    {"U+0-10, U+5-8", 1, 0, 0x10},
    {"U+4??, U+500-5ff, U+61?", 2, 0x400, 0x5ff},
  };
  for (const Case & c : cases) {
    Rule r(std::string("@font-face { font-family: a; src: local(a); unicode-range: ") + c.ranges + " }");
    GMARK_CSS_Font_Face * f = nullptr;
    ASSERT_EQ(gmark_css_font_face_from_atrule(r.a, &f), GMARK_CSS_OK) << c.ranges;
    ASSERT_EQ(f->range_count, c.count) << c.ranges;
    EXPECT_EQ(f->ranges[0].first, c.first) << c.ranges;
    EXPECT_EQ(f->ranges[0].last, c.last) << c.ranges;
    gmark_css_font_face_free(f);
  }
}

// A huge number in a palette index or a counter value is clamped, not converted by an undefined cast.
TEST(CssFontRules, HugeIntegersAreClamped) {
  Rule r("@font-palette-values --x { font-family: A; base-palette: 1e300; override-colors: 1e300 red }");
  GMARK_CSS_Palette_Values * v = nullptr;
  ASSERT_EQ(gmark_css_palette_values_from_atrule(r.a, &v), GMARK_CSS_OK);
  gmark_css_palette_values_free(v);
  Rule c("@counter-style x { system: fixed 1e300; symbols: a; pad: 1e300 \"0\" }");
  GMARK_CSS_Counter_Style * s = nullptr;
  ASSERT_EQ(gmark_css_counter_style_from_atrule(c.a, &s), GMARK_CSS_OK);
  gmark_css_counter_style_free(s);
}
