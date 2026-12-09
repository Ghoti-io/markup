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
 * The element interface over a Markup tree (css_markup.h).
 */

#include <stdint.h>
#include <string.h>

#include <ghoti.io/unicode/char.h>

#include <ghoti.io/markup/css/css_markup.h>

#include "css_internal.h"

#define MAX_CACHED_CLASSES 32

typedef const GMARK_Tree_Node Node;

#define DIR_CACHE 64

struct GMARK_CSS_Markup_Adapter {
  GMARK_Allocator alloc;
  Node * doc_root;
  const GMARK_Tree_Document * doc;
  GMARK_CSS_Element_Interface iface;
  GMARK_CSS_Markup_Options opt;
  bool html;
  bool quirks;
  /* the generation of the document the caches below were filled at: a change of the tree (an attribute, a node moved) empties them, so the adapter answers for the tree as it is */
  uint64_t gen;
  /* the classes of the element asked about last */
  Node * cnode;
  size_t ccount;
  size_t coff[MAX_CACHED_CLASSES];
  size_t clen[MAX_CACHED_CLASSES];
  size_t clen_total;
  const char * cvalue;
  /* the element whose position among its siblings was found last and the position, and the parent whose element children were counted last and their number:
     the matcher asks for the positions of siblings in document order, so each answer is a step from the last (`sibling_index`, `sibling_count`) */
  Node * pnode;
  size_t pindex;
  Node * cparent;
  size_t cchildren;
  /* the first submit button of the form asked about last, and the radio group asked about last */
  Node * dform;
  Node * dfirst;
  Node * rscope;
  const char * rname;
  size_t rname_len;
  bool rchecked;
  /* the auto directionality found for an element */
  struct dir_ent {
    Node * node;
    bool rtl;
  } dirc[DIR_CACHE];
};

#define NS_HTML GMARK_TREE_NS_HTML

static bool is_el(Node * n) {
  return n && gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT;
}

static bool in_ns(Node * el, const char * ns) {
  const char * e = gmark_tree_element_namespace(el);
  return e && strcmp(e, ns) == 0;
}

/// An HTML element with this local name (HTML names are lower case in the tree).
static bool html_is(Node * el, const char * local) {
  return in_ns(el, NS_HTML) && strcmp(gmark_tree_element_local_name(el), local) == 0;
}

static unsigned char css_sel_lower(unsigned char c) {
  return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
}

static bool lc_eq(const char * a, const char * b) {
  for (; *a && *b; a++, b++) {
    if (css_sel_lower((unsigned char)*a) != css_sel_lower((unsigned char)*b)) {
      return false;
    }
  }
  return *a == *b;
}

static bool attr(Node * el, const char * name, GMARK_Tree_Attribute * out) {
  return gmark_tree_element_get_attribute(el, NULL, name, out);
}

static bool has_attr(Node * el, const char * name) {
  return attr(el, name, NULL);
}

