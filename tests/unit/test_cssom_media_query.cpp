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
 * `matchMedia()`, `MediaQueryList` and the environment change (css_cssom_document.h): Media Queries 4 "evaluate media queries and report changes" (every list with a listener is
 * evaluated once, a list whose answer changed calls its listeners in the order they were added, the lists in the order they were made), the cached `matches`, a change that fails
 * leaving the document as it was, and `CSS.supports()` over the document's conditions.
 */

#include <string>

#include <gtest/gtest.h>

#include "../cssom_document_test_support.h"

using namespace cod;

namespace {

struct Log {
  std::vector<std::string> calls;
};

/// A listener that records `tag:matches`, then runs `extra`.
struct Tag {
  Log * log;
  std::string tag;
  std::function<GMARK_CSS_Status(GMARK_CSSOM_Media_Query_List *, bool)> extra;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  Tag(Log * l, const std::string & t, std::function<GMARK_CSS_Status(GMARK_CSSOM_Media_Query_List *, bool)> e = nullptr) : log(l), tag(t), extra(std::move(e)) {}
};

GMARK_CSS_Status listener(void * user, GMARK_CSSOM_Media_Query_List * list, bool matches) {
  Tag * t = static_cast<Tag *>(user);
  t->log->calls.push_back(t->tag + ":" + (matches ? "1" : "0"));
  if (t->extra) {
    return t->extra(list, matches);
  }
  return t->status;
}

/// A media query list that releases itself.
struct Mql {
  GMARK_CSSOM_Media_Query_List * l = nullptr;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  Mql(GMARK_CSSOM_Document * d, const std::string & text) {
    status = gmark_cssom_match_media(d, text.data(), text.size(), &l);
  }
  Mql(const Mql &) = delete;
  Mql & operator=(const Mql &) = delete;
  ~Mql() {
    gmark_cssom_media_query_list_release(l);
  }
  bool matches() const {
    bool m = false;
    EXPECT_EQ(gmark_cssom_media_query_list_matches(l, &m), GMARK_CSS_OK);
    return m;
  }
  std::string media() const {
    char * out = nullptr;
    size_t n = 0;
    EXPECT_EQ(gmark_cssom_media_query_list_media(l, &out, &n), GMARK_CSS_OK);
    std::string s(out, n);
    gmark_cssom_buffer_free(nullptr, out);
    return s;
  }
};

bool font_metric(void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric, double * px) {
  *px = 8;
  return true;
}

/// A metric that is not a length: what a conditions object cannot answer `ex` with.
bool broken_metric(void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric, double * px) {
  *px = -1;
  return true;
}

/// A conditions object that can answer `ex`, or one that cannot.
GMARK_CSS_Conditions * conditions_with_metrics(bool with) {
  GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(nullptr);
  env.font_metric = with ? font_metric : broken_metric;
  GMARK_CSS_Conditions_Options o = gmark_css_conditions_options_default();
  o.media = &env;
  GMARK_CSS_Conditions * c = nullptr;
  EXPECT_EQ(gmark_css_conditions_new(R(), &o, &c), GMARK_CSS_OK);
  return c;
}

// `media` is the text of the list as it was read (Chromium 156 and Firefox 158 agree): an unclosed parenthesis stays unclosed, white space and comments inside a <general-enclosed> stay.
TEST(CssomMediaQuery, MediaIsTheListAsItWasRead) {
  World w;
  const char * rows[][2] = {{"screen and (", "screen and ("}, {"(a (b ( c", "(a (b ( c"}, {"screen and ( a )", "screen and ( a )"}, {"(--x", "(--x"}, {"(foo(a", "(foo(a)"},
                            {"not (foo(", "not (foo()"}, {"(color", "(color)"}, {"screen,  print", "screen, print"}, {"screen and (a:\"x", "screen and (a:\"x"}};
  for (const auto & r : rows) {
    Mql m(w.d(), r[0]);
    ASSERT_EQ(m.status, GMARK_CSS_OK) << r[0];
    EXPECT_EQ(m.media(), r[1]) << r[0];
  }
}

TEST(CssomMediaQuery, MatchMediaParsesAndEvaluatesForTheDocumentsConditions) {
  Cond c(1000);
  World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = c.c; });
  Mql wide(w.d(), "(min-width: 900px)"), narrow(w.d(), "(min-width: 1100px)"), print(w.d(), "print"), screen(w.d(), "screen"), none(w.d(), "");
  EXPECT_TRUE(wide.matches());
  EXPECT_FALSE(narrow.matches());
  EXPECT_FALSE(print.matches());
  EXPECT_TRUE(screen.matches());
  EXPECT_TRUE(none.matches()) << "the empty list matches everything";
  EXPECT_EQ(none.media(), "");
  EXPECT_EQ(wide.media(), "(min-width: 900px)") << "the serialization of the media query list";
  // Media Queries 4: a query that is not valid is `not all`
  Mql bad(w.d(), "and");
  EXPECT_EQ(bad.media(), "not all");
  EXPECT_FALSE(bad.matches());
  EXPECT_EQ(gmark_cssom_match_media(nullptr, "", 0, &bad.l), GMARK_CSS_E_INVALID);
}

