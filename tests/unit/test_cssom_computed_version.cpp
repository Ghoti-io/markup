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
 * The cached computed style as an object and its versions (css_cssom_computed.h: gmark_cssom_document_computed_style(),
 * gmark_cssom_document_computed_style_document_version() and gmark_cssom_document_computed_style_version()): the style is the one a read shows, the document version moves exactly when
 * the cache's state does, and the version of an element changes if and only if the value of its style does, across invalidations and evictions, for pseudo-elements too, with every
 * allocation failed in turn.
 */

#include <string>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

const char * kHtml =
    "<!DOCTYPE html><html><head><style id=s>"
    "div{color:red} #a{margin-top:3px} #b{margin-top:4px} #a.x{color:green} #b.x{color:blue} #p.w{width:10px} #p.q{color:black} p::before{color:red} #p.on::before{color:blue}"
    "</style></head><body><div id=p><span id=a>a</span><span id=b>b</span></div><div id=h><span id=i>i</span></div><p id=t>t</p></body></html>";

struct Vs {
  Layout lay;
  Cs m;
  explicit Vs(const std::string & html = kHtml, size_t bound = 0, const GMARK_Allocator * alloc = nullptr, bool hide = true)
      : m(html, [&](GMARK_CSSOM_Config & c) {
          lay.install(c);
          if (bound) {
            c.max_cached_styles = bound;
          }
        }, alloc) {
    if (hide) {
      lay.unrendered.insert(m.handle("#h"));
      lay.unrendered.insert(m.handle("#i"));
    }
  }
  uint64_t version(const char * selector, const char * pseudo = nullptr, GMARK_CSS_Status * status = nullptr) {
    uint64_t v = 12345;
    const GMARK_CSS_Status st = gmark_cssom_document_computed_style_version(m.d(), m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0, &v);
    if (status) {
      *status = st;
    }
    else {
      EXPECT_EQ(st, GMARK_CSS_OK) << selector;
    }
    return v;
  }
  uint64_t doc_version() {
    uint64_t v = 12345;
    EXPECT_EQ(gmark_cssom_document_computed_style_document_version(m.d(), &v), GMARK_CSS_OK);
    return v;
  }
  void set_class(const char * selector, const char * value) {
    set_attr(m.el(selector), "class", value);
  }
  /// The color and margin of an element's cached style, through a style object.
  std::string text(const char * selector, const char * pseudo = nullptr) {
    GMARK_CSS_Computed_Style * s = nullptr;
    const GMARK_CSS_Status st = gmark_cssom_document_computed_style(m.d(), m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0, &s);
    EXPECT_EQ(st, GMARK_CSS_OK);
    if (!s) {
      return "<none>";
    }
    unsigned char h[GMARK_CSS_COMPUTED_HASH_LENGTH];
    EXPECT_EQ(gmark_css_computed_hash(s, h), GMARK_CSS_OK);
    gmark_css_computed_free(s);
    return std::string(reinterpret_cast<char *>(h), sizeof h);
  }
};

/* A value that stays the same and starts or stops resting on an assumed font metric (css_computed.h) has a new version: what a caller decided about a version holds while the version does. */
TEST(CssomComputedVersion, AMarkOfAnAssumedMetricMovesTheVersionThoughTheValueStays) {
  Vs v("<!DOCTYPE html><html><head><style>#a{width:8px} #a.x{width:1ex} #a.y{width:8.0px} #a.v{--w:1ex;width:8px}</style></head><body><div id=a>a</div></body></html>");
  const uint64_t written = v.version("#a");
  const std::string hash = v.text("#a");
  v.set_class("#a", "x");
  EXPECT_EQ(v.text("#a"), hash) << "1ex of the 16px font with nothing to measure it is 8px: the same value";
  const uint64_t guessed = v.version("#a");
  EXPECT_NE(guessed, written);
  GMARK_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(v.m.d(), v.m.handle("#a"), nullptr, 0, &s), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_computed_assumed(s, gmark_css_registry_find_property(R(), "width", 5)), (uint32_t)GMARK_CSS_ASSUMED_EX);
  gmark_css_computed_free(s);
  EXPECT_EQ(v.version("#a"), guessed) << "asked again";
  v.set_class("#a", "x z");
  EXPECT_EQ(v.version("#a"), guessed) << "recomputed with the same value and the same marks";
  v.set_class("#a", "y");
  const uint64_t again = v.version("#a");
  EXPECT_NE(again, guessed);
  v.set_class("#a", "");
  EXPECT_EQ(v.version("#a"), again) << "no mark and the same value: the value alone decides";
}

