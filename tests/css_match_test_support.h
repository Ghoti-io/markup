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
 * Shared by the tests of matching and of the Markup queries: a document parsed from HTML or XML text, an id lookup, and queries by selector text that return the ids of the
 * elements in document order.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CSS_MATCH_TEST_SUPPORT_H
#define GHOTI_IO_GMARK_TESTS_CSS_MATCH_TEST_SUPPORT_H

#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>
#include <ghoti.io/markup/xml.h>

namespace cmatch {

struct Doc {
  GMARK_Tree_Document * doc = nullptr;
  std::map<std::string, const GMARK_Tree_Node *> ids;

  Doc() = default;
  Doc(const Doc &) = delete;
  Doc & operator=(const Doc &) = delete;
  ~Doc() {
    gmark_tree_document_free(doc);
  }

  bool html(const std::string & text) {
    GMARK_HTML_Result r;
    std::memset(&r, 0, sizeof r);
    const GMARK_HTML_Status s = gmark_html_parse(text.data(), text.size(), nullptr, &doc, &r);
    gmark_html_result_free(&r);
    index();
    return s == GMARK_HTML_OK && doc;
  }

  bool xml(const std::string & text) {
    GMARK_XML_Error err;
    const bool ok = gmark_xml_parse(text.data(), text.size(), nullptr, &doc, &err) == GMARK_XML_OK;
    index();
    return ok;
  }

  void index() {
    ids.clear();
    if (!doc) {
      return;
    }
    const GMARK_Tree_Node * root = gmark_tree_document_root(doc);
    for (const GMARK_Tree_Node * n = root; n; n = gmark_tree_node_next_in_order(root, n, false)) {
      if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT) {
        GMARK_Tree_Attribute a;
        if (gmark_tree_element_get_attribute(n, nullptr, "id", &a)) {
          ids[std::string(a.value, a.value_length)] = n;
        }
      }
    }
  }

  const GMARK_Tree_Node * root() const {
    return gmark_tree_document_root(doc);
  }

  const GMARK_Tree_Node * at(const std::string & id) const {
    auto it = ids.find(id);
    return it == ids.end() ? nullptr : it->second;
  }
};

inline std::string id_of(const GMARK_Tree_Node * n) {
  GMARK_Tree_Attribute a;
  if (n && gmark_tree_element_get_attribute(n, nullptr, "id", &a)) {
    return std::string(a.value, a.value_length);
  }
  return n ? std::string("<") + gmark_tree_element_local_name(n) + ">" : "(null)";
}

/// The ids of the descendants of `scope` that the selector matches, joined by spaces; "!syntax" for a syntax error, "!<status>" for any other failure.
inline std::string all(const GMARK_Tree_Node * scope, const std::string & sel, const GMARK_Tree_Query_Options * options = nullptr) {
  GMARK_Tree_Node ** out = nullptr;
  size_t n = 0;
  GMARK_Tree_Query_Result r;
  std::memset(&r, 0, sizeof r);
  const GMARK_Tree_Status st = gmark_tree_query_selector_all(scope, sel.data(), sel.size(), options, &out, &n, &r);
  std::string s;
  if (st == GMARK_TREE_E_SELECTOR) {
    s = "!syntax";
  }
  else if (st != GMARK_TREE_OK) {
    s = std::string("!") + gmark_tree_status_string(st);
  }
  else {
    for (size_t i = 0; i < n; i++) {
      s += (i ? " " : "") + id_of(out[i]);
    }
    gmark_tree_query_free(options, out);
  }
  gmark_tree_query_result_free(&r);
  return s;
}

inline std::string all(const Doc & d, const std::string & sel) {
  return all(d.root(), sel);
}

inline std::string within(const Doc & d, const std::string & scope_id, const std::string & sel) {
  return all(d.at(scope_id), sel);
}

inline bool matches(const GMARK_Tree_Node * el, const std::string & sel, const GMARK_Tree_Query_Options * options = nullptr) {
  bool out = false;
  GMARK_Tree_Query_Result r;
  std::memset(&r, 0, sizeof r);
  gmark_tree_matches(el, sel.data(), sel.size(), options, &out, &r);
  gmark_tree_query_result_free(&r);
  return out;
}

}  // namespace cmatch

#endif // GHOTI_IO_GMARK_TESTS_CSS_MATCH_TEST_SUPPORT_H