/* ---- the tree ------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Element_Handle cb_parent(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  Node * p = gmark_tree_node_parent(h);
  return is_el(p) ? p : NULL;
}

static bool cb_local_name(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_String * out) {
  (void)user;
  const char * s = gmark_tree_element_local_name(h);
  if (!s) {
    return false;
  }
  out->data = s;
  out->length = strlen(s);
  return true;
}

static bool cb_namespace_uri(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_String * out) {
  (void)user;
  const char * s = gmark_tree_element_namespace(h);
  if (!s) {
    return false;
  }
  out->data = s;
  out->length = strlen(s);
  return true;
}

static bool cb_id(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_String * out) {
  (void)user;
  GMARK_Tree_Attribute a;
  if (!attr(h, "id", &a)) {
    return false;
  }
  out->data = a.value;
  out->length = a.value_length;
  return true;
}

/// The caches of the adapter (the classes of the element asked about last, the first submit button of the form asked about last, the radio group asked about last, the auto
/// directionality found for an element) are answers about the tree: when the document's generation moved since they were made they are dropped, so that an attribute set or a node
/// moved under the adapter is seen by the next question (the CSSOM's `getComputedStyle()` asks the same adapter before and after an edit).
static void caches_fresh(struct GMARK_CSS_Markup_Adapter * a) {
  const uint64_t g = gmark_tree_document_generation(a->doc);
  if (g == a->gen) {
    return;
  }
  a->gen = g;
  a->pnode = NULL;
  a->cparent = NULL;
  a->cnode = NULL;
  a->ccount = 0;
  a->cvalue = NULL;
  a->clen_total = 0;
  a->dform = NULL;
  a->dfirst = NULL;
  a->rscope = NULL;
  a->rname = NULL;
  a->rname_len = 0;
  a->rchecked = false;
  memset(a->dirc, 0, sizeof a->dirc);
}

static bool class_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
}

/// Tokenize the class attribute of an element, keeping the offsets of the first MAX_CACHED_CLASSES of the last element asked about (no allocation: an interface callback has no
/// way to say it ran out of memory). Past them a class is found by reading the attribute again.
static bool classes_of(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  caches_fresh(a);
  if (a->cnode == el && a->cvalue) {
    return true;
  }
  a->cnode = el;
  a->ccount = 0;
  a->cvalue = NULL;
  a->clen_total = 0;
  GMARK_Tree_Attribute at;
  if (!attr(el, "class", &at)) {
    a->cvalue = "";
    return true;
  }
  a->cvalue = at.value;
  a->clen_total = at.value_length;
  size_t i = 0;
  while (i < at.value_length) {
    while (i < at.value_length && class_space(at.value[i])) {
      i++;
    }
    size_t j = i;
    while (j < at.value_length && !class_space(at.value[j])) {
      j++;
    }
    if (j > i) {
      if (a->ccount < MAX_CACHED_CLASSES) {
        a->coff[a->ccount] = i;
        a->clen[a->ccount] = j - i;
      }
      a->ccount++;
    }
    i = j;
  }
  return true;
}

static size_t cb_class_count(void * user, GMARK_CSS_Element_Handle h) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  return classes_of(a, h) ? a->ccount : 0;
}

static bool cb_class_at(void * user, GMARK_CSS_Element_Handle h, size_t index, GMARK_CSS_String * out) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  if (!classes_of(a, h) || index >= a->ccount) {
    return false;
  }
  if (index < MAX_CACHED_CLASSES) {
    out->data = a->cvalue + a->coff[index];
    out->length = a->clen[index];
    return true;
  }
  size_t i = 0, k = 0;
  while (i < a->clen_total) {
    while (i < a->clen_total && class_space(a->cvalue[i])) {
      i++;
    }
    size_t j = i;
    while (j < a->clen_total && !class_space(a->cvalue[j])) {
      j++;
    }
    if (j > i) {
      if (k == index) {
        out->data = a->cvalue + i;
        out->length = j - i;
        return true;
      }
      k++;
    }
    i = j;
  }
  return false;
}

static bool cb_attribute(void * user, GMARK_CSS_Element_Handle h, const GMARK_CSS_String * ns, const GMARK_CSS_String * name, GMARK_CSS_String * out) {
  (void)user;
  GMARK_Tree_Attribute a;
  if (ns == gmark_css_namespace_any()) {
    const size_t n = gmark_tree_element_attribute_count(h);
    for (size_t i = 0; i < n; i++) {
      if (gmark_tree_element_attribute_at(h, i, &a) == GMARK_TREE_OK && strlen(a.local) == name->length && memcmp(a.local, name->data, name->length) == 0) {
        out->data = a.value;
        out->length = a.value_length;
        return true;
      }
    }
    return false;
  }
  if (!gmark_tree_element_get_attribute(h, ns ? ns->data : NULL, name->data, &a)) {
    return false;
  }
  out->data = a.value;
  out->length = a.value_length;
  return true;
}

static GMARK_CSS_Element_Handle element_from(Node * n, bool forward) {
  while (n && !is_el(n)) {
    n = forward ? gmark_tree_node_next_sibling(n) : gmark_tree_node_previous_sibling(n);
  }
  return n;
}

static GMARK_CSS_Element_Handle cb_previous_sibling(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  return element_from(gmark_tree_node_previous_sibling(h), false);
}

static GMARK_CSS_Element_Handle cb_next_sibling(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  return element_from(gmark_tree_node_next_sibling(h), true);
}

/// The position of an element among its parent's element children, from 1: one step from the position found last when that was its neighbor, else counted back to the first.
static size_t cb_sibling_index(void * user, GMARK_CSS_Element_Handle h) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  caches_fresh(a);
  size_t index;
  Node * prev = element_from(gmark_tree_node_previous_sibling(h), false);
  Node * next = NULL;
  if (a->pnode == h) {
    return a->pindex;
  }
  if (prev && prev == a->pnode) {
    index = a->pindex + 1;
  }
  else if (a->pnode && a->pindex > 1 && (next = element_from(gmark_tree_node_next_sibling(h), true)) == a->pnode) {
    index = a->pindex - 1;
  }
  else {
    index = 1;
    for (Node * q = prev; q; q = element_from(gmark_tree_node_previous_sibling(q), false)) {
      index++;
    }
  }
  a->pnode = h;
  a->pindex = index;
  return index;
}

/// The document order of two elements of one tree: -1 when `ha` comes first, 1 when `hb` does, 0 for one element or two that are not in one tree. The deeper one is lifted to the depth of the other (an ancestor
/// comes before what is inside it), then both are lifted to a common parent, and the two siblings under it are told apart by walking from the first.
static int cb_compare_order(void * user, GMARK_CSS_Element_Handle ha, GMARK_CSS_Element_Handle hb) {
  (void)user;
  if (ha == hb) {
    return 0;
  }
  size_t da = 0, db = 0;
  for (Node * n = ha; n; n = gmark_tree_node_parent(n)) {
    da++;
  }
  for (Node * n = hb; n; n = gmark_tree_node_parent(n)) {
    db++;
  }
  Node * a = ha, * b = hb;
  while (da > db) {
    a = gmark_tree_node_parent(a);
    da--;
    if (a == b) {
      return 1;   /* `hb` is an ancestor of `ha` */
    }
  }
  while (db > da) {
    b = gmark_tree_node_parent(b);
    db--;
    if (a == b) {
      return -1;
    }
  }
  while (gmark_tree_node_parent(a) != gmark_tree_node_parent(b)) {
    a = gmark_tree_node_parent(a);
    b = gmark_tree_node_parent(b);
    if (!a || !b) {
      return 0;
    }
  }
  for (Node * n = gmark_tree_node_next_sibling(a); n; n = gmark_tree_node_next_sibling(n)) {
    if (n == b) {
      return -1;
    }
  }
  /* `a` follows `b` among their siblings, or the two are in trees that do not meet (no order: 0) */
  for (Node * n = gmark_tree_node_next_sibling(b); n; n = gmark_tree_node_next_sibling(n)) {
    if (n == a) {
      return 1;
    }
  }
  return 0;
}

