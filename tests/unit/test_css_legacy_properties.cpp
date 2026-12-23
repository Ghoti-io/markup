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
 * Properties that the library once computed no value for (a declaration of one was invisible to every consumer):
 *
 *  - (the five `-webkit-box-*` properties, once among them, are longhands of their own: tests/unit/test_css_webkit_box.cpp);
 *  - `-webkit-user-select`: "must also support -webkit-user-select as an alias" (UI 4), an alias of `user-select`;
 *  - `glyph-orientation-vertical`: "alias 'glyph-orientation-vertical' as a shorthand of 'text-orientation'" (Writing Modes 4), with the table that maps its five values;
 *  - `page-break-before`, `page-break-after`, `page-break-inside`: legacy shorthands of the `break-*` properties (Fragmentation 4, "Page Break Aliases"), once properties of their own;
 *  - `voice-family`: Speech 1, a list of voice names, `<generic-voice>`s or `preserve`, whose identifier sequences compute to strings.
 *
 * For each: the registry, parsing valid and invalid values, the computed value, whether it is initial, and inheritance. A sweep over the registry holds that no longhand of the pin is
 * left without a computed value, and that each answers OK to gmark_css_computed_is_initial_status(), with the count of what it swept.
 */

#include <cstring>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_compute_test_support.h"
#include "../css_registry_test_support.h"

using namespace cmp;
using reg::parse;

