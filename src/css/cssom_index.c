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
 * The document's frozen rule index (css_cssom_document.h): the sheets that take part, the tuple the cached index is keyed on, and the registered user-agent and user sheets.
 *
 * **The key.** The index is a function of: the greatest change stamp among every sheet a scope lists (with the sheets they import), the document's structure version, its registration
 * version and the conditions epoch. Every change of a sheet gives it a stamp greater than any given before it, so the greatest stamp of a set changes whenever a member does; a change of
 * the set itself (a sheet listed, taken out, adopted, a scope made, removed or moved) advances the structure version. The key is computed over every listed sheet, disabled ones and ones
 * whose media is false for the conditions included, because it must change when such a sheet is switched on, and a sheet that leaves the set must not leave the key looking the same.
 *
 * **The build** is all or nothing: the index under construction is freed on any failure and the previous one is kept.
 */

#include <stdlib.h>
#include <string.h>

#include "css_link_to.h"
#include "css_condition_internal.h"
#include "css_counter_style_internal.h"
#include "css_creg.h"
#include "css_fndef.h"
#include "css_internal.h"
#include "css_sheet_internal.h"
#include "cssom_computed_internal.h"
#include "cssom_doc_internal.h"

#include <ghoti.io/markup/css/css_html_ua.h>

void css_index_teardown(css_core * core) {
  gmark_css_rule_index_free(core->index);
  core->index = NULL;
  core->index_valid = false;
  for (size_t i = 0; i < core->nregs; i++) {
    gmark_css_sheet_free(core->regs[i].sheet);
    gmark_css_sheet_free(core->regs[i].expanded);
  }
  core->nregs = 0;
  css_hints_teardown(core);
  core->mathml_hints = false;
  core->mathml_extensions = 0;
}

/* ---- the user-agent and user sheets ------------------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_cssom_document_register_sheet(GMARK_CSSOM_Document * document, GMARK_CSS_Origin origin, GMARK_CSS_Sheet * sheet, GMARK_CSSOM_Outcome * outcome) {
  if (!document || !sheet || (origin != GMARK_CSS_ORIGIN_USER_AGENT && origin != GMARK_CSS_ORIGIN_USER)) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  css_outcome_reset(outcome, core);
  GMARK_CSS_Status st = css_cssom_enter(core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  for (size_t i = 0; i < core->nregs; i++) {
    if (core->regs[i].sheet == sheet) {
      return GMARK_CSS_E_INVALID_STATE;
    }
  }
  if (core->nregs == core->capregs) {
    const size_t cap = core->capregs ? core->capregs * 2 : 4;
    css_registered_sheet * grown = gmark_allocator_realloc(&core->alloc, core->regs, cap * sizeof *grown);
    if (!grown) {
      return GMARK_CSS_E_OOM;
    }
    core->regs = grown;
    core->capregs = cap;
  }
  memset(&core->regs[core->nregs], 0, sizeof core->regs[core->nregs]);
  core->regs[core->nregs].sheet = gmark_css_sheet_retain(sheet);
  core->regs[core->nregs].origin = origin;
  core->nregs++;
  core->registration_version++;
  css_cssom_event ev;
  memset(&ev, 0, sizeof ev);
  ev.kind = GMARK_CSSOM_EVENT_SHEET_ADDED;
  if (outcome) {
    outcome->kind = GMARK_CSSOM_CHANGED;
  }
  css_cssom_commit(core, &ev, outcome);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_unregister_sheet(GMARK_CSSOM_Document * document, GMARK_CSS_Sheet * sheet, GMARK_CSSOM_Outcome * outcome) {
  if (!document || !sheet) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  css_outcome_reset(outcome, core);
  GMARK_CSS_Status st = css_cssom_enter(core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  size_t at = 0;
  while (at < core->nregs && core->regs[at].sheet != sheet) {
    at++;
  }
  if (at == core->nregs) {
    return GMARK_CSS_E_NOT_FOUND;
  }
  GMARK_CSS_Sheet * held = core->regs[at].sheet;
  GMARK_CSS_Sheet * expanded = core->regs[at].expanded;
  memmove(&core->regs[at], &core->regs[at + 1], (core->nregs - at - 1) * sizeof *core->regs);
  core->nregs--;
  core->registration_version++;
  css_cssom_event ev;
  memset(&ev, 0, sizeof ev);
  ev.kind = GMARK_CSSOM_EVENT_SHEET_REMOVED;
  if (outcome) {
    outcome->kind = GMARK_CSSOM_CHANGED;
  }
  css_cssom_commit(core, &ev, outcome);
  gmark_css_sheet_free(expanded);
  gmark_css_sheet_free(held);   /* the caller's pointer stays valid only if the caller holds its own reference */
  return GMARK_CSS_OK;
}

/* ---- the presentational hints of HTML ----------------------------------------------------------------------------------------------------------- */

void css_hints_teardown(css_core * core) {
  if (core->html_hints) {
    css_html_hint_config_free(&core->html_hint_config, &core->alloc);
    gmark_css_sheet_free(core->html_hint_sheet);
    core->html_hint_sheet = NULL;
    core->html_hints = false;
  }
}

static void hints_changed(css_core * core, GMARK_CSSOM_Event_Kind kind, GMARK_CSSOM_Outcome * outcome) {
  core->registration_version++;
  css_cssom_event ev;
  memset(&ev, 0, sizeof ev);
  ev.kind = kind;
  if (outcome) {
    outcome->kind = GMARK_CSSOM_CHANGED;
  }
  css_cssom_commit(core, &ev, outcome);
}

