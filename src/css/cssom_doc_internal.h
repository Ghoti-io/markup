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
 * What the document sources share (css_cssom_document.h): the tree scope and its two lists, the media query list, and the calls between the files. Private.
 *
 * **Who holds what.** The core holds each registered scope with an internal count; a scope holds its parent scope, each of its owner sheets and each entry of its adopted list with an
 * internal count (a sheet listed twice in an adopted list is held twice). A sheet in a `styleSheets` list points back at its scope weakly (`css_sheet::scope`), so a sheet can be refused a
 * second list and found for its removal. A media query list is held by its callers only; the core links the live ones in creation order, weakly, and a list unlinks itself when it dies.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSSOM_DOC_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSSOM_DOC_INTERNAL_H

#include <ghoti.io/markup/css/css_location.h>
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/css/css_cssom.h>
#include <ghoti.io/markup/macros.h>

#include "cssom_internal.h"
#include "cssom_rule_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GMARK_CSSOM_Scope css_scope;
typedef struct GMARK_CSSOM_Media_Query_List css_mql;

struct GMARK_CSSOM_Scope {
  css_obj obj;
  css_core * home;                    ///< The core of the document the scope is registered with, or NULL (removed, or the document was released).
  uint32_t context;
  const void * handle;
  bool shadow;
  bool is_document;
  css_scope * parent;                 ///< The scope that holds the host (an internal count held), or NULL.
  const void * implicit_root;
  css_sheet ** sheets;                ///< `styleSheets`.
  size_t nsheets, capsheets;
  css_sheet ** adopted;               ///< `adoptedStyleSheets`.
  size_t nadopted, capadopted;
};

/// The scope an object is, from the object: `obj` is its first member, so the two pointers are one address and the conversion is defined for an object of that kind
/// (C17 6.7.2.1p15). It goes through a void pointer because -Wstrict-aliasing=1 warns on every direct conversion between two struct pointer types.
static inline css_scope * css_scope_from_obj(css_obj * o) {
  void * p = o;
  return (css_scope *)p;
}
static inline const css_scope * css_scope_from_obj_const(const css_obj * o) {
  const void * p = o;
  return (const css_scope *)p;
}

/// The document's own scope, made with the core.
GMARK_CSS_Status css_scope_create_document(css_core * core, css_scope ** out);

/// The start of the teardown at the release of the document handle: every registered scope lets go of its home and the core lets go of them.
void css_scope_teardown_all(css_core * core);

/// The scope the sheet is listed in as an owner sheet (weak), or NULL.
css_scope * css_sheet_scope(const css_sheet * sheet);

/// The greatest change stamp among the sheets a scope lists (owner sheets and adopted sheets that take part in its document) with the sheets they import; `*sheets` counts those looked at.
GMARK_CSS_Status css_scope_stamp(const css_scope * scope, uint64_t * stamp, uint64_t * sheets);

/// Whether the sheet takes part in the document the scope is registered with: it was made by that document.
bool css_scope_owns(const css_scope * scope, const css_sheet * sheet);

/// The registered scopes ordered by context number (ties by creation); a new array the caller frees, or NULL on memory.
css_scope ** css_scopes_by_context(css_core * core, size_t * count);

/* ---- the index (cssom_index.c) ----------------------------------------------------------------------------------------------------------- */

/// Let go of the index and the sheets registered for the user-agent and user origins.
void css_index_teardown(css_core * core);

/// Read the `@property` rules of a live sheet into `*set` (made on the first rule that can hold one; NULL stays NULL for a sheet that has none), in the document's cascade order
/// when called for each sheet in turn (cssom_snapshot.c). The sheets it imports are read where their `@import` is, under its conditions and in its layer.
GMARK_CSS_Status css_sheet_collect_properties(css_core * core, css_sheet * sheet, GMARK_CSS_At_Property_Set ** set);
/// The same for the `@function` rules (css_custom_function.h): the set owns copies of the rules it defines, and they are the names of the tree scope `context` (a number as the scope's).
GMARK_CSS_Status css_sheet_collect_functions(css_core * core, css_sheet * sheet, uint32_t context, GMARK_CSS_Function_Set ** set);
/// The same for the `@keyframes` rules (and the group and layer rules that hold them): added to `*set`, made first when it is NULL (cssom_index.c freezes it).
GMARK_CSS_Status css_sheet_collect_keyframes(css_core * core, css_sheet * sheet, uint32_t context, GMARK_CSS_Atrule_Set ** set);

