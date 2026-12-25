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
 * The rule object (css_cssom_rule.h): its source (one syntax tree and the text it indexes, shared by the rules of one parse), its creation and destruction, the identity and
 * the keep-alive that the object base gives it, the parent chain from which `parent_sheet` is derived, the lazy declaration block and the hook that makes a mutation of it a
 * mutation of the rule and of its sheet.
 */

#include "cssom_typed.h"
#include <string.h>

#include "css_internal.h"
#include "css_shorthand_internal.h"
#include "cssom_rule_internal.h"

/* ---- the source ------------------------------------------------------------------------------------------------------------------------------ */

GMARK_CSS_Status css_source_new(css_core * core, GMARK_CSS_Tree * tree, char * text, size_t text_length, css_source ** out) {
  GMARK_Allocator a = core->alloc;
  const size_t tree_bytes = gmark_css_tree_bytes(tree);
  const size_t held = tree_bytes + (text ? text_length + 1 : 0);
  const size_t bytes = sizeof(css_source) + held;
  GMARK_CSS_Status st = css_core_room_bytes(core, bytes);
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&a, text);
    return st;
  }
  css_source * s = gmark_allocator_calloc(&a, 1, sizeof *s);
  if (!s) {
    gmark_allocator_free(&a, text);
    return GMARK_CSS_E_OOM;
  }
  s->refs = 1;
  s->core = core;
  s->tree = gmark_css_tree_retain(tree);
  s->text = text;
  s->text_length = text_length;
  s->id = core->next_id++;
  s->bytes = bytes;
  core->counters.live_bytes += bytes;
  core->counters.tree_bytes += held;
  css_core_retain(core);
  *out = s;
  return GMARK_CSS_OK;
}

void css_source_set_ns(css_source * source, css_ns_env * env) {
  css_ns_env * old = source->ns;
  source->ns = css_ns_env_retain(env);
  css_ns_env_release(old);
}

css_source * css_source_retain(css_source * source) {
  if (source) {
    source->refs++;
  }
  return source;
}

void css_source_release(css_source * source) {
  if (!source || --source->refs != 0) {
    return;
  }
  css_core * core = source->core;
  GMARK_Allocator a = core->alloc;
  const size_t held = source->bytes - sizeof(css_source);
  core->counters.live_bytes -= source->bytes;
  core->counters.tree_bytes -= held;
  css_ns_env_release(source->ns);
  gmark_css_tree_free(source->tree);
  gmark_allocator_free(&a, source->text);
  gmark_allocator_free(&a, source);
  css_core_release(core);
}

/* ---- the rule -------------------------------------------------------------------------------------------------------------------------------- */

static void rule_destroy(css_obj * o) {
  css_rule * r = css_rule_from_obj(o);
  GMARK_Allocator a = o->core->alloc;
  css_rule_drop_cache(r);
  if (r->import_sheet) {
    r->import_sheet->owner_rule = NULL;
    css_obj_release_internal(&r->import_sheet->obj);
  }
  css_rule_list_release_all(&r->rules);
  if (r->style) {
    r->style->owner = NULL;
    css_obj_release_internal(&r->style->obj);
  }
  css_media_owner_gone(&r->media);
  css_media_read_drop(&r->obj, &r->media_read, false);
  css_media_read_drop(&r->obj, &r->media_read_next, false);
  css_source_release(r->source);
  gmark_allocator_free(&a, r);
}

GMARK_CSS_Status css_rule_create(css_core * core, GMARK_CSSOM_Rule_Kind kind, css_source * source, const GMARK_CSS_Rule * node, const GMARK_CSS_Declaration * run, size_t run_count,
    bool nested, css_rule ** out) {
  GMARK_CSS_Status st = css_core_room(core, sizeof(css_rule));
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_Allocator a = core->alloc;
  css_rule * r = gmark_allocator_calloc(&a, 1, sizeof *r);
  if (!r) {
    return GMARK_CSS_E_OOM;
  }
  css_obj_init(&r->obj, core, GMARK_CSSOM_OBJECT_RULE, 1, 0, sizeof *r, rule_destroy);
  r->kind = (uint8_t)kind;
  r->source_kind = GMARK_CSSOM_SOURCE_PARSED;
  r->has_block = css_kind_has_forms(kind) && node && node->has_block;
  r->nested = nested;
  r->size = 1;
  r->rules.owner = &r->obj;
  r->source = css_source_retain(source);
  r->node = node;
  r->run = run;
  r->run_count = run_count;
  /* a prelude read from the text keeps the queries that are not written as the model writes them (`( a )`): the browsers keep the text of a <general-enclosed> */
  st = css_rule_read_from_source(r);
  if (st != GMARK_CSS_OK) {
    css_obj_release_internal(&r->obj);
    return st;
  }
  *out = r;
  return GMARK_CSS_OK;
}

