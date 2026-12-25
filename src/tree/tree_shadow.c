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
 * @brief Shadow roots, slot assignment and the flat tree (DOM, "shadow tree"; CSS Scoping, "flat tree").
 *
 * A shadow root is a fragment in the element's content pointer, as a template's content is: no element is
 * both (`template` may not be a host). So everything that frees, moves, measures or checks a template's
 * content does the same for a shadow root.
 */

#include "tree_internal.h"

#include <stdlib.h>
#include <string.h>

typedef GMARK_Tree_Node node_t;

static bool is_shadow(const node_t * n) {
  return n && (n->flags & MARKUP_F_SHADOW) != 0;
}

static bool valid_custom_name(const char * s) {
  static const char * const reserved[] = {"annotation-xml", "color-profile", "font-face", "font-face-src", "font-face-uri",
      "font-face-format", "font-face-name", "missing-glyph"};
  if (!(s[0] >= 'a' && s[0] <= 'z') || !strchr(s, '-')) {
    return false;
  }
  for (const char * p = s; *p; p++) {
    const unsigned char c = (unsigned char)*p;
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c >= 0x80)) {
      return false;
    }
  }
  for (size_t i = 0; i < sizeof reserved / sizeof reserved[0]; i++) {
    if (strcmp(s, reserved[i]) == 0) {
      return false;
    }
  }
  return true;
}

static bool may_host(const node_t * element) {
  static const char * const names[] = {"article", "aside", "blockquote", "body", "div", "footer", "h1", "h2", "h3", "h4", "h5", "h6",
      "header", "main", "nav", "p", "section", "span"};
  const char * ns = gmark_tree_element_namespace(element);
  if (!ns || strcmp(ns, GMARK_TREE_NS_HTML) != 0) {
    return false;
  }
  const char * local = gmark_tree_element_local_name(element);
  for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
    if (strcmp(local, names[i]) == 0) {
      return true;
    }
  }
  return valid_custom_name(local);
}

GMARK_Tree_Status gmark_tree_element_attach_shadow(GMARK_Tree_Node * element, const GMARK_Tree_Shadow_Options * options,
    GMARK_Tree_Node ** out) {
  GMARK_Tree_Shadow_Options o;
  memset(&o, 0, sizeof o);
  if (options) {
    o = *options;
  }
  if (!element || element->kind != GMARK_TREE_KIND_ELEMENT || (unsigned)o.mode > (unsigned)GMARK_TREE_SHADOW_CLOSED) {
    return GMARK_TREE_E_INVALID;
  }
  if (!may_host(element) || markup_element_of(element)->content) {
    return GMARK_TREE_E_STATE;
  }
  /* The root is one level below its host, as a child would be. */
  const size_t max_depth = element->doc->options.max_depth;
  if (max_depth != 0) {
    size_t depth = 1;
    for (const node_t * n = element; n->parent && depth <= max_depth; n = n->parent) {
      depth++;
    }
    if (depth > max_depth) {
      return GMARK_TREE_E_LIMIT;
    }
  }
  node_t * fragment = NULL;
  const GMARK_Tree_Status status = gmark_tree_create_fragment(element->doc, &fragment);
  if (status != GMARK_TREE_OK) {
    return status;
  }
  fragment->flags = (uint8_t)(fragment->flags | MARKUP_F_SHADOW);
  fragment->shadow_options = (uint8_t)((o.mode == GMARK_TREE_SHADOW_CLOSED ? MARKUP_SHADOW_CLOSED : 0) |
      (o.delegates_focus ? MARKUP_SHADOW_DELEGATES_FOCUS : 0) | (o.clonable ? MARKUP_SHADOW_CLONABLE : 0) |
      (o.serializable ? MARKUP_SHADOW_SERIALIZABLE : 0) | (o.declarative ? MARKUP_SHADOW_DECLARATIVE : 0));
  markup_set_content_unchecked(element, fragment);
  markup_validation_invalidate(element->doc);
  if (out) {
    *out = fragment;
  }
  return GMARK_TREE_OK;
}

GMARK_Tree_Node * gmark_tree_element_shadow_root(const GMARK_Tree_Node * element) {
  if (!element || element->kind != GMARK_TREE_KIND_ELEMENT) {
    return NULL;
  }
  node_t * content = markup_element_of_const(element)->content;
  return is_shadow(content) ? content : NULL;
}

