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
 * libFuzzer harness for the mutators of the rule layer (src/css/cssom_insert.c, cssom_setters.c, cssom_media.c, cssom_typed.c, cssom_sheet.c): bytes decoded into sequences of
 * mutations on a document of three sheets (two parsed, one constructed), a model beside each, and the rules the model has removed or replaced still held.
 *
 * The input is a flag byte (bit 0: fail one allocation, which one is chosen by the next two bytes) and a list of operations, six bytes each: the operation, the sheet, an index, a
 * text, an argument and a spare. At most 48 run. The operations: `insertRule`, `deleteRule`, `replaceSync` (on the constructed sheet it works, on the others it is NotAllowedError),
 * the `selectorText` setter, `setProperty` on a rule's style, the `mediaText` setter of the sheet's media list, `appendMedium`, and a descriptor attribute of a counter style.
 *
 * The reference is a list per sheet of (rule object, `cssText`) kept by the harness: what a call must answer is decided from a **separate document** that parses the text of one rule
 * alone (the expected `cssText`, or that it is not one rule), and an expected status from the order of checks (the text before the index, then the index). The properties, after every
 * operation:
 *
 *   each sheet's length, the object at each index (the same pointer: identity is stable) and the `cssText` of each equal the model's;
 *   the status is the model's, never E_INTERNAL; an ignored or failed call leaves the sheet's dump byte-identical, and a call that changes something raises the sheet's version once;
 *   a rule the model has removed or replaced is detached (`parentStyleSheet` null) and still reads the text it had; the rules inside a detached rule likewise;
 *   the snapshot of each sheet is the compile of its serialization (the dump of one equals the dump of the other) and the same object when asked again;
 *   with one allocation failed: the call is OOM or untouched by the failure, and an OOM leaves the dump as it was;
 *   nothing leaks, and nothing is read after it is freed (under a sanitizer).
 *
 * An input that begins with the four bytes `80 4d 58 32` is read as the same format after them, with the pools of mixins (`kInitExt`, `kRulesExt`, `kSheetsExt`) added to the ones that were there: every
 * other input means what it always meant.
 *
 * Seeds: tests/fuzz/corpus/cssom-sheet, made by tools/css/make-fuzz-sheet-cssom-seeds.py.
 * Build with: make fuzz-cssom-sheet      Run: make fuzz-run-cssom-sheet
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include <ghoti.io/markup/css.h>

