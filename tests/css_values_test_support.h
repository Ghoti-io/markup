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
 * What the CSS values and grammar tests share: a table of named types for the
 * resolver, a grammar that is compiled and freed, one match with its value set,
 * and a structural dump of a typed value to compare with.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CSS_VALUES_TEST_SUPPORT_H
#define GHOTI_IO_GMARK_TESTS_CSS_VALUES_TEST_SUPPORT_H

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <ghoti.io/markup/css.h>

#include "css_test_support.h"

extern "C" void css_grammar_limits(const GMARK_CSS_Grammar_Options * options, size_t * bytes, size_t * depth, size_t * nodes);

namespace gv {

/// The limits a grammar's options come to (the internal function, linked statically into the tests).
inline void css_grammar_limits_for_test(const GMARK_CSS_Grammar_Options * o, size_t * bytes, size_t * depth, size_t * nodes) {
  css_grammar_limits(o, bytes, depth, nodes);
}

/// An allocator that counts the bytes it has out and the most it has had.
struct CountingAllocator {
  GMARK_Allocator alloc;
  std::map<void *, size_t> live;
  size_t current = 0, peak = 0;
  CountingAllocator() {
    alloc.ctx = this;
    alloc.malloc_fn = [](void * c, size_t n) { return static_cast<CountingAllocator *>(c)->take(nullptr, n); };
    alloc.calloc_fn = [](void * c, size_t k, size_t n) {
      void * p = static_cast<CountingAllocator *>(c)->take(nullptr, k * n);
      if (p) {
        std::memset(p, 0, k * n);
      }
      return p;
    };
    alloc.realloc_fn = [](void * c, void * p, size_t n) { return static_cast<CountingAllocator *>(c)->take(p, n); };
    alloc.free_fn = [](void * c, void * p) { static_cast<CountingAllocator *>(c)->give(p); };
  }
  void reset() {
    peak = current;
  }
  void * take(void * old, size_t n) {
    void * p = std::realloc(old, n ? n : 1);
    if (!p) {
      return nullptr;
    }
    if (old) {
      current -= live[old];
      live.erase(old);
    }
    live[p] = n;
    current += n;
    if (current > peak) {
      peak = current;
    }
    return p;
  }
  void give(void * p) {
    if (!p) {
      return;
    }
    current -= live[p];
    live.erase(p);
    std::free(p);
  }
};

/// The grammars a resolver hands out: type name to definition text; property name to definition text.
struct Defs {
  std::map<std::string, std::string> types, props;
  std::vector<GMARK_CSS_Definition *> made;
  std::vector<std::string> asked;  // every reference the resolver was asked for, in order
  GMARK_CSS_Grammar_Options options = gmark_css_grammar_options_default();

  Defs() = default;
  Defs(const Defs &) = delete;
  Defs & operator=(const Defs &) = delete;
  ~Defs() {
    for (auto * d : made) {
      gmark_css_definition_free(d);
    }
  }

  static const GMARK_CSS_Definition * resolve(void * user, GMARK_CSS_Ref_Kind kind, const char * name, size_t length) {
    Defs * self = static_cast<Defs *>(user);
    const std::string key(name, length);
    self->asked.push_back((kind == GMARK_CSS_REF_PROPERTY ? "'" : "") + key);
    const auto & table = kind == GMARK_CSS_REF_PROPERTY ? self->props : self->types;
    const auto it = table.find(key);
    if (it == table.end()) {
      return nullptr;
    }
    GMARK_CSS_Definition * d = nullptr;
    if (gmark_css_definition_parse(it->second.data(), it->second.size(), &self->options, &d, nullptr) != GMARK_CSS_OK) {
      return nullptr;
    }
    self->made.push_back(d);
    return d;
  }
};

/// A compiled grammar, freed with it.
struct Grammar {
  GMARK_CSS_Compiled * c = nullptr;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  GMARK_CSS_Grammar_Result result{};

