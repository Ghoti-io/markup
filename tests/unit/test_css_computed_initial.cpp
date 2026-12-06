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
 * Whether the computed value of a property is its computed initial value (gmark_css_computed_is_initial_status()).
 *
 * The sweeps run over every property of the pin, and each one holds a denominator: the properties are counted by what they are (a longhand with a
 * value, an alias, a shorthand, the custom property pattern, a property with no value), the count has to be the registry's, and a property the
 * sweep could not exercise is on a list that says why, which the test also holds to be exactly the properties that cannot be exercised. A property added
 * to the registry that nothing here reaches is a failure that names it.
 *
 *  - An unstyled element has every property at its initial value, in several contexts (a root, a child of a flex container, another writing mode, another
 *    font size, the dark scheme, an absolutely positioned box), and so does one that declares the initial value or `initial`.
 *  - A differential over every longhand: a declaration of one candidate value (values of every kind, and the keywords the property's own grammar names)
 *    makes the property initial exactly when the computed value of an unstyled element is the one the declaration computed to.
 *  - A table of values of each kind (an `em` length, a percentage, a calculation, a keyword, a color, `currentcolor`, a list, a number, a string, a url,
 *    a font family list, a transform, ...), each as a value that is not initial and as a spelling of the initial value that is.
 *  - What depends on the context: an `em` initial, `medium`, blockification, `legacy`, the color scheme, the pseudo-elements' `content`, the overflow pair.
 *  - The statuses, the bool form, that a style is not written, and allocation failure.
 */

#include <cstring>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "../css_compute_test_support.h"
#include "../cssom_computed_test_support.h"
#include "../tree_test_support.h"

using namespace cmp;

namespace {

enum Kind { SHORTHAND, CUSTOM, ALIAS, LONGHAND, SHORTHAND_ALIAS };

struct Row {
  GMARK_CSS_Property_Id id = 0;
  std::string name;
  std::string grammar;
  bool inherited = false;
  Kind kind = LONGHAND;
};

const std::vector<Row> & rows() {
  static const std::vector<Row> all = [] {
    std::vector<Row> out;
    const size_t n = gmark_css_registry_property_count(R());
    for (size_t i = 1; i <= n; i++) {
      GMARK_CSS_Property_Info info;
      EXPECT_TRUE(gmark_css_registry_property_info(R(), static_cast<GMARK_CSS_Property_Id>(i), &info));
      Row r;
      r.id = static_cast<GMARK_CSS_Property_Id>(i);
      r.name.assign(info.name, info.name_length);
      r.grammar = info.grammar ? info.grammar : "";
      r.inherited = info.inherited == GMARK_CSS_INHERIT_YES;
      r.kind = (info.flags & GMARK_CSS_PROP_CUSTOM) ? CUSTOM : (info.flags & GMARK_CSS_PROP_SHORTHAND) ? SHORTHAND : (info.flags & GMARK_CSS_PROP_ALIAS) ? ALIAS : LONGHAND;
      out.push_back(r);
    }
    for (Row & r : out) {   // an alias of a shorthand has no value, as the shorthand has none
      if (r.kind == ALIAS) {
        GMARK_CSS_Property_Info target;
        EXPECT_TRUE(gmark_css_registry_property_info(R(), gmark_css_registry_resolve_alias(R(), r.id), &target));
        r.kind = (target.flags & GMARK_CSS_PROP_SHORTHAND) ? SHORTHAND_ALIAS : ALIAS;
      }
    }
    return out;
  }();
  return all;
}

struct Answer {
  GMARK_CSS_Status status;
  bool initial;
};

Answer ask(const GMARK_CSS_Computed_Style * s, GMARK_CSS_Property_Id id) {
  Answer a{GMARK_CSS_E_INTERNAL, true};   // `true` is the poison: a status that is not OK must leave it alone
  a.status = gmark_css_computed_is_initial_status(s, id, &a.initial);
  return a;
}

/// The names a declaration list declares.
std::set<std::string> names_of(const std::string & decls) {
  std::set<std::string> out;
  size_t pos = 0;
  while (pos < decls.size()) {
    size_t semi = decls.find(';', pos);
    if (semi == std::string::npos) {
      semi = decls.size();
    }
    const std::string d = decls.substr(pos, semi - pos);
    pos = semi + 1;
    const size_t colon = d.find(':');
    if (colon != std::string::npos) {
      std::string n = d.substr(0, colon);
      while (!n.empty() && n.front() == ' ') {
        n.erase(n.begin());
      }
      out.insert(n);
    }
  }
  return out;
}

/// What a root style and a child of it say, and the count of each class of answer (the denominators).
struct Census {
  size_t longhands = 0, aliases = 0, shorthand_aliases = 0, shorthands = 0, customs = 0, no_value = 0, skipped = 0;
};

/// Every property of the registry asked of one style: an unstyled property is initial; a shorthand and the custom property pattern are INVALID; an alias answers as its
/// target; a property the style has no value for is UNSUPPORTED. `skip` are properties the context itself sets (and so are not asked).
Census sweep_unstyled(const std::string & label, const Style & s, const std::set<std::string> & skip) {
  Census c;
  std::map<GMARK_CSS_Property_Id, Answer> longhand_answer;
  for (const Row & r : rows()) {
    const GMARK_CSS_Value_Set * set = nullptr;
    const GMARK_CSS_Status has = gmark_css_computed_value(s.s, r.id, &set);
    const Answer a = ask(s.s, r.id);
    const std::string what = label + ": " + r.name;
    switch (r.kind) {
    case SHORTHAND:
    case SHORTHAND_ALIAS:
      (r.kind == SHORTHAND ? c.shorthands : c.shorthand_aliases)++;
      EXPECT_EQ(a.status, GMARK_CSS_E_INVALID) << what << " (a shorthand has no value)";
      EXPECT_TRUE(a.initial) << what << ": a status that is not OK leaves the answer alone";
      continue;
    case CUSTOM:
      c.customs++;
      EXPECT_EQ(a.status, GMARK_CSS_E_INVALID) << what << " (the custom property pattern)";
      continue;
    default:
      break;
    }
    if (has == GMARK_CSS_E_UNSUPPORTED) {
      c.no_value++;
      EXPECT_EQ(a.status, GMARK_CSS_E_UNSUPPORTED) << what;
      continue;
    }
    EXPECT_EQ(has, GMARK_CSS_OK) << what;
    if (r.kind == ALIAS) {
      c.aliases++;
    }
    else {
      c.longhands++;
    }
    if (skip.count(r.name)) {
      c.skipped++;
      continue;
    }
    EXPECT_EQ(a.status, GMARK_CSS_OK) << what;
    EXPECT_TRUE(a.initial) << what << " is not initial in an element that declares nothing about it (it is `" << s.value(r.name) << "`)";
    EXPECT_EQ(gmark_css_computed_is_initial(s.s, r.id), a.status == GMARK_CSS_OK && a.initial) << what << " (the bool form)";
  }
  EXPECT_EQ(c.longhands + c.aliases + c.shorthand_aliases + c.shorthands + c.customs + c.no_value, rows().size()) << label << ": every property is counted once";
  return c;
}

const GMARK_CSS_Environment kDefaultEnv = gmark_css_environment_default();

GMARK_CSS_Environment dark_env() {
  GMARK_CSS_Environment e = gmark_css_environment_default();
  e.color_scheme = GMARK_CSS_SCHEME_DARK;
  e.system_color_palette = true;
  e.default_font_size = 20.0;
  e.device_pixel_ratio = 2.0;
  return e;
}

struct Chain {
  Context ctx;
  Block parent_block, block;
  Style parent, style;
  Chain(const GMARK_CSS_Environment & env, const std::string & parent_decls, const std::string & decls, bool with_parent)
      : ctx(R(), &env), parent_block(R(), parent_decls), block(R(), decls) {
    EXPECT_EQ(ctx.status, GMARK_CSS_OK);
    EXPECT_TRUE(parent_block.rejected.empty()) << parent_decls;
    EXPECT_TRUE(block.rejected.empty()) << decls;
    if (with_parent) {
      parent.compute(ctx, &parent_block);
      EXPECT_EQ(parent.status, GMARK_CSS_OK);
    }
    style.compute(ctx, &block, with_parent ? &parent : nullptr);
    EXPECT_EQ(style.status, GMARK_CSS_OK) << style.result.name;
  }
};

TEST(CssComputedInitial, TheRegistryIsCountedByWhatEachPropertyIs) {
  size_t counts[5] = {0, 0, 0, 0, 0};
  for (const Row & r : rows()) {
    counts[r.kind]++;
  }
  EXPECT_EQ(counts[SHORTHAND] + counts[CUSTOM] + counts[ALIAS] + counts[LONGHAND] + counts[SHORTHAND_ALIAS], gmark_css_registry_property_count(R()));
  EXPECT_EQ(counts[CUSTOM], 1u) << "the custom property pattern is one entry";
  EXPECT_GT(counts[LONGHAND], 400u);
  EXPECT_GT(counts[SHORTHAND], 40u);
  EXPECT_GT(counts[ALIAS], 5u);
}

// ---- an unstyled element ---------------------------------------------------------------------------------------------

TEST(CssComputedInitial, ARootThatDeclaresNothingHasEveryPropertyAtItsInitialValue) {
  Chain c(kDefaultEnv, "", "", false);
  const Census n = sweep_unstyled("root", c.style, {});
  EXPECT_EQ(n.skipped, 0u);
  EXPECT_GT(n.longhands, 400u);
  EXPECT_GT(n.shorthands, 40u);
  EXPECT_EQ(n.customs, 1u);
  EXPECT_LT(n.no_value, 20u) << "the properties the library has no value for are few: " << n.no_value;
}

TEST(CssComputedInitial, ThePropertiesThatHaveNoValueAreTheOnesThatHaveNoInitialValueToo) {
  Chain c(kDefaultEnv, "", "", false);
  for (const Row & r : rows()) {
    if (r.kind == SHORTHAND || r.kind == SHORTHAND_ALIAS || r.kind == CUSTOM) {
      continue;
    }
    const GMARK_CSS_Value_Set * set = nullptr;
    const GMARK_CSS_Status has = gmark_css_computed_value(c.style.s, r.id, &set);
    const Answer a = ask(c.style.s, r.id);
    if (has == GMARK_CSS_E_UNSUPPORTED) {
      EXPECT_EQ(a.status, GMARK_CSS_E_UNSUPPORTED) << r.name;
    }
    else {
      EXPECT_EQ(a.status, GMARK_CSS_OK) << r.name << ": a property with a value has an initial value to compare it with";
    }
  }
}

struct Scene {
  const char * label;
  bool dark;
  const char * parent_decls;   // nullptr: a root
  const char * decls;
};

// Declarations of longhands only (a logical property's slot is shared with its physical one, a shorthand would set what the sweep asks about).
const Scene kContexts[] = {
    {"a child of a default parent", false, "", ""},
    {"another font size and another flow", false, nullptr,
     "font-size: 30px; line-height: 2; writing-mode: vertical-rl; direction: rtl; text-orientation: upright"},
    {"drawn borders and outlines", false, nullptr,
     "font-size: 7px; border-top-style: solid; border-left-style: dotted; border-bottom-style: double; border-right-style: groove; outline-style: solid; column-rule-style: solid; row-rule-style: dashed"},
    {"absolutely positioned and floated", false, nullptr, "position: absolute; float: left; font-size: 11px"},
    {"fixed", false, nullptr, "position: fixed"},
    {"a flex container", false, nullptr, "display: flex; font-size: 13px"},
    {"the dark scheme", true, nullptr, "color-scheme: dark; font-size: 9px"},
    {"the dark scheme, light-dark and system colors", true, nullptr, "color-scheme: light dark; caret-color: canvas"},
    {"a child of a flex container", false,
     "display: flex; justify-items: legacy right; direction: rtl; font-size: 30px; position: relative; text-align-all: right; color-scheme: dark; writing-mode: vertical-lr", ""},
    {"a child of a grid container, itself a grid", false, "display: grid; font-size: 14px; justify-items: legacy center", "display: grid"},
    {"a child of a container whose display is contents", false, "display: contents; font-size: 12px", ""},
    {"a child under a rtl, vertical, smaller parent", false, "direction: rtl; writing-mode: sideways-rl; font-size: 5px", "font-size: 5px"},
};

TEST(CssComputedInitial, ThePropertiesAnElementDoesNotSetAreInitialInEveryContext) {
  size_t contexts = 0;
  for (const Scene & k : kContexts) {
    const GMARK_CSS_Environment env = k.dark ? dark_env() : kDefaultEnv;
    Chain c(env, k.parent_decls ? k.parent_decls : "", k.decls, k.parent_decls != nullptr);
    ASSERT_NE(c.style.s, nullptr) << k.label;
    // what the context sets is not asked, and neither is an inherited property the parent set (the child has the parent's value)
    std::set<std::string> skip = names_of(k.decls);
    // a logical property shares its slot with the physical one that is declared (and the other way round): it has the declared value
    for (const std::string & n : std::set<std::string>(skip)) {
      GMARK_CSS_Property_Info info;
      if (!gmark_css_registry_property_info(R(), find(R(), n), &info) || !info.logical_group) {
        continue;
      }
      for (const Row & r : rows()) {
        GMARK_CSS_Property_Info other;
        if (gmark_css_registry_property_info(R(), r.id, &other) && other.logical_group && std::string(other.logical_group) == info.logical_group) {
          skip.insert(r.name);
        }
      }
    }
    if (k.parent_decls) {
      for (const std::string & n : names_of(k.parent_decls)) {
        for (const Row & r : rows()) {
          if (r.name == n && r.inherited) {
            skip.insert(n);
          }
        }
      }
    }
    const Census n = sweep_unstyled(k.label, c.style, skip);
    EXPECT_EQ(n.skipped, skip.size()) << k.label << ": every property that was left out is a longhand that the registry has";
    EXPECT_GT(n.longhands, 400u) << k.label;
    contexts++;
  }
  EXPECT_EQ(contexts, sizeof kContexts / sizeof *kContexts);
}

TEST(CssComputedInitial, AnInheritedPropertyThatTheParentLeftAloneIsInitialAndOneItSetIsNot) {
  Chain c(kDefaultEnv, "font-size: 30px; color: red; direction: rtl; visibility: hidden; font-weight: 700", "", true);
  for (const char * name : {"font-size", "color", "direction", "visibility", "font-weight"}) {
    const Answer a = ask(c.style.s, find(R(), name));
    EXPECT_EQ(a.status, GMARK_CSS_OK) << name;
    EXPECT_FALSE(a.initial) << name << " is the parent's, which is not initial";
  }
  for (const char * name : {"font-style", "cursor", "text-indent", "text-align-all", "line-height", "quotes", "orphans"}) {
    const Answer a = ask(c.style.s, find(R(), name));
    EXPECT_EQ(a.status, GMARK_CSS_OK) << name;
    EXPECT_TRUE(a.initial) << name;
  }
  // `initial` and `unset` on a property that is inherited
  Chain d(kDefaultEnv, "font-size: 30px; color: red", "font-size: initial; color: unset", true);
  EXPECT_TRUE(gmark_css_computed_is_initial(d.style.s, find(R(), "font-size"))) << "font-size: initial";
  EXPECT_FALSE(gmark_css_computed_is_initial(d.style.s, find(R(), "color"))) << "color: unset inherits red";
  Chain e(kDefaultEnv, "font-size: 30px; color: red", "font-size: inherit; color: inherit; font-size: initial", true);
  EXPECT_TRUE(gmark_css_computed_is_initial(e.style.s, find(R(), "font-size")));
}

// ---- the differential --------------------------------------------------------------------------------------------------

/// The identifiers in a grammar that are keywords: outside `<...>` and not the name of a function.
void keywords_of(const std::string & grammar, std::vector<std::string> & out, std::set<std::string> & seen) {
  std::string cleaned;
  int depth = 0;
  for (char ch : grammar) {
    if (ch == '<') {
      depth++;
    }
    else if (ch == '>') {
      depth = depth ? depth - 1 : 0;
    }
    else if (depth == 0) {
      cleaned += ch;
    }
  }
  size_t i = 0;
  while (i < cleaned.size()) {
    if (std::isalpha(static_cast<unsigned char>(cleaned[i])) || cleaned[i] == '-') {
      size_t j = i;
      while (j < cleaned.size() && (std::isalnum(static_cast<unsigned char>(cleaned[j])) || cleaned[j] == '-')) {
        j++;
      }
      const std::string word = cleaned.substr(i, j - i);
      const bool is_function = j < cleaned.size() && cleaned[j] == '(';
      if (!is_function && word.size() > 1 && word[0] != '-' && seen.insert(word).second) {
        out.push_back(word);
      }
      i = j;
    }
    else {
      i++;
    }
  }
}

/// The `<types>` a grammar names.
std::vector<std::string> types_of(const std::string & grammar) {
  std::vector<std::string> out;
  size_t i = 0;
  while ((i = grammar.find('<', i)) != std::string::npos) {
    size_t j = i + 1;
    while (j < grammar.size() && grammar[j] != '>' && grammar[j] != ' ' && grammar[j] != '[') {
      j++;
    }
    out.push_back(grammar.substr(i + 1, j - i - 1));
    i = j;
  }
  return out;
}

/// Candidate values of every kind, and the keywords of the property's grammar and of the types it names (followed through the pin's own types).
std::vector<std::string> candidates(const Row & r) {
  std::vector<std::string> out = {
      "initial", "unset", "inherit", "0", "1", "2", "-1", "0.5", "5px", "2em", "10%", "50%", "0px", "0%", "calc(1px + 2%)", "calc(2px + 3px)", "calc(1px - 1px)", "calc(10% + 0px)",
      "auto", "none", "normal", "red", "currentcolor", "transparent", "rgb(0 0 0 / 0)", "1s", "0s", "45deg", "0deg", "1fr", "url(a.png)", "\"s\"", "thin", "medium", "thick", "bold",
      "italic", "solid", "block", "flex", "left", "center", "hidden", "10px 20px", "1px 2px 3px 4px", "red blue", "linear-gradient(red, blue)", "translate(1px, 2px)", "rotate(10deg)",
      "1 / 2", "a", "--a", "all", "baseline", "1px solid red", "serif", "Arial, serif", "0 0", "0% 0%", "100%", "auto auto", "span 2", "1px 1px red", "blur(1px)", "path(\"M0 0L1 1\")",
      "circle(10px)", "inset(1px)", "scale(2)", "oklch(50% 0.1 20)", "light-dark(red, blue)", "color-mix(in srgb, red, blue)", "attr(x)", "min(1px, 2px)", "none, none", "1 2", "1px, 2px", "rect(1px 2px 3px 4px)",
      "\"liga\" 0", "\"wght\" 400", "x \"s\"", "x content()", "#id", "param(--a, 1)", "x, y", "x y", "x 1", "1 x", "x y z", "stretch round", "repeat-x", "x element", "--a none", "param(--a)"};
  std::set<std::string> seen(out.begin(), out.end());
  std::vector<std::string> words;
  std::set<std::string> visited;
  std::vector<std::string> queue = {r.grammar};
  for (size_t at = 0; at < queue.size() && visited.size() < 120; at++) {
    keywords_of(queue[at], words, seen);
    for (const std::string & t : types_of(queue[at])) {
      if (!visited.insert(t).second) {
        continue;
      }
      if (t.size() > 2 && t.front() == '\'' && t.back() == '\'') {   // `<'mix-blend-mode'>`: the grammar of another property
        GMARK_CSS_Property_Info pi;
        const GMARK_CSS_Property_Id other = find(R(), t.substr(1, t.size() - 2));
        if (other && gmark_css_registry_property_info(R(), other, &pi) && pi.grammar) {
          queue.push_back(pi.grammar);
        }
        continue;
      }
      GMARK_CSS_Type_Info info;
      if (gmark_css_registry_find_type(t.data(), t.size(), r.id, &info) && info.grammar && !(info.flags & GMARK_CSS_TYPE_NATIVE)) {
        queue.push_back(info.grammar);
      }
    }
  }
  if (words.size() > 80) {
    words.resize(80);
  }
  out.insert(out.end(), words.begin(), words.end());
  return out;
}

struct Differential {
  size_t checked = 0;       // declarations whose answer was held to the oracle
  size_t equal = 0;         // ... of which the property computed to what an unstyled element has (the answer must be true)
  size_t different = 0;     // ... of which it did not (the answer must be false)
  std::set<std::string> never_different;   // longhands for which no candidate computed to something else
  std::set<std::string> never_valid;       // longhands for which no candidate was a valid declaration
};

Differential run_differential(const GMARK_CSS_Environment & env) {
  Differential d;
  Context ctx(R(), &env);
  EXPECT_EQ(ctx.status, GMARK_CSS_OK);
  Style plain;
  plain.compute(ctx, nullptr);
  EXPECT_EQ(plain.status, GMARK_CSS_OK);
  for (const Row & r : rows()) {
    if (r.kind != LONGHAND) {
      continue;
    }
    if (plain.value(r.name) == "<unsupported>") {
      continue;
    }
    const std::string unstyled = plain.value(r.name);
    bool any_valid = false, any_different = false;
    for (const std::string & value : candidates(r)) {
      Block b(R(), r.name + ": " + value);
      if (!b.rejected.empty()) {
        continue;
      }
      Style s;
      s.compute(ctx, &b);
      if (s.status != GMARK_CSS_OK) {
        continue;
      }
      any_valid = true;
      const std::string got = s.value(r.name);
      const bool same = got == unstyled;
      const Answer a = ask(s.s, r.id);
      EXPECT_EQ(a.status, GMARK_CSS_OK) << r.name << ": " << value;
      EXPECT_EQ(a.initial, same) << r.name << ": " << value << " computes to `" << got << "`, an unstyled element has `" << unstyled << "`";
      d.checked++;
      if (same) {
        d.equal++;
      }
      else {
        d.different++;
        any_different = true;
      }
    }
    if (!any_valid) {
      d.never_valid.insert(r.name);
    }
    if (!any_different) {
      d.never_different.insert(r.name);
    }
  }
  return d;
}

TEST(CssComputedInitial, EveryLonghandAgreesWithAnUnstyledElementOverCandidatesOfEveryKind) {
  const Differential d = run_differential(kDefaultEnv);
  EXPECT_GT(d.checked, 5000u);
  EXPECT_GT(d.equal, 1500u) << "the initial value written in other ways (initial, unset, inherit, an equal value) is a large part of the sweep";
  EXPECT_GT(d.different, 3000u);
  // The longhands that no candidate made different from the unstyled element are listed with the reason. The list is held both ways: a property added to the registry that
  // nothing here reaches is a failure, and so is a listed one that a candidate now reaches.
  // `overlay: auto` computes to `none` unless the element is in the top layer, and the element of this style is not: no value of it is anything but `none` (css_computed.h, GMARK_CSS_ALGO_OVERLAY).
  const std::set<std::string> kNeverDifferent = {"overlay"};
  EXPECT_EQ(d.never_valid, std::set<std::string>{}) << "a longhand for which no candidate was a valid declaration";
  EXPECT_EQ(d.never_different, kNeverDifferent) << "a longhand for which no candidate computed to anything but its unstyled value";
}

TEST(CssComputedInitial, TheDifferentialHoldsInTheDarkSchemeAtAnotherDefaultFontSize) {
  const GMARK_CSS_Environment env = dark_env();
  const Differential d = run_differential(env);
  EXPECT_GT(d.checked, 5000u);
  EXPECT_EQ(d.never_valid, std::set<std::string>{});
}


// ---- values of every kind ------------------------------------------------------------------------------------------------

struct Case {
  const char * kind;
  const char * parent;     // declarations of the parent (nullptr: the element is a root)
  const char * decls;      // declarations of the element
  const char * property;   // the property that is asked
  bool initial;            // the answer
};

// Each row is one declaration and the answer for the property it sets, as a value that is not the initial value (false) or as a spelling of it (true). The answers are the
// ones the computed values give: the library keeps a percentage a percentage, a keyword the keyword, and a calculation that has a percentage in it a calculation.
const Case kCases[] = {
    // lengths: absolute, font-relative and the zero
    {"px length", nullptr, "margin-top: 1px", "margin-top", false},
    {"zero", nullptr, "margin-top: 0", "margin-top", true},
    {"zero px", nullptr, "margin-top: 0px", "margin-top", true},
    {"zero em", nullptr, "font-size: 10px; text-indent: 0em", "text-indent", true},
    {"em length", nullptr, "font-size: 10px; width: 2em", "width", false},
    {"an em length that comes to the initial medium (3px)", nullptr, "font-size: 10px; border-top-style: solid; border-top-width: 0.3em", "border-top-width", true},
    {"an em length that does not (3px)", nullptr, "font-size: 10px; border-top-style: solid; border-top-width: 0.4em", "border-top-width", false},
    {"an inherited em", "font-size: 10px", "margin-top: 3em", "margin-top", false},
    {"a unit that is absolute: 1in is 96px", nullptr, "width: 1in", "width", false},
    {"a viewport unit", nullptr, "width: 10vw", "width", false},
    // percentages: kept as percentages
    {"percentage", nullptr, "width: 50%", "width", false},
    {"100%", nullptr, "width: 100%", "width", false},
    {"a percentage is not the zero length", nullptr, "margin-top: 0%", "margin-top", false},
    {"font-size 100% of the default", nullptr, "font-size: 100%", "font-size", true},
    {"font-size 50%", nullptr, "font-size: 50%", "font-size", false},
    // calculations
    {"calc with a percentage", nullptr, "width: calc(10px + 5%)", "width", false},
    {"calc that comes to the zero length", nullptr, "margin-top: calc(1px - 1px)", "margin-top", true},
    {"calc with em that comes to it", nullptr, "font-size: 10px; margin-top: calc(2em - 20px)", "margin-top", true},
    {"calc that comes to something else", nullptr, "margin-top: calc(1px + 1px)", "margin-top", false},
    {"calc of a number", nullptr, "opacity: calc(1 / 2)", "opacity", false},
    {"calc of a number that comes to the initial", nullptr, "opacity: calc(0.5 + 0.5)", "opacity", true},
    {"a calc that is kept (a percentage and a length)", nullptr, "margin-top: calc(1px + 1%)", "margin-top", false},
    {"a calc that is kept, and is not its initial value even where it is zero", nullptr, "margin-top: calc(0px + 0%)", "margin-top", false},
    {"min() that comes to the initial", nullptr, "margin-top: min(0px, 1px)", "margin-top", true},
    {"a calc through var()", nullptr, "--z: 0px; margin-top: calc(var(--z) + 0px)", "margin-top", true},
    {"var() of a length", nullptr, "--x: 5px; width: var(--x)", "width", false},
    {"var() of the initial", nullptr, "--x: auto; width: var(--x)", "width", true},
    {"var() of something invalid at computed-value time is unset", nullptr, "width: var(--missing)", "width", true},
    // keywords
    {"keyword", nullptr, "position: relative", "position", false},
    {"keyword that is the initial", nullptr, "position: static", "position", true},
    {"visibility", nullptr, "visibility: hidden", "visibility", false},
    {"visibility visible", nullptr, "visibility: visible", "visibility", true},
    {"a keyword in uppercase", nullptr, "position: STATIC", "position", true},
    {"a keyword the initial `auto`", nullptr, "top: auto", "top", true},
    {"a length for the same property", nullptr, "top: 0px", "top", false},
    {"max-width none", nullptr, "max-width: none", "max-width", true},
    {"min-width auto", nullptr, "min-width: auto", "min-width", true},
    {"min-width 0", nullptr, "min-width: 0px", "min-width", false},
    {"column-gap normal", nullptr, "column-gap: normal", "column-gap", true},
    {"column-gap 0 is not normal", nullptr, "column-gap: 0px", "column-gap", false},
    {"line-height normal", nullptr, "line-height: normal", "line-height", true},
    {"line-height a number", nullptr, "line-height: 1.2", "line-height", false},
    {"word-spacing normal is 0px", nullptr, "word-spacing: 0px", "word-spacing", true},
    {"letter-spacing 0 is normal", nullptr, "letter-spacing: 0px", "letter-spacing", true},
    {"letter-spacing 1px", nullptr, "letter-spacing: 1px", "letter-spacing", false},
    {"overflow-x", nullptr, "overflow-x: hidden", "overflow-x", false},
    {"container-type", nullptr, "container-type: size", "container-type", false},
    {"aspect-ratio", nullptr, "aspect-ratio: 1 / 1", "aspect-ratio", false},
    {"aspect-ratio auto", nullptr, "aspect-ratio: auto", "aspect-ratio", true},
    // colors
    {"transparent", nullptr, "background-color: transparent", "background-color", true},
    {"transparent black written as a function", nullptr, "background-color: rgb(0 0 0 / 0)", "background-color", true},
    {"transparent black with another color", nullptr, "background-color: rgb(1 0 0 / 0)", "background-color", false},
    {"a color", nullptr, "background-color: red", "background-color", false},
    {"currentcolor", nullptr, "border-top-color: currentcolor", "border-top-color", true},
    {"a color for it", nullptr, "border-top-color: red", "border-top-color", false},
    {"the color of text", nullptr, "color: red", "color", false},
    {"the color of text as the initial keyword", nullptr, "color: canvastext", "color", true},
    {"currentcolor as the color of text is not the initial color", nullptr, "color: currentcolor", "color", false},
    {"currentcolor is not the initial outline color", nullptr, "outline-color: currentcolor", "outline-color", false},
    {"the initial outline color", nullptr, "outline-color: auto", "outline-color", true},
    {"a mix", nullptr, "background-color: color-mix(in srgb, red, blue)", "background-color", false},
    {"light-dark that is the initial color", nullptr, "color: light-dark(canvastext, white)", "color", true},
    {"light-dark that is not", nullptr, "color: light-dark(red, white)", "color", false},
    // lists
    {"list of one that is the initial", nullptr, "transition-property: all", "transition-property", true},
    {"list of two", nullptr, "transition-property: opacity, color", "transition-property", false},
    {"list of `none`, twice", nullptr, "background-image: none, none", "background-image", false},
    {"list: the initial", nullptr, "background-image: none", "background-image", true},
    {"list: a gradient", nullptr, "background-image: linear-gradient(red, blue)", "background-image", false},
    {"list of two timing functions", nullptr, "transition-timing-function: ease, linear", "transition-timing-function", false},
    {"the initial timing function", nullptr, "transition-timing-function: ease", "transition-timing-function", true},
    {"will-change", nullptr, "will-change: opacity, transform", "will-change", false},
    {"a pair of positions that is the initial", nullptr, "background-position: 0% 0%", "background-position-x", true},
    {"a position as keywords, that is the initial", nullptr, "background-position: left top", "background-position-y", true},
    {"a position that is not", nullptr, "background-position: 10px 5px", "background-position-x", false},
    {"a position that is center", nullptr, "background-position: center", "background-position-y", false},
    {"a repeat pair that is the initial", nullptr, "background-repeat: repeat repeat", "background-repeat", true},
    {"repeat-x", nullptr, "background-repeat: repeat-x", "background-repeat", false},
    // numbers and integers
    {"number", nullptr, "opacity: 0.5", "opacity", false},
    {"number 1", nullptr, "opacity: 1", "opacity", true},
    {"number 1.0", nullptr, "opacity: 1.0", "opacity", true},
    {"number as a percentage", nullptr, "opacity: 100%", "opacity", true},
    {"number clamped to the initial", nullptr, "opacity: 7", "opacity", true},
    {"flex-grow 0", nullptr, "flex-grow: 0", "flex-grow", true},
    {"flex-shrink 2", nullptr, "flex-shrink: 2", "flex-shrink", false},
    {"integer", nullptr, "order: 3", "order", false},
    {"integer 0", nullptr, "order: 0", "order", true},
    {"z-index", nullptr, "z-index: 0", "z-index", false},
    {"z-index auto", nullptr, "z-index: auto", "z-index", true},
    // strings and identifiers
    {"string", nullptr, "content: \"x\"", "content", false},
    {"content normal", nullptr, "content: normal", "content", true},
    {"content none", nullptr, "content: none", "content", false},
    {"quotes", nullptr, "quotes: \"a\" \"b\"", "quotes", false},
    {"quotes auto", nullptr, "quotes: auto", "quotes", true},
    {"list-style-type string", nullptr, "list-style-type: \"x\"", "list-style-type", false},
    {"list-style-type disc", nullptr, "list-style-type: disc", "list-style-type", true},
    {"an identifier", nullptr, "animation-name: foo", "animation-name", false},
    {"animation-name none", nullptr, "animation-name: none", "animation-name", true},
    // urls
    {"url", nullptr, "list-style-image: url(a.png)", "list-style-image", false},
    {"list-style-image none", nullptr, "list-style-image: none", "list-style-image", true},
    {"cursor with a url", nullptr, "cursor: url(a.png), auto", "cursor", false},
    {"cursor auto", nullptr, "cursor: auto", "cursor", true},
    {"a url in a list of images", nullptr, "background-image: url(a.png)", "background-image", false},
    // fonts
    {"the font family that is the initial", nullptr, "font-family: serif", "font-family", true},
    {"a font family list", nullptr, "font-family: Arial, serif", "font-family", false},
    {"a font family list of the same name twice", nullptr, "font-family: serif, serif", "font-family", false},
    {"a quoted family", nullptr, "font-family: \"Times New Roman\"", "font-family", false},
    {"font-size medium", nullptr, "font-size: medium", "font-size", true},
    {"font-size 16px", nullptr, "font-size: 16px", "font-size", true},
    {"font-size 1em at the root is the default size", nullptr, "font-size: 1em", "font-size", true},
    {"font-size 12pt is 16px", nullptr, "font-size: 12pt", "font-size", true},
    {"font-size larger", nullptr, "font-size: larger", "font-size", false},
    {"font-size 17px", nullptr, "font-size: 17px", "font-size", false},
    {"font-weight normal is 400", nullptr, "font-weight: normal", "font-weight", true},
    {"font-weight 400", nullptr, "font-weight: 400", "font-weight", true},
    {"font-weight bold", nullptr, "font-weight: bold", "font-weight", false},
    {"font-weight bolder at the root", nullptr, "font-weight: bolder", "font-weight", false},
    {"font-style oblique", nullptr, "font-style: oblique", "font-style", false},
    {"font-stretch 100%", nullptr, "font-stretch: 100%", "font-width", true},
    {"font-stretch condensed", nullptr, "font-stretch: condensed", "font-width", false},
    {"font-feature-settings", nullptr, "font-feature-settings: \"liga\" 0", "font-feature-settings", false},
    // times, angles and the units that are normalized
    {"time zero", nullptr, "transition-duration: 0s", "transition-duration", true},
    {"time zero in ms", nullptr, "transition-duration: 0ms", "transition-duration", true},
    {"time 1s", nullptr, "transition-duration: 1s", "transition-duration", false},
    {"time 1000ms is 1s", nullptr, "transition-delay: 1000ms", "transition-delay", false},
    {"an angle", nullptr, "rotate: 90deg", "rotate", false},
    // transforms and shapes
    {"transform none", nullptr, "transform: none", "transform", true},
    {"transform", nullptr, "transform: translate(0px)", "transform", false},
    {"transform rotate zero", nullptr, "transform: rotate(0deg)", "transform", false},
    {"translate none", nullptr, "translate: none", "translate", true},
    {"translate", nullptr, "translate: 1px 2px", "translate", false},
    {"scale none", nullptr, "scale: none", "scale", true},
    {"scale", nullptr, "scale: 2", "scale", false},
    {"transform-origin 50% 50%", nullptr, "transform-origin: center", "transform-origin", true},
    {"transform-origin", nullptr, "transform-origin: left top", "transform-origin", false},
    {"filter none", nullptr, "filter: none", "filter", true},
    {"filter", nullptr, "filter: blur(1px)", "filter", false},
    {"clip-path", nullptr, "clip-path: circle(10px)", "clip-path", false},
    {"clip-path none", nullptr, "clip-path: none", "clip-path", true},
    {"text-shadow none", nullptr, "text-shadow: none", "text-shadow", true},
    {"text-shadow", nullptr, "text-shadow: 1px 1px", "text-shadow", false},
    {"box-shadow-color", nullptr, "box-shadow-color: red", "box-shadow-color", false},
    {"box-shadow-blur", nullptr, "box-shadow-blur: 0px", "box-shadow-blur", true},
    {"grid-template-columns none", nullptr, "grid-template-columns: none", "grid-template-columns", true},
    {"grid-template-columns", nullptr, "grid-template-columns: 1fr", "grid-template-columns", false},
    {"grid-auto-flow", nullptr, "grid-auto-flow: row", "grid-auto-flow", true},
    {"mask-image none", nullptr, "mask-image: none", "mask-image", true},
    // text and decoration
    {"text-decoration-line", nullptr, "text-decoration-line: underline", "text-decoration-line", false},
    {"text-decoration-color currentcolor", nullptr, "text-decoration-color: currentcolor", "text-decoration-color", true},
    {"text-align start", nullptr, "text-align: start", "text-align-all", true},
    {"text-align center", nullptr, "text-align: center", "text-align-all", false},
    {"white-space", nullptr, "white-space: pre", "white-space-collapse", false},
    // logical properties and aliases
    {"logical margin", nullptr, "margin-inline-start: 5px", "margin-inline-start", false},
    {"logical margin that is the initial", nullptr, "margin-inline-start: 0px", "margin-inline-start", true},
    {"the physical one that shares the slot", nullptr, "margin-inline-start: 5px", "margin-left", false},
    {"a physical margin and the logical one it shares", nullptr, "margin-left: 5px", "margin-inline-start", false},
    {"a vertical flow maps the logical property to another slot", nullptr, "writing-mode: vertical-rl; margin-block-start: 5px", "margin-right", false},
    {"inset-inline-start auto", nullptr, "inset-inline-start: auto", "inset-inline-start", true},
    {"an alias that is the initial", nullptr, "overflow-wrap: normal", "word-wrap", true},
    {"an alias", nullptr, "overflow-wrap: anywhere", "word-wrap", false},
    // CSS-wide keywords
    {"initial", nullptr, "width: initial", "width", true},
    {"initial on an inherited property", "color: red", "color: initial", "color", true},
    {"inherit of the initial", "margin-top: 0", "margin-top: inherit", "margin-top", true},
    {"inherit of a value that is not", "margin-top: 5px", "margin-top: inherit", "margin-top", false},
    {"unset of an inherited property", "color: red", "color: unset", "color", false},
    {"unset of a property that is not inherited", "margin-top: 5px", "margin-top: unset", "margin-top", true},
    {"a declaration that is last", nullptr, "margin-top: 5px; margin-top: initial", "margin-top", true},
    {"a declaration that was not last", nullptr, "margin-top: initial; margin-top: 5px", "margin-top", false},
    {"all: initial", "font-size: 30px; color: red", "all: initial", "font-size", true},
    {"all: initial and the color", "font-size: 30px; color: red", "all: initial", "color", true},
    {"all: unset keeps the inherited color", "font-size: 30px; color: red", "all: unset", "color", false},
    {"all: initial, then a declaration", "font-size: 30px; color: red", "all: initial; color: blue", "color", false},
};

TEST(CssComputedInitial, AValueOfEachKindIsInitialOnlyWhenItComesToTheInitialValue) {
  size_t trues = 0, falses = 0;
  Context ctx(R());
  for (const Case & c : kCases) {
    Block pb(R(), c.parent ? c.parent : ""), b(R(), c.decls);
    ASSERT_TRUE(pb.rejected.empty()) << c.kind;
    ASSERT_TRUE(b.rejected.empty()) << c.kind << ": " << c.decls << " (" << (b.rejected.empty() ? "" : b.rejected[0]) << ")";
    Style parent, s;
    if (c.parent) {
      parent.compute(ctx, &pb);
      ASSERT_EQ(parent.status, GMARK_CSS_OK) << c.kind;
    }
    s.compute(ctx, &b, c.parent ? &parent : nullptr);
    ASSERT_EQ(s.status, GMARK_CSS_OK) << c.kind << ": " << s.result.name;
    const Answer a = ask(s.s, find(R(), c.property));
    EXPECT_EQ(a.status, GMARK_CSS_OK) << c.kind << ": " << c.decls << " (" << c.property << ")";
    EXPECT_EQ(a.initial, c.initial) << c.kind << ": " << c.decls << " (" << c.property << " is `" << s.value(c.property) << "`)";
    (c.initial ? trues : falses)++;
  }
  EXPECT_GT(trues, 40u);
  EXPECT_GT(falses, 60u);
}

TEST(CssComputedInitial, AllInitialMakesEveryPropertyInitialInAChildOfAnythingButTheTwoThatAllSpares) {
  Chain c(kDefaultEnv, "font-size: 30px; color: red; display: flex; writing-mode: vertical-rl; visibility: hidden; font-weight: 800; justify-items: legacy right", "all: initial", true);
  const Census n = sweep_unstyled("all: initial", c.style, {});
  EXPECT_GT(n.longhands, 400u);
  EXPECT_EQ(n.skipped, 0u);
  // direction and unicode-bidi are the two that `all` leaves alone: the parent's direction is inherited, and the element's own unicode-bidi stands
  Chain d(kDefaultEnv, "direction: rtl", "unicode-bidi: embed; all: initial", true);
  EXPECT_FALSE(gmark_css_computed_is_initial(d.style.s, find(R(), "direction"))) << "inherited: all does not set it";
  EXPECT_FALSE(gmark_css_computed_is_initial(d.style.s, find(R(), "unicode-bidi")));
  EXPECT_TRUE(gmark_css_computed_is_initial(d.style.s, find(R(), "color")));
}

// ---- what depends on the context -----------------------------------------------------------------------------------------

bool initial_of(const GMARK_CSS_Environment & env, const char * parent_decls, const char * decls, const char * property) {
  Chain c(env, parent_decls ? parent_decls : "", decls, parent_decls != nullptr);
  const Answer a = ask(c.style.s, find(R(), property));
  EXPECT_EQ(a.status, GMARK_CSS_OK) << decls << " (" << property << ")";
  return a.status == GMARK_CSS_OK && a.initial;
}

TEST(CssComputedInitial, MediumIsTheDefaultFontSizeOfTheEnvironment) {
  const GMARK_CSS_Environment env = dark_env();   // 20px
  EXPECT_TRUE(initial_of(env, nullptr, "font-size: medium", "font-size"));
  EXPECT_TRUE(initial_of(env, nullptr, "font-size: 20px", "font-size"));
  EXPECT_TRUE(initial_of(env, nullptr, "", "font-size"));
  EXPECT_FALSE(initial_of(env, nullptr, "font-size: 16px", "font-size"));
  EXPECT_FALSE(initial_of(kDefaultEnv, nullptr, "font-size: 20px", "font-size"));
  EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, "font-size: 16px", "font-size"));
  EXPECT_TRUE(initial_of(env, "font-size: 40px", "font-size: initial", "font-size"));
  EXPECT_TRUE(initial_of(env, "font-size: 40px", "font-size: medium", "font-size"));
  EXPECT_FALSE(initial_of(env, "font-size: 40px", "", "font-size"));
  EXPECT_TRUE(initial_of(env, "font-size: 40px", "font-size: 20px", "font-size"));
}

