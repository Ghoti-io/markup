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
 * `getComputedStyle()` under CSS Transitions (css_cssom_core.h, GMARK_CSSOM_Layout_Interface::transitions and ::transition_version; css_cssom_computed.h, the transition tracker and
 * gmark_cssom_document_after_change_style()): the value of a property that is transitioning is its current value at the tracker's time, a transition starts on a style change event and not
 * on a read, and a transition of an inherited property is inherited.
 */

#include <cmath>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

/// A page, a tracker over its document and the layout hooks that give the tracker's sets.
struct Tr {
  GMARK_CSSOM_Layout_Interface iface{};
  GMARK_CSSOM_Transition_Tracker * tracker = nullptr;
  const GMARK_Allocator * alloc_;
  Cs m;
  explicit Tr(const std::string & html, bool hooks = true, const GMARK_Allocator * alloc = nullptr, bool version = true, const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr)
      : alloc_(alloc), m(html, [this, hooks, version, &tweak](GMARK_CSSOM_Config & c) {
          iface.size = sizeof iface;
          iface.user = this;
          iface.transitions = &Tr::sets;
          iface.transition_version = version ? &Tr::ver : nullptr;   /* the document copies the interface when it is made: a hook cleared afterwards is still called */
          if (hooks) {
            c.layout = &iface;
          }
          if (tweak) {
            tweak(c);
          }
        }, alloc) {
    EXPECT_EQ(gmark_cssom_transition_tracker_new(m.doc->d, alloc_, &tracker), GMARK_CSS_OK);
  }
  Tr(const Tr &) = delete;
  Tr & operator=(const Tr &) = delete;
  ~Tr() {
    gmark_cssom_transition_tracker_free(tracker);
  }
  static GMARK_CSS_Status sets(void * user, const void * element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Transition_Set ** set, double * ms) {
    Tr * self = static_cast<Tr *>(user);
    if (!self->tracker) {
      *set = nullptr;
      *ms = 0;
      return GMARK_CSS_OK;
    }
    return gmark_cssom_transition_tracker_lookup(self->tracker, element, pseudo, set, ms);
  }
  static uint64_t ver(void * user) {
    return gmark_cssom_transition_tracker_version(static_cast<Tr *>(user)->tracker);
  }
  void flush(const char * selector, const char * pseudo = nullptr) {
    ASSERT_EQ(gmark_cssom_transition_tracker_flush(tracker, m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0), GMARK_CSS_OK);
  }
  void at(double ms) {
    gmark_cssom_transition_tracker_set_time(tracker, ms);
  }
  void set_class(const char * selector, const std::string & value) {
    GMARK_Tree_Node * e = m.el(selector);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "class", value.data(), value.size()), GMARK_TREE_OK);
  }
  std::string width(const char * selector, const char * pseudo = nullptr, const char * property = "width") {
    Decl d = m.computed(selector, pseudo);
    return d.d ? get(d.d, property) : "<no declaration>";
  }
};

std::string page(const std::string & css, const std::string & body = "<div id=t></div>") {
  return "<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body>" + body + "</body></html>";
}

const char * kBox = "#t { width: 100px; transition: width 1s linear } #t.on { width: 200px }";

/* Anchor Positioning 1, "Applying Position Fallback": the styles of the option a layout settles on "affect computed values (and can trigger transitions/etc)" */
TEST(CssomTransition, RecordingAPositionOptionStartsTransitions) {
  Tr t(page("#t { position: absolute; top: 0px; transition: top 1s linear; position-try-fallbacks: --r } @position-try --r { top: 100px }"));
  t.flush("#t");
  ASSERT_EQ(gmark_cssom_document_set_position_option(t.m.d(), t.m.handle("#t"), nullptr, 0, 0, nullptr), GMARK_CSS_OK);
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "top"), "50px");
  t.at(2000);
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "top"), "100px");
  ASSERT_EQ(gmark_cssom_document_set_position_option(t.m.d(), t.m.handle("#t"), nullptr, 0, GMARK_CSS_POSITION_OPTION_NONE, nullptr), GMARK_CSS_OK);
  t.flush("#t");
  t.at(2500);
  EXPECT_EQ(t.width("#t", nullptr, "top"), "50px");
}

/* a callback that releases the element while its option is being recorded leaves nothing recorded for the address */
TEST(CssomTransition, NothingIsRecordedForAnElementReleasedWhileItIsBeingRecorded) {
  static Tr * self = nullptr;
  static const void * target = nullptr;
  Tr t(page("#t { position: absolute; position-try-fallbacks: flip-block }"), true, nullptr, false, [](GMARK_CSSOM_Config & c) {
    static GMARK_CSSOM_Layout_Interface iface;
    iface = *c.layout;
    iface.transitions = [](void *, const void *, const GMARK_CSS_Selector_List *, const GMARK_CSS_Transition_Set ** set, double * ms) {
      *set = nullptr;
      *ms = 0;
      if (self) {
        gmark_cssom_document_element_released(self->m.d(), target);
      }
      return GMARK_CSS_OK;
    };
    c.layout = &iface;
  });
  target = t.m.handle("#t");
  self = &t;
  ASSERT_EQ(gmark_cssom_document_set_position_option(t.m.d(), target, nullptr, 0, 0, nullptr), GMARK_CSS_OK);
  self = nullptr;
  size_t index = 0;
  ASSERT_EQ(gmark_cssom_document_position_option(t.m.d(), target, nullptr, 0, &index, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(index, GMARK_CSS_POSITION_OPTION_NONE);
}

/* a callback of a read sees the styles being made of what was recorded when the read began */
TEST(CssomTransition, APositionOptionIsNotRecordedFromInsideARead) {
  static Tr * self = nullptr;
  static GMARK_CSS_Status seen = GMARK_CSS_OK;
  Tr t(page("#t { position: absolute; position-try-fallbacks: flip-block }"), true, nullptr, false, [](GMARK_CSSOM_Config & c) {
    static GMARK_CSSOM_Layout_Interface iface;
    iface = *c.layout;
    iface.transitions = [](void *, const void * element, const GMARK_CSS_Selector_List *, const GMARK_CSS_Transition_Set ** set, double * ms) {
      *set = nullptr;
      *ms = 0;
      if (self) {
        seen = gmark_cssom_document_set_position_option(self->m.d(), element, nullptr, 0, 0, nullptr);
      }
      return GMARK_CSS_OK;
    };
    c.layout = &iface;
  });
  self = &t;
  t.width("#t", nullptr, "top");
  self = nullptr;
  EXPECT_EQ(seen, GMARK_CSS_E_INVALID);
}

/* "When a style change event occurs, implementations must start transitions based on the computed values that changed in that event": the change of class is the change, the flush is the
   event, and the read after it shows the current value at the time the caller gives. */
/* Positioned Layout 4, "overlay": "overlay/auto is interpolated as a discrete step where values of p such that 0 < p < 1 map to overlay/auto"; the transition holds an element
   in the top layer after it has been asked to leave. */
const void * g_top_layer_element = nullptr;

TEST(CssomTransition, ATransitionOfOverlayHoldsAutoAfterTheElementLeavesTheTopLayer) {
  static GMARK_CSS_Element_Interface table;
  Tr t(page("#t { transition: overlay 1s linear allow-discrete }"), true, nullptr, true, [](GMARK_CSSOM_Config & c) {
    table = *c.element_interface;
    table.top_layer = [](void *, GMARK_CSS_Element_Handle e) { return static_cast<const void *>(e) == g_top_layer_element; };
    c.element_interface = &table;
  });
  g_top_layer_element = t.m.handle("#t");
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "overlay"), "auto");
  g_top_layer_element = nullptr;
  gmark_cssom_document_tree_changed(t.m.d());
  t.flush("#t");
  for (const double ms : {10.0, 250.0, 750.0, 990.0}) {
    t.at(ms);
    EXPECT_EQ(t.width("#t", nullptr, "overlay"), "auto") << ms;
  }
  t.at(1001);
  EXPECT_EQ(t.width("#t", nullptr, "overlay"), "none");
}

TEST(CssomTransition, AClassChangeStartsATransitionAtTheNextEventAndTheReadShowsItsCurrentValue) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "100px");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "100px") << "at the start time the current value is the start value";
  t.at(250);
  EXPECT_EQ(t.width("#t"), "125px") << "the time moved, and the tracker's version moved the key of the cached style with it";
  t.at(500);
  EXPECT_EQ(t.width("#t"), "150px");
  t.at(1000);
  EXPECT_EQ(t.width("#t"), "200px");
}

/* A read is not an event: without a flush the new value shows at once, as it does in a document with no transitions. */
TEST(CssomTransition, WithoutAnEventTheNewValueIsTheValue) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  EXPECT_EQ(t.width("#t"), "200px");
}

/* "If an element is not in the document during that style change event or was not in the document during the previous style change event, then transitions are not started for that
   element": the first event an element is in starts nothing. */
TEST(CssomTransition, TheFirstEventOfAnElementStartsNothing) {
  Tr t(page(kBox, "<div id=t class=on></div>"));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "200px");
  t.at(100);
  EXPECT_EQ(t.width("#t"), "200px");
}

/* The pseudo-element is an element for this: the page transition-test of css-pseudo, `all 2s -1s linear` on ::marker, from one value to another, is half way at once. */
TEST(CssomTransition, APseudoElementTransitionsToo) {
  Tr t(page("li { display: list-item } li::marker { transition: all 2s -1s linear; color: rgb(0, 0, 0) } li.to::marker { color: rgb(100, 100, 100) }", "<ul><li id=t>x</li></ul>"));
  t.at(0);
  t.flush("#t", "::marker");
  t.set_class("#t", "to");
  t.flush("#t", "::marker");
  EXPECT_EQ(t.width("#t", "::marker", "color"), "rgb(50, 50, 50)");
}

/// The color of the computed style of a pseudo-element that getComputedStyle() does not take.
std::string nested_color(Tr & t, const char * pseudo = "::before::marker") {
  GMARK_CSS_Computed_Style * s = nullptr;
  EXPECT_EQ(gmark_cssom_document_computed_style(t.m.d(), t.m.handle("#t"), pseudo, std::strlen(pseudo), &s), GMARK_CSS_OK);
  const GMARK_CSS_Value * root = s ? gmark_css_computed_root(s, gmark_css_registry_find_property(R(), "color", 5)) : nullptr;
  std::string out = "<none>";
  char * text = nullptr;
  size_t n = 0;
  if (root && gmark_css_serialize_value_buffer(root, nullptr, &text, &n) == GMARK_CSS_OK) {
    out.assign(text, n);
    gmark_css_serialize_buffer_free(nullptr, text);
  }
  gmark_css_computed_free(s);
  return out;
}

