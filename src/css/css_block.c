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
 * The declaration block (css_shorthand.h): an ordered list of declarations, shorthands expanded into longhands, and CSSOM's serialization of it.
 */

#include <stdlib.h>
#include <string.h>

#include "css_shorthand_internal.h"

#define DEFAULT_MAX_DECLARATIONS ((size_t)1 << 20)
#define LIMIT_MAX_DECLARATIONS ((size_t)1 << 28)
#define DEFAULT_MAX_OUTPUT ((size_t)64 << 20)

GMARK_CSS_Declaration_Options gmark_css_declaration_options_default(void) {
  GMARK_CSS_Declaration_Options o;
  memset(&o, 0, sizeof o);
  o.max_declarations = DEFAULT_MAX_DECLARATIONS;
  o.max_output_bytes = DEFAULT_MAX_OUTPUT;
  return o;
}

const GMARK_CSS_Registry * css_block_registry(const GMARK_CSS_Declaration_Block * block) {
  return block ? block->registry : NULL;
}

GMARK_CSS_Status gmark_css_block_new(const GMARK_CSS_Registry * registry, const GMARK_CSS_Declaration_Options * options,
    GMARK_CSS_Declaration_Block ** out) {
  if (!registry || !out) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Declaration_Options o = options ? *options : gmark_css_declaration_options_default();
  if (o.max_declarations == 0) {
    o.max_declarations = DEFAULT_MAX_DECLARATIONS;
  }
  if (o.max_declarations > LIMIT_MAX_DECLARATIONS) {
    o.max_declarations = LIMIT_MAX_DECLARATIONS;
  }
  if (o.max_output_bytes == 0) {
    o.max_output_bytes = DEFAULT_MAX_OUTPUT;
  }
  const GMARK_Allocator * al = o.allocator ? o.allocator : css_registry_allocator(registry);
  GMARK_Allocator a = *al;
  GMARK_CSS_Declaration_Block * b = gmark_allocator_calloc(&a, 1, sizeof *b);
  if (!b) {
    return GMARK_CSS_E_OOM;
  }
  b->registry = registry;
  b->alloc = a;
  b->options = o;
  b->options.allocator = NULL;
  *out = b;
  return GMARK_CSS_OK;
}

void gmark_css_block_free(GMARK_CSS_Declaration_Block * block) {
  if (!block) {
    return;
  }
  GMARK_Allocator a = block->alloc;
  for (size_t i = 0; i < block->count; i++) {
    gmark_css_value_set_free(block->items[i].set);
    gmark_allocator_free(&a, block->items[i].custom_name);
    gmark_allocator_free(&a, block->items[i].raw);
  }
  for (size_t i = 0; i < block->nbases; i++) {
    gmark_allocator_free(&a, block->bases[i]);
  }
  gmark_allocator_free(&a, block->bases);
  gmark_allocator_free(&a, block->covered);
  gmark_allocator_free(&a, block->items);
  gmark_allocator_free(&a, block->index);
  gmark_allocator_free(&a, block);
}

/* ---- the index ------------------------------------------------------------------------------------------------------------ */

#define INDEX_TOMB SIZE_MAX

static uint64_t mix64(uint64_t x) {
  x += 0x9e3779b97f4a7c15ull;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
  return x ^ (x >> 31);
}

/// The hash of a key: a custom property's name (case-sensitive bytes), else the property id. Fixed constants, no address: the same on every host.
static uint64_t key_hash(GMARK_CSS_Property_Id property, const char * name, size_t length) {
  if (!name) {
    return mix64((uint64_t)property);
  }
  uint64_t h = 0xcbf29ce484222325ull;
  for (size_t i = 0; i < length; i++) {
    h = (h ^ (unsigned char)name[i]) * 0x100000001b3ull;
  }
  return mix64(h ^ (uint64_t)length);
}

static bool key_equal(const blk_item * it, GMARK_CSS_Property_Id property, const char * name, size_t length) {
  if (name) {
    return it->custom_name && it->custom_length == length && memcmp(it->custom_name, name, length) == 0;
  }
  return !it->custom_name && it->property == property;
}

/// The entry of a key: the position in the table of the entry that names it, or of the place a new one goes (the first tombstone passed, else the empty entry that ended
/// the probe). `found` says which.
static size_t index_probe(GMARK_CSS_Declaration_Block * b, GMARK_CSS_Property_Id property, const char * name, size_t length, bool * found) {
  const size_t mask = b->index_cap - 1;
  size_t pos = (size_t)key_hash(property, name, length) & mask;
  size_t tomb = SIZE_MAX;
  *found = false;
  for (size_t step = 0; step < b->index_cap; step++) {
    b->probes++;
    const size_t e = b->index[pos];
    if (e == 0) {
      return tomb != SIZE_MAX ? tomb : pos;
    }
    if (e == INDEX_TOMB) {
      if (tomb == SIZE_MAX) {
        tomb = pos;
      }
    }
    else if (key_equal(&b->items[e - 1], property, name, length)) {
      *found = true;
      return pos;
    }
    pos = (pos + 1) & mask;
  }
  return tomb;   /* the table is full of tombstones and entries but one: the caller keeps it below three quarters, so a free place always exists */
}

/// Make the entry of the item in slot `slot` (a live one) name it, chaining the item to the one the key named before.
static void index_put(GMARK_CSS_Declaration_Block * b, size_t slot) {
  blk_item * it = &b->items[slot];
  bool found = false;
  const size_t pos = index_probe(b, it->custom_name ? 0 : it->property, it->custom_name, it->custom_length, &found);
  if (found) {
    it->prev = b->index[pos];
  }
  else {
    it->prev = 0;
    if (b->index[pos] == INDEX_TOMB) {
      b->index_tombs--;
    }
    else {
      b->index_used++;
    }
  }
  b->index[pos] = slot + 1;
}

/// Build the table afresh over the live items, with room for `extra` more keys. Only the table is allocated, so this is the one step of the index that can fail.
static GMARK_CSS_Status index_build(GMARK_CSS_Declaration_Block * b, size_t extra, bool force) {
  size_t need = b->live + extra;
  size_t cap = 16;
  while (cap / 4 * 3 < need + 1) {
    if (cap > SIZE_MAX / 4) {
      return GMARK_CSS_E_OOM;
    }
    cap *= 2;
  }
  if (!force && b->index && cap <= b->index_cap && b->index_cap / 4 * 3 >= b->index_used + extra + 1) {
    return GMARK_CSS_OK;
  }
  if (b->index && cap <= b->index_cap) {
    cap = b->index_cap;   /* rebuilding in place keeps the size: the tombstones go, nothing is allocated */
    memset(b->index, 0, cap * sizeof *b->index);
  }
  else {
    size_t * table = gmark_allocator_calloc(&b->alloc, cap, sizeof *table);
    if (!table) {
      return GMARK_CSS_E_OOM;
    }
    gmark_allocator_free(&b->alloc, b->index);
    b->index = table;
  }
  b->index_cap = cap;
  b->index_used = 0;
  b->index_tombs = 0;
  for (size_t i = 0; i < b->count; i++) {
    if (!b->items[i].dead) {
      index_put(b, i);
    }
  }
  return GMARK_CSS_OK;
}

/// The index, built if it is not, with room for `extra` more keys.
static GMARK_CSS_Status index_ready(GMARK_CSS_Declaration_Block * b, size_t extra) {
  if (!b->index) {
    return index_build(b, extra, true);
  }
  return index_build(b, extra, false);
}

/// The slot + 1 of the last live item of a key; 0 for none. Without an index it is a scan from the end.
static size_t block_lookup(const GMARK_CSS_Declaration_Block * cb, GMARK_CSS_Property_Id property, const char * name, size_t length) {
  GMARK_CSS_Declaration_Block * b = (GMARK_CSS_Declaration_Block *)cb;
  if (b->index) {
    bool found = false;
    const size_t pos = index_probe(b, property, name, length, &found);
    return found ? b->index[pos] : 0;
  }
  for (size_t i = b->count; i-- > 0;) {
    b->probes++;
    if (!b->items[i].dead && key_equal(&b->items[i], property, name, length)) {
      return i + 1;
    }
  }
  return 0;
}

