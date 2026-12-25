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
 * The text of a counter value (css_counter_style.h): every system and descriptor of CSS Counter Styles 3, the algorithms of the predefined styles, `symbols()`, the fallback chain,
 * the limits and allocation failure. The answers are the draft's; where the browsers were asked, tools/oracle/css_counter_answers.jsonl records what they said.
 */

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_cascade_test_support.h"
#include "../css_counter_style_predefined_text.h"
#include "../css_test_support.h"

using cas::R;

namespace {

/// A set of the `@counter-style` rules of one sheet.
struct Styles {
  css_test::Parsed parsed;
  GMARK_CSS_Atrule_Set * set = nullptr;
  explicit Styles(const std::string & css) {
    css_test::parse_into(parsed, gmark_css_parse_stylesheet, css.c_str());
    GMARK_CSS_Atrule_Set_Options o = gmark_css_atrule_set_options_default();
    EXPECT_EQ(gmark_css_atrule_set_new(R(), &o, &set), GMARK_CSS_OK);
    EXPECT_EQ(gmark_css_atrule_set_add_tree(set, parsed.tree), GMARK_CSS_OK);
    EXPECT_EQ(gmark_css_atrule_set_freeze(set), GMARK_CSS_OK);
  }
  Styles(const Styles &) = delete;
  Styles & operator=(const Styles &) = delete;
  ~Styles() {
    gmark_css_atrule_set_free(set);
  }
  const GMARK_CSS_Counter_Style * operator[](const char * name) const {
    const GMARK_CSS_Counter_Style * s = gmark_css_atrule_set_counter_style(set, name, std::strlen(name));
    EXPECT_NE(s, nullptr) << name;
    return s;
  }
};

const GMARK_CSS_Counter_Style * UA(const char * name) {
  const GMARK_CSS_Counter_Style * s = gmark_css_counter_style_predefined(name, std::strlen(name));
  EXPECT_NE(s, nullptr) << name;
  return s;
}

/// The text with each image written `{image}` where it stands.
std::string Flatten(const GMARK_CSS_Counter_Text & t) {
  std::string out;
  size_t from = 0;
  for (size_t i = 0; i < t.image_count; i++) {
    EXPECT_GE(t.images[i].offset, from);
    EXPECT_LE(t.images[i].offset, t.length);
    out.append(t.data + from, t.images[i].offset - from);
    out += "{" + std::string(t.images[i].symbol->text.data, t.images[i].symbol->text.length) + "}";
    from = t.images[i].offset;
  }
  if (t.data) {
    out.append(t.data + from, t.length - from);
    EXPECT_EQ(t.data[t.length], '\0');
  }
  return out;
}

struct Text {
  GMARK_CSS_Counter_Text t{};
  Text() = default;
  Text(const Text &) = delete;
  Text & operator=(const Text &) = delete;
  ~Text() {
    gmark_css_counter_text_release(&t);
  }
};

std::string Gen(const GMARK_CSS_Counter_Style * style, int64_t value, const GMARK_CSS_Counter_Options * o = nullptr) {
  Text out;
  EXPECT_EQ(gmark_css_counter_style_generate(style, value, o, &out.t), GMARK_CSS_OK) << value;
  EXPECT_NE(out.t.data, nullptr);
  return Flatten(out.t);
}

std::string Marker(const GMARK_CSS_Counter_Style * style, int64_t value) {
  Text out;
  EXPECT_EQ(gmark_css_counter_style_append_prefix(style, &out.t), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_counter_style_generate(style, value, nullptr, &out.t), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_counter_style_append_suffix(style, &out.t), GMARK_CSS_OK);
  return Flatten(out.t);
}

std::string List(const GMARK_CSS_Counter_Style * style, std::initializer_list<int64_t> values) {
  std::string out;
  for (const int64_t v : values) {
    out += (out.empty() ? "" : " ") + Gen(style, v);
  }
  return out;
}

std::string Repeat(const std::string & s, size_t n) {
  std::string out;
  for (size_t i = 0; i < n; i++) {
    out += s;
  }
  return out;
}

/// A `symbols()` value as `list-style-type` holds it, made into its style.
struct Symbols {
  GMARK_CSS_Counter_Style * style = nullptr;
  GMARK_CSS_Status status = GMARK_CSS_E_INVALID;
  explicit Symbols(const std::string & value) {
    GMARK_CSS_Property_Value pv;
    const std::string name = "list-style-type";
    EXPECT_EQ(gmark_css_parse_property_text(R(), name.data(), name.size(), value.data(), value.size(), nullptr, &pv), GMARK_CSS_OK);
    EXPECT_EQ(pv.outcome, GMARK_CSS_PROP_RESULT_VALID) << value;
    if (pv.set) {
      status = gmark_css_counter_style_from_symbols(gmark_css_value_set_root(pv.set), nullptr, &style);
    }
    gmark_css_property_value_free(&pv);  // the style holds copies
  }
  Symbols(const Symbols &) = delete;
  Symbols & operator=(const Symbols &) = delete;
  ~Symbols() {
    gmark_css_counter_style_free(style);
  }
};

constexpr int64_t kMin = INT64_MIN;
constexpr int64_t kMax = INT64_MAX;

}  // namespace

TEST(CssCounterText, TheDefaultIsDecimal) {
  EXPECT_EQ(List(nullptr, {0, 1, -1, 10, 123456789}), "0 1 -1 10 123456789");
  EXPECT_EQ(Gen(nullptr, kMax), "9223372036854775807");
  EXPECT_EQ(Gen(nullptr, kMin), "-9223372036854775808");
  EXPECT_EQ(Marker(nullptr, 7), "7. ");
  EXPECT_EQ(Marker(UA("decimal"), -7), "-7. ");
}