css_sheet * css_rule_sheet(const css_rule * rule) {
  /* the chain of owners: a rule is in a list, whose owner is a rule or the sheet; a rule in no list ends the chain */
  while (rule->list) {
    css_obj * owner = rule->list->owner;
    if (owner->kind == GMARK_CSSOM_OBJECT_SHEET) {
      return css_sheet_from_obj(owner);
    }
    rule = css_rule_from_obj_const(owner);
  }
  return NULL;
}

GMARK_CSS_Span css_rule_span(const css_rule * rule) {
  if (rule->node) {
    return rule->node->span;
  }
  GMARK_CSS_Span s;
  memset(&s, 0, sizeof s);
  if (rule->run && rule->run_count) {
    s = rule->run[0].span;
    s.end = rule->run[rule->run_count - 1].span.end;
  }
  return s;
}

bool css_rule_declarations(const css_rule * rule, const GMARK_CSS_Declaration ** declarations, size_t * count) {
  switch ((GMARK_CSSOM_Rule_Kind)rule->kind) {
  case GMARK_CSSOM_RULE_STYLE:
    *declarations = rule->node->declarations;
    *count = rule->node->declaration_count;
    return true;
  case GMARK_CSSOM_RULE_NESTED_DECLARATIONS:
  case GMARK_CSSOM_RULE_FUNCTION_DECLARATIONS:
    if (rule->node) {
      *declarations = rule->node->declarations;
      *count = rule->node->declaration_count;
    }
    else {
      *declarations = rule->run;
      *count = rule->run_count;
    }
    return true;
  default:
    return false;
  }
}

/* ---- the public object ------------------------------------------------------------------------------------------------------------------------ */

GMARK_CSSOM_Rule * gmark_cssom_rule_retain(GMARK_CSSOM_Rule * rule) {
  if (rule) {
    css_obj_retain_external(&rule->obj);
  }
  return rule;
}

void gmark_cssom_rule_release(GMARK_CSSOM_Rule * rule) {
  if (rule) {
    css_obj_release_external(&rule->obj);
  }
}

GMARK_CSSOM_Rule_Kind gmark_cssom_rule_kind(const GMARK_CSSOM_Rule * rule) {
  return rule ? (GMARK_CSSOM_Rule_Kind)rule->kind : GMARK_CSSOM_RULE_UNKNOWN;
}

unsigned gmark_cssom_rule_type(const GMARK_CSSOM_Rule * rule) {
  return rule ? css_kind((GMARK_CSSOM_Rule_Kind)rule->kind)->legacy_type : 0;
}

const char * gmark_cssom_rule_interface_name(const GMARK_CSSOM_Rule * rule) {
  if (!rule) {
    return "CSSRule";
  }
  const char * name = css_kind((GMARK_CSSOM_Rule_Kind)rule->kind)->iface;
  if (rule->kind == GMARK_CSSOM_RULE_LAYER) {
    return rule->has_block ? "CSSLayerBlockRule" : "CSSLayerStatementRule";
  }
  if (rule->kind == GMARK_CSSOM_RULE_APPLY) {
    return rule->has_block ? "CSSApplyBlockRule" : "CSSApplyStatementRule";
  }
  if (rule->kind == GMARK_CSSOM_RULE_CONTENTS) {
    return rule->has_block ? "CSSContentsBlockRule" : "CSSContentsStatementRule";
  }
  return name[0] ? name : "CSSRule";
}

