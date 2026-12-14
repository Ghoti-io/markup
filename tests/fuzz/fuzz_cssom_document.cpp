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
 * libFuzzer harness for the document layer (src/css/cssom_markup.c, cssom_events.c, cssom_scope.c, cssom_index.c): bytes decoded into a sequence of edits of a Markup tree
 * interleaved with CSSOM operations, `sync` of the Markup binding, the one-element path, batches and adopted sheets.
 *
 * The input is a flag byte (bit 0: fail one allocation, chosen by the next two bytes, in the operation the fourth byte names) and a list of operations, six bytes each: the operation,
 * four arguments and a spare. At most 40 run. The operations: set a style element's text, detach a style element, put it back, set its `media`, `title` or `type`, make a new style
 * element, set an unrelated attribute or the `style` attribute of an element, `insertRule`, `deleteRule` and `setProperty` on the sheet of a style element, the same through an inline
 * `style` declaration, `sync`, the one-element path, a batch begun or ended, and a constructed sheet adopted or taken out.
 *
 * The reference is written apart from the code under test: a walk of the Markup tree that decides which elements are style elements and what their text is, a document built **afresh from
 * the serialized state** of the live one (each sheet of `styleSheets` and `adoptedStyleSheets` made again from its serialization, its media and its disabled flag), and a model of the
 * events. The properties:
 *
 *   after a successful sync, `styleSheets` lists exactly the sheets of the elements the walk finds, in tree order, each owned by its element, and a sheet no CSSOM call touched
 *     serializes as the sheet made from the element's text;
 *   the cascaded value of probe properties of probe elements through the live document's index equals the fresh document's;
 *   a sync with the Markup generation unchanged walks nothing;
 *   the binding and the scope agree after every operation, a failed one included (each listed sheet is its element's; no element's sheet is unlisted);
 *   the declaration of an element reads what its `style` attribute says, whoever wrote it;
 *   the computed values of probe properties of probe elements: a computed declaration made before the edits and held through them, one made after, and the one a document built
 *     again from the serialized state gives (with a style cache of two entries, so that the bound is exercised) are equal, and `cssText` of a computed declaration is empty;
 *   the events: generations strictly increase, the last is the document's, the set of sheets they say are listed is the scope's, and the path of an inserted rule found at its event
 *     leads to the rule when no mutation came after it;
 *   with one allocation failed: the call is OOM or untouched by the failure, and the next sync ends where an unswept one would;
 *   nothing leaks, and nothing is read after it is freed (under a sanitizer).
 *
 * An input that begins with the four bytes `80 4d 58 32` is read as the same format after them, with the pools of mixins (`kTextsExt`, `kRulesExt`) added to the ones that were there: every other
 * input means what it always meant.
 *
 * Seeds: tests/fuzz/corpus/cssom-document, made by tools/css/make-fuzz-document-cssom-seeds.py.
 * Build with: make fuzz-cssom-document      Run: make fuzz-run-cssom-document
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>