TEST(CssCounterText, TheSystemsOfARule) {
  const Styles s(
      "@counter-style cy { system: cyclic; symbols: a b c; }"
      "@counter-style fx { system: fixed 5; symbols: a b c; }"
      "@counter-style sy { system: symbolic; symbols: '*' '+'; }"
      "@counter-style al { system: alphabetic; symbols: a b c; }"
      "@counter-style nu { system: numeric; symbols: o i t; }"
      "@counter-style ad { system: additive; additive-symbols: 10 X, 9 IX, 5 V, 4 IV, 1 I; }"
      "@counter-style az { system: additive; additive-symbols: 2 b, 0 z; }");
  EXPECT_EQ(List(s["cy"], {1, 2, 3, 4, 0, -1, -2, -3}), "a b c a c b a c");
  EXPECT_EQ(Gen(s["cy"], kMax), "a");   // 2^63 - 1 is 1 more than a multiple of 3
  EXPECT_EQ(Gen(s["cy"], kMin), "a");   // -2^63 is 1 more than a multiple of 3
  EXPECT_EQ(List(s["fx"], {4, 5, 6, 7, 8}), "4 a b c 8");
  EXPECT_EQ(Gen(s["fx"], kMin), "-9223372036854775808");
  EXPECT_EQ(Gen(s["fx"], kMax), "9223372036854775807");
  EXPECT_EQ(List(s["sy"], {-1, 0, 1, 2, 3, 4, 5}), "-1 0 * + ** ++ ***");
  EXPECT_EQ(List(s["al"], {-1, 0, 1, 3, 4, 6, 7, 12, 13}), "-1 0 a c aa ac ba cc aaa");
  EXPECT_EQ(List(s["nu"], {0, 1, 2, 3, 4, 9, -4}), "o i t io ii ioo -ii");
  EXPECT_EQ(Gen(s["nu"], kMax).size(), 40u);   // 2^63 - 1 has 40 digits in base 3
  EXPECT_EQ(Gen(s["nu"], kMin).size(), 41u);
  EXPECT_EQ(List(s["ad"], {1, 4, 9, 14, 39, -1}), "I IV IX XIV XXXIX -1") << "the draft's tuples, greedily";
  EXPECT_EQ(Gen(s["ad"], 0), "0") << "no tuple of weight 0";
  EXPECT_EQ(List(s["az"], {0, 2, 4}), "z b bb");
  EXPECT_EQ(Gen(s["az"], 3), "3") << "a sum that does not come out";
}

TEST(CssCounterText, RangeNegativePadAndFallback) {
  const Styles s(
      "@counter-style r { system: cyclic; symbols: x; range: 2 4, 8 infinite; fallback: upper-roman; }"
      "@counter-style r2 { system: numeric; symbols: '0' '1'; range: infinite -2, 2 3; }"
      "@counter-style neg { system: numeric; symbols: '0' '1' '2' '3' '4' '5' '6' '7' '8' '9'; negative: '(' ')'; pad: 5 '*'; }"
      "@counter-style wide { system: alphabetic; symbols: a b c; range: infinite infinite; }"
      "@counter-style cyc { system: cyclic; symbols: a b c; negative: '(' ')'; pad: 3 '*'; }"
      "@counter-style fxn { system: fixed -2; symbols: a b c; negative: '(' ')'; }"
      "@counter-style cl { system: numeric; symbols: 'e\\301' 'o'; pad: 3 'u\\308'; }"
      "@counter-style ep { system: numeric; symbols: '0' '1'; pad: 99999 ''; }"
      "@counter-style nc { system: numeric; symbols: '0' '1'; negative: 'e\\301'; pad: 3 '*'; }");
  EXPECT_EQ(Gen(s["nc"], -1), "e\xCC\x81*1") << "the sign counts as one cluster, not as its three bytes";
  EXPECT_EQ(List(s["r"], {1, 2, 4, 5, 7, 8, 100}), "I x x V VII x x");
  EXPECT_EQ(List(s["r2"], {-2, -1, 1, 2, 3, 4}), "-10 -1 1 10 11 4");
  EXPECT_EQ(List(s["neg"], {7, -7, -123, 12345, -12345}), "****7 (**7) (123) 12345 (12345)") << "the sign's clusters count toward the pad";
  EXPECT_EQ(List(s["wide"], {-3, 0, 3}), "-c 0 c");
  EXPECT_EQ(List(s["cyc"], {-1, 2}), "**b **b") << "a cyclic style has no negative sign";
  EXPECT_EQ(List(s["fxn"], {-2, -1, 0, 1}), "a b c 1");
  // pad counts extended grapheme clusters, of the representation and of what it repeats
  EXPECT_EQ(Gen(s["cl"], 0), "u\xCC\x88u\xCC\x88" "e\xCC\x81");
  EXPECT_EQ(Gen(s["ep"], 1), "1") << "an empty pad symbol lengthens nothing";
}

