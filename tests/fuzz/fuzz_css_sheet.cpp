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
 * libFuzzer harness for style sheets and the rule index (src/css/css_sheet.c, css_rule_index.c): a small tree and one or two style sheets of arbitrary text, compiled, indexed and
 * collected for every element.
 *
 * The input is three option bytes, four bytes for each element of the tree, then the text of the sheets (a 0x01 byte ends the first sheet; the second is the shadow tree's):
 *
 *   o0  bit 0 the tree is read as an HTML document; bit 1 quirks; bits 2-3 the filter for conditional rules (1: nothing applies, 0 2 3: all do); bit 4 the second sheet is the
 *       sheet of a shadow tree the first element hosts (else it is a second sheet of the document); bit 5 the first sheet is an author sheet and the second a user sheet;
 *   o1  the number of elements, 1 to 16 (the byte modulo 16, plus one);
 *   o2  reserved (zero);
 *   per element: a parent (0 for a root of the tree, else an earlier element), a name (a, b, c, li, p, DIV), a set of classes (x, y, z), an id (none, i1, i2, i3).
 *
 * The properties:
 *
 *   a status is OK, UNSUPPORTED, a limit or OOM - never E_INTERNAL; compiling the same text twice gives the same dump;
 *   **the index is the brute force**: for each element and each rule of the document sheet that is flat (not nested, not in an `@scope`, with no shadow selector), for the element and for each of `::before`, `::after`, `::first-line` and `::marker`, the rule is among the collected entries exactly when its selector list matches the element by gmark_css_selector_match(), with the specificity that match reports;
 *   **the memo and the ancestor filter change nothing**: the same entries with each disabled;
 *   **a rule of the document does not reach into a shadow tree**: an element in the shadow tree has no entry of context 0;
 *   nothing leaks.
 *
 * Seeds: tests/fuzz/corpus/css-sheet, made by tools/css/make-fuzz-sheet-seeds.py.
 * Build with: make fuzz-css-sheet      Run: make fuzz-run-css-sheet
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <ghoti.io/markup/css.h>

#include "../css_synth_tree.h"
#include "../tree_test_support.h"

namespace css_sheetfuzz {

[[noreturn]] void fail(const char * what, const std::string & detail, const std::string & input) {
  std::fprintf(stderr, "fuzz_css_sheet: %s\n", what);
  for (unsigned char c : detail) {
    if ((c >= 0x20 && c < 0x7f) || c == '\n') {
      std::fputc(c, stderr);
    }
    else {
      std::fprintf(stderr, "\\x%02x", c);
    }
  }
  std::fputc('\n', stderr);
  std::fprintf(stderr, "input (%zu bytes): ", input.size());
  for (unsigned char c : input) {
    std::fprintf(stderr, "%02x", c);
  }
  std::fputc('\n', stderr);
  std::abort();
}

const GMARK_CSS_Registry * registry() {
  static GMARK_CSS_Registry * r = [] {
    GMARK_CSS_Registry * made = nullptr;
    if (gmark_css_registry_new(nullptr, &made) != GMARK_CSS_OK || gmark_css_registry_prepare(made) != GMARK_CSS_OK) {
      fail("the registry could not be made", "", "");
    }
    return made;
  }();
  return r;
}

const char * const kNames[] = {"a", "b", "c", "li", "p", "DIV"};
const char * const kIds[] = {"", "i1", "i2", "i3"};

/// The conditions the index is built for: a screen, or a print medium (so that an `@media print` is true or false), made once.
const GMARK_CSS_Conditions * conditions_for(bool print) {
  static const GMARK_CSS_Conditions * made[2] = {nullptr, nullptr};
  if (!made[print]) {
    GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(nullptr);
    env.medium = print ? GMARK_CSS_MEDIUM_PRINT : GMARK_CSS_MEDIUM_SCREEN;
    GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
    co.media = &env;
    GMARK_CSS_Conditions * c = nullptr;
    if (gmark_css_conditions_new(registry(), &co, &c) != GMARK_CSS_OK) {
      std::abort();
    }
    made[print] = c;
  }
  return made[print];
}

bool tolerated(GMARK_CSS_Status st) {
  switch (st) {
  case GMARK_CSS_OK:
  case GMARK_CSS_E_UNSUPPORTED:
  case GMARK_CSS_E_OOM:
  case GMARK_CSS_E_LIMIT_INPUT:
  case GMARK_CSS_E_LIMIT_TOKENS:
  case GMARK_CSS_E_LIMIT_DEPTH:
  case GMARK_CSS_E_LIMIT_RULES:
  case GMARK_CSS_E_LIMIT_DECLARATIONS:
  case GMARK_CSS_E_LIMIT_ERRORS:
  case GMARK_CSS_E_LIMIT_SELECTOR_COMPONENTS:
  case GMARK_CSS_E_LIMIT_SELECTOR_LIST:
  case GMARK_CSS_E_LIMIT_SELECTOR_DEPTH:
  case GMARK_CSS_E_LIMIT_MATCH_MEMO:
  case GMARK_CSS_E_LIMIT_MATCH_WORK:
  case GMARK_CSS_E_LIMIT_RULE_NESTING:
  case GMARK_CSS_E_LIMIT_SHEET_SIZE:
  case GMARK_CSS_E_LIMIT_CANDIDATES:
  case GMARK_CSS_E_LIMIT_LAYERS:
  case GMARK_CSS_E_LIMIT_LAYER_DEPTH:
  case GMARK_CSS_E_LIMIT_WORK:
  case GMARK_CSS_E_LIMIT_CONDITION_DEPTH:
  case GMARK_CSS_E_LIMIT_CONDITIONS:
  case GMARK_CSS_E_LIMIT_REGISTRY:   // a `@property` in an `@private` rule whose name is longer than the registry takes
  case GMARK_CSS_E_LIMIT_LIST: return true;
  default: return false;
  }
}

std::string dump_of(const GMARK_CSS_Sheet * s) {
  std::string out;
  GMARK_Tree_Sink sink;
  sink.user = &out;
  sink.write = [](void * u, const char * d, size_t n) {
    static_cast<std::string *>(u)->append(d, n);
    return GMARK_TREE_OK;
  };
  if (gmark_css_sheet_dump(s, &sink) != GMARK_CSS_OK) {
    out += "<dump failed>";
  }
  return out;
}

GMARK_CSS_Status compile(const std::string & text, GMARK_CSS_Sheet_Options so, GMARK_CSS_Sheet ** out) {
  GMARK_CSS_Tree * tree = nullptr;
  GMARK_CSS_Result r;
  std::memset(&r, 0, sizeof r);
  GMARK_CSS_Status st = gmark_css_parse_stylesheet(text.data(), text.size(), nullptr, &tree, &r);
  gmark_css_result_free(&r);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = gmark_css_sheet_compile(tree, registry(), &so, out, nullptr);
  gmark_css_tree_free(tree);
  return st;
}

struct Rules {
  std::map<std::pair<uint32_t, uint32_t>, GMARK_CSS_Specificity> seen; ///< (sheet, rule) -> the specificity
  std::set<uint32_t> contexts;
  GMARK_CSS_Status status = GMARK_CSS_OK;
};

Rules collect_for(synth::Tree & t, GMARK_CSS_Rule_Index * ix, GMARK_CSS_Selector_Match_Options mo, int el, const GMARK_Allocator * alloc,
    const GMARK_CSS_Selector_List * pseudo = nullptr) {
  Rules out;
  mo.allocator = alloc;
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  if (gmark_css_selector_match_context_new(&t.table, &mo, &ctx) != GMARK_CSS_OK) {
    out.status = GMARK_CSS_E_OOM;
    return out;
  }
  GMARK_CSS_Candidates * set = nullptr;
  if (gmark_css_candidates_new(registry(), nullptr, nullptr, &set) != GMARK_CSS_OK) {
    gmark_css_selector_match_context_free(ctx);
    out.status = GMARK_CSS_E_OOM;
    return out;
  }
  out.status = gmark_css_rules_collect(ix, ctx, synth::Tree::H(el), pseudo, set, nullptr, nullptr);
  if (out.status == GMARK_CSS_OK) {
    for (size_t i = 0; i < gmark_css_candidates_count(set); i++) {
      GMARK_CSS_Cascade_Entry e;
      gmark_css_candidates_entry(set, i, &e);
      out.seen[{e.sheet, e.rule}] = e.specificity;
      out.contexts.insert(e.context);
    }
  }
  gmark_css_candidates_free(set);
  gmark_css_selector_match_context_free(ctx);
  return out;
}

int run(const uint8_t * data, size_t size) {
  if (size < 3) {
    return 0;
  }
  const std::string input(reinterpret_cast<const char *>(data), size);
  const uint8_t o0 = data[0];
  const int count = static_cast<int>(data[1] % 16) + 1;
  if (size < 3 + static_cast<size_t>(count) * 4) {
    return 0;
  }
  const std::string text(input, 3 + static_cast<size_t>(count) * 4);
  if (text.size() > 4096) {
    return 0;
  }
  const size_t cut = text.find('\x01');
  const std::string text_a = text.substr(0, cut);
  const std::string text_b = cut == std::string::npos ? std::string() : text.substr(cut + 1);
  synth::Tree t;
  for (int i = 0; i < count; i++) {
    const uint8_t * b = data + 3 + i * 4;
    const int parent = i == 0 ? 0 : (b[0] % (i + 1));
    std::vector<std::string> classes;
    for (int k = 0; k < 3; k++) {
      if (b[2] >> k & 1u) {
        classes.push_back(std::string(1, static_cast<char>('x' + k)));
      }
    }
    t.add(parent, kNames[b[1] % 6], kIds[b[3] % 4], classes);
  }
  const bool shadow = (o0 >> 4) & 1u;
  int sc = 0;
  std::vector<int> in_shadow;
  if (shadow) {
    sc = t.attach_shadow(1);
    const int top = t.add_in_shadow(sc, "p", "", {"x"});
    in_shadow.push_back(top);
    in_shadow.push_back(t.add(top, "a", "i1", {"y"}));
  }
  FaultAllocator fa;
  GMARK_CSS_Sheet_Options so = gmark_css_sheet_options_default();
  so.allocator = &fa.alloc;
  so.max_compiled_bytes = 1u << 22;
  GMARK_CSS_Sheet *a = nullptr, *b = nullptr, *again = nullptr;
  const GMARK_CSS_Status sa = compile(text_a, so, &a);
  const GMARK_CSS_Status sb = compile(text_b, so, &b);
  for (GMARK_CSS_Status st : {sa, sb}) {
    if (!tolerated(st)) {
      fail("a status that is not tolerated while compiling", gmark_css_status_string(st), input);
    }
  }
  if (a) {
    const GMARK_CSS_Status s2 = compile(text_a, so, &again);
    if (s2 != GMARK_CSS_OK) {
      fail("the same text compiled once and not twice", gmark_css_status_string(s2), input);
    }
    if (dump_of(a) != dump_of(again)) {
      fail("two compiles of one text differ", dump_of(a) + "\n---\n" + dump_of(again), input);
    }
    gmark_css_sheet_free(again);
  }
  if (a || b) {
    GMARK_CSS_Rule_Index_Options io = gmark_css_rule_index_options_default();
    io.allocator = &fa.alloc;
    io.html_document = o0 & 1u;
    io.quirks = (o0 >> 1) & 1u;
    io.conditions = conditions_for((((o0 >> 2) & 3) == 1));
    GMARK_CSS_Rule_Index * ix = nullptr;
    if (gmark_css_rule_index_new(registry(), &io, &ix) != GMARK_CSS_OK) {
      fail("the index could not be made", "", input);
    }
    bool ok = true;
    if (a) {
      GMARK_CSS_Sheet_Registration reg;
      std::memset(&reg, 0, sizeof reg);
      reg.origin = GMARK_CSS_ORIGIN_AUTHOR;
      ok = gmark_css_rule_index_add_sheet(ix, a, &reg, nullptr) == GMARK_CSS_OK;
    }
    if (ok && b) {
      GMARK_CSS_Sheet_Registration reg;
      std::memset(&reg, 0, sizeof reg);
      reg.origin = (o0 >> 5) & 1u ? GMARK_CSS_ORIGIN_USER : GMARK_CSS_ORIGIN_AUTHOR;
      if (shadow) {
        reg.shadow = true;
        reg.tree_scope = synth::Tree::scope_handle(sc);
        reg.context = 1;
      }
      const GMARK_CSS_Status st = gmark_css_rule_index_add_sheet(ix, b, &reg, nullptr);
      if (!tolerated(st) && st != GMARK_CSS_E_INVALID) {
        fail("a status that is not tolerated while adding", gmark_css_status_string(st), input);
      }
      ok = st == GMARK_CSS_OK;
    }
    if (ok && gmark_css_rule_index_freeze(ix, nullptr) == GMARK_CSS_OK && a) {
      GMARK_CSS_Selector_Match_Options mo = gmark_css_selector_match_options_default();
      mo.html_document = o0 & 1u;
      mo.quirks = (o0 >> 1) & 1u;
      GMARK_CSS_Selector_Match_Context * ref = nullptr;
      GMARK_CSS_Selector_Match_Options ro = mo;
      ro.allocator = &fa.alloc;
      if (gmark_css_selector_match_context_new(&t.table, &ro, &ref) != GMARK_CSS_OK) {
        fail("a match context could not be made", "", input);
      }
      // the flat rules of the document sheet: not nested, not scoped, no pseudo-element, no shadow selector (every record of the rule)
      std::map<uint32_t, bool> flat;
      std::map<uint32_t, const GMARK_CSS_Selector_List *> list_of;
      for (size_t i = 0; i < gmark_css_sheet_record_count(a); i++) {
        GMARK_CSS_Sheet_Record r;
        gmark_css_sheet_record(a, i, &r);
        const bool f = r.condition == 0 && !r.nested && r.scope_depth == 0 && !(r.dependencies & (GMARK_CSS_DEP_HOST | GMARK_CSS_DEP_NESTING | GMARK_CSS_DEP_SCOPE));
        flat[r.rule] = flat.count(r.rule) ? (flat[r.rule] && f) : f;
        list_of[r.rule] = r.selector;
      }
      for (int el = 1; el < static_cast<int>(t.e.size()); el++) {
        const bool in_sh = std::find(in_shadow.begin(), in_shadow.end(), el) != in_shadow.end() || t.e[el].scope != 0;
        Rules got = collect_for(t, ix, mo, el, &fa.alloc);
        if (!tolerated(got.status)) {
          fail("a status that is not tolerated while collecting", gmark_css_status_string(got.status), input);
        }
        if (got.status != GMARK_CSS_OK) {
          continue;
        }
        if (in_sh && got.contexts.count(0)) {
          fail("a rule of the document reached into a shadow tree", "element " + std::to_string(el), input);
        }
        GMARK_CSS_Selector_Match_Options v = mo;
        v.disable_memo = true;
        v.disable_bloom = true;
        const Rules plain = collect_for(t, ix, v, el, &fa.alloc);
        if (plain.status == GMARK_CSS_OK && plain.seen.size() != got.seen.size()) {
          fail("the memo or the filter changed the entries", "element " + std::to_string(el), input);
        }
        if (in_sh) {
          continue;
        }
        for (const char * pe : {static_cast<const char *>(nullptr), "::before", "::after", "::first-line", "::marker"}) {
          GMARK_CSS_Selector_List * pl = nullptr;
          if (pe && (gmark_css_selector_parse(pe, std::strlen(pe), nullptr, &pl, nullptr) != GMARK_CSS_OK || !pl)) {
            fail("a pseudo-element did not parse", pe, input);
          }
          Rules pgot;
          const Rules & use = pe ? (pgot = collect_for(t, ix, mo, el, &fa.alloc, pl)) : got;
          if (pe && !tolerated(use.status)) {
            fail("a status that is not tolerated while collecting a pseudo-element", gmark_css_status_string(use.status), input);
          }
          for (const auto & f : flat) {
            if (!f.second || use.status != GMARK_CSS_OK) {
              continue;
            }
            GMARK_CSS_Selector_Match_Result mr;
            const GMARK_CSS_Status ms = gmark_css_selector_match(list_of[f.first], ref, synth::Tree::H(el), pl, &mr);
            if (ms != GMARK_CSS_OK) {
              continue;
            }
            auto it = use.seen.find({0, f.first});
            // a rule whose every declaration is denied for ::first-line, ::first-letter or ::marker (css_pseudo_apply.c) has no candidate to collect
            const bool denies = pe && (std::strcmp(pe, "::first-line") == 0 || std::strcmp(pe, "::marker") == 0);
            if (mr.matched && denies && it == use.seen.end()) {
              continue;
            }
            if (mr.matched != (it != use.seen.end())) {
              fail(mr.matched ? "a rule that matches is not collected" : "a rule that does not match is collected",
                  "element " + std::to_string(el) + " pseudo " + (pe ? pe : "-") + " rule " + std::to_string(f.first) + "\n" + dump_of(a), input);
            }
            if (mr.matched && gmark_css_specificity_compare(it->second, mr.specificity) != 0) {
              fail("the specificity of a collected rule is not that of the match", "element " + std::to_string(el) + " rule " + std::to_string(f.first), input);
            }
          }
          gmark_css_selector_list_free(pl);
        }
      }
      gmark_css_selector_match_context_free(ref);
    }
    gmark_css_rule_index_free(ix);
  }
  gmark_css_sheet_free(a);
  gmark_css_sheet_free(b);
  if (!fa.live.empty()) {
    fail("an allocation leaked", std::to_string(fa.live.size()) + " blocks", input);
  }
  if (fa.bad_frees) {
    fail("a block the allocator did not make was freed", "", input);
  }
  return 0;
}

}  // namespace css_sheetfuzz

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  return css_sheetfuzz::run(data, size);
}
