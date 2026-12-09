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
 * The marks of a computed style that say which values rest on an assumed font metric (css_computed.h, GMARK_CSS_Assumed_Metric): each unit by name, none where the callback answers, and the mark
 * following the value through inheritance, the other units that are made from it, custom properties and substitution, animations, transitions and the version of a document's computed style.
 */

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_compute_test_support.h"
#include "../css_custom_test_support.h"
#include "../css_test_support.h"

using namespace cmp;

namespace {

constexpr uint32_t EX = GMARK_CSS_ASSUMED_EX, CH = GMARK_CSS_ASSUMED_CH, CAP = GMARK_CSS_ASSUMED_CAP, IC = GMARK_CSS_ASSUMED_IC, LH = GMARK_CSS_ASSUMED_LH;
constexpr uint32_t REX = GMARK_CSS_ASSUMED_REX, RCH = GMARK_CSS_ASSUMED_RCH, RCAP = GMARK_CSS_ASSUMED_RCAP, RIC = GMARK_CSS_ASSUMED_RIC, RLH = GMARK_CSS_ASSUMED_RLH;

uint32_t mark(const GMARK_CSS_Computed_Style * s, const std::string & property) {
  return gmark_css_computed_assumed(s, find(R(), property));
}

uint32_t custom_mark(const GMARK_CSS_Computed_Style * s, const std::string & name) {
  return gmark_css_computed_custom_assumed(s, name.data(), name.size());
}

/// A root and its child, computed in one context with no font callback unless `env` has one.
struct Pair {
  Context ctx;
  Block pb, cb;
  Style parent, child;
  Pair(const std::string & parent_decls, const std::string & decls, const GMARK_CSS_Environment * env = nullptr)
      : ctx(R(), env), pb(R(), parent_decls), cb(R(), decls) {
    parent.compute(ctx, &pb);
    EXPECT_EQ(parent.status, GMARK_CSS_OK) << parent_decls;
    child.compute(ctx, &cb, &parent);
    EXPECT_EQ(child.status, GMARK_CSS_OK) << decls;
  }
};

TEST(CssAssumed, EveryUnitHasAName) {
  const std::pair<uint32_t, const char *> names[] = {{EX, "ex"}, {CH, "ch"}, {CAP, "cap"}, {IC, "ic"}, {LH, "lh"}, {REX, "rex"}, {RCH, "rch"}, {RCAP, "rcap"}, {RIC, "ric"}, {RLH, "rlh"}};
  for (const auto & n : names) {
    EXPECT_STREQ(gmark_css_assumed_metric_name(n.first), n.second);
  }
  EXPECT_EQ(gmark_css_assumed_metric_name(0), nullptr);
  EXPECT_EQ(gmark_css_assumed_metric_name(EX | CH), nullptr);
  EXPECT_STREQ(gmark_css_assumed_metric_name(GMARK_CSS_ASSUMED_MATH), "math") << "font-size: math without the font's MATH constants";
  EXPECT_EQ(gmark_css_assumed_metric_name(1u << 11), nullptr);
  EXPECT_EQ(gmark_css_computed_assumed(nullptr, 1), 0u);
  EXPECT_EQ(gmark_css_computed_custom_assumed(nullptr, "--a", 3), 0u);
  EXPECT_EQ(gmark_css_computed_assumed_any(nullptr), 0u);
}

TEST(CssAssumed, EachUnitIsNamedAndNothingIsMarkedWhereTheCallbacksAnswer) {
  const std::pair<const char *, uint32_t> units[] = {
      {"ex", EX}, {"ch", CH}, {"cap", CAP}, {"ic", IC}, {"lh", LH}, {"rex", REX}, {"rch", RCH}, {"rcap", RCAP}, {"ric", RIC}, {"rlh", RLH}};
  GMARK_CSS_Environment answering = gmark_css_environment_default();
  answering.font_metric = [](void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric, double * px) { *px = 7; return true; };
  answering.normal_line_height = [](void *, const GMARK_CSS_Font_Query *, double * px) { *px = 19; return true; };
  GMARK_CSS_Environment declining = gmark_css_environment_default();
  declining.font_metric = [](void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric, double *) { return false; };
  declining.normal_line_height = [](void *, const GMARK_CSS_Font_Query *, double *) { return false; };
  const GMARK_CSS_Environment none = gmark_css_environment_default();
  for (const auto & u : units) {
    const std::string decls = std::string("width: 2") + u.first + "; height: 10px; margin-top: calc(1px + 1" + u.first + ")";
    for (const GMARK_CSS_Environment * e : {&none, static_cast<const GMARK_CSS_Environment *>(&declining)}) {
      Pair p("", decls, e);
      EXPECT_EQ(mark(p.child.s, "width"), u.second) << u.first;
      EXPECT_EQ(mark(p.child.s, "margin-top"), u.second) << u.first << " in calc()";
      EXPECT_EQ(mark(p.child.s, "height"), 0u) << u.first;
      EXPECT_EQ(gmark_css_computed_assumed_any(p.child.s), u.second) << u.first;
      EXPECT_EQ(gmark_css_computed_assumed_any(p.parent.s), 0u) << u.first;
    }
    Pair p("", decls, &answering);
    EXPECT_EQ(mark(p.child.s, "width"), 0u) << u.first << " answered";
    EXPECT_EQ(gmark_css_computed_assumed_any(p.child.s), 0u) << u.first << " answered";
  }
  /* an ascent the caller gives for a cap height is the specification's own substitute, not an assumption */
  GMARK_CSS_Environment ascent = gmark_css_environment_default();
  ascent.font_metric = [](void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric m, double * px) { *px = 9; return m == GMARK_CSS_METRIC_ASCENT; };
  Pair p("", "width: 2cap; height: 2ex", &ascent);
  EXPECT_EQ(mark(p.child.s, "width"), 0u);
  EXPECT_EQ(mark(p.child.s, "height"), EX);
  /* a line height that is a number or a length needs no metric */
  Pair q("", "line-height: 2; width: 1lh; height: 1ch");
  EXPECT_EQ(mark(q.child.s, "width"), 0u);
  EXPECT_EQ(mark(q.child.s, "height"), CH);
}

TEST(CssAssumed, AMarkFollowsInheritanceAndTheUnitsMadeFromAMarkedValue) {
  Pair p("font-size: 4ex; letter-spacing: 1ch; line-height: 150%", "width: 2em; height: 10px; margin-top: 50%; margin-left: inherit; word-spacing: unset");
  EXPECT_EQ(mark(p.parent.s, "font-size"), EX);
  EXPECT_EQ(mark(p.parent.s, "line-height"), EX) << "a percentage of a guessed size";
  EXPECT_EQ(mark(p.child.s, "font-size"), EX) << "inherited";
  EXPECT_EQ(mark(p.child.s, "letter-spacing"), CH | EX) << "an assumed ch of an assumed size";
  EXPECT_EQ(mark(p.child.s, "line-height"), EX);
  EXPECT_EQ(mark(p.child.s, "width"), EX) << "em of a guessed size";
  EXPECT_EQ(mark(p.child.s, "height"), 0u);
  EXPECT_EQ(mark(p.child.s, "margin-top"), 0u) << "a percentage kept for layout rests on nothing";
  Pair absolute("font-size: 4ex", "font-size: 16px; width: 1em; line-height: 150%");
  EXPECT_EQ(mark(absolute.child.s, "font-size"), 0u) << "an absolute size rests on nothing of the parent's";
  EXPECT_EQ(mark(absolute.child.s, "width"), 0u);
  EXPECT_EQ(mark(absolute.child.s, "line-height"), 0u);
  Pair relative("font-size: 4ex", "font-size: larger");
  EXPECT_EQ(mark(relative.child.s, "font-size"), EX);
  Pair percent("font-size: 4ex", "font-size: 80%");
  EXPECT_EQ(mark(percent.child.s, "font-size"), EX);
  /* rem and rlh of a guessed root; lh of a guessed line height */
  Pair root("font-size: 4ex", "font-size: 10px; width: 2rem; height: 1lh");
  EXPECT_EQ(mark(root.child.s, "width"), EX);
  EXPECT_EQ(mark(root.child.s, "height"), LH) << "its own line height is normal; the root's guess does not enter";
  Pair lh("line-height: 3ch", "width: 1lh; height: 1rlh");
  EXPECT_EQ(mark(lh.child.s, "width"), CH);
  EXPECT_EQ(mark(lh.child.s, "height"), CH);
  /* a metric asked of a font that a guess described */
  Pair weight("font-weight: calc(400 + 1ex / 1px)", "width: 2ch");
  EXPECT_EQ(mark(weight.child.s, "width"), CH | EX);
  /* a shorthand is the union of its longhands, an alias its target */
  Pair box("", "margin-top: 1ex; margin-left: 1ch");
  EXPECT_EQ(mark(box.child.s, "margin"), EX | CH);
  EXPECT_EQ(mark(box.child.s, "margin-block-start"), EX) << "the logical property of the same slot has the same value";
  EXPECT_EQ(mark(box.child.s, "margin-bottom"), 0u);
}

TEST(CssAssumed, ARootUnitIsMarkedOnTheStyleThatUsedIt) {
  /* the query of a root metric names no element: the mark is how the caller finds the style that used it */
  Pair p("font-size: 10px", "width: 2rex; height: 1rch; margin-top: 1rcap; margin-left: 1ric; padding-top: 1rlh");
  EXPECT_EQ(gmark_css_computed_assumed_any(p.parent.s), 0u);
  EXPECT_EQ(mark(p.child.s, "width"), REX);
  EXPECT_EQ(mark(p.child.s, "height"), RCH);
  EXPECT_EQ(mark(p.child.s, "margin-top"), RCAP);
  EXPECT_EQ(mark(p.child.s, "margin-left"), RIC);
  EXPECT_EQ(mark(p.child.s, "padding-top"), RLH);
  EXPECT_EQ(gmark_css_computed_assumed_any(p.child.s), REX | RCH | RCAP | RIC | RLH);
}

TEST(CssAssumed, UsedColorsCarryTheirMarks) {
  Pair p("color: rgb(calc(10ex / 1px) 0 0)", "border-top-color: currentcolor; background-color: color-mix(in srgb, currentcolor, blue); outline-color: red");
  EXPECT_EQ(mark(p.parent.s, "color"), EX);
  EXPECT_EQ(mark(p.child.s, "color"), EX);
  EXPECT_EQ(mark(p.child.s, "background-color"), EX);
  EXPECT_EQ(mark(p.child.s, "outline-color"), 0u);
}

TEST(CssAssumed, CustomPropertiesCarryTheMarkToWhateverReadsThem) {
  cust::World w;
  ASSERT_EQ(w.build({{"--len", "<length>", "0px", true}}), GMARK_CSS_OK);
  const GMARK_CSS_Registry * r = w.registry.r;
  const auto m = [&](const cust::Computed & c, const char * p) { return gmark_css_computed_assumed(c.s, cmp::find(r, p)); };
  cust::Computed parent, child, grand;
  cust::compute(w, parent, "--w: 2ch; --len: 3ex; --clean: 4px; --made: calc(var(--len) * 2)");
  ASSERT_EQ(parent.status, GMARK_CSS_OK);
  EXPECT_EQ(custom_mark(parent.s, "--w"), 0u) << "an unregistered value is its text: nothing was measured yet";
  EXPECT_EQ(custom_mark(parent.s, "--len"), EX) << "a registered length is computed";
  EXPECT_EQ(custom_mark(parent.s, "--made"), EX) << "var() put the computed text of --len into it";
  EXPECT_EQ(custom_mark(parent.s, "--clean"), 0u);
  EXPECT_EQ(gmark_css_computed_assumed_any(parent.s), EX);
  cust::compute(w, child, "width: var(--w); height: var(--len); margin-top: var(--clean); margin-left: calc(var(--len) + 1px); --copy: var(--made); padding: var(--len) 1px", &parent);
  ASSERT_EQ(child.status, GMARK_CSS_OK);
  EXPECT_EQ(m(child, "width"), CH) << "the text is computed where it is used";
  EXPECT_EQ(m(child, "height"), EX);
  EXPECT_EQ(m(child, "margin-top"), 0u);
  EXPECT_EQ(m(child, "margin-left"), EX);
  EXPECT_EQ(m(child, "padding-top"), EX) << "every longhand of a substituted shorthand";
  EXPECT_EQ(m(child, "padding-left"), EX);
  EXPECT_EQ(custom_mark(child.s, "--len"), EX) << "inherited";
  EXPECT_EQ(custom_mark(child.s, "--copy"), EX) << "var() of an inherited value that is marked";
  cust::compute(w, grand, "--len: 5px; width: var(--len)", &child);
  ASSERT_EQ(grand.status, GMARK_CSS_OK);
  EXPECT_EQ(custom_mark(grand.s, "--len"), 0u) << "declared again";
  EXPECT_EQ(m(grand, "width"), 0u);
  /* the same declaration under a parent that rests on nothing */
  cust::Computed clean, below;
  cust::compute(w, clean, "--len: 5px; --w: 2px");
  cust::compute(w, below, "width: var(--w); height: var(--len)", &clean);
  EXPECT_EQ(gmark_css_computed_assumed_any(below.s), 0u);
  /* a style() query decided by a guessed value marks what it chose */
  cust::Computed query;
  cust::compute_pairs(w, query, {{"width", "if(style(--len: 24px): 1px; else: 2px)"}, {"--chosen", "if(style(--len: 24px): a; else: b)"}, {"--none", "if(style(--len: 5px): a)"}}, &parent);
  ASSERT_EQ(query.status, GMARK_CSS_OK);
  EXPECT_EQ(m(query, "width"), EX);
  EXPECT_EQ(custom_mark(query.s, "--chosen"), EX);
  EXPECT_EQ(custom_mark(query.s, "--none"), EX) << "left with no value by a guess";
  EXPECT_EQ(custom_mark(parent.s, "--none"), 0u);
}

TEST(CssAssumed, AnimationsAndTransitionsCarryTheMarksOfWhatTheyWereMadeFrom) {
  Context ctx(R());
  css_test::Parsed parsed;
  GMARK_CSS_Atrule_Set * set = nullptr;
  const GMARK_CSS_Atrule_Set_Options so = gmark_css_atrule_set_options_default();
  ASSERT_EQ(gmark_css_atrule_set_new(R(), &so, &set), GMARK_CSS_OK);
  css_test::parse_into(parsed, gmark_css_parse_stylesheet,
      "@keyframes grow { from { width: 2ex } to { width: 100px } } @keyframes plain { from { width: 10px } to { width: 20px } } @keyframes add { from { width: 1px } to { width: 2px } }");
  ASSERT_EQ(gmark_css_atrule_set_add_tree(set, parsed.tree), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_atrule_set_freeze(set), GMARK_CSS_OK);
  double now = 500;
  GMARK_CSS_Style_Animation an{};
  an.size = sizeof an;
  an.keyframes = set;
  an.user = &now;
  an.current_time = [](void * u, GMARK_CSS_Element_Handle, const GMARK_CSS_Selector_List *, const GMARK_CSS_Anim_Effect *, double * ms, bool * known) {
    *ms = *static_cast<double *>(u);
    *known = true;
    return GMARK_CSS_OK;
  };
  const auto make = [&](const std::string & decls, const GMARK_CSS_Style_Transitions * tr = nullptr) {
    GMARK_CSS_Style_Options o{};
    o.animation = &an;
    o.transitions = tr;
    GMARK_CSS_Style_Entry e;
    std::memset(&e, 0, sizeof e);
    e.keys.origin = GMARK_CSS_ORIGIN_AUTHOR;
    e.text = {decls.data(), decls.size()};
    GMARK_CSS_Computed_Style * s = nullptr;
    EXPECT_EQ(gmark_css_style_compute(ctx.c, nullptr, nullptr, &e, 1, &o, &s, nullptr), GMARK_CSS_OK) << decls;
    return s;
  };
  const auto expect = [&](const std::string & decls, uint32_t want) {
    GMARK_CSS_Computed_Style * s = make(decls);
    EXPECT_EQ(mark(s, "width"), want) << decls;
    gmark_css_computed_free(s);
  };
  expect("animation: grow 1s linear", EX);
  expect("width: 2ex; animation: plain 1s linear", 0);                      // both keyframes replace the guessed base
  expect("width: 2ex; animation: add 1s linear; animation-composition: add", EX);
  expect("width: 2px; animation: add 1s linear; animation-composition: add", 0);
  /* the transitions of an element are declared in a copy of what its animations declared: an animated value keeps its mark beside a running transition of another property */
  GMARK_CSS_Transition_Set * other = nullptr;
  ASSERT_EQ(gmark_css_transition_set_new(nullptr, &other), GMARK_CSS_OK);
  GMARK_CSS_Computed_Style * low = make("height: 1px; transition: height 1s linear");
  GMARK_CSS_Computed_Style * high = make("height: 100px; transition: height 1s linear");
  GMARK_CSS_Transition_Update started{};
  ASSERT_EQ(gmark_css_transitions_update(ctx.c, other, low, high, 0, &started), GMARK_CSS_OK);
  ASSERT_EQ(started.started, 1u);
  GMARK_CSS_Style_Transitions beside{};
  beside.size = sizeof beside;
  beside.set = other;
  beside.time_ms = 500;
  GMARK_CSS_Computed_Style * both = make("height: 100px; transition: height 1s linear; animation: grow 1s linear", &beside);
  EXPECT_EQ(mark(both, "width"), EX);
  EXPECT_EQ(mark(both, "height"), 0u);
  gmark_css_computed_free(both);
  gmark_css_computed_free(low);
  gmark_css_computed_free(high);
  gmark_css_transition_set_free(other);
  gmark_css_atrule_set_free(set);
  an.keyframes = nullptr;

  GMARK_CSS_Transition_Set * ts = nullptr;
  ASSERT_EQ(gmark_css_transition_set_new(nullptr, &ts), GMARK_CSS_OK);
  GMARK_CSS_Computed_Style * before = make("width: 2ex; transition: width 1s linear");
  GMARK_CSS_Computed_Style * after = make("width: 100px; transition: width 1s linear");
  GMARK_CSS_Transition_Update up{};
  ASSERT_EQ(gmark_css_transitions_update(ctx.c, ts, before, after, 0, &up), GMARK_CSS_OK);
  ASSERT_EQ(up.started, 1u);
  EXPECT_EQ(gmark_css_transition_current_assumed(ts, 0, 0), EX);
  EXPECT_EQ(gmark_css_transition_current_assumed(ts, 0, 500), EX);
  EXPECT_EQ(gmark_css_transition_current_assumed(ts, 0, 1000), 0u);
  EXPECT_EQ(gmark_css_transition_current_assumed(ts, 1, 0), 0u);
  GMARK_CSS_Style_Transitions tr{};
  tr.size = sizeof tr;
  tr.set = ts;
  tr.time_ms = 500;
  GMARK_CSS_Computed_Style * half = make("width: 100px; transition: width 1s linear", &tr);
  EXPECT_EQ(mark(half, "width"), EX);
  /* a reversal starts from a value made from the guess, and says so to its end */
  ASSERT_EQ(gmark_css_transitions_update(ctx.c, ts, after, before, 500, &up), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_transition_current_assumed(ts, 0, 500), EX);
  gmark_css_computed_free(half);
  gmark_css_computed_free(before);
  gmark_css_computed_free(after);
  gmark_css_transition_set_free(ts);
}

TEST(CssAssumed, TheDumpAndTheHashAreOfTheValuesAlone) {
  Pair guessed("", "width: 1ex");
  Pair written("", "width: 8px");
  EXPECT_EQ(guessed.child.dump(), written.child.dump());
  unsigned char a[GMARK_CSS_COMPUTED_HASH_LENGTH], b[GMARK_CSS_COMPUTED_HASH_LENGTH];
  ASSERT_EQ(gmark_css_computed_hash(guessed.child.s, a), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_computed_hash(written.child.s, b), GMARK_CSS_OK);
  EXPECT_EQ(std::memcmp(a, b, sizeof a), 0);
}

TEST(CssAssumed, AMediaQueryAsksForItsNormalLineHeight) {
  GMARK_CSS_Media_Environment e = gmark_css_media_environment_default(nullptr);
  const auto matches = [&](const char * query) {
    GMARK_CSS_Conditions_Options o = gmark_css_conditions_options_default();
    o.media = &e;
    GMARK_CSS_Conditions * c = nullptr;
    EXPECT_EQ(gmark_css_conditions_new(nullptr, &o, &c), GMARK_CSS_OK);
    bool m = false;
    EXPECT_EQ(gmark_css_conditions_matches_media(c, query, std::strlen(query), nullptr, &m), GMARK_CSS_OK) << query;
    gmark_css_conditions_free(c);
    return m;
  };
  e.viewport = {200, 100};
  EXPECT_TRUE(matches("(width > 10lh)")) << "19.2px a line, assumed";
  e.normal_line_height = [](void *, const GMARK_CSS_Font_Query * q, double * px) {
    EXPECT_EQ(q->size_px, 16.0);
    *px = 25;
    return true;
  };
  EXPECT_FALSE(matches("(width > 10lh)"));
  EXPECT_TRUE(matches("(width = 8rlh)"));
  e.normal_line_height = [](void *, const GMARK_CSS_Font_Query *, double *) { return false; };
  EXPECT_TRUE(matches("(width > 10rlh)"));
}

}  // namespace