GMARK_CSS_Status gmark_cssom_document_register_html_presentational_hints(GMARK_CSSOM_Document * document, const GMARK_CSS_HTML_Hint_Options * options, GMARK_CSSOM_Outcome * outcome) {
  if (!document) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  css_outcome_reset(outcome, core);
  GMARK_CSS_Status st = css_cssom_enter(core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (core->html_hints) {
    return GMARK_CSS_E_INVALID_STATE;
  }
  st = css_html_hint_config_set(&core->html_hint_config, options, &core->alloc);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  /* the rules are compiled once, now, so that a failure is this call's and not a later read's */
  st = gmark_css_html_ua_sheet_new(core->registry, GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS, &core->alloc, &core->html_hint_sheet, NULL);
  if (st != GMARK_CSS_OK) {
    css_html_hint_config_free(&core->html_hint_config, &core->alloc);
    return st;
  }
  core->html_hints = true;
  hints_changed(core, GMARK_CSSOM_EVENT_SHEET_ADDED, outcome);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_unregister_html_presentational_hints(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome) {
  if (!document) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  css_outcome_reset(outcome, core);
  const GMARK_CSS_Status st = css_cssom_enter(core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!core->html_hints) {
    return GMARK_CSS_E_NOT_FOUND;
  }
  css_hints_teardown(core);
  hints_changed(core, GMARK_CSSOM_EVENT_SHEET_REMOVED, outcome);
  return GMARK_CSS_OK;
}

/* ---- the presentational hints of MathML ---------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status mathml_enter(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome, css_core ** core) {
  if (!document) {
    return GMARK_CSS_E_INVALID;
  }
  *core = css_document_core(document);
  css_outcome_reset(outcome, *core);
  return css_cssom_enter(*core);
}

GMARK_CSS_Status gmark_cssom_document_register_mathml_presentational_hints(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome) {
  css_core * core = NULL;
  const GMARK_CSS_Status st = mathml_enter(document, outcome, &core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (core->mathml_hints) {
    return GMARK_CSS_E_INVALID_STATE;
  }
  core->mathml_hints = true;
  hints_changed(core, GMARK_CSSOM_EVENT_SHEET_ADDED, outcome);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_unregister_mathml_presentational_hints(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome) {
  css_core * core = NULL;
  const GMARK_CSS_Status st = mathml_enter(document, outcome, &core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!core->mathml_hints) {
    return GMARK_CSS_E_NOT_FOUND;
  }
  core->mathml_hints = false;
  hints_changed(core, GMARK_CSSOM_EVENT_SHEET_REMOVED, outcome);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_set_mathml_extensions(GMARK_CSSOM_Document * document, unsigned extensions, GMARK_CSSOM_Outcome * outcome) {
  css_core * core = NULL;
  const GMARK_CSS_Status st = extensions & ~GMARK_CSS_STYLE_MATHML_EXTENSIONS ? GMARK_CSS_E_INVALID : mathml_enter(document, outcome, &core);
  if (st != GMARK_CSS_OK || core->mathml_extensions == extensions) {
    return st;
  }
  const bool more = (extensions & ~core->mathml_extensions) != 0;
  core->mathml_extensions = extensions;
  hints_changed(core, more ? GMARK_CSSOM_EVENT_SHEET_ADDED : GMARK_CSSOM_EVENT_SHEET_REMOVED, outcome);
  return GMARK_CSS_OK;
}

/* ---- the key ---------------------------------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status compute_stamp(css_core * core, uint64_t * stamp) {
  *stamp = 0;
  uint64_t looked = 0;
  for (size_t i = 0; i < core->nscopes; i++) {
    const GMARK_CSS_Status st = css_scope_stamp(core->scopes[i], stamp, &looked);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  core->counters.index_key_sheets += looked;
  return GMARK_CSS_OK;
}

/* ---- the build -------------------------------------------------------------------------------------------------------------------------------- */

/// Whether the sheet's own state lets it take part: not disabled, and its media query list true for the conditions.
static GMARK_CSS_Status takes_part_in(css_core * core, const css_sheet * sheet, const GMARK_CSS_Conditions * conditions, bool * yes) {
  *yes = false;
  if (sheet->disabled) {
    return GMARK_CSS_OK;
  }
  if (!sheet->media_text) {
    *yes = true;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Media_Options mo = gmark_css_media_options_default();
  mo.allocator = &core->alloc;
  mo.parse.max_input_bytes = core->config.max_input_bytes;
  GMARK_CSS_Media_List * list = NULL;
  GMARK_CSS_Status st = gmark_css_media_list_parse(sheet->media_text, strlen(sheet->media_text), &mo, &list, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = gmark_css_conditions_matches_list(conditions, list, NULL, yes);
  gmark_css_media_list_free(list);
  return st;
}

/// Whether the sheet's own media let it take part: a custom media one of them names is the sheets' (Media Queries 5, "Custom Media Queries").
static GMARK_CSS_Status takes_part(css_core * core, const css_sheet * sheet, bool * yes) {
  GMARK_CSS_Conditions * custom = NULL;
  if (sheet->media_text && strstr(sheet->media_text, "--")) {
    const GMARK_CSS_Status st = css_index_custom_conditions(core, core->conditions, &custom);
    if (st != GMARK_CSS_OK) {
      *yes = false;
      return st;
    }
  }
  const GMARK_CSS_Status st = takes_part_in(core, sheet, custom ? custom : core->conditions, yes);
  gmark_css_conditions_free(custom);
  return st;
}

/// Add one live sheet as its snapshot.
static GMARK_CSS_Status add_live(css_core * core, GMARK_CSS_Rule_Index * index, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  bool yes = false;
  GMARK_CSS_Status st = takes_part(core, sheet, &yes);
  if (st != GMARK_CSS_OK || !yes) {
    return st;
  }
  GMARK_CSS_Sheet * snap = NULL;
  st = gmark_cssom_sheet_snapshot(sheet, &snap);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Sheet_Registration reg;
  memset(&reg, 0, sizeof reg);
  reg.origin = GMARK_CSS_ORIGIN_AUTHOR;
  reg.context = scope->context;
  reg.tree_scope = scope->handle;
  reg.shadow = scope->shadow;
  reg.parent_scope = scope->parent ? scope->parent->handle : NULL;
  reg.implicit_root = implicit_root;
  GMARK_CSS_Rule_Index_Result res;
  st = gmark_css_rule_index_add_sheet(index, snap, &reg, &res);
  gmark_css_sheet_free(snap);   /* the index retained it */
  return st;
}

/// What is done with each live sheet that is listed, in the document's cascade order.
typedef GMARK_CSS_Status (*live_fn)(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root);

/// Every live sheet that takes part in the document, in the order the cascade reads them: the scopes by context, the sheets each scope owns in its list, then its adopted sheets (a sheet
/// listed more than once takes part once, at its last position). Disabled sheets and ones whose media is false are the callback's to refuse (takes_part()).
static GMARK_CSS_Status walk_live(css_core * core, live_fn fn, void * user) {
  GMARK_CSS_Status st = GMARK_CSS_OK;
  size_t nscopes = 0;
  css_scope ** scopes = css_scopes_by_context(core, &nscopes);
  css_sheet ** take = NULL;
  if (!scopes) {
    return GMARK_CSS_E_OOM;
  }
  for (size_t s = 0; st == GMARK_CSS_OK && s < nscopes; s++) {
    css_scope * scope = scopes[s];
    for (size_t i = 0; st == GMARK_CSS_OK && i < scope->nsheets; i++) {
      if (css_scope_owns(scope, scope->sheets[i])) {
        st = fn(core, user, scope->sheets[i], scope, scope->sheets[i]->implicit_root);
      }
    }
    if (st != GMARK_CSS_OK || scope->nadopted == 0) {
      continue;
    }
    /* a sheet listed more than once takes part once, at its last position: walk from the end and keep the first sight of each */
    take = gmark_allocator_malloc(&core->alloc, scope->nadopted * sizeof *take);
    if (!take) {
      st = GMARK_CSS_E_OOM;
      break;
    }
    const uint64_t mark = ++core->stamp_counter;   /* a number no sheet has been marked with */
    size_t n = 0;
    for (size_t i = scope->nadopted; i-- > 0;) {
      css_sheet * sh = scope->adopted[i];
      if (sh->adopt_mark != mark && css_scope_owns(scope, sh)) {
        sh->adopt_mark = mark;
        take[n++] = sh;
      }
    }
    for (size_t i = n; i-- > 0 && st == GMARK_CSS_OK;) {
      st = fn(core, user, take[i], scope, scope->implicit_root);
    }
    gmark_allocator_free(&core->alloc, take);
    take = NULL;
  }
  gmark_allocator_free(&core->alloc, take);
  gmark_allocator_free(&core->alloc, scopes);
  return st;
}

/// What the cascade and the readers of its names take for a registered sheet.
static const GMARK_CSS_Sheet * registered_now(const css_registered_sheet * r) {
  return r->expanded ? r->expanded : r->sheet;
}

/// Call `fn` for the sheets registered for the user-agent origin, then those of the user origin, each in the order they were registered: the cascade order of their rules, which is before
/// that of every author sheet.
typedef GMARK_CSS_Status (*registered_fn)(css_core * core, void * user, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin);

static GMARK_CSS_Status walk_registered(css_core * core, registered_fn fn, void * user) {
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t pass = 0; pass < 2 && st == GMARK_CSS_OK; pass++) {
    for (size_t i = 0; i < core->nregs && st == GMARK_CSS_OK; i++) {
      if ((core->regs[i].origin == GMARK_CSS_ORIGIN_USER_AGENT) == (pass == 0)) {
        st = fn(core, user, registered_now(&core->regs[i]), core->regs[i].origin);
      }
    }
  }
  return st;
}

static GMARK_CSS_Status add_live_fn(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  return add_live(core, (GMARK_CSS_Rule_Index *)user, sheet, scope, implicit_root);
}

/* ---- the @custom-media rules ------------------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status custom_media_registered_fn(css_core * core, void * user, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin) {
  return css_compiled_collect_custom_media(core, sheet, origin, (GMARK_CSS_Atrule_Set **)user);
}

static GMARK_CSS_Status custom_media_live_fn(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  (void)scope;
  (void)implicit_root;
  bool yes = false;
  /* (A sheet that defines them is asked of the document's conditions, which hold none of them.) */
  const GMARK_CSS_Status st = takes_part_in(core, sheet, core->conditions, &yes);
  return st != GMARK_CSS_OK || !yes ? st : css_sheet_collect_custom_media(core, sheet, (GMARK_CSS_Atrule_Set **)user);
}

/// The conditions the rules of the sheets are evaluated with where they define custom media (Media Queries 5, "Custom Media Queries": of a name defined twice the last wins): the document's,
/// with those definitions. NULL where no sheet has one. The `@media` rules around a definition, and a sheet's own media, are asked of the document's conditions.
GMARK_CSS_Status css_index_custom_conditions(css_core * core, const GMARK_CSS_Conditions * base, GMARK_CSS_Conditions ** out) {
  *out = NULL;
  GMARK_CSS_Atrule_Set * set = NULL;
  GMARK_CSS_Status st = walk_registered(core, custom_media_registered_fn, &set);
  if (st == GMARK_CSS_OK) {
    st = walk_live(core, custom_media_live_fn, &set);
  }
  GMARK_CSS_Condition_Defs * defs = NULL;
  size_t length = 0;
  const char * prelude;
  for (size_t i = 0; st == GMARK_CSS_OK && set && (prelude = css_atrule_set_custom_media(set, i, &length)) != NULL; i++) {
    if (!defs) {
      st = gmark_css_condition_defs_new(&core->alloc, &defs);
    }
    if (st == GMARK_CSS_OK) {
      st = gmark_css_condition_defs_add_custom_media_text(defs, prelude, length, NULL, NULL);
    }
  }
  if (st == GMARK_CSS_OK && defs && !(*out = css_conditions_with_defs(base, defs))) {
    st = GMARK_CSS_E_OOM;
  }
  gmark_css_condition_defs_free(defs);
  gmark_css_atrule_set_free(set);
  return st;
}

/* ---- the @location rules ----------------------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status locations_registered_fn(css_core * core, void * user, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin) {
  (void)origin;
  return css_compiled_collect_locations(core, sheet, (GMARK_CSS_Locations *)user);
}

static GMARK_CSS_Status locations_live_fn(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  (void)scope;
  (void)implicit_root;
  bool yes = false;
  const GMARK_CSS_Status st = takes_part(core, sheet, &yes);
  return st != GMARK_CSS_OK || !yes ? st : css_sheet_collect_locations(core, sheet, (GMARK_CSS_Locations *)user);
}

/// The names `:link-to()` may use in the document's rules, in cascade order (of a name defined twice the last wins), into the index.
static GMARK_CSS_Status add_locations(css_core * core, GMARK_CSS_Rule_Index * index) {
  GMARK_CSS_Locations * set = NULL;
  GMARK_CSS_Status st = gmark_css_locations_new(&core->alloc, &set);
  if (st == GMARK_CSS_OK) {
    st = walk_registered(core, locations_registered_fn, set);
  }
  if (st == GMARK_CSS_OK) {
    st = walk_live(core, locations_live_fn, set);
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_locations_free(set);
    return st;
  }
  css_rule_index_set_locations(index, set);
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status build(css_core * core, GMARK_CSS_Rule_Index ** out) {
  GMARK_CSS_Rule_Index_Options io = gmark_css_rule_index_options_default();
  io.allocator = &core->alloc;
  io.html_document = core->has_match && core->match.html_document;
  io.quirks = core->has_match ? core->match.quirks : core->config.quirks;
  GMARK_CSS_Conditions * custom = NULL;
  GMARK_CSS_Status st = css_index_custom_conditions(core, core->conditions, &custom);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  io.conditions = custom ? custom : core->conditions;
  GMARK_CSS_Rule_Index * index = NULL;
  st = gmark_css_rule_index_new(core->registry, &io, &index);
  gmark_css_conditions_free(custom);   /* the index retained it */
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Rule_Index_Result res;
  if (core->html_hints) {
    st = css_rule_index_add_hint_sheet(index, core->html_hint_sheet, &res);
  }
  for (size_t pass = 0; pass < 2 && st == GMARK_CSS_OK; pass++) {
    for (size_t i = 0; i < core->nregs && st == GMARK_CSS_OK; i++) {
      if ((core->regs[i].origin == GMARK_CSS_ORIGIN_USER_AGENT) != (pass == 0)) {
        continue;
      }
      GMARK_CSS_Sheet_Registration reg;
      memset(&reg, 0, sizeof reg);
      reg.origin = core->regs[i].origin;
      /* retaining moves only the sheet's count; the const is dropped through void as for the index */
      const void * now = registered_now(&core->regs[i]);
      st = gmark_css_rule_index_add_sheet(index, (GMARK_CSS_Sheet *)(uintptr_t)now, &reg, &res);
    }
  }
  if (st == GMARK_CSS_OK) {
    st = walk_live(core, add_live_fn, index);
  }
  if (st == GMARK_CSS_OK) {
    st = add_locations(core, index);
  }
  if (st == GMARK_CSS_OK) {
    st = gmark_css_rule_index_freeze(index, &res);
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_rule_index_free(index);
    return st;
  }
  *out = index;
  return GMARK_CSS_OK;
}

/* ---- the registrations of the @property rules ------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status collect_registered_fn(css_core * core, void * user, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin) {
  return css_compiled_collect_properties(core, sheet, origin, (GMARK_CSS_At_Property_Set **)user);
}

static GMARK_CSS_Status collect_live_fn(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  (void)scope;
  (void)implicit_root;
  bool yes = false;
  const GMARK_CSS_Status st = takes_part(core, sheet, &yes);
  if (st != GMARK_CSS_OK || !yes) {
    return st;
  }
  return css_sheet_collect_properties(core, sheet, (GMARK_CSS_At_Property_Set **)user);
}

/// The registrations the rules of the sheets that take part make, in cascade order ("if multiple valid @property rules are defined for the same name, the last one wins"): the user-agent
/// sheets, the user sheets, then the author's. NULL when no sheet has a rule that can hold one.
static GMARK_CSS_Status build_properties(css_core * core, GMARK_CSS_At_Property_Set ** out) {
  GMARK_CSS_At_Property_Set * set = NULL;
  GMARK_CSS_Status st = walk_registered(core, collect_registered_fn, &set);
  if (st == GMARK_CSS_OK) {
    st = walk_live(core, collect_live_fn, &set);
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_at_property_set_free(set);
    return st;
  }
  *out = set;
  return GMARK_CSS_OK;
}

/* ---- the functions of the @function rules ----------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status collect_functions_registered_fn(css_core * core, void * user, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin) {
  return css_compiled_collect_functions(core, sheet, origin, (GMARK_CSS_Function_Set **)user);
}

static GMARK_CSS_Status collect_functions_live_fn(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  (void)implicit_root;
  bool yes = false;
  const GMARK_CSS_Status st = takes_part(core, sheet, &yes);
  if (st != GMARK_CSS_OK || !yes) {
    return st;
  }
  return css_sheet_collect_functions(core, sheet, scope->context, (GMARK_CSS_Function_Set **)user);
}

/// The context of the tree scope that holds the host of a shadow tree: the nearest one that is below it, else the document's.
static uint32_t scope_parent_context(const css_scope * scope) {
  return scope->parent && scope->parent->context < scope->context ? scope->parent->context : 0;
}

/// The functions the `@function` rules of the sheets that take part define, in cascade order ("rules defined later win within the same layer"), each under the names of its tree scope, and
/// which tree scope is nested in which (what a call finds: gmark_css_function_set_link()). NULL when no sheet defines one.
static GMARK_CSS_Status build_functions(css_core * core, GMARK_CSS_Function_Set ** out) {
  GMARK_CSS_Function_Set * set = NULL;
  GMARK_CSS_Status st = walk_registered(core, collect_functions_registered_fn, &set);
  if (st == GMARK_CSS_OK) {
    st = walk_live(core, collect_functions_live_fn, &set);
  }
  for (size_t i = 0; st == GMARK_CSS_OK && set && i < core->nscopes; i++) {
    const css_scope * scope = core->scopes[i];
    if (scope->context != 0) {
      st = gmark_css_function_set_link(set, scope->context, scope_parent_context(scope));
    }
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_function_set_free(set);
    return st;
  }
  *out = set;
  return GMARK_CSS_OK;
}

/* ---- the @mixin rules ----------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  css_mixin_scan * scan;
  const css_scope * scope;
} mixin_walk;

static GMARK_CSS_Status collect_mixins_live_fn(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  (void)implicit_root;
  mixin_walk * w = user;
  /* "The name of a @mixin rule is a tree-scoped name": the sheets of the tree scope the @apply is in, and of the ones it is nested in ("repeat this search in the root's host's node tree
     (recursively)"); the sheets of another tree scope are not this one's */
  bool visible = scope == w->scope || (scope->is_document && !w->scope->is_document);   /* the document holds the host at the top of every chain: a scope's parent is NULL when it is the document */
  for (const css_scope * up = w->scope; !visible && up && up->parent; up = up->parent) {
    visible = up->parent == scope;
  }
  if (!visible) {
    return GMARK_CSS_OK;
  }
  bool yes = false;
  GMARK_CSS_Status st = takes_part(core, sheet, &yes);
  if (st != GMARK_CSS_OK || !yes) {
    return st;
  }
  st = css_mixin_scan_enter(w->scan, scope->context, scope_parent_context(scope), scope == w->scope);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  return css_mixin_scan_sheet(w->scan, sheet);
}