TEST(CssCounterText, ExtendsTakesTheAlgorithmAndKeepsItsOwnDescriptors) {
  const Styles s(
      "@counter-style paren { system: extends decimal; prefix: '('; suffix: ') '; }"
      "@counter-style z { system: extends decimal-leading-zero; negative: '~'; }"
      "@counter-style rom { system: extends lower-roman; range: auto; }"
      "@counter-style eth { system: extends ethiopic-numeric; range: infinite infinite; }"
      "@counter-style eta { system: extends ethiopic-numeric; range: auto; }"
      "@counter-style jp { system: extends japanese-informal; suffix: '.'; }"
      "@counter-style jpa { system: extends japanese-informal; range: auto; }"
      "@counter-style zhw { system: extends simp-chinese-informal; range: infinite infinite; fallback: lower-alpha; }"
      "@counter-style dc { system: extends disclosure-closed; suffix: ''; }"
      "@counter-style nk { system: extends nko-ordinal; }"
      "@counter-style un { system: extends nothing-of-this-name; }"
      "@counter-style own { system: extends upper-roman; symbols: a b; }"
      "@counter-style owns { system: extends upper-roman; additive-symbols: 1 a; }"
      "@counter-style a { system: extends b; } @counter-style b { system: extends a; }");
  EXPECT_EQ(Marker(s["paren"], 3), "(3) ");
  EXPECT_EQ(List(s["z"], {1, -1, 12}), "01 ~1 12");
  EXPECT_EQ(List(s["rom"], {4, 5000, 0}), "iv mmmmm 0");
  EXPECT_EQ(List(s["eth"], {3, -3, 0}), "\xE1\x8D\xAB -\xE1\x8D\xAB 0");
  EXPECT_EQ(List(s["eta"], {3, -3}), "\xE1\x8D\xAB -3") << "the range of an algorithm is the extended style's";
  EXPECT_EQ(Marker(s["jp"], 10000), "\xE4\xB8\x80\xE4\xB8\x87.");
  EXPECT_EQ(Gen(s["jpa"], 11), "\xE5\x8D\x81\xE4\xB8\x80");
  EXPECT_EQ(Gen(s["zhw"], 10000000000000000), "brutmhyhiizp") << "the algorithm stops at 10^16, and its own fallback follows";
  EXPECT_EQ(Gen(s["dc"], 1), "\xE2\x96\xB8");
  EXPECT_EQ(Gen(s["nk"], 1), "\xDF\x81\xCC\x87");
  EXPECT_EQ(Gen(s["un"], 5), "5");
  EXPECT_EQ(Gen(s["a"], 5), "5");
  // an extends rule with symbols of its own defines no style
  EXPECT_EQ(gmark_css_atrule_set_counter_style(s.set, "own", 3), nullptr);
  EXPECT_EQ(gmark_css_atrule_set_counter_style(s.set, "owns", 4), nullptr);
}

// web-platform-tests counter-style-at-rule/descriptor-calc.html, and what a calculation can say that a number cannot
TEST(CssCounterText, ACalculationInADescriptorIsItsInteger) {
  const Styles s(
      "@counter-style a { system: extends upper-roman; range: calc(2 - sign(100em - 1px)) calc(5 + sign(100em - 1px)); pad: calc(3 + sign(100em - 1px)) '*'; }"
      "@counter-style b { system: fixed calc(1 + sign(100em - 1px)); symbols: g h; }"
      "@counter-style c { system: additive; additive-symbols: calc(2 + sign(100em - 1px)) c, 2 b, 1 a; }"
      "@counter-style d { system: numeric; symbols: '0' '1'; pad: '*' calc(1.5 * 2); }"
      "@counter-style e { system: numeric; symbols: '0' '1'; pad: calc(-5) '*'; }"
      "@counter-style f { system: cyclic; symbols: x; range: calc(5) calc(1); }"
      "@counter-style g { system: additive; additive-symbols: a 2, b calc(0.4); }"
      "@counter-style h { system: numeric; symbols: '0' '1'; pad: calc(sign(100vw - 1px) + 5) '*'; }");
  EXPECT_EQ(List(s["a"], {1, 2, 6, 7}), "***I **II **VI 7");
  EXPECT_EQ(List(s["b"], {1, 2, 3}), "1 g h");
  EXPECT_EQ(List(s["c"], {3, 4, 5, 6}), "c ca cb cc");
  EXPECT_EQ(Gen(s["d"], 1), "**1");
  EXPECT_EQ(Gen(s["e"], 1), "1") << "clamped to 0";
  EXPECT_EQ(List(s["f"], {1, 7}), "x x") << "bounds the wrong way round: the descriptor is dropped";
  EXPECT_EQ(List(s["g"], {0, 2, 4}), "b a aa");
  EXPECT_EQ(Gen(s["h"], 1), "1") << "a viewport unit has no size in a descriptor";
}

// web-platform-tests counter-style-at-rule/system-extends-invalid.html
TEST(CssCounterText, ACycleOfExtendsIsDecimalUnderItsDescriptors) {
  const Styles s(
      "@counter-style a { system: extends b; prefix: a; } @counter-style b { system: extends c; suffix: b; } @counter-style c { system: extends b; pad: 2 c; }"
      "@counter-style d { system: extends d; prefix: d; } @counter-style e { system: extends unknown; prefix: e; }");
  EXPECT_EQ(Marker(s["a"], 1), "a1b");
  EXPECT_EQ(Marker(s["b"], 2), "2b");
  EXPECT_EQ(Marker(s["c"], 3), "c3. ");
  EXPECT_EQ(Marker(s["d"], 4), "d4. ");
  EXPECT_EQ(Marker(s["e"], 5), "e5. ");
}

