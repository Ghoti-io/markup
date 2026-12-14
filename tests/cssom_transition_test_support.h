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
 * What the tests of `getComputedStyle()` under CSS Transitions share: a page, a tracker over its document and the layout hooks that give the tracker's sets.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CSSOM_TRANSITION_TEST_SUPPORT_H
#define GHOTI_IO_GMARK_TESTS_CSSOM_TRANSITION_TEST_SUPPORT_H

#include <cstring>
#include <functional>
#include <string>

#include <gtest/gtest.h>

#include "cssom_computed_test_support.h"

namespace cc {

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

inline std::string page(const std::string & css, const std::string & body = "<div id=t></div>") {
  return "<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body>" + body + "</body></html>";
}

} // namespace cc

#endif