TEST(CssomMediaQuery, MatchesIsCachedPerConditionsObjectAndAskedAgainWhenTheEnvironmentChanges) {
  Cond a(1000), b(500);
  World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = a.c; });
  Mql m(w.d(), "(min-width: 900px)");
  const uint64_t e0 = w.counters().mql_evaluations;
  EXPECT_TRUE(m.matches());
  EXPECT_TRUE(m.matches());
  EXPECT_TRUE(m.matches());
  EXPECT_EQ(w.counters().mql_evaluations, e0 + 1);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), b.c, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.counters().mql_evaluations, e0 + 1) << "a list with no listener is not evaluated by the change";
  EXPECT_FALSE(m.matches());
  EXPECT_FALSE(m.matches());
  EXPECT_EQ(w.counters().mql_evaluations, e0 + 2);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), a.c, nullptr), GMARK_CSS_OK);
  EXPECT_TRUE(m.matches()) << "back to the first object: asked again, the epoch is a different one";
  EXPECT_EQ(w.counters().mql_evaluations, e0 + 3);
}

TEST(CssomMediaQuery, TheEnvironmentChangeEvaluatesTheListsWithListenersOnceAndReportsTheChangedOnesInOrder) {
  Cond c1000(1000), c1200(1200), c800(800);
  World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = c1000.c; });
  Log log;
  Mql a(w.d(), "(min-width: 900px)"), b(w.d(), "(min-width: 1100px)"), pr(w.d(), "print"), d(w.d(), "(min-width: 900px)"), idle(w.d(), "(min-width: 1100px)");
  Tag a1{&log, "A1"}, a2{&log, "A2"}, tb{&log, "B"}, tc{&log, "C"}, td{&log, "D"};
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(d.l, listener, &td), GMARK_CSS_OK);   // added first, but made after a
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(a.l, listener, &a1), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(a.l, listener, &a2), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(a.l, listener, &a1), GMARK_CSS_OK) << "the same pair is added once";
  EXPECT_EQ(gmark_cssom_media_query_list_listener_count(a.l), 2u);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(b.l, listener, &tb), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(pr.l, listener, &tc), GMARK_CSS_OK);
  const uint64_t e0 = w.counters().mql_evaluations;
  w.doc->events.clear();
  GMARK_CSSOM_Outcome o{};
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), c1200.c, &o), GMARK_CSS_OK);
  EXPECT_EQ(o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(log.calls, (std::vector<std::string>{"B:1"})) << "only b changed";
  EXPECT_EQ(w.counters().mql_evaluations, e0 + 3) << "four lists with listeners, three different texts; the idle list is not evaluated";
  ASSERT_EQ(w.doc->events.size(), 1u);
  EXPECT_EQ(w.doc->events[0].kind, GMARK_CSSOM_EVENT_CONDITIONS_CHANGED);
  log.calls.clear();
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), c800.c, &o), GMARK_CSS_OK);
  EXPECT_EQ(log.calls, (std::vector<std::string>{"A1:0", "A2:0", "B:0", "D:0"})) << "lists in the order they were made, the listeners of one in the order they were added";
  EXPECT_EQ(o.observer_status, GMARK_CSS_OK);
  EXPECT_EQ(w.counters().mql_notifications, 5u);
  log.calls.clear();
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), c800.c, &o), GMARK_CSS_OK);
  EXPECT_EQ(o.kind, GMARK_CSSOM_UNCHANGED);
  EXPECT_TRUE(log.calls.empty());
  EXPECT_FALSE(idle.matches()) << "and the idle one is evaluated when it is asked";
}