uint64_t gmark_cssom_rule_id(const GMARK_CSSOM_Rule * rule) {
  return rule ? rule->obj.id : 0;
}

uint64_t gmark_cssom_rule_version(const GMARK_CSSOM_Rule * rule) {
  return rule ? rule->version : 0;
}

bool gmark_cssom_rule_has_block(const GMARK_CSSOM_Rule * rule) {
  return rule && rule->has_block;
}

GMARK_CSSOM_Rule * gmark_cssom_rule_parent_rule(const GMARK_CSSOM_Rule * rule) {
  if (!rule || !rule->list || rule->list->owner->kind != GMARK_CSSOM_OBJECT_RULE) {
    return NULL;
  }
  return gmark_cssom_rule_retain(css_rule_from_obj(rule->list->owner));
}

GMARK_CSSOM_Sheet * gmark_cssom_rule_parent_sheet(const GMARK_CSSOM_Rule * rule) {
  css_sheet * s = rule ? css_rule_sheet(rule) : NULL;
  if (s) {
    css_obj_retain_external(&s->obj);
  }
  return s;
}

bool gmark_cssom_rule_detached(const GMARK_CSSOM_Rule * rule) {
  return !rule || css_rule_sheet(rule) == NULL;
}

const GMARK_CSSOM_Rule_List * gmark_cssom_rule_css_rules(const GMARK_CSSOM_Rule * rule) {
  if (!rule) {
    return NULL;
  }
  const unsigned flags = css_kind((GMARK_CSSOM_Rule_Kind)rule->kind)->flags;
  if (!(flags & CSS_KIND_LIST_ANY)) {
    return NULL;
  }
  if (css_kind_has_forms((GMARK_CSSOM_Rule_Kind)rule->kind) && !rule->has_block) {
    return NULL;
  }
  return &rule->rules;
}