const char * kNestedTransition =
    "#t::before { content: 'a'; display: list-item; color: rgb(0, 0, 200) } #t.plain::before { display: inline } #t.gone::before { content: none }"
    "#t::before::marker { color: rgb(0, 0, 0); transition: color 1s linear } #t.on::before::marker { color: rgb(100, 100, 100) }";

/* A pseudo-element of a pseudo-element has transitions of its own: they are not the element's and not those of the pseudo-element it is on. */
TEST(CssomTransition, ANestedPseudoElementTransitionsOnItsOwn) {
  Tr t(page(kNestedTransition));
  t.at(0);
  t.flush("#t", "::before::marker");
  t.set_class("#t", "on");
  t.flush("#t", "::before::marker");
  t.at(500);
  EXPECT_EQ(nested_color(t), "rgb(50, 50, 50)");
  EXPECT_EQ(nested_color(t, "::before"), "rgb(0, 0, 200)");
  EXPECT_EQ(t.width("#t", nullptr, "color"), "canvastext");
  GMARK_CSS_Selector_List * list = nullptr;
  ASSERT_EQ(gmark_css_selector_parse("::before", 8, nullptr, &list, nullptr), GMARK_CSS_OK);
  const GMARK_CSS_Transition_Set * set = nullptr;
  double ms = 0;
  ASSERT_EQ(gmark_cssom_transition_tracker_lookup(t.tracker, t.m.handle("#t"), list, &set, &ms), GMARK_CSS_OK);
  EXPECT_EQ(set, nullptr);
  gmark_css_selector_list_free(list);
  ASSERT_EQ(gmark_cssom_transition_tracker_lookup(t.tracker, t.m.handle("#t"), nullptr, &set, &ms), GMARK_CSS_OK);
  EXPECT_EQ(set, nullptr) << "nothing of the chain is the element's";
}

/* What is on a pseudo-element that is not generated is not rendered: a marker needs a list item, and nothing is on a `::before` with no content. */
TEST(CssomTransition, ANestedPseudoElementIsCancelledWithWhatItIsOn) {
  for (const char * how : {"on plain", "on gone"}) {
    for (const char * flushed : {"::before::marker", "::before"}) {
      if (std::string(how) == "on plain" && std::string(flushed) == "::before") {
        continue;   /* the ::before is still generated: its flush says nothing of its marker */
      }
      Tr t(page(kNestedTransition));
      t.at(0);
      t.flush("#t", "::before::marker");
      t.set_class("#t", "on");
      t.flush("#t", "::before::marker");
      t.at(500);
      ASSERT_EQ(nested_color(t), "rgb(50, 50, 50)");
      t.set_class("#t", how);
      t.flush("#t", flushed);
      EXPECT_EQ(nested_color(t), "rgb(100, 100, 100)") << how << " " << flushed;
    }
  }
}

/* The ::before of a details' ::details-content (an element-backed pseudo-element, CSS Pseudo-Elements 4) transitions on its own, and like a ::before on an element it is generated only while its
   `content` is neither `none` nor `normal`: a transition on it ends when it is not. */
TEST(CssomTransition, APseudoElementOfTheContentSlotTransitionsAndIsCancelledWhenNotGenerated) {
  const char * css = "#t::details-content::before { content: 'a'; color: rgb(0, 0, 0); transition: color 1s linear } #t.on::details-content::before { color: rgb(100, 100, 100) }"
                     "#t.gone::details-content::before { content: none }";
  for (const bool cancel : {false, true}) {
    Tr t(page(css, "<details id=t open><p>x</p></details>"));
    t.at(0);
    t.flush("#t", "::details-content::before");
    t.set_class("#t", "on");
    t.flush("#t", "::details-content::before");
    t.at(500);
    ASSERT_EQ(nested_color(t, "::details-content::before"), "rgb(50, 50, 50)");
    EXPECT_EQ(nested_color(t, "::before"), "canvastext") << "the details' own ::before is not it";
    EXPECT_EQ(nested_color(t, "::details-content"), "canvastext");
    if (cancel) {
      t.set_class("#t", "on gone");
      t.flush("#t", "::details-content::before");
      t.set_class("#t", "on");
      EXPECT_EQ(nested_color(t, "::details-content::before"), "rgb(100, 100, 100)") << "cancelled while it had no content";
    }
    else {
      t.at(750);
      EXPECT_EQ(nested_color(t, "::details-content::before"), "rgb(75, 75, 75)");
    }
  }
}

TEST(CssomTransition, ANestedPseudoElementHasItsStartingStyle) {
  Tr t(page("#t::before { content: 'a'; display: list-item; color: rgb(0, 0, 200) } #t::before::marker { color: rgb(0, 0, 0); transition: color 1s linear }"
            "@starting-style { #t::before::marker { color: rgb(100, 100, 100) } }"));
  t.at(0);
  t.flush("#t", "::before::marker");
  t.at(500);
  EXPECT_EQ(nested_color(t), "rgb(50, 50, 50)");
  EXPECT_EQ(nested_color(t, "::before"), "rgb(0, 0, 200)");
}

/* "Note that this means that computed values resulting from CSS transitions can inherit to descendants just like any other computed values." */
TEST(CssomTransition, ATransitionOfAnInheritedPropertyIsInherited) {
  Tr t(page("#p { font-size: 10px; transition: font-size 1s linear } #p.big { font-size: 30px }", "<div id=p><span id=t></span></div>"));
  t.at(0);
  t.flush("#t");
  t.set_class("#p", "big");
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#p", nullptr, "font-size"), "20px");
  EXPECT_EQ(t.width("#t", nullptr, "font-size"), "20px") << "the child inherits the transitioning value of its parent";
}

/* "If an element is no longer in the document, implementations must cancel any running transitions on it". */
TEST(CssomTransition, ForgettingAnElementCancelsItsTransitions) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t"), "150px");
  size_t gone = 99;
  EXPECT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GMARK_CSS_OK);
  EXPECT_EQ(gone, 1u);
  EXPECT_EQ(t.width("#t"), "200px");
  EXPECT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GMARK_CSS_OK);
  EXPECT_EQ(gone, 0u);
  EXPECT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, nullptr, &gone), GMARK_CSS_E_INVALID);
}

/* A reversal half way: the transition back is shortened to the distance travelled (Transitions 1, "Faster reversing of interrupted transitions"). */
TEST(CssomTransition, ReversingAHoverTakesTheDistanceTravelled) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(250);
  t.set_class("#t", "");
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "125px");
  t.at(375);
  EXPECT_EQ(t.width("#t"), "112.5px") << "a quarter of the distance, in a quarter of the time";
  t.at(500);
  EXPECT_EQ(t.width("#t"), "100px");
}

/* The after-change style is the style without transitions, whatever the layout says. */
TEST(CssomTransition, TheAfterChangeStyleHasNoTransitions) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(500);
  GMARK_CSS_Computed_Style * after = nullptr;
  ASSERT_EQ(gmark_cssom_document_after_change_style(t.m.doc->d, t.m.handle("#t"), nullptr, 0, &after), GMARK_CSS_OK);
  ASSERT_NE(after, nullptr);
  char * text = nullptr;
  size_t n = 0;
  ASSERT_EQ(gmark_css_serialize_value_buffer(gmark_css_computed_root(after, gmark_css_registry_find_property(R(), "width", 5)), nullptr, &text, &n), GMARK_CSS_OK);
  EXPECT_EQ(std::string(text, n), "200px");
  gmark_css_serialize_buffer_free(nullptr, text);
  gmark_css_computed_free(after);
  GMARK_CSS_Computed_Style * none = nullptr;
  EXPECT_EQ(gmark_cssom_document_after_change_style(t.m.doc->d, t.m.handle("#t"), "::nonsense", 10, &none), GMARK_CSS_OK);
  EXPECT_EQ(none, nullptr);
  EXPECT_EQ(gmark_cssom_document_after_change_style(nullptr, t.m.handle("#t"), nullptr, 0, &none), GMARK_CSS_E_INVALID);
}

/* A layout that gives transitions and no version keeps no style across reads: the answer follows the tracker's time at every read. */
TEST(CssomTransition, WithoutAVersionNoStyleIsKept) {
  Tr t(page(kBox), true, nullptr, false);
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "100px");
  t.at(500);
  EXPECT_EQ(t.width("#t"), "150px");
}

/* The same for a live style object kept across the reads: it refreshes itself at each read (a style kept for the object would be valid again, the tree being unchanged), and with no version
   the time is not part of what it was valid for. */
TEST(CssomTransition, WithoutAVersionALiveStyleObjectIsNotValidAcrossAMoveOfTheTime) {
  Tr t(page(kBox), true, nullptr, false);
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  Decl d = t.m.computed("#t");
  ASSERT_NE(d.d, nullptr);
  EXPECT_EQ(get(d.d, "width"), "100px");
  t.at(500);
  EXPECT_EQ(get(d.d, "width"), "150px");
  t.at(1000);
  EXPECT_EQ(get(d.d, "width"), "200px");
}


/* A container query that needs a size the layout did not give cannot be answered: the read says so (GMARK_CSS_E_UNSUPPORTED), and a style change event before the read does not turn that
   into an answer. */
TEST(CssomTransition, AQueryThatNeedsALayoutStillFailsTheReadAfterAnEvent) {
  const std::string css = "#p { container-type: size } @container (min-width: 10px) { #t { color: rgb(255, 0, 0) } } #t { color: rgb(0, 128, 0) }";
  Tr t(page(css, "<div id=p><div id=t></div></div>"));
  GMARK_CSS_Status before = GMARK_CSS_OK;
  {
    Decl d = t.m.computed("#t", nullptr, &before);
    std::string v = d.d ? get(d.d, "color") : "<no declaration>";
    (void)v;
    GMARK_CSS_Status read = GMARK_CSS_OK;
    char * out = nullptr;
    size_t n = 0;
    read = gmark_cssom_decl_get_property_value(d.d, "color", 5, &out, &n);
    before = read;
    if (read == GMARK_CSS_OK) {
      gmark_cssom_buffer_free(gmark_cssom_document_allocator(t.m.doc->d), out);
    }
  }
  t.at(0);
  const GMARK_CSS_Status flushed = gmark_cssom_transition_tracker_flush(t.tracker, t.m.handle("#t"), nullptr, 0);
  GMARK_CSS_Status after = GMARK_CSS_OK;
  {
    Decl d = t.m.computed("#t");
    char * out = nullptr;
    size_t n = 0;
    after = gmark_cssom_decl_get_property_value(d.d, "color", 5, &out, &n);
    if (after == GMARK_CSS_OK) {
      gmark_cssom_buffer_free(gmark_cssom_document_allocator(t.m.doc->d), out);
    }
  }
  EXPECT_EQ(after, before) << "flush status " << flushed;
}

