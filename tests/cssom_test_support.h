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
 * What the CSSOM tests share: a document that frees itself and records the events its mutations send, a store of `style` attributes behind the attribute
 * binding (with counters, failures and an attribute version), and short names for the calls a test makes a hundred times.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CSSOM_TEST_SUPPORT_H
#define GHOTI_IO_GMARK_TESTS_CSSOM_TEST_SUPPORT_H

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include <ghoti.io/markup/css.h>

#include "../src/css/cssom_internal.h"
#include "../src/css/cssom_rule_internal.h"
#include "css_registry_test_support.h"
#include "tree_test_support.h"

namespace cot {

inline const GMARK_CSS_Registry * R() {
  return reg::shared();
}

/// An allocator that gives every block pages of its own and makes them inaccessible when the block is freed (the address range is never handed out again, so a stale pointer
/// cannot land in a later block). A read of a freed block then faults, with or without a sanitizer: the document's allocator lives inside the document, and a delivery that
/// reads it after the last release has read memory that is no longer there.
struct UnmapAllocator {
  GMARK_Allocator alloc;
  std::map<void *, size_t> sizes;   ///< The block and the bytes the caller asked for.
  std::set<void *> freed;           ///< The blocks that were freed: their pages stay, unreadable.
  UnmapAllocator() {
    alloc.ctx = this;
    alloc.malloc_fn = [](void * ctx, size_t n) -> void * { return static_cast<UnmapAllocator *>(ctx)->take(n); };
    alloc.calloc_fn = [](void * ctx, size_t c, size_t n) -> void * { return static_cast<UnmapAllocator *>(ctx)->take(c * n); };   // fresh pages are zero
    alloc.realloc_fn = [](void * ctx, void * p, size_t n) -> void * {
      auto * self = static_cast<UnmapAllocator *>(ctx);
      void * q = self->take(n);
      if (q && p) {
        const size_t old = self->sizes[p];
        std::memcpy(q, p, old < n ? old : n);
        self->drop(p);
      }
      return q;
    };
    alloc.free_fn = [](void * ctx, void * p) { static_cast<UnmapAllocator *>(ctx)->drop(p); };
  }
  static size_t span(size_t n) {
    const size_t page = 4096;
    return ((n ? n : 1) + page - 1) / page * page;
  }
  void * take(size_t n) {
#ifdef _WIN32
    void * p = VirtualAlloc(nullptr, span(n), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
    void * p = mmap(nullptr, span(n), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
      p = nullptr;
    }
#endif
    if (p) {
      sizes[p] = n;
    }
    return p;
  }
  void drop(void * p) {
    if (!p) {
      return;
    }
    auto it = sizes.find(p);
    ASSERT_TRUE(it != sizes.end());
    const size_t n = it->second;
    sizes.erase(it);
    freed.insert(p);
#ifdef _WIN32
    VirtualFree(p, span(n), MEM_DECOMMIT);
#else
    madvise(p, span(n), MADV_DONTNEED);
    mprotect(p, span(n), PROT_NONE);
#endif
  }
};

/// One event, copied out of the borrowed pointers.
struct Ev {
  GMARK_CSSOM_Event_Kind kind = GMARK_CSSOM_EVENT_DECLARATIONS_CHANGED;
  std::vector<std::string> props;
  std::vector<std::string> customs;
  bool all = false;
  bool attribute_written = false;
  uint64_t generation = 0;
  const void * declaration = nullptr;
  const void * element = nullptr;
  uint64_t sheet_id = 0, rule_id = 0;
  const void * rule = nullptr;
};

/// A document with a tap that records events. `alloc` (a fault allocator, say) is the document's.
/// A registry under whose grammar limit `font` cannot be judged, while the longhands the tests use (and `margin`) can: the one way, through the public interface, to a declaration the
/// library keeps as written.
inline const GMARK_CSS_Registry * font_unjudged_registry() {
  static const GMARK_CSS_Registry * const registry = [] {
    GMARK_CSS_Grammar_Options limits;
    std::memset(&limits, 0, sizeof limits);
    limits.max_definition_nodes = 64;
    GMARK_CSS_Registry_Options options;
    std::memset(&options, 0, sizeof options);
    options.grammar = &limits;
    GMARK_CSS_Registry * r = nullptr;
    EXPECT_EQ(gmark_css_registry_new(&options, &r), GMARK_CSS_OK);
    return r;
  }();
  return registry;
}

inline void use_font_unjudged_registry(GMARK_CSSOM_Config & c) {
  c.registry = font_unjudged_registry();
}

struct Doc {
  GMARK_CSSOM_Document * d = nullptr;
  std::vector<Ev> events;
  /// Runs inside the tap, after the event was recorded; its status is the observer's.
  std::function<GMARK_CSS_Status()> inside;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  const GMARK_CSS_Registry * registry = nullptr;   ///< The registry of the document when the test gave it one of its own (the names of the properties of an event are looked up in it).