TEST(CssomMediaQuery, AListenerRunsAfterTheChangeIsCompleteMayReadAndMayNotMutate) {
  Cond a(1000), b(500);
  World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = a.c; });
  Mql m(w.d(), "(min-width: 900px)");
  Log log;
  GMARK_CSS_Status mutation = GMARK_CSS_OK, scope_mutation = GMARK_CSS_OK;
  bool seen_matches = true;
  const GMARK_CSS_Conditions * seen_conditions = nullptr;
  uint64_t generation_inside = 0;
  Sheet s(*w.doc, "p{}");
  Tag t{&log, "L", [&](GMARK_CSSOM_Media_Query_List * l, bool) {
          mutation = gmark_cssom_sheet_set_disabled(s.s, true, nullptr);
          scope_mutation = gmark_cssom_scope_insert_sheet(gmark_cssom_document_scope(w.d()), s.s, 0, nullptr);
          EXPECT_EQ(gmark_cssom_media_query_list_matches(l, &seen_matches), GMARK_CSS_OK);
          seen_conditions = gmark_cssom_document_conditions(w.d());
          generation_inside = gmark_cssom_document_generation(w.d());
          return GMARK_CSS_OK;
        }};
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(m.l, listener, &t), GMARK_CSS_OK);
  const uint64_t g0 = gmark_cssom_document_generation(w.d());
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), b.c, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(mutation, GMARK_CSS_E_REENTRANT);
  EXPECT_EQ(scope_mutation, GMARK_CSS_E_REENTRANT);
  EXPECT_FALSE(seen_matches);
  EXPECT_EQ(seen_conditions, b.c) << "the change is complete when the listener runs";
  EXPECT_EQ(generation_inside, g0 + 1);
  EXPECT_FALSE(gmark_cssom_sheet_disabled(s.s));
  // and the guard is released afterwards
  EXPECT_EQ(gmark_cssom_sheet_set_disabled(s.s, true, nullptr), GMARK_CSS_OK);
}

TEST(CssomMediaQuery, AListenerThatFailsIsReportedAndDeliveryGoesOn) {
  Cond a(1000), b(500);
  World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = a.c; });
  Mql m1(w.d(), "(min-width: 900px)"), m2(w.d(), "(min-width: 800px)");
  Log log;
  Tag bad{&log, "bad"}, bad2{&log, "bad2"}, good{&log, "good"};
  bad.status = GMARK_CSS_E_UNSUPPORTED;
  bad2.status = GMARK_CSS_E_LIMIT_WORK;
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(m1.l, listener, &bad), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(m1.l, listener, &bad2), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(m2.l, listener, &good), GMARK_CSS_OK);
  GMARK_CSSOM_Outcome o{};
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), b.c, &o), GMARK_CSS_OK) << "the change is never undone";
  EXPECT_EQ(o.observer_status, GMARK_CSS_E_UNSUPPORTED) << "the first failure";
  EXPECT_EQ(log.calls, (std::vector<std::string>{"bad:0", "bad2:0", "good:0"}));
}