/* ---- allocation failure ---------------------------------------------------------------------------------------------------------------------------- */

/* Every allocation of a style change event (the tracker's entries and sets, the after-change styles, the update) and of the read that shows the transition fails in turn: each call is
   what it would have been or is out of memory, the tracker is consistent afterwards (the calls made again succeed and show the transition), and nothing is held at the end. */
TEST(CssomTransitionOom, EveryAllocationOfAnEventAndAReadFailsCleanly) {
  size_t failures = 0;
  for (size_t n = 1; n < 100000; n++) {
    FaultAllocator fa;
    bool done = false;
    {
      Tr t(page(kBox, "<div id=p><div id=t></div></div>"), true, &fa.alloc);
      t.at(0);
      ASSERT_EQ(gmark_cssom_transition_tracker_flush(t.tracker, t.m.handle("#t"), nullptr, 0), GMARK_CSS_OK);
      t.set_class("#t", "on");
      fa.arm(n);
      GMARK_CSS_Status st = gmark_cssom_transition_tracker_flush(t.tracker, t.m.handle("#t"), nullptr, 0);
      const bool flushed = !fa.failed;
      GMARK_CSS_Status read = GMARK_CSS_OK;
      std::string shown;
      if (st == GMARK_CSS_OK) {
        t.at(500);
        GMARK_CSSOM_Decl * d = nullptr;
        read = gmark_cssom_computed_style(t.m.doc->d, t.m.handle("#t"), nullptr, 0, &d);
        if (read == GMARK_CSS_OK) {
          Decl dd(d);
          shown = get(dd.d, "width");
          read = fa.failed ? GMARK_CSS_E_OOM : GMARK_CSS_OK;
        }
      }
      fa.disarm();
      if (!fa.failed) {
        EXPECT_EQ(st, GMARK_CSS_OK) << n;
        EXPECT_EQ(shown, "150px") << n;
        done = true;
      }
      else {
        failures++;
        EXPECT_TRUE(st == GMARK_CSS_OK || st == GMARK_CSS_E_OOM) << n << ": " << st;
        (void)flushed;
        (void)read;
        /* a failed event is made again, and the transition shows */
        t.at(0);
        EXPECT_EQ(gmark_cssom_transition_tracker_flush(t.tracker, t.m.handle("#t"), nullptr, 0), GMARK_CSS_OK) << n;
        t.at(500);
        EXPECT_EQ(t.width("#t"), "150px") << n;
      }
    }
    EXPECT_EQ(fa.live.size(), 0u) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
    if (done || ::testing::Test::HasFailure()) {
      break;
    }
  }
  EXPECT_GT(failures, 30u);
}

/* "Four distinct ::scroll-button() pseudo-elements can exist on a scroll container, each associated with a flow-relative direction, based on their originating element's writing mode" (CSS
   Overflow 5): `::scroll-button(up)` and `::scroll-button(block-start)` are one pseudo-element in a horizontal writing mode, so a transition started through either is the one transition, and
   `down` is another. The key of the tracker's set is the button, in the flow of the originating element. */
TEST(CssomTransition, TheButtonsOfAScrollContainerAreKeyedByTheButtonAndNotByTheSpellingOfTheArgument) {
  Tr t(page("#t { overflow: auto; height: 50px } #t::scroll-button(*) { opacity: 0; transition: opacity 1s linear } #t.on::scroll-button(*) { opacity: 1 }"));
  t.at(0);
  t.flush("#t");
  t.flush("#t", "::scroll-button(block-start)");
  t.set_class("#t", "on");
  t.flush("#t");
  t.flush("#t", "::scroll-button(block-start)");
  t.at(500);
  EXPECT_EQ(t.width("#t", "::scroll-button(block-start)", "opacity"), "0.5");
  EXPECT_EQ(t.width("#t", "::scroll-button(up)", "opacity"), "0.5") << "up is the block-start button of a horizontal-tb scroll container: the same pseudo-element";
  EXPECT_EQ(t.width("#t", "::scroll-button(UP)", "opacity"), "0.5") << "the argument is not case-sensitive";
  EXPECT_EQ(t.width("#t", "::scroll-button(down)", "opacity"), "1") << "down is the block-end button: another one, which nothing transitioned";
  EXPECT_EQ(t.width("#t", "::scroll-button(inline-start)", "opacity"), "1");
  t.at(1000);
  EXPECT_EQ(t.width("#t", "::scroll-button(up)", "opacity"), "1");
}

/* ... and the button an argument names is the flow of the originating element's: in a vertical writing mode `up` is the inline-start button, and the block-start one is `right` or `left`. */
TEST(CssomTransition, WhichButtonUpIsFollowsTheWritingModeOfTheContainer) {
  Tr t(page("#t { overflow: auto; height: 50px; writing-mode: vertical-rl } #t::scroll-button(*) { opacity: 0; transition: opacity 1s linear } #t.on::scroll-button(*) { opacity: 1 }"));
  t.at(0);
  t.flush("#t");
  t.flush("#t", "::scroll-button(inline-start)");
  t.set_class("#t", "on");
  t.flush("#t");
  t.flush("#t", "::scroll-button(inline-start)");
  t.at(500);
  EXPECT_EQ(t.width("#t", "::scroll-button(inline-start)", "opacity"), "0.5");
  EXPECT_EQ(t.width("#t", "::scroll-button(up)", "opacity"), "0.5") << "up is the inline-start button of a vertical-rl container";
  EXPECT_EQ(t.width("#t", "::scroll-button(block-start)", "opacity"), "1") << "block-start is right here: another button";
  EXPECT_EQ(t.width("#t", "::scroll-button(right)", "opacity"), "1");
}

/* "When referenced by animations and transitions, custom property values interpolate by computed value, in accordance with the type that they parsed as" (CSS Properties and Values API 1, "Animation
   Behavior"): a registered `<length>` custom property transitions like a length, and what reads it (`width: var(--w)`) follows. */