/* ---- a pseudo-element of a pseudo-element ---------------------------------------------------------------------------------------------------------------- */

const char * kNested =
    "<!DOCTYPE html><html><head><style>p::before{content:'b';display:list-item;color:rgb(1, 2, 3);font-size:20px} p::before::marker{content:'m'} p::marker{color:rgb(200, 0, 0)}"
    "p.x::before::marker{color:rgb(9, 9, 9)} p::after{content:'a'} p::after::marker{content:'z'}</style></head><body><p id=t>t</p></body></html>";

/// A longhand of the cached computed style of a pseudo-element as text, "<none>" with no style.
std::string longhand(Vs & v, const char * pseudo, const char * property) {
  GMARK_CSS_Computed_Style * s = nullptr;
  EXPECT_EQ(gmark_cssom_document_computed_style(v.m.d(), v.m.handle("#t"), pseudo, std::strlen(pseudo), &s), GMARK_CSS_OK) << pseudo;
  if (!s) {
    return "<none>";
  }
  const GMARK_CSS_Value * root = gmark_css_computed_root(s, gmark_css_registry_find_property(R(), property, std::strlen(property)));
  std::string out = "<no value>";
  char * text = nullptr;
  size_t n = 0;
  if (root && gmark_css_serialize_value_buffer(root, nullptr, &text, &n) == GMARK_CSS_OK) {
    out.assign(text, n);
    gmark_css_serialize_buffer_free(nullptr, text);
  }
  gmark_css_computed_free(s);
  return out;
}

/* CSS Pseudo-Elements 4: "The ::before::marker or ::after::marker selectors are valid, and can be used to represent the marker of a ::before or ::after pseudo-element". Its originating element,
   which it inherits from, is that pseudo-element. */
TEST(CssomComputedVersion, TheMarkerOfABeforeInheritsFromTheBeforeAndHasItsOwnRules) {
  Vs v(kNested);
  for (const char * pseudo : {"::before::marker", ":before::marker"}) {
    EXPECT_EQ(longhand(v, pseudo, "color"), "rgb(1, 2, 3)") << pseudo << ": the ::before's, and not the p::marker rule's";
    EXPECT_EQ(longhand(v, pseudo, "font-size"), "20px") << pseudo;
    EXPECT_EQ(longhand(v, pseudo, "content"), "\"m\"") << pseudo;
  }
  EXPECT_EQ(longhand(v, "::marker", "color"), "rgb(200, 0, 0)");
  EXPECT_EQ(longhand(v, "::after::marker", "content"), "none") << "the ::after is not a list item";
  for (const char * pseudo : {"::marker::marker", "::before::before", "::first-line::marker", "::before::marker ", "::before:hover"}) {
    EXPECT_EQ(longhand(v, pseudo, "color"), "<none>") << pseudo;
  }
  /* CSSOM's getComputedStyle() takes one <pseudo-element-selector> */
  for (const char * pseudo : {"::before::marker", "::after::marker"}) {
    Decl d = v.m.computed("#t", pseudo);
    ASSERT_NE(d.d, nullptr) << pseudo;
    bool empty = false;
    EXPECT_EQ(gmark_cssom_computed_is_empty(d.d, &empty), GMARK_CSS_OK);
    EXPECT_TRUE(empty) << pseudo;
  }
  GMARK_CSS_Computed_Style * after = nullptr;
  ASSERT_EQ(gmark_cssom_document_after_change_style(v.m.d(), v.m.handle("#t"), "::before::marker", 16, &after), GMARK_CSS_OK);
  EXPECT_NE(after, nullptr);
  gmark_css_computed_free(after);
}