  explicit Doc(const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr, const GMARK_Allocator * alloc = nullptr) {
    GMARK_CSSOM_Config c = gmark_cssom_config_default();
    c.registry = R();
    c.allocator = alloc;
    if (tweak) {
      tweak(c);
    }
    registry = c.registry;
    status = gmark_cssom_document_new(&c, &d);
    if (status == GMARK_CSS_OK) {
      css_cssom_set_tap(css_document_core(d), &Doc::tap, this);
    }
  }
  Doc(const Doc &) = delete;
  Doc & operator=(const Doc &) = delete;
  ~Doc() {
    gmark_cssom_document_release(d);
  }
  css_core * core() const {
    return css_document_core(d);
  }
  void release() {
    gmark_cssom_document_release(d);
    d = nullptr;
  }

 private:
  static GMARK_CSS_Status tap(void * user, const css_cssom_event * e) {
    Doc * self = static_cast<Doc *>(user);
    Ev ev;
    ev.kind = e->kind;
    for (size_t i = 0; i < e->property_count; i++) {
      GMARK_CSS_Property_Info info;
      gmark_css_registry_property_info(self->registry ? self->registry : R(), e->properties[i], &info);
      ev.props.emplace_back(info.name, info.name_length);
    }
    for (size_t i = 0; i < e->custom_count; i++) {
      ev.customs.emplace_back(e->custom_names[i].data, e->custom_names[i].length);
    }
    ev.all = e->all_changed;
    ev.attribute_written = e->attribute_written;
    ev.generation = e->generation;
    ev.declaration = e->declaration;
    ev.element = e->element;
    ev.sheet_id = e->sheet_id;
    ev.rule_id = e->rule_id;
    ev.rule = e->rule;
    self->events.push_back(ev);
    return self->inside ? self->inside() : GMARK_CSS_OK;
  }
};

/// The `style` attributes of a set of elements (any pointers), behind the attribute binding, with counters and failures.
struct Attrs {
  std::map<const void *, std::string> value;
  std::set<const void *> present;
  std::map<const void *, uint64_t> version;
  uint64_t tree = 1;   ///< Advances with every change, whoever made it: the caller's tree version.
  size_t gets = 0, sets = 0, removes = 0;
  GMARK_CSS_Status fail_get = GMARK_CSS_OK, fail_set = GMARK_CSS_OK;
  std::string last_written;

  /// A change made behind the declaration's back (`setAttribute('style', text)`).
  void change(const void * e, const std::string & text) {
    value[e] = text;
    present.insert(e);
    version[e]++;
    tree++;
  }
  void drop(const void * e) {
    value.erase(e);
    present.erase(e);
    version[e]++;
    tree++;
  }
  std::string get(const void * e) const {
    auto it = value.find(e);
    return it == value.end() ? "" : it->second;
  }