/// How many element children the parent has, the element itself included: counted once for each parent in a run of questions about its children. A node with no parent is alone.
static size_t cb_sibling_count(void * user, GMARK_CSS_Element_Handle h) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  caches_fresh(a);
  Node * parent = gmark_tree_node_parent(h);
  if (!parent) {
    return 1;
  }
  if (a->cparent == parent) {
    return a->cchildren;
  }
  size_t count = 0;
  for (Node * q = element_from(gmark_tree_node_first_child(parent), true); q; q = element_from(gmark_tree_node_next_sibling(q), true)) {
    count++;
  }
  a->cparent = parent;
  a->cchildren = count;
  return count;
}

static GMARK_CSS_Element_Handle cb_first_child(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  return element_from(gmark_tree_node_first_child(h), true);
}

/// A Markup tree has no shadow trees, so its flat tree is its tree.
static GMARK_CSS_Element_Handle cb_flat_child(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_Element_Handle previous) {
  return previous ? cb_next_sibling(user, previous) : cb_first_child(user, h);
}

static GMARK_CSS_Element_Handle cb_last_child(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  return element_from(gmark_tree_node_last_child(h), false);
}

static uint32_t cb_child_content(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  uint32_t bits = 0;
  for (Node * c = gmark_tree_node_first_child(h); c; c = gmark_tree_node_next_sibling(c)) {
    const GMARK_Tree_Kind k = gmark_tree_node_kind(c);
    if (k == GMARK_TREE_KIND_ELEMENT) {
      bits |= GMARK_CSS_CHILD_ELEMENT;
    }
    else if (k == GMARK_TREE_KIND_TEXT || k == GMARK_TREE_KIND_CDATA || k == GMARK_TREE_KIND_ENTITY_REFERENCE) {
      size_t n = 0;
      const char * d = gmark_tree_node_data(c, &n);
      if (k == GMARK_TREE_KIND_ENTITY_REFERENCE) {
        bits |= GMARK_CSS_CHILD_TEXT | GMARK_CSS_CHILD_TEXT_NONSPACE;
      }
      else if (d && n) {
        bits |= GMARK_CSS_CHILD_TEXT;
        for (size_t i = 0; i < n; i++) {
          if (!class_space(d[i])) {
            bits |= GMARK_CSS_CHILD_TEXT_NONSPACE;
            break;
          }
        }
      }
    }
  }
  return bits;
}

/// Whether a node is substantial (HTML, "Margin collapsing quirks"): an element, or text that is not white space alone.
static bool node_substantial(Node * c) {
  const GMARK_Tree_Kind k = gmark_tree_node_kind(c);
  if (k == GMARK_TREE_KIND_ELEMENT || k == GMARK_TREE_KIND_ENTITY_REFERENCE) {
    return true;
  }
  if (k == GMARK_TREE_KIND_TEXT || k == GMARK_TREE_KIND_CDATA) {
    size_t n = 0;
    const char * d = gmark_tree_node_data(c, &n);
    for (size_t i = 0; d && i < n; i++) {
      if (!class_space(d[i])) {
        return true;
      }
    }
  }
  return false;
}

static uint32_t cb_substantial_siblings(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  uint32_t bits = 0;
  /* each walk ends at the first substantial node, so that a long run of siblings is not walked once for each of them */
  for (Node * c = gmark_tree_node_previous_sibling(h); c && !bits; c = gmark_tree_node_previous_sibling(c)) {
    if (node_substantial(c)) {
      bits = GMARK_CSS_SUBSTANTIAL_BEFORE;
    }
  }
  for (Node * c = gmark_tree_node_next_sibling(h); c; c = gmark_tree_node_next_sibling(c)) {
    if (node_substantial(c)) {
      bits |= GMARK_CSS_SUBSTANTIAL_AFTER;
      break;
    }
  }
  return bits;
}

static const void * cb_tree_scope(void * user, GMARK_CSS_Element_Handle h) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  (void)h;
  return a->doc;
}

