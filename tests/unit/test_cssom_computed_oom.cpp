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
 * Allocation failure and `getComputedStyle()` (css_cssom_computed.h): every allocation of making a computed declaration and of reading it for the first time, and of reading
 * it again after the document moved, is failed in turn.
 *
 * A failed read is GMARK_CSS_E_OOM and leaves the declaration as it was (the next read, with memory, gives what a healthy run gives), the document's generation and
 * counters of live objects unchanged; an allocation the layer tolerates (a style that is not cached) leaves the answer the healthy one; and nothing leaks.
 */

#include <memory>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

const char * kHtml =
    "<!DOCTYPE html><html><head><style id=s>"
    "div{color:red;margin-top:7px;--k:1px solid red} p{width:50px;background-color:currentcolor;box-shadow:1px 2px 3px currentcolor, 4px 5px blue;animation-duration:auto}"
    "p::before{color:blue} .x{color:color-mix(in srgb, currentcolor, blue)}"
    "@keyframes k{from{height:10px;--c:1px;color:red}to{height:90px;--c:9px;color:blue}} #b{animation:k 10s linear -5s paused;--c:5px;margin-left:var(--c)}"
    "@layer ra{#r{--rp:9px;--rr:ok;margin-left:3px;padding-left:var(--rp)}} @layer rb{#r{margin-left:var(--nope,revert-layer);--rr:var(--nope,revert-layer);padding-left:var(--nope,revert-layer)}}"
    "</style></head><body><div id=d><p id=a class=x>x</p><p id=b>y</p></div><div id=r></div></body></html>";

/// Every name and value of a declaration, as one text.
std::string everything(GMARK_CSSOM_Decl * d, GMARK_CSS_Status * status) {
  size_t n = 0;
  *status = gmark_cssom_decl_length(d, &n);
  if (*status != GMARK_CSS_OK) {
    return "";
  }
  std::string out;
  for (size_t i = 0; i < n; i++) {
    char * name = nullptr;
    size_t nl = 0;
    *status = gmark_cssom_decl_item(d, i, &name, &nl);
    if (*status != GMARK_CSS_OK) {
      return "";
    }
    const std::string key(name, nl);
    gmark_cssom_buffer_free(gmark_cssom_document_allocator(gmark_cssom_decl_document(d)), name);
    char * value = nullptr;
    size_t vl = 0;
    *status = gmark_cssom_decl_get_property_value(d, key.data(), key.size(), &value, &vl);
    if (*status != GMARK_CSS_OK) {
      return "";
    }
    out += key + ":" + std::string(value, vl) + ";";
    gmark_cssom_buffer_free(gmark_cssom_document_allocator(gmark_cssom_decl_document(d)), value);
  }
  for (const char * shorthand : {"margin", "border-top-color", "box-shadow", "font"}) {
    char * value = nullptr;
    size_t vl = 0;
    *status = gmark_cssom_decl_get_property_value(d, shorthand, std::strlen(shorthand), &value, &vl);
    if (*status != GMARK_CSS_OK) {
      return "";
    }
    out += std::string("|") + shorthand + "=" + std::string(value, vl);
    gmark_cssom_buffer_free(gmark_cssom_document_allocator(gmark_cssom_decl_document(d)), value);
  }
  return out;
}

struct Scenario {
  const char * name;
  const char * selector;
  const char * pseudo;
  bool layout;
  bool mutate;   ///< a mutation of the document between the first read and the one that is failed
  bool timeline = false;   ///< the layout gives the animations a time (0), so that `#b` is sampled
  size_t cold_stride = 11;   ///< the stride through the making of the context, which is the same in every scenario of one configuration: the scenarios that repeat one sweep it more sparsely, since the reads of theirs are swept in full with the context made
  const char * warm = nullptr;   ///< an element read before the sweep: the compute context is made, so that the sweep is of the read alone (a few hundred allocations, every one of them failed)
};

size_t env_size(const char * name, size_t otherwise) {
  const char * e = std::getenv(name);
  const long v = e ? std::strtol(e, nullptr, 10) : 0;
  return v > 0 ? static_cast<size_t>(v) : otherwise;
}

