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
 * `style` of a keyframe, a page rule, a margin rule, `@font-face`, `@position-try` and the other rules whose block the typed at-rule model reads (css_cssom_decl.h).
 *
 * The block is a view of the rule: the declarations that are properties are in a declaration block (so that a shorthand expands, `margin: auto` is four declarations and the
 * serialization is the one of every other block), and the descriptors that are not properties (`src`, `size`, `symbols`) are a short list after them. **The rule is the truth.**
 * Every mutation is made on a copy, the rule's own part is written as text from the copy, read again in the rule's place by the same parse a sheet is read with, and the mutation is
 * accepted only if the rule read from that text holds what was set (an `animation-name` in a keyframe, a `transform` that a page does not take, a `src` that is not a source list are
 * dropped by the typed model, and so refused here, with nothing changed). The view is then rebuilt from what the rule came to.
 */

#include <string.h>

#include "css_internal.h"
#include "cssom_typed.h"
#include "css_shorthand_internal.h"

bool css_typed_kind(GMARK_CSSOM_Rule_Kind kind) {
  switch (kind) {
  case GMARK_CSSOM_RULE_KEYFRAME:
  case GMARK_CSSOM_RULE_PAGE:
  case GMARK_CSSOM_RULE_PAGE_MARGIN:
  case GMARK_CSSOM_RULE_FONT_FACE:
  case GMARK_CSSOM_RULE_POSITION_TRY:
  case GMARK_CSSOM_RULE_VIEW_TRANSITION:
  case GMARK_CSSOM_RULE_COUNTER_STYLE:
  case GMARK_CSSOM_RULE_FONT_PALETTE_VALUES:
  case GMARK_CSSOM_RULE_COLOR_PROFILE:
    return true;
  default:
    return false;
  }
}

/* ---- the descriptor list ------------------------------------------------------------------------------------------------------------------ */

static void descs_free(css_core * core, css_desc * d, size_t n) {
  GMARK_Allocator a = core->alloc;
  for (size_t i = 0; i < n; i++) {
    gmark_allocator_free(&a, d[i].name);
    gmark_allocator_free(&a, d[i].text);
    gmark_allocator_free(&a, d[i].exact);
  }
  gmark_allocator_free(&a, d);
}

void css_typed_free(GMARK_CSSOM_Decl * decl) {
  descs_free(decl->obj.core, decl->descs, decl->ndescs);
  decl->descs = NULL;
  decl->ndescs = decl->capdescs = 0;
}

size_t css_typed_desc_count(const GMARK_CSSOM_Decl * decl) {
  return decl->typed ? decl->ndescs : 0;
}

const css_desc * css_typed_desc_find(const GMARK_CSSOM_Decl * decl, const char * name, size_t length) {
  for (size_t i = 0; decl->typed && i < decl->ndescs; i++) {
    if (decl->descs[i].name_length == length && memcmp(decl->descs[i].name, name, length) == 0) {
      return &decl->descs[i];
    }
  }
  return NULL;
}

static GMARK_CSS_Status descs_push(css_core * core, css_desc ** list, size_t * n, size_t * cap, const char * name, size_t name_length, const char * text, size_t text_length,
    const GMARK_CSS_String * exact, bool important) {
  if (*n == *cap) {
    const size_t ncap = *cap ? *cap * 2 : 4;
    GMARK_Allocator a = core->alloc;
    css_desc * grown = gmark_allocator_realloc(&a, *list, ncap * sizeof **list);
    if (!grown) {
      return GMARK_CSS_E_OOM;
    }
    *list = grown;
    *cap = ncap;
  }
  css_desc * d = &(*list)[*n];
  d->name = css_core_dup(core, name, name_length);
  d->text = css_core_dup(core, text, text_length);
  d->exact = css_core_dup(core, exact->data, exact->length);
  if (!d->name || !d->text || !d->exact) {
    GMARK_Allocator a = core->alloc;
    gmark_allocator_free(&a, d->name);
    gmark_allocator_free(&a, d->text);
    gmark_allocator_free(&a, d->exact);
    return GMARK_CSS_E_OOM;
  }
  d->name_length = name_length;
  d->text_length = text_length;
  d->exact_length = exact->length;
  d->important = important;
  (*n)++;
  return GMARK_CSS_OK;
}

/* ---- the view ----------------------------------------------------------------------------------------------------------------------------- */