TEST(CssComputedInitial, TheMediumBorderWidthIsThreePixelsWhateverTheBorderStyleIs) {
  for (const char * decls : {"", "border-top-style: none", "border-top-style: solid", "border-top-style: hidden; border-top-width: 3px", "border-top-style: none; border-top-width: medium"}) {
    EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, decls, "border-top-width")) << decls;
  }
  for (const char * decls : {"border-top-style: solid; border-top-width: 2px", "border-top-style: none; border-top-width: thick", "border-top-width: thin"}) {
    EXPECT_FALSE(initial_of(kDefaultEnv, nullptr, decls, "border-top-width")) << decls;
  }
}

TEST(CssComputedInitial, TheDisplayThatBlockificationMakesIsTheInitialValueOfTheElement) {
  // a root: `inline` computes to `block`
  EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, "display: inline", "display"));
  EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, "display: block", "display"));
  EXPECT_FALSE(initial_of(kDefaultEnv, nullptr, "display: flex", "display"));
  EXPECT_FALSE(initial_of(kDefaultEnv, nullptr, "display: none", "display"));
  // a child of an element that is not a container: `inline`
  EXPECT_TRUE(initial_of(kDefaultEnv, "", "display: inline", "display"));
  EXPECT_FALSE(initial_of(kDefaultEnv, "", "display: block", "display"));
  EXPECT_TRUE(initial_of(kDefaultEnv, "display: block", "", "display"));
  // a box that is absolutely positioned or floated is blockified
  EXPECT_TRUE(initial_of(kDefaultEnv, "", "position: absolute; display: block", "display"));
  EXPECT_TRUE(initial_of(kDefaultEnv, "", "position: absolute; display: inline", "display"));
  EXPECT_TRUE(initial_of(kDefaultEnv, "", "position: fixed; display: inline-block", "display"));
  EXPECT_FALSE(initial_of(kDefaultEnv, "", "position: absolute; display: flex", "display"));
  EXPECT_TRUE(initial_of(kDefaultEnv, "", "float: left; display: inline", "display"));
  EXPECT_FALSE(initial_of(kDefaultEnv, "", "position: relative; display: block", "display"));
  // an item of a flex or grid container
  for (const char * container : {"display: flex", "display: inline-flex", "display: grid", "display: inline-grid"}) {
    EXPECT_TRUE(initial_of(kDefaultEnv, container, "display: block", "display")) << container;
    EXPECT_TRUE(initial_of(kDefaultEnv, container, "display: inline", "display")) << container;
    EXPECT_TRUE(initial_of(kDefaultEnv, container, "", "display")) << container;
    EXPECT_FALSE(initial_of(kDefaultEnv, container, "display: flex", "display")) << container;
  }
  // a style that was asked about is not changed by it: a child of a flex container that is itself one is still blockified
  Chain c(kDefaultEnv, "display: flex", "display: inline-flex", true);
  const std::string before = c.style.dump();
  EXPECT_FALSE(gmark_css_computed_is_initial(c.style.s, find(R(), "display")));
  EXPECT_EQ(c.style.dump(), before);
  Block gb(R(), "display: inline");
  Style grandchild;
  grandchild.compute(c.ctx, &gb, &c.style);
  EXPECT_EQ(grandchild.value("display"), "block") << "the style asked about still says that its children are items";
  EXPECT_TRUE(gmark_css_computed_is_initial(grandchild.s, find(R(), "display")));
}

