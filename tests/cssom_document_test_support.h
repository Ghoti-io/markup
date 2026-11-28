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
 * What the tests of the CSSOM document share (css_cssom_document.h): a Markup page behind the adapter, a document made over it, compiled sheets, conditions objects of a given width,
 * an import callback with a table of texts, and the cascaded value of a property of an element through the document's index.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CSSOM_DOCUMENT_TEST_SUPPORT_H
#define GHOTI_IO_GMARK_TESTS_CSSOM_DOCUMENT_TEST_SUPPORT_H

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>
#include <ghoti.io/markup/tree/tree_query.h>

#include "css_cascade_test_support.h"
#include "css_test_support.h"
#include "cssom_test_support.h"

namespace cod {

using namespace cot;

/// A conditions object for a viewport of this width (the registry's defaults otherwise); freed with the object.
struct Cond {
  GMARK_CSS_Conditions * c = nullptr;
  explicit Cond(double width = 1280, const GMARK_Allocator * alloc = nullptr, double height = 800) {
    GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(nullptr);
    env.viewport.width = width;
    env.viewport.height = height;
    env.device.width = width;
    env.device.height = height;
    GMARK_CSS_Conditions_Options o = gmark_css_conditions_options_default();
    o.media = &env;
    o.allocator = alloc;
    EXPECT_EQ(gmark_css_conditions_new(R(), &o, &c), GMARK_CSS_OK);
  }
  Cond(const Cond &) = delete;
  Cond & operator=(const Cond &) = delete;
  ~Cond() {
    gmark_css_conditions_free(c);
  }
};

/// A compiled sheet of a text; freed with the object.
struct Compiled {
  GMARK_CSS_Sheet * s = nullptr;
  explicit Compiled(const std::string & text) {
    css_test::Parsed p;
    css_test::parse_into(p, gmark_css_parse_stylesheet, text);
    EXPECT_EQ(p.status, GMARK_CSS_OK);
    EXPECT_EQ(gmark_css_sheet_compile(p.tree, R(), nullptr, &s, nullptr), GMARK_CSS_OK);
  }
  Compiled(const Compiled &) = delete;
  Compiled & operator=(const Compiled &) = delete;
  ~Compiled() {
    gmark_css_sheet_free(s);
  }
};

/// A Markup page, its adapter and the options a document over it is made with.
struct Page {
  GMARK_Tree_Document * markup = nullptr;
  GMARK_CSS_Markup_Adapter * adapter = nullptr;
  GMARK_CSS_Selector_Match_Options mo{};
  explicit Page(const std::string & html = "<!DOCTYPE html><div id=d class=card><p id=a class=lead>x</p><p id=b>y</p><span id=s>z</span></div>") {
    GMARK_HTML_Result hr;
    std::memset(&hr, 0, sizeof hr);
    EXPECT_EQ(gmark_html_parse(html.data(), html.size(), nullptr, &markup, &hr), GMARK_HTML_OK);
    gmark_html_result_free(&hr);
    EXPECT_EQ(gmark_css_markup_adapter_new(markup, nullptr, &adapter), GMARK_CSS_OK);
    mo = gmark_css_markup_match_options(adapter);
  }
  Page(const Page &) = delete;
  Page & operator=(const Page &) = delete;
  ~Page() {
    gmark_css_markup_adapter_free(adapter);
    gmark_tree_document_free(markup);
  }
  /// The elements matching a selector, in tree order.
  std::vector<GMARK_Tree_Node *> all(const char * selector) const {
    GMARK_Tree_Node ** nodes = nullptr;
    size_t n = 0;
    EXPECT_EQ(gmark_tree_query_selector_all(gmark_tree_document_root(markup), selector, std::strlen(selector), nullptr, &nodes, &n, nullptr), GMARK_TREE_OK);
    std::vector<GMARK_Tree_Node *> out(nodes, nodes + n);
    gmark_tree_query_free(nullptr, nodes);
    return out;
  }
};

/// The cascaded value of a property of the first element matching a selector, through an index ("-" for none): the answer of the cascade the engine would give.
inline std::string cascaded(const Page & page, const GMARK_CSS_Rule_Index * index, const char * selector, const char * property) {
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  EXPECT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(page.adapter), &page.mo, &ctx), GMARK_CSS_OK);
  const std::vector<GMARK_Tree_Node *> els = page.all(selector);
  std::string out = "<no element>";
  if (!els.empty()) {
    cas::Set set(nullptr);
    EXPECT_EQ(gmark_css_rules_collect(index, ctx, gmark_css_markup_handle(els[0]), nullptr, set.s, nullptr, nullptr), GMARK_CSS_OK);
    cas::Out o(set);
    out = o.value(property);
  }
  gmark_css_selector_match_context_free(ctx);
  return out;
}

/// A CSSOM document over a page with the adapter's element interface and match options; `tweak` adjusts the config. `index()` is the document's index; `value()` the cascaded value of a
/// property of the first element a selector matches, through it.
struct World {
  Page page;
  std::unique_ptr<Doc> doc;
  explicit World(const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr, const GMARK_Allocator * alloc = nullptr, const std::string & html = "") :
      page(html.empty() ? std::string("<!DOCTYPE html><div id=d class=card><p id=a class=lead>x</p><p id=b>y</p><span id=s>z</span></div>") : html) {
    doc = std::make_unique<Doc>(
        [&](GMARK_CSSOM_Config & c) {
          c.element_interface = gmark_css_markup_interface(page.adapter);
          c.match_options = &page.mo;
          if (tweak) {
            tweak(c);
          }
        },
        alloc);
  }
  GMARK_CSSOM_Document * d() const {
    return doc->d;
  }
  const GMARK_CSS_Rule_Index * index(GMARK_CSS_Status * status = nullptr) {
    const GMARK_CSS_Rule_Index * x = nullptr;
    const GMARK_CSS_Status st = gmark_cssom_document_index(doc->d, &x);
    if (status) {
      *status = st;
    } else {
      EXPECT_EQ(st, GMARK_CSS_OK);
    }
    return st == GMARK_CSS_OK ? x : nullptr;
  }
  std::string value(const char * selector, const char * property) {
    const GMARK_CSS_Rule_Index * x = index();
    return x ? cascaded(page, x, selector, property) : "<no index>";
  }
  GMARK_CSSOM_Counters counters() const {
    GMARK_CSSOM_Counters c;
    EXPECT_EQ(gmark_cssom_document_counters(doc->d, &c), GMARK_CSS_OK);
    return c;
  }
};