TEST(CssomTransition, ARegisteredCustomPropertyTransitionsByItsSyntaxAndWhatReadsItFollows) {
  Tr t(page("@property --w { syntax: '<length>'; inherits: false; initial-value: 0px } #t { --w: 100px; width: var(--w); transition: --w 1s linear } #t.on { --w: 200px }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "--w"), "100px");
  t.at(250);
  EXPECT_EQ(t.width("#t", nullptr, "--w"), "125px");
  EXPECT_EQ(t.width("#t"), "125px") << "width: var(--w) reads the interpolated value";
  t.at(1000);
  EXPECT_EQ(t.width("#t", nullptr, "--w"), "200px");
  EXPECT_EQ(t.width("#t"), "200px");
}

TEST(CssomTransition, ARegisteredColorAndNumberAndListInterpolateByTheirSyntax) {
  Tr t(page("@property --c { syntax: '<color>'; inherits: false; initial-value: black } @property --n { syntax: '<number>'; inherits: false; initial-value: 0 } "
            "@property --l { syntax: '<length>+'; inherits: false; initial-value: 0px } @property --m { syntax: '<length>+'; inherits: false; initial-value: 0px } "
            "#t { --c: rgb(0 0 0); --n: 10; --l: 10px 20px; --m: 10px 20px; transition: --c 1s linear, --n 1s linear, --l 1s linear, --m 1s linear } "
            "#t.on { --c: rgb(100 200 100); --n: 20; --l: 20px 40px; --m: 20px }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "--c"), "rgb(50, 100, 50)");
  EXPECT_EQ(t.width("#t", nullptr, "--n"), "15");
  EXPECT_EQ(t.width("#t", nullptr, "--l"), "15px 30px") << "a list matches up its components one by one";
  EXPECT_EQ(t.width("#t", nullptr, "--m"), "20px") << "lists of another length are a discrete pair: with the normal behavior no transition starts";
}

/* "transition-property: all" names every property that can be animated: the longhands and the registered custom properties that have a type; one registered with the universal syntax is discrete, and
   an unregistered one is named by its own name only. */
TEST(CssomTransition, AllNamesTheRegisteredTypedCustomPropertiesAndNotTheOthers) {
  Tr t(page("@property --w { syntax: '<length>'; inherits: false; initial-value: 0px } @property --u { syntax: '*'; inherits: false } "
            "#t { --w: 100px; --u: a; --x: a; transition: all 1s linear; transition-behavior: allow-discrete } #t.on { --w: 200px; --u: b; --x: b }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(250);
  EXPECT_EQ(t.width("#t", nullptr, "--w"), "125px");
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "b") << "a universal registration is discrete, and `all` does not name it";
  EXPECT_EQ(t.width("#t", nullptr, "--x"), "b");
}

/* ... and a discrete custom property that is named transitions with allow-discrete, holding the start value until the middle. */
TEST(CssomTransition, ANamedUniversalAndAnUnregisteredCustomPropertyTransitionDiscretelyWithAllowDiscrete) {
  Tr t(page("@property --u { syntax: '*'; inherits: false } #t { --u: a; --x: a; transition: --u 1s linear, --x 1s linear; transition-behavior: allow-discrete } #t.on { --u: b; --x: b }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(250);
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "a");
  EXPECT_EQ(t.width("#t", nullptr, "--x"), "a");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "b");
  EXPECT_EQ(t.width("#t", nullptr, "--x"), "b");
}

/* the matching item is the last one that names the property: `all` names a typed one and not a universal one, so for the universal one the earlier item that names it is the one. */
TEST(CssomTransition, AllIsNotTheItemOfAUniversalCustomPropertyThatAnEarlierItemNames) {
  Tr t(page("@property --u { syntax: '*'; inherits: false } #t { --u: a; transition: --u 2s linear, all 1s linear; transition-behavior: allow-discrete } #t.on { --u: b }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(750);
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "a") << "the two-second item holds the start value until its middle";
  t.at(1250);
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "b");
}

TEST(CssomTransition, ARegisteredCustomIdentIsADiscretePairAndWithoutAllowDiscreteStartsNothing) {
  Tr t(page("@property --k { syntax: 'a | b'; inherits: false; initial-value: a } #t { --k: a; transition: --k 1s linear } #t.on { --k: b }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(250);
  EXPECT_EQ(t.width("#t", nullptr, "--k"), "b");
}

/* ---- events ----------------------------------------------------------------------------------------------------------------------------------------- */

/// A list of events as text: `type:pseudo:name:elapsed` for each, joined by spaces; `at_element` says whether every event is at the element of `selector`.
std::string text_of(Tr & t, const GMARK_CSSOM_Transition_Events * ev, const char * selector, bool * at_element = nullptr) {
  static const char * const names[] = {"run", "start", "end", "cancel"};
  std::string out;
  bool ok = true;
  for (size_t i = 0; i < gmark_cssom_transition_events_count(ev); i++) {
    GMARK_CSSOM_Transition_Event e{};
    EXPECT_TRUE(gmark_cssom_transition_events_at(ev, i, &e));
    ok = ok && e.element == t.m.handle(selector);
    char buf[40];
    std::snprintf(buf, sizeof buf, "%g", e.event.elapsed_time);
    out += std::string(i ? " " : "") + names[e.event.type] + ":" + std::string(e.pseudo_element.data, e.pseudo_element.length) + ":" +
        std::string(e.event.property_name.data, e.event.property_name.length) + ":" + buf;
  }
  if (at_element) {
    *at_element = ok;
  }
  return out;
}

/// One frame of the tracker at its time, as text.
std::string frame(Tr & t, const char * selector, bool * at_element = nullptr) {
  GMARK_CSSOM_Transition_Events * ev = nullptr;
  EXPECT_EQ(gmark_cssom_transition_tracker_events(t.tracker, &ev), GMARK_CSS_OK);
  const std::string out = text_of(t, ev, selector, at_element);
  gmark_cssom_transition_events_free(ev);
  return out;
}

/* "The target for a transition event is the transition's owning element": a class change starts the transition at the next style change event, and the frame after it reports the run and the start
   at the element and the end at the end time. */
TEST(CssomTransitionEvents, AFrameReportsTheEventsAtTheOwningElement) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "") << "a first event starts nothing";
  t.set_class("#t", "on");
  t.flush("#t");
  bool at_element = false;
  EXPECT_EQ(frame(t, "#t", &at_element), "run::width:0 start::width:0");
  EXPECT_TRUE(at_element);
  t.at(500);
  EXPECT_EQ(frame(t, "#t"), "");
  t.at(1000);
  EXPECT_EQ(frame(t, "#t"), "end::width:1");
  EXPECT_EQ(frame(t, "#t"), "");
}

/* "implementations must also cancel any running transitions on elements that are no longer being rendered" (Transitions 2): the element becomes `display: none`, its transition is cancelled at the
   active time, and a transition that had not yet been seen by a frame reports nothing. When it is rendered again it has no before-change style, so the first event starts nothing. */
TEST(CssomTransitionEvents, AnElementThatIsNotRenderedHasItsTransitionsCancelled) {
  Tr t(page("#t { width: 100px; transition: width 1s linear } #t.on { width: 200px } #t.off { display: none }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
  t.at(400);
  t.set_class("#t", "on off");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "cancel::width:0.4");
  EXPECT_EQ(frame(t, "#t"), "");
  t.set_class("#t", "on");
  t.at(500);
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "200px") << "rendered again: no before-change style, so no transition";
  EXPECT_EQ(frame(t, "#t"), "");
  /* the transition that no frame saw */
  Tr u(page("#t { width: 100px; transition: width 1s linear } #t.on { width: 200px } #t.off { display: none }"));
  u.at(0);
  u.flush("#t");
  u.set_class("#t", "on");
  u.flush("#t");
  u.at(100);
  u.set_class("#t", "on off");
  u.flush("#t");
  EXPECT_EQ(frame(u, "#t"), "") << "cancelled before any frame saw it";
}

/* The content of a `details` is in the box of its `::details-content` (HTML): a `display: none` there is one on the way to the element. */
TEST(CssomTransitionEvents, ContentOfADetailsWhoseContentSlotIsNotDisplayedIsNotRendered) {
  Tr t(page("#t { width: 100px; transition: width 1s linear } #t.on { width: 200px } #d.off::details-content { display: none }", "<details id=d open><div id=t></div></details>"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
  t.at(400);
  t.set_class("#d", "off");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "cancel::width:0.4");
  EXPECT_EQ(frame(t, "#t"), "");
}

/* The element that fades out and then goes away: `transition: opacity, display allow-discrete` holds it rendered while `display` transitions (Transitions 2), so its opacity transition runs instead of being
   cancelled at the style change event; with no transition of `display` the element is not rendered and nothing runs. */
TEST(CssomTransitionEvents, ADisplayTransitionKeepsAnElementThatGoesToDisplayNoneRendered) {
  const char * css = "#t { width: 100px; opacity: 1; transition: opacity 1s linear, display 1s allow-discrete } #t.off { display: none; opacity: 0 }";
  Tr t(page(css));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "off");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::display:0 start::display:0 run::opacity:0 start::opacity:0");
  Tr u(page("#t { opacity: 1; transition: opacity 1s linear } #t.off { display: none; opacity: 0 }"));
  u.at(0);
  u.flush("#t");
  u.set_class("#t", "off");
  u.flush("#t");
  EXPECT_EQ(frame(u, "#t"), "") << "nothing runs on a display:none element";
}

/* "the definition of being rendered with regards to `display: contents` is still under discussion" and Web Animations 1 assumes a connected `display: contents` element is being rendered
   (css_readings.h, GMARK_CSS_READING_DISPLAY_CONTENTS_RENDERED): a transition starts on such an element and is kept when an element becomes one, which is what the browsers agree on for starting and
   Chromium does for keeping; it is cancelled only by `display: none`. */
TEST(CssomTransitionEvents, ADisplayContentsElementIsRendered) {
  Tr t(page("#t { width: 100px; display: contents; transition: width 1s linear } #t.on { width: 200px }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0") << "a transition starts on a display: contents element";
  t.at(1000);
  EXPECT_EQ(frame(t, "#t"), "end::width:1");
  Tr u(page("#t { width: 100px; transition: width 1s linear } #t.on { width: 200px } #t.contents { display: contents }"));
  u.at(0);
  u.flush("#t");
  u.set_class("#t", "on");
  u.flush("#t");
  EXPECT_EQ(frame(u, "#t"), "run::width:0 start::width:0");
  u.at(400);
  u.set_class("#t", "on contents");
  u.flush("#t");
  EXPECT_EQ(frame(u, "#t"), "") << "a running transition is kept when the element becomes display: contents";
  u.at(1000);
  EXPECT_EQ(frame(u, "#t"), "end::width:1");
}

/* "If an element is no longer in the document, implementations must cancel any running transitions on it and remove transitions on it from the set of completed transitions", and one that is not in the
   document is not rendered, so a style change event for it records no before-change style: when it comes back, its first style change event starts nothing (the pinned disconnected-element-001.html,
   "Transitions do not run for an element newly added to the document"). */
TEST(CssomTransitionEvents, AnElementThatLeftTheDocumentHasNoBeforeChangeStyleWhenItComesBack) {
  Tr t(page(kBox));
  t.at(0);
  GMARK_Tree_Node * e = t.m.el("#t");
  GMARK_Tree_Node * body = gmark_tree_node_parent(e);
  const void * h = gmark_css_markup_handle(e);
  t.flush("#t");
  ASSERT_EQ(gmark_tree_remove(e), GMARK_TREE_OK);
  ASSERT_EQ(t.m.sync(), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_transition_tracker_flush(t.tracker, h, nullptr, 0), GMARK_CSS_OK) << "a flush of an element that is not in the document";
  ASSERT_EQ(gmark_tree_append_child(body, e), GMARK_TREE_OK);
  ASSERT_EQ(t.m.sync(), GMARK_CSS_OK);
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "200px") << "the first event after it came back starts nothing";
  EXPECT_EQ(frame(t, "#t"), "");
}

/* A time that is not a number is not a time: the tracker keeps the one it had, and forgetting an element still works. Ids are not given twice for an element that is forgotten and seen again. */
TEST(CssomTransitionEvents, ANotANumberTimeIsIgnoredAndAnIdIsNotGivenTwiceForAForgottenElement) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
  t.at(250);
  t.at(std::nan(""));
  size_t gone = 0;
  ASSERT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GMARK_CSS_OK);
  EXPECT_EQ(gone, 1u);
  GMARK_CSSOM_Transition_Events * ev = nullptr;
  ASSERT_EQ(gmark_cssom_transition_tracker_events(t.tracker, &ev), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_transition_events_count(ev), 1u);
  GMARK_CSSOM_Transition_Event old{};
  ASSERT_TRUE(gmark_cssom_transition_events_at(ev, 0, &old));
  gmark_cssom_transition_events_free(ev);
  t.set_class("#t", "");
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  ASSERT_EQ(gmark_cssom_transition_tracker_events(t.tracker, &ev), GMARK_CSS_OK);
  GMARK_CSSOM_Transition_Event fresh{};
  ASSERT_GT(gmark_cssom_transition_events_count(ev), 0u);
  ASSERT_TRUE(gmark_cssom_transition_events_at(ev, 0, &fresh));
  gmark_css_transition_events_free(nullptr);
  gmark_cssom_transition_events_free(ev);
  EXPECT_NE(fresh.event.transition, old.event.transition);
}

/* An element below a `display: none` ancestor is not being rendered either: its transition is cancelled by a flush of the element alone. When it is rendered again it has no before-change style, so a
   change made while it was hidden does not start a transition. */
TEST(CssomTransitionEvents, AnAncestorThatIsNotRenderedHidesTheDescendantAndTheNextEventHasNoBeforeStyle) {
  Tr t(page("#p.off { display: none } #t { width: 100px; transition: width 1s linear } #t.on { width: 200px }", "<div id=p><div id=t></div></div>"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
  t.at(400);
  t.set_class("#p", "off");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "cancel::width:0.4");
  t.set_class("#t", "");
  t.set_class("#p", "");
  t.at(500);
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "") << "rendered again: no before-change style, so the change made while hidden starts nothing";
  EXPECT_EQ(t.width("#t"), "100px");
}

/* "If an element is no longer in the document, implementations must cancel any running transitions on it": its transitioncancel is the event of an element that is gone, reported once. */
TEST(CssomTransitionEvents, ForgettingAnElementReportsItsCancellationOnce) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
  t.at(250);
  size_t gone = 0;
  ASSERT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GMARK_CSS_OK);
  EXPECT_EQ(gone, 1u);
  EXPECT_EQ(frame(t, "#t"), "cancel::width:0.25");
  EXPECT_EQ(frame(t, "#t"), "");
}

/* "With regard to pseudo-elements, the sort order is as follows: element, ::marker, ::before, any other pseudo-elements ..., ::after, element children". The pseudo-elements are flushed in the opposite
   order; `pseudoElement` has its two colons, and the legacy single-colon spelling gets its second. */
TEST(CssomTransitionEvents, PseudoElementsAreInTheCompositeOrderAndNamedWithTwoColons) {
  const char * css = "#t { width: 100px; transition: width 1s linear } #t.on { width: 200px }"
                     "#t::before { content: 'a'; color: rgb(0, 0, 0); transition: color 1s linear } #t.on::before { color: rgb(100, 100, 100) }"
                     "#t::after { content: 'b'; color: rgb(0, 0, 0); transition: color 1s linear } #t.on::after { color: rgb(100, 100, 100) }";
  Tr t(page(css));
  t.at(0);
  t.flush("#t", "::after");
  t.flush("#t", ":before");
  t.set_class("#t", "on");
  t.flush("#t", "::after");
  t.flush("#t", ":before");
  bool at_element = false;
  EXPECT_EQ(frame(t, "#t", &at_element), "run::width:0 start::width:0 run:::before:color:0 start:::before:color:0 run:::after:color:0 start:::after:color:0");
  EXPECT_TRUE(at_element);
}

/* A chain stands in the composite order with the pseudo-element it starts from, after it. */
TEST(CssomTransitionEvents, ANestedPseudoElementFollowsTheOneItIsOn) {
  const char * css = "#t::before { content: 'a'; display: list-item; color: rgb(0, 0, 0); transition: color 1s linear } #t.on::before { color: rgb(100, 100, 100) }"
                     "#t::before::marker { color: rgb(0, 0, 0); transition: color 1s linear } #t.on::before::marker { color: rgb(100, 100, 100) }"
                     "#t::after { content: 'b'; color: rgb(0, 0, 0); transition: color 1s linear } #t.on::after { color: rgb(100, 100, 100) }";
  Tr t(page(css));
  t.at(0);
  for (const char * p : {"::after", "::before::marker", "::before"}) {
    t.flush("#t", p);
  }
  t.set_class("#t", "on");
  for (const char * p : {"::after", "::before::marker", "::before"}) {
    t.flush("#t", p);
  }
  EXPECT_EQ(frame(t, "#t"), "run:::before:color:0 start:::before:color:0 run:::before::marker:color:0 start:::before::marker:color:0 run:::after:color:0 start:::after:color:0");
}

/* "Perform a stable sort of the animation events ... Sort the events by their scheduled event time ... Within events with equal scheduled event times, sort by their composite order" (Web Animations 1,
   "Update animations and send events"): the events of two elements in one frame are in the order of the time each was scheduled for, and the element that was first seen is first only between equal
   times. The first element (`a`) has the longer transition, so its end comes after the second's whole life. */
TEST(CssomTransitionEvents, TheEventsOfTwoElementsAreInTheOrderOfTheirScheduledTimes) {
  Tr t(page("div { width: 100px } #a { transition: width 1s linear } #b { transition: width 100ms linear } .on { width: 200px }", "<div id=a></div><div id=b></div>"));
  t.at(0);
  t.flush("#a");
  t.flush("#b");
  t.set_class("#a", "on");
  t.set_class("#b", "on");
  t.at(10);
  t.flush("#a");
  t.flush("#b");
  t.at(5000);
  GMARK_CSSOM_Transition_Events * ev = nullptr;
  ASSERT_EQ(gmark_cssom_transition_tracker_events(t.tracker, &ev), GMARK_CSS_OK);
  std::string out;
  for (size_t i = 0; i < gmark_cssom_transition_events_count(ev); i++) {
    GMARK_CSSOM_Transition_Event e{};
    ASSERT_TRUE(gmark_cssom_transition_events_at(ev, i, &e));
    static const char * const names[] = {"run", "start", "end", "cancel"};
    char buf[48];
    std::snprintf(buf, sizeof buf, "@%g", e.event.scheduled_time_ms);
    out += std::string(i ? " " : "") + (e.element == t.m.handle("#a") ? "a" : e.element == t.m.handle("#b") ? "b" : "?") + ":" + names[e.event.type] + buf;
  }
  gmark_cssom_transition_events_free(ev);
  EXPECT_EQ(out, "a:run@10 a:start@10 b:run@10 b:start@10 b:end@110 a:end@1010");
}

/* All or nothing: every allocation of a tracker's frame fails in turn (the list, its room, the order, the names), and of the forgetting of an element (the room of the retired entries): a failure
   reports nothing and moves no set on, and the same call then reports everything. */
TEST(CssomTransitionEventsOom, EveryAllocationOfAFrameAndOfForgettingFailsCleanly) {
  EXPECT_EQ(gmark_cssom_transition_tracker_events(nullptr, nullptr), GMARK_CSS_E_INVALID);
  for (int forget = 0; forget < 2; forget++) {
    size_t failures = 0;
    for (size_t n = 1; n < 100000; n++) {
      FaultAllocator fa;
      bool done = false;
      {
        Tr t(page(kBox), true, &fa.alloc);
        t.at(0);
        t.flush("#t");
        t.set_class("#t", "on");
        t.flush("#t");
        EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
        t.at(400);
        t.set_class("#t", "");
        t.flush("#t");
        /* the reversal cancelled the transition and started another: a cancel, a run and a start are owed */
        GMARK_CSSOM_Transition_Events * ev = nullptr;
        size_t gone = 0;
        GMARK_CSS_Status st;
        fa.arm(n);
        if (forget) {
          st = gmark_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone);
        }
        else {
          st = gmark_cssom_transition_tracker_events(t.tracker, &ev);
        }
        fa.disarm();
        if (!fa.failed) {
          EXPECT_EQ(st, GMARK_CSS_OK) << n;
          done = true;
        }
        else {
          failures++;
          EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
          EXPECT_EQ(ev, nullptr) << n;
          EXPECT_EQ(gone, 0u) << n;
        }
        std::string text;
        if (!forget && ev) {
          text = text_of(t, ev, "#t");
        }
        gmark_cssom_transition_events_free(ev);
        ev = nullptr;
        if (forget) {
          if (fa.failed) {
            ASSERT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GMARK_CSS_OK) << n;
          }
          EXPECT_EQ(gone, 1u) << n;
          /* the new transition had no frame: only the cancelled one is owed */
          EXPECT_EQ(frame(t, "#t"), "cancel::width:0.4") << n;
        }
        else {
          if (!ev && text.empty()) {
            text = frame(t, "#t");
          }
          EXPECT_EQ(text, "cancel::width:0.4 run::width:0 start::width:0") << n;
        }
        (void)failures;
      }
      EXPECT_EQ(fa.live.size(), 0u) << n << ": a block is left";
      EXPECT_EQ(fa.bad_frees, 0u) << n;
      if (done || ::testing::Test::HasFailure()) {
        break;
      }
    }
    EXPECT_GT(failures, 0u);
  }
}