static GMARK_CSS_Status collect_mixins_registered_fn(css_core * core, void * user, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin) {
  (void)core;
  return css_mixin_scan_compiled((css_mixin_scan *)user, sheet, origin);
}

/// The mixins an `@apply` of a user-agent or user sheet finds: those of every sheet of these origins, then the author's of the document's own tree scope.
static GMARK_CSS_Status document_mixins(css_core * core, css_mixin_scan * scan) {
  GMARK_CSS_Status st = walk_registered(core, collect_mixins_registered_fn, scan);
  for (size_t i = 0; st == GMARK_CSS_OK && i < core->nscopes; i++) {
    if (core->scopes[i]->is_document) {
      mixin_walk w = {scan, core->scopes[i]};
      return walk_live(core, collect_mixins_live_fn, &w);
    }
  }
  return st;
}

GMARK_CSS_Status css_index_mixin_scan(css_core * core, css_sheet * target, css_mixin_scan ** out) {
  css_mixin_scan * scan = NULL;
  GMARK_CSS_Status st = css_mixin_scan_new(core, &scan);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!target) {
    st = document_mixins(core, scan);
    if (st != GMARK_CSS_OK) {
      css_mixin_scan_free(scan);
      return st;
    }
    *out = scan;
    return GMARK_CSS_OK;
  }
  /* the sheet an `@import` chain starts from is the one the scope lists */
  css_sheet * root = target;
  for (size_t guard = 0; root->owner_rule && guard < 1024; guard++) {
    css_sheet * up = css_rule_sheet(root->owner_rule);
    if (!up) {
      break;
    }
    root = up;
  }
  const css_scope * scope = css_sheet_scope(root);
  for (size_t i = 0; !scope && i < core->nscopes; i++) {
    for (size_t k = 0; k < core->scopes[i]->nadopted; k++) {
      if (core->scopes[i]->adopted[k] == root) {
        scope = core->scopes[i];
      }
    }
  }
  bool part = false;
  st = walk_registered(core, collect_mixins_registered_fn, scan);   /* the mixins of the user-agent and user sheets are every sheet's, before the author's */
  if (st == GMARK_CSS_OK && scope) {
    st = takes_part(core, root, &part);
  }
  if (st == GMARK_CSS_OK && (!scope || !part)) {
    st = css_mixin_scan_sheet(scan, root);   /* a sheet that is in no document's cascade reads its own mixins and those of what it imports */
  }
  else if (st == GMARK_CSS_OK) {
    mixin_walk w = {scan, scope};
    st = walk_live(core, collect_mixins_live_fn, &w);
  }
  if (st != GMARK_CSS_OK) {
    css_mixin_scan_free(scan);
    return st;
  }
  *out = scan;
  return GMARK_CSS_OK;
}