static GMARK_CSS_Element_Handle cb_no_element(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  (void)h;
  return NULL;
}

static const void * cb_no_scope(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  (void)h;
  return NULL;
}

static bool cb_no_part(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_Element_Handle host, const GMARK_CSS_String * name) {
  (void)user;
  (void)h;
  (void)host;
  (void)name;
  return false;
}

static bool cb_no_state(void * user, GMARK_CSS_Element_Handle h, const GMARK_CSS_String * name) {
  (void)user;
  (void)h;
  (void)name;
  return false;
}

static bool cb_no_column(void * user, GMARK_CSS_Element_Handle column, GMARK_CSS_Element_Handle cell) {
  (void)user;
  (void)column;
  (void)cell;
  return false;
}

/* ---- the states the markup decides ------------------------------------------------------------------------------ */

static bool one_of(const char * s, const char * const * list, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (lc_eq(s, list[i])) {
      return true;
    }
  }
  return false;
}

/// The `type` of an input, lower-cased by comparison; "text" when it is missing or not a type.
static const char * input_type(Node * el) {
  static const char * const types[] = {"hidden", "text", "search", "tel", "url", "email", "password", "date", "month", "week", "time", "datetime-local", "number", "range",
      "color", "checkbox", "radio", "file", "submit", "image", "reset", "button"};
  GMARK_Tree_Attribute a;
  if (attr(el, "type", &a)) {
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
      if (lc_eq(a.value, types[i])) {
        return types[i];
      }
    }
  }
  return "text";
}

static bool text_like(const char * t) {
  static const char * const l[] = {"text", "search", "tel", "url", "email", "password", "date", "month", "week", "time", "datetime-local", "number"};
  return one_of(t, l, sizeof l / sizeof l[0]);
}

static bool can_be_disabled(Node * el) {
  static const char * const l[] = {"button", "input", "select", "textarea", "optgroup", "option", "fieldset"};
  return in_ns(el, NS_HTML) && one_of(gmark_tree_element_local_name(el), l, sizeof l / sizeof l[0]);
}

/// "Actually disabled" (the HTML Standard, 4.10.18.5): the attribute, a disabled `fieldset` ancestor outside its first `legend`, or (an `option`) a disabled `optgroup` parent.
static bool actually_disabled(Node * el) {
  if (has_attr(el, "disabled")) {
    return true;
  }
  if (html_is(el, "option")) {
    Node * p = gmark_tree_node_parent(el);
    if (is_el(p) && html_is(p, "optgroup") && has_attr(p, "disabled")) {
      return true;
    }
  }
  if (html_is(el, "optgroup")) {
    return false; // only its own attribute disables it
  }
  Node * child = el;
  for (Node * p = gmark_tree_node_parent(el); is_el(p); child = p, p = gmark_tree_node_parent(p)) {
    if (html_is(p, "fieldset") && has_attr(p, "disabled")) {
      // the first legend child of the fieldset is exempt
      Node * first_legend = NULL;
      for (Node * c = gmark_tree_node_first_child(p); c; c = gmark_tree_node_next_sibling(c)) {
        if (is_el(c) && html_is(c, "legend")) {
          first_legend = c;
          break;
        }
      }
      if (child != first_legend) {
        return true;
      }
    }
  }
  return false;
}

static bool contenteditable(Node * el) {
  for (Node * p = el; is_el(p); p = gmark_tree_node_parent(p)) {
    GMARK_Tree_Attribute a;
    if (attr(p, "contenteditable", &a)) {
      if (a.value_length == 0 || lc_eq(a.value, "true") || lc_eq(a.value, "plaintext-only")) {
        return true;
      }
      if (lc_eq(a.value, "false")) {
        return false;
      }
    }
  }
  return false;
}

/// A custom element name (the HTML Standard, 4.13.3 "valid custom element name"), as far as ASCII and the ranges of PCENChar go.
static bool valid_custom_name(const char * s) {
  static const char * const reserved[] = {"annotation-xml", "color-profile", "font-face", "font-face-src", "font-face-uri", "font-face-format", "font-face-name",
      "missing-glyph"};
  if (!(s[0] >= 'a' && s[0] <= 'z')) {
    return false;
  }
  bool dash = false;
  for (const char * p = s; *p; p++) {
    const unsigned char c = (unsigned char)*p;
    if (c == '-') {
      dash = true;
    }
    else if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c >= 0x80)) {
      return false;
    }
  }
  if (!dash) {
    return false;
  }
  for (size_t i = 0; i < sizeof reserved / sizeof reserved[0]; i++) {
    if (strcmp(s, reserved[i]) == 0) {
      return false;
    }
  }
  return true;
}

