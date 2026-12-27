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
 * The at-rules of a document's sheets in cascade order (css_atrule_set.h). Rules are collected by an iterative walk (no recursion), typed once at freeze, and found through
 * sorted indexes (O(log n) a find, O(n log n) a freeze).
 */

#include <ghoti.io/unicode/case.h>

#include <stdlib.h>
#include <string.h>

#include <ghoti.io/markup/css/css_atrule_set.h>

#include "css_atrule_internal.h"
#include "css_counter_style_internal.h"
#include "css_import_layer.h"

typedef struct {
  GMARK_CSS_Atrule * rule;
  GMARK_CSS_Atrule_Kind kind;
  GMARK_CSS_Layer_Id layer;
  GMARK_CSS_Origin origin;
  size_t rank;        ///< The rank of the layer among those of its origin.
  size_t order;
  size_t tree;
  void * typed;       ///< The face, counter style, keyframes, feature values, palette or color profile (owned).
  size_t pos;         ///< The place in cascade order, from freeze.
  const char * base;  ///< The base URL (in the set's arena), or NULL.
} entry;

typedef struct {
  const char * key;
  size_t key_len;
  const char * key2;  ///< A palette's family key.
  size_t key2_len;
  size_t pos;
  size_t entry;
} name_ref;

struct GMARK_CSS_Atrule_Set {
  GMARK_Allocator alloc;
  const GMARK_CSS_Registry * registry;
  GMARK_CSS_Atrule_Set_Options opt;
  GMARK_CSS_Layer_Registry * layers;
  const GMARK_CSS_Atrule_Set * parent;   ///< The set of the tree scope that holds the host of this one's (gmark_css_atrule_set_set_parent()); borrowed.
  entry * ents;
  size_t n, cap;
  size_t * sorted;        ///< Entry indexes in cascade order.
  bool frozen;
  bool counters_only;     ///< Collect `@counter-style` rules only (css_atrule_set_only_counter_styles()).
  bool custom_media_only;  ///< css_atrule_set_only_custom_media(): the `@custom-media` rules and no others.
  bool resources_only;    ///< Collect the rules css_atrule_set_only_resources() names.
  const char * base;      ///< The base URL of the rules added now (arena), or NULL.
  size_t trees;
  holder * h;             ///< The arena of the indexes and the merged objects.
  name_ref * faces; size_t nfaces;
  name_ref * features; size_t nfeatures;
  GMARK_CSS_Feature_Values ** merged; size_t nmerged;
  name_ref * palettes; size_t npalettes;
  name_ref * profiles; size_t nprofiles;
  name_ref * counters; size_t ncounters;
  GMARK_CSS_Counter_Style ** shadowed; size_t nshadowed;  ///< Of a set with no parent: copies of the predefined styles whose `extends` or `fallback` names this set's rules take (arena).
  name_ref * frames; size_t nframes;
  name_ref * tries; size_t ntries;
  size_t view_transition;  ///< entry index + 1, or 0.
  size_t * pages; size_t npages;
};

GMARK_CSS_Atrule_Set_Options gmark_css_atrule_set_options_default(void) {
  GMARK_CSS_Atrule_Set_Options o;
  memset(&o, 0, sizeof o);
  o.origin = GMARK_CSS_ORIGIN_AUTHOR;
  o.max_rules = 1000000;
  o.max_rule_depth = 4096;
  o.atrule = gmark_css_atrule_options_default();
  return o;
}

GMARK_CSS_Status gmark_css_atrule_set_new(const GMARK_CSS_Registry * registry, const GMARK_CSS_Atrule_Set_Options * options, GMARK_CSS_Atrule_Set ** out) {
  if (!registry || !out) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  GMARK_CSS_Atrule_Set_Options o = options ? *options : gmark_css_atrule_set_options_default();
  const GMARK_CSS_Atrule_Set_Options d = gmark_css_atrule_set_options_default();
  if (!o.max_rules) {
    o.max_rules = d.max_rules;
  }
  if (!o.max_rule_depth) {
    o.max_rule_depth = d.max_rule_depth;
  }
  if (!options || !options->atrule.max_descriptors) {
    o.atrule = d.atrule;
  }
  if (o.origin >= GMARK_CSS_ORIGIN_POSITION_FALLBACK) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_Allocator a = o.allocator ? *o.allocator : *gmark_allocator_default();
  GMARK_CSS_Atrule_Set * s = gmark_allocator_calloc(&a, 1, sizeof *s);
  if (!s) {
    return GMARK_CSS_E_OOM;
  }
  s->alloc = a;
  s->registry = registry;
  s->opt = o;
  s->opt.allocator = &s->alloc;
  s->opt.atrule.allocator = &s->alloc;
  GMARK_CSS_Layer_Options lo = gmark_css_layer_options_default();
  lo.allocator = &s->alloc;
  s->h = holder_new(&s->alloc);
  if (!s->h || gmark_css_layer_registry_new(&lo, &s->layers) != GMARK_CSS_OK) {
    holder_free(s->h);
    gmark_allocator_free(&a, s);
    return GMARK_CSS_E_OOM;
  }
  *out = s;
  return GMARK_CSS_OK;
}

static void free_typed(entry * e) {
  if (!e->typed) {
    return;
  }
  switch (e->kind) {
  case GMARK_CSS_ATRULE_FONT_FACE:
    gmark_css_font_face_free(e->typed);
    break;
  case GMARK_CSS_ATRULE_FONT_FEATURE_VALUES:
    gmark_css_feature_values_free(e->typed);
    break;
  case GMARK_CSS_ATRULE_FONT_PALETTE_VALUES:
    gmark_css_palette_values_free(e->typed);
    break;
  case GMARK_CSS_ATRULE_COLOR_PROFILE:
    gmark_css_color_profile_free(e->typed);
    break;
  case GMARK_CSS_ATRULE_COUNTER_STYLE:
    gmark_css_counter_style_free(e->typed);
    break;
  case GMARK_CSS_ATRULE_KEYFRAMES:
    gmark_css_keyframes_free(e->typed);
    break;
  default:
    break;
  }
  e->typed = NULL;
}

void gmark_css_atrule_set_free(GMARK_CSS_Atrule_Set * s) {
  if (!s) {
    return;
  }
  const GMARK_Allocator a = s->alloc;
  for (size_t i = 0; i < s->n; i++) {
    free_typed(&s->ents[i]);
    gmark_css_atrule_free(s->ents[i].rule);
  }
  gmark_allocator_free(&a, s->ents);
  gmark_allocator_free(&a, s->sorted);
  gmark_allocator_free(&a, s->faces);
  gmark_allocator_free(&a, s->features);
  gmark_allocator_free(&a, s->palettes);
  gmark_allocator_free(&a, s->profiles);
  gmark_allocator_free(&a, s->counters);
  gmark_allocator_free(&a, s->frames);
  gmark_allocator_free(&a, s->tries);
  gmark_allocator_free(&a, s->pages);
  gmark_allocator_free(&a, s->merged);
  gmark_css_layer_registry_free(s->layers);
  holder_free(s->h);
  gmark_allocator_free(&a, s);
}

/* ---- collecting ------------------------------------------------------------------------------------------------------------------------ */

typedef struct {
  const GMARK_CSS_Rule * rules;
  size_t rule_count;
  const GMARK_CSS_Rule * const * pointers;   ///< Instead of `rules`: top-level rules that are nodes of different trees.
  const GMARK_CSS_Block_Item * items;
  size_t item_count;
  size_t pos;
  GMARK_CSS_Layer_Id layer;
  bool unresolved;
  css_chain chain;   ///< The conditional rule chain of this list.
} frame;

static bool rname(const GMARK_CSS_Rule * r, const char * lit) {
  return css_ascii_ieq(&r->name, lit);
}

/// A conditional group rule whose condition says whether the rules inside it are there.
static bool condition_name(const GMARK_CSS_Rule * r) {
  return rname(r, "media") || rname(r, "supports") || rname(r, "when") || rname(r, "else");
}

/// A group rule that does not constrain a name-defining rule inside it: a container query depends on the element (css-conditional-5), and `@scope` and `@starting-style` are about style
/// rules (css-cascade-6: the names of at-rules are not scoped).
static bool plain_group_name(const GMARK_CSS_Rule * r) {
  return rname(r, "container") || rname(r, "scope") || rname(r, "starting-style");
}

void css_atrule_set_only_custom_media(GMARK_CSS_Atrule_Set * s) {
  s->custom_media_only = true;
}