TEST(CssComputedInitial, ADisplayContentsBoxPassesItsContainersItemsOn) {
  Context ctx(R());
  Block gp(R(), "display: flex"), p(R(), "display: contents"), ch(R(), "display: inline"), plain(R(), "");
  Style grandparent, parent, child, other;
  grandparent.compute(ctx, &gp);
  parent.compute(ctx, &p, &grandparent);
  child.compute(ctx, &ch, &parent);
  EXPECT_EQ(child.value("display"), "block");
  EXPECT_TRUE(gmark_css_computed_is_initial(child.s, find(R(), "display"))) << "the child of a contents box under a flex container is an item";
  other.compute(ctx, &plain, &parent);
  EXPECT_TRUE(gmark_css_computed_is_initial(other.s, find(R(), "display")));
  Block nb(R(), "display: block");
  Style notflex, under;
  notflex.compute(ctx, &nb);
  Block cb(R(), "display: contents");
  Style contents;
  contents.compute(ctx, &cb, &notflex);
  Block ib(R(), "display: inline");
  under.compute(ctx, &ib, &contents);
  EXPECT_EQ(under.value("display"), "inline");
  EXPECT_TRUE(gmark_css_computed_is_initial(under.s, find(R(), "display")));
}

TEST(CssComputedInitial, LegacyIsTheInheritedAlignmentOnlyWhenTheParentHasOne) {
  const char * ji = "justify-items";
  EXPECT_TRUE(initial_of(kDefaultEnv, "justify-items: legacy right", "", ji));
  EXPECT_TRUE(initial_of(kDefaultEnv, "justify-items: legacy right", "justify-items: legacy", ji));
  EXPECT_TRUE(initial_of(kDefaultEnv, "justify-items: legacy right", "justify-items: initial", ji));
  EXPECT_TRUE(initial_of(kDefaultEnv, "justify-items: legacy right", "justify-items: legacy right", ji));
  EXPECT_FALSE(initial_of(kDefaultEnv, "justify-items: legacy right", "justify-items: legacy left", ji));
  EXPECT_FALSE(initial_of(kDefaultEnv, "justify-items: legacy right", "justify-items: normal", ji));
  EXPECT_FALSE(initial_of(kDefaultEnv, "justify-items: legacy right", "justify-items: center", ji));
  EXPECT_TRUE(initial_of(kDefaultEnv, "justify-items: center", "", ji));
  EXPECT_TRUE(initial_of(kDefaultEnv, "justify-items: center", "justify-items: legacy", ji));
  EXPECT_TRUE(initial_of(kDefaultEnv, "justify-items: center", "justify-items: normal", ji));
  EXPECT_FALSE(initial_of(kDefaultEnv, "justify-items: center", "justify-items: center", ji));
  EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, "justify-items: legacy", ji));
  EXPECT_FALSE(initial_of(kDefaultEnv, nullptr, "justify-items: stretch", ji));
}