/// The document computing in a context of the test's, with a fixed key for the balance of the custom properties' map. The key of a context the document makes is drawn from addresses, so that no
/// style sheet can choose names that make the map deep; it moves the number of allocations of a computation from run to run, and a sweep that fails them one at a time then names a different site at
/// each index and can pass by one without ever failing it.
struct SameEveryRun {
  Cs & m;
  GMARK_CSS_Compute_Context * context = nullptr;
  SameEveryRun(Cs & document, const GMARK_Allocator * alloc) : m(document) {
    GMARK_CSS_Environment env = gmark_css_environment_default();
    GMARK_CSS_Compute_Options options = gmark_css_compute_options_default();
    options.allocator = alloc;
    options.elements = gmark_css_markup_interface(m.page->adapter);
    options.custom_hash_seed = 12345;
    EXPECT_EQ(gmark_css_compute_context_new(R(), &env, &options, &context, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(gmark_cssom_document_set_compute_context(m.d(), context), GMARK_CSS_OK);
  }
  ~SameEveryRun() {
    EXPECT_EQ(gmark_cssom_document_set_compute_context(m.d(), nullptr), GMARK_CSS_OK);
    gmark_css_compute_context_free(context);
  }
};

void sweep(const Scenario & sc) {
  SCOPED_TRACE(sc.name);
  Layout lay;
  lay.timeline = sc.timeline;
  lay.used["width"] = "49px";
  lay.used["margin-top"] = "6px";
  std::string want;
  {
    Cs m(kHtml, [&](GMARK_CSSOM_Config & c) {
      if (sc.layout) {
        lay.install(c);
      }
    });
    Decl d = m.computed(sc.selector, sc.pseudo);
    GMARK_CSS_Status st = GMARK_CSS_OK;
    if (sc.mutate) {
      (void)everything(d.d, &st);
      set_attr(m.el(sc.selector), "title", "moved");
    }
    want = everything(d.d, &st);
    ASSERT_EQ(st, GMARK_CSS_OK);
    ASSERT_FALSE(want.empty());
  }
  size_t failed_runs = 0;
  size_t phase_calls = 0;   // the allocation attempts of the phase in the last run
  // one run: the allocation `n` of the phase is failed; false once the phase needs fewer than n allocations
  auto run = [&](size_t n, bool in_make) -> bool {
    FaultAllocator fa;
    bool fired = false;
    {
      Cs m(kHtml, [&](GMARK_CSSOM_Config & c) {
        if (sc.layout) {
          lay.install(c);
        }
      }, &fa.alloc);
      std::unique_ptr<SameEveryRun> seeded;
      std::unique_ptr<Decl> warmed;
      if (sc.warm) {
        seeded.reset(new SameEveryRun(m, &fa.alloc));
        warmed.reset(new Decl(m.computed(sc.warm)));
        GMARK_CSS_Status ws = GMARK_CSS_OK;
        EXPECT_FALSE(everything(warmed->d, &ws).empty());
        EXPECT_EQ(ws, GMARK_CSS_OK);
      }
      GMARK_CSSOM_Decl * made = nullptr;
      const void * h = m.handle(sc.selector);
      const size_t plen = sc.pseudo ? std::strlen(sc.pseudo) : 0;
      GMARK_CSS_Status st = GMARK_CSS_OK;
      std::string got;
      if (in_make) {
        fa.arm(n);
        const GMARK_CSS_Status mk = gmark_cssom_computed_style(m.d(), h, sc.pseudo, plen, &made);
        fa.disarm();
        fired = fa.failed;
        phase_calls = fa.calls;
        if (mk != GMARK_CSS_OK) {
          failed_runs++;
          EXPECT_EQ(mk, GMARK_CSS_E_OOM) << n;
          EXPECT_EQ(made, nullptr);
          made = nullptr;
        }
        else {
          if (sc.mutate) {
            (void)everything(made, &st);
            set_attr(m.el(sc.selector), "title", "moved");
          }
          got = everything(made, &st);
          EXPECT_EQ(st, GMARK_CSS_OK);
          EXPECT_EQ(got, want) << "allocation " << n << " of making";
        }
      }
      else {
        EXPECT_EQ(gmark_cssom_computed_style(m.d(), h, sc.pseudo, plen, &made), GMARK_CSS_OK);
        if (sc.mutate) {
          (void)everything(made, &st);
          set_attr(m.el(sc.selector), "title", "moved");
        }
        const uint64_t gen = gmark_cssom_document_generation(m.d());
        size_t len = 0;
        fa.arm(n);
        st = gmark_cssom_decl_length(made, &len);
        fa.disarm();
        fired = fa.failed;
        phase_calls = fa.calls;
        if (st != GMARK_CSS_OK) {
          failed_runs++;
          EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
          EXPECT_EQ(gmark_cssom_document_generation(m.d()), gen) << "a failed read moves nothing";
        }
        got = everything(made, &st);   // with memory again: the healthy answer, whether the fault was tolerated or not
        EXPECT_EQ(st, GMARK_CSS_OK);
        EXPECT_EQ(got, want) << "allocation " << n << " of reading" << (st == GMARK_CSS_OK && fired ? " (tolerated or recovered)" : "");
      }
      gmark_cssom_decl_release(made);
    }
    EXPECT_TRUE(fa.live.empty()) << "a leak after failing allocation " << n << (in_make ? " of making" : " of reading");
    EXPECT_EQ(fa.bad_frees, 0u);
    return fired;
  };
  if (sc.warm) {
    /* what makes the exhaustive sweep exhaustive: allocation n of one run is allocation n of every other */
    for (const bool in_make : {true, false}) {
      run(SIZE_MAX, in_make);
      const size_t once = phase_calls;
      for (int again = 0; again < 3; again++) {
        run(SIZE_MAX, in_make);
        EXPECT_EQ(phase_calls, once) << "the allocations of a phase differ from run to run" << (in_make ? " (making)" : " (reading)");
      }
    }
  }
  const size_t first = env_size("GHOTI_OOM_FIRST", 1);
  const size_t stride = sc.warm ? 1 : env_size("GHOTI_OOM_STRIDE", sc.cold_stride);
  for (const bool in_make : {true, false}) {
    // every one of the first allocations, which are the distinct sites (a context, a session, the first record), then every eleventh: the sites past them repeat
    // (a declaration added to the block, a value made) hundreds of times, and a stride that is coprime with their period still lands on each of them in turn
    for (size_t n = first; n < env_size("GHOTI_OOM_LAST", 100000); n += n < 80 ? 1 : stride) {
      if (!run(n, in_make)) {
        break;
      }
    }
  }
  EXPECT_GT(failed_runs, 20u) << "the sweep reached the allocations of the layer";
}

TEST(CssomComputedOom, ReadingAnElement) {
  sweep({"element", "#a", nullptr, false, false});
}

TEST(CssomComputedOom, ReadingAnElementWhoseDeclarationsRollBackAfterTheirFunctionsWereReplaced) {
  sweep({"rolled back", "#r", nullptr, false, false, false, 97});
}

TEST(CssomComputedOom, ReadingAPseudoElement) {
  sweep({"pseudo-element", "#a", "::before", false, false, false, 97});
}

TEST(CssomComputedOom, ReadingWithTheLayout) {
  sweep({"layout", "#b", nullptr, true, false});
}

/* The sampling of an animation: the `@keyframes` rules collected from the sheets, the time asked of the layout, the frames computed, the animated values declared and the style computed again. */
TEST(CssomComputedOom, ReadingAnAnimatedElement) {
  sweep({"animation", "#b", nullptr, true, false, true});
}

TEST(CssomComputedOom, ReadingAnAnimatedElementWhoseTimeWasNotGiven) {
  sweep({"animation without a time", "#b", nullptr, true, false, false, 97});
}

TEST(CssomComputedOom, ReadingAgainAfterTheTreeMoved) {
  sweep({"after a move", "#a", nullptr, false, true, false, 97});
}

/* The same reads with the compute context already made (an element read before), every allocation of the read failed. The sweeps above reach the read through the
   making of the context, which is some twenty-five thousand allocations of the same sites in every scenario, so a stride that lands on a site of the read itself
   is a matter of how many allocations the context made: the leak of a style in the step that lists the declarations to roll back was found by a stride that landed
   on its one allocation on one platform and not on another. Here the read is a few hundred allocations and none is skipped.

   The context of these is the test's own, with a fixed hash key (SameEveryRun): with the document's, the allocations of one read differ in number from run to run.

   Each of these costs the making of a context for each of those allocations. The first two (an element, and one whose declarations roll back: the paths every
   read takes, and the one that was found) run always; the others are the same sweep over a pseudo-element, a layout, an animation and a moved tree, and run with
   GMARK_TEST_FULL=1 in the environment (the switch the sanitizer reductions of the other tests use), which a sanitizer or valgrind run sets. Without it they are
   reported as skipped. */
void sweep_warm(Scenario sc, const char * warm, bool always = true) {
  if (!always && !std::getenv("GMARK_TEST_FULL")) {
    GTEST_SKIP() << "every allocation of the read with the context made: GMARK_TEST_FULL=1";
  }
  sc.warm = warm;
  sweep(sc);
}

TEST(CssomComputedOom, ReadingAnElementWithTheContextMade) {
  sweep_warm({"element, warm", "#a", nullptr, false, false}, "#d");
}

TEST(CssomComputedOom, ReadingAnElementWhoseDeclarationsRollBackWithTheContextMade) {
  sweep_warm({"rolled back, warm", "#r", nullptr, false, false}, "#a");
}

TEST(CssomComputedOom, ReadingAPseudoElementWithTheContextMade) {
  sweep_warm({"pseudo-element, warm", "#a", "::before", false, false}, "#d", false);
}

TEST(CssomComputedOom, ReadingWithTheLayoutWithTheContextMade) {
  sweep_warm({"layout, warm", "#b", nullptr, true, false}, "#a", false);
}

TEST(CssomComputedOom, ReadingAnAnimatedElementWithTheContextMade) {
  sweep_warm({"animation, warm", "#b", nullptr, true, false, true}, "#a", false);
}

TEST(CssomComputedOom, ReadingAnAnimatedElementWhoseTimeWasNotGivenWithTheContextMade) {
  sweep_warm({"animation without a time, warm", "#b", nullptr, true, false, false}, "#a", false);
}

TEST(CssomComputedOom, ReadingAgainAfterTheTreeMovedWithTheContextMade) {
  sweep_warm({"after a move, warm", "#a", nullptr, false, true}, "#d", false);
}

/* The list of the refused properties is an allocation of the read: without it the read fails whole, and it never gives a value the layout refused */
TEST(CssomComputedOom, ReadingWithALayoutThatRefuses) {
  struct Refuse {
    static GMARK_CSS_Status used(void *, const void *, const GMARK_CSS_Selector_List *, GMARK_CSS_Property_Id, bool * applies, GMARK_CSS_Value_Set **) {
      *applies = false;
      return GMARK_CSS_E_UNSUPPORTED;
    }
  };
  GMARK_CSSOM_Layout_Interface iface{};
  iface.size = sizeof iface;
  iface.used_value = &Refuse::used;
  size_t completed = 0, failed = 0;
  for (size_t n = 1; completed < 3 && n < 100000; n++) {
    SCOPED_TRACE(n);
    FaultAllocator fa;
    {
      Cs m(kHtml, [&](GMARK_CSSOM_Config & c) { c.layout = &iface; }, &fa.alloc);
      Decl other = m.computed("#d");
      ASSERT_GT(length(other.d), 400u);   /* the context is made */
      Decl a = m.computed("#a");
      fa.arm(n);
      char * out = nullptr;
      size_t len = 0;
      const GMARK_CSS_Status st = gmark_cssom_decl_get_property_value(a.d, "width", 5, &out, &len);
      const bool fired = fa.failed;
      fa.disarm();
      EXPECT_EQ(out, nullptr);
      if (st == GMARK_CSS_E_OOM) {
        failed++;
      }
      else {
        EXPECT_EQ(st, GMARK_CSS_E_UNSUPPORTED);
      }
      completed += fired ? 0 : 1;
      EXPECT_EQ(get(a.d, "display"), "inline") << "and reads afterwards";
    }
    EXPECT_TRUE(fa.live.empty());
  }
  EXPECT_GT(failed, 0u);
}

/* the shortest forms are made from the computed or used value by allocating: each failure is reported, leaks nothing, and the next read answers */
TEST(CssomComputedOom, ReadingTheShortestForms) {
  struct Used {
    static GMARK_CSS_Status used(void *, const void *, const GMARK_CSS_Selector_List *, GMARK_CSS_Property_Id property, bool * applies, GMARK_CSS_Value_Set ** out) {
      GMARK_CSS_Property_Info info;
      gmark_css_registry_property_info(R(), property, &info);
      *applies = false;
      if (std::string(info.name, info.name_length) == "transform-origin") {
        GMARK_CSS_Property_Value pv;
        std::memset(&pv, 0, sizeof pv);
        const GMARK_CSS_Status st = gmark_css_parse_property_text(R(), info.name, info.name_length, "60px 30px", 9, nullptr, &pv);
        if (st != GMARK_CSS_OK) {
          return st;
        }
        *out = pv.set;
        *applies = true;
      }
      return GMARK_CSS_OK;
    }
  };
  GMARK_CSSOM_Layout_Interface iface{};
  iface.size = sizeof iface;
  iface.used_value = &Used::used;
  const char * page = "<!DOCTYPE html><html><head><style>p{transform-origin:left;border-spacing:2px 2px;hyphenate-limit-chars:5 2 2}</style></head><body><p id=a>x</p></body></html>";
  const struct {
    const char * property;
    const char * value;
  } cases[] = {{"transform-origin", "60px 30px"}, {"border-spacing", "2px"}, {"hyphenate-limit-chars", "5 2"}};
  size_t completed = 0, failed = 0;
  for (size_t n = 1; completed < 3 && n < 100000; n++) {
    SCOPED_TRACE(n);
    FaultAllocator fa;
    {
      Cs m(page, [&](GMARK_CSSOM_Config & c) { c.layout = &iface; }, &fa.alloc);
      Decl a = m.computed("#a");
      fa.arm(n);
      bool ok = true;
      for (const auto & c : cases) {
        char * out = nullptr;
        size_t len = 0;
        const GMARK_CSS_Status st = gmark_cssom_decl_get_property_value(a.d, c.property, std::strlen(c.property), &out, &len);
        if (st == GMARK_CSS_OK) {
          EXPECT_EQ(std::string(out, len), c.value) << c.property;
          gmark_cssom_buffer_free(gmark_cssom_document_allocator(gmark_cssom_decl_document(a.d)), out);
        }
        else {
          EXPECT_EQ(st, GMARK_CSS_E_OOM) << c.property;
          ok = false;
        }
      }
      const bool fired = fa.failed;
      fa.disarm();
      failed += ok ? 0 : 1;
      completed += fired ? 0 : 1;
      for (const auto & c : cases) {
        EXPECT_EQ(get(a.d, c.property), c.value) << "and reads afterwards";
      }
    }
    EXPECT_TRUE(fa.live.empty());
  }
  EXPECT_GT(failed, 0u);
}

/* gmark_cssom_document_element_released() from a callback of a read writes the element down for the end of the read; when that cannot be done the computed state of the
   document is frozen at the end of the read instead. The read in flight finishes either way, nothing leaks and a declaration made afterwards is healthy. */
TEST(CssomComputedOom, AReleaseFromTheCallbackOfAReadThatCannotBeWrittenDown) {
  struct Probe {
    std::function<void()> act;
    int calls = 0;
    static GMARK_CSS_Status used(void * user, const void *, const GMARK_CSS_Selector_List *, GMARK_CSS_Property_Id, bool * applies, GMARK_CSS_Value_Set **) {
      Probe * self = static_cast<Probe *>(user);
      if (self->calls++ == 0 && self->act) {
        self->act();
      }
      *applies = false;
      return GMARK_CSS_OK;
    }
  };
  for (size_t n = 1; n <= 3; n++) {
    SCOPED_TRACE(n);
    Probe probe;
    GMARK_CSSOM_Layout_Interface iface{};
    iface.size = sizeof iface;
    iface.user = &probe;
    iface.used_value = &Probe::used;
    FaultAllocator fa;
    bool fired = false;
    {
      Cs m(kHtml, [&](GMARK_CSSOM_Config & c) { c.layout = &iface; }, &fa.alloc);
      Decl a = m.computed("#a");
      Decl b = m.computed("#b");
      EXPECT_EQ(get(b.d, "color"), "rgb(255, 0, 0)");
      probe.calls = 0;
      probe.act = [&] {
        fa.arm(n);
        gmark_cssom_document_element_released(m.d(), m.handle("#a"));
        fired = fa.failed;
        fa.disarm();
      };
      GMARK_CSS_Status st = GMARK_CSS_OK;
      EXPECT_FALSE(everything(a.d, &st).empty());
      EXPECT_EQ(st, GMARK_CSS_OK) << "the read finished";
      EXPECT_GE(probe.calls, 1) << "the callback ran during the read";
      set_attr(m.el("#b"), "class", "x");
      if (fired) {
        EXPECT_EQ(get(b.d, "color"), "rgb(255, 0, 0)") << "the release could not be written down: every declaration is frozen, as at the release of the document";
      }
      else {
        EXPECT_NE(get(b.d, "color"), "rgb(255, 0, 0)") << "a declaration of another element goes on reading";
      }
      Decl again = m.computed("#a");
      EXPECT_FALSE(get(again.d, "margin-top").empty()) << "a declaration made afterwards is healthy";
    }
    EXPECT_TRUE(fa.live.empty()) << "a leak";
    EXPECT_EQ(fa.bad_frees, 0u);
    if (n == 1) {
      EXPECT_TRUE(fired) << "the first allocation of the release was failed";
    }
  }
}

}  // namespace