TEST(CssomComputedVersion, ANestedPseudoElementHasAVersionOfItsOwn) {
  Vs v(kNested);
  const uint64_t nested = v.version("#t", "::before::marker");
  const uint64_t before = v.version("#t", "::before");
  const uint64_t marker = v.version("#t", "::marker");
  EXPECT_NE(nested, 0u);
  EXPECT_NE(nested, before);
  EXPECT_NE(nested, marker);
  EXPECT_EQ(v.version("#t", ":before::marker"), nested) << "one pseudo-element in both spellings";
  v.set_class("#t", "y");
  EXPECT_EQ(v.version("#t", "::before::marker"), nested) << "recomputed to the same value";
  v.set_class("#t", "x");
  EXPECT_NE(v.version("#t", "::before::marker"), nested);
  EXPECT_EQ(v.version("#t", "::before"), before);
  EXPECT_EQ(v.version("#t", "::marker"), marker);
}

/* ---- the style ------------------------------------------------------------------------------------------------------------------------------------------ */

TEST(CssomComputedVersion, TheStyleIsTheOneAReadShowsAndIsCached) {
  Vs v;
  GMARK_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(v.m.d(), v.m.handle("#a"), nullptr, 0, &s), GMARK_CSS_OK);
  ASSERT_NE(s, nullptr);
  const GMARK_CSS_Property_Id mt = gmark_css_registry_find_property(R(), "margin-top", 10);
  const GMARK_CSS_Value * root = gmark_css_computed_root(s, mt);
  ASSERT_NE(root, nullptr);
  gmark_css_computed_free(s);
  Decl d = v.m.computed("#a");
  EXPECT_EQ(get(d.d, "margin-top"), "3px");
  const uint64_t computes = v.m.dc().computed_computes;
  const std::string first = v.text("#a");
  EXPECT_EQ(v.m.dc().computed_computes, computes) << "the style of the declaration's read is the cached one: nothing is computed again";
  EXPECT_EQ(v.text("#a"), first);
  EXPECT_NE(v.text("#b"), first);
}

TEST(CssomComputedVersion, ANotRenderedElementAndAPseudoThatIsNotOneHaveNoStyle) {
  Vs v;
  GMARK_CSS_Computed_Style * s = reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1);
  EXPECT_EQ(gmark_cssom_document_computed_style(v.m.d(), v.m.handle("#i"), nullptr, 0, &s), GMARK_CSS_OK);
  EXPECT_EQ(s, nullptr);
  for (const char * p : {"::nonsense", "::slotted(a)", "::part(x)", ":hover"}) {
    s = reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1);
    EXPECT_EQ(gmark_cssom_document_computed_style(v.m.d(), v.m.handle("#a"), p, std::strlen(p), &s), GMARK_CSS_OK) << p;
    EXPECT_EQ(s, nullptr) << p;
    uint64_t n = 7;
    EXPECT_EQ(gmark_cssom_document_computed_style_version(v.m.d(), v.m.handle("#a"), p, std::strlen(p), &n), GMARK_CSS_OK) << p;
    EXPECT_EQ(n, 0u) << p;
  }
  uint64_t n = 7;
  EXPECT_EQ(gmark_cssom_document_computed_style_version(v.m.d(), v.m.handle("#i"), nullptr, 0, &n), GMARK_CSS_OK);
  EXPECT_EQ(n, 0u);
}