TEST(CssCounterText, AFallbackLoopIsDecimal) {
  std::string css =
      "@counter-style self { system: fixed; symbols: a; fallback: self; }"
      "@counter-style p { system: fixed 1; symbols: p; fallback: q; } @counter-style q { system: fixed 2; symbols: q; fallback: p; }"
      "@counter-style un { system: fixed; symbols: a; fallback: no-such-style; }"
      "@counter-style bad { system: numeric; symbols: one; } @counter-style tobad { system: fixed; symbols: a; fallback: bad; }";
  // a tail of 100 styles into a loop of 37
  for (int i = 0; i < 137; i++) {
    css += "@counter-style c" + std::to_string(i) + " { system: fixed " + std::to_string(i + 10) + "; symbols: s" + std::to_string(i) + "; fallback: c" + std::to_string(i == 136 ? 100 : i + 1) + "; }";
  }
  const Styles s(css);
  EXPECT_EQ(List(s["self"], {1, 2}), "a 2");
  EXPECT_EQ(List(s["p"], {1, 2, 3}), "p q 3");
  EXPECT_EQ(List(s["un"], {1, 9}), "a 9");
  EXPECT_EQ(List(s["tobad"], {1, 9}), "a 9");
  EXPECT_EQ(gmark_css_atrule_set_counter_style(s.set, "bad", 3), nullptr) << "a rule that defines nothing is no style";
  EXPECT_EQ(Gen(s["c0"], 10), "s0");
  EXPECT_EQ(Gen(s["c0"], 146), "s136") << "found down the tail and round the loop";
  EXPECT_EQ(Gen(s["c0"], 115), "s105");
  EXPECT_EQ(Gen(s["c120"], 110), "s100") << "back round the loop";
  EXPECT_EQ(Gen(s["c0"], 9), "9");
  EXPECT_EQ(Gen(s["c0"], 500), "500");
}

TEST(CssCounterText, TheAffixesAreThoseOfTheStyleAskedFor) {
  const Styles s("@counter-style two { system: fixed; symbols: a b; prefix: '<'; suffix: '>'; }");
  EXPECT_EQ(Marker(s["two"], 1), "<a>");
  EXPECT_EQ(Marker(s["two"], 3), "<3>") << "not the fallback's";
  EXPECT_EQ(Marker(UA("disc"), 3), "\xE2\x80\xA2 ");
  EXPECT_EQ(Marker(UA("cjk-decimal"), -1), "-1\xE3\x80\x81");
  EXPECT_EQ(Marker(UA("korean-hangul"), 1), "\xEC\x9D\xBC, ");
  EXPECT_EQ(Marker(UA("ethiopic-numeric"), 2), "\xE1\x8D\xAA/ ");
}

