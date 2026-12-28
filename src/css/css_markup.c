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

#include <ghoti.io/url/parse.h>
#include <ghoti.io/unicode/char.h>

#include <ghoti.io/markup/css/css_markup.h>

#include "css_internal.h"
#include "css_markup_internal.h"
#include "../tree/tree_internal.h"

#define MAX_CACHED_CLASSES 32

typedef const GMARK_Tree_Node Node;

/* What one element's inclusive ancestors decide. A question about an ancestor ("the nearest `lang`", "a disabled `fieldset` above") has one answer for every element on the way up to the
   one that decides it, so each walk writes its answer on all of them and the next walk stops at the first: the questions of all n elements cost n steps, not n times the depth. */
enum {
  W_LANG,       ///< The nearest inclusive ancestor with `lang` or `xml:lang` (a Node *; NULL none).
  W_DIR,        ///< The directionality (1 rtl, 0 ltr).
  W_EDITABLE,   ///< Editable by the nearest `contenteditable`.
  W_DISABLED,   ///< Disabled by a `fieldset` above.
  W_FORM,       ///< The nearest inclusive `form` (a Node *).
  W_LEGEND,     ///< The first `legend` child of this `fieldset` (a Node *).
  W_DEFAULT,    ///< The first submit button this `form` owns (a Node *).
  W_RADIOS,     ///< The checked radio names this `form` (or the document) owns are all in the set.
  W_DEPTH,      ///< The node's parents, counted.
  W_JUMP,       ///< An ancestor further up than the parent (a Node *), so that a search up costs the logarithm of the depth.
  W_PLACE,      ///< The siblings before the node, counted.
  W_KINDS
};

/// One element's answers. Current only when `epoch` is the adapter's; an older one is a free slot.
struct walk_ent {
  Node * node;
  uint64_t epoch;
  unsigned known;               ///< Bit `1 << kind` for each answer in `v`.
  uintptr_t v[W_KINDS];
};

/// A name that a checked radio button of `top` (a form, or the document for those in none) has. Current only when `epoch` is the adapter's.
struct radio_ent {
  Node * top;
  const char * name;
  size_t length;
  uint64_t epoch;
};