/* ---- @starting-style -------------------------------------------------------------------------------------------------------------------------------- */

const char * kStart = "#t { background-color: white; transition: background-color 1s linear } @starting-style { #t { background-color: black } }";

/* Transitions 2, "Defining before-change style": "If an element does not have a before-change style for a given style change event, the starting style is used instead of the before-change
   style to compare with the after-change style to start transitions." The first event of an element starts a transition from the style with the `@starting-style` rules to the one without. */
TEST(CssomStartingStyle, TheFirstEventOfAnElementStartsATransitionFromItsStartingStyle) {
  Tr t(page(kStart));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(0, 0, 0)") << "at the start time the current value is the starting value";
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(128, 128, 128)");
  t.at(1000);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
}

/* ---- the attr() taint of a transitioned custom property ------------------------------------------------------------------------------------------ */

/* Values 5, attr() security: "Using an attr()-tainted value as or in a <url> makes a declaration invalid at computed-value time ... The substitution value of an arbitrary substitution function is
   attr()-tainted as a whole if any attr()-tainted values were involved in creating it". A custom property that transitions from or to a value an attr() made has a current value made from it, so a
   url made of the current value is invalid, as it is for the value itself (css/css-values/attr-security-transition.html). */
const char * kTaintPage = "@property --s { syntax: \"<string>\"; inherits: false; initial-value: \"x\" } "
                          "#t { --s: attr(href); transition: --s 10s allow-discrete -9s; background-image: image-set(var(--s)) } @starting-style { #t { --s: \"x\" } }";

TEST(CssomStartingStyle, ACustomPropertyThatTransitionsToAnAttrValueKeepsItsTaintAndSoCannotBecomeAUrl) {
  Tr t(page(kTaintPage, "<div id=t href=\"https://does-not-exist.test/404.png\"></div>"));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "background-image"), "none") << "nine tenths into a discrete transition the current value is the end value, made by the attr()";
  t.at(10000);
  EXPECT_EQ(t.width("#t", nullptr, "background-image"), "none") << "and when it is over the value is the attr()'s, still tainted";
}

TEST(CssomStartingStyle, ATransitionBetweenValuesNoAttrMadeIsNotTainted) {
  Tr t(page("@property --s { syntax: \"<string>\"; inherits: false; initial-value: \"x\" } #t { --s: \"https://does-not-exist.test/404.png\"; transition: --s 10s allow-discrete -9s; "
            "background-image: image-set(var(--s)) } @starting-style { #t { --s: \"x\" } }"));
  t.at(0);
  t.flush("#t");
  EXPECT_NE(t.width("#t", nullptr, "background-image"), "none") << "a string written in the style sheet may be a url";
}