typedef css_typed_pending view;

static void view_free(css_core * core, view * v) {
  gmark_css_block_free(v->block);
  descs_free(core, v->descs, v->ndescs);
  memset(v, 0, sizeof *v);
}

/// The view of a typed model: its property declarations in a block, its descriptors in a list.
static GMARK_CSS_Status view_from_typed(css_core * core, const GMARK_CSS_Atrule * a, view * v) {
  memset(v, 0, sizeof *v);
  GMARK_CSS_Declaration_Options o = gmark_css_declaration_options_default();
  o.allocator = &core->alloc;
  o.max_declarations = core->config.max_declarations;
  o.max_output_bytes = core->config.max_output_bytes;
  GMARK_CSS_Status st = gmark_css_block_new(core->registry, &o, &v->block);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &core->alloc;
  v->block->parse_mode = true;
  const size_t n = gmark_css_atrule_descriptor_count(a);
  if (n > core->config.max_work) {
    view_free(core, v);
    return GMARK_CSS_E_LIMIT_WORK;
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < n; i++) {
    GMARK_CSS_Atrule_Descriptor d;
    gmark_css_atrule_descriptor_at(a, i, &d);
    if (!d.property) {
      st = descs_push(core, &v->descs, &v->ndescs, &v->capdescs, d.name, d.name_length, d.text.data, d.text.length, &d.exact_text, d.important);
      continue;
    }
    /* a list of declarations is read as CSSOM's declaration block is: a later one of a property replaces the earlier in its place (a shorthand its longhands), and an important one is not
       replaced by one that is not (`margin: 1px; margin-top: 2px` is `margin: 2px 1px 1px` in both browsers) */
    const GMARK_CSS_Property_Value * pending = css_atrule_pending_value(a, i);
    if (pending) {
      /* a longhand pending on a shorthand: its text is the shorthand's, so the value is taken as the typed model has it */
      GMARK_CSS_Shorthand_Result sr;
      st = css_block_set_ex(v->block, pending, d.important, true, NULL, &sr);
      continue;
    }
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    GMARK_CSS_Status add = gmark_css_parse_property_text(core->registry, d.name, d.name_length, d.exact_text.data, d.exact_text.length, &po, &pv);
    if (add == GMARK_CSS_OK && pv.outcome != GMARK_CSS_PROP_RESULT_UNKNOWN && pv.outcome != GMARK_CSS_PROP_RESULT_INVALID) {
      if (d.name_length >= 2 && d.name[0] == '-' && d.name[1] == '-') {
        add = css_custom_name_ok(d.name, d.name_length) ? css_block_set_custom_ex(v->block, d.name, d.name_length, &pv, d.important, true, NULL) : GMARK_CSS_OK;
      }
      else {
        GMARK_CSS_Shorthand_Result sr;
        add = css_block_set_ex(v->block, &pv, d.important, true, NULL, &sr);
      }
    }
    gmark_css_property_value_free(&pv);
    if (add == GMARK_CSS_E_OOM || add == GMARK_CSS_E_LIMIT_DECLARATIONS || add == GMARK_CSS_E_LIMIT_WORK) {
      st = add;   /* anything else is a declaration the block cannot hold: it is not in the view */
    }
  }
  v->block->parse_mode = false;
  if (st != GMARK_CSS_OK) {
    view_free(core, v);
  }
  return st;
}

static GMARK_CSS_Status view_of_rule(css_rule * rule, view * v) {
  GMARK_CSS_Atrule * a = NULL;
  GMARK_CSS_Status st = css_rule_typed(rule->obj.core, rule, false, &a);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = view_from_typed(rule->obj.core, a, v);
  gmark_css_atrule_free(a);
  return st;
}