TEST(CssComputedInitial, TheInitialColorIsTheOneOfTheSchemeTheElementUses) {
  GMARK_CSS_Environment light = gmark_css_environment_default();
  light.system_color_palette = true;
  GMARK_CSS_Environment dark = dark_env();
  // light: CanvasText is black
  EXPECT_TRUE(initial_of(light, nullptr, "", "color"));
  EXPECT_TRUE(initial_of(light, nullptr, "color: canvastext", "color"));
  EXPECT_TRUE(initial_of(light, nullptr, "color: rgb(0 0 0)", "color"));
  EXPECT_FALSE(initial_of(light, nullptr, "color: rgb(255 255 255)", "color"));
  // the element's own scheme
  EXPECT_TRUE(initial_of(light, nullptr, "color-scheme: dark", "color"));
  EXPECT_TRUE(initial_of(light, nullptr, "color-scheme: dark; color: canvastext", "color"));
  EXPECT_FALSE(initial_of(light, nullptr, "color-scheme: dark; color: rgb(0 0 0)", "color"));
  EXPECT_TRUE(initial_of(light, nullptr, "color-scheme: dark; color: light-dark(black, canvastext)", "color"));
  // the preference of the environment, where the element says `light dark`
  EXPECT_TRUE(initial_of(dark, nullptr, "color-scheme: light dark", "color"));
  EXPECT_TRUE(initial_of(dark, nullptr, "color-scheme: light dark; color: canvastext", "color"));
  EXPECT_FALSE(initial_of(dark, nullptr, "color-scheme: light dark; color: rgb(0 0 0)", "color"));
  EXPECT_TRUE(initial_of(dark, nullptr, "color-scheme: light; color: rgb(0 0 0)", "color"));
  // the page's scheme is the root's, and a child with `normal` uses it
  EXPECT_TRUE(initial_of(light, "color-scheme: dark", "color: canvastext", "color"));
  EXPECT_TRUE(initial_of(light, "color-scheme: dark", "color: initial", "color"));
  // a system color kept as written where the environment has no palette
  EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, "color: canvastext", "color"));
  EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, "", "caret-color"));
}