GMARK_Tree_Node * gmark_tree_shadow_root_host(const GMARK_Tree_Node * root) {
  return is_shadow(root) ? root->parent : NULL;
}

bool gmark_tree_shadow_root_options(const GMARK_Tree_Node * root, GMARK_Tree_Shadow_Options * out) {
  if (!is_shadow(root) || !out) {
    return false;
  }
  memset(out, 0, sizeof *out);
  out->mode = (root->shadow_options & MARKUP_SHADOW_CLOSED) ? GMARK_TREE_SHADOW_CLOSED : GMARK_TREE_SHADOW_OPEN;
  out->delegates_focus = (root->shadow_options & MARKUP_SHADOW_DELEGATES_FOCUS) != 0;
  out->clonable = (root->shadow_options & MARKUP_SHADOW_CLONABLE) != 0;
  out->serializable = (root->shadow_options & MARKUP_SHADOW_SERIALIZABLE) != 0;
  out->declarative = (root->shadow_options & MARKUP_SHADOW_DECLARATIVE) != 0;
  return true;
}

GMARK_Tree_Node * gmark_tree_node_containing_shadow_root(const GMARK_Tree_Node * node) {
  if (!node || !node->doc->shadow_roots) {
    return NULL;
  }
  const node_t * n = node;
  while (!(n->flags & MARKUP_F_CONTENT) && n->parent) {
    n = n->parent;
  }
  /* a template's content ends the climb too: its tree is its own */
  return is_shadow(n) ? (node_t *)(uintptr_t)n : NULL;
}

/* ---- slots ---------------------------------------------------------------------------------------------------------- */

static bool is_slot(const node_t * n) {
  return n && n->kind == GMARK_TREE_KIND_ELEMENT && gmark_tree_element_is(n, GMARK_TREE_NS_HTML, "slot");
}

static bool slottable(const node_t * n) {
  return n->kind == GMARK_TREE_KIND_ELEMENT || n->kind == GMARK_TREE_KIND_TEXT || n->kind == GMARK_TREE_KIND_CDATA;
}

/* The name a slot has, or the one a slottable asks for: "" without the attribute, and for text. */
static const char * name_of(const node_t * n, const char * attribute, size_t * length) {
  GMARK_Tree_Attribute a;
  if (n->kind == GMARK_TREE_KIND_ELEMENT && gmark_tree_element_get_attribute(n, NULL, attribute, &a)) {
    *length = a.value_length;
    return a.value;
  }
  *length = 0;
  return "";
}

static int name_compare(const char * a, size_t an, const char * b, size_t bn) {
  const size_t n = an < bn ? an : bn;
  const int c = n ? memcmp(a, b, n) : 0;
  return c ? c : an < bn ? -1 : an > bn ? 1 : 0;
}

/* The next slot element of the tree under `root`, in tree order, after `n`. */
static node_t * next_slot(const node_t * root, const node_t * n) {
  for (;;) {
    if (n->first_child) {
      n = n->first_child;
    }
    else {
      while (n != root && !n->next) {
        n = n->parent;
      }
      if (n == root) {
        return NULL;
      }
      n = n->next;
    }
    if (is_slot(n)) {
      return (node_t *)(uintptr_t)n;
    }
  }
}

/* DOM "find a slot", by search: the first slot of the host's shadow tree with the name. */
static node_t * find_slot(const node_t * root, const node_t * node) {
  size_t n = 0;
  const char * name = name_of(node, "slot", &n);
  for (node_t * s = next_slot(root, root); s; s = next_slot(root, s)) {
    size_t sn = 0;
    const char * sname = name_of(s, "name", &sn);
    if (name_compare(sname, sn, name, n) == 0) {
      return s;
    }
  }
  return NULL;
}

struct flat_entry {
  const node_t * node; /* NULL: free */
  node_t * slot;       /* a host's child: its slot */
  node_t * next;       /* and the next node of that slot */
  node_t * first;      /* a slot: its first assigned node */
  node_t * last;       /* and its last, while the list is made */
  bool built;          /* a host: its children are assigned */
};

struct GMARK_Tree_Flat {
  const struct GMARK_Tree_Document * doc;
  struct flat_entry * table;
  size_t capacity; /* a power of two, or 0 */
  size_t used;
  uint64_t generation;
};

struct slot_name {
  const char * name;
  size_t length;
  size_t order;
  node_t * slot;
};