TEST(CssAssumed, TheCallSaysWhichMetricsAMediaQueryAssumed) {
  /* a media query is answered from the initial font: what its callbacks do not answer is assumed, and the call it was evaluated with says which (GMARK_CSS_Condition_Call::media_assumed) */
  GMARK_CSS_Media_Environment e = gmark_css_media_environment_default(nullptr);
  const auto marks = [&](const char * query) {
    GMARK_CSS_Conditions_Options o = gmark_css_conditions_options_default();
    o.media = &e;
    GMARK_CSS_Conditions * c = nullptr;
    EXPECT_EQ(gmark_css_conditions_new(nullptr, &o, &c), GMARK_CSS_OK);
    GMARK_CSS_Condition_Call call;
    gmark_css_condition_call_init(&call);
    bool m = false;
    EXPECT_EQ(gmark_css_conditions_matches_media(c, query, std::strlen(query), &call, &m), GMARK_CSS_OK) << query;
    const uint32_t bits = call.media_assumed;
    gmark_css_condition_call_free(&call);
    gmark_css_conditions_free(c);
    return bits;
  };
  EXPECT_EQ(marks("(min-width: 10px), (min-width: 1em), (min-width: 1rem), (min-width: 1vw)"), 0u);
  EXPECT_EQ(marks("(min-width: 10ex)"), EX);
  EXPECT_EQ(marks("(max-width: 10ex)"), EX) << "whether it held or not";
  EXPECT_EQ(marks("(min-width: calc(1ch + 1rch)) and (min-width: 1ic) and (min-width: 1ric)"), CH | RCH | IC | RIC);
  EXPECT_EQ(marks("(min-width: 1cap) and (min-width: 1rcap)"), CAP | RCAP);
  EXPECT_EQ(marks("(min-width: 1lh) and (min-width: 1rlh)"), LH | RLH);
  EXPECT_EQ(marks("print and (min-width: 10ex)"), 0u) << "a false media type: the feature is not evaluated";
  EXPECT_EQ(marks("(min-width: env(nope, 10ex))"), EX);
  /* a callback that answers: nothing; an ascent for a cap height is CSS Values 4's own value */
  e.font_metric = [](void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric m, double * px) {
    *px = 7;
    return m != GMARK_CSS_METRIC_CAP;
  };
  e.normal_line_height = [](void *, const GMARK_CSS_Font_Query *, double * px) {
    *px = 20;
    return true;
  };
  EXPECT_EQ(marks("(min-width: 10ex) and (min-width: 1cap) and (min-width: 1rcap) and (min-width: 1lh) and (min-width: 1rlh) and (min-width: 1ic)"), 0u);
  e.font_metric = [](void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric m, double * px) {
    *px = 7;
    return m == GMARK_CSS_METRIC_EX;
  };
  EXPECT_EQ(marks("(min-width: 10ex) and (min-width: 1cap) and (min-width: 1ch)"), CAP | CH);
}
