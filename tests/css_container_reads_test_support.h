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
 * A document for the tests of the container-query dependency report (css_condition.h): a synthetic tree with a flat-tree `inheritance_parent`, style sheets (in the document or in a shadow
 * tree), a conditions object with a container interface, a compute context whose `container_size` and `condition` callbacks answer in one of several ways, and the computed style
 * of every element and pseudo-element, computed top down through gmark_css_style_compute() with one call that tracks the reads. The report is read back as a set of
 * (element, pseudo-element, container, kinds), so that two runs compare as sets.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CSS_CONTAINER_READS_TEST_SUPPORT_H
#define GHOTI_IO_GMARK_TESTS_CSS_CONTAINER_READS_TEST_SUPPORT_H

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "css_cascade_test_support.h"
#include "css_container_test_support.h"
#include "css_synth_tree.h"
#include "css_test_support.h"
#include "tree_test_support.h"

namespace rd {

using cas::R;

/// How the compute context's `container_size` callback answers.
enum class Units {
  None,        ///< No callback: a `cq*` unit is GMARK_CSS_E_UNSUPPORTED.
  Helper,      ///< gmark_css_container_environment_size() with the document's call.
  HelperNoCall,///< The same with a NULL call: the callback holds none, and the report is found through the open computation.
  Custom,      ///< The callback's own walk up the tree: it never reaches the library's answer, which the report must notice.
};

/// One line of the report: (element index, pseudo-element text or "", container index or -1, kinds).
using Line = std::tuple<int, std::string, int, uint32_t>;
using Lines = std::set<Line>;
using Key = std::pair<int, std::string>;

/// Added to a container's index in a Line when the container is the `::details-content` of that element.
constexpr int SLOT = 1000;

struct SheetSpec {
  std::string css;
  int shadow = 0;       ///< The shadow tree scope the sheet is registered for (0: the document).
  uint32_t context = 0;
};

inline std::string kinds_text(uint32_t k) {
  std::string s;
  const std::pair<uint32_t, const char *> names[] = {{GMARK_CSS_CONTAINER_READ_SIZE, "size"}, {GMARK_CSS_CONTAINER_READ_SCROLL_STATE, "scroll"}, {GMARK_CSS_CONTAINER_READ_STYLE, "style"},
      {GMARK_CSS_CONTAINER_READ_UNIT, "unit"}, {GMARK_CSS_CONTAINER_READ_ANCHORED, "anchored"}, {GMARK_CSS_CONTAINER_READ_UNNAMED, "unnamed"}};
  for (const auto & n : names) {
    if (k & n.first) {
      s += (s.empty() ? "" : "+") + std::string(n.second);
    }
  }
  return s.empty() ? "none" : s;
}

inline std::string lines_text(const Lines & l) {
  std::string s;
  for (const Line & x : l) {
    s += "  e" + std::to_string(std::get<0>(x)) + std::get<1>(x) + " reads " + (std::get<2>(x) < 0 ? std::string("?") : "e" + std::to_string(std::get<2>(x))) + " [" + kinds_text(std::get<3>(x)) + "]\n";
  }
  return s.empty() ? "  (nothing)\n" : s;
}

struct Doc {
  synth::Tree t;
  std::map<int, std::string> own;                        ///< Declarations of an element beside the sheets' (as a `style` attribute would write them).
  std::map<int, GMARK_CSS_Container_Metrics> boxes;      ///< The content box of an element; none: no principal box.
  std::map<int, GMARK_CSS_Container_Metrics> slot_boxes; ///< The content box of an element's `::details-content`.
  std::map<int, GMARK_CSS_Container_Scroll_State> scroll;
  std::map<int, std::string> fallback;                   ///< The position-try fallback applied to an anchored container (default `none`).
  std::map<int, bool> size_container;                    ///< For the Custom callback: an element that is a `size` container (what the callback's own walk looks for).
  std::vector<SheetSpec> sheets;
  std::string functions;                                 ///< `@function` rules, if any.
  std::string properties = "@property --len { syntax: '<length>'; inherits: false; initial-value: 0px }";
  Units units = Units::Helper;
  bool track = true;
  bool flat = true;                                      ///< `inheritance_parent` follows the flat tree (a slotted element's is its slot; a shadow tree's top element's is its host).
  const GMARK_Allocator * alloc = nullptr;               ///< For the conditions object and the call (and so for the report).
  const GMARK_Allocator * compute_alloc = nullptr;