TEST(CssomMediaQuery, ListenersAddedOrRemovedDuringDeliveryFollowTheRule) {
  Cond a(1000), b(500), c(1000);
  World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = a.c; });
  Mql m(w.d(), "(min-width: 900px)");
  Log log;
  Tag late{&log, "late"}, second{&log, "second"}, third{&log, "third"};
  Tag first{&log, "first", [&](GMARK_CSSOM_Media_Query_List * l, bool) {
              EXPECT_EQ(gmark_cssom_media_query_list_remove_listener(l, listener, &second), GMARK_CSS_OK);
              EXPECT_EQ(gmark_cssom_media_query_list_add_listener(l, listener, &late), GMARK_CSS_OK);
              return GMARK_CSS_OK;
            }};
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(m.l, listener, &first), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(m.l, listener, &second), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(m.l, listener, &third), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), b.c, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(log.calls, (std::vector<std::string>{"first:0", "third:0"})) << "the removed one is not called, the added one is not called for this event";
  EXPECT_EQ(gmark_cssom_media_query_list_listener_count(m.l), 3u);
  log.calls.clear();
  first.extra = nullptr;
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), c.c, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(log.calls, (std::vector<std::string>{"first:1", "third:1", "late:1"}));
}

TEST(CssomMediaQuery, AListIsReleasedFromInsideAListenerWithoutHarm) {
  Cond a(1000), b(500);
  World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = a.c; });
  GMARK_CSSOM_Media_Query_List * x = nullptr;
  GMARK_CSSOM_Media_Query_List * y = nullptr;
  ASSERT_EQ(gmark_cssom_match_media(w.d(), "(min-width: 900px)", 18, &x), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_match_media(w.d(), "(min-width: 800px)", 18, &y), GMARK_CSS_OK);
  Log log;
  Tag tx{&log, "x", [&](GMARK_CSSOM_Media_Query_List *, bool) {
           gmark_cssom_media_query_list_release(y);   // the other list dies while the report is under way
           y = nullptr;
           return GMARK_CSS_OK;
         }};
  Tag ty{&log, "y"};
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(x, listener, &tx), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(y, listener, &ty), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), b.c, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(y, nullptr) << "x's listener released y, the test's only reference";
  EXPECT_EQ(log.calls, (std::vector<std::string>{"x:0", "y:0"})) << "the report holds every list it is going to call";
  gmark_cssom_media_query_list_release(x);
}

/* The rule the observers have, for the listeners: whoever releases the document inside a call, nothing is called after it. The lists are held by their owners, so going on is
   memory-safe, and wrong. */
TEST(CssomMediaQuery, NoListenerIsCalledAfterTheListenerThatReleasedTheDocument) {
  Cond c1000(1000), c800(800);
  World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = c1000.c; });
  Log log;
  Mql a(w.d(), "(min-width: 900px)"), b(w.d(), "(min-width: 950px)");
  Tag first{&log, "A1", [&](GMARK_CSSOM_Media_Query_List *, bool) {
              w.doc->release();
              return GMARK_CSS_OK;
            }};
  Tag second{&log, "A2"}, other{&log, "B"};
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(a.l, listener, &first), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(a.l, listener, &second), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(b.l, listener, &other), GMARK_CSS_OK);
  GMARK_CSSOM_Outcome o{};
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), c800.c, &o), GMARK_CSS_OK);
  EXPECT_EQ(log.calls, (std::vector<std::string>{"A1:0"})) << "neither the next listener of the list nor the next list is called";
}