TEST(CssComputedInitial, TheOverflowPairIsOneThingTheTwoPropertiesCompute) {
  EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, "overflow-x: visible; overflow-y: visible", "overflow-x"));
  EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, "overflow-x: hidden; overflow-y: visible", "overflow-y") == false) << "`visible` beside `hidden` computes to `auto`";
  EXPECT_FALSE(initial_of(kDefaultEnv, nullptr, "overflow-x: hidden", "overflow-x"));
  EXPECT_FALSE(initial_of(kDefaultEnv, nullptr, "overflow-x: hidden", "overflow-y"));
  EXPECT_FALSE(initial_of(kDefaultEnv, nullptr, "overflow-y: scroll", "overflow-x"));
  EXPECT_TRUE(initial_of(kDefaultEnv, nullptr, "overflow-x: clip; overflow-y: visible", "overflow-y"));
  EXPECT_FALSE(initial_of(kDefaultEnv, nullptr, "overflow-x: clip; overflow-y: visible", "overflow-x"));
}

TEST(CssComputedInitial, TheInitialValueOfAPropertyAnElementIsGivenDoesNotDependOnWhoseSiblingItIs) {
  // the answer of a style does not depend on the parent, which a style does not keep: it is the same after the parent is gone
  Context ctx(R());
  Block pb(R(), "display: flex; justify-items: legacy right; font-size: 30px"), cb(R(), "");
  auto * parent = new Style();
  parent->compute(ctx, &pb);
  Style child;
  child.compute(ctx, &cb, parent);
  delete parent;
  EXPECT_TRUE(gmark_css_computed_is_initial(child.s, find(R(), "display")));
  EXPECT_TRUE(gmark_css_computed_is_initial(child.s, find(R(), "justify-items")));
  EXPECT_FALSE(gmark_css_computed_is_initial(child.s, find(R(), "font-size")));
  Style kept;
  {
    Block kb(R(), "display: flex");
    Style tmp;
    tmp.compute(ctx, &kb);
    Block ib(R(), "display: inline");
    Style item;
    item.compute(ctx, &ib, &tmp);
    kept.s = gmark_css_computed_retain(item.s);
  }
  EXPECT_TRUE(gmark_css_computed_is_initial(kept.s, find(R(), "display")));
}