  std::map<Key, GMARK_CSS_Computed_Style *> styles;
  std::map<std::string, GMARK_CSS_Selector_List *> pseudo_lists;
  std::map<const void *, std::string> pseudo_names;
  std::vector<GMARK_CSS_Sheet *> compiled;
  GMARK_CSS_Conditions * cond = nullptr;
  GMARK_CSS_Rule_Index * index = nullptr;
  GMARK_CSS_Compute_Context * cc = nullptr;
  GMARK_CSS_Selector_Match_Context * match = nullptr;
  GMARK_CSS_Function_Set * fn_set = nullptr;
  GMARK_CSS_Tree * fn_tree = nullptr;                    ///< The tree of `functions`: the set points into it, so it outlives the set.
  GMARK_CSS_At_Property_Set * prop_set = nullptr;
  GMARK_CSS_Condition_Call call;
  GMARK_CSS_Container_Interface ci;
  GMARK_CSS_Element_Interface iface;
  GMARK_CSS_Media_Environment env;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  std::string last_detail;
  size_t unit_calls = 0;                                 ///< How many times the callback was asked.

  Doc() {
    gmark_css_condition_call_init(&call);
    env = gmark_css_media_environment_default(nullptr);
  }
  Doc(const Doc &) = delete;
  Doc & operator=(const Doc &) = delete;
  ~Doc() {
    release();
  }

  void free_styles() {
    for (auto & s : styles) {
      gmark_css_computed_free(s.second);
    }
    styles.clear();
  }

  void release() {
    free_styles();
    for (auto & p : pseudo_lists) {
      gmark_css_selector_list_free(p.second);
    }
    pseudo_lists.clear();
    pseudo_names.clear();
    gmark_css_selector_match_context_free(match);
    match = nullptr;
    gmark_css_rule_index_free(index);
    index = nullptr;
    for (GMARK_CSS_Sheet * s : compiled) {
      gmark_css_sheet_free(s);
    }
    compiled.clear();
    gmark_css_conditions_free(cond);
    cond = nullptr;
    gmark_css_compute_context_free(cc);
    cc = nullptr;
    gmark_css_function_set_free(fn_set);
    fn_set = nullptr;
    gmark_css_tree_free(fn_tree);
    fn_tree = nullptr;
    gmark_css_at_property_set_free(prop_set);
    prop_set = nullptr;
    gmark_css_condition_call_free(&call);
  }

  int add(int parent, const std::string & name, const std::string & id = "", const std::vector<std::string> & classes = {}) {
    return t.add(parent, name, id, classes);
  }

  static int idx(GMARK_CSS_Element_Handle h) {
    return synth::Tree::idx(h);
  }
  static GMARK_CSS_Element_Handle H(int i) {
    return synth::Tree::H(i);
  }

  static const GMARK_CSS_Computed_Style * style_cb(void * u, GMARK_CSS_Element_Handle h, GMARK_CSS_Container_Pseudo pseudo) {
    Doc * d = static_cast<Doc *>(u);
    auto it = d->styles.find({idx(h), pseudo == GMARK_CSS_CONTAINER_DETAILS_CONTENT ? "::details-content" : ""});
    return it == d->styles.end() ? nullptr : it->second;
  }

  /// The nearest ancestor `size` container of the Custom callback's own walk, on its flat-tree parents.
  bool custom_size(GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Axis axis, double * px) {
    if (!element) {
      return false;
    }
    for (int e = flat_parent(idx(element)); e; e = flat_parent(e)) {
      auto sc = size_container.find(e);
      auto bx = boxes.find(e);
      if (sc != size_container.end() && sc->second && bx != boxes.end()) {
        *px = (axis == GMARK_CSS_CONTAINER_WIDTH || axis == GMARK_CSS_CONTAINER_INLINE) ? bx->second.width : bx->second.height;
        return true;
      }
    }
    return false;
  }

  static int flat_parent_of(const synth::Tree & tr, int e) {
    if (tr.e[e].slot) {
      return tr.e[e].slot;
    }
    if (tr.e[e].parent == 0 && tr.e[e].host) {
      return tr.e[e].host;
    }
    return tr.e[e].parent;
  }
  int flat_parent(int e) const {
    return flat ? flat_parent_of(t, e) : t.e[e].parent;
  }