/// Squeeze the dead slots out, keeping the order of the rest, and rebuild the index in the table it has (nothing is allocated).
static void block_compact(GMARK_CSS_Declaration_Block * b) {
  if (b->live == b->count) {
    return;
  }
  size_t to = 0;
  for (size_t i = 0; i < b->count; i++) {
    if (!b->items[i].dead) {
      if (to != i) {
        b->items[to] = b->items[i];
      }
      to++;
    }
  }
  b->count = to;
  if (b->index) {
    index_build(b, 0, true);
  }
}

void css_block_compact(GMARK_CSS_Declaration_Block * block) {
  if (block) {
    block_compact(block);
  }
}

static GMARK_CSS_Status block_reserve(GMARK_CSS_Declaration_Block * b, size_t more) {
  if (more > b->options.max_declarations || b->live > b->options.max_declarations - more) {
    return GMARK_CSS_E_LIMIT_DECLARATIONS;
  }
  if (b->index) {
    GMARK_CSS_Status st = index_ready(b, more);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  if (b->count + more <= b->cap) {
    return GMARK_CSS_OK;
  }
  if (b->count != b->live && b->count + more > b->cap) {
    block_compact(b);   /* room that the dead slots hold, before the array grows */
    if (b->count + more <= b->cap) {
      return GMARK_CSS_OK;
    }
  }
  size_t cap = b->cap ? b->cap : 8;
  while (cap < b->count + more) {
    cap *= 2;
  }
  blk_item * grown = gmark_allocator_realloc(&b->alloc, b->items, cap * sizeof *grown);
  if (!grown) {
    return GMARK_CSS_E_OOM;
  }
  b->items = grown;
  b->cap = cap;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_block_room(GMARK_CSS_Declaration_Block * b, size_t n) {
  if (b->cap || !n || n > b->options.max_declarations) {
    return GMARK_CSS_OK;   /* a block over its limit is refused where it passes it */
  }
  b->items = gmark_allocator_malloc(&b->alloc, n * sizeof *b->items);
  if (!b->items) {
    return GMARK_CSS_E_OOM;
  }
  b->cap = n;
  return GMARK_CSS_OK;
}

/// A slot that was just filled by an append (count already advanced): count it, and name it in the index when there is one. block_reserve() made room for both.
static void block_appended(GMARK_CSS_Declaration_Block * b) {
  b->live++;
  if (b->index) {
    index_put(b, b->count - 1);
  }
}

static void fill_result(GMARK_CSS_Shorthand_Result * r, GMARK_CSS_Status st) {
  if (r) {
    r->status = st;
    r->message = gmark_css_status_string(st);
  }
}

GMARK_CSS_Status gmark_css_block_add(GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Property_Value * value, bool important,
    GMARK_CSS_Shorthand_Result * result) {
  if (result) {
    memset(result, 0, sizeof *result);
    fill_result(result, GMARK_CSS_OK);
  }
  if (!block || !value) {
    return GMARK_CSS_E_INVALID;
  }
  if (value->outcome != GMARK_CSS_PROP_RESULT_VALID && value->outcome != GMARK_CSS_PROP_RESULT_WIDE &&
      value->outcome != GMARK_CSS_PROP_RESULT_PENDING) {
    if (result) {
      result->detail = "only a valid, wide or pending value is added to a block";
    }
    fill_result(result, GMARK_CSS_E_INVALID);
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Registry * reg = block->registry;
  const GMARK_CSS_Property_Id prop = value->property;
  GMARK_CSS_Property_Info info;
  if (!prop || !gmark_css_registry_property_info(reg, prop, &info)) {
    fill_result(result, GMARK_CSS_E_INVALID);
    return GMARK_CSS_E_INVALID;
  }
  if (info.flags & GMARK_CSS_PROP_CUSTOM) {
    if (result) {
      result->detail = "a custom property is added with gmark_css_block_add_custom()";
    }
    fill_result(result, GMARK_CSS_E_INVALID);
    return GMARK_CSS_E_INVALID;
  }
  const bool shorthand = (info.flags & GMARK_CSS_PROP_SHORTHAND) != 0;
  GMARK_CSS_Status st;
  if (!shorthand) {
    st = block_reserve(block, 1);
    if (st != GMARK_CSS_OK) {
      fill_result(result, st);
      return st;
    }
    blk_item * it = &block->items[block->count++];
    memset(it, 0, sizeof *it);
    it->property = prop;
    it->important = important;
    it->outcome = value->outcome;
    it->wide = value->wide;
    it->set = gmark_css_value_set_retain(value->set);
    it->shorthand = value->pending_from;
    it->declaration = block->next_declaration++;
    block_appended(block);
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Longhand_List * list = NULL;
  st = gmark_css_shorthand_expand(reg, value, &block->alloc, &list, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const size_t n = gmark_css_longhand_list_count(list);
  st = block_reserve(block, n);
  if (st != GMARK_CSS_OK) {
    gmark_css_longhand_list_free(list);
    fill_result(result, st);
    return st;
  }
  const size_t decl = block->next_declaration++;
  for (size_t i = 0; i < n; i++) {
    GMARK_CSS_Longhand lh;
    gmark_css_longhand_list_at(list, i, &lh);
    blk_item * it = &block->items[block->count++];
    memset(it, 0, sizeof *it);
    it->property = lh.property;
    it->important = important;
    it->outcome = lh.outcome;
    it->wide = lh.wide;
    it->set = gmark_css_value_set_retain(lh.set);
    it->shorthand = prop;
    it->declaration = decl;
    block_appended(block);
  }
  gmark_css_longhand_list_free(list);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_block_add_custom(GMARK_CSS_Declaration_Block * block, const char * name, size_t name_length,
    const GMARK_CSS_Property_Value * value, bool important) {
  if (!block || !value || !name || name_length < 3 || name[0] != '-' || name[1] != '-') {
    return GMARK_CSS_E_INVALID;
  }
  if (value->outcome != GMARK_CSS_PROP_RESULT_VALID && value->outcome != GMARK_CSS_PROP_RESULT_WIDE && value->outcome != GMARK_CSS_PROP_RESULT_PENDING) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = block_reserve(block, 1);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  char * copy = gmark_allocator_malloc(&block->alloc, name_length + 1);
  if (!copy) {
    return GMARK_CSS_E_OOM;
  }
  memcpy(copy, name, name_length);
  copy[name_length] = '\0';
  const GMARK_CSS_Property_Id custom = gmark_css_registry_find_property(block->registry, "--x", 3);
  blk_item * it = &block->items[block->count++];
  memset(it, 0, sizeof *it);
  it->property = custom;
  it->custom_name = copy;
  it->custom_length = name_length;
  it->important = important;
  it->outcome = value->outcome;
  it->wide = value->wide;
  it->set = gmark_css_value_set_retain(value->set);
  it->declaration = block->next_declaration++;
  block_appended(block);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_block_push(GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const char * custom_name, size_t custom_length,
    bool important, GMARK_CSS_Property_Outcome outcome, GMARK_CSS_Wide_Keyword wide, const GMARK_CSS_Value_Set * set, GMARK_CSS_Property_Id shorthand,
    size_t declaration, uint32_t context) {
  GMARK_CSS_Status st = block_reserve(block, 1);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  char * copy = NULL;
  if (custom_name) {
    copy = gmark_allocator_malloc(&block->alloc, custom_length + 1);
    if (!copy) {
      return GMARK_CSS_E_OOM;
    }
    memcpy(copy, custom_name, custom_length);
    copy[custom_length] = '\0';
  }
  blk_item * it = &block->items[block->count++];
  memset(it, 0, sizeof *it);
  it->property = property;
  it->custom_name = copy;
  it->custom_length = custom_name ? custom_length : 0;
  it->important = important;
  it->outcome = outcome;
  it->wide = wide;
  it->set = gmark_css_value_set_retain(set);
  it->shorthand = shorthand;
  it->declaration = declaration;
  it->context = context;
  if (declaration >= block->next_declaration) {
    block->next_declaration = declaration + 1;
  }
  block_appended(block);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_block_add_pending(GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const GMARK_CSS_Value_Set * set, GMARK_CSS_Property_Id shorthand) {
  return css_block_push(block, property, NULL, 0, false, GMARK_CSS_PROP_RESULT_PENDING, (GMARK_CSS_Wide_Keyword)0, set, shorthand, block->next_declaration, 0);
}

GMARK_CSS_Status gmark_css_block_add_text(GMARK_CSS_Declaration_Block * block, const char * name, size_t name_length, const char * text,
    size_t text_length, bool important, const GMARK_CSS_Property_Options * options, GMARK_CSS_Property_Outcome * outcome,
    GMARK_CSS_Shorthand_Result * result) {
  if (result) {
    memset(result, 0, sizeof *result);
    fill_result(result, GMARK_CSS_OK);
  }
  if (!block || !name || (!text && text_length)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  if (options) {
    po = *options;
  }
  if (!po.allocator) {
    po.allocator = &block->alloc;
  }
  GMARK_CSS_Property_Value pv;
  GMARK_CSS_Status st = gmark_css_parse_property_text(block->registry, name, name_length, text ? text : "", text_length, &po, &pv);
  if (outcome) {
    *outcome = pv.outcome;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_property_value_free(&pv);
    fill_result(result, st);
    return st;
  }
  if (pv.outcome == GMARK_CSS_PROP_RESULT_UNKNOWN || pv.outcome == GMARK_CSS_PROP_RESULT_INVALID) {
    gmark_css_property_value_free(&pv);
    return GMARK_CSS_OK;
  }
  if (name_length >= 2 && name[0] == '-' && name[1] == '-') {
    if (!css_custom_name_ok(name, name_length)) {
      /* as a declaration that is not valid is: not added, and not an error */
      if (outcome) {
        *outcome = GMARK_CSS_PROP_RESULT_INVALID;
      }
      gmark_css_property_value_free(&pv);
      return GMARK_CSS_OK;
    }
    st = gmark_css_block_add_custom(block, name, name_length, &pv, important);
  }
  else {
    st = gmark_css_block_add(block, &pv, important, result);
  }
  gmark_css_property_value_free(&pv);
  return st;
}

size_t gmark_css_block_count(const GMARK_CSS_Declaration_Block * block) {
  return block ? block->live : 0;
}

static const char * item_base(const GMARK_CSS_Declaration_Block * block, const blk_item * it) {
  return it->base ? block->bases[it->base - 1] : NULL;
}

GMARK_CSS_Status css_block_set_base(GMARK_CSS_Declaration_Block * block, size_t mark, const char * base_url) {
  if (!block || mark >= block->count) {
    return GMARK_CSS_OK;
  }
  blk_item * it = &block->items[mark];
  it->base = 0;
  if (!base_url) {
    return GMARK_CSS_OK;
  }
  if (!block->nbases || strcmp(block->bases[block->nbases - 1], base_url) != 0) {
    const size_t n = strlen(base_url) + 1;
    char ** g = block->nbases < UINT32_MAX - 1 ? gmark_allocator_realloc(&block->alloc, block->bases, (block->nbases + 1) * sizeof *g) : NULL;
    if (!g) {
      return GMARK_CSS_E_OOM;
    }
    block->bases = g;
    if (!(g[block->nbases] = gmark_allocator_malloc(&block->alloc, n))) {
      return GMARK_CSS_E_OOM;
    }
    memcpy(g[block->nbases++], base_url, n);
  }
  it->base = (uint32_t)block->nbases;
  return GMARK_CSS_OK;
}

static void item_out(const GMARK_CSS_Declaration_Block * block, const blk_item * it, GMARK_CSS_Declaration_Item * out) {
  out->property = it->property;
  out->custom_name.data = it->custom_name;
  out->custom_name.length = it->custom_length;
  out->important = it->important;
  out->outcome = it->outcome;
  out->wide = it->wide;
  out->set = it->set;
  out->shorthand = it->shorthand;
  out->declaration = it->declaration;
  out->context = it->context;
  out->base_url = item_base(block, it);
  out->opaque = it->opaque;
  out->raw.data = it->raw;
  out->raw.length = it->raw_length;
}

bool gmark_css_block_item(const GMARK_CSS_Declaration_Block * block, size_t index, GMARK_CSS_Declaration_Item * out) {
  if (!block || !out || index >= block->live) {
    return false;
  }
  if (block->live != block->count) {
    /* dead slots are in the way (a block that had declarations removed and has not been compacted): the index-th live one */
    size_t seen = 0;
    for (size_t i = 0; i < block->count; i++) {
      if (!block->items[i].dead && seen++ == index) {
        item_out(block, &block->items[i], out);
        return true;
      }
    }
    return false;
  }
  item_out(block, &block->items[index], out);
  return true;
}

void css_block_set_tree_context(GMARK_CSS_Declaration_Block * block, uint32_t context) {
  if (block) {
    block->tree_context = context;
  }
}

void css_block_set_fragment_element(GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Computed_Style * style) {
  if (block) {
    block->fragment_element = style;
  }
}

const GMARK_CSS_Computed_Style * css_block_fragment_element(const GMARK_CSS_Declaration_Block * block) {
  return block ? block->fragment_element : NULL;
}

void css_block_set_html_table(GMARK_CSS_Declaration_Block * block, bool table) {
  if (block) {
    block->html_table = table;
  }
}

bool css_block_html_table(const GMARK_CSS_Declaration_Block * block) {
  return block && block->html_table;
}

void css_block_mark_last_fragment(GMARK_CSS_Declaration_Block * block) {
  if (block && block->count) {
    block->items[block->count - 1].fragment = true;
  }
}

bool css_block_fragment_declares(const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const char * name, size_t name_length) {
  const size_t at = block ? block_lookup(block, property, name, name_length) : 0;
  return at && block->items[at - 1].fragment;
}

GMARK_CSS_Status css_block_restore_fragment(GMARK_CSS_Declaration_Block * sampled, const GMARK_CSS_Declaration_Block * base) {
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; i < base->count && st == GMARK_CSS_OK; i++) {
    const blk_item * it = &base->items[i];
    if (it->dead || !it->fragment) {
      continue;
    }
    st = gmark_css_block_remove(sampled, it->property, it->custom_name, it->custom_length, NULL);
    if (st == GMARK_CSS_OK) {
      st = css_block_push(sampled, it->property, it->custom_name, it->custom_length, it->important, it->outcome, it->wide, it->set, it->shorthand, it->declaration, it->context);
    }
    if (st == GMARK_CSS_OK) {
      st = css_block_set_base(sampled, sampled->count - 1, item_base(base, it));
    }
    if (st == GMARK_CSS_OK) {
      css_block_mark_last_fragment(sampled);
    }
  }
  return st;
}

GMARK_CSS_Status css_block_take(GMARK_CSS_Declaration_Block * into, const GMARK_CSS_Declaration_Block * from, const GMARK_CSS_Property_Id * properties, size_t n) {
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t k = 0; k < n && st == GMARK_CSS_OK; k++) {
    if (!properties[k]) {
      continue;
    }
    st = gmark_css_block_remove(into, properties[k], NULL, 0, NULL);
    for (size_t i = 0; i < from->count && st == GMARK_CSS_OK; i++) {
      const blk_item * it = &from->items[i];
      if (it->dead || it->property != properties[k]) {
        continue;
      }
      st = css_block_push(into, it->property, it->custom_name, it->custom_length, it->important, it->outcome, it->wide, it->set, it->shorthand, it->declaration, it->context);
      if (st == GMARK_CSS_OK) {
        st = css_block_set_base(into, into->count - 1, item_base(from, it));
      }
    }
  }
  return st;
}

size_t css_block_mark(const GMARK_CSS_Declaration_Block * block) {
  return block ? block->count : 0;
}

void css_block_set_context_since(GMARK_CSS_Declaration_Block * block, size_t mark, uint32_t context) {
  for (size_t i = mark; block && i < block->count; i++) {
    block->items[i].context = context;
  }
}

uint32_t css_block_tree_context(const GMARK_CSS_Declaration_Block * block) {
  return block ? block->tree_context : 0;
}

void css_block_mark_last_tainted(GMARK_CSS_Declaration_Block * block) {
  if (block && block->count) {
    block->items[block->count - 1].tainted = true;
  }
}

bool css_block_item_tainted(const GMARK_CSS_Declaration_Block * block, size_t index) {
  if (!block || index >= block->live) {
    return false;
  }
  if (block->live == block->count) {
    return block->items[index].tainted;
  }
  size_t seen = 0;
  for (size_t i = 0; i < block->count; i++) {
    if (!block->items[i].dead && seen++ == index) {
      return block->items[i].tainted;
    }
  }
  return false;
}

void css_block_mark_last_assumed(GMARK_CSS_Declaration_Block * block, uint16_t assumed) {
  if (block && block->count) {
    block->items[block->count - 1].assumed |= assumed;
  }
}

void css_block_mark_assumed_since(GMARK_CSS_Declaration_Block * block, size_t mark, uint16_t assumed) {
  for (size_t i = mark; assumed && block && i < block->count; i++) {
    block->items[i].assumed |= assumed;
  }
}

void css_block_mark_last_computed(GMARK_CSS_Declaration_Block * block) {
  if (block && block->count) {
    block->items[block->count - 1].computed = true;
  }
}

bool css_block_item_computed(const GMARK_CSS_Declaration_Block * block, size_t index) {
  if (!block || index >= block->live) {
    return false;
  }
  if (block->live == block->count) {
    return block->items[index].computed;
  }
  size_t seen = 0;
  for (size_t i = 0; i < block->count; i++) {
    if (!block->items[i].dead && seen++ == index) {
      return block->items[i].computed;
    }
  }
  return false;
}

void css_block_mark_last_hint(GMARK_CSS_Declaration_Block * block) {
  if (block && block->count) {
    block->items[block->count - 1].hint = true;
  }
}

bool css_block_item_hint(const GMARK_CSS_Declaration_Block * block, size_t index) {
  if (!block || index >= block->live) {
    return false;
  }
  if (block->live == block->count) {
    return block->items[index].hint;
  }
  size_t seen = 0;
  for (size_t i = 0; i < block->count; i++) {
    if (!block->items[i].dead && seen++ == index) {
      return block->items[i].hint;
    }
  }
  return false;
}

uint16_t css_block_item_assumed(const GMARK_CSS_Declaration_Block * block, size_t index) {
  if (!block || index >= block->live) {
    return 0;
  }
  if (block->live == block->count) {
    return block->items[index].assumed;
  }
  size_t seen = 0;
  for (size_t i = 0; i < block->count; i++) {
    if (!block->items[i].dead && seen++ == index) {
      return block->items[i].assumed;
    }
  }
  return 0;
}

/* ---- editing: set, remove, find, clone ---------------------------------------------------------------------------------------- */

static void change_reset(GMARK_CSS_Block_Change * change) {
  if (change) {
    gmark_css_block_change_free(change);
    memset(change, 0, sizeof *change);
  }
}

void gmark_css_block_change_free(GMARK_CSS_Block_Change * change) {
  if (change && change->ids) {
    GMARK_Allocator a = change->alloc;
    gmark_allocator_free(&a, change->ids);
    change->ids = NULL;
    change->count = 0;
  }
}

uint64_t gmark_css_block_probes(const GMARK_CSS_Declaration_Block * block) {
  return block ? block->probes : 0;
}

/// Room for `n` changed ids in the change (allocated from the block's allocator before anything is altered).
static GMARK_CSS_Status change_reserve(const GMARK_CSS_Declaration_Block * b, GMARK_CSS_Block_Change * change, size_t n) {
  if (!change || n == 0) {
    return GMARK_CSS_OK;
  }
  change->alloc = b->alloc;
  GMARK_Allocator a = b->alloc;
  change->ids = gmark_allocator_malloc(&a, n * sizeof *change->ids);
  return change->ids ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
}

static void change_note(GMARK_CSS_Block_Change * change, GMARK_CSS_Property_Id id) {
  if (change) {
    change->changed = true;
    if (change->ids && id) {
      change->ids[change->count++] = id;
    }
  }
}

/// Whether the item says exactly what the new declaration would: the same kind of value, the same text, the same importance.
static GMARK_CSS_Status item_same(const GMARK_CSS_Declaration_Block * b, const blk_item * it, GMARK_CSS_Property_Outcome outcome,
    GMARK_CSS_Wide_Keyword wide, const GMARK_CSS_Value_Set * set, bool important, bool * same) {
  *same = false;
  if (it->opaque || it->important != important || it->outcome != outcome) {
    return GMARK_CSS_OK;
  }
  if (it->set && set && it->set->authored != set->authored) {
    return GMARK_CSS_OK;   /* the same text written by a Typed OM object and by a string is not the same declaration: one reifies as the object, the other as the parsed value */
  }
  if (outcome == GMARK_CSS_PROP_RESULT_WIDE) {
    *same = it->wide == wide;
    return GMARK_CSS_OK;
  }
  if (it->set == set) {
    *same = true;
    return GMARK_CSS_OK;
  }
  if (!it->set || !set) {
    return GMARK_CSS_OK;
  }
  if (it->custom_name || outcome == GMARK_CSS_PROP_RESULT_PENDING) {
    const GMARK_CSS_Value * x = gmark_css_value_set_root(it->set);
    const GMARK_CSS_Value * y = gmark_css_value_set_root(set);
    const size_t xl = x && x->text.data ? x->text.length : 0;
    const size_t yl = y && y->text.data ? y->text.length : 0;
    *same = xl == yl && (xl == 0 || memcmp(x->text.data, y->text.data, xl) == 0);
    return GMARK_CSS_OK;
  }
  char *a = NULL, *c = NULL;
  size_t al = 0, cl = 0;
  const GMARK_Allocator * da = &b->alloc;
  css_exact_numbers_enter();   /* two values are the same by what they are, not by the digits they are shown with */
  GMARK_CSS_Status st = css_item_text(b->registry, da, it->property, it->outcome, it->wide, it->set, &a, &al);
  if (st == GMARK_CSS_OK) {
    st = css_item_text(b->registry, da, it->property, outcome, wide, set, &c, &cl);
  }
  css_exact_numbers_leave();
  if (st == GMARK_CSS_OK) {
    *same = al == cl && memcmp(a, c, al) == 0;
  }
  GMARK_Allocator al_ = b->alloc;
  gmark_allocator_free(&al_, a);
  gmark_allocator_free(&al_, c);
  return st;
}

/// Overwrite an item in place: its value, importance and provenance; its place in the order, its key and its chain stay.
static void item_replace(blk_item * it, GMARK_CSS_Property_Outcome outcome, GMARK_CSS_Wide_Keyword wide, const GMARK_CSS_Value_Set * set, bool important,
    GMARK_CSS_Property_Id shorthand, size_t declaration) {
  GMARK_CSS_Value_Set * old = it->set;
  it->set = gmark_css_value_set_retain(set);
  gmark_css_value_set_free(old);
  it->outcome = outcome;
  it->wide = wide;
  it->important = important;
  it->shorthand = shorthand;
  it->declaration = declaration;
}

static bool value_usable(const GMARK_CSS_Property_Value * value) {
  return value && (value->outcome == GMARK_CSS_PROP_RESULT_VALID || value->outcome == GMARK_CSS_PROP_RESULT_WIDE ||
      value->outcome == GMARK_CSS_PROP_RESULT_PENDING);
}

static bool kill_key(GMARK_CSS_Declaration_Block * b, GMARK_CSS_Property_Id property, const char * name, size_t length);
static bool is_shorthand_id(const GMARK_CSS_Registry * reg, GMARK_CSS_Property_Id id);
static bool opaque_covers_after(const GMARK_CSS_Declaration_Block * b, size_t from, GMARK_CSS_Property_Id longhand, GMARK_CSS_Property_Id ignore);

GMARK_CSS_Status gmark_css_block_set(GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Property_Value * value, bool important,
    GMARK_CSS_Block_Change * change, GMARK_CSS_Shorthand_Result * result) {
  return css_block_set_ex(block, value, important, false, change, result);
}

GMARK_CSS_Status css_block_set_ex(GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Property_Value * value, bool important, bool keep_important,
    GMARK_CSS_Block_Change * change, GMARK_CSS_Shorthand_Result * result) {
  if (result) {
    memset(result, 0, sizeof *result);
    fill_result(result, GMARK_CSS_OK);
  }
  change_reset(change);
  if (!block || !value_usable(value)) {
    fill_result(result, GMARK_CSS_E_INVALID);
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Registry * reg = block->registry;
  const GMARK_CSS_Property_Id prop = value->property;
  GMARK_CSS_Property_Info info;
  if (!prop || !gmark_css_registry_property_info(reg, prop, &info) || (info.flags & GMARK_CSS_PROP_CUSTOM)) {
    if (result && prop && (info.flags & GMARK_CSS_PROP_CUSTOM)) {
      result->detail = "a custom property is set with gmark_css_block_set_custom()";
    }
    fill_result(result, GMARK_CSS_E_INVALID);
    return GMARK_CSS_E_INVALID;
  }
  const bool shorthand = (info.flags & GMARK_CSS_PROP_SHORTHAND) != 0;
  GMARK_CSS_Longhand_List * list = NULL;
  size_t n = 1;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (shorthand) {
    st = gmark_css_shorthand_expand(reg, value, &block->alloc, &list, result);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    n = gmark_css_longhand_list_count(list);
  }
  /* everything that can fail comes first: the index, the places of the existing declarations, whether each differs, room for the new ones, the change list */
  size_t * slots = NULL;
  unsigned char * same = NULL;
  unsigned char * moved = NULL;   /* a longhand declared before an opaque shorthand that sets it: the new declaration goes after the shorthand */
  size_t fresh = 0;
  st = index_ready(block, n);
  if (st == GMARK_CSS_OK && n) {
    slots = gmark_allocator_calloc(&block->alloc, n, sizeof *slots + 2);
    if (!slots) {
      st = GMARK_CSS_E_OOM;
    }
    else {
      same = (unsigned char *)(slots + n);
      moved = same + n;
    }
  }
  /* a declaration of the whole shorthand supersedes the opaque one that kept its place */
  const size_t superseded = shorthand ? block_lookup(block, prop, NULL, 0) : 0;
  if (st == GMARK_CSS_OK && superseded && keep_important && !important && block->items[superseded - 1].important) {
    /* a list of declarations: a later declaration does not override an earlier important one, and an important shorthand kept as written holds every longhand it sets, so a
       later shorthand of the same name that is not important is ignored whole (the important declaration wins in the cascade, and the list algorithm of CSSOM's cssText setter ignores it the same way for a longhand) */
    gmark_allocator_free(&block->alloc, slots);
    gmark_css_longhand_list_free(list);
    return GMARK_CSS_OK;
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < n; i++) {
    GMARK_CSS_Longhand lh;
    if (shorthand) {
      gmark_css_longhand_list_at(list, i, &lh);
    }
    else {
      memset(&lh, 0, sizeof lh);
      lh.property = prop;
      lh.outcome = value->outcome;
      lh.wide = value->wide;
      lh.set = value->set;
    }
    slots[i] = block_lookup(block, lh.property, NULL, 0);
    if (!slots[i]) {
      fresh++;
      continue;
    }
    if ((block->items[slots[i] - 1].opaque && is_shorthand_id(reg, block->items[slots[i] - 1].property)) || opaque_covers_after(block, slots[i] - 1, lh.property, shorthand ? prop : 0)) {
      moved[i] = 1;
      fresh++;
      continue;
    }
    if (block->parse_mode && !(keep_important && !important && block->items[slots[i] - 1].important)) {
      moved[i] = 1;   /* a parsed list: the later declaration goes after everything before it, and the earlier one is gone */
      fresh++;
      continue;
    }
    bool is_same = false;
    if (keep_important && !important && block->items[slots[i] - 1].important) {
      is_same = true;   /* a list of declarations: a later declaration does not override an earlier important one of the same property */
    }
    else {
      st = item_same(block, &block->items[slots[i] - 1], lh.outcome, lh.wide, lh.set, important, &is_same);
      if (is_same && lh.outcome == GMARK_CSS_PROP_RESULT_PENDING) {
        /* the same text pending on another shorthand is another value: it is substituted by that shorthand's grammar */
        is_same = block->items[slots[i] - 1].shorthand == (shorthand ? prop : value->pending_from);
      }
    }
    same[i] = is_same;
  }
  if (st == GMARK_CSS_OK) {
    st = block_reserve(block, fresh);   /* may squeeze out dead slots: the places are asked again, the comparisons stand */
  }
  if (st == GMARK_CSS_OK) {
    st = change_reserve(block, change, n);
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < n; i++) {
    GMARK_CSS_Longhand lh;
    if (shorthand) {
      gmark_css_longhand_list_at(list, i, &lh);
    }
    else {
      lh.property = prop;
    }
    slots[i] = block_lookup(block, lh.property, NULL, 0);
  }
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&block->alloc, slots);
    gmark_css_longhand_list_free(list);
    change_reset(change);
    fill_result(result, st);
    return st;
  }
  /* nothing below can fail */
  size_t decl = 0;
  bool numbered = false;
  if (superseded) {
    kill_key(block, prop, NULL, 0);
    change_note(change, 0);
  }
  for (size_t i = 0; i < n; i++) {
    GMARK_CSS_Longhand lh;
    if (shorthand) {
      gmark_css_longhand_list_at(list, i, &lh);
    }
    else {
      memset(&lh, 0, sizeof lh);
      lh.property = prop;
      lh.outcome = value->outcome;
      lh.wide = value->wide;
      lh.set = value->set;
    }
    if (slots[i] && same[i]) {
      continue;
    }
    if (!numbered) {
      decl = block->next_declaration++;
      numbered = true;
    }
    if (moved[i]) {
      kill_key(block, lh.property, NULL, 0);
      slots[i] = 0;
    }
    if (slots[i]) {
      blk_item * held = &block->items[slots[i] - 1];
      if (held->opaque) {
        /* a longhand kept as written (the library cannot judge it) that is set to a value it can judge: the declaration stays where it is, as CSSOM's "set a CSS declaration" updates it */
        gmark_allocator_free(&block->alloc, held->raw);
        held->raw = NULL;
        held->raw_length = 0;
        held->opaque = false;
      }
      item_replace(held, lh.outcome, lh.wide, lh.set, important, shorthand ? prop : value->pending_from, decl);
    }
    else {
      blk_item * it = &block->items[block->count++];
      memset(it, 0, sizeof *it);
      it->property = lh.property;
      it->important = important;
      it->outcome = lh.outcome;
      it->wide = lh.wide;
      it->set = gmark_css_value_set_retain(lh.set);
      it->shorthand = shorthand ? prop : value->pending_from;
      it->declaration = decl;
      block_appended(block);
    }
    change_note(change, lh.property);
  }
  gmark_allocator_free(&block->alloc, slots);
  gmark_css_longhand_list_free(list);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_block_set_custom(GMARK_CSS_Declaration_Block * block, const char * name, size_t name_length,
    const GMARK_CSS_Property_Value * value, bool important, GMARK_CSS_Block_Change * change) {
  return css_block_set_custom_ex(block, name, name_length, value, important, false, change);
}

GMARK_CSS_Status css_block_set_custom_ex(GMARK_CSS_Declaration_Block * block, const char * name, size_t name_length, const GMARK_CSS_Property_Value * value,
    bool important, bool keep_important, GMARK_CSS_Block_Change * change) {
  change_reset(change);
  /* the one entry of a custom kind whose name is not a dashed ident: the `result` descriptor of a CSSFunctionDeclarations block (CSS Functions and Mixins 1), which cannot clash with a custom property */
  const bool result_descriptor = name && name_length == 6 && memcmp(name, "result", 6) == 0;
  if (!block || !value_usable(value) || !name || (!result_descriptor && (name_length < 3 || name[0] != '-' || name[1] != '-'))) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = index_ready(block, 1);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  size_t at = block_lookup(block, 0, name, name_length);
  if (at && block->parse_mode && !(keep_important && !important && block->items[at - 1].important)) {
    kill_key(block, 0, name, name_length);   /* a parsed list: the later declaration is appended, the earlier one goes */
    at = 0;
  }
  if (at) {
    bool is_same = false;
    if (keep_important && !important && block->items[at - 1].important) {
      return GMARK_CSS_OK;
    }
    st = item_same(block, &block->items[at - 1], value->outcome, value->wide, value->set, important, &is_same);
    if (st != GMARK_CSS_OK || is_same) {
      return st;
    }
    item_replace(&block->items[at - 1], value->outcome, value->wide, value->set, important, 0, block->next_declaration++);
    change_note(change, 0);
    return GMARK_CSS_OK;
  }
  st = block_reserve(block, 1);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  char * copy = gmark_allocator_malloc(&block->alloc, name_length + 1);
  if (!copy) {
    return GMARK_CSS_E_OOM;
  }
  memcpy(copy, name, name_length);
  copy[name_length] = '\0';
  blk_item * it = &block->items[block->count++];
  memset(it, 0, sizeof *it);
  it->property = gmark_css_registry_find_property(block->registry, "--x", 3);
  it->custom_name = copy;
  it->custom_length = name_length;
  it->important = important;
  it->outcome = value->outcome;
  it->wide = value->wide;
  it->set = gmark_css_value_set_retain(value->set);
  it->declaration = block->next_declaration++;
  block_appended(block);
  change_note(change, 0);
  return GMARK_CSS_OK;
}

/// Whether a property is a shorthand that is written as its longhands.
static bool is_shorthand_id(const GMARK_CSS_Registry * reg, GMARK_CSS_Property_Id id) {
  GMARK_CSS_Property_Info info;
  return gmark_css_registry_property_info(reg, id, &info) && (info.flags & GMARK_CSS_PROP_SHORTHAND);
}

/// Count (`delta` 1) or uncount (-1) an opaque shorthand against each longhand it sets. The table exists once any opaque shorthand was added.
static void cover_adjust(GMARK_CSS_Declaration_Block * b, GMARK_CSS_Property_Id shorthand, int delta) {
  if (!b->covered) {
    return;
  }
  GMARK_CSS_Property_Id leaves[CSS_LEAF_CAP];
  size_t n = 0;
  if (!css_shorthand_leaves(b->registry, shorthand, leaves, CSS_LEAF_CAP, &n)) {
    return;
  }
  const size_t np = gmark_css_registry_property_count(b->registry);
  for (size_t i = 0; i < n; i++) {
    if (leaves[i] && leaves[i] <= np) {
      b->covered[leaves[i]] = (uint32_t)((int64_t)b->covered[leaves[i]] + delta);
    }
  }
}

/// Whether a live opaque shorthand after the slot `from` sets the longhand: a declaration of the longhand before that shorthand is overridden by it. The shorthand `ignore` (the one being
/// set, whose opaque declaration this set replaces) does not count.
static bool opaque_covers_after(const GMARK_CSS_Declaration_Block * b, size_t from, GMARK_CSS_Property_Id longhand, GMARK_CSS_Property_Id ignore) {
  const size_t np = gmark_css_registry_property_count(b->registry);
  if (!b->covered || longhand > np || b->covered[longhand] == 0) {
    return false;
  }
  for (size_t j = from + 1; j < b->count; j++) {
    const blk_item * it = &b->items[j];
    if (it->dead || !it->opaque || it->property == ignore || !is_shorthand_id(b->registry, it->property)) {
      continue;
    }
    GMARK_CSS_Property_Id leaves[CSS_LEAF_CAP];
    size_t n = 0;
    if (css_shorthand_leaves(b->registry, it->property, leaves, CSS_LEAF_CAP, &n)) {
      for (size_t i = 0; i < n; i++) {
        if (leaves[i] == longhand) {
          return true;
        }
      }
    }
  }
  return false;
}

/// Kill every live item of a key (the whole chain), release what they hold, and unname the key. True when there was one.
static bool kill_key(GMARK_CSS_Declaration_Block * b, GMARK_CSS_Property_Id property, const char * name, size_t length) {
  bool found = false;
  const size_t pos = index_probe(b, property, name, length, &found);
  if (!found) {
    return false;
  }
  size_t s = b->index[pos];
  b->index[pos] = INDEX_TOMB;
  b->index_tombs++;
  while (s) {
    blk_item * it = &b->items[s - 1];
    const size_t next = it->prev;
    if (it->opaque && b->opaque_shorthands && is_shorthand_id(b->registry, it->property)) {
      cover_adjust(b, it->property, -1);
      b->opaque_shorthands--;
    }
    gmark_css_value_set_free(it->set);
    gmark_allocator_free(&b->alloc, it->custom_name);
    gmark_allocator_free(&b->alloc, it->raw);
    it->raw = NULL;
    it->raw_length = 0;
    it->opaque = false;
    it->set = NULL;
    it->custom_name = NULL;
    it->custom_length = 0;
    it->prev = 0;
    it->dead = true;
    b->live--;
    s = next;
  }
  return true;
}

GMARK_CSS_Status gmark_css_block_remove(GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const char * name, size_t name_length,
    GMARK_CSS_Block_Change * change) {
  change_reset(change);
  if (!block || (name ? name_length < 3 || name[0] != '-' || name[1] != '-' : !property)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Property_Id leaves[CSS_LEAF_CAP + 1];
  size_t nleaf = 1;
  if (name) {
    leaves[0] = 0;
  }
  else {
    const GMARK_CSS_Property_Id id = gmark_css_registry_resolve_alias(block->registry, property);
    GMARK_CSS_Property_Info info;
    if (!id || !gmark_css_registry_property_info(block->registry, id, &info) || (info.flags & GMARK_CSS_PROP_CUSTOM)) {
      return GMARK_CSS_E_INVALID;
    }
    if (info.flags & GMARK_CSS_PROP_SHORTHAND) {
      if (!css_shorthand_leaves(block->registry, id, leaves, CSS_LEAF_CAP, &nleaf)) {
        if (!block_lookup(block, id, NULL, 0)) {
          return GMARK_CSS_E_UNSUPPORTED;
        }
        nleaf = 0;   /* a shorthand with no rule for its longhands, kept as written: only the declaration itself can go */
      }
      leaves[nleaf++] = id;   /* an opaque declaration of the shorthand itself */
    }
    else {
      leaves[0] = id;
    }
  }
  GMARK_CSS_Status st = index_ready(block, 0);
  if (st == GMARK_CSS_OK) {
    st = change_reserve(block, change, nleaf);
  }
  if (st != GMARK_CSS_OK) {
    change_reset(change);
    return st;
  }
  for (size_t i = 0; i < nleaf; i++) {
    if (kill_key(block, name ? 0 : leaves[i], name, name_length)) {
      change_note(change, name ? 0 : leaves[i]);
    }
  }
  if (block->count - block->live > block->count / 2 && block->count >= 16) {
    block_compact(block);
  }
  return GMARK_CSS_OK;
}

bool gmark_css_block_find(const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const char * name, size_t name_length,
    GMARK_CSS_Declaration_Item * out) {
  if (!block || (name ? name_length == 0 : !property)) {
    return false;
  }
  const GMARK_CSS_Property_Id id = name ? 0 : gmark_css_registry_resolve_alias(block->registry, property);
  const size_t at = block_lookup(block, id, name, name_length);
  if (!at) {
    return false;
  }
  if (out) {   /* "Receives the declaration; NULL if not wanted" */
    item_out(block, &block->items[at - 1], out);
  }
  return true;
}

/// Append an opaque item (the room was made by the caller's reserve; the copy and the coverage table are the only allocations).
static GMARK_CSS_Status push_opaque(GMARK_CSS_Declaration_Block * b, GMARK_CSS_Property_Id property, const char * raw, size_t raw_length, bool important, size_t declaration) {
  const bool sh = is_shorthand_id(b->registry, property);
  GMARK_CSS_Status st = block_reserve(b, 1);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (sh && !b->covered) {
    b->covered = gmark_allocator_calloc(&b->alloc, gmark_css_registry_property_count(b->registry) + 1, sizeof *b->covered);
    if (!b->covered) {
      return GMARK_CSS_E_OOM;
    }
  }
  char * copy = gmark_allocator_malloc(&b->alloc, raw_length + 1);
  if (!copy) {
    return GMARK_CSS_E_OOM;
  }
  memcpy(copy, raw, raw_length);
  copy[raw_length] = '\0';
  blk_item * it = &b->items[b->count++];
  memset(it, 0, sizeof *it);
  it->property = property;
  it->important = important;
  it->opaque = true;
  it->raw = copy;
  it->raw_length = raw_length;
  it->declaration = declaration;
  if (declaration >= b->next_declaration) {
    b->next_declaration = declaration + 1;
  }
  block_appended(b);
  if (sh) {
    b->opaque_shorthands++;
    cover_adjust(b, property, 1);
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_block_set_opaque(GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const char * raw, size_t raw_length,
    bool important, GMARK_CSS_Block_Change * change) {
  return css_block_set_opaque_ex(block, property, raw, raw_length, important, false, change);
}

GMARK_CSS_Status css_block_set_opaque_ex(GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const char * raw, size_t raw_length, bool important,
    bool keep_important, GMARK_CSS_Block_Change * change) {
  change_reset(change);
  if (!block || !raw || raw_length == 0 || !property) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Property_Id id = gmark_css_registry_resolve_alias(block->registry, property);
  GMARK_CSS_Property_Info info;
  if (!id || !gmark_css_registry_property_info(block->registry, id, &info) || (info.flags & GMARK_CSS_PROP_CUSTOM)) {
    return GMARK_CSS_E_INVALID;
  }
  const bool sh = is_shorthand_id(block->registry, id);
  GMARK_CSS_Status st = index_ready(block, 1);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  size_t at = block_lookup(block, id, NULL, 0);
  if (at && block->parse_mode && !(keep_important && !important && block->items[at - 1].important)) {
    kill_key(block, id, NULL, 0);   /* a parsed list: the later declaration is appended, the earlier one goes */
    at = 0;
  }
  if (at) {
    blk_item * it = &block->items[at - 1];
    if (keep_important && !important && it->important) {
      return GMARK_CSS_OK;
    }
    if (it->opaque && it->important == important && it->raw_length == raw_length && memcmp(it->raw, raw, raw_length) == 0) {
      return GMARK_CSS_OK;
    }
    if (sh && !block->covered) {
      block->covered = gmark_allocator_calloc(&block->alloc, gmark_css_registry_property_count(block->registry) + 1, sizeof *block->covered);
      if (!block->covered) {
        return GMARK_CSS_E_OOM;
      }
    }
    char * copy = gmark_allocator_malloc(&block->alloc, raw_length + 1);
    if (!copy) {
      return GMARK_CSS_E_OOM;
    }
    st = change_reserve(block, change, 1);
    if (st != GMARK_CSS_OK) {
      gmark_allocator_free(&block->alloc, copy);
      return st;
    }
    memcpy(copy, raw, raw_length);
    copy[raw_length] = '\0';
    gmark_css_value_set_free(it->set);
    it->set = NULL;
    gmark_allocator_free(&block->alloc, it->raw);
    if (!it->opaque && sh) {
      block->opaque_shorthands++;
      cover_adjust(block, id, 1);
    }
    it->opaque = true;
    it->raw = copy;
    it->raw_length = raw_length;
    it->important = important;
    it->outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
    it->shorthand = 0;
    it->declaration = block->next_declaration++;
    change_note(change, sh ? 0 : id);
    return GMARK_CSS_OK;
  }
  st = change_reserve(block, change, 1);
  if (st == GMARK_CSS_OK) {
    st = push_opaque(block, id, raw, raw_length, important, block->next_declaration);
  }
  if (st != GMARK_CSS_OK) {
    change_reset(change);
    return st;
  }
  change_note(change, sh ? 0 : id);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_block_clone(const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Declaration_Block ** out) {
  if (!block || !out) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Declaration_Options o = block->options;
  o.allocator = &block->alloc;
  GMARK_CSS_Declaration_Block * c = NULL;
  GMARK_CSS_Status st = gmark_css_block_new(block->registry, &o, &c);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = block_reserve(c, block->live);
  for (size_t i = 0; st == GMARK_CSS_OK && i < block->count; i++) {
    const blk_item * it = &block->items[i];
    if (it->dead) {
      continue;
    }
    if (it->opaque) {
      st = push_opaque(c, it->property, it->raw, it->raw_length, it->important, it->declaration);
      continue;
    }
    st = css_block_push(c, it->property, it->custom_name, it->custom_length, it->important, it->outcome, it->wide, it->set, it->shorthand, it->declaration, it->context);
    if (st == GMARK_CSS_OK) {
      /* the marks of a sampled value stay with it: the transitions of an element are declared in a copy of the block its animations made */
      c->items[c->count - 1].tainted = it->tainted;
      c->items[c->count - 1].assumed = it->assumed;
      c->items[c->count - 1].computed = it->computed;
      c->items[c->count - 1].hint = it->hint;
      c->items[c->count - 1].fragment = it->fragment;
      st = css_block_set_base(c, c->count - 1, item_base(block, it));
    }
  }
  c->tree_context = block->tree_context;
  c->fragment_element = block->fragment_element;
  c->html_table = block->html_table;
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(c);
    return st;
  }
  c->next_declaration = block->next_declaration;
  *out = c;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_block_prepare(GMARK_CSS_Declaration_Block * block) {
  return index_ready(block, 0);
}

/// Whether the live item at `a` of `x` and the one at `b` of `y` are the same declaration: the same value text and importance.
static GMARK_CSS_Status items_equal(const GMARK_CSS_Declaration_Block * x, const blk_item * a, const GMARK_CSS_Declaration_Block * y, const blk_item * b, bool * same) {
  if (a->opaque || b->opaque) {
    *same = a->opaque && b->opaque && a->important == b->important && a->raw_length == b->raw_length && (a->raw_length == 0 || memcmp(a->raw, b->raw, a->raw_length) == 0);
    return GMARK_CSS_OK;
  }
  if (a->outcome != b->outcome || a->important != b->important || (a->outcome == GMARK_CSS_PROP_RESULT_WIDE && a->wide != b->wide) || a->context != b->context) {
    *same = false;
    return GMARK_CSS_OK;
  }
  {
    const char * p = item_base(x, a), * q = item_base(y, b);
    if (p != q && (!p || !q || strcmp(p, q) != 0)) {
      *same = false;
      return GMARK_CSS_OK;
    }
  }
  if (a->outcome == GMARK_CSS_PROP_RESULT_WIDE) {
    *same = true;
    return GMARK_CSS_OK;
  }
  /* item_same() reads the first block's registry and allocator, which are the second's too (a block is cloned or made from one document) */
  (void)y;
  return item_same(x, a, b->outcome, b->wide, b->set, b->important, same);
}

static int cust_name_cmp(const void * a, const void * b) {
  const GMARK_CSS_String * x = a;
  const GMARK_CSS_String * y = b;
  const size_t m = x->length < y->length ? x->length : y->length;
  const int c = m ? memcmp(x->data, y->data, m) : 0;
  if (c) {
    return c;
  }
  return x->length < y->length ? -1 : x->length > y->length ? 1 : 0;
}

static int id_cmp(const void * a, const void * b) {
  const GMARK_CSS_Property_Id x = *(const GMARK_CSS_Property_Id *)a;
  const GMARK_CSS_Property_Id y = *(const GMARK_CSS_Property_Id *)b;
  return x < y ? -1 : x > y ? 1 : 0;
}

void css_block_diff_free(css_block_delta * diff) {
  if (diff) {
    GMARK_Allocator a = diff->alloc;
    gmark_allocator_free(&a, diff->ids);
    gmark_allocator_free(&a, diff->customs);
    memset(diff, 0, sizeof *diff);
  }
}

GMARK_CSS_Status css_block_diff(GMARK_CSS_Declaration_Block * from, GMARK_CSS_Declaration_Block * to, css_block_delta * diff) {
  memset(diff, 0, sizeof *diff);
  diff->alloc = from->alloc;
  GMARK_CSS_Status st = index_ready(from, 0);
  if (st == GMARK_CSS_OK) {
    st = index_ready(to, 0);
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const size_t cap = from->live + to->live;
  GMARK_Allocator a = from->alloc;
  if (cap) {
    diff->ids = gmark_allocator_malloc(&a, cap * sizeof *diff->ids);
    diff->customs = gmark_allocator_malloc(&a, cap * sizeof *diff->customs);
    if (!diff->ids || !diff->customs) {
      css_block_diff_free(diff);
      return GMARK_CSS_E_OOM;
    }
  }
  for (int pass = 0; pass < 2 && st == GMARK_CSS_OK; pass++) {
    GMARK_CSS_Declaration_Block * x = pass == 0 ? from : to;
    GMARK_CSS_Declaration_Block * y = pass == 0 ? to : from;
    for (size_t i = 0; i < x->count && st == GMARK_CSS_OK; i++) {
      const blk_item * it = &x->items[i];
      if (it->dead) {
        continue;
      }
      const GMARK_CSS_Property_Id key = it->custom_name ? 0 : it->property;
      if (block_lookup(x, key, it->custom_name, it->custom_length) != i + 1) {
        continue;   /* the last declaration of each key counts on both sides */
      }
      const size_t at = block_lookup(y, key, it->custom_name, it->custom_length);
      bool same = false;
      if (at) {
        if (pass == 1) {
          continue;   /* a key both blocks have was judged in the first pass */
        }
        st = items_equal(x, it, y, &y->items[at - 1], &same);
      }
      if (st != GMARK_CSS_OK || same) {
        continue;
      }
      if (it->custom_name) {
        diff->customs[diff->custom_count].data = it->custom_name;
        diff->customs[diff->custom_count].length = it->custom_length;
        diff->custom_count++;
      }
      else {
        diff->ids[diff->id_count++] = it->property;   /* one per key: only the last declaration of a property is judged */
      }
    }
  }
  if (st != GMARK_CSS_OK) {
    css_block_diff_free(diff);
    return st;
  }
  if (diff->id_count > 1) {
    qsort(diff->ids, diff->id_count, sizeof *diff->ids, id_cmp);
  }
  if (diff->custom_count > 1) {
    qsort(diff->customs, diff->custom_count, sizeof *diff->customs, cust_name_cmp);
  }
  return GMARK_CSS_OK;
}

/* ---- serialization ------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_css_block_shorthand_value(const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id shorthand, char ** out,
    size_t * out_length, bool * important) {
  if (!block || !out || !out_length) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Property_Id id = gmark_css_registry_resolve_alias(block->registry, shorthand);
  GMARK_CSS_Property_Info info;
  if (!id || !gmark_css_registry_property_info(block->registry, id, &info) || !(info.flags & GMARK_CSS_PROP_SHORTHAND)) {
    return GMARK_CSS_E_INVALID;
  }
  const size_t kept = block_lookup(block, id, NULL, 0);
  if (kept && block->items[kept - 1].opaque) {
    /* a shorthand kept as written is its own value */
    const blk_item * it = &block->items[kept - 1];
    GMARK_Allocator da = *gmark_allocator_default();
    char * copy = gmark_allocator_malloc(&da, it->raw_length + 1);
    if (!copy) {
      return GMARK_CSS_E_OOM;
    }
    memcpy(copy, it->raw, it->raw_length);
    copy[it->raw_length] = '\0';
    *out = copy;
    *out_length = it->raw_length;
    if (important) {
      *important = it->important;
    }
    return GMARK_CSS_OK;
  }
  if (gmark_css_shorthand_kind(block->registry, id) == GMARK_CSS_SHORTHAND_UNIMPLEMENTED) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  GMARK_CSS_Shorthand_Result r;
  memset(&r, 0, sizeof r);
  bool all_wide = false;
  GMARK_CSS_Wide_Keyword wide = GMARK_CSS_WIDE_NONE;
  bool imp = false;
  GMARK_CSS_Status st = css_block_shorthand_text(block, id, &all_wide, &wide, out, out_length, &imp, &r);
  if (st == GMARK_CSS_OK && important) {
    *important = imp;
  }
  return st;
}

GMARK_CSS_Status gmark_css_block_get_property_value(const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, char ** out,
    size_t * out_length, bool * important) {
  if (!block || !out || !out_length) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Property_Id id = gmark_css_registry_resolve_alias(block->registry, property);
  GMARK_CSS_Property_Info info;
  if (!id || !gmark_css_registry_property_info(block->registry, id, &info)) {
    return GMARK_CSS_E_INVALID;
  }
  if (info.flags & GMARK_CSS_PROP_SHORTHAND) {
    return gmark_css_block_shorthand_value(block, id, out, out_length, important);
  }
  const size_t at = block_lookup(block, id, NULL, 0);
  if (at) {
    const blk_item * it = &block->items[at - 1];
    if (important) {
      *important = it->important;
    }
    if (it->opaque) {
      GMARK_Allocator da = *gmark_allocator_default();
      char * copy = gmark_allocator_malloc(&da, it->raw_length + 1);
      if (!copy) {
        return GMARK_CSS_E_OOM;
      }
      memcpy(copy, it->raw, it->raw_length);
      copy[it->raw_length] = '\0';
      *out = copy;
      *out_length = it->raw_length;
      return GMARK_CSS_OK;
    }
    if (it->outcome != GMARK_CSS_PROP_RESULT_PENDING) {
      char * t = NULL;
      size_t n = 0;
      const GMARK_Allocator * da = gmark_allocator_default();
      GMARK_CSS_Status st = css_item_text(block->registry, da, id, it->outcome, it->wide, it->set, &t, &n);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      *out = t;
      *out_length = n;
      return GMARK_CSS_OK;
    }
  }
  GMARK_Allocator a = *gmark_allocator_default();
  char * empty = gmark_allocator_malloc(&a, 1);
  if (!empty) {
    return GMARK_CSS_E_OOM;
  }
  empty[0] = '\0';
  *out = empty;
  *out_length = 0;
  if (important) {
    *important = false;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_block_text(const GMARK_CSS_Declaration_Block * block, tbuf * out);

GMARK_CSS_Status gmark_css_block_serialize(const GMARK_CSS_Declaration_Block * block, const GMARK_Tree_Sink * sink) {
  if (!block || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  tbuf out;
  tb_init(&out, &block->alloc);
  GMARK_CSS_Status st = css_block_text(block, &out);
  if (st == GMARK_CSS_OK && out.len > block->options.max_output_bytes) {
    st = GMARK_CSS_E_LIMIT_OUTPUT;
  }
  if (st == GMARK_CSS_OK && out.len && sink->write(sink->user, out.data, out.len) != GMARK_TREE_OK) {
    st = GMARK_CSS_E_WRITE;
  }
  tb_free(&out);
  return st;
}

GMARK_CSS_Status gmark_css_block_serialize_buffer(const GMARK_CSS_Declaration_Block * block, char ** out, size_t * out_length) {
  if (!block || !out || !out_length) {
    return GMARK_CSS_E_INVALID;
  }
  tbuf b;
  tb_init(&b, gmark_allocator_default());
  GMARK_CSS_Status st = css_block_text(block, &b);
  if (st == GMARK_CSS_OK && b.len > block->options.max_output_bytes) {
    st = GMARK_CSS_E_LIMIT_OUTPUT;
  }
  if (st != GMARK_CSS_OK) {
    tb_free(&b);
    return st;
  }
  size_t n = 0;
  char * s = tb_take(&b, &n);
  if (!s) {
    return GMARK_CSS_E_OOM;
  }
  *out = s;
  *out_length = n;
  return GMARK_CSS_OK;
}