// ---- a caller's property whose initial value is in em ---------------------------------------------------------------------

TEST(CssComputedInitial, ACallersPropertyWhoseInitialValueIsInEmIsComputedAgainstTheElement) {
  GMARK_CSS_Registry_Builder * builder = nullptr;
  ASSERT_EQ(gmark_css_registry_builder_new(nullptr, &builder), GMARK_CSS_OK);
  GMARK_CSS_Property_Def def;
  std::memset(&def, 0, sizeof def);
  def.name = "vector-gap";
  def.grammar = "<length>";
  def.initial = "2em";
  def.computed = GMARK_CSS_COMPUTED_ABSOLUTE_LENGTHS;
  GMARK_CSS_Registry_Result rr;
  ASSERT_EQ(gmark_css_registry_register_property(builder, &def, &rr), GMARK_CSS_OK);
  def.name = "vector-fixed";
  def.initial = "5px";
  ASSERT_EQ(gmark_css_registry_register_property(builder, &def, &rr), GMARK_CSS_OK);
  GMARK_CSS_Registry * reg = nullptr;
  ASSERT_EQ(gmark_css_registry_freeze(builder, &reg, nullptr), GMARK_CSS_OK);
  Context ctx(reg);
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  const GMARK_CSS_Property_Id gap = find(reg, "vector-gap"), fixed = find(reg, "vector-fixed");
  ASSERT_NE(gap, 0u);
  struct T { const char * decls; bool gap_initial; bool fixed_initial; const char * gap_value; };
  const T tests[] = {
      {"", true, true, "32px"},
      {"font-size: 10px", true, true, "20px"},
      {"font-size: 10px; vector-gap: 20px", true, true, "20px"},
      {"font-size: 10px; vector-gap: 2em", true, true, "20px"},
      {"font-size: 10px; vector-gap: 32px", false, true, "32px"},
      {"font-size: 30px", true, true, "60px"},
      {"vector-gap: 32px", true, true, "32px"},
      {"font-size: 10px; vector-fixed: 6px", true, false, "20px"},
  };
  for (const T & t : tests) {
    Block b(reg, t.decls);
    ASSERT_TRUE(b.rejected.empty()) << t.decls;
    GMARK_CSS_Computed_Style * s = nullptr;
    ASSERT_EQ(gmark_css_compute_style(ctx.c, b.b, nullptr, nullptr, &s, nullptr), GMARK_CSS_OK) << t.decls;
    const GMARK_CSS_Value * v = gmark_css_computed_root(s, gap);
    ASSERT_NE(v, nullptr);
    char * text = nullptr;
    size_t n = 0;
    ASSERT_EQ(gmark_css_serialize_value_buffer(v, nullptr, &text, &n), GMARK_CSS_OK);
    EXPECT_EQ(std::string(text, n), t.gap_value) << t.decls;
    gmark_css_serialize_buffer_free(nullptr, text);
    EXPECT_EQ(gmark_css_computed_is_initial(s, gap), t.gap_initial) << t.decls;
    EXPECT_EQ(gmark_css_computed_is_initial(s, fixed), t.fixed_initial) << t.decls;
    gmark_css_computed_free(s);
  }
  gmark_css_registry_free(reg);
}