/// The `@counter-style` rules of a live sheet and of the sheets it imports (an import's conditions and layer apply), added to `*set`, made first when it is NULL and a rule can hold one
/// (cssom_snapshot.c; cssom_index.c freezes it).
GMARK_CSS_Status css_sheet_collect_counter_styles(css_core * core, css_sheet * sheet, uint32_t context, GMARK_CSS_Atrule_Set ** set);

/// As css_sheet_collect_counter_styles(), for the `@custom-media` rules (css_atrule_set_only_custom_media()).
GMARK_CSS_Status css_sheet_collect_custom_media(css_core * core, css_sheet * sheet, GMARK_CSS_Atrule_Set ** set);
/// The `@location` rules of a live sheet, and of a compiled one, into `set`.
GMARK_CSS_Status css_sheet_collect_locations(css_core * core, css_sheet * sheet, GMARK_CSS_Locations * set);
GMARK_CSS_Status css_compiled_collect_locations(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Locations * set);
GMARK_CSS_Status css_compiled_collect_custom_media(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Atrule_Set ** set);

/// As css_sheet_collect_counter_styles(), for the font, color profile and page rules (css_atrule_set_only_resources()), each with the base URL of its sheet.
GMARK_CSS_Status css_sheet_collect_resources(css_core * core, css_sheet * sheet, uint32_t context, GMARK_CSS_Atrule_Set ** set);
GMARK_CSS_Status css_compiled_collect_resources(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Atrule_Set ** set);

/// The same readers for a compiled sheet registered for the user-agent or user origin, `origin`, and the sheets it imports (cssom_snapshot.c): its rules are the document's, of no tree
/// scope's own. The sets are the ones the live sheets are read into afterwards.
GMARK_CSS_Status css_compiled_collect_properties(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_At_Property_Set ** set);
GMARK_CSS_Status css_compiled_collect_functions(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Function_Set ** set);
GMARK_CSS_Status css_compiled_collect_keyframes(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Atrule_Set ** set);
GMARK_CSS_Status css_compiled_collect_counter_styles(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Atrule_Set ** set);

/// The set to look a counter style of the tree scope `context` up in, current with the document's sheets: NULL when no sheet has a `@counter-style` rule (the predefined styles are all there is).
/// `*version` moves when the rules the sets hold change; the sets, and the styles found in them, stay while it does not (cssom_index.c).
GMARK_CSS_Status css_index_counter_styles(css_core * core, uint32_t context, const GMARK_CSS_Atrule_Set ** set, uint64_t * version);
/// Free the sets.
void css_core_scoped_rules_free(css_core * core);

/// As css_index_counter_styles(), for the font, color profile and page rules.
/// `base` with the `@custom-media` definitions of the document's sheets, the caller's to free; NULL where no sheet has one.
GMARK_CSS_Status css_index_custom_conditions(css_core * core, const GMARK_CSS_Conditions * base, GMARK_CSS_Conditions ** out);
GMARK_CSS_Status css_index_resources(css_core * core, uint32_t context, const GMARK_CSS_Atrule_Set ** set, uint64_t * version);

/// The `@keyframes` of a document, a set for each tree scope that has any (cssom_index.c): whether there are any, a set to start the lookup of the tree scope `context` from (the tree scope's own, else the
/// nearest enclosing tree scope's that has one; the sets are linked, so the search goes up from there), and one that stands for "there are keyframes" when the tree scope is not known. The document's set
/// is `core->keyframes`.
bool css_core_has_keyframes(const css_core * core);
const GMARK_CSS_Atrule_Set * css_core_keyframes_for(const css_core * core, uint32_t context);
const GMARK_CSS_Atrule_Set * css_core_keyframes_any(const css_core * core);
/// Free the sets.
void css_core_keyframes_free(css_core * core);

/// The `@mixin` rules `@apply` may name (css_sheet.h, GMARK_CSS_Sheet_Options::mixins), read from the live sheets of one tree scope (cssom_snapshot.c): a set of rules borrowed from the live
/// sheets and from the trees of the rules that were read again, which live as long as the scan does.
typedef struct css_mixin_scan css_mixin_scan;

/// A scan that holds nothing yet.
GMARK_CSS_Status css_mixin_scan_new(css_core * core, css_mixin_scan ** out);

/// Say which tree scope the sheets read next are in, which tree scope that is nested in (the one that holds its host; ignored for the document, whose number is 0) and whether it is the one
/// the `@apply` that asks for the scan's set is in: the set is made of the rules of that tree scope and those of the ones it is nested in, each under its own tree scope's names.
GMARK_CSS_Status css_mixin_scan_enter(css_mixin_scan * scan, uint32_t context, uint32_t parent, bool home);