const char * css_atrule_set_custom_media(const GMARK_CSS_Atrule_Set * s, size_t i, size_t * length) {
  return i < s->n ? gmark_css_atrule_prelude_text(s->ents[i].rule, length) : NULL;
}

static bool collected_kind(GMARK_CSS_Atrule_Kind k) {
  switch (k) {
  case GMARK_CSS_ATRULE_FONT_FACE:
  case GMARK_CSS_ATRULE_FONT_FEATURE_VALUES:
  case GMARK_CSS_ATRULE_FONT_PALETTE_VALUES:
  case GMARK_CSS_ATRULE_COLOR_PROFILE:
  case GMARK_CSS_ATRULE_COUNTER_STYLE:
  case GMARK_CSS_ATRULE_KEYFRAMES:
  case GMARK_CSS_ATRULE_VIEW_TRANSITION:
  case GMARK_CSS_ATRULE_POSITION_TRY:
  case GMARK_CSS_ATRULE_PAGE:
    return true;
  default:
    return false;
  }
}

/// The kinds a set of a document's resources holds. A page is the document's: the `@page` rules of a shadow tree's sheets style no page. Nor does a shadow tree's sheet opt the document
/// into view transitions: "the last `@view-transition` rule in |document|" is read from the document's own tree scope. The name of a `@position-try` is a tree-scoped name like a font's.
static bool resource_kind(const GMARK_CSS_Atrule_Set * s, GMARK_CSS_Atrule_Kind kind) {
  switch (kind) {
  case GMARK_CSS_ATRULE_FONT_FACE:
  case GMARK_CSS_ATRULE_FONT_FEATURE_VALUES:
  case GMARK_CSS_ATRULE_FONT_PALETTE_VALUES:
  case GMARK_CSS_ATRULE_COLOR_PROFILE:
  case GMARK_CSS_ATRULE_POSITION_TRY:
    return true;
  case GMARK_CSS_ATRULE_PAGE:
  case GMARK_CSS_ATRULE_VIEW_TRANSITION:
    return s->opt.context == 0;
  default:
    return false;
  }
}

static GMARK_CSS_Status add_entry(GMARK_CSS_Atrule_Set * s, GMARK_CSS_Atrule * a, GMARK_CSS_Layer_Id layer) {
  if (s->n >= s->opt.max_rules) {
    gmark_css_atrule_free(a);
    return GMARK_CSS_E_LIMIT_DESCRIPTORS;
  }
  if (s->n == s->cap) {
    const size_t nc = s->cap ? s->cap * 2 : 16;
    entry * g = gmark_allocator_realloc(&s->alloc, s->ents, nc * sizeof *g);
    if (!g) {
      gmark_css_atrule_free(a);
      return GMARK_CSS_E_OOM;
    }
    s->ents = g;
    s->cap = nc;
  }
  entry * e = &s->ents[s->n];
  memset(e, 0, sizeof *e);
  e->rule = a;
  e->kind = gmark_css_atrule_kind(a);
  e->layer = layer;
  e->origin = s->opt.origin;
  e->order = s->n;
  e->tree = s->trees - 1;
  e->base = s->base;
  s->n++;
  return GMARK_CSS_OK;
}