/* "Style rules in @starting-style do not apply to after-change style": once the transition is over, and for a style that is read with no event at all, the starting rules are nowhere. */
TEST(CssomStartingStyle, TheRulesDoNotApplyToTheAfterChangeStyleOrToAReadWithNoEvent) {
  Tr t(page(kStart));
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)") << "no event, no starting style";
  t.at(0);
  t.flush("#t");
  t.at(5000);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
  /* the second event has a before-change style: the starting style is not used again */
  t.flush("#t");
  t.at(5100);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
}

/* "The rules inside @starting-style cascade as any other grouped style rules without introducing any new ordering to the cascade, which means rules inside @starting-style do not necessarily win
   over those outside": a rule of the same specificity that comes after the `@starting-style` rule wins, and the starting style is then the style, and nothing starts. */
TEST(CssomStartingStyle, ARuleOutsideThatWinsTheCascadeLeavesNothingToTransitionFrom) {
  Tr t(page("@starting-style { #t { background-color: black } } #t { background-color: white; transition: background-color 1s linear }"));
  t.at(0);
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
  /* and the same rules, with the specificity of the starting rule higher, give the transition */
  Tr u(page("@starting-style { #t { background-color: black } } div { background-color: white; transition: background-color 1s linear }"));
  u.at(0);
  u.flush("#t");
  u.at(500);
  EXPECT_EQ(u.width("#t", nullptr, "background-color"), "rgb(128, 128, 128)");
}

/* An element that was not being rendered at the previous style change event has no before-change style either: `display: none` and back starts the transition again ("the elements that change
   from not being rendered to being rendered"). */
TEST(CssomStartingStyle, AnElementThatBecomesRenderedStartsAgainFromItsStartingStyle) {
  Tr t(page(std::string(kStart) + " #t.hide { display: none }"));
  t.at(0);
  t.flush("#t");
  t.at(2000);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
  t.set_class("#t", "hide");
  t.flush("#t");
  t.at(3000);
  t.set_class("#t", "");
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(0, 0, 0)") << "a new transition from the starting style";
  t.at(3500);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(128, 128, 128)");
}

/* An element that was forgotten (it left the document) and comes back is a first style again. */
TEST(CssomStartingStyle, AnElementThatCameBackIntoTheDocumentStartsFromItsStartingStyle) {
  Tr t(page(kStart));
  t.at(0);
  t.flush("#t");
  t.at(2000);
  size_t gone = 0;
  ASSERT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GMARK_CSS_OK);
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(0, 0, 0)");
  t.at(2500);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(128, 128, 128)");
}

/* A pseudo-element is an element for this, as it is for the transitions: the starting style of `::before` comes from the rules under `@starting-style` that match it. */
TEST(CssomStartingStyle, APseudoElementHasAStartingStyleToo) {
  Tr t(page("#t::before { content: ''; background-color: white; transition: background-color 1s linear } @starting-style { #t::before { background-color: black } }"));
  t.at(0);
  t.flush("#t", "::before");
  EXPECT_EQ(t.width("#t", "::before", "background-color"), "rgb(0, 0, 0)");
  t.at(500);
  EXPECT_EQ(t.width("#t", "::before", "background-color"), "rgb(128, 128, 128)");
}

/* "Starting style inherits from the parent's after-change style just like after-change style does": the parent's own starting rules are not its child's inheritance. The child has no starting rule,
   so its starting style is its after-change style and nothing starts, though the parent's starting style (which the parent is compared with, and has no transition for) has another color. */
TEST(CssomStartingStyle, TheStartingStyleInheritsFromTheParentsAfterChangeStyle) {
  Tr t(page("#p { color: rgb(0, 0, 100) } @starting-style { #p { color: rgb(100, 0, 0) } } #t { transition: color 1s linear }", "<div id=p><div id=t></div></div>"));
  t.at(0);
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "color"), "rgb(0, 0, 100)");
  /* and a child whose own starting rule names the inherited color starts from the parent's after-change color, not from the one the parent's starting rule gives */
  Tr u(page("#p { color: rgb(0, 0, 100) } @starting-style { #p { color: rgb(100, 0, 0) } #t { color: rgb(200, 0, 0) } } #t { transition: color 1s linear }", "<div id=p><div id=t></div></div>"));
  u.at(0);
  u.flush("#t");
  EXPECT_EQ(u.width("#t", nullptr, "color"), "rgb(200, 0, 0)");
  u.at(1000);
  EXPECT_EQ(u.width("#t", nullptr, "color"), "rgb(0, 0, 100)") << "the end value is the one inherited from the parent's after-change style";
  /* and so through the call that asks for a starting style, which makes the ancestors' styles itself */
  GMARK_CSS_Computed_Style * starting = nullptr;
  ASSERT_EQ(gmark_cssom_document_starting_style(t.m.doc->d, t.m.handle("#t"), nullptr, 0, &starting), GMARK_CSS_OK);
  ASSERT_NE(starting, nullptr);
  char * text = nullptr;
  size_t n = 0;
  ASSERT_EQ(gmark_css_serialize_value_buffer(gmark_css_computed_root(starting, gmark_css_registry_find_property(R(), "color", 5)), nullptr, &text, &n), GMARK_CSS_OK);
  EXPECT_EQ(std::string(text, n), "rgb(0, 0, 100)");
  gmark_css_serialize_buffer_free(nullptr, text);
  gmark_css_computed_free(starting);
}

/* The second style is made only where a rule can change it: a document with no `@starting-style` rule has none (and the answer to every test above that has one is the proof that it is asked). */
TEST(CssomStartingStyle, TheIndexSaysWhetherADocumentHasAStartingRule) {
  Tr with(page(kStart));
  const GMARK_CSS_Rule_Index * index = nullptr;
  ASSERT_EQ(gmark_cssom_document_index(with.m.doc->d, &index), GMARK_CSS_OK);
  EXPECT_TRUE(gmark_css_rule_index_has_starting_style(index));
  Tr without(page(kBox));
  ASSERT_EQ(gmark_cssom_document_index(without.m.doc->d, &index), GMARK_CSS_OK);
  EXPECT_FALSE(gmark_css_rule_index_has_starting_style(index));
  EXPECT_FALSE(gmark_css_rule_index_has_starting_style(nullptr));
  GMARK_CSS_Computed_Style * style = nullptr;
  EXPECT_EQ(gmark_cssom_document_starting_style(nullptr, with.m.handle("#t"), nullptr, 0, &style), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_starting_style(with.m.doc->d, nullptr, nullptr, 0, &style), GMARK_CSS_E_INVALID);
}

/* "A pseudo-element can only transition or animate when a rule gives it `transition-*` or `animation-*`": a document with no rule that has a pseudo-element in its subject has nothing a flush of
   `::before`, `::after` or `::marker` can find, except for the marker of a list item, which a rule inserted later may transition from its before-change style. */
TEST(CssomTransitionPseudo, ThePseudoElementsOfADocumentWithNoRuleForThemHaveNothingToFlush) {
  Tr plain(page(kBox));
  for (const char * pseudo : {"::before", "::after", "::marker", ":before", ":after", "::before::marker", "::after::marker"}) {
    EXPECT_FALSE(gmark_cssom_transition_tracker_pseudo_possible(plain.tracker, plain.m.handle("#t"), pseudo, std::strlen(pseudo))) << pseudo;
  }
  EXPECT_TRUE(gmark_cssom_transition_tracker_pseudo_possible(plain.tracker, plain.m.handle("#t"), "::first-line", 12)) << "another pseudo-element: not the ones this answers for";
  EXPECT_TRUE(gmark_cssom_transition_tracker_pseudo_possible(plain.tracker, plain.m.handle("#t"), nullptr, 0)) << "no pseudo-element: the element";
  EXPECT_TRUE(gmark_cssom_transition_tracker_pseudo_possible(nullptr, plain.m.handle("#t"), "::before", 8));
  Tr with(page("#t { width: 100px } #t::before { content: 'x'; color: red }"));
  const GMARK_CSS_Rule_Index * index = nullptr;
  ASSERT_EQ(gmark_cssom_document_index(with.m.doc->d, &index), GMARK_CSS_OK);
  EXPECT_TRUE(gmark_css_rule_index_has_pseudo_element_rules(index));
  EXPECT_TRUE(gmark_cssom_transition_tracker_pseudo_possible(with.tracker, with.m.handle("#t"), "::before", 8)) << "a rule has one";
  ASSERT_EQ(gmark_cssom_document_index(plain.m.doc->d, &index), GMARK_CSS_OK);
  EXPECT_FALSE(gmark_css_rule_index_has_pseudo_element_rules(index));
  EXPECT_FALSE(gmark_css_rule_index_has_pseudo_element_rules(nullptr));
  Tr item(page("li { display: list-item }", "<ul><li id=t>x</li></ul>"));
  EXPECT_TRUE(gmark_cssom_transition_tracker_pseudo_possible(item.tracker, item.m.handle("#t"), "::marker", 8)) << "the marker of a list item is generated whatever the rules say";
  EXPECT_FALSE(gmark_cssom_transition_tracker_pseudo_possible(item.tracker, item.m.handle("#t"), "::before", 8));
}

TEST(CssomTransitionPseudo, ARuleOfEveryShapeThatNamesAPseudoElementCountsAsOne) {
  for (const char * css : {"#t::after { color: red }", "#t:before { color: red }", "::marker { color: red }", "#t { &::before { color: red } }", "li::part(x) { color: red }",
                           "::slotted(b) { color: red }", "@media all { #t::before { color: red } }", "@layer a { #t::before { color: red } }"}) {
    Tr t(page(css));
    const GMARK_CSS_Rule_Index * index = nullptr;
    ASSERT_EQ(gmark_cssom_document_index(t.m.doc->d, &index), GMARK_CSS_OK) << css;
    EXPECT_TRUE(gmark_css_rule_index_has_pseudo_element_rules(index)) << css;
  }
  for (const char * css : {"#t { color: red }", "#t:hover::before-x {}", "#t:not(.a) { color: red }", "@media all { #t { color: red } }", "#t[data-x='::before'] { color: red }"}) {
    Tr t(page(css));
    const GMARK_CSS_Rule_Index * index = nullptr;
    ASSERT_EQ(gmark_cssom_document_index(t.m.doc->d, &index), GMARK_CSS_OK) << css;
    EXPECT_FALSE(gmark_css_rule_index_has_pseudo_element_rules(index)) << css;
  }
}