TEST(CssomMediaQuery, NoListenerIsCalledWhenAnObserverOfTheChangeReleasedTheDocument) {
  Cond c1000(1000), c800(800);
  World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = c1000.c; });
  Log log;
  Mql a(w.d(), "(min-width: 900px)");
  Tag listening{&log, "A"};
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(a.l, listener, &listening), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_observe(w.d(), [](void * user, const GMARK_CSSOM_Event * e) {
              if (e->kind == GMARK_CSSOM_EVENT_CONDITIONS_CHANGED) {
                static_cast<World *>(user)->doc->release();
              }
              return GMARK_CSS_OK;
            }, &w, nullptr), GMARK_CSS_OK);
  GMARK_CSSOM_Outcome o{};
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), c800.c, &o), GMARK_CSS_OK);
  EXPECT_TRUE(log.calls.empty()) << "the observer ran first and released the document";
}

TEST(CssomMediaQuery, AChangeThatCannotBeEvaluatedLeavesTheDocumentAsItWas) {
  GMARK_CSS_Conditions * with = conditions_with_metrics(true);
  GMARK_CSS_Conditions * without = conditions_with_metrics(false);
  {
    World w([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = with; });
    Mql m(w.d(), "(min-width: 10ex)");
    EXPECT_TRUE(m.matches());
    Log log;
    Tag t{&log, "t"};
    ASSERT_EQ(gmark_cssom_media_query_list_add_listener(m.l, listener, &t), GMARK_CSS_OK);
    const uint64_t g = gmark_cssom_document_generation(w.d());
    w.doc->events.clear();
    GMARK_CSSOM_Outcome o{};
    EXPECT_EQ(gmark_cssom_document_set_conditions(w.d(), without, &o), GMARK_CSS_E_UNSUPPORTED) << "a metric that is not a length cannot answer `ex`";
    EXPECT_EQ(gmark_cssom_document_conditions(w.d()), with);
    EXPECT_EQ(gmark_cssom_document_generation(w.d()), g);
    EXPECT_TRUE(w.doc->events.empty());
    EXPECT_TRUE(log.calls.empty());
    EXPECT_TRUE(m.matches()) << "its answer is the one it had";
  }
  gmark_css_conditions_free(with);
  gmark_css_conditions_free(without);
}

TEST(CssomMediaQuery, TheNumberOfListsIsBoundedAndTheListsOutliveTheDocument) {
  GMARK_CSSOM_Media_Query_List * kept = nullptr;
  {
    World w([](GMARK_CSSOM_Config & cfg) { cfg.max_media_query_lists = 2; });
    Mql a(w.d(), "print"), b(w.d(), "screen");
    EXPECT_EQ(Mql(w.d(), "all").status, GMARK_CSS_E_LIMIT_CSSOM);
    ASSERT_EQ(gmark_cssom_match_media(w.d(), "screen", 6, &kept), GMARK_CSS_E_LIMIT_CSSOM);
    b.~Mql();
    new (&b) Mql(w.d(), "print");   // the freed slot is reusable
    EXPECT_EQ(b.status, GMARK_CSS_OK);
    ASSERT_EQ(gmark_cssom_match_media(w.d(), "screen", 6, &kept), GMARK_CSS_E_LIMIT_CSSOM);
    ASSERT_EQ(gmark_cssom_match_media(w.d(), "(min-width: 1px)", 16, &kept), GMARK_CSS_E_LIMIT_CSSOM);
  }
  World w2;
  ASSERT_EQ(gmark_cssom_match_media(w2.d(), "screen", 6, &kept), GMARK_CSS_OK);
  int finalized = 0;
  ASSERT_EQ(gmark_cssom_object_set_user(kept, &finalized, [](void * p, GMARK_CSSOM_Object_Kind kind) {
              EXPECT_EQ(kind, GMARK_CSSOM_OBJECT_MEDIA_QUERY_LIST);
              ++*static_cast<int *>(p);
            }), GMARK_CSS_OK);
  EXPECT_EQ(gmark_cssom_object_kind(kept), GMARK_CSSOM_OBJECT_MEDIA_QUERY_LIST);
  w2.doc->release();
  bool m = false;
  EXPECT_EQ(gmark_cssom_media_query_list_matches(kept, &m), GMARK_CSS_OK) << "the last answer";
  EXPECT_TRUE(m);
  EXPECT_EQ(finalized, 0);
  gmark_cssom_media_query_list_release(kept);
  EXPECT_EQ(finalized, 1);
}