static int slot_compare(const void * pa, const void * pb) {
  const struct slot_name * a = pa, * b = pb;
  const int c = name_compare(a->name, a->length, b->name, b->length);
  return c ? c : a->order < b->order ? -1 : a->order > b->order;
}

static size_t pointer_hash(const void * p) {
  uint64_t x = (uint64_t)(uintptr_t)p;
  x ^= x >> 33;
  x *= 0xff51afd7ed558ccdULL;
  x ^= x >> 33;
  return (size_t)x;
}

static struct flat_entry * entry_at(const GMARK_Tree_Flat * f, const node_t * node) {
  size_t i = pointer_hash(node) & (f->capacity - 1);
  while (f->table[i].node && f->table[i].node != node) {
    i = (i + 1) & (f->capacity - 1);
  }
  return &f->table[i];
}

/* Room for `more` entries, at most half full. */
static bool reserve(GMARK_Tree_Flat * f, size_t more) {
  if (f->capacity && f->used + more <= f->capacity / 2) {
    return true;
  }
  size_t cap = f->capacity ? f->capacity : 64;
  while (cap / 2 < f->used + more) {
    if (cap > SIZE_MAX / 2 / sizeof *f->table) {
      return false;
    }
    cap *= 2;
  }
  struct flat_entry * table = gmark_allocator_calloc(&f->doc->allocator, cap, sizeof *table);
  if (!table) {
    return false;
  }
  GMARK_Tree_Flat grown = *f;
  grown.table = table;
  grown.capacity = cap;
  for (size_t i = 0; i < f->capacity; i++) {
    if (f->table[i].node) {
      *entry_at(&grown, f->table[i].node) = f->table[i];
    }
  }
  gmark_allocator_free(&f->doc->allocator, f->table);
  *f = grown;
  return true;
}

static struct flat_entry * entry_add(GMARK_Tree_Flat * f, const node_t * node) {
  struct flat_entry * e = entry_at(f, node);
  if (!e->node) {
    e->node = node;
    f->used++;
  }
  return e;
}

/* Assign every child of `host`. false: no memory, and nothing of the host is remembered. */
static bool build(GMARK_Tree_Flat * f, const node_t * host, const node_t * root) {
  if (f->generation != f->doc->generation) {
    if (f->table) {
      memset(f->table, 0, f->capacity * sizeof *f->table);
    }
    f->used = 0;
    f->generation = f->doc->generation;
  }
  if (f->capacity && entry_at(f, host)->built) {
    return true;
  }
  size_t slots = 0, children = 0;
  for (node_t * s = next_slot(root, root); s; s = next_slot(root, s)) {
    slots++;
  }
  for (const node_t * c = host->first_child; c; c = c->next) {
    children++;
  }
  if (!reserve(f, slots + children + 1)) {
    return false;
  }
  struct slot_name * names = NULL;
  if (slots) {
    names = gmark_allocator_malloc(&f->doc->allocator, slots * sizeof *names);
    if (!names) {
      return false;
    }
    size_t i = 0;
    for (node_t * s = next_slot(root, root); s; s = next_slot(root, s), i++) {
      names[i].name = name_of(s, "name", &names[i].length);
      names[i].order = i;
      names[i].slot = s;
    }
    qsort(names, slots, sizeof *names, slot_compare);
  }
  for (node_t * c = host->first_child; c && slots; c = c->next) {
    if (!slottable(c)) {
      continue;
    }
    size_t n = 0;
    const char * name = name_of(c, "slot", &n);
    size_t lo = 0, hi = slots;
    while (lo < hi) { /* the first of the name: the earliest slot in tree order */
      const size_t mid = lo + (hi - lo) / 2;
      if (name_compare(names[mid].name, names[mid].length, name, n) < 0) {
        lo = mid + 1;
      }
      else {
        hi = mid;
      }
    }
    if (lo == slots || name_compare(names[lo].name, names[lo].length, name, n) != 0) {
      continue;
    }
    node_t * slot = names[lo].slot;
    entry_add(f, c)->slot = slot;
    struct flat_entry * se = entry_add(f, slot);
    if (se->last) {
      entry_at(f, se->last)->next = c;
    }
    else {
      se->first = c;
    }
    se->last = c;
  }
  gmark_allocator_free(&f->doc->allocator, names);
  entry_add(f, host)->built = true;
  return true;
}