struct GMARK_CSS_Markup_Adapter {
  GMARK_Allocator alloc;
  Node * doc_root;
  const GMARK_Tree_Document * doc;
  GMARK_Tree_Flat * flat; /* slot assignment and the flat tree */
  GMARK_CSS_Element_Interface iface;
  GMARK_CSS_Markup_Options opt;
  bool html;
  bool quirks;
  /* the generation of the document the caches below were filled at: a change of the tree (an attribute, a node moved) empties them, so the adapter answers for the tree as it is. The stamp
     clock moves when a node is made, which may be at the address of one freed since, and which does not move the generation */
  uint64_t gen;
  uint64_t stamp;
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
  /* the answers of the walks up (struct walk_ent) and the checked radio names (struct radio_ent): open-addressed tables, emptied by moving `epoch` on. Losing one, to a failed allocation,
     costs time and never changes an answer */
  struct walk_ent * walks;
  size_t walk_cap, walk_used;
  struct radio_ent * radios;
  size_t radio_cap, radio_used;
  uint64_t epoch;
  /// Nodes the walks have visited (css_markup_internal.h).
  uint64_t steps;
  GURL_Url * base_url; ///< What the last `document_base_url` returned, or NULL.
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

/// The caches of the adapter are answers about the tree: when the document's generation moved since they were made (or a node was made) they are dropped, so that an attribute set or a node
/// moved under the adapter is seen by the next question (the CSSOM's `getComputedStyle()` asks the same adapter before and after an edit).
static void caches_fresh(struct GMARK_CSS_Markup_Adapter * a) {
  const uint64_t g = gmark_tree_document_generation(a->doc);
  if (g == a->gen && a->doc->stamp_clock == a->stamp) {
    return;
  }
  a->gen = g;
  a->stamp = a->doc->stamp_clock;
  a->pnode = NULL;
  a->cparent = NULL;
  a->cnode = NULL;
  a->ccount = 0;
  a->cvalue = NULL;
  a->clen_total = 0;
  a->epoch++;
  a->walk_used = 0;
  a->radio_used = 0;
}

/* ---- the answers of the walks --------------------------------------------------------------------------------------- */

static size_t node_hash(const void * p) {
  uint64_t x = (uint64_t)(uintptr_t)p;
  x ^= x >> 33;
  x *= 0xff51afd7ed558ccdULL;
  x ^= x >> 33;
  return (size_t)x;
}

/// The current entry of `n`, or the free slot it would take; NULL with no table.
static struct walk_ent * walk_slot(const struct GMARK_CSS_Markup_Adapter * a, const Node * n) {
  if (!a->walk_cap) {
    return NULL;
  }
  size_t i = node_hash(n) & (a->walk_cap - 1);
  while (a->walks[i].epoch == a->epoch && a->walks[i].node != n) {
    i = (i + 1) & (a->walk_cap - 1);
  }
  return &a->walks[i];
}

static bool walk_get(const struct GMARK_CSS_Markup_Adapter * a, const Node * n, unsigned kind, uintptr_t * v) {
  const struct walk_ent * e = walk_slot(a, n);
  if (!e || e->epoch != a->epoch || !(e->known & (1u << kind))) {
    return false;
  }
  *v = e->v[kind];
  return true;
}

static bool walk_grow(struct GMARK_CSS_Markup_Adapter * a) {
  const size_t cap = a->walk_cap ? a->walk_cap * 2 : 64;
  if (cap > SIZE_MAX / sizeof *a->walks) {
    return false;
  }
  struct walk_ent * fresh = gmark_allocator_calloc(&a->alloc, cap, sizeof *fresh);
  if (!fresh) {
    return false;
  }
  for (size_t i = 0; i < a->walk_cap; i++) {
    if (a->walks[i].epoch == a->epoch) {
      size_t at = node_hash(a->walks[i].node) & (cap - 1);
      while (fresh[at].epoch == a->epoch) {
        at = (at + 1) & (cap - 1);
      }
      fresh[at] = a->walks[i];
    }
  }
  gmark_allocator_free(&a->alloc, a->walks);
  a->walks = fresh;
  a->walk_cap = cap;
  return true;
}

static void walk_put(struct GMARK_CSS_Markup_Adapter * a, Node * n, unsigned kind, uintptr_t v) {
  struct walk_ent * e = walk_slot(a, n);
  if (!e || e->epoch != a->epoch) {
    /* a new entry: the table is kept at most half full, and without room for it the answer is not kept */
    if ((a->walk_used + 1) * 2 > a->walk_cap) {
      if (!walk_grow(a)) {
        return;
      }
      e = walk_slot(a, n);
    }
    e->node = n;
    e->epoch = a->epoch;
    e->known = 0;
    a->walk_used++;
  }
  e->known |= 1u << kind;
  e->v[kind] = v;
}

/// Whether `n` itself decides the answer for what is at and below it, which it then puts in `v`.
typedef bool (*decide_fn)(struct GMARK_CSS_Markup_Adapter * a, Node * n, uintptr_t * v);

/// The parent, or the host of the shadow root that is the parent.
static Node * up_or_host(Node * n) {
  Node * p = gmark_tree_node_parent(n);
  Node * host = p ? gmark_tree_shadow_root_host(p) : NULL;
  return host ? host : p;
}

/// The answer of the nearest inclusive ancestor of `start` that decides it, 0 when none does.
static uintptr_t inherited(struct GMARK_CSS_Markup_Adapter * a, Node * start, unsigned kind, decide_fn decide) {
  caches_fresh(a);
  uintptr_t v = 0;
  if (walk_get(a, start, kind, &v)) {
    return v;
  }
  Node * stop = NULL;
  /* The language and the directionality of a shadow tree's elements are the host's where nothing inside says (HTML, "the lang and xml:lang attributes", "the directionality"). */
  const bool crosses = kind == W_LANG || kind == W_DIR;
  for (Node * n = start; is_el(n); n = crosses ? up_or_host(n) : gmark_tree_node_parent(n)) {
    a->steps++;
    if (walk_get(a, n, kind, &v) || decide(a, n, &v)) {
      stop = n;
      break;
    }
  }
  if (!stop) {
    v = 0;
  }
  for (Node * n = start; is_el(n); n = crosses ? up_or_host(n) : gmark_tree_node_parent(n)) {
    walk_put(a, n, kind, v);
    if (n == stop) {
      break;
    }
  }
  return v;
}

uint64_t css_markup_walk_steps(const GMARK_CSS_Markup_Adapter * a) {
  return a->steps;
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

/* The document order of two nodes: their depths and skip pointers (Myers's: as far as the two skips above did together, when those were equal) are made from the parents', so lifting one to
   another costs the logarithm of the depth, and the places among siblings are counted once. Without room to keep an answer it is worked out again, up one parent at a time. */

static uintptr_t depth_of(struct GMARK_CSS_Markup_Adapter * a, Node * n) {
  uintptr_t v = 0;
  if (walk_get(a, n, W_DEPTH, &v)) {
    return v;
  }
  for (Node * p = gmark_tree_node_parent(n); p; p = gmark_tree_node_parent(p)) {
    a->steps++;
    v++;
  }
  return v;
}

static Node * jump_of(struct GMARK_CSS_Markup_Adapter * a, Node * n) {
  uintptr_t v = 0;
  return walk_get(a, n, W_JUMP, &v) ? (Node *)v : gmark_tree_node_parent(n);
}

/// Keep the depth and the skip pointer of `n` and of each node above it that has none.
static void lineage(struct GMARK_CSS_Markup_Adapter * a, Node * n) {
  uintptr_t v = 0;
  size_t count = 0;
  for (Node * p = n; p && !walk_get(a, p, W_JUMP, &v); p = gmark_tree_node_parent(p)) {
    count++;
  }
  Node ** path = count ? gmark_allocator_malloc(&a->alloc, count * sizeof *path) : NULL;
  if (!path) {
    return;
  }
  Node * p = n;
  for (size_t i = 0; i < count; i++, p = gmark_tree_node_parent(p)) {
    path[i] = p;
  }
  for (size_t i = count; i-- > 0;) {
    Node * node = path[i];
    Node * up = gmark_tree_node_parent(node);
    a->steps++;
    if (!up) {
      walk_put(a, node, W_DEPTH, 0);
      walk_put(a, node, W_JUMP, (uintptr_t)node);
      continue;
    }
    uintptr_t depth = 0;
    if (!walk_get(a, up, W_DEPTH, &depth) || !walk_get(a, up, W_JUMP, &v)) {
      break;
    }
    Node * once = (Node *)v;
    Node * twice = once ? jump_of(a, once) : NULL;
    const bool far = twice && depth - depth_of(a, once) == depth_of(a, once) - depth_of(a, twice);
    walk_put(a, node, W_DEPTH, depth + 1);
    walk_put(a, node, W_JUMP, (uintptr_t)(far ? twice : up));
  }
  gmark_allocator_free(&a->alloc, (void *)path);
}

/// How many siblings come before `n`.
static uintptr_t place_of(struct GMARK_CSS_Markup_Adapter * a, Node * n) {
  uintptr_t v = 0;
  Node * from = n;
  while (!walk_get(a, from, W_PLACE, &v) && gmark_tree_node_previous_sibling(from)) {
    a->steps++;
    from = gmark_tree_node_previous_sibling(from);
  }
  if (!walk_get(a, from, W_PLACE, &v)) {
    v = 0;
  }
  walk_put(a, from, W_PLACE, v);
  while (from != n) {
    from = gmark_tree_node_next_sibling(from);
    walk_put(a, from, W_PLACE, ++v);
  }
  return v;
}

/// The document order of two elements of one tree: -1 when `ha` comes first, 1 when `hb` does, 0 for one element or two that are not in one tree. The deeper one is lifted to the depth of the other (an ancestor
/// comes before what is inside it), then both are lifted to a common parent, and the places of the two siblings under it tell them apart.
static int cb_compare_order(void * user, GMARK_CSS_Element_Handle ha, GMARK_CSS_Element_Handle hb) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  if (ha == hb) {
    return 0;
  }
  caches_fresh(a);
  lineage(a, ha);
  lineage(a, hb);
  Node * x = ha, * y = hb;
  const uintptr_t dx = depth_of(a, x), dy = depth_of(a, y);
  Node ** deeper = dx > dy ? &x : &y;
  const uintptr_t level = dx > dy ? dy : dx;
  for (uintptr_t d = dx > dy ? dx : dy; d > level; d = depth_of(a, *deeper)) {
    a->steps++;
    Node * far = jump_of(a, *deeper);
    *deeper = far && far != *deeper && depth_of(a, far) >= level ? far : gmark_tree_node_parent(*deeper);
  }
  if (x == y) {
    return dx > dy ? 1 : -1;   /* one is an ancestor of the other */
  }
  while (gmark_tree_node_parent(x) != gmark_tree_node_parent(y)) {
    a->steps++;
    Node * fx = jump_of(a, x), * fy = jump_of(a, y);
    if (fx && fy && fx != fy && depth_of(a, fx) == depth_of(a, fy)) {
      x = fx;
      y = fy;
    }
    else {
      x = gmark_tree_node_parent(x);
      y = gmark_tree_node_parent(y);
      if (!x || !y) {
        return 0;
      }
    }
  }
  if (!gmark_tree_node_parent(x)) {
    return 0;   /* two trees that do not meet have no order */
  }
  return place_of(a, x) < place_of(a, y) ? -1 : 1;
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

static GMARK_CSS_Element_Handle cb_flat_child(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_Element_Handle previous) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  Node * n = previous ? gmark_tree_flat_next_sibling(a->flat, previous) : gmark_tree_flat_first_child(a->flat, h);
  while (n && !is_el(n)) {
    n = gmark_tree_flat_next_sibling(a->flat, n);
  }
  return n;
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
  const Node * root = gmark_tree_node_containing_shadow_root(h);
  return root ? (const void *)root : (const void *)a->doc;
}

static GMARK_CSS_Element_Handle cb_inheritance_parent(void * user, GMARK_CSS_Element_Handle h) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  Node * p = gmark_tree_flat_parent(a->flat, h);
  return is_el(p) ? p : NULL;
}