TEST(CssomComputedVersion, BadArgumentsAreInvalid) {
  Vs v;
  const void * a = v.m.handle("#a");
  GMARK_CSS_Computed_Style * s = nullptr;
  uint64_t n = 99;
  EXPECT_EQ(gmark_cssom_document_computed_style(nullptr, a, nullptr, 0, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_computed_style(v.m.d(), nullptr, nullptr, 0, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_computed_style(v.m.d(), a, nullptr, 0, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_computed_style(v.m.d(), a, nullptr, 3, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(s, nullptr);
  EXPECT_EQ(gmark_cssom_document_computed_style_version(nullptr, a, nullptr, 0, &n), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_computed_style_version(v.m.d(), nullptr, nullptr, 0, &n), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_computed_style_version(v.m.d(), a, nullptr, 0, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_computed_style_version(v.m.d(), a, nullptr, 3, &n), GMARK_CSS_E_INVALID);
  EXPECT_EQ(n, 99u) << "written only on success";
  EXPECT_EQ(gmark_cssom_document_computed_style_document_version(nullptr, &n), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_computed_style_document_version(v.m.d(), nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(n, 99u);
}

/* ---- the document version ------------------------------------------------------------------------------------------------------------------------------- */

TEST(CssomComputedVersion, TheDocumentVersionMovesWhenTheTreeDoesAndOnlyThen) {
  Vs v;
  const uint64_t d0 = v.doc_version();
  EXPECT_NE(d0, 0u);
  EXPECT_EQ(v.doc_version(), d0);
  (void)v.text("#a");
  (void)v.version("#b");
  EXPECT_EQ(v.doc_version(), d0) << "reading styles moves nothing";
  GMARK_CSS_Computed_Style * after = nullptr;
  ASSERT_EQ(gmark_cssom_document_after_change_style(v.m.d(), v.m.handle("#a"), nullptr, 0, &after), GMARK_CSS_OK);
  gmark_css_computed_free(after);
  EXPECT_EQ(v.doc_version(), d0) << "the after-change style drops the cache, and nothing a style is made from moved";
  v.set_class("#b", "x");
  const uint64_t d1 = v.doc_version();
  EXPECT_NE(d1, d0);
  EXPECT_EQ(v.doc_version(), d1);
}

TEST(CssomComputedVersion, TheDocumentVersionMovesWhenTheSheetsDo) {
  Vs v;
  const uint64_t d0 = v.doc_version();
  GMARK_CSSOM_Sheet * sh = v.m.sheet(v.m.el("#s"));
  ASSERT_NE(sh, nullptr);
  const char * rule = "#a{margin-top:9px}";
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sh, rule, std::strlen(rule), 0, nullptr, nullptr), GMARK_CSS_OK);
  gmark_cssom_sheet_release(sh);
  EXPECT_NE(v.doc_version(), d0);
}

/* ---- the version of an element -------------------------------------------------------------------------------------------------------------------------- */

TEST(CssomComputedVersion, AnIdenticalRecomputeKeepsTheVersionAndARealChangeMovesIt) {
  Vs v;
  const uint64_t a0 = v.version("#a");
  EXPECT_NE(a0, 0u);
  EXPECT_EQ(v.version("#a"), a0) << "nothing moved";
  const uint64_t doc = v.doc_version();
  const uint64_t computes = v.m.dc().computed_computes;
  set_attr(v.m.el("#a"), "title", "irrelevant");   /* the tree moved: the cache is dropped and the style is made again, with the same value */
  EXPECT_EQ(v.version("#a"), a0) << "an identical recompute";
  EXPECT_GT(v.m.dc().computed_computes, computes) << "the style was made again";
  EXPECT_NE(v.doc_version(), doc);
  v.set_class("#a", "x");   /* color: green */
  const uint64_t a1 = v.version("#a");
  EXPECT_NE(a1, a0) << "a real change";
  EXPECT_NE(a1, 0u);
  v.set_class("#a", "");
  const uint64_t a2 = v.version("#a");
  EXPECT_NE(a2, a1);
  EXPECT_NE(a2, a0) << "a version is never made twice: a value that comes back is a new version";
}

TEST(CssomComputedVersion, ASiblingsChangeDoesNotMoveTheVersionButTheChangedElementsDoes) {
  Vs v;
  const uint64_t a0 = v.version("#a");
  const uint64_t b0 = v.version("#b");
  const uint64_t t0 = v.version("#t");
  v.set_class("#b", "x");
  EXPECT_EQ(v.version("#a"), a0);
  EXPECT_NE(v.version("#b"), b0);
  EXPECT_EQ(v.version("#t"), t0);
}

TEST(CssomComputedVersion, AChangeToAnAncestorMovesTheVersionOfWhatInheritsIt) {
  Vs v;
  const uint64_t a0 = v.version("#a");
  const uint64_t p0 = v.version("#p");
  v.set_class("#p", "w");   /* width: not inherited */
  EXPECT_NE(v.version("#p"), p0);
  EXPECT_EQ(v.version("#a"), a0) << "a property the child does not inherit";
  const uint64_t p1 = v.version("#p");
  v.set_class("#p", "q");   /* color: inherited, so #a and #b change too (#a's own color is not set, #b's is not) */
  EXPECT_NE(v.version("#p"), p1);
  EXPECT_NE(v.version("#a"), a0) << "the child inherits the color";
}

TEST(CssomComputedVersion, TheVersionSurvivesAnEvictionAndAnIdenticalRecompute) {
  std::string html = "<!DOCTYPE html><html><head><style>div{color:red} #leaf{margin-top:2px}</style></head><body>";
  for (int i = 0; i < 12; i++) {
    html += "<div>";
  }
  html += "<p id=leaf>x</p><p id=other>y</p>";
  for (int i = 0; i < 12; i++) {
    html += "</div>";
  }
  html += "</body></html>";
  Vs v(html, 3, nullptr, false);
  const uint64_t l0 = v.version("#leaf");
  EXPECT_NE(l0, 0u);
  const uint64_t evictions = v.m.dc().computed_cache_evictions;
  EXPECT_GT(evictions, 0u) << "the bound is smaller than the chain";
  EXPECT_LE(v.m.dc().cached_styles, 3u);
  (void)v.text("#other");
  (void)v.text("#leaf");
  EXPECT_EQ(v.version("#leaf"), l0) << "evicted, made again, the same value, the same version";
  EXPECT_GT(v.m.dc().computed_cache_evictions, evictions);
  /* and a change is still seen through the bound */
  set_attr(v.m.el("#leaf"), "style", "margin-top: 5px");
  EXPECT_NE(v.version("#leaf"), l0);
}

TEST(CssomComputedVersion, APseudoElementHasItsOwnVersion) {
  Vs v;
  const uint64_t e0 = v.version("#p");
  const uint64_t b0 = v.version("#p", "::before");
  EXPECT_NE(b0, 0u);
  EXPECT_EQ(v.version("#p", "::before"), b0);
  EXPECT_EQ(v.version("#p", ":before"), b0) << "the one-colon spelling is the same pseudo-element";
  v.set_class("#p", "on");   /* #p.on::before{color:blue}: the pseudo-element's color, and not the element's */
  EXPECT_NE(v.version("#p", "::before"), b0);
  EXPECT_EQ(v.version("#p"), e0);
  const uint64_t b1 = v.version("#p", "::before");
  v.set_class("#p", "w");   /* the element's width, not the pseudo-element's, which is back at red */
  EXPECT_NE(v.version("#p"), e0);
  EXPECT_NE(v.version("#p", "::before"), b1);
  EXPECT_EQ(v.version("#p", "::before"), v.version("#p", "::before"));
  EXPECT_EQ(v.text("#p", "::before") == v.text("#p"), false);
}

TEST(CssomComputedVersion, AnElementThatIsNotRenderedHasVersionZeroAndComesBackWithANewOne) {
  Vs v;
  const uint64_t i0 = v.version("#a");
  v.lay.unrendered.insert(v.m.handle("#a"));
  set_attr(v.m.el("#a"), "title", "t");
  EXPECT_EQ(v.version("#a"), 0u);
  v.lay.unrendered.erase(v.m.handle("#a"));
  set_attr(v.m.el("#a"), "title", "u");
  const uint64_t i1 = v.version("#a");
  EXPECT_NE(i1, 0u);
  EXPECT_NE(i1, i0);
}

TEST(CssomComputedVersion, ReleasingAnElementForgetsItsVersionsAndAReusedHandleGetsANewOne) {
  Vs v;
  const uint64_t a0 = v.version("#a");
  const uint64_t b0 = v.version("#p", "::before");
  gmark_cssom_document_element_released(v.m.d(), v.m.handle("#a"));
  gmark_cssom_document_element_released(v.m.d(), v.m.handle("#p"));
  EXPECT_NE(v.version("#a"), a0);
  EXPECT_NE(v.version("#p", "::before"), b0);
}

/* ---- the version stands until something moves -------------------------------------------------------------------------------------------------------------- */

/* A style is made and hashed for the first question about it in a state of the document, and for no later one: neither the same element's, nor a pseudo-element's, nor after the cache dropped
   the style. */
TEST(CssomComputedVersion, AStyleIsHashedOnceInAStateOfTheDocument) {
  for (const size_t bound : {size_t{0}, size_t{2}}) {
    Vs v(kNested, bound);
    const char * const pseudos[] = {nullptr, "::before", ":before", "::before::marker", "::first-line"};
    uint64_t seen[5] = {};
    const uint64_t none = v.m.dc().computed_version_hashes;
    for (int i = 0; i < 5; i++) {
      seen[i] = v.version("#t", pseudos[i]);
    }
    EXPECT_EQ(seen[1], seen[2]);
    EXPECT_EQ(v.m.dc().computed_version_hashes, none + 4) << "`:before` is `::before`";
    if (bound) {
      for (const char * other : {"head", "style", "body"}) {
        (void)v.text(other);
      }
      EXPECT_GT(v.m.dc().computed_cache_evictions, 0u);
    }
    const uint64_t computes = v.m.dc().computed_computes;
    for (int again = 0; again < 3; again++) {
      for (int i = 0; i < 5; i++) {
        EXPECT_EQ(v.version("#t", pseudos[i]), seen[i]) << i;
      }
    }
    EXPECT_EQ(v.m.dc().computed_version_hashes, none + 4) << bound;
    EXPECT_EQ(v.m.dc().computed_computes, computes) << bound << ": no style is made to answer";
  }
}

/* Whatever may move a style has it looked at again, and the version of one that did not change stays. */
TEST(CssomComputedVersion, AVersionThatStoodIsComparedAgainAfterEachThingThatMayMoveIt) {
  Vs v;
  const auto ask = [&](const char * what, bool moves) {
    static const char * const pseudos[] = {nullptr, "::before"};
    static uint64_t last[2];
    for (int i = 0; i < 2; i++) {
      const uint64_t hashes = v.m.dc().computed_version_hashes;
      const uint64_t now = v.version("#p", pseudos[i]);
      EXPECT_EQ(v.m.dc().computed_version_hashes, hashes + 1) << what << " " << i;
      EXPECT_EQ(v.version("#p", pseudos[i]), now) << what << " " << i;
      EXPECT_EQ(now != last[i], moves) << what << " " << i;
      last[i] = now;
    }
  };
  ask("the first time", true);
  gmark_cssom_document_tree_changed(v.m.d());
  ask("the tree, by a call", false);
  gmark_cssom_document_containers_changed(v.m.d());
  ask("the containers", false);
  ASSERT_EQ(gmark_cssom_document_track_container_reads(v.m.d(), true), GMARK_CSS_OK);
  ask("the report of container reads", false);
  v.set_class("#a", "x");
  ask("another element's attribute", false);
  set_attr(v.m.el("#p"), "style", "font-size: 31px");
  ask("the element, and what its pseudo-element inherits", true);
  ASSERT_EQ(gmark_cssom_document_set_compute_context(v.m.d(), nullptr), GMARK_CSS_OK);
  ask("the compute context", false);
}

/* A callback of the read moves the containers and reads another style, which begins the next state: the style the outer read is making is of the state before, so its version does not stand. */
TEST(CssomComputedVersion, AVersionMadeWhileTheStateMovedDoesNotStand) {
  struct Moving {
    GMARK_CSSOM_Layout_Interface iface{};
    GMARK_CSSOM_Document * document = nullptr;
    const void * other = nullptr;
    int calls = 0;
  } moving;
  moving.iface.size = sizeof moving.iface;
  moving.iface.user = &moving;
  moving.iface.timeline_version = [](void *) -> uint64_t { return 0; };
  moving.iface.animation_time = [](void * user, const void *, const GMARK_CSS_Selector_List *, const GMARK_CSS_Anim_Effect *, double * ms, bool * known) {
    Moving * self = static_cast<Moving *>(user);
    *ms = 10;
    *known = true;
    if (self->document && self->calls++ == 0) {
      uint64_t inner = 0;
      gmark_cssom_document_containers_changed(self->document);
      EXPECT_EQ(gmark_cssom_document_computed_style_version(self->document, self->other, nullptr, 0, &inner), GMARK_CSS_OK);
    }
    return GMARK_CSS_OK;
  };
  Cs m("<!DOCTYPE html><html><head><style>@keyframes k{from{width:1px}to{width:9px}} #a{animation:k 1s}</style></head><body><p id=a>a</p><p id=b>b</p></body></html>",
      [&](GMARK_CSSOM_Config & c) { c.layout = &moving.iface; });
  moving.document = m.d();
  moving.other = m.handle("#b");
  uint64_t first = 0, second = 0;
  ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), m.handle("#a"), nullptr, 0, &first), GMARK_CSS_OK);
  EXPECT_GT(moving.calls, 0);
  const uint64_t hashes = m.dc().computed_version_hashes;
  ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), m.handle("#a"), nullptr, 0, &second), GMARK_CSS_OK);
  EXPECT_EQ(m.dc().computed_version_hashes, hashes + 1);
  EXPECT_EQ(second, first);
  ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), m.handle("#a"), nullptr, 0, &second), GMARK_CSS_OK);
  EXPECT_EQ(m.dc().computed_version_hashes, hashes + 1) << "that one stands";
}

