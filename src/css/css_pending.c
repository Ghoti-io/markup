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
 * See css_pending.h.
 */

#include <string.h>

#include "css_internal.h"
#include "css_pending.h"

void css_lost_init(css_lost_list * list, const GMARK_Allocator * alloc) {
  memset(list, 0, sizeof *list);
  list->alloc = *alloc;
}

void css_lost_free(css_lost_list * list) {
  for (size_t i = 0; i < list->count; i++) {
    gmark_allocator_free(&list->alloc, list->items[i].text);
  }
  gmark_allocator_free(&list->alloc, list->items);
  list->items = NULL;
  list->count = list->cap = 0;
}

bool css_lost_add(css_lost_list * list, GMARK_CSS_Property_Id property, GMARK_CSS_Property_Id shorthand, const char * text, size_t length) {
  if (list->count == list->cap) {
    const size_t cap = list->cap ? list->cap * 2 : 8;
    css_lost_item * grown = gmark_allocator_realloc(&list->alloc, list->items, cap * sizeof *grown);
    if (!grown) {
      return false;
    }
    list->items = grown;
    list->cap = cap;
  }
  char * copy = gmark_allocator_malloc(&list->alloc, length + 1);
  if (!copy) {
    return false;
  }
  if (length) {
    memcpy(copy, text, length);
  }
  copy[length] = '\0';
  list->items[list->count++] = (css_lost_item){property, shorthand, copy, length};
  return true;
}

/// A rule, or a run of declarations, still to be looked at.
typedef struct {
  const GMARK_CSS_Rule * rule;
  const GMARK_CSS_Declaration * run;
  size_t n;
} patch_frame;

typedef struct {
  GMARK_Allocator alloc;
  patch_frame * at;
  size_t count, cap;
} patch_stack;

static bool patch_push(patch_stack * s, const GMARK_CSS_Rule * rule, const GMARK_CSS_Declaration * run, size_t n) {
  if (s->count == s->cap) {
    const size_t cap = s->cap ? s->cap * 2 : 16;
    patch_frame * grown = gmark_allocator_realloc(&s->alloc, s->at, cap * sizeof *grown);
    if (!grown) {
      return false;
    }
    s->at = grown;
    s->cap = cap;
  }
  s->at[s->count++] = (patch_frame){rule, run, n};
  return true;
}

static bool is_private(const GMARK_CSS_Rule * rule) {
  static const char word[] = "private";
  if (rule->kind != GMARK_CSS_RULE_AT || rule->name.length != sizeof word - 1) {
    return false;
  }
  for (size_t i = 0; i < sizeof word - 1; i++) {
    if ((rule->name.data[i] | 0x20) != word[i]) {
      return false;
    }
  }
  return true;
}

GMARK_CSS_Status css_pending_patch(const GMARK_CSS_Registry * registry, GMARK_CSS_Tree * tree, const css_lost_list * list) {
  if (!list->count) {
    return GMARK_CSS_OK;
  }
  patch_stack s = {list->alloc, NULL, 0, 0};
  css_arena * arena = &tree->internal->arena;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  size_t next = 0;
  /* document order: everything is pushed last first */
  for (size_t i = tree->rule_count; st == GMARK_CSS_OK && i > 0; i--) {
    st = patch_push(&s, &tree->rules[i - 1], NULL, 0) ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  while (st == GMARK_CSS_OK && s.count && next < list->count) {
    const patch_frame f = s.at[--s.count];
    if (f.rule) {
      const GMARK_CSS_Rule * r = f.rule;
      if (is_private(r)) {
        continue;   /* written from its syntax, and nothing in it is a declaration of a block */
      }
      bool ok = true;
      for (size_t i = r->content_count; ok && i > 0; i--) {
        const GMARK_CSS_Block_Item * item = &r->contents[i - 1];
        ok = item->kind == GMARK_CSS_ITEM_RULE ? patch_push(&s, item->rule, NULL, 0) : patch_push(&s, NULL, item->declarations, item->declaration_count);
      }
      for (size_t i = r->rule_count; ok && i > 0; i--) {
        ok = patch_push(&s, &r->rules[i - 1], NULL, 0);
      }
      ok = ok && patch_push(&s, NULL, r->declarations, r->declaration_count);
      st = ok ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
      continue;
    }
    for (size_t i = 0; i < f.n && next < list->count; i++) {
      GMARK_CSS_Declaration * d = (GMARK_CSS_Declaration *)(uintptr_t)&f.run[i];   /* the tree is the library's own */
      const css_lost_item * want = &list->items[next];
      if (d->value_count || gmark_css_registry_find_property(registry, d->name.data, d->name.length) != want->property) {
        continue;
      }
      GMARK_CSS_Component_Value * v = css_arena_alloc(arena, sizeof *v);
      char * text = v ? css_arena_strdup(arena, want->text, want->length) : NULL;
      if (!text) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      memset(v, 0, sizeof *v);
      v->kind = CSS_VALUE_PENDING_FROM;
      v->value.data = text;
      v->value.length = want->length;
      v->delim = (uint32_t)want->shorthand;
      d->value = v;
      d->value_count = 1;
      next++;
    }
  }
  gmark_allocator_free(&s.alloc, s.at);
  return st == GMARK_CSS_OK && next != list->count ? GMARK_CSS_E_INTERNAL : st;
}