/// Read the `@mixin` rules of a sheet into the scan, after those it has: first those of the sheets it imports (an import is at the top of a sheet), under each `@import`'s conditions and in
/// its layer, then its own.
GMARK_CSS_Status css_mixin_scan_sheet(css_mixin_scan * scan, css_sheet * sheet);

/// The `@mixin` rules of a compiled sheet of the user-agent or user origin, read into the scan before the live sheets'.
GMARK_CSS_Status css_mixin_scan_compiled(css_mixin_scan * scan, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin);

/// The set the scan made (frozen; owned by the scan).
const GMARK_CSS_Function_Set * css_mixin_scan_set(const css_mixin_scan * scan);

void css_mixin_scan_free(css_mixin_scan * scan);

/// The mixins visible to the sheet `target` (cssom_index.c): the `@mixin` rules of the sheets of the tree scope it is in, in the order of the cascade ("The name of a @mixin rule is a tree-scoped
/// name"), or its own and its imports' when it takes part in no document.
GMARK_CSS_Status css_index_mixin_scan(css_core * core, css_sheet * target, css_mixin_scan ** out);

/// What a snapshot that applies mixins depends on besides its own sheet: the stamp, the structure, the registrations and the conditions the index is built for.
void css_index_dependency(css_core * core, uint64_t out[4]);

/* ---- imports (cssom_snapshot.c, cssom_sheet.c, cssom_insert.c) -------------------------------------------------------------------------- */

/// Ask the document's import callback for the sheet of the `@import` rule `rule`, which is for `sheet`: `*made` is the new sheet (one reference, the callback's) or NULL, with `*pending` true when
/// the callback said so. `*asked` is false when there is no callback; `*nesting_refused` is true when the callbacks were nested too deep to ask. A refusal of a sheet is the caller's to judge.
/// The mutation guard is held for the call.
GMARK_CSS_Status css_import_ask(css_sheet * sheet, css_rule * rule, bool * asked, css_sheet ** made, bool * pending, bool * nesting_refused);

/// Ask for every `@import` of a sheet that was just made from text and attach what comes (a sheet refused, or a nesting refused, is a diagnostic of the sheet).
GMARK_CSS_Status css_sheet_ask_imports(css_sheet * sheet);

/// Whether `candidate` can become the sheet an import of `host` holds (`host` may be NULL for a rule that is not in a sheet yet): GMARK_CSS_OK, else why not.
GMARK_CSS_Status css_import_check(const css_sheet * host, const css_sheet * candidate);

/// Room for `more` diagnostics of the sheet; false on memory. After it css_sheet_diag_push() cannot fail.
bool css_sheet_diag_reserve(css_sheet * sheet, size_t more);
void css_sheet_diag_push(css_sheet * sheet, GMARK_CSSOM_Parse_Diag_Kind kind, GMARK_CSS_Span span, const char * reference);

/// Attach the sheet to the rule without events or checks (the caller checked with css_import_check() and nothing below can fail).
void css_import_attach(css_rule * rule, css_sheet * sheet);

/// The style of an element or pseudo-element as its effects make it: the after-change style (gmark_cssom_document_after_change_style(): no running transition is given to it) with the running
/// transitions of the document's layout, at their time. Web Animations 1, "commit computed styles": the stack of effects of a target has the transitions below the animations. `*out` is released
/// with gmark_css_computed_free(); NULL for an element that is not rendered. The statuses are gmark_cssom_document_after_change_style()'s.
GMARK_CSS_Status css_document_effect_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GMARK_CSS_Computed_Style ** out);

/// Whether `test` is true of the after-change style of the element and of every element above it, in `*all`: one pass makes them. False for an element that is not rendered.
GMARK_CSS_Status css_document_after_change_all(GMARK_CSSOM_Document * document, const void * element, bool (*test)(void * user, const GMARK_CSS_Computed_Style * style), void * user,
    bool * all);

/// Ask the style of an element or pseudo-element (the after-change one: no running transition, the animations as the sampler has them) for the keyframes of one effect of its `animation-name` list as
/// getKeyframes() has them (`probe`, css_style.h). `probe->found` is false for an element that is not rendered or an effect that has none. The statuses are those of a style computation.
GMARK_CSS_Status css_document_keyframes_probe(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GMARK_CSS_Keyframes_Probe * probe);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSSOM_DOC_INTERNAL_H