/// A submit button (the HTML Standard, 4.10.18.2): a `button` whose type is submit or missing or invalid, an `input` of type submit or image.
static bool is_submit_button(Node * el) {
  if (!is_el(el) || !in_ns(el, NS_HTML)) {
    return false;
  }
  if (html_is(el, "input")) {
    const char * t = input_type(el);
    return strcmp(t, "submit") == 0 || strcmp(t, "image") == 0;
  }
  if (html_is(el, "button")) {
    GMARK_Tree_Attribute t;
    return !attr(el, "type", &t) || !(lc_eq(t.value, "reset") || lc_eq(t.value, "button"));
  }
  return false;
}

/// The form an element belongs to as far as the tree says (the nearest `form` ancestor; the `form` attribute is not followed), or NULL.
static Node * form_of(Node * el) {
  for (Node * p = gmark_tree_node_parent(el); is_el(p); p = gmark_tree_node_parent(p)) {
    if (html_is(p, "form")) {
      return p;
    }
  }
  return NULL;
}

/// `:default` for a button: it is the first submit button, in tree order, of its form.
static bool default_button(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  Node * form = form_of(el);
  if (!form || !is_submit_button(el)) {
    return false;
  }
  caches_fresh(a);
  if (a->dform != form) { // the answer for the last form asked about: the buttons of a form ask in a row
    a->dform = form;
    a->dfirst = NULL;
    for (Node * n = gmark_tree_node_next_in_order(form, form, false); n; n = gmark_tree_node_next_in_order(form, n, false)) {
      if (is_submit_button(n)) {
        a->dfirst = n;
        break;
      }
    }
  }
  return a->dfirst == el;
}

/// `:indeterminate` for a radio button: no radio button of its group (same name, same form or none) is checked. A radio with no name is a group of its own.
static bool radio_group_unchecked(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  GMARK_Tree_Attribute nm;
  if (has_attr(el, "checked")) {
    return false;
  }
  if (!attr(el, "name", &nm) || nm.value_length == 0) {
    return true;
  }
  Node * form = form_of(el);
  Node * top = form ? form : gmark_tree_document_root(a->doc);
  caches_fresh(a);
  if (a->rscope == top && a->rname_len == nm.value_length && memcmp(a->rname, nm.value, nm.value_length) == 0) {
    return !a->rchecked;
  }
  a->rscope = top;
  a->rname = nm.value;
  a->rname_len = nm.value_length;
  a->rchecked = false;
  for (Node * n = gmark_tree_node_next_in_order(top, top, false); n && !a->rchecked; n = gmark_tree_node_next_in_order(top, n, false)) {
    GMARK_Tree_Attribute o;
    if (is_el(n) && html_is(n, "input") && strcmp(input_type(n), "radio") == 0 && has_attr(n, "checked") && attr(n, "name", &o) &&
        o.value_length == nm.value_length && memcmp(o.value, nm.value, nm.value_length) == 0 && form_of(n) == form) {
      a->rchecked = true;
    }
  }
  return !a->rchecked;
}

static uint64_t derive_state(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  uint64_t st = 0;
  const char * local = gmark_tree_element_local_name(el);
  const bool html = in_ns(el, NS_HTML);
  if (!html || !valid_custom_name(local)) {
    st |= GMARK_CSS_STATE_DEFINED;
  }
  if (html) {
    if ((strcmp(local, "a") == 0 || strcmp(local, "area") == 0) && has_attr(el, "href")) {
      st |= GMARK_CSS_STATE_LINK;
    }
    const bool input = strcmp(local, "input") == 0;
    const char * type = input ? input_type(el) : "";
    if (input && (strcmp(type, "checkbox") == 0 || strcmp(type, "radio") == 0) && has_attr(el, "checked")) {
      st |= GMARK_CSS_STATE_CHECKED | GMARK_CSS_STATE_DEFAULT;
    }
    if (is_submit_button(el) && default_button(a, el)) {
      st |= GMARK_CSS_STATE_DEFAULT;
    }
    if (input && strcmp(type, "radio") == 0 && radio_group_unchecked(a, el)) {
      st |= GMARK_CSS_STATE_INDETERMINATE;
    }
    if (strcmp(local, "option") == 0 && has_attr(el, "selected")) {
      st |= GMARK_CSS_STATE_CHECKED | GMARK_CSS_STATE_DEFAULT;
    }
    if (can_be_disabled(el)) {
      st |= actually_disabled(el) ? GMARK_CSS_STATE_DISABLED : GMARK_CSS_STATE_ENABLED;
    }
    const bool requirable = (input && !(strcmp(type, "hidden") == 0 || strcmp(type, "range") == 0 || strcmp(type, "color") == 0 || strcmp(type, "submit") == 0 ||
                                 strcmp(type, "image") == 0 || strcmp(type, "reset") == 0 || strcmp(type, "button") == 0)) ||
        strcmp(local, "select") == 0 || strcmp(local, "textarea") == 0;
    if (requirable) {
      st |= has_attr(el, "required") ? GMARK_CSS_STATE_REQUIRED : GMARK_CSS_STATE_OPTIONAL;
    }
    bool rw = false;
    if ((input && text_like(type)) || strcmp(local, "textarea") == 0) {
      rw = !has_attr(el, "readonly") && !(can_be_disabled(el) && actually_disabled(el));
    }
    else if (contenteditable(el)) {
      rw = true;
    }
    st |= rw ? GMARK_CSS_STATE_READ_WRITE : GMARK_CSS_STATE_READ_ONLY;
    GMARK_Tree_Attribute ph;
    if (((input && text_like(type)) || strcmp(local, "textarea") == 0) && attr(el, "placeholder", &ph)) {
      /* the attribute alone, however short its value: `placeholder` and `placeholder=""` show a placeholder as `placeholder="x"` does (the Selectors page placeholder-shown.html; both
         pinned browsers answer true for the three, for a text-like input, a password and a number input, and a textarea with no content) */
      bool empty;
      if (input) {
        GMARK_Tree_Attribute v;
        empty = !attr(el, "value", &v) || v.value_length == 0;
      }
      else {
        empty = true;
        for (Node * c = gmark_tree_node_first_child(el); c; c = gmark_tree_node_next_sibling(c)) {
          size_t n = 0;
          if (gmark_tree_node_data(c, &n) && n) {
            empty = false;
            break;
          }
        }
      }
      if (empty) {
        st |= GMARK_CSS_STATE_PLACEHOLDER_SHOWN;
      }
    }
    if (strcmp(local, "progress") == 0 && !has_attr(el, "value")) {
      st |= GMARK_CSS_STATE_INDETERMINATE;
    }
    if ((strcmp(local, "details") == 0 || strcmp(local, "dialog") == 0) && has_attr(el, "open")) {
      st |= GMARK_CSS_STATE_OPEN;
    }
  }
  else if (strcmp(local, "a") == 0 && in_ns(el, GMARK_TREE_NS_SVG)) {
    GMARK_Tree_Attribute h;
    if (attr(el, "href", &h) || gmark_tree_element_get_attribute(el, GMARK_TREE_NS_XLINK, "href", &h)) {
      st |= GMARK_CSS_STATE_LINK;
    }
  }
  if (a->opt.state) {
    st |= a->opt.state(a->opt.user, el);
  }
  return st;
}