static GMARK_CSS_Element_Handle cb_containing_host(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  return gmark_tree_shadow_root_host(gmark_tree_node_containing_shadow_root(h));
}

static const void * cb_shadow_scope(void * user, GMARK_CSS_Element_Handle h) {
  (void)user;
  return gmark_tree_element_shadow_root(h);
}

static GMARK_CSS_Element_Handle cb_assigned_slot(void * user, GMARK_CSS_Element_Handle h) {
  struct GMARK_CSS_Markup_Adapter * a = user;
  return gmark_tree_flat_assigned_slot(a->flat, h);
}

/* ---- parts (CSS Shadow Parts) -------------------------------------------------------------------------------------------- */

/// Whether the white-space-separated list has the token.
static bool list_has(const char * s, size_t n, const char * token, size_t length) {
  size_t i = 0;
  while (i < n) {
    while (i < n && class_space(s[i])) {
      i++;
    }
    size_t j = i;
    while (j < n && !class_space(s[j])) {
      j++;
    }
    if (j - i == length && length && memcmp(s + i, token, length) == 0) {
      return true;
    }
    i = j;
  }
  return false;
}

/// One side of a mapping of `exportparts`, trimmed; false unless it is one token.
static bool part_token(const char ** s, size_t * n) {
  while (*n && class_space(**s)) {
    ++*s;
    --*n;
  }
  while (*n && class_space((*s)[*n - 1])) {
    --*n;
  }
  for (size_t i = 0; i < *n; i++) {
    if (class_space((*s)[i])) {
      return false;
    }
  }
  return *n != 0;
}