namespace {

struct Alias {
  const char * name;
  const char * target;
  const char * valid;     ///< a value of the target, and the property's computed value of it
  const char * computed;
  const char * invalid;   ///< a value of the legacy box model that the target does not have
  const char * initial;   ///< the computed initial value
  bool inherited;
};

const std::vector<Alias> & aliases() {
  static const std::vector<Alias> all = {
      {"-webkit-user-select", "user-select", "none", "none", "element", "auto", false},
  };
  return all;
}

GMARK_CSS_Status is_initial(const Style & s, const std::string & name, bool * out) {
  *out = true;
  return gmark_css_computed_is_initial_status(s.s, find(R(), name), out);
}

/// The computed value of `property` of an element declared `decls` under a parent declared `parent_decls`.
std::string pc(const std::string & parent_decls, const std::string & decls, const std::string & property) {
  return computed(parent_decls, decls, property);
}

/// What a style says of whether `property` is initial: "t", "f", or the status.
std::string initial_of(const std::string & decls, const std::string & property, const std::string & parent_decls = "", bool with_parent = false) {
  Context ctx(R());
  Block pb(R(), parent_decls), cb(R(), decls);
  Style parent, child;
  if (with_parent) {
    parent.compute(ctx, &pb);
  }
  child.compute(ctx, &cb, with_parent ? &parent : nullptr);
  if (child.status != GMARK_CSS_OK) {
    return std::string("<") + gmark_css_status_string(child.status) + ">";
  }
  bool out = false;
  const GMARK_CSS_Status st = is_initial(child, property, &out);
  return st != GMARK_CSS_OK ? std::string(gmark_css_status_string(st)) : out ? "t" : "f";
}

std::string block_text(const Block & b) {
  return b.css();
}

/// The shorthand's value in a block (gmark_css_block_shorthand_value()).
std::string shorthand_value(const Block & b, const std::string & name) {
  char * out = nullptr;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_css_block_shorthand_value(b.b, find(R(), name), &out, &n, nullptr);
  if (st != GMARK_CSS_OK) {
    return std::string("<") + gmark_css_status_string(st) + ">";
  }
  std::string text(out, n);
  gmark_css_serialize_buffer_free(nullptr, out);
  return text;
}

// ---- the aliases ---------------------------------------------------------------------------------------------------------------------

TEST(CssLegacyProperties, EachLegacyNameIsAnAliasOfThePropertyTheSpecificationNamesAndHasItsGrammar) {
  for (const Alias & a : aliases()) {
    const GMARK_CSS_Property_Info i = reg::info(R(), a.name);
    ASSERT_NE(find(R(), a.name), 0u) << a.name;
    EXPECT_TRUE(i.flags & GMARK_CSS_PROP_ALIAS) << a.name;
    EXPECT_FALSE(i.flags & GMARK_CSS_PROP_SHORTHAND) << a.name;
    EXPECT_FALSE(i.flags & GMARK_CSS_PROP_NO_GRAMMAR) << a.name << ": the pin gives it none; the target's is the one it has";
    EXPECT_EQ(gmark_css_registry_resolve_alias(R(), find(R(), a.name)), find(R(), a.target)) << a.name;
    GMARK_CSS_Grammar_State state;
    ASSERT_EQ(gmark_css_registry_property_state(R(), find(R(), a.name), &state, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(state, GMARK_CSS_GRAMMAR_OK) << a.name;
  }
}

TEST(CssLegacyProperties, AnAliasParsesTheValuesOfItsTargetAndOnlyThose) {
  for (const Alias & a : aliases()) {
    EXPECT_EQ(parse(R(), a.name, a.valid), std::string("valid:") + a.valid) << a.name;
    EXPECT_EQ(parse(R(), a.name, a.valid), parse(R(), a.target, a.valid)) << a.name;
    EXPECT_EQ(parse(R(), a.name, a.invalid), "invalid") << a.name << ": " << a.invalid << " is a value of the legacy box model, not of " << a.target;
    EXPECT_EQ(parse(R(), a.name, a.invalid), parse(R(), a.target, a.invalid)) << a.name;
    EXPECT_EQ(parse(R(), a.name, "inherit"), "wide:inherit") << a.name;
    EXPECT_EQ(parse(R(), a.name, "var(--x)"), "pending:var(--x)") << a.name;
    EXPECT_EQ(parse(R(), a.name, ""), "invalid") << a.name;
  }
  EXPECT_EQ(parse(R(), "-webkit-user-select", "ALL"), "valid:all");
  EXPECT_EQ(parse(R(), "-webkit-user-select", "contain"), "valid:contain");
}

TEST(CssLegacyProperties, ADeclarationOfAnAliasIsTheComputedValueOfItsTarget) {
  for (const Alias & a : aliases()) {
    const std::string decl = std::string(a.name) + ": " + a.valid;
    EXPECT_EQ(pc("", decl, a.target), a.computed) << decl << ": the consumer reads " << a.target;
    EXPECT_EQ(pc("", decl, a.name), a.computed) << decl << ": and the alias reads the same";
    EXPECT_EQ(pc("", "", a.target), a.initial) << a.target << " is initial when nothing is declared";
    EXPECT_EQ(pc("", "", a.name), a.initial) << a.name;
    // the later declaration of the two names wins, whichever name it uses
    EXPECT_EQ(pc("", decl + "; " + a.target + ": initial", a.target), a.initial) << a.name << " then " << a.target;
    EXPECT_EQ(pc("", std::string(a.target) + ": " + a.valid + "; " + a.name + ": initial", a.target), a.initial) << a.target << " then " << a.name;
  }
}

TEST(CssLegacyProperties, AnAliasIsInitialExactlyWhenItsTargetIs) {
  for (const Alias & a : aliases()) {
    const std::string decl = std::string(a.name) + ": " + a.valid;
    EXPECT_EQ(initial_of("", a.name), "t") << a.name << " unstyled";
    EXPECT_EQ(initial_of("", a.target), "t") << a.target << " unstyled";
    EXPECT_EQ(initial_of(decl, a.name), "f") << decl;
    EXPECT_EQ(initial_of(decl, a.target), "f") << decl << " (the target)";
    EXPECT_EQ(initial_of(std::string(a.name) + ": " + a.initial, a.name), "t") << a.name << ": the initial value written out";
    EXPECT_EQ(initial_of(std::string(a.name) + ": initial", a.name), "t") << a.name << ": initial";
    EXPECT_EQ(initial_of(std::string(a.name) + ": initial", a.target), "t") << a.name << ": initial (the target)";
    EXPECT_EQ(initial_of(decl + "; " + a.name + ": unset", a.name), "t") << a.name << ": unset of a property that is not inherited";
  }
}

TEST(CssLegacyProperties, NoLegacyAliasIsInheritedAndInheritTakesTheParentsValue) {
  for (const Alias & a : aliases()) {
    const GMARK_CSS_Property_Info t = reg::info(R(), a.target);
    EXPECT_EQ(t.inherited == GMARK_CSS_INHERIT_YES, a.inherited) << a.target;
    const std::string parent = std::string(a.name) + ": " + a.valid;
    EXPECT_EQ(pc(parent, "", a.name), a.initial) << a.name << " is not inherited";
    EXPECT_EQ(pc(parent, std::string(a.name) + ": inherit", a.name), a.computed) << a.name << ": inherit";
    EXPECT_EQ(pc(parent, std::string(a.name) + ": unset", a.name), a.initial) << a.name << ": unset is initial";
    EXPECT_EQ(initial_of("", a.name, parent, true), "t") << a.name;
    EXPECT_EQ(initial_of(std::string(a.name) + ": inherit", a.name, parent, true), "f") << a.name << ": inherit of a parent that sets it";
  }
}

TEST(CssLegacyProperties, ADeclaredAliasIsWrittenAsItsTarget) {
  // CSSOM writes a declaration under the name of the property it is for (an alias is the property: the block holds `user-select`)
  Block b(R(), "-webkit-user-select: none");
  EXPECT_TRUE(b.rejected.empty());
  EXPECT_EQ(block_text(b), "user-select: none;");
}

// ---- glyph-orientation-vertical ------------------------------------------------------------------------------------------------------

TEST(CssLegacyProperties, GlyphOrientationVerticalIsAShorthandOfTextOrientation) {
  const GMARK_CSS_Property_Info i = reg::info(R(), "glyph-orientation-vertical");
  ASSERT_NE(find(R(), "glyph-orientation-vertical"), 0u);
  EXPECT_TRUE(i.flags & GMARK_CSS_PROP_SHORTHAND);
  EXPECT_FALSE(i.flags & GMARK_CSS_PROP_ALIAS);
  ASSERT_EQ(i.longhand_count, 1u);
  EXPECT_EQ(gmark_css_registry_longhand(R(), find(R(), "glyph-orientation-vertical"), 0), find(R(), "text-orientation"));
  EXPECT_EQ(gmark_css_shorthand_kind(R(), find(R(), "glyph-orientation-vertical")), GMARK_CSS_SHORTHAND_GLYPH_ORIENTATION);
  EXPECT_STREQ(gmark_css_shorthand_kind_name(GMARK_CSS_SHORTHAND_GLYPH_ORIENTATION), "glyph-orientation");
  EXPECT_EQ(i.inherited, GMARK_CSS_INHERIT_YES) << "derived from text-orientation, which is inherited";
  GMARK_CSS_Grammar_State state;
  ASSERT_EQ(gmark_css_registry_property_state(R(), find(R(), "glyph-orientation-vertical"), &state, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(state, GMARK_CSS_GRAMMAR_OK) << "the pin's text was not a definition; <glyph-orientation-angle> is";
}

TEST(CssLegacyProperties, GlyphOrientationVerticalAcceptsTheFiveValuesOfTheTableAndNothingElse) {
  for (const char * v : {"auto", "0deg", "90deg", "0", "90", "AUTO", "90DEG", "0.0deg", "90.0deg", "+90", "-0deg"}) {
    EXPECT_EQ(parse(R(), "glyph-orientation-vertical", v).substr(0, 6), "valid:") << v;
  }
  EXPECT_EQ(parse(R(), "glyph-orientation-vertical", "inherit"), "wide:inherit");
  EXPECT_EQ(parse(R(), "glyph-orientation-vertical", "var(--a)"), "pending:var(--a)");
  // "UAs must ignore and treat as invalid any other values": the angles of the other units, the other multiples, the numbers that are not integers, a calculation, other keywords
  for (const char * v : {"180deg", "270deg", "45deg", "180", "270", "45", "1", "-90", "90.5", "0.0", "90.0", "100grad", "0grad", "1.5707963267948966rad", "0rad", "0.25turn", "0turn", "90px", "90%",
           "calc(90deg)", "calc(45 + 45)", "mixed", "upright", "sideways", "auto auto", "0 90", "0deg 90deg", "", "90 deg"}) {
    EXPECT_EQ(parse(R(), "glyph-orientation-vertical", v), "invalid") << v;
  }
}

TEST(CssLegacyProperties, GlyphOrientationVerticalSetsTextOrientationByTheTableOfTheSpecification) {
  struct Case {
    const char * value;
    const char * text_orientation;
  };
  for (const Case & c : {Case{"auto", "mixed"}, Case{"0deg", "upright"}, Case{"0", "upright"}, Case{"90deg", "sideways"}, Case{"90", "sideways"}, Case{"90.0deg", "sideways"},
           Case{"+0", "upright"}, Case{"-0deg", "upright"}, Case{"0DEG", "upright"}}) {
    const std::string decl = std::string("glyph-orientation-vertical: ") + c.value;
    EXPECT_EQ(pc("", decl, "text-orientation"), c.text_orientation) << decl;
    Block b(R(), decl);
    ASSERT_TRUE(b.rejected.empty()) << decl;
    EXPECT_EQ(block_text(b), std::string("text-orientation: ") + c.text_orientation + ";") << decl << ": the block holds the longhand it set";
  }
  // a shorthand is a shorthand: the later of it and its longhand wins, as for any other
  EXPECT_EQ(pc("", "glyph-orientation-vertical: 90; text-orientation: upright", "text-orientation"), "upright");
  EXPECT_EQ(pc("", "text-orientation: upright; glyph-orientation-vertical: 90", "text-orientation"), "sideways");
  EXPECT_EQ(pc("", "glyph-orientation-vertical: 90; glyph-orientation-vertical: auto", "text-orientation"), "mixed");
  // importance is the shorthand's, as the longhand's own is: the same declarations written with the longhand give the same answer
  EXPECT_EQ(pc("", "glyph-orientation-vertical: 90 !important; text-orientation: upright", "text-orientation"),
            pc("", "text-orientation: sideways !important; text-orientation: upright", "text-orientation"));
  // an invalid value does not change what is there
  EXPECT_EQ(pc("", "text-orientation: upright; glyph-orientation-vertical: 180deg", "text-orientation"), "upright");
  // the CSS-wide keywords and a substitution reach the longhand
  EXPECT_EQ(pc("text-orientation: sideways", "glyph-orientation-vertical: inherit", "text-orientation"), "sideways");
  EXPECT_EQ(pc("text-orientation: upright", "glyph-orientation-vertical: initial", "text-orientation"), "mixed");
  EXPECT_EQ(pc("", "--o: 0deg; glyph-orientation-vertical: var(--o)", "text-orientation"), "upright");
  // the longhand is inherited, so the old property is too, through it
  EXPECT_EQ(pc("glyph-orientation-vertical: 90", "", "text-orientation"), "sideways");
}

TEST(CssLegacyProperties, GlyphOrientationVerticalIsInitialThroughItsLonghand) {
  EXPECT_EQ(initial_of("", "text-orientation"), "t");
  EXPECT_EQ(initial_of("glyph-orientation-vertical: auto", "text-orientation"), "t") << "auto is mixed, the initial value";
  EXPECT_EQ(initial_of("glyph-orientation-vertical: 90", "text-orientation"), "f");
  EXPECT_EQ(initial_of("glyph-orientation-vertical: 0deg", "text-orientation"), "f");
  EXPECT_EQ(initial_of("glyph-orientation-vertical: 90; glyph-orientation-vertical: auto", "text-orientation"), "t");
  EXPECT_EQ(initial_of("glyph-orientation-vertical: 90", "text-orientation", "glyph-orientation-vertical: 90", true), "f") << "inherited from a parent that sets it";
  // a shorthand has no value of its own to ask about
  EXPECT_EQ(initial_of("", "glyph-orientation-vertical"), "invalid argument");
}

TEST(CssLegacyProperties, GlyphOrientationVerticalIsReadBackFromItsLonghand) {
  struct Case {
    const char * decl;
    const char * value;
  };
  for (const Case & c : {Case{"glyph-orientation-vertical: auto", "auto"}, Case{"glyph-orientation-vertical: 0", "0deg"}, Case{"glyph-orientation-vertical: 0deg", "0deg"},
           Case{"glyph-orientation-vertical: 90", "90deg"}, Case{"glyph-orientation-vertical: 90deg", "90deg"}, Case{"text-orientation: upright", "0deg"},
           Case{"text-orientation: sideways", "90deg"}, Case{"text-orientation: mixed", "auto"}}) {
    Block b(R(), c.decl);
    ASSERT_TRUE(b.rejected.empty()) << c.decl;
    EXPECT_EQ(shorthand_value(b, "glyph-orientation-vertical"), c.value) << c.decl;
  }
  Block none(R(), "color: red");
  EXPECT_EQ(shorthand_value(none, "glyph-orientation-vertical"), "") << "no longhand declared, no value";
  // cssText is the longhands as they were set: `text-orientation: upright` is never rewritten as an old-style `0deg`
  Block b(R(), "text-orientation: upright; color: red");
  EXPECT_EQ(block_text(b), "text-orientation: upright; color: red;");
  // a longhand that is pending because the shorthand holds var() has no text of its own, so it is written as the shorthand that set it
  Block pending(R(), "glyph-orientation-vertical: var(--x); color: red");
  EXPECT_EQ(block_text(pending), "glyph-orientation-vertical: var(--x); color: red;");
}

// ---- page-break-before, page-break-after, page-break-inside --------------------------------------------------------------------------

TEST(CssLegacyProperties, PageBreakPropertiesAreLegacyShorthandsOfTheBreakProperties) {
  for (const char * side : {"before", "after", "inside"}) {
    const std::string old = std::string("page-break-") + side, now = std::string("break-") + side;
    const GMARK_CSS_Property_Info i = reg::info(R(), old.c_str());
    EXPECT_TRUE(i.flags & GMARK_CSS_PROP_SHORTHAND) << old;
    EXPECT_FALSE(i.flags & GMARK_CSS_PROP_ALIAS) << old;
    ASSERT_EQ(i.longhand_count, 1u) << old;
    EXPECT_EQ(gmark_css_registry_longhand(R(), find(R(), old), 0), find(R(), now));
    EXPECT_EQ(gmark_css_shorthand_kind(R(), find(R(), old)), GMARK_CSS_SHORTHAND_PAGE_BREAK);
    EXPECT_EQ(initial_of("", old), "invalid argument") << "a shorthand has no value of its own to ask about";
  }
  EXPECT_STREQ(gmark_css_shorthand_kind_name(GMARK_CSS_SHORTHAND_PAGE_BREAK), "page-break");
}

TEST(CssLegacyProperties, PageBreakPropertiesSetTheBreakPropertiesByTheTableOfTheSpecification) {
  struct Case {
    const char * value;
    const char * now;
  };
  for (const char * side : {"before", "after"}) {
    const std::string old = std::string("page-break-") + side, now = std::string("break-") + side;
    for (const Case & c : {Case{"auto", "auto"}, Case{"left", "left"}, Case{"right", "right"}, Case{"avoid", "avoid"}, Case{"always", "page"}, Case{"ALWAYS", "page"}}) {
      Block b(R(), old + ": " + c.value);
      ASSERT_TRUE(b.rejected.empty()) << old << ": " << c.value;
      EXPECT_EQ(block_text(b), now + ": " + c.now + ";");
      EXPECT_EQ(pc("", old + ": " + c.value, now), c.now);
    }
    // the values that are new in the break properties are none of the old ones
    for (const char * v : {"page", "column", "avoid-page", "avoid-column", "recto", "verso", "always always", ""}) {
      EXPECT_EQ(parse(R(), old.c_str(), v), "invalid") << old << ": " << v;
    }
    EXPECT_EQ(pc("", now + ": column; " + old + ": always", now), "page") << "the later declaration wins";
    EXPECT_EQ(pc("", old + ": always; " + now + ": column", now), "column");
    EXPECT_EQ(pc("", "--b: always; " + old + ": var(--b)", now), "page");
    EXPECT_EQ(pc(now + ": left", old + ": inherit", now), "left");
    EXPECT_EQ(pc(now + ": left", "", now), "auto") << "not inherited";
  }
  for (const char * v : {"auto", "avoid"}) {
    EXPECT_EQ(pc("", std::string("page-break-inside: ") + v, "break-inside"), v);
  }
  for (const char * v : {"always", "left", "right", "avoid-page"}) {
    EXPECT_EQ(parse(R(), "page-break-inside", v), "invalid") << v;
  }
}

// Cascade 5, "legacy shorthands": they "behave exactly as regular shorthands, except that the CSSOM will not use them when serializing declarations"
TEST(CssLegacyProperties, PageBreakPropertiesAreReadBackAndNeverWritten) {
  struct Case {
    const char * decl;
    const char * value;
  };
  for (const Case & c : {Case{"page-break-before: always", "always"}, Case{"break-before: page", "always"}, Case{"break-before: left", "left"}, Case{"break-before: right", "right"},
           Case{"break-before: avoid", "avoid"}, Case{"break-before: auto", "auto"}, Case{"break-before: column", ""}, Case{"break-before: avoid-page", ""}, Case{"color: red", ""},
           Case{"page-break-before: var(--x)", "var(--x)"}}) {
    Block b(R(), c.decl);
    ASSERT_TRUE(b.rejected.empty()) << c.decl;
    EXPECT_EQ(shorthand_value(b, "page-break-before"), c.value) << c.decl;
  }
  Block pending(R(), "page-break-before: var(--x); color: red");
  EXPECT_EQ(block_text(pending), "break-before: ; color: red;") << "not even where the longhand waits for a substitution";
}

// ---- voice-family ----------------------------------------------------------------------------------------------------------------------

TEST(CssLegacyProperties, VoiceFamilyHasAGrammarInTermsOfTheNamesTheSpecificationGives) {
  const GMARK_CSS_Property_Info i = reg::info(R(), "voice-family");
  ASSERT_NE(find(R(), "voice-family"), 0u);
  EXPECT_FALSE(i.flags & GMARK_CSS_PROP_NO_GRAMMAR);
  EXPECT_EQ(i.inherited, GMARK_CSS_INHERIT_YES);
  ASSERT_NE(i.initial, nullptr);
  EXPECT_STREQ(i.initial, "implementation-dependent") << "the pin's own words; the computed initial value is `neutral` (tools/css/computed_rules.tsv), and initial_of() holds it";
  GMARK_CSS_Grammar_State state;
  GMARK_CSS_Grammar_Result gr;
  ASSERT_EQ(gmark_css_registry_property_state(R(), find(R(), "voice-family"), &state, &gr), GMARK_CSS_OK);
  EXPECT_EQ(state, GMARK_CSS_GRAMMAR_OK) << "unresolved: " << gr.name;
}

TEST(CssLegacyProperties, VoiceFamilyParsesNamesGenericVoicesAndPreserve) {
  struct Case {
    const char * value;
    const char * parsed;
  };
  for (const Case & c : {Case{"male", "valid:male"}, Case{"MALE, Female", "valid:male, female"}, Case{"neutral", "valid:neutral"}, Case{"preserve", "valid:preserve"},
           Case{"mike", "valid:mike"}, Case{"a b c", "valid:a b c"}, Case{"\"john doe\", \"Henry the-8th\"", "valid:\"john doe\", \"Henry the-8th\""},
           Case{"comedian, mary, carlos2", "valid:comedian, mary, carlos2"}, Case{"\"valley girl\"", "valid:\"valley girl\""}, Case{"\"male\"", "valid:\"male\""},
           Case{"\"default\", \"preserve\", \"inherit\"", "valid:\"default\", \"preserve\", \"inherit\""},
           Case{"child male", "valid:child male"}, Case{"young female 2", "valid:young female 2"}, Case{"old neutral 10", "valid:old neutral 10"}, Case{"male 3", "valid:male 3"},
           Case{"child", "valid:child"}, Case{"young old", "valid:young old"}, Case{"child male 2, a b, \"x\", female", "valid:child male 2, a b, \"x\", female"}}) {
    EXPECT_EQ(parse(R(), "voice-family", c.value), c.parsed) << c.value;
  }
  for (const char * w : {"initial", "inherit", "unset", "revert", "revert-layer"}) {
    EXPECT_EQ(parse(R(), "voice-family", w), std::string("wide:") + w) << "alone, a CSS-wide keyword is the keyword";
  }
  EXPECT_EQ(parse(R(), "voice-family", "var(--c)"), "pending:var(--c)");
  // "must be quoted": the gender keywords, preserve, the reserved default and the CSS-wide keywords are not names, alone or inside a sequence
  for (const char * v : {"male female", "a male", "female b", "a preserve", "preserve a", "default", "a default", "preserve, a", "a, preserve", "a, inherit", "a initial",
           "male 0", "male 1.5", "male -1", "child 2", "2", "child child male", "male child", "male male", "a,", ",a", "a,,b", "", "a/b", "a +", "10px"}) {
    EXPECT_EQ(parse(R(), "voice-family", v), "invalid") << v;
  }
}

TEST(CssLegacyProperties, VoiceFamilyComputesASequenceOfIdentifiersToAStringJoinedBySingleSpaces) {
  EXPECT_EQ(pc("", "voice-family: mike", "voice-family"), "\"mike\"");
  EXPECT_EQ(pc("", "voice-family: a b   c", "voice-family"), "\"a b c\"");
  EXPECT_EQ(pc("", "voice-family: comedian, mary, carlos2", "voice-family"), "\"comedian\", \"mary\", \"carlos2\"");
  EXPECT_EQ(pc("", "voice-family: \"john doe\", Henry the-8th", "voice-family"), "\"john doe\", \"Henry the-8th\"");
  EXPECT_EQ(pc("", "voice-family: \"a b\", a b", "voice-family"), "\"a b\", \"a b\"") << "a name quoted and the same name written as identifiers compute to the same value";
  EXPECT_EQ(pc("", "voice-family: child", "voice-family"), "\"child\"") << "an age without a gender is a name";
  EXPECT_EQ(pc("", "voice-family: young old", "voice-family"), "\"young old\"");
  // a generic voice, a gender and preserve are not names
  EXPECT_EQ(pc("", "voice-family: male", "voice-family"), "male");
  EXPECT_EQ(pc("", "voice-family: child female 2", "voice-family"), "child female 2");
  EXPECT_EQ(pc("", "voice-family: x y, child male 2, \"z\", neutral, w", "voice-family"), "\"x y\", child male 2, \"z\", neutral, \"w\"");
  EXPECT_EQ(pc("", "voice-family: \"male\"", "voice-family"), "\"male\"") << "a quoted gender keyword is a name";
  // a calculation of the integer
  EXPECT_EQ(pc("", "voice-family: male calc(1 + 1)", "voice-family"), "male 2");
}

TEST(CssLegacyProperties, VoiceFamilyIsInheritedAndItsInitialValueIsNeutral) {
  EXPECT_EQ(pc("", "", "voice-family"), "neutral");
  EXPECT_EQ(root_computed("", "voice-family"), "neutral");
  EXPECT_EQ(pc("voice-family: a b", "", "voice-family"), "\"a b\"") << "inherited";
  EXPECT_EQ(pc("voice-family: a b", "voice-family: inherit", "voice-family"), "\"a b\"");
  EXPECT_EQ(pc("voice-family: a b", "voice-family: initial", "voice-family"), "neutral");
  EXPECT_EQ(pc("voice-family: a b", "voice-family: unset", "voice-family"), "\"a b\"") << "unset of an inherited property";
  EXPECT_EQ(pc("voice-family: a b", "voice-family: male", "voice-family"), "male");
  // preserve "behaves as inherit when applied to the root element": there it is the inherited value, which at the root is the initial one; below the root it is kept, and the
  // descendants inherit it
  EXPECT_EQ(root_computed("voice-family: preserve", "voice-family"), "neutral");
  EXPECT_EQ(pc("voice-family: preserve", "", "voice-family"), "neutral") << "the parent here is a root";
  EXPECT_EQ(pc("voice-family: a", "voice-family: preserve", "voice-family"), "preserve");
  EXPECT_EQ(pc("voice-family: preserve", "voice-family: preserve", "voice-family"), "preserve") << "the parent is a root, whose preserve is the initial value; the child's is kept";
}

TEST(CssLegacyProperties, VoiceFamilyIsInitialWhenItIsTheInitialValueInAnySpelling) {
  EXPECT_EQ(initial_of("", "voice-family"), "t");
  EXPECT_EQ(initial_of("voice-family: neutral", "voice-family"), "t");
  EXPECT_EQ(initial_of("voice-family: NEUTRAL", "voice-family"), "t");
  EXPECT_EQ(initial_of("voice-family: initial", "voice-family"), "t");
  EXPECT_EQ(initial_of("voice-family: male", "voice-family"), "f");
  EXPECT_EQ(initial_of("voice-family: \"neutral\"", "voice-family"), "f") << "a voice named neutral is not the gender";
  EXPECT_EQ(initial_of("voice-family: neutral 1", "voice-family"), "f") << "the first neutral voice is a variant";
  EXPECT_EQ(initial_of("voice-family: a b", "voice-family"), "f");
  EXPECT_EQ(initial_of("voice-family: preserve", "voice-family"), "t") << "on a root";
  EXPECT_EQ(initial_of("voice-family: a", "voice-family", "voice-family: a", true), "f");
  EXPECT_EQ(initial_of("", "voice-family", "voice-family: a", true), "f") << "inherited from the parent";
  EXPECT_EQ(initial_of("voice-family: initial", "voice-family", "voice-family: a", true), "t");
}

// ---- the sweep ---------------------------------------------------------------------------------------------------------------------------

TEST(CssLegacyProperties, NoLonghandOfThePinIsWithoutAComputedValueAndEachAnswersIsInitial) {
  Context ctx(R());
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  Block empty(R(), "");
  Style s;
  s.compute(ctx, &empty);
  ASSERT_EQ(s.status, GMARK_CSS_OK);
  size_t longhands = 0, aliases_of_longhands = 0, shorthands = 0, shorthand_aliases = 0, custom = 0;
  std::set<std::string> unsupported, not_ok;
  const size_t count = gmark_css_registry_property_count(R());
  for (size_t n = 1; n <= count; n++) {
    const GMARK_CSS_Property_Id id = static_cast<GMARK_CSS_Property_Id>(n);
    GMARK_CSS_Property_Info i;
    ASSERT_TRUE(gmark_css_registry_property_info(R(), id, &i));
    const std::string name(i.name, i.name_length);
    if (i.flags & GMARK_CSS_PROP_CUSTOM) {
      custom++;
      continue;
    }
    const GMARK_CSS_Property_Id target = gmark_css_registry_resolve_alias(R(), id);
    GMARK_CSS_Property_Info ti;
    ASSERT_TRUE(gmark_css_registry_property_info(R(), target, &ti));
    if (ti.flags & GMARK_CSS_PROP_SHORTHAND) {
      (i.flags & GMARK_CSS_PROP_ALIAS ? shorthand_aliases : shorthands)++;
      continue;
    }
    (i.flags & GMARK_CSS_PROP_ALIAS ? aliases_of_longhands : longhands)++;
    const GMARK_CSS_Value_Set * set = nullptr;
    if (gmark_css_computed_value(s.s, id, &set) == GMARK_CSS_E_UNSUPPORTED) {
      unsupported.insert(name);
    }
    bool initial = false;
    if (gmark_css_computed_is_initial_status(s.s, id, &initial) != GMARK_CSS_OK) {
      not_ok.insert(name);
    }
  }
  EXPECT_EQ(longhands + aliases_of_longhands + shorthands + shorthand_aliases + custom, count) << "every property is counted once";
  EXPECT_EQ(custom, 1u);
  EXPECT_GT(longhands, 500u) << "the longhands of the pin";
  EXPECT_GT(aliases_of_longhands, 50u);
  EXPECT_GT(shorthands, 100u);
  std::string listed;
  for (const std::string & n : unsupported) {
    listed += n + " ";
  }
  EXPECT_TRUE(unsupported.empty()) << "longhands the library computes no value for: " << listed;
  listed.clear();
  for (const std::string & n : not_ok) {
    listed += n + " ";
  }
  EXPECT_TRUE(not_ok.empty()) << "longhands for which is_initial_status is not OK: " << listed;
  // the eight are among the ones counted: six aliases, one shorthand, one longhand
  for (const Alias & a : aliases()) {
    EXPECT_TRUE(gmark_css_registry_resolve_alias(R(), find(R(), a.name)) != find(R(), a.name)) << a.name;
  }
}

} // namespace