GMARK_CSS_Status css_typed_view(css_rule * rule, GMARK_CSS_Declaration_Block ** block, css_desc ** descs, size_t * ndescs) {
  view v;
  GMARK_CSS_Status st = view_of_rule(rule, &v);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *block = v.block;
  *descs = v.descs;
  *ndescs = v.ndescs;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_typed_pending_of_own(css_rule * rule, const css_own * own, css_typed_pending * pending) {
  memset(pending, 0, sizeof *pending);
  GMARK_CSSOM_Decl * d = rule->style;
  if (!d || !d->typed) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Atrule * a = NULL;
  GMARK_CSS_Status st = css_own_typed(rule, own, false, &a);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = view_from_typed(rule->obj.core, a, pending);
  gmark_css_atrule_free(a);
  return st;
}

void css_typed_pending_install(css_rule * rule, css_typed_pending * pending) {
  GMARK_CSSOM_Decl * d = rule->style;
  if (!pending->block) {
    return;
  }
  gmark_css_block_free(d->block);
  descs_free(rule->obj.core, d->descs, d->ndescs);
  d->block = pending->block;
  d->descs = pending->descs;
  d->ndescs = pending->ndescs;
  d->capdescs = pending->capdescs;
  memset(pending, 0, sizeof *pending);
}

void css_typed_pending_discard(css_core * core, css_typed_pending * pending) {
  view_free(core, pending);
}

/* ---- names ---------------------------------------------------------------------------------------------------------------------------- */

static css_rule * decl_rule(const GMARK_CSSOM_Decl * decl) {
  return css_rule_from_obj(decl->owner);
}

bool css_typed_is_descriptor(const GMARK_CSSOM_Decl * decl, const char * name, size_t length) {
  if (!decl->typed || !decl->owner || length == 0 || length > 48 || (name[0] == '-' && length > 1 && name[1] == '-')) {
    return false;
  }
  const css_rule * rule = decl_rule(decl);
  char at[64];
  const bool margin = rule->kind == GMARK_CSSOM_RULE_PAGE_MARGIN; /* its one descriptor is of @page in the registry */
  const char * kind = margin ? "page" : css_kind((GMARK_CSSOM_Rule_Kind)rule->kind)->name;
  if (margin && length != 18) {
    return false;
  }
  const size_t kl = strlen(kind);
  if (kl + 2 > sizeof at) {
    return false;
  }
  at[0] = '@';
  memcpy(at + 1, kind, kl + 1);
  const GMARK_CSS_At_Rule_Id id = gmark_css_registry_find_at_rule(at, kl + 1);
  if (!id) {
    return false;
  }
  char lower[48];
  for (size_t i = 0; i < length; i++) {
    lower[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
  }
  if (margin && memcmp(lower, "page-margin-safety", length) != 0) {
    return false;
  }
  const GMARK_CSS_Descriptor_Id did = gmark_css_registry_find_descriptor(id, lower, length);
  GMARK_CSS_Descriptor_Info info;
  return did && gmark_css_registry_descriptor_info(did, &info) && info.kind == GMARK_CSS_DESC_DECLARATION;
}

bool css_typed_idl_name(const char * attribute, size_t length, char * buf, size_t cap, size_t * n) {
  size_t o = 0;
  for (size_t i = 0; i < length; i++) {
    const char c = attribute[i];
    if (c >= 'A' && c <= 'Z') {
      if (o + 2 > cap) {
        return false;
      }
      buf[o++] = '-';
      buf[o++] = (char)(c + 32);
    }
    else {
      if (o + 1 > cap) {
        return false;
      }
      buf[o++] = c;
    }
  }
  *n = o;
  return true;
}

/* ---- candidate text ------------------------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status css_typed_desc_text(const GMARK_CSSOM_Decl * decl, tbuf * out) {
  const bool exact = css_exact_numbers_active();
  for (size_t i = 0; i < decl->ndescs; i++) {
    const css_desc * d = &decl->descs[i];
    if ((out->len && !tb_puts(out, " ")) || !tb_put(out, d->name, d->name_length) || !tb_puts(out, ": ") || !tb_put(out, exact ? d->exact : d->text, exact ? d->exact_length : d->text_length) ||
        !tb_puts(out, d->important ? " !important;" : ";")) {
      return GMARK_CSS_E_OOM;
    }
  }
  return GMARK_CSS_OK;
}

/// The two ways a view differs from another one: the text of its block and its descriptors.
static bool same_view(css_core * core, GMARK_CSS_Declaration_Block * a, const css_desc * da, size_t na, GMARK_CSS_Declaration_Block * b, const css_desc * db, size_t nb, GMARK_CSS_Status * st) {
  *st = GMARK_CSS_OK;
  if (na != nb) {
    return false;
  }
  for (size_t i = 0; i < na; i++) {
    if (da[i].name_length != db[i].name_length || da[i].exact_length != db[i].exact_length || da[i].important != db[i].important || memcmp(da[i].name, db[i].name, da[i].name_length) ||
        memcmp(da[i].exact, db[i].exact, da[i].exact_length)) {
      return false;
    }
  }
  tbuf x, y;
  tb_init(&x, &core->alloc);
  tb_init(&y, &core->alloc);
  css_exact_numbers_enter();
  *st = css_block_text(a, &x);
  if (*st == GMARK_CSS_OK) {
    *st = css_block_text(b, &y);
  }
  css_exact_numbers_leave();
  const bool same = *st == GMARK_CSS_OK && x.len == y.len && (x.len == 0 || memcmp(x.data, y.data, x.len) == 0);
  tb_free(&x);
  tb_free(&y);
  return same;
}

/// Read the rule again from `header { body }`: the candidate and its view. `*refused` when it is not a rule of this kind.
static GMARK_CSS_Status read_candidate(css_rule * rule, const char * body, size_t body_length, const css_lost_list * lost, css_own * own, view * v, bool * refused) {
  css_core * core = rule->obj.core;
  tbuf cand;
  tb_init(&cand, &core->alloc);
  GMARK_CSS_Status st = css_rule_header_text(rule, &cand);
  if (st == GMARK_CSS_OK && (!tb_puts(&cand, " { ") || !tb_put(&cand, body, body_length) || !tb_puts(&cand, " }") || cand.oom)) {
    st = GMARK_CSS_E_OOM;
  }
  if (st != GMARK_CSS_OK) {
    tb_free(&cand);
    return st;
  }
  st = css_own_prepare(rule, cand.data, cand.len, lost, own, refused);
  tb_free(&cand);
  if (st != GMARK_CSS_OK || *refused) {
    return st;
  }
  GMARK_CSS_Atrule * a = NULL;
  st = css_own_typed(rule, own, false, &a);
  if (st == GMARK_CSS_OK) {
    st = view_from_typed(core, a, v);
    gmark_css_atrule_free(a);
  }
  if (st != GMARK_CSS_OK) {
    css_own_discard(own);
  }
  return st;
}

/// Everything about the change is decided: swap the rule's syntax and the view. Infallible.
static void install(GMARK_CSSOM_Decl * decl, css_own * own, view * v) {
  css_core * core = decl->obj.core;
  css_own_swap(decl_rule(decl), own);
  gmark_css_block_free(decl->block);
  descs_free(core, decl->descs, decl->ndescs);
  decl->block = v->block;
  decl->descs = v->descs;
  decl->ndescs = v->ndescs;
  decl->capdescs = v->capdescs;
  memset(v, 0, sizeof *v);
}

GMARK_CSS_Status css_typed_commit_block(GMARK_CSSOM_Decl * decl, GMARK_CSS_Declaration_Block * work, bool * accepted, GMARK_CSSOM_Outcome * out) {
  (void)out;
  css_core * core = decl->obj.core;
  css_rule * rule = decl_rule(decl);
  *accepted = false;
  tbuf body;
  tb_init(&body, &core->alloc);
  css_lost_list lost;
  css_lost_init(&lost, &core->alloc);
  css_exact_numbers_enter();   /* the rule is read again from this text */
  GMARK_CSS_Status st = css_block_text_pending(work, &body, &lost);
  if (st == GMARK_CSS_OK) {
    st = css_typed_desc_text(decl, &body);
  }
  css_exact_numbers_leave();
  if (st == GMARK_CSS_OK && body.oom) {
    st = GMARK_CSS_E_OOM;
  }
  css_own own;
  view v;
  bool refused = false;
  memset(&v, 0, sizeof v);
  if (st == GMARK_CSS_OK) {
    st = read_candidate(rule, body.data ? body.data : "", body.len, &lost, &own, &v, &refused);
  }
  tb_free(&body);
  css_lost_free(&lost);
  if (st != GMARK_CSS_OK || refused) {
    gmark_css_block_free(work);
    return st;
  }
  GMARK_CSS_Status cmp = GMARK_CSS_OK;
  /* the rule read again must hold exactly the declarations of the copy: a declaration it dropped is a declaration it refused */
  if (!same_view(core, work, decl->descs, decl->ndescs, v.block, v.descs, v.ndescs, &cmp) || cmp != GMARK_CSS_OK) {
    view_free(core, &v);
    css_own_discard(&own);
    gmark_css_block_free(work);
    return cmp;
  }
  gmark_css_block_free(work);
  install(decl, &own, &v);
  *accepted = true;
  return GMARK_CSS_OK;
}

static void ignore_value(GMARK_CSSOM_Outcome * out, const char * detail) {
  if (out) {
    out->kind = GMARK_CSSOM_IGNORED_INVALID_VALUE;
    out->detail = detail;
  }
}

GMARK_CSS_Status css_typed_set_descriptor(GMARK_CSSOM_Decl * decl, const char * name, size_t length, const char * value, size_t value_length, bool important, GMARK_CSSOM_Outcome * out) {
  css_core * core = decl->obj.core;
  css_rule * rule = decl_rule(decl);
  char lower[48];
  for (size_t i = 0; i < length; i++) {
    lower[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
  }
  tbuf body;
  tb_init(&body, &core->alloc);
  css_lost_list lost;
  css_lost_init(&lost, &core->alloc);
  css_exact_numbers_enter();   /* the rule is read again from this text */
  GMARK_CSS_Status st = css_block_text_pending(decl->block, &body, &lost);
  css_exact_numbers_leave();
  bool placed = false;
  for (size_t i = 0; st == GMARK_CSS_OK && i < decl->ndescs; i++) {
    const css_desc * d = &decl->descs[i];
    const bool same = d->name_length == length && memcmp(d->name, lower, length) == 0;
    placed = placed || same;
    if ((body.len && !tb_puts(&body, " ")) || !tb_put(&body, d->name, d->name_length) || !tb_puts(&body, ": ") || !tb_put(&body, same ? value : d->exact, same ? value_length : d->exact_length) ||
        !tb_puts(&body, (same ? important : d->important) ? " !important;" : ";")) {
      st = GMARK_CSS_E_OOM;
    }
  }
  if (st == GMARK_CSS_OK && !placed &&
      ((body.len && !tb_puts(&body, " ")) || !tb_put(&body, lower, length) || !tb_puts(&body, ": ") || !tb_put(&body, value, value_length) || !tb_puts(&body, important ? " !important;" : ";"))) {
    st = GMARK_CSS_E_OOM;
  }
  css_own own;
  view v;
  bool refused = false;
  memset(&v, 0, sizeof v);
  if (st == GMARK_CSS_OK && body.oom) {
    st = GMARK_CSS_E_OOM;
  }
  if (st == GMARK_CSS_OK) {
    st = read_candidate(rule, body.data ? body.data : "", body.len, &lost, &own, &v, &refused);
  }
  tb_free(&body);
  css_lost_free(&lost);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const css_desc * now = NULL;
  for (size_t i = 0; !refused && i < v.ndescs; i++) {
    if (v.descs[i].name_length == length && memcmp(v.descs[i].name, lower, length) == 0) {
      now = &v.descs[i];
    }
  }
  if (refused || !now) {
    if (!refused) {
      view_free(core, &v);
      css_own_discard(&own);
    }
    ignore_value(out, "the value is not valid for the descriptor");
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Status cmp = GMARK_CSS_OK;
  if (same_view(core, decl->block, decl->descs, decl->ndescs, v.block, v.descs, v.ndescs, &cmp) && cmp == GMARK_CSS_OK) {
    view_free(core, &v);
    css_own_discard(&own);
    return GMARK_CSS_OK;   /* what the rule already says */
  }
  if (cmp != GMARK_CSS_OK) {
    view_free(core, &v);
    css_own_discard(&own);
    return cmp;
  }
  install(decl, &own, &v);
  css_decl_finish_change(decl, NULL, 0, NULL, 0, false, out);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_typed_remove_descriptor(GMARK_CSSOM_Decl * decl, const char * name, size_t length, GMARK_CSSOM_Outcome * out) {
  css_core * core = decl->obj.core;
  css_rule * rule = decl_rule(decl);
  char lower[48];
  for (size_t i = 0; i < length; i++) {
    lower[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
  }
  if (!css_typed_desc_find(decl, lower, length)) {
    return GMARK_CSS_OK;
  }
  tbuf body;
  tb_init(&body, &core->alloc);
  css_lost_list lost;
  css_lost_init(&lost, &core->alloc);
  css_exact_numbers_enter();   /* the rule is read again from this text */
  GMARK_CSS_Status st = css_block_text_pending(decl->block, &body, &lost);
  css_exact_numbers_leave();
  for (size_t i = 0; st == GMARK_CSS_OK && i < decl->ndescs; i++) {
    const css_desc * d = &decl->descs[i];
    if (d->name_length == length && memcmp(d->name, lower, length) == 0) {
      continue;
    }
    if ((body.len && !tb_puts(&body, " ")) || !tb_put(&body, d->name, d->name_length) || !tb_puts(&body, ": ") || !tb_put(&body, d->exact, d->exact_length) ||
        !tb_puts(&body, d->important ? " !important;" : ";")) {
      st = GMARK_CSS_E_OOM;
    }
  }
  css_own own;
  view v;
  bool refused = false;
  memset(&v, 0, sizeof v);
  if (st == GMARK_CSS_OK && body.oom) {
    st = GMARK_CSS_E_OOM;
  }
  if (st == GMARK_CSS_OK) {
    st = read_candidate(rule, body.data ? body.data : "", body.len, &lost, &own, &v, &refused);
  }
  tb_free(&body);
  css_lost_free(&lost);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (refused) {
    return GMARK_CSS_E_INTERNAL;   /* the rule was valid without it */
  }
  install(decl, &own, &v);
  css_decl_finish_change(decl, NULL, 0, NULL, 0, false, out);
  return GMARK_CSS_OK;
}

/// The declaration block a text says for this rule: the text is read as a list of declarations, each one the rule's context refuses is dropped (a property it does not take; `!important` in
/// a keyframe or `@position-try`), and what is left is set one by one as CSSOM's declaration block sets them (a later one replaces the earlier in its place, an important one stays).
static GMARK_CSS_Status block_of_text(css_core * core, const css_rule * rule, const char * text, size_t length, GMARK_CSS_Declaration_Block ** out) {
  if (length > core->config.max_input_bytes) {
    return GMARK_CSS_E_LIMIT_INPUT;
  }
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = &core->alloc;
  po.max_input_bytes = core->config.max_input_bytes;
  po.count_errors_only = true;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Status st = gmark_css_parse_declaration_list(text ? text : "", length, &po, &tree, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Declaration * kept = tree->declaration_count ? gmark_allocator_malloc(&core->alloc, tree->declaration_count * sizeof *kept) : NULL;
  if (tree->declaration_count && !kept) {
    gmark_css_tree_free(tree);
    return GMARK_CSS_E_OOM;
  }
  size_t n = 0;
  for (size_t i = 0; i < tree->declaration_count; i++) {
    const GMARK_CSS_Declaration * d = &tree->declarations[i];
    bool ok = false;
    switch ((GMARK_CSSOM_Rule_Kind)rule->kind) {
    case GMARK_CSSOM_RULE_KEYFRAME: ok = !d->important && css_atrule_property_taken("keyframes", d->name.data, d->name.length); break;
    case GMARK_CSSOM_RULE_POSITION_TRY: ok = !d->important && css_atrule_property_taken("position-try", d->name.data, d->name.length); break;
    case GMARK_CSSOM_RULE_PAGE: ok = css_atrule_property_taken("page", d->name.data, d->name.length); break;
    case GMARK_CSSOM_RULE_PAGE_MARGIN: ok = css_atrule_property_taken(css_atrule_margin_block(rule->node->name.data, rule->node->name.length), d->name.data, d->name.length); break;
    default: break;
    }
    if (ok) {
      kept[n++] = *d;
    }
  }
  st = css_decl_block_from_declarations(core, kept, n, false, out);
  gmark_allocator_free(&core->alloc, kept);
  gmark_css_tree_free(tree);
  return st;
}

GMARK_CSS_Status css_typed_set_css_text(GMARK_CSSOM_Decl * decl, const char * text, size_t length, GMARK_CSSOM_Outcome * out) {
  css_core * core = decl->obj.core;
  css_rule * rule = decl_rule(decl);
  css_own own;
  view v;
  bool refused = false;
  memset(&v, 0, sizeof v);
  GMARK_CSS_Status st = read_candidate(rule, text, length, NULL, &own, &v, &refused);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (refused && length == 0) {
    return GMARK_CSS_E_INTERNAL;
  }
  if (refused) {
    /* text that closes the block (`}`) or opens another rule is not a declaration list: the list is read as the parser reads a declaration list, and what is not one is empty */
    return css_typed_set_css_text(decl, "", 0, out);
  }
  /* The rule keeps the text it is given, and a rule writes its declarations as it holds them: so the text is first made what the declaration block says (`margin: 1px; margin-top: 2px`
     is `margin: 2px 1px 1px`, and a later declaration does not replace an important one), and the rule is read again from that. A text that mixes properties with descriptors keeps the
     order it was written in, which a block of properties followed by the descriptors would not (the rule keeps the text as given: a limit listed in the CSSOM manual). */
  if (v.ndescs == 0) {
    tbuf canon;
    tb_init(&canon, &core->alloc);
    GMARK_CSS_Declaration_Block * parsed = NULL;
    st = block_of_text(core, rule, text, length, &parsed);
    if (st == GMARK_CSS_OK) {
      css_exact_numbers_enter();   /* the rule is read again from this text */
      st = css_block_text(parsed, &canon);
      css_exact_numbers_leave();
    }
    gmark_css_block_free(parsed);
    if (st == GMARK_CSS_OK && canon.oom) {
      st = GMARK_CSS_E_OOM;
    }
    const bool same_text = st == GMARK_CSS_OK && canon.len == length && (length == 0 || memcmp(canon.data, text, length) == 0);
    if (st == GMARK_CSS_OK && !same_text) {
      view_free(core, &v);
      css_own_discard(&own);
      st = read_candidate(rule, canon.data ? canon.data : "", canon.len, NULL, &own, &v, &refused);
      if (st == GMARK_CSS_OK && refused) {
        st = GMARK_CSS_E_INTERNAL;   /* a canonical list is always one */
      }
    }
    tb_free(&canon);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  GMARK_CSS_Status cmp = GMARK_CSS_OK;
  if (same_view(core, decl->block, decl->descs, decl->ndescs, v.block, v.descs, v.ndescs, &cmp) && cmp == GMARK_CSS_OK) {
    view_free(core, &v);
    css_own_discard(&own);
    return GMARK_CSS_OK;
  }
  if (cmp != GMARK_CSS_OK) {
    view_free(core, &v);
    css_own_discard(&own);
    return cmp;
  }
  css_block_delta diff;
  memset(&diff, 0, sizeof diff);
  st = css_block_diff(decl->block, v.block, &diff);
  if (st != GMARK_CSS_OK) {
    view_free(core, &v);
    css_own_discard(&own);
    return st;
  }
  GMARK_CSS_Declaration_Block * old = decl->block;
  css_desc * old_descs = decl->descs;
  const size_t old_n = decl->ndescs;
  decl->block = NULL;
  decl->descs = NULL;
  decl->ndescs = 0;
  install(decl, &own, &v);
  css_decl_finish_change(decl, diff.ids, diff.id_count, diff.customs, diff.custom_count, false, out);
  css_block_diff_free(&diff);
  gmark_css_block_free(old);
  descs_free(core, old_descs, old_n);
  return GMARK_CSS_OK;
}

/// Whether a property can be in the block of this rule at all (the pin's allow and ignore rows; a margin box takes any, a block of descriptors none).
static bool takes_property(const css_rule * rule, const char * name, size_t length) {
  switch ((GMARK_CSSOM_Rule_Kind)rule->kind) {
  case GMARK_CSSOM_RULE_KEYFRAME:
    return css_atrule_property_taken("keyframes", name, length);
  case GMARK_CSSOM_RULE_PAGE:
    return css_atrule_property_taken("page", name, length);
  case GMARK_CSSOM_RULE_POSITION_TRY:
    return css_atrule_property_taken("position-try", name, length);
  case GMARK_CSSOM_RULE_PAGE_MARGIN:
    return true;
  default:
    return false;
  }
}

bool css_typed_has_attribute(const GMARK_CSSOM_Decl * decl, const char * attribute, size_t length) {
  char dashed[64];
  size_t n = 0;
  if (!decl->typed || !decl->owner) {
    return false;
  }
  const css_rule * rule = decl_rule(decl);
  if (css_typed_idl_name(attribute, length, dashed, sizeof dashed, &n) && css_typed_is_descriptor(decl, dashed, n)) {
    return true;
  }
  const char * property = NULL;
  size_t pn = 0;
  if (!css_idl_lookup(attribute, length, &property, &pn)) {
    return false;
  }
  return takes_property(rule, property, pn);
}
