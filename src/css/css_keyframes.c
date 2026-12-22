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
 * `@keyframes` as a typed struct (css_keyframes.h): the blocks as written, normalized to one frame per offset in ascending order.
 */

#include <stdlib.h>
#include <string.h>

#include <ghoti.io/markup/css/css_keyframes.h>

#include "css_atrule_internal.h"

typedef struct {
  double offset;
  size_t order;       ///< The block's place among the blocks (document order).
  const GMARK_CSS_Atrule * block;
  bool has_range;     ///< Attached to a named timeline range: `range` and `percent`, and no offset.
  int range;
  double percent;
} slot;

static int slot_cmp(const void * a, const void * b) {
  const slot * x = a;
  const slot * y = b;
  if (x->offset != y->offset) {
    return x->offset < y->offset ? -1 : 1;
  }
  return x->order < y->order ? -1 : (x->order > y->order);
}

void gmark_css_keyframes_free(GMARK_CSS_Keyframes * k) {
  if (k) {
    holder * h = k->priv_;
    const GMARK_Allocator a = h->alloc;
    holder_free(h);
    gmark_allocator_free(&a, k);
  }
}

GMARK_CSS_Status gmark_css_keyframes_from_atrule(const GMARK_CSS_Atrule * rule, GMARK_CSS_Keyframes ** out) {
  if (!rule || !out || gmark_css_atrule_kind(rule) != GMARK_CSS_ATRULE_KEYFRAMES) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  const GMARK_Allocator * al = &rule->alloc;
  GMARK_CSS_Keyframes * k = gmark_allocator_calloc(al, 1, sizeof *k);
  if (!k) {
    return GMARK_CSS_E_OOM;
  }
  holder * h = holder_new(al);
  if (!h) {
    gmark_allocator_free(al, k);
    return GMARK_CSS_E_OOM;
  }
  k->priv_ = h;
  k->rule = rule;
  bool oom = false;
  GMARK_CSS_String nm;
  bool quoted = false;
  if (gmark_css_atrule_name_at(rule, 0, &nm, &quoted)) {
    k->name = copy_string(h, &nm, &oom);
    k->name_is_string = quoted;
  }
  k->block_count = rule->nkids;
  size_t total = 0;
  for (size_t i = 0; i < rule->nkids; i++) {
    total += rule->kids[i]->noffsets;
  }
  slot * slots = gmark_allocator_malloc(al, (total ? total : 1) * sizeof *slots);
  if (!slots) {
    gmark_css_keyframes_free(k);
    return GMARK_CSS_E_OOM;
  }
  size_t n = 0;
  for (size_t i = 0; i < rule->nkids; i++) {
    const GMARK_CSS_Atrule * b = rule->kids[i];
    for (size_t j = 0; j < b->noffsets; j++) {
      memset(&slots[n], 0, sizeof slots[n]);
      if (b->offsets[j] < 0) {
        /* a selector that needs a timeline is attached to a named range; a calculation that needs the element (`sibling-index()`) is not read: a rule is shared by every element that names it */
        if (!b->selrange || !b->selrange[j]) {
          continue;
        }
        slots[n].has_range = true;
        slots[n].range = b->selrange[j];
        slots[n].percent = b->selpct[j];
      }
      else {
        slots[n].offset = b->offsets[j];
      }
      slots[n].order = n;
      slots[n].block = b;
      n++;
    }
  }
  /* the blocks as written, one for each selector that has an offset, before the sort */
  GMARK_CSS_Keyframe * entries = css_arena_alloc(&h->arena, (n ? n : 1) * sizeof *entries);
  if (!entries) {
    oom = true;
  }
  for (size_t i = 0; entries && i < n && !oom; i++) {
    const GMARK_CSS_Atrule * b = slots[i].block;
    GMARK_CSS_Keyframe_Property * arr = css_arena_alloc(&h->arena, (b->nds ? b->nds : 1) * sizeof *arr);
    if (!arr) {
      oom = true;
      break;
    }
    size_t np = 0;
    for (size_t d = 0; d < b->nds; d++) {
      const atrule_desc * ds = &b->ds[d];
      GMARK_CSS_Keyframe_Property p;
      memset(&p, 0, sizeof p);
      p.property = ds->prop;
      p.name.data = ds->name;
      p.name.length = ds->name_len;
      p.text.data = ds->exact ? ds->exact : ds->text;
      p.text.length = ds->exact ? ds->exact_len : ds->text_len;
      p.set = ds->pv.set;
      p.shorthand = ds->pv.pending_from;
      for (size_t q = 0; q < np; q++) {
        if (arr[q].name.length == p.name.length && memcmp(arr[q].name.data, p.name.data, p.name.length) == 0) {
          memmove(&arr[q], &arr[q + 1], (np - q - 1) * sizeof *arr);
          np--;
          break;
        }
      }
      arr[np++] = p;
    }
    entries[i].offset = slots[i].offset;
    entries[i].properties = arr;
    entries[i].property_count = np;
    entries[i].has_range = slots[i].has_range;
    entries[i].range_name = slots[i].range;
    entries[i].range_percent = slots[i].percent;
  }
  /* the normalized list is of the keyframes that have an offset: the ones attached to a named range are placed by the sampler, which knows the timeline */
  size_t keep = 0;
  for (size_t i = 0; i < n; i++) {
    if (!slots[i].has_range) {
      slots[keep++] = slots[i];
    }
  }
  const size_t blocks_total = n;
  n = keep;
  qsort(slots, n, sizeof *slots, slot_cmp);
  GMARK_CSS_Keyframe * frames = css_arena_alloc(&h->arena, (n ? n : 1) * sizeof *frames);
  if (!frames) {
    oom = true;
  }
  size_t nf = 0;
  for (size_t i = 0; frames && i < n && !oom;) {
    size_t j = i;
    size_t props = 0;
    while (j < n && slots[j].offset == slots[i].offset) {
      props += slots[j].block->nds;
      j++;
    }
    GMARK_CSS_Keyframe_Property * arr = css_arena_alloc(&h->arena, (props ? props : 1) * sizeof *arr);
    if (!arr) {
      oom = true;
      break;
    }
    size_t np = 0;
    for (size_t s = i; s < j; s++) {
      const GMARK_CSS_Atrule * b = slots[s].block;
      for (size_t d = 0; d < b->nds; d++) {
        const atrule_desc * ds = &b->ds[d];
        GMARK_CSS_Keyframe_Property p;
        memset(&p, 0, sizeof p);
        p.property = ds->prop;
        p.name.data = ds->name;
        p.name.length = ds->name_len;
        p.text.data = ds->exact ? ds->exact : ds->text;
        p.text.length = ds->exact ? ds->exact_len : ds->text_len;
        p.set = ds->pv.set;
        p.shorthand = ds->pv.pending_from;
        /* a later declaration of a property replaces the earlier one, and takes the place of the later: where a shorthand and a longhand overlap, the order of the declarations decides */
        for (size_t q = 0; q < np; q++) {
          if (arr[q].name.length == p.name.length && memcmp(arr[q].name.data, p.name.data, p.name.length) == 0) {
            memmove(&arr[q], &arr[q + 1], (np - q - 1) * sizeof *arr);
            np--;
            break;
          }
        }
        arr[np++] = p;
      }
    }
    frames[nf].offset = slots[i].offset;
    frames[nf].properties = arr;
    frames[nf].property_count = np;
    nf++;
    i = j;
  }
  gmark_allocator_free(al, slots);
  if (oom) {
    gmark_css_keyframes_free(k);
    return GMARK_CSS_E_OOM;
  }
  k->frames = frames;
  k->frame_count = nf;
  k->blocks = entries;
  k->entry_count = blocks_total;
  *out = k;
  return GMARK_CSS_OK;
}