  /// Make the document: the conditions, the index over `sheets`, the context, and an empty set of styles. Compute with compute_all() or compute().
  void build() {
    release();
    gmark_css_condition_call_init(&call);
    iface = t.table;
    if (flat) {
      iface.inheritance_parent = [](void * u, GMARK_CSS_Element_Handle h) -> GMARK_CSS_Element_Handle {
        const synth::Tree * tr = static_cast<const synth::Tree *>(u);
        return synth::Tree::H(flat_parent_of(*tr, idx(h)));
      };
    }
    GMARK_CSS_Environment env2 = gmark_css_environment_default();
    env2.user = this;
    if (units != Units::None) {
      env2.container_size = [](void * u, GMARK_CSS_Element_Handle h, GMARK_CSS_Container_Axis axis, double * px, bool * found) -> GMARK_CSS_Status {
        Doc * d = static_cast<Doc *>(u);
        d->unit_calls++;
        switch (d->units) {
        case Units::Helper: return gmark_css_container_environment_size(d->cond, &d->call, h, axis, px, found);
        case Units::HelperNoCall: return gmark_css_container_environment_size(d->cond, nullptr, h, axis, px, found);
        case Units::Custom: *found = d->custom_size(h, axis, px); return GMARK_CSS_OK;
        default: return GMARK_CSS_OK;
        }
      };
    }
    env2.condition_status = [](void * u, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text, GMARK_CSS_Element_Handle h, GMARK_CSS_Tristate * answer, const char ** detail) {
      Doc * d = static_cast<Doc *>(u);
      if (d->units == Units::Custom && (kind == GMARK_CSS_CONDITION_CONTAINER || kind == GMARK_CSS_CONDITION_CONTAINER_PSEUDO)) {
        /* a callback that answers a container condition on its own, from the box of the nearest container above the element: the library cannot see what it read */
        double px = 0;
        *answer = d->custom_size(h, GMARK_CSS_CONTAINER_WIDTH, &px) && px > 150 ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE;
        if (detail) {
          *detail = nullptr;
        }
        return GMARK_CSS_OK;
      }
      return gmark_css_conditions_condition_element(d->cond, kind, text, h, d->units == Units::HelperNoCall ? nullptr : &d->call, answer, detail);
    };
    GMARK_CSS_Compute_Options cmo = gmark_css_compute_options_default();
    cmo.custom_hash_seed = 12345;   // a fixed key for the custom properties' map: the same allocations in every run of a sweep
    cmo.allocator = compute_alloc;
    cmo.elements = &iface;
    status = GMARK_CSS_OK;
    if (!functions.empty()) {
      GMARK_CSS_Function_Options fo = gmark_css_function_options_default();
      fo.active = [](void *, const GMARK_CSS_Rule *) { return true; };
      ASSERT_EQ(gmark_css_function_set_new(R(), &fo, &fn_set), GMARK_CSS_OK);
      ASSERT_EQ(gmark_css_parse_stylesheet(functions.data(), functions.size(), nullptr, &fn_tree, nullptr), GMARK_CSS_OK);
      GMARK_CSS_Function_Result fr;
      ASSERT_EQ(gmark_css_function_collect(fn_set, fn_tree, &fr), GMARK_CSS_OK);
      cmo.function_rules = fn_set;
    }
    if (!properties.empty()) {
      ASSERT_EQ(gmark_css_at_property_set_new(R(), nullptr, &prop_set), GMARK_CSS_OK);
      GMARK_CSS_Tree * tree = nullptr;
      ASSERT_EQ(gmark_css_parse_stylesheet(properties.data(), properties.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
      GMARK_CSS_At_Property_Result pr;
      ASSERT_EQ(gmark_css_at_property_collect(prop_set, tree, &pr), GMARK_CSS_OK);
      gmark_css_tree_free(tree);
      cmo.property_rules = prop_set;
    }
    ASSERT_EQ(gmark_css_compute_context_new(R(), &env2, &cmo, &cc, nullptr), GMARK_CSS_OK);
    std::memset(&ci, 0, sizeof ci);
    ci.size = sizeof ci;
    ci.user = this;
    ci.compute_context = cc;
    ci.computed_style = style_cb;
    ci.content_box = [](void * u, GMARK_CSS_Element_Handle h, GMARK_CSS_Container_Pseudo pseudo, GMARK_CSS_Container_Metrics * out) {
      Doc * d = static_cast<Doc *>(u);
      const std::map<int, GMARK_CSS_Container_Metrics> & of = pseudo == GMARK_CSS_CONTAINER_DETAILS_CONTENT ? d->slot_boxes : d->boxes;
      auto it = of.find(idx(h));
      if (it == of.end()) {
        return false;
      }
      *out = it->second;
      return true;
    };
    ci.scroll_state = [](void * u, GMARK_CSS_Element_Handle h, GMARK_CSS_Container_Pseudo, GMARK_CSS_Container_Scroll_State * out) {
      Doc * d = static_cast<Doc *>(u);
      auto it = d->scroll.find(idx(h));
      if (it == d->scroll.end()) {
        return false;
      }
      *out = it->second;
      return true;
    };
    ci.anchored_fallback = [](void * u, GMARK_CSS_Element_Handle h, GMARK_CSS_Container_Pseudo, const GMARK_CSS_String * value, bool * matches) {
      Doc * d = static_cast<Doc *>(u);
      auto it = d->fallback.find(idx(h));
      *matches = std::string(value->data, value->length) == (it == d->fallback.end() ? "none" : it->second);
      return true;
    };
    GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
    co.allocator = alloc;
    co.media = &env;
    co.container = &ci;
    co.element_interface = &iface;
    ASSERT_EQ(gmark_css_conditions_new(R(), &co, &cond), GMARK_CSS_OK);
    GMARK_CSS_Rule_Index_Options io = gmark_css_rule_index_options_default();
    io.html_document = true;
    io.conditions = cond;
    ASSERT_EQ(gmark_css_rule_index_new(R(), &io, &index), GMARK_CSS_OK);
    for (const SheetSpec & sp : sheets) {
      css_test::Parsed p;
      css_test::parse_into(p, gmark_css_parse_stylesheet, sp.css);
      ASSERT_NE(p.tree, nullptr);
      GMARK_CSS_Sheet * s = nullptr;
      ASSERT_EQ(gmark_css_sheet_compile(p.tree, R(), nullptr, &s, nullptr), GMARK_CSS_OK);
      compiled.push_back(s);
      GMARK_CSS_Sheet_Registration reg;
      std::memset(&reg, 0, sizeof reg);
      reg.origin = GMARK_CSS_ORIGIN_AUTHOR;
      reg.context = sp.context;
      reg.shadow = sp.shadow != 0;
      reg.tree_scope = sp.shadow ? synth::Tree::scope_handle(sp.shadow) : nullptr;
      GMARK_CSS_Rule_Index_Result last;
      status = gmark_css_rule_index_add_sheet(index, s, &reg, &last);
      ASSERT_EQ(status, GMARK_CSS_OK);
    }
    GMARK_CSS_Rule_Index_Result last;
    status = gmark_css_rule_index_freeze(index, &last);
    ASSERT_EQ(status, GMARK_CSS_OK);
    GMARK_CSS_Selector_Match_Options mo = gmark_css_selector_match_options_default();
    mo.html_document = true;
    ASSERT_EQ(gmark_css_selector_match_context_new(&iface, &mo, &match), GMARK_CSS_OK);
    if (track) {
      ASSERT_EQ(gmark_css_condition_call_track_reads(cond, &call, true), GMARK_CSS_OK);
    }
  }

  const GMARK_CSS_Selector_List * pseudo_list(const std::string & text) {
    if (text.empty()) {
      return nullptr;
    }
    auto it = pseudo_lists.find(text);
    if (it != pseudo_lists.end()) {
      return it->second;
    }
    GMARK_CSS_Selector_List * pl = nullptr;
    EXPECT_EQ(gmark_css_selector_parse(text.c_str(), text.size(), nullptr, &pl, nullptr), GMARK_CSS_OK);
    pseudo_lists[text] = pl;
    pseudo_names[pl] = text;
    return pl;
  }

  /// Compute (and keep) the style of one element, or of a pseudo-element of it, against the styles of its ancestors (the element's, for a pseudo-element).
  GMARK_CSS_Status compute(int e, const std::string & pseudo = "") {
    GMARK_CSS_Style_Options so = gmark_css_style_options_default();
    so.sources = 0;
    so.rules = index;
    so.match = match;
    so.container_call = &call;
    so.pseudo = pseudo_list(pseudo);
    GMARK_CSS_Style_Entry entry;
    std::memset(&entry, 0, sizeof entry);
    entry.keys.origin = GMARK_CSS_ORIGIN_AUTHOR;
    entry.keys.sheet = 100000;
    auto it = own.find(e);
    const GMARK_CSS_Style_Entry * entries = nullptr;
    size_t count = 0;
    if (it != own.end() && pseudo.empty()) {
      entry.text.data = it->second.c_str();
      entry.text.length = it->second.size();
      entries = &entry;
      count = 1;
    }
    const GMARK_CSS_Computed_Style * parent = nullptr;
    if (!pseudo.empty()) {
      parent = styles[{e, ""}];
    }
    else {
      const int up = flat_parent(e);
      /* the content of a `details` (everything but its first summary) inherits from the `::details-content` of it */
      auto pit = styles.find({up, up && t.e[up].name == "details" && t.e[e].name != "summary" && styles.count({up, "::details-content"}) ? "::details-content" : ""});
      parent = pit == styles.end() ? nullptr : pit->second;
    }
    GMARK_CSS_Computed_Style * out = nullptr;
    GMARK_CSS_Compute_Result cr;
    std::memset(&cr, 0, sizeof cr);
    const GMARK_CSS_Status st = gmark_css_style_compute(cc, synth::Tree::H(e), parent, entries, count, &so, &out, &cr);
    last_detail = cr.detail ? cr.detail : "";
    if (st == GMARK_CSS_OK) {
      auto old = styles.find({e, pseudo});
      if (old != styles.end()) {
        gmark_css_computed_free(old->second);
        styles.erase(old);
      }
      styles[{e, pseudo}] = out;
    }
    else {
      EXPECT_EQ(out, nullptr) << "a failed computation hands out no style";
    }
    return st;
  }

  /// The pseudo-elements that compute_all() computes for each element.
  std::vector<std::string> pseudos = {"::before"};

  /// The elements by depth in the flat tree (a parent, and a slot, before its children), then by index.
  std::vector<int> top_down() const {
    std::vector<std::pair<int, int>> v;
    for (size_t e = 1; e < t.e.size(); e++) {
      int depth = 0;
      for (int a = flat_parent(static_cast<int>(e)); a; a = flat_parent(a)) {
        depth++;
      }
      v.push_back({depth, static_cast<int>(e)});
    }
    std::sort(v.begin(), v.end());
    std::vector<int> out;
    for (const auto & x : v) {
      out.push_back(x.second);
    }
    return out;
  }

  /// Every element top down and, after each, its pseudo-elements.
  GMARK_CSS_Status compute_all() {
    for (const int e : top_down()) {
      GMARK_CSS_Status st = compute(e);
      for (size_t k = 0; st == GMARK_CSS_OK && k < pseudos.size(); k++) {
        st = compute(e, pseudos[k]);
      }
      if (st != GMARK_CSS_OK) {
        return st;
      }
    }
    return GMARK_CSS_OK;
  }

  /// Forget every style and the call's memo and report, and compute everything again.
  GMARK_CSS_Status recompute_all() {
    free_styles();
    gmark_css_condition_call_reset(&call);
    return compute_all();
  }

  /// The report as a set; an element or container that is not of this tree is its index all the same.
  Lines lines(GMARK_CSS_Status * st = nullptr) {
    Lines out;
    size_t n = 0;
    const GMARK_CSS_Status s = gmark_css_condition_call_read_count(&call, &n);
    if (st) {
      *st = s;
    }
    if (s != GMARK_CSS_OK) {
      return out;
    }
    for (size_t i = 0; i < n; i++) {
      GMARK_CSS_Container_Read r;
      std::memset(&r, 0, sizeof r);
      r.size = sizeof r;
      EXPECT_EQ(gmark_css_condition_call_read(&call, i, &r), GMARK_CSS_OK);
      auto pn = pseudo_names.find(r.pseudo);
      const int slot = r.container_pseudo == GMARK_CSS_CONTAINER_DETAILS_CONTENT ? SLOT : 0;
      out.insert({idx(r.element), r.pseudo ? (pn == pseudo_names.end() ? "?" : pn->second) : "", r.container ? idx(r.container) + slot : -1, r.kinds});
    }
    EXPECT_EQ(out.size(), n) << "a line of the report is two lines";
    return out;
  }

  std::string get(int e, const char * property, const std::string & pseudo = "") const {
    auto it = styles.find({e, pseudo});
    return it == styles.end() ? "-" : cq::value_of(it->second, property);
  }
  std::string get_custom(int e, const char * name, const std::string & pseudo = "") const {
    auto it = styles.find({e, pseudo});
    return it == styles.end() ? "-" : cq::custom_of(it->second, name);
  }
};

/// The kinds a (element, pseudo-element) read of one container, 0 if it did not read it.
inline uint32_t kinds_of(const Lines & l, int element, int container, const std::string & pseudo = "") {
  uint32_t k = 0;
  for (const Line & x : l) {
    if (std::get<0>(x) == element && std::get<1>(x) == pseudo && std::get<2>(x) == container) {
      k |= std::get<3>(x);
    }
  }
  return k;
}

/// Whether the element (or the pseudo-element) has any line at all.
inline bool reads_anything(const Lines & l, int element, const std::string & pseudo = "") {
  for (const Line & x : l) {
    if (std::get<0>(x) == element && std::get<1>(x) == pseudo) {
      return true;
    }
  }
  return false;
}

}  // namespace rd

#endif // GHOTI_IO_GMARK_TESTS_CSS_CONTAINER_READS_TEST_SUPPORT_H