GMARK_CSS_Status gmark_cssom_rule_source(const GMARK_CSSOM_Rule * rule, GMARK_CSSOM_Source_Info * out) {
  if (!rule || !out) {
    return GMARK_CSS_E_INVALID;
  }
  out->kind = (GMARK_CSSOM_Source_Kind)rule->source_kind;
  out->source_id = rule->source ? rule->source->id : 0;
  out->span = css_rule_span(rule);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_rule_source_text(const GMARK_CSSOM_Rule * rule, char ** out, size_t * length) {
  if (!rule || !out) {
    return GMARK_CSS_E_INVALID;
  }
  if (rule->source_kind != GMARK_CSSOM_SOURCE_PARSED || !rule->source || !rule->source->text) {
    return GMARK_CSS_E_INVALID_STATE;
  }
  const GMARK_CSS_Span span = css_rule_span(rule);
  if (span.end < span.offset || span.end > rule->source->text_length) {
    return GMARK_CSS_E_INVALID_STATE;
  }
  char * copy = css_core_dup(rule->obj.core, rule->source->text + span.offset, span.end - span.offset);
  if (!copy) {
    return GMARK_CSS_E_OOM;
  }
  *out = copy;
  if (length) {
    *length = span.end - span.offset;
  }
  return GMARK_CSS_OK;
}

/* ---- the list --------------------------------------------------------------------------------------------------------------------------------- */

size_t gmark_cssom_rule_list_length(const GMARK_CSSOM_Rule_List * list) {
  return list ? list->count : 0;
}

GMARK_CSSOM_Rule * gmark_cssom_rule_list_at(const GMARK_CSSOM_Rule_List * list, size_t index) {
  return list ? gmark_cssom_rule_retain(css_rule_list_at(list, index)) : NULL;
}

GMARK_CSSOM_Rule * gmark_cssom_rule_list_first(const GMARK_CSSOM_Rule_List * list) {
  return list ? gmark_cssom_rule_retain(css_rule_list_first(list)) : NULL;
}

GMARK_CSSOM_Rule * gmark_cssom_rule_list_next(const GMARK_CSSOM_Rule_List * list, const GMARK_CSSOM_Rule * rule) {
  if (!list || !rule || rule->list != list) {
    return NULL;
  }
  return gmark_cssom_rule_retain(css_rule_list_next(rule));
}

bool gmark_cssom_rule_list_index_of(const GMARK_CSSOM_Rule_List * list, const GMARK_CSSOM_Rule * rule, size_t * index) {
  if (!list || !rule || rule->list != list) {
    return false;
  }
  if (index) {
    *index = css_rule_list_index_of(rule);
  }
  return true;
}

/* ---- the declaration block of a rule ------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status rule_prepare(css_obj * owner, GMARK_CSSOM_Decl * decl) {
  (void)owner;
  (void)decl;
  return GMARK_CSS_OK;
}

/// After a mutation of the rule's declarations: the rule's version moves, and so does its sheet's; a rule that no sheet holds changes nothing a document can see.
static void rule_commit(css_obj * owner, GMARK_CSSOM_Decl * decl, css_cssom_event * event) {
  (void)decl;
  css_rule * r = css_rule_from_obj(owner);
  css_rule_touch(r);
  event->rule = r;
  event->rule_id = r->obj.id;
  css_sheet * s = css_rule_sheet(r);
  if (s) {
    css_sheet_bump(s);
    event->sheet = s;
    event->sheet_id = s->obj.id;
  }
  else {
    event->silent = true;
  }
}

static const css_decl_owner_ops rule_ops = {rule_prepare, rule_commit};

GMARK_CSS_Status css_run_holds_nothing(css_core * core, GMARK_CSSOM_Rule_Kind kind, const GMARK_CSS_Declaration * declarations, size_t count, bool * nothing) {
  GMARK_CSS_Declaration_Block * block = NULL;
  const GMARK_CSS_Status st = kind == GMARK_CSSOM_RULE_FUNCTION_DECLARATIONS ? css_decl_block_from_function_declarations(core, declarations, count, &block)
      : css_decl_block_from_declarations(core, declarations, count, false, &block);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *nothing = gmark_css_block_count(block) == 0;
  gmark_css_block_free(block);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_rule_build_style(css_rule * r) {
  if (r->style) {
    return GMARK_CSS_OK;
  }
  css_core * core = r->obj.core;
  GMARK_CSS_Declaration_Block * block = NULL;
  css_desc * descs = NULL;
  size_t ndescs = 0;
  const bool typed = css_typed_kind((GMARK_CSSOM_Rule_Kind)r->kind);
  GMARK_CSS_Status st;
  if (typed) {
    st = css_typed_view(r, &block, &descs, &ndescs);
  }
  else {
    const GMARK_CSS_Declaration * decls = NULL;
    size_t n = 0;
    if (!css_rule_declarations(r, &decls, &n)) {
      return GMARK_CSS_E_UNSUPPORTED;
    }
    st = r->kind == GMARK_CSSOM_RULE_FUNCTION_DECLARATIONS ? css_decl_block_from_function_declarations(core, decls, n, &block) : css_decl_block_from_declarations(core, decls, n, false, &block);
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSSOM_Decl * d = NULL;
  st = css_decl_create(core, GMARK_CSSOM_DECL_RULE, 1, 0, r->obj.id, &d);
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(block);
    if (typed) {
      GMARK_Allocator a = core->alloc;
      for (size_t i = 0; i < ndescs; i++) {
        gmark_allocator_free(&a, descs[i].name);
        gmark_allocator_free(&a, descs[i].text);
        gmark_allocator_free(&a, descs[i].exact);
      }
      gmark_allocator_free(&a, descs);
    }
    return st;
  }
  gmark_css_block_free(d->block);
  d->block = block;
  d->typed = typed;
  d->descs = descs;
  d->ndescs = d->capdescs = ndescs;
  d->owner = &r->obj;
  d->ops = &rule_ops;
  css_obj_set_parent(&d->obj, &r->obj);
  r->style = d;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_rule_style(GMARK_CSSOM_Rule * rule, GMARK_CSSOM_Decl ** out) {
  if (!rule || !out) {
    return GMARK_CSS_E_INVALID;
  }
  if (!rule->style) {
    const GMARK_CSS_Status st = css_rule_build_style(rule);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  *out = gmark_cssom_decl_retain(rule->style);
  return GMARK_CSS_OK;
}