GMARK_Tree_Status gmark_tree_flat_new(const GMARK_Tree_Document * doc, GMARK_Tree_Flat ** out) {
  if (!doc || !out) {
    return GMARK_TREE_E_INVALID;
  }
  GMARK_Tree_Flat * f = gmark_allocator_calloc(&doc->allocator, 1, sizeof *f);
  if (!f) {
    return GMARK_TREE_E_OOM;
  }
  f->doc = doc;
  f->generation = doc->generation;
  *out = f;
  return GMARK_TREE_OK;
}

void gmark_tree_flat_free(GMARK_Tree_Flat * flat) {
  if (flat) {
    const struct GMARK_Tree_Document * doc = flat->doc;
    gmark_allocator_free(&doc->allocator, flat->table);
    gmark_allocator_free(&doc->allocator, flat);
  }
}

/* The shadow root of the node's parent, when the parent is a host. */
static node_t * parent_shadow(const node_t * node) {
  const node_t * p = node->parent;
  return p && !(node->flags & MARKUP_F_CONTENT) ? gmark_tree_element_shadow_root(p) : NULL;
}

GMARK_Tree_Node * gmark_tree_flat_assigned_slot(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node) {
  if (!flat || !node || node->doc != flat->doc || !flat->doc->shadow_roots || !slottable(node)) {
    return NULL;
  }
  const node_t * root = parent_shadow(node);
  if (!root) {
    return NULL;
  }
  if (!build(flat, node->parent, root)) {
    return find_slot(root, node);
  }
  const struct flat_entry * e = entry_at(flat, node);
  return e->node ? e->slot : NULL;
}

GMARK_Tree_Node * gmark_tree_flat_first_assigned(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * slot) {
  if (!flat || !slot || slot->doc != flat->doc || !is_slot(slot)) {
    return NULL;
  }
  const node_t * root = gmark_tree_node_containing_shadow_root(slot);
  if (!root) {
    return NULL;
  }
  const node_t * host = root->parent;
  if (!build(flat, host, root)) {
    for (node_t * c = host->first_child; c; c = c->next) {
      if (slottable(c) && find_slot(root, c) == slot) {
        return c;
      }
    }
    return NULL;
  }
  const struct flat_entry * e = entry_at(flat, slot);
  return e->node ? e->first : NULL;
}

GMARK_Tree_Node * gmark_tree_flat_next_assigned(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node) {
  const node_t * slot = gmark_tree_flat_assigned_slot(flat, node);
  if (!slot) {
    return NULL;
  }
  const node_t * root = parent_shadow(node);
  if (!build(flat, node->parent, root)) {
    for (node_t * c = node->next; c; c = c->next) {
      if (slottable(c) && find_slot(root, c) == slot) {
        return c;
      }
    }
    return NULL;
  }
  return entry_at(flat, node)->next;
}

GMARK_Tree_Node * gmark_tree_flat_parent(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node) {
  if (!flat || !node || (node->flags & MARKUP_F_CONTENT) || !node->parent) {
    return NULL;
  }
  node_t * p = node->parent;
  if (is_shadow(p)) {
    return p->parent;
  }
  if (p->kind != GMARK_TREE_KIND_ELEMENT) {
    return NULL;
  }
  if (flat->doc->shadow_roots) {
    if (gmark_tree_element_shadow_root(p)) {
      return gmark_tree_flat_assigned_slot(flat, node);
    }
    if (gmark_tree_flat_first_assigned(flat, p)) {
      return NULL;
    }
  }
  return p;
}

GMARK_Tree_Node * gmark_tree_flat_first_child(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node) {
  if (!flat || !node) {
    return NULL;
  }
  if (flat->doc->shadow_roots) {
    const node_t * root = gmark_tree_element_shadow_root(node);
    if (root) {
      return root->first_child;
    }
    node_t * assigned = gmark_tree_flat_first_assigned(flat, node);
    if (assigned) {
      return assigned;
    }
  }
  return node->first_child;
}

GMARK_Tree_Node * gmark_tree_flat_next_sibling(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node) {
  if (!flat || !node) {
    return NULL;
  }
  if (flat->doc->shadow_roots && node->parent) {
    if (parent_shadow(node)) {
      return gmark_tree_flat_next_assigned(flat, node);
    }
    if (gmark_tree_flat_first_assigned(flat, node->parent)) {
      return NULL;
    }
  }
  return gmark_tree_node_next_sibling(node);
}