TEST(CssCounterText, CountersIsOneTextAndAppendOnly) {
  Text out;
  EXPECT_EQ(gmark_css_counter_text_append(&out.t, "Section ", 8), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_counter_style_generate(UA("upper-roman"), 4, nullptr, &out.t), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_counter_text_append(&out.t, ".", 1), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_counter_style_generate(UA("lower-alpha"), 2, nullptr, &out.t), GMARK_CSS_OK);
  EXPECT_EQ(Flatten(out.t), "Section IV.b");
  gmark_css_counter_text_clear(&out.t);
  EXPECT_EQ(Flatten(out.t), "");
  EXPECT_EQ(gmark_css_counter_text_append(&out.t, nullptr, 0), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_counter_text_append(&out.t, nullptr, 1), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_counter_text_append(nullptr, "a", 1), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_counter_style_generate(nullptr, 1, nullptr, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_counter_style_append_prefix(nullptr, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_counter_style_append_suffix(nullptr, nullptr), GMARK_CSS_E_INVALID);
  gmark_css_counter_text_clear(nullptr);
  gmark_css_counter_text_release(nullptr);
  gmark_css_counter_text_init(nullptr, nullptr);
}

TEST(CssCounterText, ARuleReadByItself) {
  const auto read = [](const char * css, GMARK_CSS_Counter_Style ** out, css_test::Parsed & p) {
    css_test::parse_into(p, gmark_css_parse_stylesheet, css);
    GMARK_CSS_Atrule * at = nullptr;
    EXPECT_EQ(gmark_css_atrule_parse(R(), &p.tree->rules[0], nullptr, &at, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(gmark_css_counter_style_from_atrule(at, out), GMARK_CSS_OK);
    return at;
  };
  css_test::Parsed p1, p2;
  GMARK_CSS_Counter_Style * plain = nullptr;
  GMARK_CSS_Atrule * a1 = read("@counter-style x { system: fixed; symbols: a; fallback: lower-greek; }", &plain, p1);
  EXPECT_EQ(List(plain, {1, 2}), "a \xCE\xB2");
  GMARK_CSS_Counter_Style * extending = nullptr;
  GMARK_CSS_Atrule * a2 = read("@counter-style y { system: extends decimal; }", &extending, p2);
  Text out;
  EXPECT_EQ(gmark_css_counter_style_generate(extending, 1, nullptr, &out.t), GMARK_CSS_E_INVALID) << "no lookup resolved it";
  EXPECT_EQ(gmark_css_counter_style_append_suffix(extending, &out.t), GMARK_CSS_E_INVALID);
  EXPECT_EQ(out.t.length, 0u);
  gmark_css_counter_style_free(plain);
  gmark_css_counter_style_free(extending);
  gmark_css_atrule_free(a1);
  gmark_css_atrule_free(a2);
}

TEST(CssCounterText, PredefinedStyles) {
  EXPECT_EQ(List(UA("decimal-leading-zero"), {0, 5, -5, 10, 100}), "00 05 -5 10 100");
  EXPECT_EQ(List(UA("lower-roman"), {1, 4, 1999, 3999, 4000, 0, -1}), "i iv mcmxcix mmmcmxcix 4000 0 -1");
  EXPECT_EQ(List(UA("upper-alpha"), {1, 26, 27, 702, 703}), "A Z AA ZZ AAA");
  EXPECT_EQ(List(UA("cjk-earthly-branch"), {12, 13}), "\xE4\xBA\xA5 \xE4\xB8\x80\xE4\xB8\x89") << "past the symbols: cjk-decimal";
  EXPECT_EQ(List(UA("cjk-decimal"), {0, 10, -1}), "\xE3\x80\x87 \xE4\xB8\x80\xE3\x80\x87 -1");
  EXPECT_EQ(List(UA("hebrew"), {15, 16}), "\xD7\x98\xD7\x95 \xD7\x98\xD7\x96");
  EXPECT_EQ(List(UA("georgian"), {19999, 20000}), "\xE1\x83\xB5\xE1\x83\xB0\xE1\x83\xA8\xE1\x83\x9F\xE1\x83\x97 20000");
  EXPECT_EQ(List(UA("disc"), {1, -5, 0}), "\xE2\x80\xA2 \xE2\x80\xA2 \xE2\x80\xA2");
}

TEST(CssCounterText, ReadyMadeStyles) {
  // adlam, numeric, and the rule's defaults for the negative sign
  EXPECT_EQ(Gen(UA("adlam"), -12), "-\xF0\x9E\xA5\x91\xF0\x9E\xA5\x92");
  // afar, alphabetic: 0 is outside its range and takes the fallback, decimal
  EXPECT_EQ(Gen(UA("afar"), 0), "0");
  // urdu: the suffix of the template the document shows, U+06D4 and a space
  EXPECT_EQ(Marker(UA("urdu"), 1), "\xDB\xB1\xDB\x94 ");
  // an author's rule of the same name replaces the user agent's
  const Styles s("@counter-style adlam { system: cyclic; symbols: z; }");
  EXPECT_EQ(Gen(s["adlam"], 7), "z");
}

TEST(CssCounterText, NkoOrdinal) {
  const GMARK_CSS_Counter_Style * s = UA("nko-ordinal");
  EXPECT_EQ(Gen(s, 1), "\xDF\x81\xCC\x87");
  EXPECT_EQ(Gen(s, 2), "\xDF\x82\xCC\xA3");
  EXPECT_EQ(Gen(s, 11), "\xDF\x81\xDF\x81\xCC\x87");
  EXPECT_EQ(Gen(s, 10), "\xDF\x81\xDF\x80\xCC\xA3");
  EXPECT_EQ(Gen(s, 0), "\xDF\x80\xCC\xA3");
  EXPECT_EQ(Gen(s, -1), "-\xDF\x81\xCC\x87");
}

TEST(CssCounterText, EthiopicNumeric) {
  const GMARK_CSS_Counter_Style * s = UA("ethiopic-numeric");
  // the draft's examples
  EXPECT_EQ(Gen(s, 100), "\xE1\x8D\xBB");
  EXPECT_EQ(Gen(s, 78010092), "\xE1\x8D\xB8\xE1\x8D\xB0\xE1\x8D\xBB\xE1\x8D\xA9\xE1\x8D\xBC\xE1\x8D\xBA\xE1\x8D\xAA");
  EXPECT_EQ(Gen(s, 780100000092), "\xE1\x8D\xB8\xE1\x8D\xB0\xE1\x8D\xBB\xE1\x8D\xA9\xE1\x8D\xBC\xE1\x8D\xBC\xE1\x8D\xBA\xE1\x8D\xAA");
  EXPECT_EQ(List(s, {1, 10, 0, -1}), "\xE1\x8D\xA9 \xE1\x8D\xB2 0 -1");
  EXPECT_EQ(Gen(s, 10000), "\xE1\x8D\xBC");
  EXPECT_NE(Gen(s, kMax), "9223372036854775807");
}

TEST(CssCounterText, TheChineseExamples) {
  // the draft's table of informal examples, and what the extended algorithm says of zeros and tens across groups
  const GMARK_CSS_Counter_Style * s = UA("simp-chinese-informal");
  EXPECT_EQ(List(s, {0, 1, 10, 11, 19, 20, 21, 100, 101, 110, 111, 120}),
      "\xE9\x9B\xB6 \xE4\xB8\x80 \xE5\x8D\x81 \xE5\x8D\x81\xE4\xB8\x80 \xE5\x8D\x81\xE4\xB9\x9D \xE4\xBA\x8C\xE5\x8D\x81 \xE4\xBA\x8C\xE5\x8D\x81\xE4\xB8\x80 \xE4\xB8\x80\xE7\x99\xBE "
      "\xE4\xB8\x80\xE7\x99\xBE\xE9\x9B\xB6\xE4\xB8\x80 \xE4\xB8\x80\xE7\x99\xBE\xE4\xB8\x80\xE5\x8D\x81 \xE4\xB8\x80\xE7\x99\xBE\xE4\xB8\x80\xE5\x8D\x81\xE4\xB8\x80 \xE4\xB8\x80\xE7\x99\xBE\xE4\xBA\x8C\xE5\x8D\x81");
  EXPECT_EQ(Gen(s, 100000000), "\xE4\xB8\x80\xE4\xBA\xBF");
  EXPECT_EQ(Gen(s, 100000001), "\xE4\xB8\x80\xE4\xBA\xBF\xE9\x9B\xB6\xE4\xB8\x80");
  EXPECT_EQ(Gen(s, 100010), "\xE5\x8D\x81\xE4\xB8\x87\xE9\x9B\xB6\xE5\x8D\x81");
  EXPECT_EQ(Gen(s, 101000), "\xE5\x8D\x81\xE4\xB8\x87\xE4\xB8\x80\xE5\x8D\x83");
  EXPECT_EQ(Gen(s, -101), "\xE8\xB4\x9F\xE4\xB8\x80\xE7\x99\xBE\xE9\x9B\xB6\xE4\xB8\x80");
  EXPECT_EQ(Gen(s, 10000000000000000), "\xE4\xB8\x80" + Repeat("\xE3\x80\x87", 16)) << "cjk-decimal";
  EXPECT_EQ(Gen(UA("trad-chinese-formal"), 11), "\xE5\xA3\xB9\xE6\x8B\xBE\xE5\xA3\xB9");
}

// The Japanese and Korean predefined styles are the algorithm of the extended range; below 10000 it must say what the rules of the limited range (which a browser may implement
// instead) say. The rules are the draft's own text, read by the library as an author's.
TEST(CssCounterText, TheLonghandAlgorithmAgreesWithTheRulesOfTheLimitedRange) {
  const Styles rules(kCounterStyleDraftRules);
  size_t compared = 0;
  for (const char * name : {"japanese", "japanese-formal", "korean-hangul", "korean-hanja", "korean-hanja-formal"}) {
    const GMARK_CSS_Counter_Style * rule = rules[name];
    ASSERT_NE(rule->rule, nullptr) << name;
    const GMARK_CSS_Counter_Style * ua = UA(name);
    size_t wrong = 0;
    for (int64_t v = -9999; v <= 9999 && wrong < 5; v++) {
      const std::string want = Gen(rule, v), got = Gen(ua, v);
      if (want != got) {
        ADD_FAILURE() << name << " " << v << ": " << got << " not " << want;
        wrong++;
      }
      compared++;
    }
    EXPECT_EQ(Marker(ua, 5), Marker(rule, 5)) << name;
  }
  EXPECT_EQ(compared, 5u * 19999u);
}

TEST(CssCounterText, DisclosurePointsAlongTheFlow) {
  const char * right = "\xE2\x96\xB8", * left = "\xE2\x97\x82", * down = "\xE2\x96\xBE", * up = "\xE2\x96\xB4";
  const GMARK_CSS_Writing_Mode htb = GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, vrl = GMARK_CSS_WRITING_MODE_VERTICAL_RL, vlr = GMARK_CSS_WRITING_MODE_VERTICAL_LR,
                               srl = GMARK_CSS_WRITING_MODE_SIDEWAYS_RL, slr = GMARK_CSS_WRITING_MODE_SIDEWAYS_LR;
  const GMARK_CSS_Direction ltr = GMARK_CSS_DIRECTION_LTR, rtl = GMARK_CSS_DIRECTION_RTL;
  const GMARK_CSS_Text_Orientation mixed = GMARK_CSS_TEXT_ORIENTATION_MIXED, upright = GMARK_CSS_TEXT_ORIENTATION_UPRIGHT, sideways = GMARK_CSS_TEXT_ORIENTATION_SIDEWAYS;
  const struct {
    GMARK_CSS_Writing_Mode mode;
    GMARK_CSS_Direction direction;
    GMARK_CSS_Text_Orientation orientation;
    const char * closed;
    const char * open;
  } rows[] = {
      {htb, ltr, mixed, right, down}, {htb, rtl, mixed, left, down}, {htb, rtl, upright, left, down},
      {vrl, ltr, mixed, down, left}, {vrl, rtl, mixed, up, left}, {vrl, rtl, upright, down, left},
      {vlr, ltr, mixed, down, right}, {vlr, rtl, mixed, up, right}, {vlr, rtl, upright, down, right},
      // turned clockwise with the line, a character points where the next one clockwise does
      {vrl, ltr, sideways, right, down}, {vlr, ltr, sideways, right, up}, {vlr, rtl, sideways, left, up},
      {srl, ltr, mixed, right, down}, {srl, rtl, mixed, left, down}, {srl, rtl, upright, left, down},
      // turned counterclockwise
      {slr, ltr, mixed, right, down}, {slr, rtl, mixed, left, down},
  };
  for (const auto & r : rows) {
    GMARK_CSS_Counter_Options o{};
    o.flow.writing_mode = r.mode;
    o.flow.direction = r.direction;
    o.flow.text_orientation = r.orientation;
    EXPECT_EQ(Gen(UA("disclosure-closed"), 1, &o), r.closed) << r.mode << " " << r.direction << " " << r.orientation;
    EXPECT_EQ(Gen(UA("disclosure-open"), 1, &o), r.open) << r.mode << " " << r.direction << " " << r.orientation;
    EXPECT_EQ(Gen(UA("disc"), 1, &o), "\xE2\x80\xA2");
  }
  EXPECT_EQ(Marker(UA("disclosure-closed"), 3), std::string(right) + " ");
}

TEST(CssCounterText, TheLengthLimit) {
  const Styles s(
      "@counter-style sy { system: symbolic; symbols: x; }"
      "@counter-style ad { system: additive; additive-symbols: 1 x; }"
      "@counter-style pd { system: numeric; symbols: '0' '1' '2' '3' '4' '5' '6' '7' '8' '9'; pad: 2147483647 '0'; }"
      "@counter-style p9 { system: numeric; symbols: '0' '1'; pad: 70 'x'; }"
      "@counter-style empty { system: symbolic; symbols: ''; }"
      "@counter-style eadd { system: additive; additive-symbols: 1 ''; }"
      "@counter-style two { system: symbolic; symbols: 'ab'; }"
      "@counter-style deep { system: fixed 0; symbols: z; fallback: sy; }"
      "@counter-style chain { system: symbolic; symbols: y; fallback: sy; }"
      "@counter-style negx { system: symbolic; symbols: x; range: infinite infinite; negative: '--'; }");
  EXPECT_EQ(Gen(s["sy"], 150), Repeat("x", 150));
  EXPECT_EQ(Gen(s["sy"], 151), "151");
  EXPECT_EQ(Gen(s["ad"], 150), Repeat("x", 150));
  EXPECT_EQ(Gen(s["ad"], 151), "151");
  EXPECT_EQ(Gen(s["sy"], kMax), "9223372036854775807") << "and quickly";
  EXPECT_EQ(Gen(s["ad"], kMax), "9223372036854775807");
  EXPECT_EQ(Gen(s["pd"], 1), "1") << "the fallback of a pad past the limit";
  EXPECT_EQ(Gen(s["p9"], 1), Repeat("x", 69) + "1");
  EXPECT_EQ(Gen(s["two"], 75), Repeat("ab", 75));
  EXPECT_EQ(Gen(s["two"], 76), "76") << "code points, not symbols";
  EXPECT_EQ(Gen(s["chain"], 151), "151");
  EXPECT_EQ(Gen(s["deep"], 7), "xxxxxxx");
  EXPECT_EQ(Gen(s["negx"], -148), "--" + Repeat("x", 148));
  EXPECT_EQ(Gen(s["negx"], -149), "-149") << "the sign counts";
  // an empty symbol, any number of times, is the empty representation
  EXPECT_EQ(Gen(s["empty"], kMax), "");
  EXPECT_EQ(Gen(s["eadd"], kMax), "");

  GMARK_CSS_Counter_Options o{};
  o.max_codepoints = 60;
  EXPECT_EQ(Gen(s["sy"], 60, &o), Repeat("x", 60));
  EXPECT_EQ(Gen(s["sy"], 61, &o), "61");
  EXPECT_EQ(Gen(s["p9"], 1, &o), "1") << "70 pads are more than 60";
  o.max_codepoints = 1;
  EXPECT_EQ(Gen(s["sy"], 60, &o), Repeat("x", 60)) << "no less than the draft's 60";
  EXPECT_EQ(Gen(nullptr, kMin, &o), "-9223372036854775808");
  o.max_codepoints = 100000;
  EXPECT_EQ(Gen(s["sy"], 100000, &o).size(), 100000u);
  EXPECT_EQ(Gen(s["sy"], 100001, &o), "100001");

  // the other systems have the larger limit
  const std::string big(GMARK_CSS_COUNTER_PLAIN_CODEPOINTS, 'b');
  const Styles plain("@counter-style a { system: cyclic; symbols: '" + big + "'; } @counter-style b { system: cyclic; symbols: '" + big + "b'; }"
                     "@counter-style c { system: numeric; symbols: '0' '" + std::string(2049, 'c') + "'; }");
  EXPECT_EQ(Gen(plain["a"], 1), big);
  EXPECT_EQ(Gen(plain["b"], 1), "1");
  EXPECT_EQ(Gen(plain["c"], 1).size(), 2049u);
  EXPECT_EQ(Gen(plain["c"], 3), "3");
  o.max_codepoints = 10000;
  EXPECT_EQ(Gen(plain["b"], 1, &o), big + "b");
}

TEST(CssCounterText, Symbols) {
  const Symbols plain("symbols('*' '+')");
  ASSERT_EQ(plain.status, GMARK_CSS_OK);
  EXPECT_EQ(plain.style->system, GMARK_CSS_COUNTER_SYMBOLIC);
  EXPECT_EQ(plain.style->name.length, 0u);
  EXPECT_EQ(List(plain.style, {1, 2, 3, 0, -1}), "* + ** 0 -1");
  EXPECT_EQ(Marker(plain.style, 1), "* ");
  const Symbols cyclic("symbols(cyclic 'a' 'b')");
  ASSERT_EQ(cyclic.status, GMARK_CSS_OK);
  EXPECT_EQ(List(cyclic.style, {1, 2, 3, 0}), "a b a b");
  const Symbols numeric("symbols(numeric '0' '1')");
  ASSERT_EQ(numeric.status, GMARK_CSS_OK);
  EXPECT_EQ(List(numeric.style, {0, 5, -5}), "0 101 -101");
  const Symbols alphabetic("symbols(alphabetic 'x' 'y')");
  ASSERT_EQ(alphabetic.status, GMARK_CSS_OK);
  EXPECT_EQ(List(alphabetic.style, {1, 3, 0}), "x xx 0");
  const Symbols fixed("symbols(fixed 'u' 'v')");
  ASSERT_EQ(fixed.status, GMARK_CSS_OK);
  EXPECT_EQ(List(fixed.style, {1, 2, 3}), "u v 3");
  const Symbols image("symbols(cyclic url(a.png) 'x')");
  ASSERT_EQ(image.status, GMARK_CSS_OK);
  ASSERT_EQ(image.style->symbol_count, 2u);
  EXPECT_TRUE(image.style->symbols[0].image);
  EXPECT_FALSE(image.style->symbols[0].string);
  EXPECT_EQ(Marker(image.style, 1), "{url(\"a.png\")} ");
  EXPECT_EQ(Gen(image.style, 2), "x");

  GMARK_CSS_Counter_Style * out = nullptr;
  EXPECT_EQ(gmark_css_counter_style_from_symbols(nullptr, nullptr, &out), GMARK_CSS_E_INVALID);
  GMARK_CSS_Value not_symbols{};
  not_symbols.kind = GMARK_CSS_VAL_FUNCTION;
  not_symbols.text.data = "symbols";
  not_symbols.text.length = 7;
  EXPECT_EQ(gmark_css_counter_style_from_symbols(&not_symbols, nullptr, &out), GMARK_CSS_E_INVALID) << "no symbol";
  EXPECT_EQ(gmark_css_counter_style_from_symbols(&not_symbols, nullptr, nullptr), GMARK_CSS_E_INVALID);
  not_symbols.text.data = "counter";
  EXPECT_EQ(gmark_css_counter_style_from_symbols(&not_symbols, nullptr, &out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(out, nullptr);
}

TEST(CssCounterText, ImagesStandWhereTheSymbolWould) {
  const Styles s(
      "@counter-style im { system: numeric; symbols: url(z.png) '1'; pad: 4 url(p.png); negative: url(m.png) url(n.png); suffix: url(s.png); prefix: 'p'; }"
      "@counter-style sy { system: symbolic; symbols: url(x.png); }");
  const std::string z = "{url(\"z.png\")}", p = "{url(\"p.png\")}", m = "{url(\"m.png\")}", n = "{url(\"n.png\")}";
  EXPECT_EQ(Gen(s["im"], 2), p + p + "1" + z);
  EXPECT_EQ(Gen(s["im"], -2), m + "1" + z + n) << "the sign's two images count toward the pad";
  EXPECT_EQ(Gen(s["im"], -1), m + p + "1" + n);
  EXPECT_EQ(Marker(s["im"], 0), "p" + p + p + p + z + "{url(\"s.png\")}");
  EXPECT_EQ(Gen(s["sy"], 2), "{url(\"x.png\")}{url(\"x.png\")}");
  EXPECT_EQ(Gen(s["sy"], 151), "151");
}

TEST(CssCounterText, AnAllocationFailureLeavesTheTextAsItWas) {
  const Styles s("@counter-style im { system: symbolic; symbols: url(x.png) 'abcdefghijklmnopqrstuvwxyz0123456789'; pad: 8 url(p.png); negative: '(' url(n.png); range: infinite infinite; }");
  struct Failing {
    long left = 0;
    long live = 0;
    GMARK_Allocator a{};
  } f;
  f.a.ctx = &f;
  f.a.malloc_fn = [](void * c, size_t n) -> void * {
    auto * a = static_cast<Failing *>(c);
    if (a->left-- <= 0) {
      return nullptr;
    }
    a->live++;
    return std::malloc(n ? n : 1);
  };
  f.a.calloc_fn = [](void * c, size_t n, size_t m) -> void * {
    auto * a = static_cast<Failing *>(c);
    if (a->left-- <= 0) {
      return nullptr;
    }
    a->live++;
    return std::calloc(n ? n : 1, m ? m : 1);
  };
  f.a.realloc_fn = [](void * c, void * q, size_t n) -> void * {
    auto * a = static_cast<Failing *>(c);
    if (a->left-- <= 0) {
      return nullptr;
    }
    a->live += q == nullptr;
    return std::realloc(q, n ? n : 1);
  };
  f.a.free_fn = [](void * c, void * q) {
    static_cast<Failing *>(c)->live -= q != nullptr;
    std::free(q);
  };
  for (const int64_t value : {int64_t{-4}, int64_t{4}, int64_t{-1}, int64_t{200}}) {
    bool done = false;
    long n = 0;
    for (; n < 200 && !done; n++) {
      GMARK_CSS_Counter_Text t;
      gmark_css_counter_text_init(&t, &f.a);
      f.left = 1;
      ASSERT_EQ(gmark_css_counter_text_append(&t, "kept ", 5), GMARK_CSS_OK);
      f.left = n;
      const GMARK_CSS_Status st = gmark_css_counter_style_generate(s["im"], value, nullptr, &t);
      if (st == GMARK_CSS_OK) {
        EXPECT_EQ(Flatten(t), "kept " + Gen(s["im"], value));
        done = true;
      }
      else {
        EXPECT_EQ(st, GMARK_CSS_E_OOM) << value << " " << n;
        EXPECT_EQ(Flatten(t), "kept ") << value << " " << n;
        EXPECT_EQ(t.length, 5u);
        EXPECT_EQ(t.image_count, 0u);
      }
      gmark_css_counter_text_release(&t);
      EXPECT_EQ(f.live, 0);
    }
    EXPECT_TRUE(done) << value;
  }
  // a zeroed text and each of the calls with nothing to give
  GMARK_CSS_Counter_Text t;
  gmark_css_counter_text_init(&t, &f.a);
  f.left = 0;
  EXPECT_EQ(gmark_css_counter_style_generate(nullptr, 1, nullptr, &t), GMARK_CSS_E_OOM);
  EXPECT_EQ(gmark_css_counter_style_append_prefix(nullptr, &t), GMARK_CSS_E_OOM);
  EXPECT_EQ(gmark_css_counter_style_append_suffix(nullptr, &t), GMARK_CSS_E_OOM);
  EXPECT_EQ(gmark_css_counter_text_append(&t, "x", 1), GMARK_CSS_E_OOM);
  EXPECT_EQ(t.data, nullptr);
  gmark_css_counter_text_release(&t);
  EXPECT_EQ(f.live, 0);
  // symbols()
  GMARK_CSS_Property_Value pv;
  const std::string name = "list-style-type", value = "symbols(cyclic url(a.png) 'x')";
  ASSERT_EQ(gmark_css_parse_property_text(R(), name.data(), name.size(), value.data(), value.size(), nullptr, &pv), GMARK_CSS_OK);
  bool done = false;
  for (long n = 0; n < 200 && !done; n++) {
    GMARK_CSS_Counter_Style * style = nullptr;
    f.left = n;
    const GMARK_CSS_Status st = gmark_css_counter_style_from_symbols(gmark_css_value_set_root(pv.set), &f.a, &style);
    if (st == GMARK_CSS_OK) {
      done = true;
    }
    else {
      EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
      EXPECT_EQ(style, nullptr);
    }
    f.left = 1000;
    gmark_css_counter_style_free(style);
    EXPECT_EQ(f.live, 0) << n;
  }
  EXPECT_TRUE(done);
  gmark_css_property_value_free(&pv);
}