void css_index_dependency(css_core * core, uint64_t out[4]) {
  uint64_t stamp = 0;
  if (compute_stamp(core, &stamp) != GMARK_CSS_OK) {
    stamp = ~(uint64_t)0;   /* a graph that cannot be stamped is one nothing is current for */
  }
  out[0] = stamp;
  out[1] = core->structure_version;
  out[2] = core->registration_version;
  out[3] = core->conditions_epoch;
}

/* ---- the @keyframes rules ------------------------------------------------------------------------------------------------------------------------- */

/// The `@keyframes` of the tree scopes while they are collected: a set for each scope whose sheets were read.
typedef struct {
  uint32_t context;
  GMARK_CSS_Atrule_Set * set;
} kf_slot;

typedef struct {
  kf_slot * v;
  size_t n, cap;
} kf_collect;

/// The set of a tree scope among those being collected, made (empty) when it is the first sheet of that scope.
static GMARK_CSS_Status slot_for(css_core * core, kf_collect * c, uint32_t context, kf_slot ** out) {
  for (size_t i = 0; i < c->n; i++) {
    if (c->v[i].context == context) {
      *out = &c->v[i];
      return GMARK_CSS_OK;
    }
  }
  if (c->n == c->cap) {
    const size_t cap = c->cap ? c->cap * 2 : 4;
    kf_slot * grown = gmark_allocator_realloc(&core->alloc, c->v, cap * sizeof *grown);
    if (!grown) {
      return GMARK_CSS_E_OOM;
    }
    c->v = grown;
    c->cap = cap;
  }
  *out = &c->v[c->n++];
  (*out)->context = context;
  (*out)->set = NULL;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status keyframes_registered_fn(css_core * core, void * user, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin) {
  kf_slot * slot = NULL;
  const GMARK_CSS_Status st = slot_for(core, (kf_collect *)user, 0, &slot);
  return st != GMARK_CSS_OK ? st : css_compiled_collect_keyframes(core, sheet, origin, &slot->set);
}

static GMARK_CSS_Status keyframes_live_fn(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  (void)implicit_root;
  kf_collect * c = user;
  bool yes = false;
  GMARK_CSS_Status st = takes_part(core, sheet, &yes);
  if (st != GMARK_CSS_OK || !yes) {
    return st;
  }
  /* "The name of @keyframes is a tree-scoped name": the rules of a tree scope are its own, in a set of their own, and a layer of the one is not the other's */
  kf_slot * slot = NULL;
  st = slot_for(core, c, scope->context, &slot);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  return css_sheet_collect_keyframes(core, sheet, scope->context, &slot->set);
}

/// The `@keyframes` rules of the sheets that take part, in cascade order ("If multiple @keyframes rules are defined with the same name, the last one in the highest layer wins"), a frozen set for the
/// tree scope of each, linked to the set of the nearest tree scope above it that has one ("then repeat this search in the root's host's node tree (recursively)"). `*doc` is the document's
/// (NULL when none of its sheets has one) and `*scopes`, `*nscopes` the others.
static GMARK_CSS_Status build_keyframes(css_core * core, GMARK_CSS_Atrule_Set ** doc, GMARK_CSS_Atrule_Set *** scopes, size_t * nscopes) {
  kf_collect c = {NULL, 0, 0};
  GMARK_CSS_Status st = walk_registered(core, keyframes_registered_fn, &c);
  if (st == GMARK_CSS_OK) {
    st = walk_live(core, keyframes_live_fn, &c);
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < c.n; i++) {
    if (c.v[i].set) {
      st = gmark_css_atrule_set_freeze(c.v[i].set);
    }
  }
  /* a tree scope's parent set: the nearest enclosing tree scope that has one */
  for (size_t i = 0; st == GMARK_CSS_OK && i < c.n; i++) {
    if (!c.v[i].set || c.v[i].context == 0) {
      continue;
    }
    uint32_t up = c.v[i].context;
    for (size_t guard = 0; up != 0 && guard < core->nscopes + 1; guard++) {
      uint32_t next = 0;
      for (size_t k = 0; k < core->nscopes; k++) {
        if (core->scopes[k]->context == up) {
          next = scope_parent_context(core->scopes[k]);
          break;
        }
      }
      up = next;
      const kf_slot * found = NULL;
      for (size_t k = 0; k < c.n; k++) {
        if (c.v[k].set && c.v[k].context == up) {
          found = &c.v[k];
        }
      }
      if (found) {
        st = gmark_css_atrule_set_set_parent(c.v[i].set, found->set);
        break;
      }
    }
  }
  GMARK_CSS_Atrule_Set ** others = NULL;
  size_t nothers = 0;
  if (st == GMARK_CSS_OK) {
    for (size_t i = 0; i < c.n; i++) {
      nothers += c.v[i].set && c.v[i].context != 0;
    }
    if (nothers) {
      others = gmark_allocator_malloc(&core->alloc, nothers * sizeof *others);
      if (!others) {
        st = GMARK_CSS_E_OOM;
      }
    }
  }
  if (st != GMARK_CSS_OK) {
    for (size_t i = 0; i < c.n; i++) {
      gmark_css_atrule_set_free(c.v[i].set);
    }
    gmark_allocator_free(&core->alloc, c.v);
    gmark_allocator_free(&core->alloc, others);
    return st;
  }
  *doc = NULL;
  size_t k = 0;
  for (size_t i = 0; i < c.n; i++) {
    if (!c.v[i].set) {
      continue;
    }
    if (c.v[i].context == 0) {
      *doc = c.v[i].set;
    }
    else {
      others[k++] = c.v[i].set;
    }
  }
  gmark_allocator_free(&core->alloc, c.v);
  *scopes = others;
  *nscopes = nothers;
  return GMARK_CSS_OK;
}

void css_core_keyframes_free(css_core * core) {
  for (size_t i = 0; i < core->nkf_scopes; i++) {
    gmark_css_atrule_set_free(core->kf_scopes[i]);
  }
  gmark_allocator_free(&core->alloc, core->kf_scopes);
  core->kf_scopes = NULL;
  core->nkf_scopes = 0;
  gmark_css_atrule_set_free(core->keyframes);
  core->keyframes = NULL;
}

bool css_core_has_keyframes(const css_core * core) {
  return core->keyframes || core->nkf_scopes;
}

const GMARK_CSS_Atrule_Set * css_core_keyframes_any(const css_core * core) {
  return core->keyframes ? core->keyframes : core->nkf_scopes ? core->kf_scopes[0] : NULL;
}

const GMARK_CSS_Atrule_Set * css_core_keyframes_for(const css_core * core, uint32_t context) {
  /* the set of the tree scope, else of the nearest one above it that has one (a set is linked to the one above it; this finds where the search starts) */
  for (size_t guard = 0; guard <= core->nscopes + 1; guard++) {
    if (context == 0) {
      return core->keyframes;
    }
    for (size_t i = 0; i < core->nkf_scopes; i++) {
      if (gmark_css_atrule_set_context(core->kf_scopes[i]) == context) {
        return core->kf_scopes[i];
      }
    }
    uint32_t next = 0;
    for (size_t k = 0; k < core->nscopes; k++) {
      if (core->scopes[k]->context == context) {
        next = scope_parent_context(core->scopes[k]);
        break;
      }
    }
    context = next;
  }
  return core->keyframes;
}

static GMARK_CSS_Status current(css_core * core, const GMARK_CSS_Rule_Index ** out);

/* ---- the @counter-style rules, and the font, color profile and page rules ------------------------------------------------------------------------- */

static GMARK_CSS_Status counters_registered_fn(css_core * core, void * user, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin) {
  kf_slot * slot = NULL;
  const GMARK_CSS_Status st = slot_for(core, (kf_collect *)user, 0, &slot);
  return st != GMARK_CSS_OK ? st : css_compiled_collect_counter_styles(core, sheet, origin, &slot->set);
}

static GMARK_CSS_Status resources_registered_fn(css_core * core, void * user, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin) {
  kf_slot * slot = NULL;
  const GMARK_CSS_Status st = slot_for(core, (kf_collect *)user, 0, &slot);
  return st != GMARK_CSS_OK ? st : css_compiled_collect_resources(core, sheet, origin, &slot->set);
}

static GMARK_CSS_Status resources_live_fn(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  (void)implicit_root;
  bool yes = false;
  GMARK_CSS_Status st = takes_part(core, sheet, &yes);
  if (st != GMARK_CSS_OK || !yes) {
    return st;
  }
  kf_slot * slot = NULL;
  st = slot_for(core, (kf_collect *)user, scope->context, &slot);
  return st != GMARK_CSS_OK ? st : css_sheet_collect_resources(core, sheet, scope->context, &slot->set);
}

static GMARK_CSS_Status counters_live_fn(css_core * core, void * user, css_sheet * sheet, const css_scope * scope, const void * implicit_root) {
  (void)implicit_root;
  kf_collect * c = user;
  bool yes = false;
  GMARK_CSS_Status st = takes_part(core, sheet, &yes);
  if (st != GMARK_CSS_OK || !yes) {
    return st;
  }
  kf_slot * slot = NULL;
  st = slot_for(core, c, scope->context, &slot);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  return css_sheet_collect_counter_styles(core, sheet, scope->context, &slot->set);
}

static int slot_cmp(const void * a, const void * b) {
  const kf_slot * x = a;
  const kf_slot * y = b;
  return x->context < y->context ? -1 : (x->context > y->context);
}

static uint32_t parent_of_context(const css_core * core, uint32_t context) {
  for (size_t k = 0; k < core->nscopes; k++) {
    if (core->scopes[k]->context == context) {
      return scope_parent_context(core->scopes[k]);
    }
  }
  return 0;
}

/// Append to the signature.
static GMARK_CSS_Status signature_add(css_core * core, char ** text, size_t * length, size_t * cap, const void * bytes, size_t n) {
  if (*length + n > *cap) {
    size_t grown = *cap ? *cap : 256;
    while (grown < *length + n) {
      grown *= 2;
    }
    char * bigger = gmark_allocator_realloc(&core->alloc, *text, grown);
    if (!bigger) {
      return GMARK_CSS_E_OOM;
    }
    *text = bigger;
    *cap = grown;
  }
  if (n) {
    memcpy(*text + *length, bytes, n);
    *length += n;
  }
  return GMARK_CSS_OK;
}

/// What the sets say: for each, its tree scope, the one it is linked to and its rules in cascade order.
static GMARK_CSS_Status scoped_signature(css_core * core, const kf_slot * v, size_t n, const uint32_t * parents, char ** out, size_t * out_length) {
  char * text = NULL;
  size_t length = 0, cap = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; st == GMARK_CSS_OK && i < n; i++) {
    const uint32_t head[3] = {v[i].context, parents[i], (uint32_t)gmark_css_atrule_set_count(v[i].set)};
    st = signature_add(core, &text, &length, &cap, head, sizeof head);
    for (size_t k = 0; st == GMARK_CSS_OK && k < gmark_css_atrule_set_count(v[i].set); k++) {
      GMARK_CSS_Atrule_Entry e;
      if (!gmark_css_atrule_set_entry(v[i].set, k, &e)) {
        st = GMARK_CSS_E_INTERNAL;
        break;
      }
      /* a rule means something else in another origin, or with another base URL */
      const unsigned char origin = (unsigned char)e.origin;
      st = signature_add(core, &text, &length, &cap, &origin, 1);
      if (st == GMARK_CSS_OK) {
        st = signature_add(core, &text, &length, &cap, e.base_url ? e.base_url : "", e.base_url ? strlen(e.base_url) + 1 : 1);
      }
      char * rule = NULL;
      size_t rule_n = 0;
      st = st != GMARK_CSS_OK ? st : gmark_css_atrule_serialize_buffer(e.rule, &core->alloc, &rule, &rule_n);
      if (st == GMARK_CSS_OK) {
        st = signature_add(core, &text, &length, &cap, rule, rule_n);
      }
      if (st == GMARK_CSS_OK) {
        st = signature_add(core, &text, &length, &cap, "", 1);
      }
      gmark_allocator_free(&core->alloc, rule);
    }
  }
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&core->alloc, text);
    return st;
  }
  *out = text;
  *out_length = length;
  return GMARK_CSS_OK;
}