// ---- through a stylesheet ----------------------------------------------------------------------------------------------------

const char * kSheet =
    "<!DOCTYPE html><html><head><style>"
    "#a{width:2em;margin-top:calc(1px - 1px);color:red;background-color:transparent;overflow-y:hidden;font-family:serif;transform:none}"
    "#b{display:inline;position:absolute;margin-left:5px;border-top-style:solid;border-top-width:3px;opacity:calc(0.5 + 0.5)}"
    "#c{display:block;font-size:medium;list-style-type:disc;background-position:left top}"
    ".f{display:flex} .f>span{display:inline} #n::before{color:red} #n::after{content:\"x\"} #n{width:10px}"
    "</style></head><body><div id=a>a</div><div id=b>b</div><div id=c>c</div>"
    "<div class=f><span id=s>s</span><div id=u>u</div></div><div id=n>n</div></body></html>";

struct Sheet {
  cc::Cs m;
  Sheet() : m(kSheet) {}
  GMARK_CSS_Computed_Style * style(const char * selector, const char * pseudo = nullptr) {
    GMARK_CSS_Computed_Style * s = nullptr;
    EXPECT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0, &s), GMARK_CSS_OK) << selector;
    return s;
  }
  bool initial(const char * selector, const char * property, const char * pseudo = nullptr) {
    GMARK_CSS_Computed_Style * s = style(selector, pseudo);
    EXPECT_NE(s, nullptr);
    bool out = false;
    const GMARK_CSS_Status st = gmark_css_computed_is_initial_status(s, find(R(), property), &out);
    EXPECT_EQ(st, GMARK_CSS_OK) << selector << " " << property;
    gmark_css_computed_free(s);
    return out;
  }
};

TEST(CssComputedInitial, AStylesheetThatWritesAValueMakesItInitialOnlyWhenItIsTheInitialValue) {
  Sheet d;
  EXPECT_FALSE(d.initial("#a", "width"));
  EXPECT_TRUE(d.initial("#a", "margin-top")) << "calc(1px - 1px)";
  EXPECT_FALSE(d.initial("#a", "color"));
  EXPECT_TRUE(d.initial("#a", "background-color"));
  EXPECT_FALSE(d.initial("#a", "overflow-y"));
  EXPECT_FALSE(d.initial("#a", "overflow-x")) << "the other of a pair that is not visible both";
  EXPECT_TRUE(d.initial("#a", "font-family"));
  EXPECT_TRUE(d.initial("#a", "transform"));
  EXPECT_TRUE(d.initial("#b", "display")) << "inline, and absolutely positioned: block";
  EXPECT_FALSE(d.initial("#b", "position"));
  EXPECT_FALSE(d.initial("#b", "margin-left"));
  EXPECT_TRUE(d.initial("#b", "border-top-width")) << "3px is medium";
  EXPECT_FALSE(d.initial("#b", "border-top-style"));
  EXPECT_TRUE(d.initial("#b", "opacity"));
  EXPECT_FALSE(d.initial("#c", "display")) << "the element is not the root, so `block` is not the initial `inline`";
  EXPECT_TRUE(d.initial("#c", "font-size"));
  EXPECT_TRUE(d.initial("#c", "list-style-type"));
  EXPECT_TRUE(d.initial("#c", "background-position-x"));
  EXPECT_TRUE(d.initial("#c", "margin-top"));
  // an element that the stylesheet does not mention is initial in every property that is not inherited
  EXPECT_TRUE(d.initial("#u", "width"));
}

TEST(CssComputedInitial, AnItemOfAFlexContainerIsBlockAndThatIsItsInitialDisplay) {
  Sheet d;
  EXPECT_TRUE(d.initial("#s", "display")) << "`display: inline` under a flex container computes to block";
  EXPECT_TRUE(d.initial("#u", "display"));
}