/// Read the names of an `@layer` prelude: each comma separated group is identifiers joined by `.` with nothing else (Cascading 5, 6.4.2). *valid false: the rule is invalid and
/// declares nothing. With `declare`, each name is declared under `parent`; `*inner` is the layer of a block (the one name, or an anonymous layer).
static GMARK_CSS_Status layer_names(GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Rule * r, GMARK_CSS_Layer_Id parent, bool block, bool declare, GMARK_CSS_Layer_Id * inner, bool * valid) {
  const GMARK_CSS_Component_Value * v = r->prelude;
  const size_t n = r->prelude_count;
  *valid = true;
  size_t i = 0;
  while (i < n && v[i].kind == GMARK_CSS_VALUE_TOKEN && v[i].type == GMARK_CSS_TOKEN_WHITESPACE) {
    i++;
  }
  size_t end = n;
  while (end > i && v[end - 1].kind == GMARK_CSS_VALUE_TOKEN && v[end - 1].type == GMARK_CSS_TOKEN_WHITESPACE) {
    end--;
  }
  if (i == end) {
    if (!block) {
      *valid = false;
      return GMARK_CSS_OK;
    }
    if (declare) {
      return gmark_css_layer_declare_anonymous(s->layers, s->opt.origin, parent, inner, NULL);
    }
    return GMARK_CSS_OK;
  }
  size_t names = 0;
  while (i < end) {
    size_t j = i;
    while (j < end && !(v[j].kind == GMARK_CSS_VALUE_TOKEN && v[j].type == GMARK_CSS_TOKEN_COMMA)) {
      j++;
    }
    size_t a = i, b = j;
    while (a < b && v[a].kind == GMARK_CSS_VALUE_TOKEN && v[a].type == GMARK_CSS_TOKEN_WHITESPACE) {
      a++;
    }
    while (b > a && v[b - 1].kind == GMARK_CSS_VALUE_TOKEN && v[b - 1].type == GMARK_CSS_TOKEN_WHITESPACE) {
      b--;
    }
    bool want_ident = true;
    for (size_t k = a; k < b; k++) {
      const bool ident = v[k].kind == GMARK_CSS_VALUE_TOKEN && v[k].type == GMARK_CSS_TOKEN_IDENT;
      const bool dot = v[k].kind == GMARK_CSS_VALUE_TOKEN && v[k].type == GMARK_CSS_TOKEN_DELIM && v[k].value.length == 1 && v[k].value.data[0] == '.';
      if (want_ident ? !ident : !dot) {
        *valid = false;
        return GMARK_CSS_OK;
      }
      want_ident = !want_ident;
    }
    if (a == b || want_ident) {
      *valid = false;
      return GMARK_CSS_OK;
    }
    names++;
    if (declare) {
      /* each identifier is one segment (an escaped `.` is part of its name), declared under the one before it */
      GMARK_CSS_Layer_Id cur = parent;
      for (size_t k = a; k < b; k++) {
        if (v[k].type != GMARK_CSS_TOKEN_IDENT) {
          continue;
        }
        const GMARK_CSS_Status st = gmark_css_layer_declare_segment(s->layers, s->opt.origin, cur, v[k].value.data, v[k].value.length, &cur, NULL);
        if (st == GMARK_CSS_E_INVALID) {
          *valid = false; /* a CSS-wide keyword or an empty segment: the rule declares nothing more */
          return GMARK_CSS_OK;
        }
        if (st != GMARK_CSS_OK) {
          return st;
        }
      }
      if (block) {
        *inner = cur;
      }
    }
    i = j + 1;
  }
  if (block && names > 1) {
    *valid = false;
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status declare_layers(GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Rule * r, GMARK_CSS_Layer_Id parent, bool block, GMARK_CSS_Layer_Id * inner, bool * valid) {
  GMARK_CSS_Status st = layer_names(s, r, parent, block, false, inner, valid);
  if (st != GMARK_CSS_OK || !*valid) {
    return st;
  }
  return layer_names(s, r, parent, block, true, inner, valid);
}

static GMARK_CSS_Status collect(GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Tree * tree, const GMARK_CSS_Rule * const * pointers, size_t pointer_count, GMARK_CSS_Layer_Id base_layer) {
  s->trees++;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  size_t cap = 16, sp = 0;
  frame * stack = gmark_allocator_malloc(&s->alloc, cap * sizeof *stack);
  if (!stack) {
    return GMARK_CSS_E_OOM;
  }
  memset(&stack[0], 0, sizeof stack[0]);
  stack[0].layer = base_layer;
  if (pointers) {
    stack[0].pointers = pointers;
    stack[0].rule_count = pointer_count;
  }
  else if (tree->kind == GMARK_CSS_TREE_BLOCK_CONTENTS) {
    stack[0].items = tree->items;
    stack[0].item_count = tree->item_count;
  }
  else {
    stack[0].rules = tree->rules;
    stack[0].rule_count = tree->rule_count;
  }
  sp = 1;
  while (status == GMARK_CSS_OK && sp > 0) {
    frame * top = &stack[sp - 1];
    const GMARK_CSS_Rule * rule = NULL;
    if (top->pointers) {
      if (top->pos < top->rule_count) {
        rule = top->pointers[top->pos++];
      }
    }
    else if (top->rules) {
      if (top->pos < top->rule_count) {
        rule = &top->rules[top->pos++];
      }
    }
    else {
      while (top->pos < top->item_count) {
        const GMARK_CSS_Block_Item * it = &top->items[top->pos++];
        if (it->kind == GMARK_CSS_ITEM_RULE) {
          rule = it->rule;
          break;
        }
      }
    }
    if (!rule) {
      sp--;
      continue;
    }
    const int part = css_chain_part(rule);
    if (!css_chain_enter(&top->chain, part) || rule->kind != GMARK_CSS_RULE_AT) {
      continue;
    }
    const bool layer = rname(rule, "layer");
    const bool conditional = condition_name(rule);
    const bool group = conditional || plain_group_name(rule);
    if (layer || group) {
      if (layer && !rule->has_block) {
        bool ok;
        GMARK_CSS_Layer_Id dummy;
        status = declare_layers(s, rule, top->layer, false, &dummy, &ok);
        continue;
      }
      /* an empty rule of a conditional rule chain holds or not like any other, which the rules after it in the chain depend on */
      if (!rule->has_block || (rule->content_count == 0 && !(part && s->opt.conditions))) {
        if (layer && rule->has_block) {
          bool ok;
          GMARK_CSS_Layer_Id dummy = GMARK_CSS_LAYER_NONE;
          status = declare_layers(s, rule, top->layer, true, &dummy, &ok);
        }
        continue;
      }
      GMARK_CSS_Layer_Id inner = top->layer;
      bool unresolved = top->unresolved;
      if (conditional) {
        if (s->opt.conditions) {
          /* the status variant: a rule whose condition could not be evaluated for want of memory is a failure, not a rule that does not hold */
          bool holds = false;
          status = gmark_css_conditions_active_rule_status((void *)s->opt.conditions, rule, &holds);
          if (status != GMARK_CSS_OK) {
            break;
          }
          if (!holds) {
            continue;
          }
          if (part) {
            top->chain.taken = true;
          }
        }
        else {
          unresolved = true;
        }
      }
      else if (layer) {
        bool ok;
        status = declare_layers(s, rule, top->layer, true, &inner, &ok);
        if (status != GMARK_CSS_OK || !ok) {
          continue;
        }
      }
      if (sp >= s->opt.max_rule_depth) {
        status = GMARK_CSS_E_LIMIT_DEPTH;
        break;
      }
      if (sp == cap) {
        frame * g = gmark_allocator_realloc(&s->alloc, stack, cap * 2 * sizeof *g);
        if (!g) {
          status = GMARK_CSS_E_OOM;
          break;
        }
        stack = g;
        cap *= 2;
      }
      memset(&stack[sp], 0, sizeof stack[sp]);
      stack[sp].items = rule->contents;
      stack[sp].item_count = rule->content_count;
      stack[sp].layer = inner;
      stack[sp].unresolved = unresolved;
      sp++;
      continue;
    }
    /* a rule the set may collect */
    char nm[40];
    if (rule->name.length >= sizeof nm) {
      continue;
    }
    memcpy(nm, rule->name.data, rule->name.length);
    nm[rule->name.length] = 0;
    for (size_t i = 0; nm[i]; i++) {
      if (nm[i] >= 'A' && nm[i] <= 'Z') {
        nm[i] = (char)(nm[i] + 32);
      }
    }
    const void * row = css_atrule_row_find(nm, rule->name.length);
    if (!row || (s->custom_media_only ? css_atrule_row_kind(row) != GMARK_CSS_ATRULE_CUSTOM_MEDIA : !collected_kind(css_atrule_row_kind(row))) || (s->opt.keyframes_only && css_atrule_row_kind(row) != GMARK_CSS_ATRULE_KEYFRAMES)) {
      continue;
    }
    if (s->counters_only && css_atrule_row_kind(row) != GMARK_CSS_ATRULE_COUNTER_STYLE) {
      continue;
    }
    if (s->resources_only && !resource_kind(s, css_atrule_row_kind(row))) {
      continue;
    }
    if (top->unresolved) {
      status = GMARK_CSS_E_UNSUPPORTED;
      break;
    }
    GMARK_CSS_Atrule * a = NULL;
    GMARK_CSS_Atrule_Result res;
    status = gmark_css_atrule_parse(s->registry, rule, &s->opt.atrule, &a, &res);
    if (status != GMARK_CSS_OK) {
      break;
    }
    if (!res.valid || !a) {
      gmark_css_atrule_free(a);
      continue;
    }
    status = add_entry(s, a, top->layer);
  }
  gmark_allocator_free(&s->alloc, stack);
  return status;
}

GMARK_CSS_Status gmark_css_atrule_set_add_tree(GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Tree * tree) {
  if (!s || !tree || s->frozen) {
    return GMARK_CSS_E_INVALID;
  }
  return collect(s, tree, NULL, 0, GMARK_CSS_LAYER_NONE);
}

GMARK_CSS_Status gmark_css_atrule_set_add_rules(GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Rule * const * rules, size_t count) {
  if (!s || (!rules && count) || s->frozen) {
    return GMARK_CSS_E_INVALID;
  }
  if (count == 0) {
    return GMARK_CSS_OK;
  }
  return collect(s, NULL, rules, count, GMARK_CSS_LAYER_NONE);
}

void css_atrule_set_only_counter_styles(GMARK_CSS_Atrule_Set * s) {
  s->counters_only = true;
}

void css_atrule_set_only_resources(GMARK_CSS_Atrule_Set * s) {
  s->resources_only = true;
}

GMARK_CSS_Status gmark_css_atrule_set_set_base_url(GMARK_CSS_Atrule_Set * s, const char * base_url) {
  if (!s || s->frozen) {
    return GMARK_CSS_E_INVALID;
  }
  if (!base_url) {
    s->base = NULL;
    return GMARK_CSS_OK;
  }
  if (s->base && strcmp(s->base, base_url) == 0) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_String in = {(char *)(uintptr_t)base_url, strlen(base_url)};
  bool oom = false;
  const GMARK_CSS_String kept = copy_string(s->h, &in, &oom);
  if (oom) {
    return GMARK_CSS_E_OOM;
  }
  s->base = kept.data;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_atrule_set_add_rules_in_layer(GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Rule * const * rules, size_t count, GMARK_CSS_Layer_Id layer) {
  if (!s || (!rules && count) || s->frozen) {
    return GMARK_CSS_E_INVALID;
  }
  return count ? collect(s, NULL, rules, count, layer) : GMARK_CSS_OK;
}

void css_atrule_set_origin(GMARK_CSS_Atrule_Set * s, GMARK_CSS_Origin origin) {
  s->opt.origin = origin;
}

GMARK_CSS_Status css_atrule_set_import_layer(GMARK_CSS_Atrule_Set * s, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid) {
  *valid = false;
  /* read the name as the prelude of an `@layer` block, which is what the import makes of it */
  char * text = gmark_allocator_malloc(&s->alloc, length + 10);
  if (!text) {
    return GMARK_CSS_E_OOM;
  }
  memcpy(text, "@layer ", 7);
  if (length) {
    memcpy(text + 7, name, length);
  }
  memcpy(text + 7 + length, " {}", 3);
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = &s->alloc;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Status st = gmark_css_parse_stylesheet(text, length + 10, &po, &tree, NULL);
  if (st == GMARK_CSS_OK && tree->rule_count == 1 && tree->rules[0].kind == GMARK_CSS_RULE_AT) {
    st = declare_layers(s, &tree->rules[0], parent, true, out, valid);
  }
  gmark_css_tree_free(tree);
  gmark_allocator_free(&s->alloc, text);
  return st;
}

/* ---- freezing -------------------------------------------------------------------------------------------------------------------------- */

/// Orders the entries of a set by the cascade: by origin (a set of one origin unless css_atrule_set_origin() was called), by layer rank, then by the order they were found in. It sorts pointers to the entries so that it needs nothing but its two arguments
/// (a comparator that reads the set from a file-scope variable is a data race between two threads that freeze two sets).
static int cascade_cmp(const void * a, const void * b) {
  const entry * x = *(const entry * const *)a;
  const entry * y = *(const entry * const *)b;
  if (x->origin != y->origin) {
    return x->origin < y->origin ? -1 : 1;   /* the user-agent origin is before the user's, and that before the author's */
  }
  if (x->rank != y->rank) {
    return x->rank < y->rank ? -1 : 1;
  }
  return x->order < y->order ? -1 : (x->order > y->order);
}

static int name_cmp_raw(const char * a, size_t al, const char * b, size_t bl) {
  const size_t m = al < bl ? al : bl;
  const int c = m ? memcmp(a, b, m) : 0;
  if (c) {
    return c;
  }
  return al < bl ? -1 : (al > bl);
}

static int ref_cmp(const void * a, const void * b) {
  const name_ref * x = a;
  const name_ref * y = b;
  int c = name_cmp_raw(x->key, x->key_len, y->key, y->key_len);
  if (!c) {
    c = name_cmp_raw(x->key2, x->key2_len, y->key2, y->key2_len);
  }
  if (c) {
    return c;
  }
  return x->pos < y->pos ? -1 : (x->pos > y->pos);
}

/// The index of the last ref matching (key, key2), or -1.
static long ref_last(const name_ref * refs, size_t n, const char * key, size_t kl, const char * key2, size_t k2l) {
  size_t lo = 0, hi = n;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    int c = name_cmp_raw(refs[mid].key, refs[mid].key_len, key, kl);
    if (!c) {
      c = name_cmp_raw(refs[mid].key2, refs[mid].key2_len, key2, k2l);
    }
    if (c <= 0) {
      lo = mid + 1;
    }
    else {
      hi = mid;
    }
  }
  if (lo == 0) {
    return -1;
  }
  const name_ref * r = &refs[lo - 1];
  if (name_cmp_raw(r->key, r->key_len, key, kl) || name_cmp_raw(r->key2, r->key2_len, key2, k2l)) {
    return -1;
  }
  return (long)(lo - 1);
}

static bool push_ref(GMARK_CSS_Atrule_Set * s, name_ref ** arr, size_t * n, size_t * cap, name_ref r) {
  if (*n == *cap) {
    const size_t nc = *cap ? *cap * 2 : 16;
    name_ref * g = gmark_allocator_realloc(&s->alloc, *arr, nc * sizeof *g);
    if (!g) {
      return false;
    }
    *arr = g;
    *cap = nc;
  }
  (*arr)[(*n)++] = r;
  return true;
}

/// A style takes from the one it extends every descriptor it does not write, with the system, the symbols' owner and what the draft says in words. It writes only those members, so
/// that it may be done again.
static void extend_counter(GMARK_CSS_Counter_Style * c, const GMARK_CSS_Counter_Style * from) {
  c->resolved_system = from->resolved_system;
  c->algorithm = from->algorithm;
  c->base = from->system != GMARK_CSS_COUNTER_EXTENDS ? from : from->base;
  c->fixed_first = from->fixed_first;
  if (!c->has_negative) {
    c->negative_prefix = from->negative_prefix;
    c->negative_suffix = from->negative_suffix;
  }
  if (!c->has_prefix) {
    c->prefix = from->prefix;
  }
  if (!c->has_suffix) {
    c->suffix = from->suffix;
  }
  if (!c->has_range) {
    c->range_auto = from->range_auto;
    c->ranges = from->ranges;
    c->range_count = from->range_count;
  }
  if (!c->has_pad) {
    c->pad_length = from->pad_length;
    c->pad_symbol = from->pad_symbol;
  }
  if (!c->has_fallback) {
    c->fallback = from->fallback;
  }
  if (!c->has_speak_as) {
    c->speak_as = from->speak_as;
  }
}

/// Follow one successor edge of every style (extends in pass 0, fallback in pass 1) as a functional graph: find the cycles, flag their members, and resolve from the end of each path
/// backwards, so the work is linear in the number of styles however long the chains. `ext` is the target outside the graph; `taken` receives, in pass 0, the fallback style an `extends`
/// style takes already resolved from a rule of a tree scope above.
static GMARK_CSS_Status walk_counters(GMARK_CSS_Atrule_Set * s, GMARK_CSS_Counter_Style ** st, size_t n, long * succ, const GMARK_CSS_Counter_Style * const * ext,
    const GMARK_CSS_Counter_Style ** taken, int pass) {
  unsigned char * state = gmark_allocator_calloc(&s->alloc, n, 1);
  size_t * path = gmark_allocator_malloc(&s->alloc, n * sizeof *path);
  size_t * where = gmark_allocator_malloc(&s->alloc, n * sizeof *where);
  if (!state || !path || !where) {
    gmark_allocator_free(&s->alloc, state);
    gmark_allocator_free(&s->alloc, path);
    gmark_allocator_free(&s->alloc, where);
    return GMARK_CSS_E_OOM;
  }
  const GMARK_CSS_Counter_Style * decimal = gmark_css_counter_style_predefined("decimal", 7);
  for (size_t i = 0; i < n; i++) {
    if (state[i]) {
      continue;
    }
    size_t plen = 0;
    size_t cur = i;
    size_t cyc_from = (size_t)-1;
    for (;;) {
      if (state[cur] == 1) {
        cyc_from = where[cur];
        break;
      }
      if (state[cur] == 2) {
        break;
      }
      state[cur] = 1;
      where[cur] = plen;
      path[plen++] = cur;
      if (succ[cur] < 0) {
        break;
      }
      cur = (size_t)succ[cur];
    }
    if (cyc_from != (size_t)-1) {
      for (size_t k = cyc_from; k < plen; k++) {
        if (pass == 0) {
          st[path[k]]->extends_cycle = true;
        }
        else {
          st[path[k]]->fallback_cycle = true;
        }
      }
    }
    for (size_t k = plen; k-- > 0;) {
      const size_t at = path[k];
      GMARK_CSS_Counter_Style * c = st[at];
      if (pass == 1) {
        c->fallback_style = succ[at] >= 0 ? st[(size_t)succ[at]] : (ext[at] ? ext[at] : decimal);
      }
      else if (c->system != GMARK_CSS_COUNTER_EXTENDS) {
        c->resolved_system = c->system;
        c->base = NULL;
      }
      else if (c->extends_cycle) {
        extend_counter(c, decimal);   /* "all of the counter styles participating in the cycle must be treated as if they were extending the decimal counter style" */
      }
      else if (succ[at] >= 0) {
        extend_counter(c, st[(size_t)succ[at]]);
        taken[at] = c->has_fallback ? NULL : taken[(size_t)succ[at]];
      }
      else {
        /* a style of a tree scope above, or a predefined one; an unknown name extends decimal */
        const GMARK_CSS_Counter_Style * from = ext[at] ? ext[at] : decimal;
        extend_counter(c, from);
        /* the `fallback` of an author's rule above is a reference of that rule's tree; the user agent's names a style for whoever extends it */
        taken[at] = c->has_fallback || !from->rule ? NULL : from->fallback_style;
      }
      state[at] = 2;
    }
  }
  gmark_allocator_free(&s->alloc, state);
  gmark_allocator_free(&s->alloc, path);
  gmark_allocator_free(&s->alloc, where);
  return GMARK_CSS_OK;
}

/// The style the rules of this set give a name, or NULL.
static GMARK_CSS_Counter_Style * counter_own(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length) {
  const long i = ref_last(s->counters, s->ncounters, name, length, "", 0);
  return i < 0 ? NULL : s->ents[s->counters[i].entry].typed;
}

/// What a name denotes from the set `s`: the style of the nearest tree scope that has a rule for it ("if no relevant tree-scoped name is found, and the root is a shadow root, then repeat
/// this search in the root's host's node tree (recursively)", CSS Shadow Module 1), else the predefined one, as the outermost set's rules leave it. Only a frozen set has rules. `context` is
/// that of the set whose rule it is, and of the outermost set for a predefined style.
static const GMARK_CSS_Counter_Style * counter_find(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length, uint32_t * context) {
  const GMARK_CSS_Counter_Style * ua = gmark_css_counter_style_predefined(name, length);
  if (ua) {
    name = ua->name.data;
  }
  const GMARK_CSS_Atrule_Set * root = NULL;
  size_t guard = 0;
  for (const GMARK_CSS_Atrule_Set * p = s; p && guard <= 4096; p = p->parent, guard++) {
    root = p;
    if (!p->frozen) {
      continue;
    }
    const GMARK_CSS_Counter_Style * c = counter_own(p, name, length);
    if (c) {
      if (context) {
        *context = p->opt.context;
      }
      return c;
    }
  }
  if (!ua) {
    return NULL;
  }
  if (context && root) {
    *context = root->opt.context;
  }
  for (size_t i = 0; root && root->frozen && i < root->nshadowed; i++) {
    if (!name_cmp_raw(root->shadowed[i]->name.data, root->shadowed[i]->name.length, name, length)) {
      return root->shadowed[i];
    }
  }
  return ua;
}

/// A set with no parent: the user agent's `lower-latin` extends `lower-alpha`, and its `cjk-earthly-branch` falls back to `cjk-decimal`, whichever rule the cascade gives those names
/// ("the predefined ones always lose in the cascade"). Copy each predefined style that reaches a name of this set's rules, to resolve it with them.
static GMARK_CSS_Status shadow_predefined(GMARK_CSS_Atrule_Set * s) {
  bool taken[CSS_COUNTER_STYLE_PREDEFINED_COUNT] = {false};
  size_t count = 0;
  for (bool again = true; again;) {
    again = false;
    for (size_t i = 0; i < CSS_COUNTER_STYLE_PREDEFINED_COUNT; i++) {
      const GMARK_CSS_Counter_Style * p = gmark_css_tbl_counter_styles[i];
      if (taken[i] || counter_own(s, p->name.data, p->name.length)) {
        continue;
      }
      const GMARK_CSS_String * refs[2] = {p->system == GMARK_CSS_COUNTER_EXTENDS ? &p->extends_name : NULL, p->has_fallback ? &p->fallback : NULL};
      for (size_t r = 0; r < 2 && !taken[i]; r++) {
        if (!refs[r]) {
          continue;
        }
        bool reaches = counter_own(s, refs[r]->data, refs[r]->length) != NULL;
        for (size_t k = 0; k < CSS_COUNTER_STYLE_PREDEFINED_COUNT && !reaches; k++) {
          reaches = taken[k] && !name_cmp_raw(gmark_css_tbl_counter_styles[k]->name.data, gmark_css_tbl_counter_styles[k]->name.length, refs[r]->data, refs[r]->length);
        }
        if (reaches) {
          taken[i] = true;
          count++;
          again = true;
        }
      }
    }
  }
  if (!count) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Counter_Style ** list = css_arena_alloc(&s->h->arena, count * sizeof *list);
  if (!list) {
    return GMARK_CSS_E_OOM;
  }
  size_t w = 0;
  for (size_t i = 0; i < CSS_COUNTER_STYLE_PREDEFINED_COUNT; i++) {
    if (!taken[i]) {
      continue;
    }
    list[w] = css_arena_alloc(&s->h->arena, sizeof **list);
    if (!list[w]) {
      return GMARK_CSS_E_OOM;
    }
    *list[w++] = *gmark_css_tbl_counter_styles[i];
  }
  s->shadowed = list;
  s->nshadowed = count;
  return GMARK_CSS_OK;
}

/// Resolve the `extends` and `fallback` chains of the set's styles: within the set, and for a name the set does not define, in the sets above it and the predefined styles. It may be run
/// again (the parent of the set is given or changed after the freeze), so the fields it writes are cleared or rewritten.
static GMARK_CSS_Status resolve_counters(GMARK_CSS_Atrule_Set * s) {
  s->shadowed = NULL;
  s->nshadowed = 0;
  if (!s->ncounters) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Status status = s->parent ? GMARK_CSS_OK : shadow_predefined(s);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  const size_t own = s->ncounters;
  const size_t n = own + s->nshadowed;
  GMARK_CSS_Counter_Style ** st = gmark_allocator_malloc(&s->alloc, n * sizeof *st);
  long * succ = gmark_allocator_malloc(&s->alloc, n * sizeof *succ);
  const GMARK_CSS_Counter_Style ** ext = gmark_allocator_malloc(&s->alloc, n * sizeof *ext);
  const GMARK_CSS_Counter_Style ** taken = gmark_allocator_calloc(&s->alloc, n, sizeof *taken);
  if (!st || !succ || !ext || !taken) {
    status = GMARK_CSS_E_OOM;
  }
  for (size_t i = 0; status == GMARK_CSS_OK && i < n; i++) {
    st[i] = i < own ? s->ents[s->counters[i].entry].typed : s->shadowed[i - own];
    st[i]->extends_cycle = false;
    st[i]->fallback_cycle = false;
    st[i]->fallback_style = NULL;
  }
  for (int pass = 0; pass < 2 && status == GMARK_CSS_OK; pass++) {
    for (size_t i = 0; i < n; i++) {
      const GMARK_CSS_String * nm = pass == 0 ? (st[i]->system == GMARK_CSS_COUNTER_EXTENDS ? &st[i]->extends_name : NULL) : &st[i]->fallback;
      succ[i] = -1;
      ext[i] = NULL;
      if (pass == 1 && taken[i]) {
        ext[i] = taken[i];
        continue;
      }
      if (!nm || !nm->data) {
        continue;
      }
      succ[i] = ref_last(s->counters, own, nm->data, nm->length, "", 0);
      for (size_t k = 0; succ[i] < 0 && k < s->nshadowed; k++) {
        if (!name_cmp_raw(s->shadowed[k]->name.data, s->shadowed[k]->name.length, nm->data, nm->length)) {
          succ[i] = (long)(own + k);
        }
      }
      if (succ[i] < 0) {
        ext[i] = s->parent ? counter_find(s->parent, nm->data, nm->length, NULL) : gmark_css_counter_style_predefined(nm->data, nm->length);
      }
    }
    status = walk_counters(s, st, n, succ, ext, taken, pass);
  }
  gmark_allocator_free(&s->alloc, st);
  gmark_allocator_free(&s->alloc, succ);
  gmark_allocator_free(&s->alloc, ext);
  gmark_allocator_free(&s->alloc, taken);
  return status;
}

typedef struct {
  const char * name;
  size_t name_len;
  size_t order;
  GMARK_CSS_Feature_Value v;
} fv_item;

static int fv_cmp(const void * a, const void * b) {
  const fv_item * x = a;
  const fv_item * y = b;
  const int c = name_cmp_raw(x->name, x->name_len, y->name, y->name_len);
  if (c) {
    return c;
  }
  return x->order < y->order ? -1 : (x->order > y->order);
}

/// Merge the `@font-feature-values` of one family, in cascade order: for each type a later name replaces an earlier one.
static GMARK_CSS_Status merge_features(GMARK_CSS_Atrule_Set * s, size_t first, size_t last) {
  GMARK_CSS_Feature_Values * m = css_arena_alloc(&s->h->arena, sizeof *m);
  GMARK_CSS_String * fam = css_arena_alloc(&s->h->arena, sizeof *fam);
  if (!m || !fam) {
    return GMARK_CSS_E_OOM;
  }
  memset(m, 0, sizeof *m);
  fam->data = s->features[first].key;
  fam->length = s->features[first].key_len;
  m->families = fam;
  m->family_keys = fam;
  m->family_count = 1;
  const GMARK_CSS_Feature_Values * lastv = NULL;
  for (size_t t = 0; t < GMARK_CSS_FEATURE_TYPE_COUNT; t++) {
    size_t total = 0;
    for (size_t r = first; r <= last; r++) {
      const GMARK_CSS_Feature_Values * f = s->ents[s->features[r].entry].typed;
      total += f->value_count[t];
    }
    if (!total) {
      continue;
    }
    fv_item * items = gmark_allocator_malloc(&s->alloc, total * sizeof *items);
    if (!items) {
      return GMARK_CSS_E_OOM;
    }
    size_t n = 0;
    for (size_t r = first; r <= last; r++) {
      const GMARK_CSS_Feature_Values * f = s->ents[s->features[r].entry].typed;
      for (size_t k = 0; k < f->value_count[t]; k++) {
        items[n].name = f->values[t][k].name.data;
        items[n].name_len = f->values[t][k].name.length;
        items[n].order = n;
        items[n].v = f->values[t][k];
        n++;
      }
    }
    qsort(items, n, sizeof *items, fv_cmp);
    GMARK_CSS_Feature_Value * arr = css_arena_alloc(&s->h->arena, n * sizeof *arr);
    if (!arr) {
      gmark_allocator_free(&s->alloc, items);
      return GMARK_CSS_E_OOM;
    }
    size_t w = 0;
    for (size_t k = 0; k < n; k++) {
      if (k + 1 < n && !name_cmp_raw(items[k].name, items[k].name_len, items[k + 1].name, items[k + 1].name_len)) {
        continue;
      }
      arr[w++] = items[k].v;
    }
    gmark_allocator_free(&s->alloc, items);
    m->values[t] = arr;
    m->value_count[t] = w;
  }
  for (size_t r = first; r <= last; r++) {
    const GMARK_CSS_Feature_Values * f = s->ents[s->features[r].entry].typed;
    lastv = f;
    if (f->has_display) {
      m->has_display = true;
      m->display = f->display;
    }
  }
  m->rule = lastv ? lastv->rule : NULL;
  GMARK_CSS_Feature_Values ** g = gmark_allocator_realloc(&s->alloc, s->merged, (s->nmerged + 1) * sizeof *g);
  if (!g) {
    return GMARK_CSS_E_OOM;
  }
  s->merged = g;
  s->merged[s->nmerged++] = m;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_atrule_set_freeze(GMARK_CSS_Atrule_Set * s) {
  if (!s) {
    return GMARK_CSS_E_INVALID;
  }
  if (s->frozen) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Status st = gmark_css_layer_freeze(s->layers);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  for (size_t i = 0; i < s->n; i++) {
    st = gmark_css_layer_rank(s->layers, s->ents[i].origin, s->ents[i].layer, &s->ents[i].rank);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  s->sorted = gmark_allocator_malloc(&s->alloc, (s->n ? s->n : 1) * sizeof *s->sorted);
  if (!s->sorted) {
    return GMARK_CSS_E_OOM;
  }
  if (s->n) {
    const entry ** by = gmark_allocator_malloc(&s->alloc, s->n * sizeof *by);
    if (!by) {
      return GMARK_CSS_E_OOM;
    }
    for (size_t i = 0; i < s->n; i++) {
      by[i] = &s->ents[i];
    }
    qsort(by, s->n, sizeof *by, cascade_cmp);
    for (size_t i = 0; i < s->n; i++) {
      s->sorted[i] = (size_t)(by[i] - s->ents);
    }
    gmark_allocator_free(&s->alloc, by);
  }
  for (size_t p = 0; p < s->n; p++) {
    s->ents[s->sorted[p]].pos = p;
  }
  size_t cf = 0, cft = 0, cp = 0, cc = 0, ccs = 0, ck = 0, ct = 0, cpg = 0;
  bool bad = false;
  for (size_t p = 0; p < s->n && !bad; p++) {
    const size_t ei = s->sorted[p];
    entry * e = &s->ents[ei];
    name_ref r;
    memset(&r, 0, sizeof r);
    r.pos = p;
    r.entry = ei;
    r.key = "";
    r.key2 = "";
    switch (e->kind) {
    case GMARK_CSS_ATRULE_FONT_FACE: {
      GMARK_CSS_Font_Face * f = NULL;
      st = gmark_css_font_face_from_atrule(e->rule, &f);
      if (st != GMARK_CSS_OK) {
        bad = true;
        break;
      }
      e->typed = f;
      if (gmark_css_font_face_defined(f)) {
        r.key = f->family_key.data;
        r.key_len = f->family_key.length;
        bad = !push_ref(s, &s->faces, &s->nfaces, &cf, r);
      }
      break;
    }
    case GMARK_CSS_ATRULE_FONT_FEATURE_VALUES: {
      GMARK_CSS_Feature_Values * f = NULL;
      st = gmark_css_feature_values_from_atrule(e->rule, &f);
      if (st != GMARK_CSS_OK) {
        bad = true;
        break;
      }
      e->typed = f;
      for (size_t k = 0; k < f->family_count && !bad; k++) {
        r.key = f->family_keys[k].data;
        r.key_len = f->family_keys[k].length;
        bad = !push_ref(s, &s->features, &s->nfeatures, &cft, r);
      }
      break;
    }
    case GMARK_CSS_ATRULE_FONT_PALETTE_VALUES: {
      GMARK_CSS_Palette_Values * f = NULL;
      st = gmark_css_palette_values_from_atrule(e->rule, &f);
      if (st != GMARK_CSS_OK) {
        bad = true;
        break;
      }
      e->typed = f;
      for (size_t k = 0; k < f->family_count && !bad; k++) {
        r.key = f->name.data ? f->name.data : "";
        r.key_len = f->name.length;
        r.key2 = f->family_keys[k].data;
        r.key2_len = f->family_keys[k].length;
        bad = !push_ref(s, &s->palettes, &s->npalettes, &cp, r);
      }
      break;
    }
    case GMARK_CSS_ATRULE_COLOR_PROFILE: {
      GMARK_CSS_Color_Profile * f = NULL;
      st = gmark_css_color_profile_from_atrule(e->rule, &f);
      if (st != GMARK_CSS_OK) {
        bad = true;
        break;
      }
      e->typed = f;
      r.key = f->name.data ? f->name.data : "";
      r.key_len = f->name.length;
      bad = !push_ref(s, &s->profiles, &s->nprofiles, &cc, r);
      break;
    }
    case GMARK_CSS_ATRULE_COUNTER_STYLE: {
      GMARK_CSS_Counter_Style * f = NULL;
      st = gmark_css_counter_style_from_atrule(e->rule, &f);
      if (st != GMARK_CSS_OK) {
        bad = true;
        break;
      }
      e->typed = f;
      if (f->valid) {
        r.key = f->name.data ? f->name.data : "";
        r.key_len = f->name.length;
        bad = !push_ref(s, &s->counters, &s->ncounters, &ccs, r);
      }
      break;
    }
    case GMARK_CSS_ATRULE_KEYFRAMES: {
      GMARK_CSS_Keyframes * f = NULL;
      st = gmark_css_keyframes_from_atrule(e->rule, &f);
      if (st != GMARK_CSS_OK) {
        bad = true;
        break;
      }
      e->typed = f;
      r.key = f->name.data ? f->name.data : "";
      r.key_len = f->name.length;
      bad = !push_ref(s, &s->frames, &s->nframes, &ck, r);
      break;
    }
    case GMARK_CSS_ATRULE_POSITION_TRY: {
      GMARK_CSS_String nm;
      if (gmark_css_atrule_name_at(e->rule, 0, &nm, NULL)) {
        r.key = nm.data;
        r.key_len = nm.length;
        bad = !push_ref(s, &s->tries, &s->ntries, &ct, r);
      }
      break;
    }
    case GMARK_CSS_ATRULE_VIEW_TRANSITION:
      s->view_transition = ei + 1;
      break;
    case GMARK_CSS_ATRULE_PAGE: {
      size_t * g = gmark_allocator_realloc(&s->alloc, s->pages, (s->npages + 1) * sizeof *g);
      if (!g) {
        bad = true;
        break;
      }
      s->pages = g;
      s->pages[s->npages++] = ei;
      (void)cpg;
      break;
    }
    default:
      break;
    }
    if (bad && st == GMARK_CSS_OK) {
      st = GMARK_CSS_E_OOM;
    }
  }
  if (bad) {
    return st;
  }
  if (s->nfaces) {
    qsort(s->faces, s->nfaces, sizeof *s->faces, ref_cmp);
  }
  if (s->nfeatures) {
    qsort(s->features, s->nfeatures, sizeof *s->features, ref_cmp);
  }
  if (s->npalettes) {
    qsort(s->palettes, s->npalettes, sizeof *s->palettes, ref_cmp);
  }
  if (s->nprofiles) {
    qsort(s->profiles, s->nprofiles, sizeof *s->profiles, ref_cmp);
  }
  if (s->ncounters) {
    qsort(s->counters, s->ncounters, sizeof *s->counters, ref_cmp);
  }
  if (s->nframes) {
    qsort(s->frames, s->nframes, sizeof *s->frames, ref_cmp);
  }
  if (s->ntries) {
    qsort(s->tries, s->ntries, sizeof *s->tries, ref_cmp);
  }
  st = resolve_counters(s);
  for (size_t i = 0; st == GMARK_CSS_OK && i < s->nfeatures;) {
    size_t j = i;
    while (j + 1 < s->nfeatures && !name_cmp_raw(s->features[j + 1].key, s->features[j + 1].key_len, s->features[i].key, s->features[i].key_len)) {
      j++;
    }
    if (j > i) {
      st = merge_features(s, i, j);
    }
    i = j + 1;
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  s->frozen = true;
  return GMARK_CSS_OK;
}

/* ---- the finds ------------------------------------------------------------------------------------------------------------------------ */

size_t gmark_css_atrule_set_count(const GMARK_CSS_Atrule_Set * s) {
  return s ? s->n : 0;
}

bool gmark_css_atrule_set_entry(const GMARK_CSS_Atrule_Set * s, size_t index, GMARK_CSS_Atrule_Entry * out) {
  if (!s || !s->frozen || !out || index >= s->n) {
    return false;
  }
  const entry * e = &s->ents[s->sorted[index]];
  out->rule = e->rule;
  out->layer = e->layer;
  out->origin = e->origin;
  out->layer_rank = e->rank;
  out->order = e->order;
  out->tree = e->tree;
  out->base_url = e->base;
  return true;
}

const GMARK_CSS_Layer_Registry * gmark_css_atrule_set_layers(const GMARK_CSS_Atrule_Set * s) {
  return s ? s->layers : NULL;
}

size_t gmark_css_atrule_set_family_key(const char * family, size_t length, char * buffer, size_t capacity) {
  size_t n = 0;
  const size_t cap = length * 12 + 16;
  if (!family || !buffer) {
    return 0;
  }
  char * tmp = gmark_allocator_malloc(NULL, cap);
  if (!tmp) {
    return 0;
  }
  if (guni_case_fold_utf8(family, length, GUNI_INVALID_REPLACE, false, NULL, tmp, cap, &n) != GUNI_OK) {
    n = 0;
  }
  if (n && buffer && n <= capacity) {
    memcpy(buffer, tmp, n);
  }
  else {
    n = 0;
  }
  gmark_allocator_free(NULL, tmp);
  return n;
}

/* Each find below is a lookup of a global tree-scoped name: the set's own names first and then, for a name it does not have, those of the tree scope above it, recursively (CSS Shadow Module 1,
   "Tree-Scoped Names and References": "first search only the tree-scoped names associated with the same root as the tree-scoped reference ... repeat this search in the root's host's node
   tree"). A name that the nearer tree has hides the one above whatever it holds: a family a shadow tree defines is not completed by the faces of the document's family of that name. The `*_in`
   forms say the context of the set that had the name, the tree scope that declared the rules and so whose names they refer to. A set that is not frozen has none and the search goes on. */

#define GMARK_ATRULE_CHAIN(set, var) for (size_t guard_ = 0; (var) && guard_ <= 4096; (var) = (var)->parent, guard_++) if ((var)->frozen)

size_t gmark_css_atrule_set_font_faces_in(const GMARK_CSS_Atrule_Set * s, const char * key, size_t kl, const GMARK_CSS_Font_Face ** out, size_t capacity, uint32_t * context) {
  if (!key) {
    return 0;
  }
  GMARK_ATRULE_CHAIN(s, s) {
    const long last = ref_last(s->faces, s->nfaces, key, kl, "", 0);
    if (last < 0) {
      continue;
    }
    size_t first = (size_t)last;
    while (first > 0 && !name_cmp_raw(s->faces[first - 1].key, s->faces[first - 1].key_len, key, kl)) {
      first--;
    }
    const size_t total = (size_t)last - first + 1;
    for (size_t i = 0; out && i < total && i < capacity; i++) {
      out[i] = s->ents[s->faces[first + i].entry].typed;
    }
    if (context) {
      *context = s->opt.context;
    }
    return total;
  }
  return 0;
}

size_t gmark_css_atrule_set_font_faces(const GMARK_CSS_Atrule_Set * s, const char * key, size_t kl, const GMARK_CSS_Font_Face ** out, size_t capacity) {
  return gmark_css_atrule_set_font_faces_in(s, key, kl, out, capacity, NULL);
}

const GMARK_CSS_Feature_Values * gmark_css_atrule_set_feature_values_in(const GMARK_CSS_Atrule_Set * s, const char * key, size_t kl, uint32_t * context) {
  if (!key) {
    return NULL;
  }
  GMARK_ATRULE_CHAIN(s, s) {
    const long last = ref_last(s->features, s->nfeatures, key, kl, "", 0);
    if (last < 0) {
      continue;
    }
    if (context) {
      *context = s->opt.context;
    }
    size_t first = (size_t)last;
    while (first > 0 && !name_cmp_raw(s->features[first - 1].key, s->features[first - 1].key_len, key, kl)) {
      first--;
    }
    if (first == (size_t)last) {
      return s->ents[s->features[last].entry].typed;
    }
    for (size_t lo = 0, hi = s->nmerged; lo < hi;) {
      const size_t mid = lo + (hi - lo) / 2;
      const GMARK_CSS_Feature_Values * f = s->merged[mid];
      const int c = name_cmp_raw(f->family_keys[0].data, f->family_keys[0].length, key, kl);
      if (!c) {
        return f;
      }
      if (c < 0) {
        lo = mid + 1;
      }
      else {
        hi = mid;
      }
    }
    return NULL;
  }
  return NULL;
}

const GMARK_CSS_Feature_Values * gmark_css_atrule_set_feature_values(const GMARK_CSS_Atrule_Set * s, const char * key, size_t kl) {
  return gmark_css_atrule_set_feature_values_in(s, key, kl, NULL);
}

const GMARK_CSS_Palette_Values * gmark_css_atrule_set_palette_values_in(const GMARK_CSS_Atrule_Set * s, const char * name, size_t nl, const char * key, size_t kl, uint32_t * context) {
  if (!name || !key) {
    return NULL;
  }
  GMARK_ATRULE_CHAIN(s, s) {
    const long i = ref_last(s->palettes, s->npalettes, name, nl, key, kl);
    if (i >= 0) {
      if (context) {
        *context = s->opt.context;
      }
      return s->ents[s->palettes[i].entry].typed;
    }
  }
  return NULL;
}

const GMARK_CSS_Palette_Values * gmark_css_atrule_set_palette_values(const GMARK_CSS_Atrule_Set * s, const char * name, size_t nl, const char * key, size_t kl) {
  return gmark_css_atrule_set_palette_values_in(s, name, nl, key, kl, NULL);
}

const GMARK_CSS_Color_Profile * gmark_css_atrule_set_color_profile_in(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length, uint32_t * context) {
  if (!name) {
    return NULL;
  }
  GMARK_ATRULE_CHAIN(s, s) {
    const long i = ref_last(s->profiles, s->nprofiles, name, length, "", 0);
    if (i >= 0) {
      if (context) {
        *context = s->opt.context;
      }
      return s->ents[s->profiles[i].entry].typed;
    }
  }
  return NULL;
}

const GMARK_CSS_Color_Profile * gmark_css_atrule_set_color_profile(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length) {
  return gmark_css_atrule_set_color_profile_in(s, name, length, NULL);
}

const GMARK_CSS_Counter_Style * gmark_css_atrule_set_counter_style_in(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length, uint32_t * context) {
  return s && name ? counter_find(s, name, length, context) : NULL;
}

const GMARK_CSS_Counter_Style * gmark_css_atrule_set_counter_style(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length) {
  return gmark_css_atrule_set_counter_style_in(s, name, length, NULL);
}

GMARK_CSS_Status gmark_css_atrule_set_set_parent(GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Atrule_Set * parent) {
  if (!s) {
    return GMARK_CSS_E_INVALID;
  }
  size_t guard = 0;
  for (const GMARK_CSS_Atrule_Set * p = parent; p; p = p->parent) {
    if (p == s || ++guard > 4096) {
      return GMARK_CSS_E_INVALID;   /* a tree scope is not nested in itself */
    }
  }
  s->parent = parent;
  /* the `extends` and `fallback` names of a counter style that its own set does not define are looked up above it, so a set that is frozen already is resolved again (a parent that is itself given its
     parent later is not followed: link a set to its parent before the sets below it, from the outside in) */
  return s->frozen ? resolve_counters(s) : GMARK_CSS_OK;
}

uint32_t gmark_css_atrule_set_context(const GMARK_CSS_Atrule_Set * s) {
  return s ? s->opt.context : 0;
}

const GMARK_CSS_Keyframes * css_atrule_set_keyframes_from(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length, uint32_t * context, const char ** base_url) {
  if (!name) {
    return NULL;
  }
  /* "first search only the tree-scoped names associated with the same root ... If no relevant tree-scoped name is found, and the root is a shadow root, then repeat this search in the root's
     host's node tree (recursively)": a set that is not frozen has none, and the search goes on to its parent all the same */
  for (size_t guard = 0; s && guard <= 4096; s = s->parent, guard++) {
    if (!s->frozen) {
      continue;
    }
    const long i = ref_last(s->frames, s->nframes, name, length, "", 0);
    if (i >= 0) {
      if (context) {
        *context = s->opt.context;
      }
      if (base_url) {
        *base_url = s->ents[s->frames[i].entry].base;
      }
      return s->ents[s->frames[i].entry].typed;
    }
  }
  return NULL;
}

const GMARK_CSS_Keyframes * gmark_css_atrule_set_keyframes_in(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length, uint32_t * context) {
  return css_atrule_set_keyframes_from(s, name, length, context, NULL);
}

const GMARK_CSS_Keyframes * gmark_css_atrule_set_keyframes(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length) {
  return gmark_css_atrule_set_keyframes_in(s, name, length, NULL);
}

const GMARK_CSS_Atrule * gmark_css_atrule_set_view_transition(const GMARK_CSS_Atrule_Set * s) {
  return s && s->frozen && s->view_transition ? s->ents[s->view_transition - 1].rule : NULL;
}

const GMARK_CSS_Atrule * gmark_css_atrule_set_position_try_in(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length, uint32_t * context) {
  if (!name) {
    return NULL;
  }
  GMARK_ATRULE_CHAIN(s, s) {
    const long i = ref_last(s->tries, s->ntries, name, length, "", 0);
    if (i >= 0) {
      if (context) {
        *context = s->opt.context;
      }
      return s->ents[s->tries[i].entry].rule;
    }
  }
  return NULL;
}

const GMARK_CSS_Atrule * gmark_css_atrule_set_position_try(const GMARK_CSS_Atrule_Set * s, const char * name, size_t length) {
  return gmark_css_atrule_set_position_try_in(s, name, length, NULL);
}

static int match_cmp(const void * a, const void * b) {
  const GMARK_CSS_Page_Match * x = a;
  const GMARK_CSS_Page_Match * y = b;
  if (x->origin != y->origin) {
    return x->origin < y->origin ? -1 : 1;
  }
  if (x->layer_rank != y->layer_rank) {
    return x->layer_rank < y->layer_rank ? -1 : 1;
  }
  const int c = gmark_css_page_specificity_compare(x->specificity, y->specificity);
  if (c) {
    return c;
  }
  return x->order < y->order ? -1 : (x->order > y->order);
}

size_t gmark_css_atrule_set_page_collect(const GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Page_Context * page, GMARK_CSS_Page_Match * out, size_t capacity) {
  if (!s || !s->frozen || !page) {
    return 0;
  }
  size_t total = 0;
  for (size_t i = 0; i < s->npages; i++) {
    const entry * e = &s->ents[s->pages[i]];
    GMARK_CSS_Page_Specificity sp;
    if (!gmark_css_page_matches(e->rule->sels, e->rule->nsels, page, &sp)) {
      continue;
    }
    if (out && total < capacity) {
      out[total].rule = e->rule;
      out[total].specificity = sp;
      out[total].layer = e->layer;
      out[total].layer_rank = e->rank;
      out[total].order = e->order;
      out[total].origin = e->origin;
    }
    total++;
  }
  if (out) {
    qsort(out, total < capacity ? total : capacity, sizeof *out, match_cmp);
  }
  return total;
}

/* ---- the page cascade ------------------------------------------------------------------------------------------ */

/// The margin rule of a name that is the `index`th child of a page rule, or NULL.
static const GMARK_CSS_Atrule * margin_child(const GMARK_CSS_Atrule * page, size_t index, const char * margin, size_t length) {
  const GMARK_CSS_Atrule * kid = page->kids[index];
  if (kid->kind != GMARK_CSS_ATRULE_PAGE_MARGIN || kid->name_len != length) {
    return NULL;
  }
  for (size_t i = 0; i < length; i++) {
    const char a = kid->name[i] >= 'A' && kid->name[i] <= 'Z' ? (char)(kid->name[i] + 32) : kid->name[i];
    const char b = margin[i] >= 'A' && margin[i] <= 'Z' ? (char)(margin[i] + 32) : margin[i];
    if (a != b) {
      return NULL;
    }
  }
  return kid;
}

GMARK_CSS_Status gmark_css_atrule_set_page_candidates(const GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Page_Context * page, const char * margin, size_t margin_length,
    GMARK_CSS_Candidates * candidates, GMARK_CSS_Cascade_Result * result) {
  if (result) {
    memset(result, 0, sizeof *result);
    result->message = gmark_css_status_string(GMARK_CSS_OK);
  }
  if (!s || !s->frozen || !page || !candidates || (!margin && margin_length)) {
    if (result) {
      result->status = GMARK_CSS_E_INVALID;
      result->message = gmark_css_status_string(GMARK_CSS_E_INVALID);
    }
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; st == GMARK_CSS_OK && i < s->npages; i++) {
    const entry * e = &s->ents[s->pages[i]];
    GMARK_CSS_Page_Specificity sp;
    if (!gmark_css_page_matches(e->rule->sels, e->rule->nsels, page, &sp)) {
      continue;
    }
    GMARK_CSS_Cascade_Entry keys;
    memset(&keys, 0, sizeof keys);
    keys.origin = e->origin;
    keys.layer = e->layer;
    keys.specificity = gmark_css_specificity_make(sp.f, sp.g, sp.h);
    keys.rule = (uint32_t)e->order;
    /* the page context's declarations are the rule's own; a margin box's are those of each margin rule of its name, in order */
    size_t place = 0;
    const size_t blocks = margin ? e->rule->nkids : 1;
    for (size_t k = 0; st == GMARK_CSS_OK && k < blocks; k++) {
      const GMARK_CSS_Atrule * block = margin ? margin_child(e->rule, k, margin, margin_length) : e->rule;
      for (size_t d = 0; block && st == GMARK_CSS_OK && d < block->nds; d++, place++) {
        const atrule_desc * ds = &block->ds[d];
        if (!ds->property) {
          continue;
        }
        keys.important = ds->important;
        keys.declaration = (uint32_t)place;
        keys.declaration_id = ds->decl;
        keys.span = ds->span;
        const bool custom = ds->name_len > 2 && ds->name[0] == '-' && ds->name[1] == '-';
        st = custom ? gmark_css_candidates_add_custom(candidates, &keys, ds->name, ds->name_len, &ds->pv, result)
                    : gmark_css_candidates_add(candidates, &keys, &ds->pv, result);
      }
    }
  }
  return st;
}

/// Whether a declaration of importance `important` in the entry `x`, of specificity `xs`, takes the place of one in `y`, which was met before it.
static bool page_outranks(bool important, const entry * x, GMARK_CSS_Page_Specificity xs, bool other_important, const entry * y, GMARK_CSS_Page_Specificity ys) {
  if (important != other_important) {
    return important;
  }
  if (x->origin != y->origin) {
    return (x->origin > y->origin) != important;   /* "!important" reverses the origins, and the layers of one */
  }
  if (x->rank != y->rank) {
    return (x->rank > y->rank) != important;
  }
  const int c = gmark_css_page_specificity_compare(xs, ys);
  return c ? c > 0 : x->order >= y->order;
}

bool gmark_css_atrule_set_page_descriptor(const GMARK_CSS_Atrule_Set * s, const GMARK_CSS_Page_Context * page, const char * margin, size_t margin_length, const char * name, size_t length,
    GMARK_CSS_Atrule_Descriptor * out) {
  if (!s || !s->frozen || !page || (!margin && margin_length) || !name || !out) {
    return false;
  }
  const entry * best = NULL;
  GMARK_CSS_Page_Specificity best_sp = {0, 0, 0};
  GMARK_CSS_Atrule_Descriptor won;
  memset(&won, 0, sizeof won);
  for (size_t i = 0; i < s->npages; i++) {
    const entry * e = &s->ents[s->pages[i]];
    GMARK_CSS_Page_Specificity sp;
    if (!gmark_css_page_matches(e->rule->sels, e->rule->nsels, page, &sp)) {
      continue;
    }
    const size_t blocks = margin ? e->rule->nkids : 1;
    for (size_t b = 0; b < blocks; b++) {
      const GMARK_CSS_Atrule * block = margin ? margin_child(e->rule, b, margin, margin_length) : e->rule;
      for (size_t d = 0; block && d < gmark_css_atrule_descriptor_count(block); d++) {
        GMARK_CSS_Atrule_Descriptor one;
        if (!gmark_css_atrule_descriptor_at(block, d, &one) || one.property || one.name_length != length) {
          continue;
        }
        bool same = true;
        for (size_t k = 0; same && k < length; k++) {
          same = one.name[k] == (name[k] >= 'A' && name[k] <= 'Z' ? (char)(name[k] + 32) : name[k]);
        }
        if (same && (!best || page_outranks(one.important, e, sp, won.important, best, best_sp))) {
          best = e;
          best_sp = sp;
          won = one;
        }
      }
    }
  }
  if (best) {
    *out = won;
  }
  return best != NULL;
}