#define PART_WORK 4096 /* mappings followed for one question: forwarding through several levels multiplies them */

/// Whether `element` is exposed as part `name` to the tree that holds `outer` (a host above the element, or NULL for the document's): its own `part` in the tree of `outer`'s shadow root,
/// else what the `exportparts` of the next host down forwards out under that name.
static bool part_at(Node * element, Node * outer, const char * name, size_t length, size_t * work) {
  Node * host = gmark_tree_shadow_root_host(gmark_tree_node_containing_shadow_root(element));
  if (host == outer) {
    GMARK_Tree_Attribute at;
    return attr(element, "part", &at) && list_has(at.value, at.value_length, name, length);
  }
  Node * next = host; /* the host that is in `outer`'s shadow tree */
  while (next && gmark_tree_shadow_root_host(gmark_tree_node_containing_shadow_root(next)) != outer) {
    next = gmark_tree_shadow_root_host(gmark_tree_node_containing_shadow_root(next));
  }
  GMARK_Tree_Attribute map;
  if (!next || !attr(next, "exportparts", &map)) {
    return false;
  }
  for (size_t i = 0; i < map.value_length && *work;) {
    size_t j = i;
    while (j < map.value_length && map.value[j] != ',') {
      j++;
    }
    const char * inner = map.value + i;
    size_t in = j - i;
    const char * colon = memchr(inner, ':', in);
    const char * as = inner;
    size_t an = in;
    if (colon) {
      as = colon + 1;
      an = (size_t)(inner + in - as);
      in = (size_t)(colon - inner);
    }
    else {
      an = in;
    }
    i = j + 1;
    if (!part_token(&inner, &in) || !part_token(&as, &an) || an != length || memcmp(as, name, length) != 0) {
      continue;
    }
    --*work;
    if (part_at(element, next, inner, in, work)) {
      return true;
    }
  }
  return false;
}