  Grammar() = default;
  Grammar(const Grammar &) = delete;
  Grammar & operator=(const Grammar &) = delete;
  ~Grammar() {
    gmark_css_compiled_free(c);
  }
  bool ok() const {
    return status == GMARK_CSS_OK;
  }
};

inline void compile_into(Grammar & g, const std::string & text, Defs * defs = nullptr, const GMARK_CSS_Grammar_Options * o = nullptr) {
  g.status = gmark_css_compile(text.data(), text.size(), defs ? Defs::resolve : nullptr, defs, o ? o : (defs ? &defs->options : nullptr),
      &g.c, &g.result);
}

/// A structural dump of a value.
inline std::string num(double v) {
  char b[64];
  std::snprintf(b, sizeof b, "%.10g", v);
  return b;
}

inline std::string dump(const GMARK_CSS_Value * v) {
  if (!v) {
    return "<none>";
  }
  auto kids = [&]() {
    std::string s;
    for (size_t i = 0; i < v->child_count; i++) {
      if (i) {
        s += " ";
      }
      s += dump(&v->children[i]);
    }
    return s;
  };
  const std::string text = css_test::str(v->text);
  switch (v->kind) {
  case GMARK_CSS_VAL_KEYWORD: return "kw:" + text;
  case GMARK_CSS_VAL_CUSTOM_IDENT: return "ci:" + text;
  case GMARK_CSS_VAL_DASHED_IDENT: return "di:" + text;
  case GMARK_CSS_VAL_STRING: return "str:" + text;
  case GMARK_CSS_VAL_URL: return "url:" + text + (v->child_count ? "(" + kids() + ")" : "");
  case GMARK_CSS_VAL_NUMBER: return "num:" + num(v->number);
  case GMARK_CSS_VAL_INTEGER: return "int:" + num(v->number);
  case GMARK_CSS_VAL_PERCENTAGE: return "pct:" + num(v->number);
  case GMARK_CSS_VAL_DIMENSION: {
    const char * u = gmark_css_unit_name(v->unit);
    return "dim:" + num(v->number) + (u ? u : text.c_str());
  }
  case GMARK_CSS_VAL_RATIO:
    if (v->child_count) {
      return "ratio(" + kids() + ")";
    }
    return "ratio:" + num(v->number) + "/" + num(v->number2);
  case GMARK_CSS_VAL_ZERO: return "zero";
  case GMARK_CSS_VAL_LIST: {
    const char * sep = v->separator == GMARK_CSS_SEP_COMMA ? "comma" : v->separator == GMARK_CSS_SEP_SLASH ? "slash" : "space";
    return std::string("list/") + sep + "(" + kids() + ")";
  }
  case GMARK_CSS_VAL_FUNCTION:
    if (v->math) {
      return "math:" + text; // a math function: its text is the specified-value serialization of the calculation
    }
    return "fn:" + text + "(" + kids() + ")";
  case GMARK_CSS_VAL_COLOR: return "color:" + text;
  case GMARK_CSS_VAL_UNICODE_RANGE: {
    char b[40];
    std::snprintf(b, sizeof b, "ur:%X-%X", (unsigned)v->range_start, (unsigned)v->range_end);
    return b;
  }
  case GMARK_CSS_VAL_PENDING: return "pending:" + text;
  case GMARK_CSS_VAL_UNPARSED: return "unparsed:" + text;
  case GMARK_CSS_VAL_TOKEN: return "tok:" + text;
  case GMARK_CSS_VAL_BLOCK: return "block:" + text + "(" + kids() + ")";
  default: return "?";
  }
}

inline std::string serialize(const GMARK_CSS_Value * v, const GMARK_CSS_Serialize_Options * o = nullptr) {
  if (!v) {
    return "";
  }
  char * buf = nullptr;
  size_t len = 0;
  const GMARK_CSS_Status st = gmark_css_serialize_value_buffer(v, o, &buf, &len);
  if (st != GMARK_CSS_OK) {
    return std::string("status:") + gmark_css_status_string(st);
  }
  std::string s(buf, len);
  gmark_css_serialize_buffer_free(o, buf);
  return s;
}

/// One match, owned.
struct Matched {
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  bool matched = false;
  GMARK_CSS_Value_Set * set = nullptr;
  GMARK_CSS_Match_Result result{};
  css_test::Parsed parsed; // the component values

  Matched() = default;
  Matched(const Matched &) = delete;
  Matched & operator=(const Matched &) = delete;
  ~Matched() {
    gmark_css_value_set_free(set);
  }
  const GMARK_CSS_Value * root() const {
    return gmark_css_value_set_root(set);
  }
  std::string dump() const {
    return matched ? gv::dump(root()) : std::string(status == GMARK_CSS_OK ? "no match" : std::string("status:") + gmark_css_status_string(status));
  }
  std::string text() const {
    return matched ? gv::serialize(root()) : std::string(status == GMARK_CSS_OK ? "no match" : std::string("status:") + gmark_css_status_string(status));
  }
};

/// Match component values already parsed.
inline void match_values(Matched & m, const Grammar & g, const GMARK_CSS_Component_Value * v, size_t n, const GMARK_CSS_Match_Options * o = nullptr) {
  m.status = gmark_css_match(g.c, v, n, o, &m.matched, &m.set, &m.result);
}

/// Parse `css` as a list of component values and match it.
inline void match_into(Matched & m, const Grammar & g, const std::string & css, const GMARK_CSS_Match_Options * o = nullptr) {
  css_test::parse_into(m.parsed, gmark_css_parse_component_values, css);
  if (m.parsed.status != GMARK_CSS_OK) {
    m.status = m.parsed.status;
    return;
  }
  match_values(m, g, m.parsed.tree->values, m.parsed.tree->value_count, o);
}

/// Parse `name: value` as a declaration and match its value (the way a unicode-range value is tokenized).
inline void match_declaration(Matched & m, const Grammar & g, const std::string & decl, const GMARK_CSS_Match_Options * o = nullptr) {
  css_test::parse_into(m.parsed, gmark_css_parse_declaration, decl);
  if (m.parsed.status != GMARK_CSS_OK || !m.parsed.tree->declaration_count) {
    m.status = m.parsed.status == GMARK_CSS_OK ? GMARK_CSS_E_INVALID : m.parsed.status;
    return;
  }
  const GMARK_CSS_Declaration & d = m.parsed.tree->declarations[0];
  match_values(m, g, d.value, d.value_count, o);
}

/// Compile `grammar` (with `defs`) and match `css`: the dump of the value, "no match", or "status:...".
inline std::string run(const std::string & grammar, const std::string & css, Defs * defs = nullptr, const GMARK_CSS_Match_Options * o = nullptr) {
  Grammar g;
  compile_into(g, grammar, defs);
  if (!g.ok()) {
    return std::string("compile:") + gmark_css_status_string(g.status) + " " + g.result.name;
  }
  Matched m;
  match_into(m, g, css, o);
  return m.dump();
}

/// The same, as the serialized value.
inline std::string run_text(const std::string & grammar, const std::string & css, Defs * defs = nullptr, const GMARK_CSS_Match_Options * o = nullptr) {
  Grammar g;
  compile_into(g, grammar, defs);
  if (!g.ok()) {
    return std::string("compile:") + gmark_css_status_string(g.status) + " " + g.result.name;
  }
  Matched m;
  match_into(m, g, css, o);
  return m.text();
}

} // namespace gv

#endif // GHOTI_IO_GMARK_TESTS_CSS_VALUES_TEST_SUPPORT_H