/// An owner sheet in the document's scope (parsed, put at the end of `styleSheets`); it is held by the scope and by the object.
struct Owned : Sheet {
  Owned(World & w, const std::string & text, const GMARK_CSSOM_Sheet_Options * options = nullptr) : Sheet(*w.doc, text, options) {
    EXPECT_EQ(status, GMARK_CSS_OK);
    GMARK_CSSOM_Scope * scope = gmark_cssom_document_scope(w.d());
    EXPECT_EQ(gmark_cssom_scope_insert_sheet(scope, s, gmark_cssom_scope_sheet_count(scope), nullptr), GMARK_CSS_OK);
  }
};

/// A scope that releases itself.
struct Scope {
  GMARK_CSSOM_Scope * s = nullptr;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  Scope(GMARK_CSSOM_Document * d, const void * handle, bool shadow, GMARK_CSSOM_Scope * parent = nullptr, uint32_t context = 0) {
    GMARK_CSSOM_Scope_Options o = gmark_cssom_scope_options_default();
    o.handle = handle;
    o.shadow = shadow;
    o.parent = parent;
    o.context = context;
    status = gmark_cssom_scope_new(d, &o, &s);
  }
  Scope(const Scope &) = delete;
  Scope & operator=(const Scope &) = delete;
  ~Scope() {
    gmark_cssom_scope_release(s);
  }
};

/// A constructed sheet that releases itself.
struct Constructed {
  GMARK_CSSOM_Sheet * s = nullptr;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  explicit Constructed(Doc & doc, const std::string & text = "", const GMARK_CSSOM_Sheet_Options * options = nullptr) {
    status = gmark_cssom_sheet_new_constructed(doc.d, options, &s);
    if (status == GMARK_CSS_OK && !text.empty()) {
      status = gmark_cssom_sheet_replace_sync(s, text.data(), text.size(), nullptr);
    }
  }
  Constructed(const Constructed &) = delete;
  Constructed & operator=(const Constructed &) = delete;
  ~Constructed() {
    gmark_cssom_sheet_release(s);
  }
};

/// The import callback with a table: an `href` maps to the text of its sheet, or to "pending" or "failed". Every request is recorded.
struct Importer {
  struct Seen {
    std::string href, media, base, supports, layer;
    bool has_supports = false, has_layer = false;
    size_t depth = 0;
    const void * rule = nullptr;
    const void * sheet = nullptr;
  };
  std::map<std::string, std::string> table;
  std::vector<Seen> seen;
  GMARK_CSS_Status fail = GMARK_CSS_OK;           ///< Returned instead of an answer.
  std::function<void(const GMARK_CSSOM_Import_Request &)> inside;   ///< Runs inside the callback.
  GMARK_CSSOM_Sheet * given = nullptr;           ///< A sheet to give for any href not in the table (a sheet the test made).
  std::vector<GMARK_CSSOM_Sheet *> made;

  void install(GMARK_CSSOM_Config & c) {
    c.import = &Importer::call;
    c.import_user = this;
  }
  static GMARK_CSS_Status call(void * user, const GMARK_CSSOM_Import_Request * req, GMARK_CSSOM_Sheet ** sheet, GMARK_CSSOM_Import_Outcome * outcome) {
    Importer * self = static_cast<Importer *>(user);
    Seen s;
    s.href.assign(req->href, req->href_length);
    s.media = req->media ? req->media : "";
    s.base = req->base_url ? req->base_url : "";
    s.has_supports = req->supports != nullptr;
    s.supports = req->supports ? req->supports : "";
    s.has_layer = req->layer != nullptr;
    s.layer = req->layer ? req->layer : "";
    s.depth = req->depth;
    s.rule = req->rule;
    s.sheet = req->sheet;
    self->seen.push_back(s);
    if (self->inside) {
      self->inside(*req);
    }
    if (self->fail != GMARK_CSS_OK) {
      return self->fail;
    }
    auto it = self->table.find(s.href);
    if (it == self->table.end()) {
      if (self->given) {
        *sheet = gmark_cssom_sheet_retain(self->given);
        return GMARK_CSS_OK;
      }
      *outcome = GMARK_CSSOM_IMPORT_FAILED;
      return GMARK_CSS_OK;
    }
    if (it->second == "pending") {
      *outcome = GMARK_CSSOM_IMPORT_PENDING;
      return GMARK_CSS_OK;
    }
    if (it->second == "failed") {
      *outcome = GMARK_CSSOM_IMPORT_FAILED;
      return GMARK_CSS_OK;
    }
    GMARK_CSSOM_Sheet * made = nullptr;
    GMARK_CSSOM_Document * doc = gmark_cssom_sheet_document(req->sheet);
    const GMARK_CSS_Status st = gmark_cssom_sheet_new_parsed(doc, it->second.data(), it->second.size(), nullptr, &made);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    *sheet = made;
    *outcome = GMARK_CSSOM_IMPORT_LOADED;
    return GMARK_CSS_OK;
  }
};

}  // namespace cod

#endif