static bool cb_has_part(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_Element_Handle host, const GMARK_CSS_String * name) {
  (void)user;
  size_t work = PART_WORK;
  return host && part_at((Node *)h, (Node *)host, name->data, name->length, &work);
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

/// The first `legend` child of a `fieldset`, looked for once: a fieldset has many children and each may ask.
static Node * first_legend(struct GMARK_CSS_Markup_Adapter * a, Node * fieldset) {
  uintptr_t v = 0;
  if (walk_get(a, fieldset, W_LEGEND, &v)) {
    return (Node *)v;
  }
  Node * found = NULL;
  for (Node * c = gmark_tree_node_first_child(fieldset); c && !found; c = gmark_tree_node_next_sibling(c)) {
    a->steps++;
    if (is_el(c) && html_is(c, "legend")) {
      found = c;
    }
  }
  walk_put(a, fieldset, W_LEGEND, (uintptr_t)found);
  return found;
}

/// A disabled `fieldset` disables what is in it but not what is in its first `legend` child.
static bool decide_disabled(struct GMARK_CSS_Markup_Adapter * a, Node * n, uintptr_t * v) {
  Node * p = gmark_tree_node_parent(n);
  if (is_el(p) && html_is(p, "fieldset") && has_attr(p, "disabled") && first_legend(a, p) != n) {
    *v = 1;
    return true;
  }
  return false;
}

/// "Actually disabled" (the HTML Standard, 4.10.18.5): the attribute, a disabled `fieldset` ancestor outside its first `legend`, or (an `option`) a disabled `optgroup` parent.
static bool actually_disabled(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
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
  return inherited(a, el, W_DISABLED, decide_disabled) != 0;
}

static bool decide_editable(struct GMARK_CSS_Markup_Adapter * a, Node * n, uintptr_t * v) {
  (void)a;
  GMARK_Tree_Attribute at;
  if (attr(n, "contenteditable", &at)) {
    if (at.value_length == 0 || lc_eq(at.value, "true") || lc_eq(at.value, "plaintext-only")) {
      *v = 1;
      return true;
    }
    if (lc_eq(at.value, "false")) {
      *v = 0;
      return true;
    }
  }
  return false;
}

static bool contenteditable(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  return inherited(a, el, W_EDITABLE, decide_editable) != 0;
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

static bool decide_form(struct GMARK_CSS_Markup_Adapter * a, Node * n, uintptr_t * v) {
  (void)a;
  if (html_is(n, "form")) {
    *v = (uintptr_t)n;
    return true;
  }
  return false;
}

/// The form an element belongs to as far as the tree says (the nearest `form` ancestor; the `form` attribute is not followed), or NULL.
static Node * form_of(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  Node * p = gmark_tree_node_parent(el);
  return is_el(p) ? (Node *)inherited(a, p, W_FORM, decide_form) : NULL;
}

/// The next node of what `top` (a form, or the document) owns after `n`: a `form` inside it owns what is in itself, which is passed over.
static Node * next_owned(struct GMARK_CSS_Markup_Adapter * a, Node * top, Node * n) {
  a->steps++;
  return gmark_tree_node_next_in_order(top, n, n != top && is_el(n) && html_is(n, "form"));
}

/// `:default` for a button: it is the first submit button, in tree order, of its form. A form's is looked for once.
static bool default_button(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  Node * form = form_of(a, el);
  if (!form) {
    return false;
  }
  caches_fresh(a);
  uintptr_t v = 0;
  if (!walk_get(a, form, W_DEFAULT, &v)) {
    for (Node * n = next_owned(a, form, form); n && !v; n = next_owned(a, form, n)) {
      if (is_submit_button(n)) {
        v = (uintptr_t)n;
      }
    }
    walk_put(a, form, W_DEFAULT, v);
  }
  return (Node *)v == el;
}

static size_t radio_hash(const Node * top, const char * name, size_t length) {
  uint64_t h = node_hash(top);
  for (size_t i = 0; i < length; i++) {
    h = (h ^ (unsigned char)name[i]) * 0x100000001b3ULL;
  }
  return (size_t)h;
}

/// The current slot of a name, or the free one it would take; NULL with no table.
static struct radio_ent * radio_slot(const struct GMARK_CSS_Markup_Adapter * a, const Node * top, const char * name, size_t length) {
  if (!a->radio_cap) {
    return NULL;
  }
  size_t i = radio_hash(top, name, length) & (a->radio_cap - 1);
  for (;;) {
    struct radio_ent * e = &a->radios[i];
    if (e->epoch != a->epoch || (e->top == top && e->length == length && memcmp(e->name, name, length) == 0)) {
      return e;
    }
    i = (i + 1) & (a->radio_cap - 1);
  }
}

static bool radio_add(struct GMARK_CSS_Markup_Adapter * a, Node * top, const char * name, size_t length) {
  if ((a->radio_used + 1) * 2 > a->radio_cap) {
    const size_t cap = a->radio_cap ? a->radio_cap * 2 : 16;
    if (cap > SIZE_MAX / sizeof *a->radios) {
      return false;
    }
    struct radio_ent * fresh = gmark_allocator_calloc(&a->alloc, cap, sizeof *fresh);
    if (!fresh) {
      return false;
    }
    struct radio_ent * old = a->radios;
    const size_t ocap = a->radio_cap;
    a->radios = fresh;
    a->radio_cap = cap;
    for (size_t i = 0; i < ocap; i++) {
      if (old[i].epoch == a->epoch) {
        *radio_slot(a, old[i].top, old[i].name, old[i].length) = old[i];
      }
    }
    gmark_allocator_free(&a->alloc, old);
  }
  struct radio_ent * e = radio_slot(a, top, name, length);
  if (e->epoch != a->epoch) {
    *e = (struct radio_ent){top, name, length, a->epoch};
    a->radio_used++;
  }
  return true;
}

/// `:indeterminate` for a radio button: no radio button of its group (same name, same form or none) is checked. A radio with no name is a group of its own. What a form (or the document,
/// for the radios in none) owns is read once, keeping the names that are checked.
static bool radio_group_unchecked(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  GMARK_Tree_Attribute nm;
  if (has_attr(el, "checked")) {
    return false;
  }
  if (!attr(el, "name", &nm) || nm.value_length == 0) {
    return true;
  }
  Node * form = form_of(a, el);
  Node * top = form ? form : gmark_tree_document_root(a->doc);
  caches_fresh(a);
  uintptr_t scanned = 0;
  if (walk_get(a, top, W_RADIOS, &scanned) && scanned) {
    const struct radio_ent * e = radio_slot(a, top, nm.value, nm.value_length);
    return !e || e->epoch != a->epoch;
  }
  bool checked = false, kept = true;
  for (Node * n = next_owned(a, top, top); n; n = next_owned(a, top, n)) {
    GMARK_Tree_Attribute o;
    if (is_el(n) && html_is(n, "input") && strcmp(input_type(n), "radio") == 0 && has_attr(n, "checked") && attr(n, "name", &o) && o.value_length) {
      checked = checked || (o.value_length == nm.value_length && memcmp(o.value, nm.value, nm.value_length) == 0);
      kept = kept && radio_add(a, top, o.value, o.value_length);
    }
  }
  walk_put(a, top, W_RADIOS, kept);
  return !checked;
}

/* "Find flattened slottables" is not empty (CSS Scoping, `:has-slotted`): for a slot in a shadow tree, its assigned nodes, a slot among them counting by its own, which are its assigned
   nodes or, with none, its fallback. The slot asked about does not count its own fallback: both browsers leave it unmatched ("the fallback content is not being displayed"). */
static bool slot_has_flattened(struct GMARK_CSS_Markup_Adapter * a, Node * slot, bool fallback) {
  Node * n = gmark_tree_flat_first_assigned(a->flat, slot);
  const bool assigned = n != NULL;
  if (!assigned && fallback) {
    n = gmark_tree_node_first_child(slot);
  }
  for (; n; n = assigned ? gmark_tree_flat_next_assigned(a->flat, n) : gmark_tree_node_next_sibling(n)) {
    const GMARK_Tree_Kind k = gmark_tree_node_kind(n);
    if (k != GMARK_TREE_KIND_ELEMENT && k != GMARK_TREE_KIND_TEXT && k != GMARK_TREE_KIND_CDATA) {
      continue;
    }
    if (k != GMARK_TREE_KIND_ELEMENT || !html_is(n, "slot") || !gmark_tree_node_containing_shadow_root(n) || slot_has_flattened(a, n, true)) {
      return true;
    }
  }
  return false;
}

static uint64_t derive_state(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  uint64_t st = 0;
  const char * local = gmark_tree_element_local_name(el);
  if (!local) {
    return 0;   /* not an element: it has no state */
  }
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
      st |= actually_disabled(a, el) ? GMARK_CSS_STATE_DISABLED : GMARK_CSS_STATE_ENABLED;
    }
    const bool requirable = (input && !(strcmp(type, "hidden") == 0 || strcmp(type, "range") == 0 || strcmp(type, "color") == 0 || strcmp(type, "submit") == 0 ||
                                 strcmp(type, "image") == 0 || strcmp(type, "reset") == 0 || strcmp(type, "button") == 0)) ||
        strcmp(local, "select") == 0 || strcmp(local, "textarea") == 0;
    if (requirable) {
      st |= has_attr(el, "required") ? GMARK_CSS_STATE_REQUIRED : GMARK_CSS_STATE_OPTIONAL;
    }
    bool rw = false;
    if ((input && text_like(type)) || strcmp(local, "textarea") == 0) {
      rw = !has_attr(el, "readonly") && !(can_be_disabled(el) && actually_disabled(a, el));
    }
    else if (contenteditable(a, el)) {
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
  else if (strcmp(local, "a") == 0 && in_ns(el, GMARK_TREE_NS_MATHML)) {
    /* MathML Core, "Linking <a>": `href` alone, with no namespace, and on no other element (MathML 3 let every element have one) */
    if (has_attr(el, "href")) {
      st |= GMARK_CSS_STATE_LINK;
    }
  }
  if (html_is(el, "slot") && gmark_tree_node_containing_shadow_root(el) && slot_has_flattened(a, el, false)) {
    st |= GMARK_CSS_STATE_HAS_SLOTTED;
  }
  if ((st & GMARK_CSS_STATE_LINK) && a->opt.visited && a->opt.visited(a->opt.user, el)) {
    st = (st & ~(uint64_t)GMARK_CSS_STATE_LINK) | GMARK_CSS_STATE_VISITED;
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

static bool decide_lang(struct GMARK_CSS_Markup_Adapter * a, Node * n, uintptr_t * v) {
  (void)a;
  GMARK_Tree_Attribute at;
  if (attr(n, "lang", &at) || gmark_tree_element_get_attribute(n, GMARK_TREE_NS_XML, "lang", &at)) {
    *v = (uintptr_t)n;
    return true;
  }
  return false;
}

static bool cb_lang(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_String * out) {
  Node * p = (Node *)inherited(user, (Node *)h, W_LANG, decide_lang);
  GMARK_Tree_Attribute a;
  if (!p || !(attr(p, "lang", &a) || gmark_tree_element_get_attribute(p, GMARK_TREE_NS_XML, "lang", &a))) {
    return false;
  }
  out->data = a.value;
  out->length = a.value_length;
  return true;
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
static int strong_below(struct GMARK_CSS_Markup_Adapter * a, Node * el) {
  Node * n = el;
  bool descend = true;
  for (;;) {
    n = gmark_tree_node_next_in_order(el, n, !descend);
    if (!n) {
      return -1;
    }
    a->steps++;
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
/// the parent's text once for each child.
static int auto_dir(struct GMARK_CSS_Markup_Adapter * a, Node * p, bool input_value) {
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
    strong = strong_below(a, p);
  }
  return strong == 1;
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
static bool decide_direction(struct GMARK_CSS_Markup_Adapter * a, Node * p, uintptr_t * v) {
  if (!in_ns(p, NS_HTML)) {
    return false;
  }
  GMARK_Tree_Attribute d;
  const bool has = attr(p, "dir", &d);
  if (has && lc_eq(d.value, "ltr")) {
    *v = 0;
    return true;
  }
  if (has && lc_eq(d.value, "rtl")) {
    *v = 1;
    return true;
  }
  const bool is_auto = has && lc_eq(d.value, "auto");
  if (is_auto || strcmp(gmark_tree_element_local_name(p), "bdi") == 0) {
    *v = (uintptr_t)auto_dir(a, p, is_auto && input_takes_auto(p));
    return true;
  }
  if (input_takes_auto(p)) {
    GMARK_Tree_Attribute t;
    if (attr(p, "type", &t) && lc_eq(t.value, "tel")) {
      *v = 0;
      return true;
    }
  }
  return false;
}

static GMARK_CSS_Direction cb_direction(void * user, GMARK_CSS_Element_Handle h) {
  /* kept for every element on the way, so an `auto` parent's text is read once and not once for each child */
  return inherited(user, (Node *)h, W_DIR, decide_direction) ? GMARK_CSS_DIRECTION_RTL : GMARK_CSS_DIRECTION_LTR;
}

/* ---- the adapter ---------------------------------------------------------------------------------------------------- */

/* The first `base` element with an `href`, in tree order (HTML, "document base URL"), or NULL. */
static Node * first_base(const GMARK_Tree_Document * doc) {
  Node * root = gmark_tree_document_element(doc);
  for (Node * n = root; n;) {
    if (is_el(n) && html_is(n, "base") && has_attr(n, "href")) {
      return n;
    }
    Node * next = gmark_tree_node_first_child(n);
    while (!next && n != root) {
      next = gmark_tree_node_next_sibling(n);
      if (!next) {
        n = gmark_tree_node_parent(n);
      }
    }
    n = next;
  }
  return NULL;
}

static bool cb_document_base_url(void * user, GMARK_CSS_Element_Handle h, GMARK_CSS_String * out) {
  (void)h;
  struct GMARK_CSS_Markup_Adapter * a = user;
  gurl_url_free(a->base_url);
  a->base_url = NULL;
  const char * document = a->opt.document_url;
  GURL_Url * fallback = NULL;
  if (document) {
    (void)gurl_url_parse_with_allocator(document, strlen(document), NULL, NULL, &a->alloc, &fallback);
  }
  Node * base = first_base(a->doc);
  GMARK_Tree_Attribute href;
  if (base && attr(base, "href", &href)) {
    /* HTML, "set the frozen base URL": the document's where the href does not parse or is a data: or javascript: URL */
    GURL_Url * u = NULL;
    (void)gurl_url_parse_with_allocator(href.value, href.value_length, fallback, NULL, &a->alloc, &u);
    if (u && strcmp(gurl_url_scheme(u), "data") != 0 && strcmp(gurl_url_scheme(u), "javascript") != 0) {
      gurl_url_free(fallback);
      fallback = u;
    }
    else {
      gurl_url_free(u);
    }
  }
  if (!fallback) {
    return false; /* (also when memory ran out: relative links then match no `:link-to()`) */
  }
  a->base_url = fallback;
  out->data = gurl_url_href(fallback);
  out->length = strlen(out->data);
  return true;
}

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
  a->stamp = document->stamp_clock;
  a->epoch = 1; /* a zeroed slot is of no epoch */
  if (!walk_grow(a)) { /* made here, where a failure can be said: what is grown later is done without if there is no memory for it */
    gmark_allocator_free(&alloc, a);
    return GMARK_CSS_E_OOM;
  }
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
  i->inheritance_parent = cb_inheritance_parent;
  i->containing_host = cb_containing_host;
  i->shadow_scope = cb_shadow_scope;
  i->assigned_slot = cb_assigned_slot;
  i->has_part = cb_has_part;
  i->custom_state = cb_no_state;
  i->column_cell = cb_no_column;
  i->flat_child = cb_flat_child;
  i->backing_state = cb_backing_state;
  i->pseudo_state = cb_pseudo_state;
  i->document_base_url = cb_document_base_url;
  if (gmark_tree_flat_new(document, &a->flat) != GMARK_TREE_OK) {
    gmark_allocator_free(&alloc, a->walks);
    gmark_allocator_free(&alloc, a);
    return GMARK_CSS_E_OOM;
  }
  *out = a;
  return GMARK_CSS_OK;
}

void gmark_css_markup_adapter_free(GMARK_CSS_Markup_Adapter * a) {
  if (!a) {
    return;
  }
  GMARK_Allocator al = a->alloc;
  gmark_tree_flat_free(a->flat);
  gurl_url_free(a->base_url);
  gmark_allocator_free(&al, a->walks);
  gmark_allocator_free(&al, a->radios);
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
    o.visited = a->opt.visited ? GMARK_CSS_VISITED_RESTRICTED : GMARK_CSS_VISITED_NEVER;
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

/* one identifier of a `content`: ASCII letters, digits, `-`, `_` and bytes above ASCII, not starting a number */
static bool scheme_ident(const char * s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const unsigned char c = (unsigned char)s[i];
    if (!(c >= 0x80 || c == '-' || c == '_' || (c >= '0' && c <= '9') || (css_sel_lower(c) >= 'a' && css_sel_lower(c) <= 'z'))) {
      return false;
    }
  }
  return n && !(s[0] >= '0' && s[0] <= '9') && !(s[0] == '-' && (n == 1 || (s[1] >= '0' && s[1] <= '9')));
}

static bool word_eq(const char * s, size_t n, const char * word) {
  if (n != strlen(word)) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    if (css_sel_lower((unsigned char)s[i]) != (unsigned char)word[i]) {
      return false;
    }
  }
  return true;
}

/* `normal | [ light | dark | <custom-ident> ]+ && only?`: false when `text` is not one */
static bool parse_schemes(const char * text, GMARK_CSS_Page_Color_Schemes * out, bool * out_only) {
  static const char * const NOT_CUSTOM[] = {"inherit", "initial", "unset", "revert", "revert-layer", "revert-rule", "default"};
  bool light = false, dark = false, dark_first = false, normal = false, only = false, only_closed = false;
  size_t words = 0;
  for (const char * p = text; *p;) {
    if (strchr(" \t\n\r\f", *p)) {
      p++;
      continue;
    }
    const size_t n = strcspn(p, " \t\n\r\f");
    if (!scheme_ident(p, n) || only_closed) {
      return false;
    }
    for (size_t i = 0; i < sizeof NOT_CUSTOM / sizeof NOT_CUSTOM[0]; i++) {
      if (word_eq(p, n, NOT_CUSTOM[i])) {
        return false;
      }
    }
    if (word_eq(p, n, "only")) {
      if (only) {
        return false;
      }
      only = true;
      only_closed = words > 0; /* `only` after the list ends it */
    }
    else {
      normal = normal || word_eq(p, n, "normal");
      light = light || word_eq(p, n, "light");
      if (word_eq(p, n, "dark")) {
        dark_first = dark_first || !light;
        dark = true;
      }
      words++;
    }
    p += n;
  }
  if (!words || (normal && (words > 1 || only))) {
    return false;
  }
  *out = light && dark ? (dark_first ? GMARK_CSS_PAGE_SCHEMES_DARK_LIGHT : GMARK_CSS_PAGE_SCHEMES_LIGHT_DARK)
      : dark ? GMARK_CSS_PAGE_SCHEMES_DARK : light ? GMARK_CSS_PAGE_SCHEMES_LIGHT : GMARK_CSS_PAGE_SCHEMES_NONE;
  *out_only = only;
  return true;
}

/* what the page's meta says, and whether it says `only` */
static GMARK_CSS_Page_Color_Schemes meta_schemes(const GMARK_CSS_Markup_Adapter * a, bool * only) {
  /* HTML: the first `meta` in tree order, in the document tree, named `color-scheme`, whose `content` parses */
  Node * const top = a ? gmark_tree_document_root(a->doc) : NULL;
  for (Node * n = top; n;) {
    GMARK_Tree_Attribute name, content;
    GMARK_CSS_Page_Color_Schemes out = GMARK_CSS_PAGE_SCHEMES_NONE;
    if (is_el(n) && html_is(n, "meta") && attr(n, "name", &name) && lc_eq(name.value, "color-scheme") && attr(n, "content", &content) &&
        parse_schemes(content.value, &out, only)) {
      return out;
    }
    Node * next = gmark_tree_node_first_child(n);
    while (!next && n && n != top) {
      next = gmark_tree_node_next_sibling(n);
      n = gmark_tree_node_parent(n);
    }
    n = next;
  }
  return GMARK_CSS_PAGE_SCHEMES_NONE;
}

GMARK_CSS_Page_Color_Schemes gmark_css_markup_page_color_schemes(const GMARK_CSS_Markup_Adapter * a) {
  bool only = false;
  return meta_schemes(a, &only);
}

bool gmark_css_markup_page_color_schemes_only(const GMARK_CSS_Markup_Adapter * a) {
  bool only = false;
  meta_schemes(a, &only);
  return only;
}

GMARK_CSS_Element_Handle gmark_css_markup_handle(const GMARK_Tree_Node * element) {
  return element;
}