TEST(CssomMediaQuery, AReferenceTakenToTheConditionsSurvivesTheChangeThatReplacesThem) {
  /* the borrowed pointer is invalid after the change (the header says so); the retained one is the caller's own, and the document's default conditions are the document's alone */
  Cond c800(800);
  UnmapAllocator ua;   // what the document frees is gone from the address space, so a reference that was not taken is seen to be read
  World w(nullptr, &ua.alloc);
  const GMARK_CSS_Conditions * borrowed = gmark_cssom_document_conditions(w.d());
  GMARK_CSS_Conditions * kept = gmark_cssom_document_conditions_retained(w.d());
  ASSERT_NE(kept, nullptr);
  EXPECT_EQ(kept, borrowed) << "the same object";
  EXPECT_EQ(gmark_cssom_document_conditions_retained(nullptr), nullptr);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.d(), c800.c, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(gmark_cssom_document_conditions(w.d()), c800.c);
  bool supported = false;
  EXPECT_EQ(gmark_css_conditions_supports(kept, "color", "red", &supported), GMARK_CSS_OK) << "the old object is whole: the document's let-go was not the last";
  EXPECT_TRUE(supported);
  gmark_css_conditions_free(kept);
}

TEST(CssomMediaQuery, SupportsIsAskedOfTheDocumentsConditions) {
  World w;
  bool r = false;
  ASSERT_EQ(gmark_cssom_supports(w.d(), "display", "grid", &r), GMARK_CSS_OK);
  EXPECT_TRUE(r);
  ASSERT_EQ(gmark_cssom_supports(w.d(), "display", "nonsense", &r), GMARK_CSS_OK);
  EXPECT_FALSE(r);
  ASSERT_EQ(gmark_cssom_supports(w.d(), "no-such-property", "1", &r), GMARK_CSS_OK);
  EXPECT_FALSE(r);
  const std::string t1 = "(display: grid) and (color: red)", t2 = "(foo: bar)", t3 = "display: grid";
  ASSERT_EQ(gmark_cssom_supports_text(w.d(), t1.data(), t1.size(), &r), GMARK_CSS_OK);
  EXPECT_TRUE(r);
  ASSERT_EQ(gmark_cssom_supports_text(w.d(), t2.data(), t2.size(), &r), GMARK_CSS_OK);
  EXPECT_FALSE(r);
  ASSERT_EQ(gmark_cssom_supports_text(w.d(), t3.data(), t3.size(), &r), GMARK_CSS_OK) << "a bare declaration is allowed";
  EXPECT_TRUE(r);
  EXPECT_EQ(gmark_cssom_supports(nullptr, "a", "b", &r), GMARK_CSS_E_INVALID);
  // the policy is the conditions object's: a document made with one that supports nothing
  GMARK_CSS_Support_Policy policy;
  std::memset(&policy, 0, sizeof policy);
  policy.property_supported = [](void *, GMARK_CSS_Property_Id) { return false; };
  GMARK_CSS_Conditions_Options o = gmark_css_conditions_options_default();
  o.policy = &policy;
  GMARK_CSS_Conditions * c = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(R(), &o, &c), GMARK_CSS_OK);
  World narrow([&](GMARK_CSSOM_Config & cfg) { cfg.conditions = c; });
  ASSERT_EQ(gmark_cssom_supports(narrow.d(), "display", "grid", &r), GMARK_CSS_OK);
  EXPECT_FALSE(r);
  gmark_css_conditions_free(c);
}

}  // namespace