/* ---- allocation failure --------------------------------------------------------------------------------------------------------------------------------- */

/* Every allocation of the first read and of the first version is failed in turn: a failure is E_OOM with nothing written and nothing leaked, and the next call with memory gives the healthy
   answer (a version that is not zero, and the same one when asked again). */
TEST(CssomComputedVersion, EveryAllocationOfAVersionAndOfAStyleIsFailedInTurn) {
  for (int what = 0; what < 7; what++) {   /* 5: a version that stands; 6: one to compare again */
    size_t failed_runs = 0;
    for (size_t n = 1; n < 4000; n++) {
      FaultAllocator fa;
      bool fired = false;
      {
        Vs v(kHtml, 0, &fa.alloc);
        (void)v.text("#t");   /* the compute context is made: the sweep is of the read */
        const char * selector = what == 2 || what > 4 ? "#p" : what > 2 ? "#t" : "#a";
        const void * h = v.m.handle(selector);
        const char * pseudo = what == 2 || what > 4 ? "::before" : what > 2 ? "::before::marker" : nullptr;
        const bool style = what == 1 || what == 4;
        const size_t pl = pseudo ? std::strlen(pseudo) : 0;
        const uint64_t before = what > 4 ? v.version(selector, pseudo) : 0;
        if (what == 6) {
          gmark_cssom_document_tree_changed(v.m.d());
        }
        uint64_t ver = 777;
        GMARK_CSS_Computed_Style * s = reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1);
        GMARK_CSS_Status st;
        fa.arm(n);
        if (style) {
          st = gmark_cssom_document_computed_style(v.m.d(), h, pseudo, pl, &s);
        }
        else {
          st = gmark_cssom_document_computed_style_version(v.m.d(), h, pseudo, pl, &ver);
        }
        fa.disarm();
        fired = fa.failed;
        if (st != GMARK_CSS_OK) {
          failed_runs++;
          EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
          if (style) {
            EXPECT_EQ(s, reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1)) << "written only on success";
          }
          else {
            EXPECT_EQ(ver, 777u) << "written only on success";
          }
        }
        else if (style) {
          gmark_css_computed_free(s);
        }
        if (!style) {
          const uint64_t first = v.version(selector, pseudo);
          EXPECT_NE(first, 0u);
          if (before) {
            EXPECT_EQ(first, before) << "a failure on the way forgets nothing";
          }
          EXPECT_EQ(v.version(selector, pseudo), first);
          if (st == GMARK_CSS_OK) {
            EXPECT_EQ(first, ver) << "the version a tolerated failure gave is the one that stands";
          }
        }
      }
      EXPECT_TRUE(fa.live.empty()) << "a leak after failing allocation " << n;
      EXPECT_EQ(fa.bad_frees, 0u);
      if (!fired) {
        break;
      }
    }
    EXPECT_GT(failed_runs, 0u);
  }
}