/// Free the sets of a family and forget that it was read.
static void scoped_free(css_core * core, css_scoped_rules * rules) {
  for (size_t i = 0; i < rules->n; i++) {
    gmark_css_atrule_set_free(rules->sets[i]);
  }
  gmark_allocator_free(&core->alloc, rules->sets);
  gmark_allocator_free(&core->alloc, rules->signature);
  rules->sets = NULL;
  rules->n = 0;
  rules->signature = NULL;
  rules->signature_length = 0;
  rules->valid = false;
}

/// Read the rules of one family of the sheets that take part, a set for each tree scope that has any and one for the document whenever any has (a predefined style that names another means the
/// document's rules for that name, and no shadow tree's), each linked to the nearest above it, the outer ones first.
static GMARK_CSS_Status build_scoped(css_core * core, css_scoped_rules * rules, registered_fn registered, live_fn live) {
  kf_collect c = {NULL, 0, 0};
  GMARK_CSS_Status st = walk_registered(core, registered, &c);
  if (st == GMARK_CSS_OK) {
    st = walk_live(core, live, &c);
  }
  /* drop the sets that hold no rule; keep room for the document's */
  size_t n = 0;
  bool document = false;
  for (size_t i = 0; i < c.n; i++) {
    if (c.v[i].set && gmark_css_atrule_set_count(c.v[i].set)) {
      document = document || c.v[i].context == 0;
      c.v[n++] = c.v[i];
    }
    else {
      gmark_css_atrule_set_free(c.v[i].set);
    }
  }
  c.n = n;
  if (st == GMARK_CSS_OK && n && !document) {
    kf_slot * grown = gmark_allocator_realloc(&core->alloc, c.v, (n + 1) * sizeof *grown);
    if (!grown) {
      st = GMARK_CSS_E_OOM;
    }
    else {
      c.v = grown;
      c.v[n].context = 0;
      c.v[n].set = NULL;
      GMARK_CSS_Atrule_Set_Options o = gmark_css_atrule_set_options_default();
      GMARK_Allocator a = core->alloc;
      o.allocator = &a;
      o.conditions = core->conditions;
      st = gmark_css_atrule_set_new(core->registry, &o, &c.v[n].set);
      c.n = st == GMARK_CSS_OK ? n + 1 : n;
    }
  }
  if (c.n) {
    qsort(c.v, c.n, sizeof *c.v, slot_cmp);
  }
  uint32_t * parents = NULL;
  GMARK_CSS_Atrule_Set ** sets = NULL;
  if (st == GMARK_CSS_OK && c.n) {
    parents = gmark_allocator_calloc(&core->alloc, c.n, sizeof *parents);
    sets = gmark_allocator_malloc(&core->alloc, c.n * sizeof *sets);
    if (!parents || !sets) {
      st = GMARK_CSS_E_OOM;
    }
  }
  /* a scope's parent has a smaller context: in ascending order a set is linked to one that is linked already */
  for (size_t i = 0; st == GMARK_CSS_OK && i < c.n; i++) {
    st = gmark_css_atrule_set_freeze(c.v[i].set);
    const kf_slot * above = NULL;
    uint32_t up = c.v[i].context;
    while (st == GMARK_CSS_OK && up != 0 && !above) {
      up = parent_of_context(core, up);
      for (size_t k = 0; k < i; k++) {
        if (c.v[k].context == up) {
          above = &c.v[k];
        }
      }
    }
    if (st == GMARK_CSS_OK && above) {
      parents[i] = above->context;
      st = gmark_css_atrule_set_set_parent(c.v[i].set, above->set);
    }
  }
  char * signature = NULL;
  size_t signature_length = 0;
  if (st == GMARK_CSS_OK) {
    st = scoped_signature(core, c.v, c.n, parents, &signature, &signature_length);
  }
  gmark_allocator_free(&core->alloc, parents);
  const bool same = st == GMARK_CSS_OK && c.n == rules->n && signature_length == rules->signature_length &&
      (signature_length == 0 || memcmp(signature, rules->signature, signature_length) == 0);
  if (st != GMARK_CSS_OK || same) {
    /* a failure leaves what there was; nothing changed keeps the sets, and the styles a caller holds */
    for (size_t i = 0; i < c.n; i++) {
      gmark_css_atrule_set_free(c.v[i].set);
    }
    gmark_allocator_free(&core->alloc, sets);
    gmark_allocator_free(&core->alloc, signature);
  }
  else {
    for (size_t i = 0; i < c.n; i++) {
      sets[i] = c.v[i].set;
    }
    scoped_free(core, rules);
    rules->sets = sets;
    rules->n = c.n;
    rules->signature = signature;
    rules->signature_length = signature_length;
    rules->version++;
  }
  gmark_allocator_free(&core->alloc, c.v);
  return st;
}