namespace cssom_sheetfuzz {

[[noreturn]] void fail(const char * what, const std::string & detail, const std::string & input) {
  std::fprintf(stderr, "fuzz_cssom_sheet: %s\n%s\ninput (%zu bytes): ", what, detail.c_str(), input.size());
  for (unsigned char c : input) {
    std::fprintf(stderr, "%02x", c);
  }
  std::fputc('\n', stderr);
  std::abort();
}

/// An allocator that fails the n-th attempt after it is armed and remembers what it holds.
struct Fault {
  GMARK_Allocator alloc;
  std::set<void *> live;
  size_t calls = 0, fail_on = 0;
  bool failed = false;
  Fault() {
    alloc.ctx = this;
    alloc.malloc_fn = [](void * c, size_t n) -> void * {
      Fault * f = static_cast<Fault *>(c);
      if (f->hit()) {
        return nullptr;
      }
      void * p = std::malloc(n ? n : 1);
      if (p) {
        f->live.insert(p);
      }
      return p;
    };
    alloc.calloc_fn = [](void * c, size_t a, size_t b) -> void * {
      Fault * f = static_cast<Fault *>(c);
      if (f->hit()) {
        return nullptr;
      }
      void * p = std::calloc(a ? a : 1, b ? b : 1);
      if (p) {
        f->live.insert(p);
      }
      return p;
    };
    alloc.realloc_fn = [](void * c, void * old, size_t n) -> void * {
      Fault * f = static_cast<Fault *>(c);
      if (f->hit()) {
        return nullptr;
      }
      void * p = std::realloc(old, n ? n : 1);
      if (p) {
        if (old) {
          f->live.erase(old);
        }
        f->live.insert(p);
      }
      return p;
    };
    alloc.free_fn = [](void * c, void * p) {
      Fault * f = static_cast<Fault *>(c);
      if (p) {
        f->live.erase(p);
        std::free(p);
      }
    };
  }
  bool hit() {
    ++calls;
    if (fail_on != 0 && calls == fail_on) {
      failed = true;
      return true;
    }
    return false;
  }
  void arm(size_t n) {
    calls = 0;
    fail_on = n;
    failed = false;
  }
  void disarm() {
    fail_on = 0;
  }
};

const GMARK_CSS_Registry * registry() {
  static GMARK_CSS_Registry * r = [] {
    GMARK_CSS_Registry * made = nullptr;
    gmark_css_registry_new(nullptr, &made);
    return made;
  }();
  return r;
}

const char * const kInit[] = {"a{color:red} b > c{margin:1px 2px} @media print{d{width:1px}} @keyframes k{from{opacity:0}} @counter-style n{system:cyclic;symbols:a b}",
    "x{y{color:red}} @font-face{font-family:A;src:url(a.woff2)} @page{margin:1px} @supports (display:grid){e{}}", "", "z{color:blue;margin:0}"};
const char * const kRules[] = {"a{color:red}", "b > c{margin:1px 2px}", "@media print{d{width:1px}}", "@supports (display:grid){e{}}", "@keyframes k{from{opacity:0}to{opacity:1}}",
    "@font-face{font-family:A;src:url(a.woff2)}", "@counter-style n{system:cyclic;symbols:a b}", "@page{margin:1px}", "x{y{color:red}}", "@layer l{f{}}", "a{", "", "a{}b{}", "}",
    "@media{", "bogus rule", "@import url(a.css);", "g{margin:1px;margin-top:2px}", "h:is(a,b){}", "@media screen{}",
    // CSS Functions and Mixins 1: a mixin with parameters and contents, one with a nested rule that applies another, and the three that are not rules of a sheet
    "@mixin --m(--a <length>: 1px, --b){color:var(--a);@media print{@contents{color:red}}}", "@mixin --n{& b{@apply --m(1px, {a, b}){color:blue}}}", "@mixin --x{@layer l{} @contents;}",
    "@apply --m;", "@contents;", "@mixin m(){}",
    // CSS Functions and Mixins 1, `@private`: a style rule with private properties (one registered), a nested rule that has its own, an @private in a group rule, and one that is not valid
    "a{@private{--x:1px;@property --y <length>:2px}b{--x:var(--y)}margin-top:var(--x)}", "a{@private{--x:1}b{@private{--x:2}c{--x:var(--x)}}}", "a{@media print{@private{--p:1}}--q:var(--p)}",
    "@private{--x:1}"};
const char * const kSheets[] = {"a{} b{c{}}", "@import 'x.css'; d{}", "", "@media print{e{}} @keyframes k{50%{opacity:1}}", "@counter-style c{symbols:a b} @page{size:a3}", "p{q{r{}}}", "@mixin --m(--a){@contents; color:var(--a)} p{@apply --m(1px){color:red} q{@apply --m;}}"};
const char * const kSelectors[] = {"d > e", "a, b", "", "a >", "1a", ":bogus", "x y z", ".k:not(.l)", "a{}b", "&", "> c", "*", "h1,h2,h3"};
const char * const kNames[] = {"color", "margin", "margin-top", "width", "bogus", "--v", "background"};
const char * const kValues[] = {"red", "1px", "", "nonsense", "1px 2px", "blue !important", "var(--x)"};
const char * const kMedia[] = {"print", "screen, (min-width: 1px)", "", "(bogus: 1) and", "tv", "not all", "print and (color)"};

/// The second pool (mode "mixins"). An input that begins with the four bytes kExtMagic is read as the same format from the fifth byte on, with these pools added: a rule or a sheet is chosen from the
/// pool above followed by the one below (the index is taken modulo the size of both), and the sheets begin as kInitExt says. **An input that does not begin with the magic is read exactly as it was
/// before this mode existed, from the pools above, which must not change** (a seed chooses its texts by an index modulo their size: the replay test pins the pools above, and checks that no seed of the
/// corpus but the ones of this mode begins with the magic). New texts go here, never in the pools above.
constexpr unsigned char kExtMagic[4] = {0x80, 'M', 'X', '2'};
bool g_ext = false;   ///< Set by the entry point for the one input being run.

const char * const kInitExt[] = {
    "@mixin --q(--v){--out:var(--v)} @mixin --p(--w <length>: 1px){width:var(--w);@apply --q(var(--w))} a{@apply --p(2px)} b > c{margin:1px 2px} @media print{d{@apply --q(1)}}",
    "@mixin --c(--a, --b: 2){margin-top:var(--b);@contents{color:red}} p{@apply --c(1){color:blue} q{@apply --c;}} @layer l{@mixin --q(--v){--out:2}}", "",
    "z{@apply --q(1)} @mixin --q(--v){--out:var(--v);@private{--x:1}}"};
const char * const kRulesExt[] = {"@mixin --p(--w <length>){width:var(--w);@apply --q(var(--w));}", "@mixin --q(--v){--out:var(--v)}", "@mixin --c{@contents{color:red}}",
    "@mixin --loop{@apply --loop;--s:1}", "p{@apply --p(1px);}", "p{@apply --c{color:blue}}", "p{@media print{@apply --q(2)}}", "p{@apply --q(1, 2, 3)}", "p{@apply --missing}",
    "@scope (a){@apply --q(1)}", "@media print{@mixin --m{color:red}}", "@layer l{@mixin --q(--v){--out:2}}", "@mixin --d(--a: var(--b), --b: 2){--z:var(--a)}", "@mixin --e(--a, ){}",
    "@apply --q({a, b});", "a{@apply --q(1);@apply --q(2);b{@apply --c{@apply --q(3)}}}", "@mixin --r(--a <color>: red){color:var(--a);@private{--a:blue}margin-top:var(--a)}",
    "a{@apply --r;}", "a{@apply --r(green){@apply --q(1)}}", "@mixin --s(--a){@apply --t(var(--a));} @mixin --t(--b){--out:var(--b)}",
    "@mixin --u(--a: {1px 2px}){margin:var(--a)}", "p{@apply --u({3px 4px});}", "@function --f(--a){result:var(--a)} p{@apply --q(--f(1))}"};
const char * const kSheetsExt[] = {"@mixin --q(--v){--out:var(--v)} @mixin --p(--w){width:var(--w);@apply --q(var(--w))} a{@apply --p(1px)}",
    "@mixin --a{@apply --b;--a:1} @mixin --b{@apply --a;--b:1} p{@apply --a}", "@mixin --m0{@apply --m1} @mixin --m1{@apply --m2} @mixin --m2{@apply --m3} @mixin --m3{--leaf:1} p{@apply --m0}",
    "@mixin --c(--a){@contents{color:var(--a)}} p{@apply --c(red){margin-top:1px}} q{@apply --c(blue)}", "@mixin --x{color:red;& > b{@apply --y}} @mixin --y{width:1px} a{@apply --x}",
    "@layer a, b; @layer b{@mixin --m{--l:b}} @layer a{@mixin --m{--l:a}} p{@apply --m}", "@mixin --m{--l:1} @mixin --m{--l:2} p{@apply --m}", "a{@apply --q} @mixin --q{--late:1}",
    "@mixin --z(--a <length>: 1px, --b <length>: var(--a)){--sum:calc(var(--a) + var(--b))} p{@apply --z; q{@apply --z(2px)}}"};

template <size_t A, size_t B>
const char * pick(const char * const (&base)[A], const char * const (&more)[B], unsigned t) {
  if (!g_ext) {
    return base[t % A];
  }
  const size_t i = t % (A + B);
  return i < A ? base[i] : more[i - A];
}

/// The declarations of a rule's text, each as written, in the order written (the text between the braces split at its semicolons).
std::vector<std::string> declarations_of(const std::string & rule) {
  std::vector<std::string> out;
  const size_t open = rule.find(" {");
  if (open == std::string::npos) {
    return out;
  }
  std::string body = rule.substr(open + 2);
  while (!body.empty() && (body.back() == ' ' || body.back() == '}')) {
    body.pop_back();
  }
  size_t from = 0;
  while (from < body.size()) {
    const size_t semi = body.find(';', from);
    const size_t end = semi == std::string::npos ? body.size() : semi;
    size_t b = from;
    while (b < end && body[b] == ' ') {
      b++;
    }
    out.push_back(body.substr(b, end - b));
    from = end + 1;
  }
  return out;
}

/// Whether the library's text for a rule is the model's declarations in another order, in the one case the model cannot know the order.
///
/// The model sets the property on a block it makes from the rule's *text*. A shorthand written from its longhands loses the order the block held them in: `g{margin:1px;margin-top:2px}` is kept
/// (a parsed list moves the later declaration after the earlier ones, as both browsers do) as right, bottom, left, top and written `margin: 2px 1px 1px`, which reads back as top, right, bottom, left.
/// Only a longhand that holds `var()`, or one pending because its shorthand did (written `margin-top: ;`), cannot join a shorthand, so only there are the longhands written one by one and the order shows. The declarations must be the same set, each as written.
bool only_the_order_of_pending_longhands_differs(const std::string & actual, const std::string & expected) {
  /* a longhand that holds var() is written with its text, and one that is pending because its shorthand held var() is written with an empty value: either is a longhand written one by one */
  if (actual == expected || (actual.find("var(") == std::string::npos && actual.find(": ;") == std::string::npos)) {
    return false;
  }
  std::vector<std::string> a = declarations_of(actual);
  std::vector<std::string> e = declarations_of(expected);
  if (actual.substr(0, actual.find(" {")) != expected.substr(0, expected.find(" {")) || a.size() != e.size()) {
    return false;
  }
  std::sort(a.begin(), a.end());
  std::sort(e.begin(), e.end());
  return a == e;
}

struct Held {
  GMARK_CSSOM_Rule * rule = nullptr;
  std::string text;
};

std::string rule_css(GMARK_CSSOM_Rule * r, const GMARK_Allocator * a) {
  char * out = nullptr;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_cssom_rule_css_text(r, &out, &n);
  if (st != GMARK_CSS_OK) {
    return std::string("<") + gmark_css_status_string(st) + ">";
  }
  std::string s(out, n);
  gmark_cssom_buffer_free(a, out);
  return s;
}

std::string dump_sheet(GMARK_CSSOM_Sheet * s) {
  std::string out;
  GMARK_Tree_Sink sink;
  std::memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = [](void * u, const char * p, size_t n) {
    static_cast<std::string *>(u)->append(p, n);
    return GMARK_TREE_OK;
  };
  gmark_cssom_sheet_dump(s, &sink);
  return out;
}

std::string dump_compiled(const GMARK_CSS_Sheet * s) {
  std::string out;
  GMARK_Tree_Sink sink;
  std::memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = [](void * u, const char * p, size_t n) {
    static_cast<std::string *>(u)->append(p, n);
    return GMARK_TREE_OK;
  };
  gmark_css_sheet_dump(s, &sink);
  return out;
}

/// The dump of the compile of a text: what the cascade would have from the sheet if it were read from this serialization.
bool rebuild_dump(const std::string & text, std::string & out) {
  GMARK_CSS_Tree * tree = nullptr;
  if (gmark_css_parse_stylesheet(text.data(), text.size(), nullptr, &tree, nullptr) != GMARK_CSS_OK) {
    return false;
  }
  GMARK_CSS_Sheet * compiled = nullptr;
  const GMARK_CSS_Status st = gmark_css_sheet_compile(tree, registry(), nullptr, &compiled, nullptr);
  gmark_css_tree_free(tree);
  if (st != GMARK_CSS_OK) {
    return false;
  }
  out = dump_compiled(compiled);
  gmark_css_sheet_free(compiled);
  return true;
}

/// The hidden name of a private property (a mixin's parameter among them) carries the number of the sheet that made it, taken from a counter the process shares, so the same text compiled twice has the
/// same names with other numbers (that is what keeps the names of two sheets apart). What a compile must agree on is the names up to that number: each number is replaced by the order in which it first
/// appears in the text.
std::string canon_hidden(const std::string & s) {
  static const char mark[] = "\xF4\x8F\xBF\xBD";   // CSS_PRIV_MARK: U+10FFFD
  std::string out;
  std::vector<std::string> seen;
  size_t i = 0;
  while (i < s.size()) {
    if (s.compare(i, 4, mark) == 0 && i + 4 < s.size() && s[i + 4] == 'p') {
      size_t j = i + 5;
      while (j < s.size() && s[j] >= '0' && s[j] <= '9') {
        j++;
      }
      if (j > i + 5 && j < s.size() && s[j] == '_') {
        const std::string number = s.substr(i + 5, j - i - 5);
        size_t k = 0;
        while (k < seen.size() && seen[k] != number) {
          k++;
        }
        if (k == seen.size()) {
          seen.push_back(number);
        }
        out.append(s, i, 5);
        out += "#" + std::to_string(k);
        i = j;
        continue;
      }
    }
    out += s[i++];
  }
  return out;
}

/// The names of the properties a text writes with an empty value. A longhand left pending on a shorthand that a later declaration has broken up is written `name: ;` (CSSOM
/// serializes it as the empty string, and both pinned browsers write the block so), which is read back as nothing: nothing made from such a text holds the pending value.
std::vector<std::string> orphans_of(const std::string & text) {
  std::vector<std::string> orphans;
  for (size_t at = text.find(": ;"); at != std::string::npos; at = text.find(": ;", at + 1)) {
    const size_t before = text.find_last_of("{; \n", at - 1);
    const std::string name = text.substr(before + 1, at - before - 1);
    if (name.compare(0, 2, "--") != 0) {   // an empty custom property is a value, and is read back
      orphans.push_back(name);
    }
  }
  return orphans;
}

/// A dump without the declarations of those properties.
std::string without_orphaned(const std::string & dump, const std::string & text) {
  const std::vector<std::string> orphans = orphans_of(text);
  std::string out;
  size_t from = 0;
  while (from < dump.size()) {
    size_t to = dump.find('\n', from);
    to = to == std::string::npos ? dump.size() : to + 1;
    const std::string line = dump.substr(from, to - from);
    from = to;
    bool orphan = false;
    for (const std::string & name : orphans) {
      orphan = orphan || (line.compare(0, 5, "rule ") == 0 && line.find(" " + name + ": ") != std::string::npos);
    }
    if (!orphan) {
      out += line;
    }
  }
  return out;
}

std::string serialize_sheet(const GMARK_CSSOM_Sheet * s) {
  std::string out;
  GMARK_Tree_Sink sink;
  std::memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = [](void * u, const char * p, size_t n) {
    static_cast<std::string *>(u)->append(p, n);
    return GMARK_TREE_OK;
  };
  gmark_cssom_sheet_serialize(s, &sink);
  return out;
}

struct Sheet {
  GMARK_CSSOM_Sheet * s = nullptr;
  bool constructed = false;
  std::vector<Held> rules;      ///< The model: the objects and their text, in order.
  uint64_t version = 0;
  std::string media;
};

struct World {
  Fault fa;
  GMARK_CSSOM_Document * doc = nullptr;
  GMARK_CSSOM_Document * ref = nullptr;   ///< The separate document that reads one rule's text alone.
  Sheet sheets[3];
  std::vector<Held> detached;
};

GMARK_CSSOM_Document * make_doc(const GMARK_Allocator * a) {
  GMARK_CSSOM_Config c = gmark_cssom_config_default();
  c.registry = registry();
  c.allocator = a;
  GMARK_CSSOM_Document * d = nullptr;
  gmark_cssom_document_new(&c, &d);
  return d;
}

/// The cssText of every top-level rule of a text read as a constructed sheet in the reference document (the @import rules dropped), or one entry that says the text is not one rule.
std::vector<std::string> ref_rules(World & w, const std::string & text) {
  std::vector<std::string> out;
  GMARK_CSSOM_Sheet * s = nullptr;
  if (gmark_cssom_sheet_new_constructed(w.ref, nullptr, &s) != GMARK_CSS_OK) {
    return out;
  }
  gmark_cssom_sheet_replace_sync(s, text.data(), text.size(), nullptr);
  const GMARK_CSSOM_Rule_List * l = nullptr;
  gmark_cssom_sheet_rules(s, &l);
  for (size_t i = 0; i < gmark_cssom_rule_list_length(l); i++) {
    GMARK_CSSOM_Rule * r = gmark_cssom_rule_list_at(l, i);
    out.push_back(rule_css(r, nullptr));
    gmark_cssom_rule_release(r);
  }
  gmark_cssom_sheet_release(s);
  return out;
}

/// "parse a rule": one rule, alone. The text is one rule if it parses to one and `insertRule` of it into an empty reference sheet agrees.
bool ref_one_rule(World & w, const std::string & text, std::string & css) {
  GMARK_CSSOM_Sheet * s = nullptr;
  if (gmark_cssom_sheet_new_parsed(w.ref, "", 0, nullptr, &s) != GMARK_CSS_OK) {
    return false;
  }
  GMARK_CSSOM_Rule * made = nullptr;
  const GMARK_CSS_Status st = gmark_cssom_sheet_insert_rule(s, text.data(), text.size(), 0, &made, nullptr);
  bool ok = false;
  if (st == GMARK_CSS_OK && made) {
    css = rule_css(made, nullptr);
    ok = true;
  }
  gmark_cssom_rule_release(made);
  gmark_cssom_sheet_release(s);
  return ok;
}

void resync(World & w, Sheet & m) {
  for (Held & h : m.rules) {
    gmark_cssom_rule_release(h.rule);
  }
  m.rules.clear();
  const GMARK_CSSOM_Rule_List * l = nullptr;
  gmark_cssom_sheet_rules(m.s, &l);
  for (size_t i = 0; i < gmark_cssom_rule_list_length(l); i++) {
    Held h;
    h.rule = gmark_cssom_rule_list_at(l, i);
    h.text = rule_css(h.rule, &w.fa.alloc);
    m.rules.push_back(h);
  }
  m.version = gmark_cssom_sheet_version(m.s);
  (void)w;
}

void detach(World & w, Held h) {
  if (w.detached.size() >= 24) {
    gmark_cssom_rule_release(w.detached.front().rule);
    w.detached.erase(w.detached.begin());
  }
  w.detached.push_back(h);
}

void check(World & w, const std::string & input, const char * after) {
  for (int k = 0; k < 3; k++) {
    Sheet & m = w.sheets[k];
    const GMARK_CSSOM_Rule_List * l = nullptr;
    gmark_cssom_sheet_rules(m.s, &l);
    if (gmark_cssom_rule_list_length(l) != m.rules.size()) {
      fail("the length differs from the model's", std::string(after) + " sheet " + std::to_string(k), input);
    }
    for (size_t i = 0; i < m.rules.size(); i++) {
      GMARK_CSSOM_Rule * r = gmark_cssom_rule_list_at(l, i);
      if (r != m.rules[i].rule) {
        fail("the object at an index is not the model's: identity is not stable", std::string(after) + " sheet " + std::to_string(k) + " index " + std::to_string(i), input);
      }
      gmark_cssom_rule_release(r);
      const std::string css = rule_css(m.rules[i].rule, &w.fa.alloc);
      if (css != m.rules[i].text) {
        fail("cssText differs from the model's", std::string(after) + "\n" + css + "\n---\n" + m.rules[i].text, input);
      }
    }
    {
      // the snapshot of the sheet is the compile of its serialization, and is the same object until the sheet changes
      GMARK_CSS_Sheet *snap = nullptr, *again = nullptr;
      if (gmark_cssom_sheet_snapshot(m.s, &snap) != GMARK_CSS_OK || gmark_cssom_sheet_snapshot(m.s, &again) != GMARK_CSS_OK) {
        fail("a snapshot could not be made", std::string(after) + " sheet " + std::to_string(k), input);
      }
      if (snap != again) {
        fail("two snapshots of a sheet that did not change are two objects", std::string(after) + " sheet " + std::to_string(k), input);
      }
      std::string want;
      const std::string text = serialize_sheet(m.s);
      if (!rebuild_dump(text, want)) {
        fail("the serialization of a sheet does not compile", text, input);
      }
      const std::string got = without_orphaned(canon_hidden(dump_compiled(snap)), text);
      want = without_orphaned(canon_hidden(want), text);
      if (got != want) {
        fail("the snapshot of a sheet is not the compile of its serialization", std::string(after) + " sheet " + std::to_string(k) + "\n" + text + "\n--- snapshot\n" + got + "\n--- rebuild\n" + want, input);
      }
      gmark_css_sheet_free(snap);
      gmark_css_sheet_free(again);
    }
    if (gmark_cssom_sheet_version(m.s) != m.version) {
      fail("the sheet's version is not the model's", std::string(after) + " sheet " + std::to_string(k) + ": " + std::to_string(gmark_cssom_sheet_version(m.s)) + " vs " + std::to_string(m.version), input);
    }
  }
  for (const Held & h : w.detached) {
    GMARK_CSSOM_Sheet * ps = gmark_cssom_rule_parent_sheet(h.rule);
    if (ps) {
      fail("a removed rule still has a parent style sheet", after, input);
    }
    if (rule_css(h.rule, &w.fa.alloc) != h.text) {
      fail("a removed rule does not read the text it had", after, input);
    }
  }
}

}  // namespace cssom_sheetfuzz

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  using namespace cssom_sheetfuzz;
  if (size < 3) {
    return 0;
  }
  const std::string input(reinterpret_cast<const char *>(data), size);
  g_ext = size >= sizeof kExtMagic + 3 && std::memcmp(data, kExtMagic, sizeof kExtMagic) == 0;
  size_t pos = g_ext ? sizeof kExtMagic : 0;
  auto next = [&]() -> unsigned { return pos < size ? data[pos++] : 0u; };
  const bool use_fault = (next() & 1) != 0;
  const size_t fault_n = 1 + (next() | (next() << 8)) % 600;
  const size_t fault_op = next() % 48;
  {
    World w;
    w.doc = make_doc(&w.fa.alloc);
    w.ref = make_doc(nullptr);
    if (!w.doc || !w.ref) {
      return 0;
    }
    for (int k = 0; k < 3; k++) {
      Sheet & m = w.sheets[k];
      m.constructed = k == 1;
      if (m.constructed) {
        gmark_cssom_sheet_new_constructed(w.doc, nullptr, &m.s);
        if (m.s) {
          const char * init3 = g_ext ? kInitExt[3] : kInit[3];
          gmark_cssom_sheet_replace_sync(m.s, init3, std::strlen(init3), nullptr);
        }
      }
      else {
        const char * init = g_ext ? (k == 0 ? kInitExt[0] : kInitExt[1]) : (k == 0 ? kInit[0] : kInit[1]);
        gmark_cssom_sheet_new_parsed(w.doc, init, std::strlen(init), nullptr, &m.s);
      }
      if (!m.s) {
        return 0;
      }
      resync(w, m);
    }
    size_t ops = 0;
    while (pos < size && ops < 48) {
      const unsigned op = next() % 8;
      const unsigned which = next() % 3;
      const unsigned idx = next();
      const unsigned t = next();
      const unsigned aux = next();
      next();
      Sheet & m = w.sheets[which];
      const bool armed = use_fault && ops == fault_op;
      std::string before = dump_sheet(m.s);
      GMARK_CSS_Status st = GMARK_CSS_OK;
      GMARK_CSSOM_Outcome o;
      std::memset(&o, 0, sizeof o);
      const char * what = "";
      bool unmodelled = false;
      std::vector<std::string> expect_css;   // replaced rules
      std::string expect_one;
      bool expect_valid = false;
      GMARK_CSS_Status want = GMARK_CSS_OK;
      bool changed_expected = false;
      Held made;
      if (op == 0) {
        what = "insertRule";
        const std::string text = pick(kRules, kRulesExt, t);
        const size_t at = idx % (m.rules.size() + 3);
        expect_valid = ref_one_rule(w, text, expect_one);
        const bool import = text.rfind("@import", 0) == 0;
        if (import) {
          unmodelled = true;
          want = m.constructed ? GMARK_CSS_E_SYNTAX : GMARK_CSS_OK;
        }
        else {
          want = !expect_valid ? GMARK_CSS_E_SYNTAX : at > m.rules.size() ? GMARK_CSS_E_INDEX_SIZE : GMARK_CSS_OK;
        }
        if (armed) {
          w.fa.arm(fault_n);
        }
        GMARK_CSSOM_Rule * r = nullptr;
        st = gmark_cssom_sheet_insert_rule(m.s, text.data(), text.size(), at, &r, &o);
        w.fa.disarm();
        if (st == GMARK_CSS_OK && r) {
          made.rule = r;
          made.text = rule_css(r, &w.fa.alloc);
          if (!unmodelled && made.text != expect_one) {
            fail("the inserted rule's cssText is not the separate parse's", made.text + "\n" + expect_one, input);
          }
          m.rules.insert(m.rules.begin() + static_cast<long>(at), made);
          changed_expected = true;
        }
        if (unmodelled && st == GMARK_CSS_OK) {
          gmark_cssom_rule_release(made.rule);
          m.rules.erase(m.rules.begin() + static_cast<long>(at));
          resync(w, m);
          m.version = gmark_cssom_sheet_version(m.s);
          changed_expected = false;
          want = GMARK_CSS_OK;
        }
      }
      else if (op == 1) {
        what = "deleteRule";
        const size_t at = idx % (m.rules.size() + 2);
        want = at >= m.rules.size() ? GMARK_CSS_E_INDEX_SIZE : GMARK_CSS_OK;
        unmodelled = at < m.rules.size() && m.rules[at].text.rfind("@namespace", 0) == 0;
        if (armed) {
          w.fa.arm(fault_n);
        }
        st = gmark_cssom_sheet_delete_rule(m.s, at, &o);
        w.fa.disarm();
        if (st == GMARK_CSS_OK) {
          detach(w, m.rules[at]);
          m.rules.erase(m.rules.begin() + static_cast<long>(at));
          changed_expected = true;
        }
      }
      else if (op == 2) {
        what = "replaceSync";
        const std::string text = pick(kSheets, kSheetsExt, t);
        want = m.constructed ? GMARK_CSS_OK : GMARK_CSS_E_NOT_ALLOWED;
        if (m.constructed) {
          expect_css = ref_rules(w, text);
        }
        if (armed) {
          w.fa.arm(fault_n);
        }
        st = gmark_cssom_sheet_replace_sync(m.s, text.data(), text.size(), &o);
        w.fa.disarm();
        if (st == GMARK_CSS_OK) {
          for (Held & h : m.rules) {
            detach(w, h);
          }
          m.rules.clear();
          const GMARK_CSSOM_Rule_List * l = nullptr;
          gmark_cssom_sheet_rules(m.s, &l);
          if (gmark_cssom_rule_list_length(l) != expect_css.size()) {
            fail("replaceSync made a different number of rules from the separate parse", std::to_string(gmark_cssom_rule_list_length(l)) + " vs " + std::to_string(expect_css.size()), input);
          }
          for (size_t i = 0; i < expect_css.size(); i++) {
            Held h;
            h.rule = gmark_cssom_rule_list_at(l, i);
            h.text = rule_css(h.rule, &w.fa.alloc);
            if (h.text != expect_css[i]) {
              fail("a rule of replaceSync is not the separate parse's", h.text + "\n" + expect_css[i], input);
            }
            m.rules.push_back(h);
          }
          changed_expected = true;
        }
      }
      else if (op == 3 || op == 4) {
        what = op == 3 ? "selectorText" : "setProperty";
        // a plain style rule with no rules inside it: `sel { decls }`
        size_t at = m.rules.size();
        for (size_t i = 0; i < m.rules.size() && at == m.rules.size(); i++) {
          const size_t j = (idx + i) % m.rules.size();
          GMARK_CSSOM_Rule * r = m.rules[j].rule;
          if (gmark_cssom_rule_kind(r) == GMARK_CSSOM_RULE_STYLE && m.rules[j].text.find('\n') == std::string::npos && orphans_of(m.rules[j].text).empty()) {   // the model rebuilds the block from its text
            at = j;
          }
        }
        if (at == m.rules.size()) {
          ops++;
          continue;
        }
        GMARK_CSSOM_Rule * r = m.rules[at].rule;
        if (op == 4) {
          /* the block of a rule is made the first time it is asked for, which the dump shows: not a change the call is accused of */
          GMARK_CSSOM_Decl * pre = nullptr;
          if (gmark_cssom_rule_style(r, &pre) == GMARK_CSS_OK) {
            gmark_cssom_decl_release(pre);
          }
          before = dump_sheet(m.s);
        }
        const std::string old = m.rules[at].text;
        const size_t brace = old.find(" {");
        const std::string body = old.substr(brace);
        std::string expected_text = old;
        if (op == 3) {
          const std::string sel = kSelectors[t % (sizeof kSelectors / sizeof *kSelectors)];
          std::string css;
          const bool valid = ref_one_rule(w, sel + (body == " { }" ? "{}" : body), css);
          if (valid) {
            expected_text = css;
          }
          if (armed) {
            w.fa.arm(fault_n);
          }
          st = gmark_cssom_rule_set_selector_text(r, sel.data(), sel.size(), &o);
          w.fa.disarm();
          changed_expected = st == GMARK_CSS_OK && valid;
        }
        else {
          const std::string name = kNames[t % (sizeof kNames / sizeof *kNames)];
          const std::string value = kValues[aux % (sizeof kValues / sizeof *kValues)];
          std::string decls = body == " { }" ? "" : body.substr(3, body.size() - 5);
          GMARK_CSSOM_Decl * rd = nullptr;
          gmark_cssom_decl_new(w.ref, &rd);
          gmark_cssom_decl_set_css_text(rd, decls.data(), decls.size(), nullptr);
          GMARK_CSSOM_Outcome ro;
          std::memset(&ro, 0, sizeof ro);
          const bool important = value.find("!important") != std::string::npos;
          const std::string v = important ? value.substr(0, value.find(" !")) : value;
          gmark_cssom_decl_set_property(rd, name.data(), name.size(), v.data(), v.size(), important ? "important" : "", important ? 9 : 0, &ro);
          char * dt = nullptr;
          size_t dn = 0;
          gmark_cssom_decl_css_text(rd, &dt, &dn);
          const std::string new_decls(dt ? dt : "", dn);
          gmark_cssom_buffer_free(nullptr, dt);
          gmark_cssom_decl_release(rd);
          expected_text = old.substr(0, brace) + (new_decls.empty() ? " { }" : " { " + new_decls + " }");
          GMARK_CSSOM_Decl * d = nullptr;
          if (armed) {
            w.fa.arm(fault_n);
          }
          st = gmark_cssom_rule_style(r, &d);
          if (st == GMARK_CSS_OK) {
            const bool vi = important;
            st = gmark_cssom_decl_set_property(d, name.data(), name.size(), v.data(), v.size(), vi ? "important" : "", vi ? 9 : 0, &o);
            gmark_cssom_decl_release(d);
          }
          w.fa.disarm();
          changed_expected = st == GMARK_CSS_OK && o.kind == GMARK_CSSOM_CHANGED;
        }
        if (st == GMARK_CSS_OK) {
          /* A block that holds the longhands of a shorthand that was set to var() writes them with an empty value (`margin-right: ;`), which is not a declaration that reads back: the model, which makes its
             block from the text, drops them (and the library keeps them, as CSSOM keeps a pending-substitution value). The text of such a block is not a model of it, so the library's text is taken
             for the model's, and what the library owes about pending longhands is stated in test_cssom_decl.cpp. */
          const bool pending_before = old.find(": ;") != std::string::npos;
          if (op == 4 && (pending_before || only_the_order_of_pending_longhands_differs(rule_css(r, &w.fa.alloc), expected_text))) {
            expected_text = rule_css(r, &w.fa.alloc);
          }
          m.rules[at].text = expected_text;
        }
      }
      else if (op == 5 || op == 6) {
        what = op == 5 ? "mediaText" : "appendMedium";
        const std::string text = kMedia[t % (sizeof kMedia / sizeof *kMedia)];
        GMARK_CSSOM_Media_List * list = nullptr;
        if (armed) {
          w.fa.arm(fault_n);
        }
        st = gmark_cssom_sheet_media(m.s, &list);
        if (st == GMARK_CSS_OK) {
          st = op == 5 ? gmark_cssom_media_set_text(list, text.data(), text.size(), &o) : gmark_cssom_media_append(list, text.data(), text.size(), &o);
        }
        w.fa.disarm();
        changed_expected = st == GMARK_CSS_OK && o.kind == GMARK_CSSOM_CHANGED;
        if (list) {
          char * mt = nullptr;
          size_t mn = 0;
          if (gmark_cssom_media_text(list, &mt, &mn) == GMARK_CSS_OK) {
            const std::string now(mt, mn);
            gmark_cssom_buffer_free(&w.fa.alloc, mt);
            if (st == GMARK_CSS_OK && op == 5) {
              // the same text set through a second list object (another sheet's, in the reference document) reads back the same
              GMARK_CSSOM_Sheet * rs = nullptr;
              gmark_cssom_sheet_new_parsed(w.ref, "", 0, nullptr, &rs);
              GMARK_CSSOM_Media_List * rl = nullptr;
              gmark_cssom_sheet_media(rs, &rl);
              gmark_cssom_media_set_text(rl, text.data(), text.size(), nullptr);
              char * rt = nullptr;
              size_t rn = 0;
              gmark_cssom_media_text(rl, &rt, &rn);
              const std::string expected(rt, rn);
              gmark_cssom_buffer_free(nullptr, rt);
              gmark_cssom_media_release(rl);
              gmark_cssom_sheet_release(rs);
              if (now != expected) {
                fail("mediaText is not the separate parse's", now + "\n" + expected, input);
              }
            }
          }
          gmark_cssom_media_release(list);
        }
      }
      else {
        what = "counter style attribute";
        size_t at = m.rules.size();
        for (size_t i = 0; i < m.rules.size() && at == m.rules.size(); i++) {
          const size_t j = (idx + i) % m.rules.size();
          if (gmark_cssom_rule_kind(m.rules[j].rule) == GMARK_CSSOM_RULE_COUNTER_STYLE) {
            at = j;
          }
        }
        if (at == m.rules.size()) {
          ops++;
          continue;
        }
        static const char * const values[] = {"x y z", "", "bogus (", "'a' 'b'", "1 2"};
        const std::string v = values[t % 5];
        if (armed) {
          w.fa.arm(fault_n);
        }
        st = gmark_cssom_rule_set_attribute(m.rules[at].rule, "symbols", 7, v.data(), v.size(), &o);
        w.fa.disarm();
        changed_expected = st == GMARK_CSS_OK && o.kind == GMARK_CSSOM_CHANGED;
        if (changed_expected) {
          m.rules[at].text = rule_css(m.rules[at].rule, &w.fa.alloc);   // the model of a counter style is the library's own writer, read after: the properties below still hold
        }
      }
      ops++;
      if (st == GMARK_CSS_E_INTERNAL) {
        fail("E_INTERNAL", what, input);
      }
      if (w.fa.failed || (armed && w.fa.calls >= fault_n)) {
        if (st != GMARK_CSS_OK && st != GMARK_CSS_E_OOM && !(op == 0 || op == 1 || op == 2)) {
          fail("an allocation failure was reported as another status", std::string(what) + " " + gmark_css_status_string(st), input);
        }
      }
      bool has_import = false;
      for (const Held & h : m.rules) {
        has_import = has_import || h.text.rfind("@import", 0) == 0;
      }
      /* with an @import in the sheet the order of its top decides where a rule may go: the model does not say */
      const bool order_open = has_import || (op == 0 && st == GMARK_CSS_E_HIERARCHY && want == GMARK_CSS_OK && has_import);
      if (!unmodelled && !(order_open && st == GMARK_CSS_E_HIERARCHY) && (op == 0 || op == 1 || op == 2) && st != GMARK_CSS_E_OOM && st != want) {
        fail("the status is not the model's", std::string(what) + ": " + gmark_css_status_string(st) + " vs " + gmark_css_status_string(want), input);
      }
      const bool no_change = st != GMARK_CSS_OK || o.kind >= GMARK_CSSOM_IGNORED_UNKNOWN_PROPERTY || o.kind == GMARK_CSSOM_UNCHANGED;
      if (st != GMARK_CSS_OK && dump_sheet(m.s) != before) {
        fail("a failed call changed the sheet", what, input);
      }
      if (st == GMARK_CSS_OK && no_change && !changed_expected && dump_sheet(m.s) != before) {
        fail("an ignored call changed the sheet", what, input);
      }
      if (changed_expected && st == GMARK_CSS_OK) {
        m.version += 1;
      }
      if (st == GMARK_CSS_OK && !changed_expected && gmark_cssom_sheet_version(m.s) != m.version) {
        // a call the model did not expect to change anything moved the version: resync only for the calls the model leaves open
        if (!unmodelled) {
          fail("a call that changed nothing raised the version", what, input);
        }
        m.version = gmark_cssom_sheet_version(m.s);
      }
      check(w, input, what);
    }
    for (int k = 0; k < 3; k++) {
      for (Held & h : w.sheets[k].rules) {
        gmark_cssom_rule_release(h.rule);
      }
      w.sheets[k].rules.clear();
      gmark_cssom_sheet_release(w.sheets[k].s);
    }
    for (Held & h : w.detached) {
      gmark_cssom_rule_release(h.rule);
    }
    w.detached.clear();
    gmark_cssom_document_release(w.doc);
    gmark_cssom_document_release(w.ref);
    if (!w.fa.live.empty()) {
      fail("memory leaked", std::to_string(w.fa.live.size()) + " blocks", input);
    }
  }
  return 0;
}