/* A flush of a pseudo-element no rule can style is the flush of its element and nothing more: the transition of the element starts at the event it was flushed for. */
TEST(CssomTransitionPseudo, TheFlushOfAPseudoElementNothingStylesStillIsAnEventOfItsElement) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t", "::before");
  t.set_class("#t", "on");
  t.flush("#t", "::before");
  t.at(250);
  EXPECT_EQ(t.width("#t"), "125px");
}

/* The after-change styles of the elements of a chain are made from the top, each from the one above, and the style the step of an element above made is not made again below it while nothing
   the styles are made from has moved: a flush of the lowest element is the same events as a flush of each element from the top. */
TEST(CssomTransitionPseudo, AFlushOfTheLowestElementIsTheFlushOfTheChainFromTheTop) {
  const std::string html = page("#p { color: rgb(0, 0, 0); transition: color 1s linear } #p.on { color: rgb(100, 0, 0) } #c { transition: color 1s linear }", "<div id=p><div id=c></div></div>");
  Tr low(html), top(html);
  for (Tr * t : {&low, &top}) {
    t->at(0);
    t->flush("#c");
    t->set_class("#p", "on");
  }
  low.flush("#c");
  top.flush("#p");
  top.flush("#c");
  for (double ms : {0.0, 250.0, 1000.0}) {
    low.at(ms);
    top.at(ms);
    for (const char * who : {"#p", "#c"}) {
      EXPECT_EQ(low.width(who, nullptr, "color"), top.width(who, nullptr, "color")) << who << " at " << ms;
    }
  }
  low.at(250);
  EXPECT_EQ(low.width("#p", nullptr, "color"), "rgb(25, 0, 0)");
  EXPECT_EQ(low.width("#c", nullptr, "color"), "rgb(25, 0, 0)");
}

/* CSSOM writes a number into the `style` attribute with at most six decimals; the declaration object keeps the number it was given, as a browser does, and the style an element is computed with
   is the declaration's and not the attribute's text. The timing function `cubic-bezier(0, b, 1, b)` with b = 11/6 (the interpolation harness's easing for a progress of 1.5 at the middle) is a
   progress of 0.75 b + 0.125 there: exactly 1.5 for the number as given, 1.49999975 for the number at six decimals, and a width snapped to a pixel lands a millionth below it. The attribute is what
   CSSOM says it is (six decimals) in both. */
TEST(CssomTransition, AnInlineDeclarationKeepsTheNumbersItWasGivenForTheStyleItIsComputedWith) {
  Tr t(page("#t { width: 10px }"));
  GMARK_Tree_Node * e = t.m.el("#t");
  ASSERT_NE(e, nullptr);
  const GMARK_CSSOM_Attribute_Binding binding = gmark_cssom_markup_inline_binding();
  GMARK_CSSOM_Decl * made = nullptr;
  ASSERT_EQ(gmark_cssom_inline_style(t.m.doc->d, e, &binding, &made), GMARK_CSS_OK);
  Decl owner(made);
  GMARK_CSSOM_Decl * const d = made;
  t.at(0);
  t.flush("#t");
  ASSERT_EQ(set(d, "transition-duration", "100s").st, GMARK_CSS_OK);
  ASSERT_EQ(set(d, "transition-delay", "-50s").st, GMARK_CSS_OK);
  ASSERT_EQ(set(d, "transition-property", "width").st, GMARK_CSS_OK);
  ASSERT_EQ(set(d, "transition-timing-function", "cubic-bezier(0, 1.8333333333333333, 1, 1.8333333333333333)").st, GMARK_CSS_OK);
  t.flush("#t");
  ASSERT_EQ(set(d, "width", "80px").st, GMARK_CSS_OK);
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "115px") << "10px + 70px * 1.5: the number was not rounded to six decimals on its way to the style";
  EXPECT_EQ(get(d, "transition-timing-function"), "cubic-bezier(0, 1.833333, 1, 1.833333)") << "what CSSOM shows is of six decimals";
  GMARK_Tree_Attribute attr;
  ASSERT_TRUE(gmark_tree_element_get_attribute(e, nullptr, "style", &attr));
  EXPECT_NE(std::string(attr.value, attr.value_length).find("cubic-bezier(0, 1.833333, 1, 1.833333)"), std::string::npos) << "and so is the attribute";
}

/* A page of nested and sibling elements with everything an event deals with: inherited transitions, a starting style, an animation, `display: none`, generated pseudo-elements, a list item, a
   `details`. */
const char * kMany =
    "div { transition: color 1s linear, width 1s linear, display 1s allow-discrete } .a { color: rgb(200, 0, 0); width: 40px } .b { width: 80px } .gone { display: none } "
    "@keyframes k { from { opacity: 0 } to { opacity: 1 } } .an { animation: k 2s linear } @starting-style { .st { width: 1px } } .st { width: 9px } "
    ".p::before { content: 'x'; color: rgb(0, 0, 0); transition: color 1s linear } .a.p::before { color: rgb(0, 90, 0) } li { color: rgb(1, 2, 3); transition: color 1s } .a li { color: rgb(90, 2, 3) } "
    "details::details-content { display: block } details.shut::details-content { display: none } "
    "@keyframes c { from { color: rgb(0, 0, 50) } to { color: rgb(0, 0, 250) } } .c { animation: c 2s linear }";

const char * kManyBody =
    "<div id=e0><div id=e1><div id=e2><div id=e3><div id=e4></div></div><div id=e5></div></div><ul id=e6><li id=e7></li></ul></div>"
    "<details open id=e8><summary id=e9></summary><div id=e10><div id=e11></div></div></details><div id=e12></div></div>";
const int kManyCount = 13;

std::string id_of(int i) {
  return "#e" + std::to_string(i);
}

/// The events of one frame as text.
std::string events_of(Tr & t) {
  GMARK_CSSOM_Transition_Events * ev = nullptr;
  EXPECT_EQ(gmark_cssom_transition_tracker_events(t.tracker, &ev), GMARK_CSS_OK);
  std::string out;
  for (size_t i = 0; i < gmark_cssom_transition_events_count(ev); i++) {
    GMARK_CSSOM_Transition_Event e{};
    EXPECT_TRUE(gmark_cssom_transition_events_at(ev, i, &e));
    int who = -1;
    for (int k = 0; k < kManyCount; k++) {
      who = e.element == t.m.handle(id_of(k).c_str()) ? k : who;
    }
    char line[64];
    std::snprintf(line, sizeof line, "%d %d@%.3f/%.0f ", who, static_cast<int>(e.event.type), e.event.elapsed_time, e.event.scheduled_time_ms);
    out += line + std::string(e.event.property_name.data, e.event.property_name.length) + std::string(e.pseudo_element.data ? e.pseudo_element.data : "", e.pseudo_element.length) + ";";
  }
  gmark_cssom_transition_events_free(ev);
  return out;
}

std::string shown(Tr & t) {
  std::string out;
  for (int i = 0; i < kManyCount; i++) {
    const std::string id = id_of(i);
    for (const char * property : {"color", "width", "opacity", "display"}) {
      out += t.width(id.c_str(), nullptr, property) + " ";
    }
    out += t.width(id.c_str(), "::before", "color") + ";";
  }
  return out;
}

/* One event for many is what an event for each is: the same transitions start, run, end and are cancelled, and the same values show, through any sequence of changes. */
TEST(CssomTransitionMany, TheFlushOfManyIsTheFlushOfEach) {
  const char * classes[] = {"", "a", "b", "a b", "gone", "an", "a an", "st", "p", "a p", "b p", "shut", "c", "c p"};
  uint64_t seed = 12345;
  const auto random = [&seed](uint64_t n) {
    seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
    return (seed >> 33) % n;
  };
  size_t transitions = 0;
  for (int round = 0; round < 40; round++) {
    Tr each(page(kMany, kManyBody)), many(page(kMany, kManyBody));
    double now = 0;
    for (int step = 0; step < 12 && !::testing::Test::HasFailure(); step++) {
      for (int change = static_cast<int>(random(4)); change > 0; change--) {
        const int who = static_cast<int>(random(kManyCount));
        const std::string value = classes[random(sizeof classes / sizeof *classes)];
        each.set_class(id_of(who).c_str(), value);
        many.set_class(id_of(who).c_str(), value);
      }
      now += static_cast<double>(random(5)) * 150;
      each.at(now);
      many.at(now);
      std::vector<GMARK_CSSOM_Flush_Target> targets;
      for (int i = 0; i < kManyCount; i++) {
        if (random(4)) {
          const char * pseudo = random(3) ? nullptr : "::before";
          const size_t length = pseudo ? std::strlen(pseudo) : 0;
          targets.push_back({many.m.handle(id_of(i).c_str()), pseudo, length});
          ASSERT_EQ(gmark_cssom_transition_tracker_flush(each.tracker, each.m.handle(id_of(i).c_str()), pseudo, length), GMARK_CSS_OK);
        }
      }
      ASSERT_EQ(gmark_cssom_transition_tracker_flush_many(many.tracker, targets.data(), targets.size()), GMARK_CSS_OK);
      const std::string e = events_of(each);
      transitions += e.empty() ? 0 : 1;
      EXPECT_EQ(events_of(many), e) << "round " << round << " step " << step;
      EXPECT_EQ(shown(many), shown(each)) << "round " << round << " step " << step;
    }
  }
  EXPECT_GT(transitions, 100u) << "the steps do start and end things";
}

/* The order of the targets changes nothing that is shown. */
TEST(CssomTransitionMany, TheOrderOfTheTargetsDoesNotChangeWhatShows) {
  Tr each(page(kMany, kManyBody)), many(page(kMany, kManyBody));
  for (double now : {0.0, 0.0, 500.0}) {
    each.at(now);
    many.at(now);
    std::vector<GMARK_CSSOM_Flush_Target> targets;
    for (int i : {11, 4, 7, 12, 5, 0, 10, 3, 9, 1, 8, 2, 6, 4}) {
      targets.push_back({many.m.handle(id_of(i).c_str()), nullptr, 0});
    }
    for (int i = 0; i < kManyCount; i++) {
      each.flush(id_of(i).c_str());
    }
    ASSERT_EQ(gmark_cssom_transition_tracker_flush_many(many.tracker, targets.data(), targets.size()), GMARK_CSS_OK);
    EXPECT_EQ(shown(many), shown(each)) << now;
    for (Tr * t : {&each, &many}) {
      t->set_class("#e0", now < 1 ? "a" : "b");
      t->set_class("#e3", "b st");
    }
  }
}