namespace cssom_docfuzz {

[[noreturn]] void fail(const char * what, const std::string & detail, const std::string & input) {
  std::fprintf(stderr, "fuzz_cssom_document: %s\n%s\ninput (%zu bytes): ", what, detail.c_str(), input.size());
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

const char kHtml[] =
    "<!DOCTYPE html><html><head><style id=s0>p{color:red}</style><style id=s1 media=screen>.a{margin-top:1px}</style></head>"
    "<body><div id=d><p id=p1 class=a>x</p><p id=p2>y</p></div><style id=s2>#p2{color:blue}</style></body></html>";

const char * const kTexts[] = {"p{color:red}", ".a{margin-top:2px}", "#p2{color:green} p{margin-top:3px}", "", "@media print{p{color:red}} div p{color:blue}", "x{", "@import url(a.css); p{width:1px}", ".a, #p1{color:orange}",
    "@keyframes k{from{width:0px;color:red;--v:1px} to{width:50px;color:blue;--v:3px}} p{animation:k 2s linear -1s paused}", "p{color:red} p{color:blue !important}",
    "p{@private{--x:1px;@property --y <length>:2px}--v:var(--x) var(--y)} div{@private{--x:3px}p{--v:var(--x)}}"};
const char * const kMedia[] = {"screen", "print", "", "(min-width: 1px)", "not all", "(bogus:"};
const char * const kTypes[] = {"text/css", "TEXT/CSS", "", "text/plain", "text/css; x", " text/css"};
const char * const kRules[] = {"p{color:red}", ".a{margin-top:9px}", "@media screen{p{color:pink}}", "div p{width:2px}", "}", "@import url(b.css);", "#p2{color:gold}",
    "p{@private{--x:1px;@property --y <length>:2px}--v:var(--x) var(--y)}", "div{@private{--x:3px}p{--v:var(--x)}}"};
const char * const kProps[] = {"color", "margin-top", "width", "bogus", "--v"};

/// The second pool (mode "mixins"). An input that begins with the four bytes kExtMagic is read as the same format from the fifth byte on, and the text of a style element, an adopted sheet or an inserted
/// rule is chosen from the pool above followed by the one below (the index is taken modulo the size of both). **An input that does not begin with the magic is read exactly as it was before this mode
/// existed, from the pools above, which must not change** (a seed chooses by an index modulo the size of a pool: the replay test pins the pools above and checks that only the seeds of this mode
/// begin with the magic). New texts go here, never in the pools above.
constexpr unsigned char kExtMagic[4] = {0x80, 'M', 'X', '2'};
bool g_ext = false;   ///< Set by the entry point for the one input being run.

const char * const kTextsExt[] = {"@mixin --m(--c: red, --w: 1px){color:var(--c);margin-top:var(--w);@contents{width:3px}}", "p{@apply --m(blue, 2px)}", "p{@apply --m(green){width:9px}} .a{@apply --m}",
    "@layer a, b; @layer a{@mixin --m{color:gold}} @layer b{@mixin --m{color:pink}} #p2{@apply --m}", "@mixin --m{color:orange} p{@apply --m}", "@mixin --n(--x){@apply --m(var(--x))} div p{@apply --n(purple)}",
    "@mixin --loop{@apply --loop;color:red} p{@apply --loop}", "@media print{@mixin --m{color:black}} p{@apply --m}", "@import url(a.css); p{@apply --m}", "p{color:red;@apply --m(1px);margin-top:4px}",
    "@mixin --m(--c <color>: red){color:var(--c);@private{--c:blue}width:calc(1px * 2)} .a{@apply --m(green)}", "@mixin --p(--a){width:var(--a);& + p{margin-top:var(--a)}} #p1{@apply --p(5px)}",
    "@mixin --m(--c: red){color:var(--c)}"};
const char * const kRulesExt[] = {"@mixin --m(--c: red){color:var(--c)}", "p{@apply --m(blue)}", "@mixin --m{color:teal}", "div p{@apply --m(plum);width:7px}", "@layer b{@mixin --m{margin-top:11px}}",
    "@apply --m;", "p{@apply --m{width:2px}}", "@media screen{p{@apply --m(navy)}}", "@mixin --z{@apply --m}"};

template <size_t A, size_t B>
const char * pick(const char * const (&base)[A], const char * const (&more)[B], unsigned t) {
  if (!g_ext) {
    return base[t % A];
  }
  const size_t i = t % (A + B);
  return i < A ? base[i] : more[i - A];
}
const char * const kValues[] = {"red", "1px", "", "nonsense", "blue !important", "var(--x)"};
const char * const kInline[] = {"color: red", "margin-top: 1px; color: blue", "", "bogus: 1", "width: 3px !important"};
const char * const kProbeProps[] = {"color", "margin-top", "width"};
const char * const kProbeIds[] = {"p1", "p2", "d"};
const char * const kComputedProps[] = {"color", "margin-top", "width", "border-top-color", "background-color", "display"};

/// The timeline of the harness: every animation began at 0 and is read there, so that a sheet with `@keyframes` and an `animation` is sampled (the document that is built again is given
/// the same, and the two must agree).
GMARK_CSS_Status timeline_time(void *, const void *, const GMARK_CSS_Selector_List *, const GMARK_CSS_Anim_Effect *, double * ms, bool * known) {
  *ms = 0.0;
  *known = true;
  return GMARK_CSS_OK;
}

uint64_t timeline_version(void *) {
  return 0;
}

GMARK_CSSOM_Layout_Interface timeline_layout() {
  GMARK_CSSOM_Layout_Interface l;
  std::memset(&l, 0, sizeof l);
  l.size = sizeof l;
  l.animation_time = &timeline_time;
  l.timeline_version = &timeline_version;
  return l;
}

const GMARK_CSSOM_Layout_Interface kTimeline = timeline_layout();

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

std::string media_of(GMARK_CSSOM_Sheet * s, const GMARK_Allocator * a) {
  GMARK_CSSOM_Media_List * m = nullptr;
  if (gmark_cssom_sheet_media(s, &m) != GMARK_CSS_OK) {
    return "";
  }
  char * t = nullptr;
  size_t n = 0;
  std::string out;
  if (gmark_cssom_media_text(m, &t, &n) == GMARK_CSS_OK) {
    out.assign(t, n);
    gmark_cssom_buffer_free(a, t);
  }
  gmark_cssom_media_release(m);
  return out;
}

struct Mirror;

struct World {
  Fault fa;
  GMARK_Tree_Document * markup = nullptr;
  GMARK_CSS_Markup_Adapter * adapter = nullptr;
  GMARK_CSS_Selector_Match_Options mo{};
  GMARK_CSSOM_Document * doc = nullptr;
  GMARK_CSSOM_Markup_Binding * binding = nullptr;
  std::vector<GMARK_Tree_Node *> styles;     ///< Every style element the harness knows, attached or not.
  std::set<GMARK_Tree_Node *> detached;
  std::set<const void *> touched;              ///< Sheets a CSSOM call changed.
  std::vector<GMARK_CSSOM_Decl *> inlines;     ///< Inline declarations held, by element.
  std::vector<GMARK_Tree_Node *> inline_elements;
  std::vector<GMARK_CSSOM_Sheet *> adopted;    ///< Constructed sheets made.
  std::map<std::string, GMARK_CSSOM_Decl *> held;   ///< Computed declarations of the probe elements, made once and read through every edit.
  std::set<uint64_t> ids;                      ///< The sheets the events say are listed.
  uint64_t last_event_generation = 0;
  uint64_t synced_generation = 0;
  bool synced = false;
  bool event_failure = false;
  std::string event_detail;
  std::string input;
};

GMARK_CSS_Status observer(void * user, const GMARK_CSSOM_Event * e) {
  World & w = *static_cast<World *>(user);
  if (e->generation <= w.last_event_generation && w.last_event_generation != 0) {
    w.event_failure = true;
    w.event_detail = "event generations do not increase";
  }
  w.last_event_generation = e->generation;
  GMARK_CSSOM_Scope * own = gmark_cssom_document_scope(w.doc);
  if (e->scope == own && e->sheet) {
    if (e->kind == GMARK_CSSOM_EVENT_SHEET_ADDED) {
      w.ids.insert(e->sheet_id);
    }
    if (e->kind == GMARK_CSSOM_EVENT_SHEET_REMOVED) {
      w.ids.erase(e->sheet_id);
      w.touched.erase(e->sheet);
    }
  }
  if (e->kind == GMARK_CSSOM_EVENT_RULE_INSERTED && e->has_path && e->sheet && e->rule && e->generation == gmark_cssom_document_generation(w.doc)) {
    // no mutation came after this one (delivered at once, or the last of a batch): the path found at the event leads to the rule
    const GMARK_CSSOM_Rule_List * l = nullptr;
    gmark_cssom_sheet_rules(e->sheet, &l);
    GMARK_CSSOM_Rule * r = nullptr;
    for (size_t i = 0; i < e->path_length && l; i++) {
      GMARK_CSSOM_Rule * next = gmark_cssom_rule_list_at(l, e->path[i]);
      gmark_cssom_rule_release(r);
      r = next;
      l = r ? gmark_cssom_rule_css_rules(r) : nullptr;
    }
    if (r != e->rule) {
      w.event_failure = true;
      w.event_detail = "the path of an inserted rule does not lead to it";
    }
    gmark_cssom_rule_release(r);
  }
  return GMARK_CSS_OK;
}

/* ---- the model: which elements are style elements, and what they say ------------------------------------------------------------------------------ */

struct Expect {
  GMARK_Tree_Node * el;
  std::string text;
};

bool attr_of(GMARK_Tree_Node * e, const char * name, std::string & v) {
  GMARK_Tree_Attribute a;
  if (!gmark_tree_element_get_attribute(e, nullptr, name, &a)) {
    return false;
  }
  v.assign(a.value, a.value_length);
  return true;
}

/// The style elements of the tree in document order, by their own reading of the HTML Standard (written here, not taken from the binding).
std::vector<Expect> model(World & w) {
  std::vector<Expect> out;
  GMARK_Tree_Node * root = gmark_tree_document_root(w.markup);
  for (GMARK_Tree_Node * x = gmark_tree_node_next_in_order(root, root, false); x; x = gmark_tree_node_next_in_order(root, x, false)) {
    if (gmark_tree_node_kind(x) != GMARK_TREE_KIND_ELEMENT || !gmark_tree_element_is(x, GMARK_TREE_NS_HTML, "style")) {
      continue;
    }
    std::string type;
    if (attr_of(x, "type", type)) {
      std::string lower;
      for (char c : type) {
        lower += (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
      }
      if (!lower.empty() && lower != "text/css") {
        continue;
      }
    }
    Expect e;
    e.el = x;
    for (GMARK_Tree_Node * c = gmark_tree_node_first_child(x); c; c = gmark_tree_node_next_sibling(c)) {
      if (gmark_tree_node_kind(c) == GMARK_TREE_KIND_TEXT) {
        size_t n = 0;
        const char * d = gmark_tree_node_data(c, &n);
        e.text.append(d, n);
      }
    }
    out.push_back(e);
  }
  return out;
}

/* ---- the cascade through an index ------------------------------------------------------------------------------------------------------------------ */

std::string cascaded(World & w, const GMARK_CSS_Rule_Index * index, GMARK_Tree_Node * el, const char * property) {
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  if (gmark_css_selector_match_context_new(gmark_css_markup_interface(w.adapter), &w.mo, &ctx) != GMARK_CSS_OK) {
    return "<no context>";
  }
  GMARK_CSS_Candidates * set = nullptr;
  std::string out = "<error>";
  if (gmark_css_candidates_new(registry(), nullptr, nullptr, &set) == GMARK_CSS_OK) {
    if (gmark_css_rules_collect(index, ctx, gmark_css_markup_handle(el), nullptr, set, nullptr, nullptr) == GMARK_CSS_OK) {
      GMARK_CSS_Cascaded * c = nullptr;
      if (gmark_css_cascade(set, nullptr, &c, nullptr) == GMARK_CSS_OK) {
        GMARK_CSS_Cascade_Entry e;
        out = "-";
        if (gmark_css_cascaded_find(c, gmark_css_registry_find_property(registry(), property, std::strlen(property)), nullptr, 0, &e)) {
          const GMARK_CSS_Value * root = gmark_css_value_set_root(e.set);
          char * t = nullptr;
          size_t n = 0;
          out = "?";
          if (root && gmark_css_serialize_value_buffer(root, nullptr, &t, &n) == GMARK_CSS_OK) {
            out.assign(t, n);
            gmark_css_serialize_buffer_free(nullptr, t);
          }
        }
        gmark_css_cascaded_free(c);
      }
    }
    gmark_css_candidates_free(set);
  }
  gmark_css_selector_match_context_free(ctx);
  return out;
}

/// The resolved value of a property in a computed declaration, or the status in angle brackets.
std::string resolved(GMARK_CSSOM_Decl * d, const char * property) {
  char * out = nullptr;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_cssom_decl_get_property_value(d, property, std::strlen(property), &out, &n);
  if (st != GMARK_CSS_OK) {
    return std::string("<status ") + std::to_string(static_cast<int>(st)) + ">";
  }
  std::string s(out, n);
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(gmark_cssom_decl_document(d)), out);
  return s;
}

GMARK_Tree_Node * by_id(World & w, const char * id);

/// The computed values of the probe elements through the live document (a declaration held since before the edits, and one made now) and through `fresh`.
void check_computed(World & w, GMARK_CSSOM_Document * fresh, const char * after) {
  w.fa.disarm();
  for (const char * id : kProbeIds) {
    GMARK_Tree_Node * el = by_id(w, id);
    if (!el) {
      continue;
    }
    const void * handle = gmark_css_markup_handle(el);
    GMARK_CSSOM_Decl *& held = w.held[id];
    if (!held && gmark_cssom_computed_style(w.doc, handle, nullptr, 0, &held) != GMARK_CSS_OK) {
      held = nullptr;
      continue;
    }
    GMARK_CSSOM_Decl * now = nullptr;
    GMARK_CSSOM_Decl * other = nullptr;
    if (gmark_cssom_computed_style(w.doc, handle, nullptr, 0, &now) != GMARK_CSS_OK) {
      continue;
    }
    if (gmark_cssom_computed_style(fresh, handle, nullptr, 0, &other) != GMARK_CSS_OK) {
      gmark_cssom_decl_release(now);
      continue;
    }
    for (const char * prop : kComputedProps) {
      const std::string a = resolved(held, prop), b = resolved(now, prop), c = resolved(other, prop);
      if (b != c) {
        fail("a computed value differs from the document built again from the serialized state", std::string(after) + " " + id + " " + prop + ": " + b + " vs " + c, w.input);
      }
      if (a != b) {
        fail("a computed declaration held through the edits is stale", std::string(after) + " " + id + " " + prop + ": " + a + " vs " + b, w.input);
      }
    }
    char * text = nullptr;
    size_t n = 0;
    if (gmark_cssom_decl_css_text(now, &text, &n) == GMARK_CSS_OK) {
      if (n != 0) {
        fail("the cssText of a computed declaration is not empty", after, w.input);
      }
      gmark_cssom_buffer_free(gmark_cssom_document_allocator(w.doc), text);
    }
    size_t l1 = 0, l2 = 0;
    if (gmark_cssom_decl_length(held, &l1) == GMARK_CSS_OK && gmark_cssom_decl_length(other, &l2) == GMARK_CSS_OK && l1 != l2) {
      fail("the length of a computed declaration differs from the document built again", std::string(after) + " " + std::to_string(l1) + " vs " + std::to_string(l2), w.input);
    }
    gmark_cssom_decl_release(now);
    gmark_cssom_decl_release(other);
  }
}

GMARK_Tree_Node * by_id(World & w, const char * id) {
  GMARK_Tree_Node * root = gmark_tree_document_root(w.markup);
  for (GMARK_Tree_Node * x = gmark_tree_node_next_in_order(root, root, false); x; x = gmark_tree_node_next_in_order(root, x, false)) {
    std::string v;
    if (gmark_tree_node_kind(x) == GMARK_TREE_KIND_ELEMENT && attr_of(x, "id", v) && v == id) {
      return x;
    }
  }
  return nullptr;
}

/// The adapter's interface with a top layer in it: the element `p2` is in it, so that the live document and the one built again compute what the top layer changes.
const GMARK_CSS_Element_Interface * with_top_layer(const GMARK_CSS_Markup_Adapter * adapter) {
  static GMARK_CSS_Element_Interface table;
  table = *gmark_css_markup_interface(adapter);
  table.top_layer = [](void *, GMARK_CSS_Element_Handle e) {
    std::string v;
    GMARK_Tree_Node * node = static_cast<GMARK_Tree_Node *>(const_cast<void *>(static_cast<const void *>(e)));
    return attr_of(node, "id", v) && v == "p2";
  };
  return &table;
}

/// A document built again from the serialized state of the live one: its `styleSheets` and its adopted sheets as new sheets made from their serializations.
GMARK_CSSOM_Document * rebuild(World & w) {
  GMARK_CSSOM_Config c = gmark_cssom_config_default();
  c.registry = registry();
  c.element_interface = with_top_layer(w.adapter);
  c.match_options = &w.mo;
  c.tree_version = &gmark_cssom_markup_tree_version;
  c.tree_version_user = w.markup;
  c.layout = &kTimeline;
  c.max_cached_styles = 2;
  GMARK_CSSOM_Document * fresh = nullptr;
  if (gmark_cssom_document_new(&c, &fresh) != GMARK_CSS_OK) {
    return nullptr;
  }
  GMARK_CSSOM_Scope * from = gmark_cssom_document_scope(w.doc);
  GMARK_CSSOM_Scope * to = gmark_cssom_document_scope(fresh);
  for (size_t i = 0; i < gmark_cssom_scope_sheet_count(from); i++) {
    GMARK_CSSOM_Sheet * s = gmark_cssom_scope_sheet_at(from, i);
    const std::string text = serialize_sheet(s);
    const std::string media = media_of(s, gmark_cssom_document_allocator(w.doc));
    GMARK_CSSOM_Sheet_Options o = gmark_cssom_sheet_options_default();
    o.media = media.c_str();
    o.disabled = gmark_cssom_sheet_disabled(s);
    GMARK_CSSOM_Sheet * made = nullptr;
    if (gmark_cssom_sheet_new_parsed(fresh, text.data(), text.size(), &o, &made) == GMARK_CSS_OK) {
      gmark_cssom_scope_insert_sheet(to, made, gmark_cssom_scope_sheet_count(to), nullptr);
      gmark_cssom_sheet_release(made);
    }
    gmark_cssom_sheet_release(s);
  }
  std::map<const void *, GMARK_CSSOM_Sheet *> made_for;   // a sheet listed twice is one sheet, listed twice
  for (size_t i = 0; i < gmark_cssom_scope_adopted_count(from); i++) {
    GMARK_CSSOM_Sheet * s = gmark_cssom_scope_adopted_at(from, i);
    GMARK_CSSOM_Sheet *& made = made_for[s];
    if (!made && gmark_cssom_sheet_new_constructed(fresh, nullptr, &made) == GMARK_CSS_OK) {
      const std::string text = serialize_sheet(s);
      gmark_cssom_sheet_replace_sync(made, text.data(), text.size(), nullptr);
    }
    if (made) {
      gmark_cssom_scope_adopted_insert(to, made, gmark_cssom_scope_adopted_count(to), nullptr);
    }
    gmark_cssom_sheet_release(s);
  }
  for (auto & kv : made_for) {
    gmark_cssom_sheet_release(kv.second);
  }
  return fresh;
}

/* ---- the properties ------------------------------------------------------------------------------------------------------------------------------------- */

void check_consistent(World & w, const char * after) {
  GMARK_CSSOM_Scope * scope = gmark_cssom_document_scope(w.doc);
  std::set<const void *> listed;
  for (size_t i = 0; i < gmark_cssom_scope_sheet_count(scope); i++) {
    GMARK_CSSOM_Sheet * s = gmark_cssom_scope_sheet_at(scope, i);
    listed.insert(s);
    const void * owner = gmark_cssom_sheet_owner_node(s);
    if (!owner) {
      fail("a listed sheet has no owner", after, w.input);
    }
    GMARK_CSSOM_Sheet * mine = gmark_cssom_markup_sheet_of(w.binding, static_cast<const GMARK_Tree_Node *>(owner));
    if (mine != s) {
      fail("a listed sheet is not its element's sheet in the binding", after, w.input);
    }
    gmark_cssom_sheet_release(mine);
    gmark_cssom_sheet_release(s);
  }
  for (GMARK_Tree_Node * e : w.styles) {
    GMARK_CSSOM_Sheet * s = gmark_cssom_markup_sheet_of(w.binding, e);
    if (s && !listed.count(s)) {
      fail("the binding has a sheet for an element that is not listed", after, w.input);
    }
    gmark_cssom_sheet_release(s);
  }
  if (w.event_failure) {
    fail("an event property failed", w.event_detail + " after " + after, w.input);
  }
  if (gmark_cssom_document_batch_depth(w.doc) == 0) {
    if (w.last_event_generation != gmark_cssom_document_generation(w.doc)) {
      fail("the last event is not the document's generation", std::string(after) + " " + std::to_string(w.last_event_generation) + " vs " + std::to_string(gmark_cssom_document_generation(w.doc)), w.input);
    }
    std::set<uint64_t> real;
    for (size_t i = 0; i < gmark_cssom_scope_sheet_count(scope); i++) {
      GMARK_CSSOM_Sheet * s = gmark_cssom_scope_sheet_at(scope, i);
      real.insert(gmark_cssom_sheet_id(s));
      gmark_cssom_sheet_release(s);
    }
    if (real != w.ids) {
      fail("the sheets the events say are listed are not the scope's", after, w.input);
    }
  }
}

/// After a successful sync: the model, the reference sheets, and the fresh document's cascade.
void check_synced(World & w, const char * after) {
  GMARK_CSSOM_Scope * scope = gmark_cssom_document_scope(w.doc);
  const std::vector<Expect> want = model(w);
  if (gmark_cssom_scope_sheet_count(scope) != want.size()) {
    fail("styleSheets does not list the elements the walk finds", std::string(after) + ": " + std::to_string(gmark_cssom_scope_sheet_count(scope)) + " vs " + std::to_string(want.size()), w.input);
  }
  for (size_t i = 0; i < want.size(); i++) {
    GMARK_CSSOM_Sheet * s = gmark_cssom_scope_sheet_at(scope, i);
    if (gmark_cssom_sheet_owner_node(s) != want[i].el) {
      fail("the sheets are not in the tree order of their elements", std::string(after) + " index " + std::to_string(i), w.input);
    }
    if (!w.touched.count(s)) {
      GMARK_CSSOM_Sheet * ref = nullptr;
      if (gmark_cssom_sheet_new_parsed(w.doc, want[i].text.data(), want[i].text.size(), nullptr, &ref) == GMARK_CSS_OK) {
        if (serialize_sheet(ref) != serialize_sheet(s)) {
          fail("a sheet no call touched is not the sheet of its element's text", std::string(after) + "\n" + want[i].text + "\n---\n" + serialize_sheet(s), w.input);
        }
        gmark_cssom_sheet_release(ref);
      }
    }
    gmark_cssom_sheet_release(s);
  }
  GMARK_CSSOM_Document * fresh = rebuild(w);
  if (!fresh) {
    return;
  }
  const GMARK_CSS_Rule_Index * live_index = nullptr;
  const GMARK_CSS_Rule_Index * fresh_index = nullptr;
  if (gmark_cssom_document_index(w.doc, &live_index) == GMARK_CSS_OK && gmark_cssom_document_index(fresh, &fresh_index) == GMARK_CSS_OK) {
    if (gmark_css_rule_index_record_count(live_index) != gmark_css_rule_index_record_count(fresh_index)) {
      fail("the index of the live document has not the records of the document built again", after, w.input);
    }
    for (const char * id : kProbeIds) {
      GMARK_Tree_Node * el = by_id(w, id);
      if (!el) {
        continue;
      }
      for (const char * prop : kProbeProps) {
        const std::string a = canon_hidden(cascaded(w, live_index, el, prop)), b = canon_hidden(cascaded(w, fresh_index, el, prop));
        if (a != b) {
          fail("a cascaded value differs from the document built again from the serialized state", std::string(after) + " " + id + " " + prop + ": " + a + " vs " + b, w.input);
        }
      }
    }
  }
  check_computed(w, fresh, after);
  gmark_cssom_document_release(fresh);
}

}  // namespace cssom_docfuzz

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  using namespace cssom_docfuzz;
  if (size < 4) {
    return 0;
  }
  const std::string input(reinterpret_cast<const char *>(data), size);
  g_ext = size >= sizeof kExtMagic + 4 && std::memcmp(data, kExtMagic, sizeof kExtMagic) == 0;
  if (g_ext) {
    data += sizeof kExtMagic;
    size -= sizeof kExtMagic;
  }
  const bool armed = (data[0] & 1) != 0;
  const size_t fault_n = 1 + ((static_cast<size_t>(data[1]) | (static_cast<size_t>(data[2]) << 8)) % 3000);
  const size_t fault_op = data[3] % 40;
  size_t ops = 0;
  {
    World w;
    w.input = input;
    GMARK_HTML_Result hr;
    std::memset(&hr, 0, sizeof hr);
    if (gmark_html_parse(kHtml, sizeof kHtml - 1, nullptr, &w.markup, &hr) != GMARK_HTML_OK) {
      return 0;
    }
    gmark_html_result_free(&hr);
    gmark_css_markup_adapter_new(w.markup, nullptr, &w.adapter);
    w.mo = gmark_css_markup_match_options(w.adapter);
    GMARK_CSSOM_Config c = gmark_cssom_config_default();
    c.registry = registry();
    c.allocator = &w.fa.alloc;
    c.element_interface = with_top_layer(w.adapter);
    c.match_options = &w.mo;
    c.tree_version = &gmark_cssom_markup_tree_version;
    c.tree_version_user = w.markup;
    c.layout = &kTimeline;
    if (gmark_cssom_document_new(&c, &w.doc) != GMARK_CSS_OK) {
      return 0;
    }
    GMARK_CSSOM_Markup_Options mo = gmark_cssom_markup_options_default();
    gmark_cssom_markup_binding_new(w.doc, gmark_cssom_document_scope(w.doc), w.markup, &mo, &w.binding);
    gmark_cssom_document_observe(w.doc, observer, &w, nullptr);
    {
      const std::vector<Expect> first = model(w);
      for (const Expect & e : first) {
        w.styles.push_back(e.el);
      }
    }
    const GMARK_CSSOM_Attribute_Binding inline_binding = gmark_cssom_markup_inline_binding();
    int batches = 0;
    GMARK_CSS_Status st_sync = GMARK_CSS_OK;
    for (size_t at = 4; at + 6 <= size && ops < 40; at += 6) {
      const uint8_t op = data[at] % 17, a = data[at + 1], b = data[at + 2], t = data[at + 3], d = data[at + 4];
      const bool this_op_faults = armed && ops == fault_op;
      auto arm = [&]() {
        if (this_op_faults) {
          w.fa.arm(fault_n);
        }
      };
      auto disarm = [&]() { w.fa.disarm(); };
      const char * what = "?";
      bool did_sync = false;
      GMARK_Tree_Node * style = w.styles.empty() ? nullptr : w.styles[a % w.styles.size()];
      switch (op) {
      case 0: {   // set a style's text
        what = "set text";
        if (!style) break;
        while (GMARK_Tree_Node * ch = gmark_tree_node_first_child(style)) {
          gmark_tree_remove(ch);
          gmark_tree_node_free(ch);
        }
        const char * txt = pick(kTexts, kTextsExt, t);
        if (*txt) {
          GMARK_Tree_Node * tn = nullptr;
          if (gmark_tree_create_text(w.markup, txt, std::strlen(txt), &tn) == GMARK_TREE_OK) {
            gmark_tree_append_child(style, tn);
          }
        }
        break;
      }
      case 1: {   // detach
        what = "detach";
        if (!style || w.detached.count(style)) break;
        gmark_tree_remove(style);
        w.detached.insert(style);
        break;
      }
      case 2: {   // put one back, before an element of the body or at the end of the head
        what = "reinsert";
        if (w.detached.empty()) break;
        auto it = w.detached.begin();
        std::advance(it, a % w.detached.size());
        GMARK_Tree_Node * parent = (b & 1) ? by_id(w, "d") : gmark_tree_node_parent(by_id(w, "s0"));
        if (!parent) break;
        GMARK_Tree_Node * ref = nullptr;
        size_t k = t % (gmark_tree_node_child_count(parent) + 1);
        for (GMARK_Tree_Node * ch = gmark_tree_node_first_child(parent); ch && k; ch = gmark_tree_node_next_sibling(ch), k--) {
          if (k == 1) {
            ref = gmark_tree_node_next_sibling(ch);
          }
        }
        if (gmark_tree_insert_before(parent, *it, ref) == GMARK_TREE_OK) {
          w.detached.erase(it);
        }
        break;
      }
      case 3: {   // media, title or type
        what = "attribute of a style";
        if (!style) break;
        const char * name = (d % 3 == 0) ? "media" : (d % 3 == 1) ? "title" : "type";
        const char * v = (d % 3 == 0) ? kMedia[t % 6] : (d % 3 == 1) ? kTexts[t % 3] : kTypes[t % 6];
        gmark_tree_element_set_attribute(style, nullptr, nullptr, name, v, std::strlen(v));
        if (b & 1) {
          gmark_tree_element_remove_attribute(style, nullptr, name);
        }
        break;
      }
      case 4: {   // a new style element
        what = "new style";
        GMARK_Tree_Node * e = nullptr;
        if (gmark_tree_create_element(w.markup, GMARK_TREE_NS_HTML, nullptr, "style", &e) != GMARK_TREE_OK) break;
        const char * txt = pick(kTexts, kTextsExt, t);
        GMARK_Tree_Node * tn = nullptr;
        if (*txt && gmark_tree_create_text(w.markup, txt, std::strlen(txt), &tn) == GMARK_TREE_OK) {
          gmark_tree_append_child(e, tn);
        }
        GMARK_Tree_Node * parent = (b & 1) ? by_id(w, "d") : by_id(w, "p2");
        if (!parent) parent = gmark_tree_node_parent(by_id(w, "s0"));
        gmark_tree_append_child(parent, e);
        w.styles.push_back(e);
        break;
      }
      case 5: {   // an unrelated attribute, or the style attribute of a probe element
        what = "attribute";
        GMARK_Tree_Node * el = by_id(w, kProbeIds[a % 3]);
        if (!el) break;
        if (b & 1) {
          const char * v = kInline[t % (sizeof kInline / sizeof *kInline)];
          gmark_tree_element_set_attribute(el, nullptr, nullptr, "style", v, std::strlen(v));
        }
        else {
          gmark_tree_element_set_attribute(el, nullptr, nullptr, "data-x", "1", 1);
        }
        break;
      }
      case 6: {   // insertRule on the sheet of a style element
        what = "insertRule";
        if (!style) break;
        GMARK_CSSOM_Sheet * s = gmark_cssom_markup_sheet_of(w.binding, style);
        if (!s) break;
        const char * txt = pick(kRules, kRulesExt, t);
        size_t n = 0;
        const GMARK_CSSOM_Rule_List * l = nullptr;
        gmark_cssom_sheet_rules(s, &l);
        n = gmark_cssom_rule_list_length(l);
        arm();
        GMARK_CSSOM_Outcome o{};
        const GMARK_CSS_Status st = gmark_cssom_sheet_insert_rule(s, txt, std::strlen(txt), b % (n + 1), nullptr, &o);
        disarm();
        if (st == GMARK_CSS_OK && o.kind == GMARK_CSSOM_CHANGED) {
          w.touched.insert(s);
        }
        gmark_cssom_sheet_release(s);
        break;
      }
      case 7: {   // deleteRule
        what = "deleteRule";
        if (!style) break;
        GMARK_CSSOM_Sheet * s = gmark_cssom_markup_sheet_of(w.binding, style);
        if (!s) break;
        const GMARK_CSSOM_Rule_List * l = nullptr;
        gmark_cssom_sheet_rules(s, &l);
        const size_t n = gmark_cssom_rule_list_length(l);
        if (n) {
          arm();
          const GMARK_CSS_Status st = gmark_cssom_sheet_delete_rule(s, b % n, nullptr);
          disarm();
          if (st == GMARK_CSS_OK) {
            w.touched.insert(s);
          }
        }
        gmark_cssom_sheet_release(s);
        break;
      }
      case 8: {   // setProperty on the style of the first rule
        what = "setProperty";
        if (!style) break;
        GMARK_CSSOM_Sheet * s = gmark_cssom_markup_sheet_of(w.binding, style);
        if (!s) break;
        const GMARK_CSSOM_Rule_List * l = nullptr;
        gmark_cssom_sheet_rules(s, &l);
        GMARK_CSSOM_Rule * r = gmark_cssom_rule_list_at(l, b % (gmark_cssom_rule_list_length(l) + 1));
        if (r && gmark_cssom_rule_kind(r) == GMARK_CSSOM_RULE_STYLE) {
          GMARK_CSSOM_Decl * dd = nullptr;
          if (gmark_cssom_rule_style(r, &dd) == GMARK_CSS_OK) {
            const char * pn = kProps[t % 5];
            const char * pv = kValues[d % 6];
            arm();
            GMARK_CSSOM_Outcome o{};
            const GMARK_CSS_Status st = gmark_cssom_decl_set_property(dd, pn, std::strlen(pn), pv, std::strlen(pv), "", 0, &o);
            disarm();
            if (st == GMARK_CSS_OK && o.kind == GMARK_CSSOM_CHANGED) {
              w.touched.insert(s);
            }
            gmark_cssom_decl_release(dd);
          }
        }
        gmark_cssom_rule_release(r);
        gmark_cssom_sheet_release(s);
        break;
      }
      case 9: {   // an inline declaration of a probe element, set through the object model
        what = "inline set";
        GMARK_Tree_Node * el = by_id(w, kProbeIds[a % 3]);
        if (!el) break;
        GMARK_CSSOM_Decl * dd = nullptr;
        arm();
        const GMARK_CSS_Status st = gmark_cssom_inline_style(w.doc, el, &inline_binding, &dd);
        if (st == GMARK_CSS_OK) {
          const char * pn = kProps[t % 3];
          const char * pv = kValues[d % 6];
          gmark_cssom_decl_set_property(dd, pn, std::strlen(pn), pv, std::strlen(pv), "", 0, nullptr);
          disarm();
          if (w.inlines.size() < 8) {
            w.inlines.push_back(dd);
            w.inline_elements.push_back(el);
          }
          else {
            gmark_cssom_decl_release(dd);
          }
        }
        disarm();
        break;
      }
      case 10:
      case 11: {  // sync
        what = "sync";
        const GMARK_CSSOM_Markup_Counters c0 = [&] { GMARK_CSSOM_Markup_Counters x; gmark_cssom_markup_binding_counters(w.binding, &x); return x; }();
        const uint64_t g = gmark_tree_document_generation(w.markup);
        arm();
        st_sync = gmark_cssom_markup_sync(w.binding, nullptr);
        disarm();
        did_sync = true;
        GMARK_CSSOM_Markup_Counters c1;
        gmark_cssom_markup_binding_counters(w.binding, &c1);
        if (w.synced && g == w.synced_generation && st_sync == GMARK_CSS_OK && c1.walks != c0.walks) {
          fail("a sync with an unchanged generation walked the tree", "", w.input);
        }
        if (st_sync == GMARK_CSS_OK && gmark_cssom_document_batch_depth(w.doc) == 0) {
          w.synced = true;
          w.synced_generation = g;
        }
        break;
      }
      case 12: {  // the one-element path
        what = "element changed";
        if (!style) break;
        arm();
        gmark_cssom_markup_style_element_changed(w.binding, style, nullptr);
        disarm();
        w.synced = false;
        break;
      }
      case 13: {  // batches
        what = "batch";
        if ((a & 1) && batches > 0) {
          gmark_cssom_document_end_batch(w.doc, nullptr);
          batches--;
        }
        else if (batches < 3) {
          gmark_cssom_document_begin_batch(w.doc);
          batches++;
        }
        break;
      }
      case 14: {  // a constructed sheet, adopted
        what = "adopt";
        if (w.adopted.size() < 4) {
          GMARK_CSSOM_Sheet * s = nullptr;
          if (gmark_cssom_sheet_new_constructed(w.doc, nullptr, &s) == GMARK_CSS_OK) {
            const char * txt = pick(kTexts, kTextsExt, t);
            gmark_cssom_sheet_replace_sync(s, txt, std::strlen(txt), nullptr);
            w.adopted.push_back(s);
          }
        }
        if (!w.adopted.empty()) {
          GMARK_CSSOM_Scope * scope = gmark_cssom_document_scope(w.doc);
          arm();
          gmark_cssom_scope_adopted_insert(scope, w.adopted[a % w.adopted.size()], b % (gmark_cssom_scope_adopted_count(scope) + 1), nullptr);
          disarm();
        }
        break;
      }
      case 15: {  // an adopted sheet taken out
        what = "unadopt";
        GMARK_CSSOM_Scope * scope = gmark_cssom_document_scope(w.doc);
        const size_t n = gmark_cssom_scope_adopted_count(scope);
        if (n) {
          arm();
          gmark_cssom_scope_adopted_remove(scope, b % n, nullptr);
          disarm();
        }
        break;
      }
      default: {  // disabled
        what = "disabled";
        if (!style) break;
        GMARK_CSSOM_Sheet * s = gmark_cssom_markup_sheet_of(w.binding, style);
        if (s) {
          arm();
          gmark_cssom_sheet_set_disabled(s, (b & 1) != 0, nullptr);
          disarm();
          gmark_cssom_sheet_release(s);
        }
        break;
      }
      }
      ops++;
      check_consistent(w, what);
      // the declaration of an element reads what its attribute says
      for (size_t i = 0; i < w.inlines.size(); i++) {
        std::string attr;
        const bool present = attr_of(w.inline_elements[i], "style", attr);
        GMARK_CSSOM_Decl * ref = nullptr;
        if (present && gmark_cssom_decl_new(w.doc, &ref) == GMARK_CSS_OK) {
          w.fa.disarm();
          gmark_cssom_decl_set_css_text(ref, attr.data(), attr.size(), nullptr);
          char *a1 = nullptr, *a2 = nullptr;
          size_t n1 = 0, n2 = 0;
          w.fa.disarm();
          if (gmark_cssom_decl_css_text(ref, &a1, &n1) == GMARK_CSS_OK && gmark_cssom_decl_css_text(w.inlines[i], &a2, &n2) == GMARK_CSS_OK) {
            if (std::string(a1, n1) != std::string(a2, n2)) {
              fail("an element's declaration does not read its style attribute", std::string(what) + "\n" + attr + "\n" + std::string(a2, n2), w.input);
            }
          }
          gmark_cssom_buffer_free(&w.fa.alloc, a1);
          gmark_cssom_buffer_free(&w.fa.alloc, a2);
          gmark_cssom_decl_release(ref);
        }
      }
      if (did_sync && st_sync == GMARK_CSS_OK && batches == 0) {
        check_synced(w, what);
      }
    }
    while (batches > 0) {
      gmark_cssom_document_end_batch(w.doc, nullptr);
      batches--;
    }
    // the next sync, with a healthy allocator, ends where the tree says
    w.fa.disarm();
    if (gmark_cssom_markup_sync(w.binding, nullptr) != GMARK_CSS_OK) {
      fail("a healthy sync failed", "", w.input);
    }
    check_consistent(w, "the final sync");
    check_synced(w, "the final sync");
    for (GMARK_CSSOM_Decl * dd : w.inlines) {
      gmark_cssom_decl_release(dd);
    }
    for (auto & kv : w.held) {
      gmark_cssom_decl_release(kv.second);
    }
    for (GMARK_CSSOM_Sheet * s : w.adopted) {
      gmark_cssom_sheet_release(s);
    }
    gmark_cssom_markup_binding_free(w.binding);
    gmark_cssom_document_release(w.doc);
    for (GMARK_Tree_Node * n : w.detached) {
      gmark_tree_node_free(n);
    }
    gmark_css_markup_adapter_free(w.adapter);
    gmark_tree_document_free(w.markup);
    if (!w.fa.live.empty()) {
      fail("memory leaked", std::to_string(w.fa.live.size()) + " blocks", input);
    }
  }
  return 0;
}
