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
 * What the Markup binding tests share: a Markup page, a CSSOM document over it with the Markup tree-version hook, a binding of the two, and short names for the edits of a Markup tree
 * a `<style>` element sees.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CSSOM_MARKUP_TEST_SUPPORT_H
#define GHOTI_IO_GMARK_TESTS_CSSOM_MARKUP_TEST_SUPPORT_H

#include <ghoti.io/markup/css/css_cssom_markup.h>

#include "cssom_events_test_support.h"

namespace com {

using namespace coe;

inline const char * kSample =
    "<!DOCTYPE html><html><head><style id=s1>p{color:red}</style></head>"
    "<body><div id=d><p id=a class=lead>x</p><p id=b>y</p></div><style id=s2>p{margin-top:1px}</style></body></html>";

/// A Markup page, a CSSOM document over it, and a binding of the document's own scope.
struct Mk {
  std::unique_ptr<Page> page;
  std::unique_ptr<Doc> doc;
  GMARK_CSSOM_Markup_Binding * binding = nullptr;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  GMARK_CSSOM_Markup_Options options = gmark_cssom_markup_options_default();

  explicit Mk(const std::string & html = kSample, const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr, const GMARK_Allocator * alloc = nullptr,
      const GMARK_CSSOM_Markup_Options * mo = nullptr, bool bind = true) {
    page = std::make_unique<Page>(html);
    doc = std::make_unique<Doc>(
        [&](GMARK_CSSOM_Config & c) {
          c.element_interface = gmark_css_markup_interface(page->adapter);
          c.match_options = &page->mo;
          c.tree_version = &gmark_cssom_markup_tree_version;
          c.tree_version_user = page->markup;
          if (tweak) {
            tweak(c);
          }
        },
        alloc);
    if (mo) {
      options = *mo;
    }
    if (bind) {
      status = gmark_cssom_markup_binding_new(doc->d, scope(), page->markup, &options, &binding);
    }
  }
  Mk(const Mk &) = delete;
  Mk & operator=(const Mk &) = delete;
  ~Mk() {
    gmark_cssom_markup_binding_free(binding);
  }
  GMARK_CSSOM_Document * d() const {
    return doc->d;
  }
  GMARK_CSSOM_Scope * scope() const {
    return gmark_cssom_document_scope(doc->d);
  }
  GMARK_Tree_Document * markup() const {
    return page->markup;
  }
  GMARK_CSS_Status sync(GMARK_CSSOM_Outcome * o = nullptr) {
    return gmark_cssom_markup_sync(binding, o);
  }
  GMARK_Tree_Node * el(const char * selector, size_t index = 0) const {
    const auto v = page->all(selector);
    return index < v.size() ? v[index] : nullptr;
  }
  GMARK_CSSOM_Markup_Counters counters() const {
    GMARK_CSSOM_Markup_Counters c;
    EXPECT_EQ(gmark_cssom_markup_binding_counters(binding, &c), GMARK_CSS_OK);
    return c;
  }
  /// The sheet of an element (retained: the caller releases), or NULL.
  GMARK_CSSOM_Sheet * sheet(GMARK_Tree_Node * e) const {
    return gmark_cssom_markup_sheet_of(binding, e);
  }
  size_t count() const {
    return gmark_cssom_scope_sheet_count(scope());
  }
  /// The first rule's selector of each sheet of `styleSheets`, in order, "-" for a sheet with no rules.
  std::string order() const {
    std::string out;
    for (size_t i = 0; i < count(); i++) {
      GMARK_CSSOM_Sheet * s = gmark_cssom_scope_sheet_at(scope(), i);
      const GMARK_CSSOM_Rule_List * l = nullptr;
      EXPECT_EQ(gmark_cssom_sheet_rules(s, &l), GMARK_CSS_OK);
      GMARK_CSSOM_Rule * r = gmark_cssom_rule_list_at(l, 0);
      std::string sel = "-";
      if (r) {
        char * t = nullptr;
        size_t n = 0;
        if (gmark_cssom_rule_selector_text(r, &t, &n) == GMARK_CSS_OK) {
          sel.assign(t, n);
          gmark_cssom_buffer_free(gmark_cssom_document_allocator(doc->d), t);
        }
        gmark_cssom_rule_release(r);
      }
      if (!out.empty()) {
        out += ",";
      }
      out += sel;
      gmark_cssom_sheet_release(s);
    }
    return out;
  }
  std::string value(const char * selector, const char * property) {
    const GMARK_CSS_Rule_Index * x = nullptr;
    EXPECT_EQ(gmark_cssom_document_index(doc->d, &x), GMARK_CSS_OK);
    return x ? cascaded(*page, x, selector, property) : "<no index>";
  }
};

/// Replace the children of an element with one text node.
inline void set_text(GMARK_Tree_Document * m, GMARK_Tree_Node * e, const std::string & text) {
  while (GMARK_Tree_Node * c = gmark_tree_node_first_child(e)) {
    EXPECT_EQ(gmark_tree_remove(c), GMARK_TREE_OK);
    gmark_tree_node_free(c);
  }
  GMARK_Tree_Node * t = nullptr;
  ASSERT_EQ(gmark_tree_create_text(m, text.data(), text.size(), &t), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(e, t), GMARK_TREE_OK);
}

inline void set_attr(GMARK_Tree_Node * e, const char * name, const std::string & value) {
  EXPECT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, name, value.data(), value.size()), GMARK_TREE_OK);
}

/// A new element (detached) in the HTML namespace, or in `ns`.
inline GMARK_Tree_Node * make(GMARK_Tree_Document * m, const char * local, const char * ns = GMARK_TREE_NS_HTML) {
  GMARK_Tree_Node * e = nullptr;
  EXPECT_EQ(gmark_tree_create_element(m, ns, nullptr, local, &e), GMARK_TREE_OK);
  return e;
}

/// A new `<style>` with this text (detached).
inline GMARK_Tree_Node * make_style(GMARK_Tree_Document * m, const std::string & text, const char * ns = GMARK_TREE_NS_HTML) {
  GMARK_Tree_Node * e = make(m, "style", ns);
  if (!text.empty()) {
    set_text(m, e, text);
  }
  return e;
}

inline void append(GMARK_Tree_Node * parent, GMARK_Tree_Node * child) {
  EXPECT_EQ(gmark_tree_append_child(parent, child), GMARK_TREE_OK);
}

inline void detach(GMARK_Tree_Node * n) {
  EXPECT_EQ(gmark_tree_remove(n), GMARK_TREE_OK);
}

/// The id of a sheet in the scope at an index, "0" if none.
inline uint64_t id_at(GMARK_CSSOM_Scope * scope, size_t i) {
  GMARK_CSSOM_Sheet * s = gmark_cssom_scope_sheet_at(scope, i);
  const uint64_t id = s ? gmark_cssom_sheet_id(s) : 0;
  gmark_cssom_sheet_release(s);
  return id;
}

/// The snapshot a sheet has (its identity is the pointer).
inline const GMARK_CSS_Sheet * snap(GMARK_CSSOM_Sheet * s) {
  GMARK_CSS_Sheet * x = nullptr;
  EXPECT_EQ(gmark_cssom_sheet_snapshot(s, &x), GMARK_CSS_OK);
  gmark_css_sheet_free(x);
  return x;
}

}  // namespace com

#endif