/// A chain of `depth` divs, the deepest `#leaf`.
std::string deep(const std::string & css, size_t depth) {
  std::string body = "<div id=top>";
  for (size_t i = 2; i < depth; i++) {
    body += "<div>";
  }
  return page(css, body + "<div id=leaf>");
}

/* One call costs the elements it is given, and each call for a deep element its depth: the styles are made once from the parent's (again where the element's own event began an animation, which
   is inherited from it), and what the tracker holds of an element is found without reading what it holds of others. */
TEST(CssomTransitionMany, AFlushCostsTheElementsItBringsUpToDate) {
  for (const char * css : {"div { color: red }", ".nothing div { color: red }", "@keyframes k { to { opacity: 0 } } div { animation: k 9s }", "@starting-style { div { width: 1px } } div { transition: width 1s }",
           "div div { display: inline }"}) {
    uint64_t computes[2], steps[2], forgetting[2];
    const size_t depths[2] = {60, 240};
    for (int k = 0; k < 2; k++) {
      Tr t(deep(css, depths[k]));
      std::vector<GMARK_CSSOM_Flush_Target> targets;
      std::vector<GMARK_Tree_Node *> divs = t.m.page->all("div");
      ASSERT_EQ(divs.size(), depths[k]);
      for (GMARK_Tree_Node * e : divs) {
        targets.push_back({gmark_css_markup_handle(e), nullptr, 0});
      }
      t.at(0);
      uint64_t c = t.m.dc().computed_computes, s = t.m.dc().transition_entry_steps;
      ASSERT_EQ(gmark_cssom_transition_tracker_flush_many(t.tracker, targets.data(), targets.size()), GMARK_CSS_OK);
      computes[k] = t.m.dc().computed_computes - c;
      steps[k] = t.m.dc().transition_entry_steps - s;
      /* one for the leaf alone, after: every style of its chain once */
      c = t.m.dc().computed_computes;
      t.flush("#leaf");
      EXPECT_LE(t.m.dc().computed_computes - c, 2 * depths[k] + 2) << css;
      s = t.m.dc().transition_entry_steps;
      for (size_t i = divs.size(); i-- > 0;) {
        size_t gone = 0;
        ASSERT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, gmark_css_markup_handle(divs[i]), &gone), GMARK_CSS_OK);
        ASSERT_EQ(gone, 1u);
      }
      forgetting[k] = t.m.dc().transition_entry_steps - s;
    }
    {
      Tr t(deep(css, 240));
      t.at(0);
      const uint64_t c = t.m.dc().computed_computes;
      t.flush("#leaf");
      EXPECT_LE(t.m.dc().computed_computes - c, 3 * 240u) << "a first event for a deep element alone: " << css;
    }
    EXPECT_LE(computes[1], 3 * 240u) << css;
    EXPECT_LE(steps[1], 40 * 240u) << css;
    EXPECT_LE(steps[1], 6 * steps[0]) << css;
    EXPECT_LE(forgetting[1], 6 * 240u) << css;
  }
}

/* The elements in a `details` ask whether its content slot is rendered: once for them all. */
TEST(CssomTransitionMany, TheContentSlotOfADetailsIsAskedOnce) {
  std::string body = "<div><div><div><div><details open><summary></summary>";
  for (int i = 0; i < 60; i++) {
    body += "<p></p>";
  }
  Tr t(page("p { color: red }", body));
  std::vector<GMARK_CSSOM_Flush_Target> targets;
  for (GMARK_Tree_Node * e : t.m.page->all("p")) {
    targets.push_back({gmark_css_markup_handle(e), nullptr, 0});
  }
  t.at(0);
  const uint64_t c = t.m.dc().computed_computes;
  ASSERT_EQ(gmark_cssom_transition_tracker_flush_many(t.tracker, targets.data(), targets.size()), GMARK_CSS_OK);
  EXPECT_LE(t.m.dc().computed_computes - c, 80u);
}

/* What is forgotten and met again, among many: the index keeps to the entries there are. */
TEST(CssomTransitionMany, ForgottenElementsAreMetAgainAmongTheRest) {
  std::string body;
  for (int i = 0; i < 80; i++) {
    body += "<div id=d" + std::to_string(i) + " class=p></div>";
  }
  Tr t(page("div { width: 10px; transition: width 1s linear } div.on { width: 30px } .p::before { content: 'x'; color: red }", body));
  const auto handle = [&t](int i) { return t.m.handle(("#d" + std::to_string(i)).c_str()); };
  const auto flush_all = [&]() {
    std::vector<GMARK_CSSOM_Flush_Target> targets;
    for (int i = 0; i < 80; i++) {
      targets.push_back({handle(i), nullptr, 0});
      targets.push_back({handle(i), "::before", 8});
    }
    ASSERT_EQ(gmark_cssom_transition_tracker_flush_many(t.tracker, targets.data(), targets.size()), GMARK_CSS_OK);
  };
  t.at(0);
  flush_all();
  uint64_t seed = 7;
  for (int round = 0; round < 30; round++) {
    bool forgotten[80] = {false};
    for (int k = 0; k < 40; k++) {
      seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
      const int i = static_cast<int>((seed >> 33) % 80);
      size_t gone = 99;
      ASSERT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, handle(i), &gone), GMARK_CSS_OK);
      /* the element and its pseudo-element, once */
      ASSERT_EQ(gone, forgotten[i] ? 0u : 2u) << round << " " << i;
      forgotten[i] = true;
    }
    flush_all();
  }
  for (int i = 0; i < 80; i++) {
    size_t gone = 0;
    ASSERT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, handle(i), &gone), GMARK_CSS_OK);
    ASSERT_EQ(gone, 2u) << i;
  }
}

/* Forgetting an element with several entries, failing part of the way, and going on: the rest are still found. */
TEST(CssomTransitionOom, AForgettingThatFailsBetweenTwoEntriesLeavesTheRest) {
  size_t between = 0;
  for (size_t n = 1; n < 1000; n++) {
    FaultAllocator fa;
    bool done = false;
    {
      Tr t(page("div, div::before, div::after { content: 'x'; width: 1px; transition: width 1s } div.on, div.on::before, div.on::after { width: 9px }"), true, &fa.alloc);
      const auto flush_all = [&t]() {
        const void * e = t.m.handle("#t");
        const GMARK_CSSOM_Flush_Target targets[3] = {{e, nullptr, 0}, {e, "::before", 8}, {e, "::after", 7}};
        ASSERT_EQ(gmark_cssom_transition_tracker_flush_many(t.tracker, targets, 3), GMARK_CSS_OK);
      };
      t.at(0);
      flush_all();
      t.set_class("#t", "on");
      flush_all();
      t.at(100);
      (void)events_of(t);
      size_t gone = 0;
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone);
      fa.disarm();
      if (!fa.failed) {
        done = true;
      }
      else if (st != GMARK_CSS_OK) {
        between += gone > 0 && gone < 3;
        size_t rest = 0;
        EXPECT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &rest), GMARK_CSS_OK) << n;
        EXPECT_EQ(gone + rest, 3u) << n;
      }
    }
    EXPECT_EQ(fa.live.size(), 0u) << n;
    if (done || ::testing::Test::HasFailure()) {
      break;
    }
  }
  EXPECT_GT(between, 0u) << "some failure came after the first entry was forgotten";
}

TEST(CssomTransitionMany, TheArguments) {
  Tr t(page(kBox));
  const GMARK_CSSOM_Flush_Target good = {t.m.handle("#t"), nullptr, 0};
  const GMARK_CSSOM_Flush_Target no_element[2] = {good, {nullptr, nullptr, 0}};
  const GMARK_CSSOM_Flush_Target no_pseudo = {good.element, nullptr, 3};
  EXPECT_EQ(gmark_cssom_transition_tracker_flush_many(nullptr, &good, 1), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_transition_tracker_flush_many(t.tracker, nullptr, 1), GMARK_CSS_E_INVALID);
  const uint64_t c = t.m.dc().computed_computes;
  EXPECT_EQ(gmark_cssom_transition_tracker_flush_many(t.tracker, no_element, 2), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_transition_tracker_flush_many(t.tracker, &no_pseudo, 1), GMARK_CSS_E_INVALID);
  EXPECT_EQ(t.m.dc().computed_computes, c) << "no target is flushed";
  EXPECT_EQ(gmark_cssom_transition_tracker_flush_many(t.tracker, nullptr, 0), GMARK_CSS_OK);
}

TEST(CssomTransitionOom, AllocationFailuresAllThroughAFlushOfManyAreClean) {
  size_t failures = 0;
  /* a flush of several elements makes many thousands of allocations: every one of the first, and then a spread of the rest */
  for (size_t n = 1; n < 10000000; n += 1 + (n > 200 ? n / 40 : 0)) {
    FaultAllocator fa;
    bool done = false;
    {
      Tr t(page(kMany, kManyBody), true, &fa.alloc);
      std::vector<GMARK_CSSOM_Flush_Target> targets;
      for (int i : {4, 7, 11}) {
        targets.push_back({t.m.handle(id_of(i).c_str()), nullptr, 0});
        targets.push_back({t.m.handle(id_of(i).c_str()), "::before", 8});
      }
      for (const char * id : {"#e2", "#e3", "#e10"}) {
        t.set_class(id, "p an st");
      }
      t.at(0);
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_cssom_transition_tracker_flush_many(t.tracker, targets.data(), targets.size());
      fa.disarm();
      if (!fa.failed) {
        EXPECT_EQ(st, GMARK_CSS_OK) << n;
        done = true;
      }
      else {
        failures++;
        EXPECT_TRUE(st == GMARK_CSS_OK || st == GMARK_CSS_E_OOM) << n << ": " << st;
        EXPECT_EQ(gmark_cssom_transition_tracker_flush_many(t.tracker, targets.data(), targets.size()), GMARK_CSS_OK) << n;
      }
    }
    EXPECT_EQ(fa.live.size(), 0u) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
    if (done || ::testing::Test::HasFailure()) {
      break;
    }
  }
  EXPECT_GT(failures, 100u);
}

} // namespace