void css_core_scoped_rules_free(css_core * core) {
  scoped_free(core, &core->counter_rules);
  scoped_free(core, &core->resource_rules);
}

/// The set of a family a reference from a tree scope starts at: that of the scope, else of the nearest above it that has one. The family is read again when the document may have changed.
static GMARK_CSS_Status scoped_rules(css_core * core, css_scoped_rules * rules, registered_fn registered, live_fn live, uint32_t context, const GMARK_CSS_Atrule_Set ** set,
    uint64_t * version) {
  const GMARK_CSS_Rule_Index * index = NULL;
  GMARK_CSS_Status st = current(core, &index);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  uint64_t key[4];
  css_index_dependency(core, key);
  if (!rules->valid || memcmp(key, rules->key, sizeof key) != 0) {
    st = build_scoped(core, rules, registered, live);
    if (st != GMARK_CSS_OK) {
      rules->valid = false;
      return st;
    }
    memcpy(rules->key, key, sizeof key);
    rules->valid = true;
  }
  *set = NULL;
  for (; rules->n; context = parent_of_context(core, context)) {
    for (size_t i = 0; i < rules->n && !*set; i++) {
      if (gmark_css_atrule_set_context(rules->sets[i]) == context) {
        *set = rules->sets[i];
      }
    }
    if (*set || context == 0) {
      break;
    }
  }
  if (version) {
    *version = rules->version;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_index_counter_styles(css_core * core, uint32_t context, const GMARK_CSS_Atrule_Set ** set, uint64_t * version) {
  return scoped_rules(core, &core->counter_rules, counters_registered_fn, counters_live_fn, context, set, version);
}

GMARK_CSS_Status css_index_resources(css_core * core, uint32_t context, const GMARK_CSS_Atrule_Set ** set, uint64_t * version) {
  return scoped_rules(core, &core->resource_rules, resources_registered_fn, resources_live_fn, context, set, version);
}

static bool same_text(const char * a, size_t an, const char * b, size_t bn) {
  return an == bn && (an == 0 || memcmp(a, b, an) == 0);
}

/// Whether two sets make the same registrations and report the same diagnostics (a NULL set has neither).
static bool same_properties(const GMARK_CSS_At_Property_Set * x, const GMARK_CSS_At_Property_Set * y) {
  if (x == y) {
    return true;
  }
  if (gmark_css_at_property_count(x) != gmark_css_at_property_count(y) || gmark_css_at_property_diagnostic_total(x) != gmark_css_at_property_diagnostic_total(y) ||
      !css_at_property_private_same(x, y)) {
    return false;
  }
  for (size_t i = 0; i < gmark_css_at_property_count(x); i++) {
    GMARK_CSS_Custom_Info a, b;
    if (!gmark_css_at_property_at(x, i, &a) || !gmark_css_at_property_at(y, i, &b)) {
      return false;
    }
    if (!same_text(a.name, a.name_length, b.name, b.name_length) || !same_text(a.syntax, a.syntax_length, b.syntax, b.syntax_length) || a.inherits != b.inherits ||
        a.has_initial != b.has_initial || !same_text(a.initial_value, a.initial_length, b.initial_value, b.initial_length)) {
      return false;
    }
  }
  for (size_t i = 0;; i++) {
    GMARK_CSS_At_Property_Diagnostic a, b;
    const bool ha = gmark_css_at_property_diagnostic(x, i, &a);
    const bool hb = gmark_css_at_property_diagnostic(y, i, &b);
    if (ha != hb) {
      return false;
    }
    if (!ha) {
      return true;
    }
    if (a.reason != b.reason || a.sheet != b.sheet || a.span.offset != b.span.offset || a.span.end != b.span.end || !same_text(a.name.data, a.name.length, b.name.data, b.name.length)) {
      return false;
    }
  }
}

typedef struct {
  css_core * core;
  css_mixin_scan * scan;   ///< Made when the first sheet asks.
} registered_mixins;

static const GMARK_CSS_Function_Set * registered_mixin_source(void * user, GMARK_CSS_Status * status) {
  registered_mixins * m = user;
  *status = m->scan ? GMARK_CSS_OK : css_index_mixin_scan(m->core, NULL, &m->scan);
  return *status == GMARK_CSS_OK ? css_mixin_scan_set(m->scan) : NULL;
}

/// Compile again the registered sheets that apply mixins where what a mixin of the document may be has changed since they last were. A failure leaves each sheet as it was or as it now is,
/// and the index, which has its own owner of what it holds, as it was.
static GMARK_CSS_Status expand_registered(css_core * core) {
  registered_mixins m = {core, NULL};
  uint64_t dep[4];
  bool stamped = false;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; st == GMARK_CSS_OK && i < core->nregs; i++) {
    css_registered_sheet * r = &core->regs[i];
    if (!css_sheet_expands(r->sheet)) {
      continue;
    }
    if (!stamped) {
      css_index_dependency(core, dep);
      stamped = true;
    }
    if (r->expanded && memcmp(r->expanded_for, dep, sizeof dep) == 0) {
      continue;
    }
    GMARK_CSS_Sheet * made = NULL;
    st = css_sheet_expand(r->sheet, registered_mixin_source, &m, &made);
    if (st == GMARK_CSS_OK) {
      gmark_css_sheet_free(r->expanded);
      r->expanded = made;
      memcpy(r->expanded_for, dep, sizeof dep);
    }
  }
  css_mixin_scan_free(m.scan);
  return st;
}

static GMARK_CSS_Status current(css_core * core, const GMARK_CSS_Rule_Index ** out) {
  uint64_t stamp = 0;
  GMARK_CSS_Status st = compute_stamp(core, &stamp);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (core->index_valid && core->index_stamp == stamp && core->index_structure == core->structure_version && core->index_registration == core->registration_version &&
      core->index_epoch == core->conditions_epoch) {
    core->counters.index_hits++;
    *out = core->index;
    return GMARK_CSS_OK;
  }
  st = expand_registered(core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Rule_Index * fresh = NULL;
  st = build(core, &fresh);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  /* the registrations are of the same sheets as the index and change with it: made before anything is replaced, so that a failure leaves both as they were */
  GMARK_CSS_At_Property_Set * props = NULL;
  st = build_properties(core, &props);
  if (st != GMARK_CSS_OK) {
    gmark_css_rule_index_free(fresh);
    return st;
  }
  /* ... and the custom functions of the `@function` rules, which a compute context is made with as it is with the registrations */
  GMARK_CSS_Function_Set * fns = NULL;
  st = build_functions(core, &fns);
  if (st != GMARK_CSS_OK) {
    gmark_css_at_property_set_free(props);
    gmark_css_rule_index_free(fresh);
    return st;
  }
  /* ... and so are the `@keyframes` rules, which the style of an element samples its animations from */
  GMARK_CSS_Atrule_Set * frames = NULL, ** frame_scopes = NULL;
  size_t nframe_scopes = 0;
  st = build_keyframes(core, &frames, &frame_scopes, &nframe_scopes);
  if (st != GMARK_CSS_OK) {
    gmark_css_at_property_set_free(props);
    gmark_css_function_set_free(fns);
    gmark_css_rule_index_free(fresh);
    return st;
  }
  core->counters.property_collects += props != NULL;
  const bool same_props = same_properties(core->props, props);
  const bool same_fns = css_function_sets_equal(core->fns, fns);
  if (same_props) {
    gmark_css_at_property_set_free(props);   /* nothing a compute context was made with has changed */
    props = core->props;
  }
  if (same_fns) {
    gmark_css_function_set_free(fns);
    fns = core->fns;
  }
  if (!same_props || !same_fns) {
    css_computed_properties_changed(core, props, fns);   /* a set that is the document's own already stays, and is not freed with the old ones */
  }
  css_core_keyframes_free(core);
  core->keyframes = frames;
  core->kf_scopes = frame_scopes;
  core->nkf_scopes = nframe_scopes;
  GMARK_CSS_Rule_Index * old = core->index;
  core->index = fresh;
  core->index_valid = true;
  core->index_stamp = stamp;
  core->index_structure = core->structure_version;
  core->index_registration = core->registration_version;
  core->index_epoch = core->conditions_epoch;
  core->counters.index_builds++;
  core->counters.index_sheets_added += gmark_css_rule_index_sheet_count(fresh);
  core->counters.index_records_rebuilt += gmark_css_rule_index_record_count(fresh);
  gmark_css_rule_index_free(old);
  *out = fresh;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_index_current(css_core * core, const GMARK_CSS_Rule_Index ** out) {
  return current(core, out);
}

GMARK_CSS_Status gmark_cssom_document_index(GMARK_CSSOM_Document * document, const GMARK_CSS_Rule_Index ** out) {
  if (!document || !out) {
    return GMARK_CSS_E_INVALID;
  }
  return current(css_document_core(document), out);
}

GMARK_CSS_Status gmark_cssom_document_index_retained(GMARK_CSSOM_Document * document, GMARK_CSS_Rule_Index ** out) {
  if (!document || !out) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Rule_Index * index = NULL;
  const GMARK_CSS_Status st = current(css_document_core(document), &index);
  if (st == GMARK_CSS_OK) {
    /* retaining moves only the index's count, which is atomic; the const of current() is dropped through void because the index is an incomplete type here */
    const void * held = index;
    *out = gmark_css_rule_index_retain((GMARK_CSS_Rule_Index *)(uintptr_t)held);
  }
  return st;
}