/* The custom properties are not hashed anew for each element, but by parts that styles share; the version is of the value all the same, whatever shape the map of them has: a name hidden
 * again is as one never set, and a context made anew (whose map is balanced by another seed) changes nothing. */
TEST(CssomComputedVersion, ACustomPropertyAboveMovesTheVersionsBelowAndOnlyAChangeOfTheValueDoes) {
  std::string top = "--x:1";
  for (int i = 0; i < 40; i++) {
    top += ";--k" + std::to_string(i) + ":" + std::to_string(i);
  }
  Vs v("<!DOCTYPE html><html><head><style id=s>div{color:red}</style></head><body><div id=p style='" + top + "'><div id=m><span id=a>a</span></div></div></body></html>", 0, nullptr, false);
  const uint64_t first = v.version("#a");
  const uint64_t top_first = v.version("#p");
  set_attr(v.m.el("#p"), "style", top + ";--x:2");
  ASSERT_EQ(v.m.sync(), GMARK_CSS_OK);
  const uint64_t changed = v.version("#a");
  EXPECT_NE(changed, first);
  EXPECT_NE(v.version("#p"), top_first);
  set_attr(v.m.el("#p"), "style", top);
  ASSERT_EQ(v.m.sync(), GMARK_CSS_OK);
  const uint64_t back = v.version("#a");
  EXPECT_NE(back, changed);
  EXPECT_NE(back, first) << "versions are never given twice";
  /* a name declared above and hidden again on the element is not in its value: the map holds it, hidden */
  set_attr(v.m.el("#p"), "style", top + ";--gone:1");
  set_attr(v.m.el("#m"), "style", "--gone:initial");
  ASSERT_EQ(v.m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(v.version("#a"), back);
  EXPECT_NE(v.version("#p"), top_first);
  /* a registration moves the values out of the map into the registered ones, and a rule rebuilds the context: the values are the same */
  GMARK_CSSOM_Sheet * sheet = v.m.sheet(v.m.el("#s"));
  ASSERT_NE(sheet, nullptr);
  const char * const rule = "@property --k7 { syntax: \"*\"; inherits: true }";
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, rule, std::strlen(rule), 0, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(v.version("#a"), back);
  EXPECT_GT(v.m.dc().property_registrations, 0u);
  /* and the value of a registered one is of the value too */
  set_attr(v.m.el("#p"), "style", top + ";--gone:1;--k7:seven");
  ASSERT_EQ(v.m.sync(), GMARK_CSS_OK);
  EXPECT_NE(v.version("#a"), back);
  gmark_cssom_sheet_release(sheet);
}

}  // namespace