  GMARK_CSSOM_Attribute_Binding binding(bool with_version = true) {
    GMARK_CSSOM_Attribute_Binding b;
    std::memset(&b, 0, sizeof b);
    b.size = sizeof b;
    b.user = this;
    b.get_attribute = [](void * u, const void * e, const char ** v, size_t * n, bool * p) -> GMARK_CSS_Status {
      Attrs * self = static_cast<Attrs *>(u);
      self->gets++;
      if (self->fail_get != GMARK_CSS_OK) {
        return self->fail_get;
      }
      auto it = self->value.find(e);
      *p = self->present.count(e) != 0;
      *v = it == self->value.end() ? "" : it->second.c_str();
      *n = it == self->value.end() ? 0 : it->second.size();
      return GMARK_CSS_OK;
    };
    b.set_attribute = [](void * u, const void * e, const char * v, size_t n) -> GMARK_CSS_Status {
      Attrs * self = static_cast<Attrs *>(u);
      self->sets++;
      if (self->fail_set != GMARK_CSS_OK) {
        return self->fail_set;
      }
      self->last_written.assign(v, n);
      self->change(e, std::string(v, n));
      return GMARK_CSS_OK;
    };
    b.remove_attribute = [](void * u, const void * e) -> GMARK_CSS_Status {
      Attrs * self = static_cast<Attrs *>(u);
      self->removes++;
      self->drop(e);
      return GMARK_CSS_OK;
    };
    if (with_version) {
      b.attribute_version = [](void * u, const void * e) -> uint64_t {
        Attrs * self = static_cast<Attrs *>(u);
        return self->version[e];
      };
    }
    return b;
  }
  static uint64_t tree_version(void * u) {
    return static_cast<Attrs *>(u)->tree;
  }
};

/// A declaration that releases itself.
struct Decl {
  GMARK_CSSOM_Decl * d = nullptr;
  Decl() = default;
  explicit Decl(GMARK_CSSOM_Decl * made) : d(made) {}
  explicit Decl(Doc & doc) {
    EXPECT_EQ(gmark_cssom_decl_new(doc.d, &d), GMARK_CSS_OK);
  }
  Decl(const Decl &) = delete;
  Decl & operator=(const Decl &) = delete;
  ~Decl() {
    gmark_cssom_decl_release(d);
  }
  GMARK_CSSOM_Decl * operator->() const {
    return d;
  }
};

inline std::string take(css_core * core, char * buf) {
  std::string s = buf ? buf : "";
  gmark_cssom_buffer_free(&core->alloc, buf);
  return s;
}

inline std::string text_of(GMARK_CSSOM_Decl * d) {
  char * out = nullptr;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_cssom_decl_css_text(d, &out, &n);
  if (st != GMARK_CSS_OK) {
    return std::string("<") + gmark_css_status_string(st) + ">";
  }
  std::string s(out, n);
  gmark_cssom_buffer_free(&reinterpret_cast<css_obj *>(d)->core->alloc, out);
  return s;
}

inline std::string get(GMARK_CSSOM_Decl * d, const std::string & name) {
  char * out = nullptr;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_cssom_decl_get_property_value(d, name.data(), name.size(), &out, &n);
  if (st != GMARK_CSS_OK) {
    return std::string("<") + gmark_css_status_string(st) + ">";
  }
  std::string s(out, n);
  gmark_cssom_buffer_free(&reinterpret_cast<css_obj *>(d)->core->alloc, out);
  return s;
}

inline std::string priority(GMARK_CSSOM_Decl * d, const std::string & name) {
  const char * p = nullptr;
  const GMARK_CSS_Status st = gmark_cssom_decl_get_property_priority(d, name.data(), name.size(), &p);
  return st == GMARK_CSS_OK ? p : std::string("<") + gmark_css_status_string(st) + ">";
}

inline std::string item(GMARK_CSSOM_Decl * d, size_t i) {
  char * out = nullptr;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_cssom_decl_item(d, i, &out, &n);
  if (st != GMARK_CSS_OK) {
    return std::string("<") + gmark_css_status_string(st) + ">";
  }
  std::string s(out, n);
  gmark_cssom_buffer_free(&reinterpret_cast<css_obj *>(d)->core->alloc, out);
  return s;
}

inline size_t length(GMARK_CSSOM_Decl * d) {
  size_t n = 0;
  EXPECT_EQ(gmark_cssom_decl_length(d, &n), GMARK_CSS_OK);
  return n;
}

struct Result {
  GMARK_CSS_Status st = GMARK_CSS_OK;
  GMARK_CSSOM_Outcome o{};
  std::string old;   ///< removeProperty's return value.
};

inline Result set(GMARK_CSSOM_Decl * d, const std::string & name, const std::string & value, const std::string & prio = "") {
  Result r;
  r.st = gmark_cssom_decl_set_property(d, name.data(), name.size(), value.data(), value.size(), prio.data(), prio.size(), &r.o);
  return r;
}

inline Result remove(GMARK_CSSOM_Decl * d, const std::string & name) {
  Result r;
  char * old = nullptr;
  size_t n = 0;
  r.st = gmark_cssom_decl_remove_property(d, name.data(), name.size(), &old, &n, &r.o);
  if (r.st == GMARK_CSS_OK) {
    r.old.assign(old, n);
    gmark_cssom_buffer_free(&reinterpret_cast<css_obj *>(d)->core->alloc, old);
  }
  return r;
}

inline Result set_text(GMARK_CSSOM_Decl * d, const std::string & text) {
  Result r;
  r.st = gmark_cssom_decl_set_css_text(d, text.data(), text.size(), &r.o);
  return r;
}

/// The dump of a declaration.
inline std::string dump(const GMARK_CSSOM_Decl * d) {
  std::string out;
  GMARK_Tree_Sink sink;
  std::memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = [](void * u, const char * s, size_t n) {
    static_cast<std::string *>(u)->append(s, n);
    return GMARK_TREE_OK;
  };
  const GMARK_CSS_Status st = gmark_cssom_decl_dump(d, &sink);
  return st == GMARK_CSS_OK ? out : std::string("<dump: ") + gmark_css_status_string(st) + ">";
}

inline const char * kind_name(GMARK_CSSOM_Outcome_Kind k) {
  switch (k) {
  case GMARK_CSSOM_UNCHANGED: return "UNCHANGED";
  case GMARK_CSSOM_CHANGED: return "CHANGED";
  case GMARK_CSSOM_IGNORED_UNKNOWN_PROPERTY: return "IGNORED_UNKNOWN_PROPERTY";
  case GMARK_CSSOM_IGNORED_INVALID_VALUE: return "IGNORED_INVALID_VALUE";
  case GMARK_CSSOM_IGNORED_BAD_PRIORITY: return "IGNORED_BAD_PRIORITY";
  case GMARK_CSSOM_IGNORED_INVALID_SELECTOR: return "IGNORED_INVALID_SELECTOR";
  case GMARK_CSSOM_IGNORED_NOT_ALLOWED_HERE: return "IGNORED_NOT_ALLOWED_HERE";
  }
  return "?";
}

/* ---- rules and sheets ------------------------------------------------------------------------------------------------------------------------ */

/// A rule that releases itself (it holds one external reference, which it takes over).
struct Rule {
  GMARK_CSSOM_Rule * r = nullptr;
  Rule() = default;
  explicit Rule(GMARK_CSSOM_Rule * made) : r(made) {}
  Rule(const Rule &) = delete;
  Rule & operator=(const Rule &) = delete;
  Rule(Rule && o) noexcept : r(o.r) {
    o.r = nullptr;
  }
  Rule & operator=(Rule && o) noexcept {
    if (this != &o) {
      gmark_cssom_rule_release(r);
      r = o.r;
      o.r = nullptr;
    }
    return *this;
  }
  ~Rule() {
    gmark_cssom_rule_release(r);
  }
  GMARK_CSSOM_Rule * operator->() const {
    return r;
  }
  explicit operator bool() const {
    return r != nullptr;
  }
};

/// A sheet that releases itself.
struct Sheet {
  GMARK_CSSOM_Sheet * s = nullptr;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  Sheet() = default;
  Sheet(Doc & doc, const std::string & text, const GMARK_CSSOM_Sheet_Options * options = nullptr) {
    status = gmark_cssom_sheet_new_parsed(doc.d, text.data(), text.size(), options, &s);
  }
  Sheet(const Sheet &) = delete;
  Sheet & operator=(const Sheet &) = delete;
  ~Sheet() {
    gmark_cssom_sheet_release(s);
  }
  const GMARK_CSSOM_Rule_List * rules() const {
    const GMARK_CSSOM_Rule_List * l = nullptr;
    EXPECT_EQ(gmark_cssom_sheet_rules(s, &l), GMARK_CSS_OK);
    return l;
  }
};

/// The rule at an index of a list, retained.
inline Rule at(const GMARK_CSSOM_Rule_List * list, size_t i) {
  return Rule(gmark_cssom_rule_list_at(list, i));
}

/// The kinds of the rules of a list, with the rules inside a rule between brackets: `style,media[style,nested-declarations],keyframes[keyframe]`.
inline std::string shape(const GMARK_CSSOM_Rule_List * list) {
  std::string out;
  for (GMARK_CSSOM_Rule * r = gmark_cssom_rule_list_first(list); r;) {
    if (!out.empty()) {
      out += ",";
    }
    out += gmark_cssom_rule_kind_name(gmark_cssom_rule_kind(r));
    const GMARK_CSSOM_Rule_List * inner = gmark_cssom_rule_css_rules(r);
    if (inner && gmark_cssom_rule_list_length(inner)) {
      out += "[" + shape(inner) + "]";
    }
    GMARK_CSSOM_Rule * next = gmark_cssom_rule_list_next(list, r);
    gmark_cssom_rule_release(r);
    r = next;
  }
  return out;
}

inline std::string shape(const Sheet & sheet) {
  return shape(sheet.rules());
}

/// The dump of a sheet or a rule.
inline std::string dump(const GMARK_CSSOM_Sheet * s) {
  std::string out;
  GMARK_Tree_Sink sink;
  std::memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = [](void * u, const char * p, size_t n) {
    static_cast<std::string *>(u)->append(p, n);
    return GMARK_TREE_OK;
  };
  const GMARK_CSS_Status st = gmark_cssom_sheet_dump(s, &sink);
  return st == GMARK_CSS_OK ? out : std::string("<dump: ") + gmark_css_status_string(st) + ">";
}

inline std::string dump(const GMARK_CSSOM_Rule * r) {
  std::string out;
  GMARK_Tree_Sink sink;
  std::memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = [](void * u, const char * p, size_t n) {
    static_cast<std::string *>(u)->append(p, n);
    return GMARK_TREE_OK;
  };
  const GMARK_CSS_Status st = gmark_cssom_rule_dump(r, &sink);
  return st == GMARK_CSS_OK ? out : std::string("<dump: ") + gmark_css_status_string(st) + ">";
}

/// The `style` of a rule (retained), or an empty Decl.
inline Decl style_of(GMARK_CSSOM_Rule * r, GMARK_CSS_Status * status = nullptr) {
  GMARK_CSSOM_Decl * d = nullptr;
  const GMARK_CSS_Status st = gmark_cssom_rule_style(r, &d);
  if (status) {
    *status = st;
  }
  return Decl(st == GMARK_CSS_OK ? d : nullptr);
}


/* ---- insertRule, deleteRule, cssText ------------------------------------------------------------------------------------------------------ */

/// The DOMException name of a status, or the library's own name for one that is not an exception.
inline std::string name(GMARK_CSS_Status st) {
  if (st == GMARK_CSS_OK) {
    return "ok";
  }
  const char * n = gmark_cssom_exception_name(st);
  return n ? n : gmark_css_status_string(st);
}

/// What an `insertRule` did.
struct Ins {
  GMARK_CSS_Status st = GMARK_CSS_E_INTERNAL;
  GMARK_CSSOM_Outcome o{};
  Rule rule;
};

inline Ins insert_rule(GMARK_CSSOM_Sheet * s, const std::string & text, size_t index) {
  Ins r;
  GMARK_CSSOM_Rule * made = nullptr;
  r.st = gmark_cssom_sheet_insert_rule(s, text.data(), text.size(), index, &made, &r.o);
  r.rule = Rule(made);
  return r;
}

inline Ins insert_rule(GMARK_CSSOM_Rule * parent, const std::string & text, size_t index) {
  Ins r;
  GMARK_CSSOM_Rule * made = nullptr;
  r.st = gmark_cssom_rule_insert_rule(parent, text.data(), text.size(), index, &made, &r.o);
  r.rule = Rule(made);
  return r;
}

inline GMARK_CSS_Status delete_rule(GMARK_CSSOM_Sheet * s, size_t index, GMARK_CSSOM_Outcome * o = nullptr) {
  GMARK_CSSOM_Outcome local;
  return gmark_cssom_sheet_delete_rule(s, index, o ? o : &local);
}

inline GMARK_CSS_Status delete_rule(GMARK_CSSOM_Rule * r, size_t index, GMARK_CSSOM_Outcome * o = nullptr) {
  GMARK_CSSOM_Outcome local;
  return gmark_cssom_rule_delete_rule(r, index, o ? o : &local);
}

/// `cssText` of a rule, or `<status>` when it cannot be had.
inline std::string css(GMARK_CSSOM_Rule * r) {
  char * out = nullptr;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_cssom_rule_css_text(r, &out, &n);
  if (st != GMARK_CSS_OK) {
    return std::string("<") + gmark_css_status_string(st) + ">";
  }
  std::string s(out, n);
  gmark_cssom_buffer_free(&reinterpret_cast<css_obj *>(r)->core->alloc, out);
  return s;
}

/// The `cssText` of every rule of a list, in order.
inline std::vector<std::string> css_list(const GMARK_CSSOM_Rule_List * list) {
  std::vector<std::string> out;
  for (GMARK_CSSOM_Rule * r = gmark_cssom_rule_list_first(list); r;) {
    out.push_back(css(r));
    GMARK_CSSOM_Rule * next = gmark_cssom_rule_list_next(list, r);
    gmark_cssom_rule_release(r);
    r = next;
  }
  return out;
}

/// The serialization of a sheet (every rule's `cssText` and a line feed).
inline std::string sheet_text(const GMARK_CSSOM_Sheet * s, GMARK_CSS_Status * status = nullptr) {
  std::string out;
  GMARK_Tree_Sink sink;
  std::memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = [](void * u, const char * p, size_t n) {
    static_cast<std::string *>(u)->append(p, n);
    return GMARK_TREE_OK;
  };
  const GMARK_CSS_Status st = gmark_cssom_sheet_serialize(s, &sink);
  if (status) {
    *status = st;
  }
  return st == GMARK_CSS_OK ? out : std::string("<") + gmark_css_status_string(st) + ">";
}

/// The rules of a list as one string, one `cssText` after another, joined with " | " (for a short assertion).
inline std::string joined(const GMARK_CSSOM_Rule_List * list) {
  std::string out;
  for (const std::string & t : css_list(list)) {
    out += out.empty() ? t : " | " + t;
  }
  return out;
}

/// A rule reached by indexes from the top of a sheet: `{0, 2}` is the third rule inside the first. Empty if there is none.
inline Rule path(const Sheet & s, std::initializer_list<size_t> indexes) {
  const GMARK_CSSOM_Rule_List * list = s.rules();
  Rule cur;
  for (size_t i : indexes) {
    cur = at(list, i);
    if (!cur) {
      return cur;
    }
    list = gmark_cssom_rule_css_rules(cur.r);
  }
  return cur;
}

} // namespace cot

#endif // GHOTI_IO_GMARK_TESTS_CSSOM_TEST_SUPPORT_H