TEST(CssComputedInitial, TheContentOfAPseudoElementThatIsNormalIsNone) {
  Sheet d;
  EXPECT_TRUE(d.initial("#n", "content")) << "an element: normal";
  EXPECT_TRUE(d.initial("#n", "content", "::before")) << "::before with no content computes `none`, which is its initial value";
  EXPECT_FALSE(d.initial("#n", "content", "::after")) << "a string";
  EXPECT_TRUE(d.initial("#n", "width", "::before"));
  EXPECT_FALSE(d.initial("#n", "color", "::before"));
  EXPECT_FALSE(d.initial("#n", "width"));
}

TEST(CssComputedInitial, AHighlightPseudoElementHasTheInitialValuesOfItsOriginatingElement) {
  Sheet d;
  // the highlight copies what it does not supply from its originating element, and so is initial where that is
  EXPECT_TRUE(d.initial("#u", "display")) << "the item of a flex container";
  EXPECT_TRUE(d.initial("#u", "display", "::selection"));
  EXPECT_TRUE(d.initial("#n", "display")) << "a child of the body, inline";
  EXPECT_TRUE(d.initial("#n", "display", "::selection")) << "the highlight is not a root: its display is the originating element's, which is initial";
  EXPECT_FALSE(d.initial("#c", "display", "::selection")) << "the originating element is a block under the body";
  EXPECT_FALSE(d.initial("#n", "width", "::selection")) << "the 10px of the originating element is copied";
  EXPECT_TRUE(d.initial("#n", "margin-top", "::selection"));
}

// ---- statuses ------------------------------------------------------------------------------------------------------------------

TEST(CssComputedInitial, TheStatusTellsAnErrorApartFromNotInitial) {
  Chain c(kDefaultEnv, "", "margin-top: 1px", false);
  bool out = true;
  // an answer, true or false, is OK
  EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, find(R(), "margin-top"), &out), GMARK_CSS_OK);
  EXPECT_FALSE(out);
  EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, find(R(), "margin-left"), &out), GMARK_CSS_OK);
  EXPECT_TRUE(out);
  // a NULL style or answer, an id that is not a property
  out = true;
  EXPECT_EQ(gmark_css_computed_is_initial_status(nullptr, find(R(), "margin-top"), &out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, find(R(), "margin-top"), nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, 0, &out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, static_cast<GMARK_CSS_Property_Id>(gmark_css_registry_property_count(R()) + 1), &out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, static_cast<GMARK_CSS_Property_Id>(0xffffffffu), &out), GMARK_CSS_E_INVALID);
  EXPECT_TRUE(out) << "the answer is written only on OK";
  // a shorthand, an alias of one, the custom property pattern
  for (const char * name : {"margin", "border", "font", "all", "background", "-webkit-animation", "grid-gap"}) {
    const GMARK_CSS_Property_Id id = find(R(), name);
    ASSERT_NE(id, 0u) << name;
    EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, id, &out), GMARK_CSS_E_INVALID) << name;
    EXPECT_FALSE(gmark_css_computed_is_initial(c.style.s, id)) << name;
  }
  const GMARK_CSS_Property_Id custom = find(R(), "--*");
  ASSERT_NE(custom, 0u);
  EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, custom, &out), GMARK_CSS_E_INVALID);
  EXPECT_FALSE(gmark_css_computed_is_initial(c.style.s, custom));
  // an alias of a longhand is the longhand
  EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, find(R(), "word-wrap"), &out), GMARK_CSS_OK);
  EXPECT_TRUE(out);
  Chain w(kDefaultEnv, "", "overflow-wrap: anywhere", false);
  EXPECT_EQ(gmark_css_computed_is_initial_status(w.style.s, find(R(), "word-wrap"), &out), GMARK_CSS_OK);
  EXPECT_FALSE(out);
  // a property the library computes no value for is UNSUPPORTED, whatever the answer would be
  size_t unsupported = 0;
  for (const Row & r : rows()) {
    const GMARK_CSS_Value_Set * set = nullptr;
    if (r.kind != LONGHAND && r.kind != ALIAS) {
      continue;
    }
    if (gmark_css_computed_value(c.style.s, r.id, &set) == GMARK_CSS_E_UNSUPPORTED) {
      unsupported++;
      out = true;
      EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, r.id, &out), GMARK_CSS_E_UNSUPPORTED) << r.name;
      EXPECT_TRUE(out) << r.name;
      EXPECT_FALSE(gmark_css_computed_is_initial(c.style.s, r.id)) << r.name;
    }
  }
  EXPECT_GT(unsupported, 0u) << "the pin has properties the library has no value for (css_computed.h lists them)";
}

TEST(CssComputedInitial, ACustomPropertyIsReadByNameNotByThisCall) {
  Chain c(kDefaultEnv, "", "--a: 1px", false);
  const GMARK_CSS_Custom_Value * v = nullptr;
  EXPECT_TRUE(gmark_css_computed_custom_find(c.style.s, "--a", 3, &v));
  EXPECT_FALSE(gmark_css_computed_custom_find(c.style.s, "--b", 3, &v)) << "the guaranteed-invalid value is the absence";
  bool out = false;
  EXPECT_EQ(gmark_css_computed_is_initial_status(c.style.s, find(R(), "--*"), &out), GMARK_CSS_E_INVALID);
}

// ---- a style is not changed, and may be asked from any thread ----------------------------------------------------------------------

TEST(CssComputedInitial, AskingDoesNotChangeTheStyleAndAnyThreadMayAsk) {
  Chain c(kDefaultEnv, "display: flex; font-size: 20px; justify-items: legacy left", "display: inline-flex; width: 3em; writing-mode: vertical-rl; background-position: right bottom", true);
  const std::string before = c.style.dump();
  std::vector<std::string> first(rows().size());
  auto run = [&](std::vector<std::string> & out) {
    for (const Row & r : rows()) {
      const Answer a = ask(c.style.s, r.id);
      out[r.id - 1] = std::to_string(a.status) + (a.status == GMARK_CSS_OK ? (a.initial ? "t" : "f") : "-");
    }
  };
  run(first);
  EXPECT_EQ(c.style.dump(), before);
  std::vector<std::vector<std::string>> results(4, std::vector<std::string>(rows().size()));
  std::vector<std::thread> threads;
  for (auto & out : results) {
    threads.emplace_back([&run, &out] {
      for (int rep = 0; rep < 3; rep++) {
        run(out);
      }
    });
  }
  for (auto & t : threads) {
    t.join();
  }
  for (auto & out : results) {
    EXPECT_EQ(out, first);
  }
  EXPECT_EQ(c.style.dump(), before);
}

// ---- allocation failure ---------------------------------------------------------------------------------------------------------

TEST(CssComputedInitial, AnAllocationThatFailsIsOutOfMemoryAndNeverAWrongAnswer) {
  const char * const properties[] = {"color", "background-color", "background-position-inline", "background-position-block", "width", "font-size", "display", "justify-items",
      "border-top-width", "content", "caret-color", "text-decoration-color", "overflow-x"};
  const char * const decls[] = {"", "writing-mode: vertical-rl; direction: rtl; color-scheme: dark; background-position: right bottom"};
  for (const char * d : decls) {
    FaultAllocator fa;
    {
      GMARK_CSS_Compute_Options o = gmark_css_compute_options_default();
      o.allocator = &fa.alloc;
      Context ctx(R(), nullptr, &o);
      ASSERT_EQ(ctx.status, GMARK_CSS_OK);
      Block pb(R(), "display: flex; justify-items: legacy right"), b(R(), d);
      Style parent, s;
      parent.compute(ctx, &pb);
      s.compute(ctx, &b, &parent);
      ASSERT_EQ(s.status, GMARK_CSS_OK);
      std::vector<std::pair<GMARK_CSS_Status, bool>> want;
      for (const char * name : properties) {
        const Answer a = ask(s.s, find(R(), name));
        ASSERT_EQ(a.status, GMARK_CSS_OK) << name;
        want.emplace_back(a.status, a.initial);
      }
      size_t reached = 0, oom = 0;
      for (size_t n = 1; n < 400; n++) {
        bool any_failed = false;
        for (size_t i = 0; i < sizeof properties / sizeof *properties; i++) {
          fa.arm(n);
          const Answer a = ask(s.s, find(R(), properties[i]));
          fa.disarm();
          if (fa.failed) {
            any_failed = true;
            EXPECT_EQ(a.status, GMARK_CSS_E_OOM) << properties[i] << " with allocation " << n << " failed";
            oom++;
            EXPECT_TRUE(a.initial) << "the answer is untouched on a failure";
          }
          else {
            EXPECT_EQ(a.status, want[i].first) << properties[i];
            EXPECT_EQ(a.initial, want[i].second) << properties[i];
          }
        }
        reached += any_failed ? 1 : 0;
      }
      EXPECT_GE(reached, 2u) << "the failures were reached";
      EXPECT_GT(oom, 0u);
    }
    EXPECT_EQ(fa.live.size(), 0u) << "nothing is left allocated";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
}

}  // namespace