static uint64_t cb_state(void * user, GMARK_CSS_Element_Handle h) {
  return derive_state(user, h);
}

/**
 * The content slot of a `details` (`::details-content`): a `slot` element of its shadow tree, so `:defined` (an element of the HTML namespace whose name is not a custom element name); never
 * editable (`:read-only`: the slot is in a user-agent shadow tree that no editing host reaches, as Chromium 156 answers for a `details` with `contenteditable`); `:has-slotted` when the `details`
 * has a child node the slot takes, every element and text node but the first `summary` child ("Even a single whitespace text node is sufficient", CSS Scoping). The dynamic states are the
 * caller's `backing_state` option.
 */
static uint64_t cb_backing_state(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_Backed_Pseudo pseudo) {
  const struct GMARK_CSS_Markup_Adapter * a = user;
  Node * el = (Node *)h;
  if (pseudo != GMARK_CSS_BACKED_DETAILS_CONTENT || !is_el(el) || !html_is(el, "details")) {
    return 0;
  }
  uint64_t st = GMARK_CSS_STATE_DEFINED | GMARK_CSS_STATE_READ_ONLY;
  bool summary_seen = false;
  for (Node * c = gmark_tree_node_first_child(el); c; c = gmark_tree_node_next_sibling(c)) {
    const GMARK_Tree_Kind k = gmark_tree_node_kind(c);
    if (k == GMARK_TREE_KIND_ELEMENT && !summary_seen && html_is(c, "summary")) {
      summary_seen = true;
      continue;
    }
    if (k == GMARK_TREE_KIND_ELEMENT || k == GMARK_TREE_KIND_TEXT || k == GMARK_TREE_KIND_CDATA) {
      st |= GMARK_CSS_STATE_HAS_SLOTTED;
      break;
    }
  }
  if (a->opt.backing_state) {
    st |= a->opt.backing_state(a->opt.user, el, pseudo);
  }
  return st;
}

/// A pseudo-element that is no element: nothing is derived (a static tree hovers, focuses or disables none, and has no current search match); the caller's `pseudo_state` option says the rest.
static uint64_t cb_pseudo_state(void * user, GMARK_CSS_Element_Handle h, const GMARK_CSS_Selector_List * pseudo, size_t links) {
  const struct GMARK_CSS_Markup_Adapter * a = user;
  return a->opt.pseudo_state ? a->opt.pseudo_state(a->opt.user, (Node *)h, pseudo, links) : 0;
}

/* ---- language and direction ---------------------------------------------------------------------------------------- */

static bool cb_lang(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_String * out) {
  (void)user;
  for (Node * p = h; is_el(p); p = gmark_tree_node_parent(p)) {
    GMARK_Tree_Attribute a;
    if (attr(p, "lang", &a) || gmark_tree_element_get_attribute(p, GMARK_TREE_NS_XML, "lang", &a)) {
      out->data = a.value;
      out->length = a.value_length;
      return true;
    }
  }
  return false;
}

/// The code point at the start of `s` (UTF-8), with its length; 0xFFFD for a byte that is not.
static uint32_t decode(const unsigned char * s, size_t n, size_t * len) {
  if (s[0] < 0x80) {
    *len = 1;
    return s[0];
  }
  size_t need = s[0] >= 0xF0 ? 4 : s[0] >= 0xE0 ? 3 : s[0] >= 0xC0 ? 2 : 0;
  if (!need || need > n) {
    *len = 1;
    return 0xFFFD;
  }
  uint32_t cp = s[0] & (0xFFu >> (need + 1));
  for (size_t i = 1; i < need; i++) {
    if ((s[i] & 0xC0) != 0x80) {
      *len = 1;
      return 0xFFFD;
    }
    cp = (cp << 6) | (s[i] & 0x3F);
  }
  *len = need;
  return cp;
}

/// The first strong character of the text below `el`, as the HTML Standard's "auto directionality" finds it: -1 none, 0 ltr, 1 rtl. Elements with a `dir` attribute
/// of their own, `bdi`, `script`, `style` and `textarea` are skipped with what is in them.
static int strong_below(Node * el) {
  Node * n = el;
  bool descend = true;
  for (;;) {
    n = gmark_tree_node_next_in_order(el, n, !descend);
    if (!n) {
      return -1;
    }
    descend = true;
    const GMARK_Tree_Kind k = gmark_tree_node_kind(n);
    if (k == GMARK_TREE_KIND_ELEMENT) {
      GMARK_Tree_Attribute d;
      const char * l = gmark_tree_element_local_name(n);
      if ((attr(n, "dir", &d) && (lc_eq(d.value, "ltr") || lc_eq(d.value, "rtl") || lc_eq(d.value, "auto"))) || strcmp(l, "bdi") == 0 ||
          strcmp(l, "script") == 0 || strcmp(l, "style") == 0 || strcmp(l, "textarea") == 0) {
        descend = false;
      }
    }
    else if (k == GMARK_TREE_KIND_TEXT || k == GMARK_TREE_KIND_CDATA) {
      size_t len = 0;
      const unsigned char * s = (const unsigned char *)gmark_tree_node_data(n, &len);
      for (size_t i = 0; s && i < len;) {
        size_t w;
        const uint32_t cp = decode(s + i, len - i, &w);
        i += w;
        const GUNI_BidiClass c = guni_bidi_class(cp);
        if (c == GUNI_BIDI_L) {
          return 0;
        }
        if (c == GUNI_BIDI_R || c == GUNI_BIDI_AL) {
          return 1;
        }
      }
    }
  }
}

/// The auto directionality of `p` (1 rtl, 0 ltr), found once for each element: the scan reads the text below it, so asking it for every child of a `dir=auto` parent would read
/// the parent's text once for each child. A direct-mapped cache of the answers; it lives as long as the adapter, which is why the document must not change under it.
static int auto_dir(struct GMARK_CSS_Markup_Adapter * a, Node * p, bool input_value) {
  caches_fresh(a);
  struct dir_ent * ent = &a->dirc[((uintptr_t)p >> 4) % DIR_CACHE];
  if (ent->node == p) {
    return ent->rtl;
  }
  int strong = -1;
  if (input_value) {
    GMARK_Tree_Attribute v;
    if (attr(p, "value", &v)) {
      for (size_t i = 0; strong < 0 && i < v.value_length;) {
        size_t w;
        const GUNI_BidiClass c = guni_bidi_class(decode((const unsigned char *)v.value + i, v.value_length - i, &w));
        i += w;
        strong = c == GUNI_BIDI_L ? 0 : (c == GUNI_BIDI_R || c == GUNI_BIDI_AL) ? 1 : -1;
      }
    }
  }
  else {
    strong = strong_below(p);
  }
  ent->node = p;
  ent->rtl = strong == 1;
  return ent->rtl;
}

static bool input_takes_auto(Node * p) {
  GMARK_Tree_Attribute t;
  if (strcmp(gmark_tree_element_local_name(p), "input") != 0) {
    return false;
  }
  if (!attr(p, "type", &t)) {
    return true;
  }
  return lc_eq(t.value, "text") || lc_eq(t.value, "search") || lc_eq(t.value, "tel") || lc_eq(t.value, "url") || lc_eq(t.value, "email");
}

/// The HTML Standard's directionality of an element: its own `dir` when ltr or rtl; auto when `dir=auto`, or for a `bdi` without a valid `dir`, from the first strong
/// character of its text (of the value, for a text input); ltr for a telephone input without a valid `dir`; otherwise its parent's, and ltr at the top.
static GMARK_CSS_Direction cb_direction(void * user, GMARK_CSS_Element_Handle h) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  for (Node * p = h; is_el(p); p = gmark_tree_node_parent(p)) {
    if (!in_ns(p, NS_HTML)) {
      continue;
    }
    GMARK_Tree_Attribute d;
    const bool has = attr(p, "dir", &d);
    if (has && lc_eq(d.value, "ltr")) {
      return GMARK_CSS_DIRECTION_LTR;
    }
    if (has && lc_eq(d.value, "rtl")) {
      return GMARK_CSS_DIRECTION_RTL;
    }
    const bool is_auto = has && lc_eq(d.value, "auto");
    if (is_auto || strcmp(gmark_tree_element_local_name(p), "bdi") == 0) {
      return auto_dir(a, p, is_auto && input_takes_auto(p)) ? GMARK_CSS_DIRECTION_RTL : GMARK_CSS_DIRECTION_LTR;
    }
    if (input_takes_auto(p)) {
      GMARK_Tree_Attribute t;
      if (attr(p, "type", &t) && lc_eq(t.value, "tel")) {
        return GMARK_CSS_DIRECTION_LTR;
      }
    }
  }
  return GMARK_CSS_DIRECTION_LTR;
}

/* ---- the adapter ---------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_css_markup_adapter_new(const GMARK_Tree_Document * document, const GMARK_CSS_Markup_Options * options,
    GMARK_CSS_Markup_Adapter ** out) {
  if (!document || !out) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Markup_Options o;
  memset(&o, 0, sizeof o);
  if (options) {
    o = *options;
  }
  GMARK_Allocator alloc = *(o.allocator ? o.allocator : gmark_allocator_default());
  struct GMARK_CSS_Markup_Adapter * a = gmark_allocator_calloc(&alloc, 1, sizeof *a);
  if (!a) {
    return GMARK_CSS_E_OOM;
  }
  a->alloc = alloc;
  o.allocator = NULL;
  a->opt = o;
  a->doc = document;
  a->gen = gmark_tree_document_generation(document);
  Node * de = gmark_tree_document_element(document);
  switch (o.kind) {
  case GMARK_CSS_MARKUP_HTML: a->html = true; break;
  case GMARK_CSS_MARKUP_XML: a->html = false; break;
  default: a->html = de && in_ns(de, NS_HTML) && !gmark_tree_document_parsed_as_xml(document); break;
  }
  a->quirks = gmark_tree_document_mode(document) == GMARK_TREE_MODE_QUIRKS;
  GMARK_CSS_Element_Interface *i = &a->iface;
  i->size = sizeof *i;
  i->user = a;
  i->parent = cb_parent;
  i->local_name = cb_local_name;
  i->namespace_uri = cb_namespace_uri;
  i->id = cb_id;
  i->class_count = cb_class_count;
  i->class_at = cb_class_at;
  i->attribute = cb_attribute;
  i->previous_sibling = cb_previous_sibling;
  i->next_sibling = cb_next_sibling;
  i->sibling_index = cb_sibling_index;
  i->sibling_count = cb_sibling_count;
  i->compare_order = cb_compare_order;
  i->state = cb_state;
  i->lang = cb_lang;
  i->direction = cb_direction;
  i->first_child = cb_first_child;
  i->last_child = cb_last_child;
  i->child_content = cb_child_content;
  i->substantial_siblings = cb_substantial_siblings;
  i->tree_scope = cb_tree_scope;
  i->containing_host = cb_no_element;
  i->shadow_scope = cb_no_scope;
  i->assigned_slot = cb_no_element;
  i->has_part = cb_no_part;
  i->custom_state = cb_no_state;
  i->column_cell = cb_no_column;
  i->flat_child = cb_flat_child;
  i->backing_state = cb_backing_state;
  i->pseudo_state = cb_pseudo_state;
  *out = a;
  return GMARK_CSS_OK;
}

void gmark_css_markup_adapter_free(GMARK_CSS_Markup_Adapter * a) {
  if (!a) {
    return;
  }
  GMARK_Allocator al = a->alloc;
  gmark_allocator_free(&al, a);
}

const GMARK_CSS_Element_Interface * gmark_css_markup_interface(const GMARK_CSS_Markup_Adapter * a) {
  return a ? &a->iface : NULL;
}

GMARK_CSS_Selector_Match_Options gmark_css_markup_match_options(const GMARK_CSS_Markup_Adapter * a) {
  GMARK_CSS_Selector_Match_Options o = gmark_css_selector_match_options_default();
  if (a) {
    o.html_document = a->html;
    o.quirks = a->quirks;
    o.visited = GMARK_CSS_VISITED_NEVER;
    o.root_given = true;
    o.root = gmark_tree_document_element(a->doc);
    o.allocator = &a->alloc;
  }
  return o;
}

GMARK_CSS_Rule_Index_Options gmark_css_markup_rule_index_options(const GMARK_CSS_Markup_Adapter * a) {
  GMARK_CSS_Rule_Index_Options o = gmark_css_rule_index_options_default();
  if (a) {
    o.html_document = a->html;
    o.quirks = a->quirks;
  }
  return o;
}

GMARK_CSS_Element_Handle gmark_css_markup_handle(const GMARK_Tree_Node * element) {
  return element;
}
