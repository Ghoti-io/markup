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
 * @brief The CSSOM document as the cascade sees it: tree scopes and their `styleSheets`, adopted style sheets, the frozen rule index, imports and `MediaQueryList`
 *   (CSS Object Model, Constructable Stylesheets, Media Queries 4, CSS Cascade 5 and 6).
 *
 * ## The index
 *
 * **The first thing to know about an index: it is borrowed.** gmark_cssom_document_index() returns the document's frozen @ref GMARK_CSS_Rule_Index and keeps the owner;
 * the pointer is valid until the next ask that has to build a new one, or until the document is released. A caller that holds it across an ask retains it
 * (gmark_css_rule_index_retain()), and a thread that computes styles while the writer goes on takes its own owner with gmark_cssom_document_index_retained(): the count is
 * atomic and the index, with the snapshots it holds, goes with the last.
 *
 * The index is built from what the document holds: the user-agent and user sheets the caller registered (compiled, as given), then the author sheets: for each tree scope in
 * order of its context number, the owner sheets of its `styleSheets` in list order, then its adopted sheets. A sheet takes part when it is not `disabled`, its media query list
 * is true for the document's conditions, and it belongs to the document (an adopted sheet's constructor document is the scope's document; an owner sheet's too). Each takes
 * part as its snapshot (gmark_cssom_sheet_snapshot()), registered with its origin, the scope's context number, handle, shadow flag and parent scope, and the sheet's implicit
 * root (the parent of its owner node), so the checks of the index itself (a shadow tree's context greater than its host's) are the checks of the registrations. A sheet that
 * is listed more than once in a scope's adopted list takes part once, at its **last** position.
 *
 * The index is **cached** on the tuple of its inputs: the greatest change stamp among every sheet the scopes list, with the sheets they import (the composite versions of
 * css_cssom_sheet.h), the document's structure version (a scope, a `styleSheets` list or an adopted list changed), its registration version and the identity of its
 * conditions object. The same pointer is returned while the tuple is unchanged; any change builds one new index, lazily, at the next ask, however many changes came before, so n
 * mutations and one ask cost one build (O(the records of the document)). Replacing the environment with the same conditions object changes nothing, and replacing it with
 * another builds a new index whose **snapshots are the same objects**: the compiled sheets do not depend on the environment, so a resize recompiles nothing.
 *
 * ## Tree scopes
 *
 * A @ref GMARK_CSSOM_Scope is a tree scope: the document's, or a shadow tree's. The document makes scope 0 itself. Each scope has an ordered list of owner sheets (`document.styleSheets`,
 * `shadowRoot.styleSheets`: what the caller puts there in tree order of the owner nodes, since the library does not see the caller's tree) and an ordered list of adopted sheets
 * (`adoptedStyleSheets`, constructed sheets only, each checked to be the document's own). A scope moved to another document (gmark_cssom_scope_reparent()) **keeps both lists
 * unchanged**; the new document's index takes the sheets that were made by that document and the others stay listed, take part nowhere and take part again if the scope returns.
 *
 * ## Imports
 *
 * The library never fetches. When a sheet is made from text, or an `@import` rule is inserted, the document's import callback is asked for the sheet; it answers with a new
 * sheet (one owner given to the rule), or says the import is **pending** (nothing contributes until gmark_cssom_import_rule_complete()) or **failed**. Imports are single-owner
 * (css_cssom_rule.h), a refusal of a sheet that has an owner or would make a cycle is a diagnostic of the sheet and the import contributes nothing.
 *
 * ## MediaQueryList
 *
 * gmark_cssom_match_media() makes the object `matchMedia()` returns. gmark_cssom_document_set_conditions() is the environment change and runs "evaluate media queries and report
 * changes": every list that has a listener is evaluated once (lists of the same text once between them), and a list whose answer changed calls its listeners in registration order,
 * after the change is complete. A list with no listener is evaluated when `matches` asks.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_CSSOM_DOCUMENT_H
#define GHOTI_IO_GMARK_CSS_CSS_CSSOM_DOCUMENT_H

#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_cssom_core.h>
#include <ghoti.io/markup/css/css_cssom_decl.h>
#include <ghoti.io/markup/css/css_selector.h>
#include <ghoti.io/markup/css/css_property.h>
#include <ghoti.io/markup/css/css_cssom_media.h>
#include <ghoti.io/markup/css/css_cssom_rule.h>
#include <ghoti.io/markup/css/css_cssom_sheet.h>
#include <ghoti.io/markup/css/css_layer.h>
#include <ghoti.io/markup/css/css_sheet.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- tree scopes ---------------------------------------------------------------------------------------------------------------------------- */

/** @brief A tree scope: the document's or a shadow tree's (the struct is private). Reference counted with a plain count: the document's writer thread only. */
typedef struct GMARK_CSSOM_Scope GMARK_CSSOM_Scope;

/**
 * @struct GMARK_CSSOM_Scope_Options
 * @brief What a tree scope is made with. Start from gmark_cssom_scope_options_default().
 */
typedef struct {
  size_t size;                    ///< `sizeof` this struct as the caller's header has it. Required, and first so that the struct can grow.
  const void * handle;            ///< The scope's handle, the interface's `tree_scope` (opaque, never dereferenced). Required for a shadow scope; the document's is NULL.
  bool shadow;                    ///< The scope is a shadow tree.
  GMARK_CSSOM_Scope * parent;     ///< The scope that holds the host element. NULL: the document's scope. Kept alive by this one.
  uint32_t context;               ///< The context number, assigned in shadow-including tree order (css_sheet.h). 0 takes the next number in the order the scopes are made, which is right when a host's scope is made before its shadow trees.
  const void * implicit_root;     ///< The root of an `@scope` rule with no prelude in a sheet adopted by this scope: the shadow host. NULL for none.
} GMARK_CSSOM_Scope_Options;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSSOM_Scope_Options gmark_cssom_scope_options_default(void);

/**
 * @brief Register a tree scope with the document.
 *
 * @param document The document. Not NULL.
 * @param options NULL for the defaults (a scope with no handle, which is not a shadow scope).
 * @param out Receives the scope with one external reference of the caller's, which the document also holds until gmark_cssom_scope_remove(); written only on success. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, a shadow scope with no handle, a parent of another document or one that is not registered); GMARK_CSS_E_LIMIT_CSSOM
 *   (`max_scopes`, or the objects); GMARK_CSS_E_REENTRANT; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_scope_new(GMARK_CSSOM_Document * document, const GMARK_CSSOM_Scope_Options * options, GMARK_CSSOM_Scope ** out);

/** @brief The document's own scope (context 0), borrowed: it lives as long as the document. NULL for NULL or a released document. */
GMARK_API GMARK_CSSOM_Scope * gmark_cssom_document_scope(GMARK_CSSOM_Document * document);

/** @brief Take another external reference. Writer thread only. @return The scope. */
GMARK_API GMARK_CSSOM_Scope * gmark_cssom_scope_retain(GMARK_CSSOM_Scope * scope);

/** @brief Give one back. NULL is ignored. A registered scope is held by its document as well. */
GMARK_API void gmark_cssom_scope_release(GMARK_CSSOM_Scope * scope);

/** @brief The scope's id, from the document's counter. 0 for NULL. */
GMARK_API uint64_t gmark_cssom_scope_id(const GMARK_CSSOM_Scope * scope);

/** @brief The scope's context number (0 for the document's), its handle, whether it is a shadow tree, and its parent (borrowed; NULL for the document's scope and for a child of it). */
GMARK_API uint32_t gmark_cssom_scope_context(const GMARK_CSSOM_Scope * scope);
GMARK_API const void * gmark_cssom_scope_handle(const GMARK_CSSOM_Scope * scope);
GMARK_API bool gmark_cssom_scope_shadow(const GMARK_CSSOM_Scope * scope);
GMARK_API GMARK_CSSOM_Scope * gmark_cssom_scope_parent(const GMARK_CSSOM_Scope * scope);

/** @brief The document the scope belongs to now, or NULL for a scope that was removed or whose document was released. */
GMARK_API GMARK_CSSOM_Document * gmark_cssom_scope_document(const GMARK_CSSOM_Scope * scope);

/**
 * @brief Take the scope out of its document: its owner sheets and adopted sheets no longer take part (one `SHEET_REMOVED` for each owner sheet, whose `owner_node` becomes NULL, and one
 *   `ADOPTED_CHANGED` if it adopted any), and the scope is a valid, empty object that belongs to no document.
 *
 * @return GMARK_CSS_OK (`UNCHANGED` for a scope that is already removed); GMARK_CSS_E_INVALID (NULL, or the document's own scope); GMARK_CSS_E_REENTRANT; GMARK_CSS_E_LIMIT_CSSOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_scope_remove(GMARK_CSSOM_Scope * scope, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief Move the scope to another document (a shadow root adopted by a template, a node adopted into another document), with `parent` (a scope of that document) or NULL for its own scope as the
 *   scope that holds the host.
 *
 * Both lists are kept (see the file's description). The old document and the new one each send one `ADOPTED_CHANGED` if the scope has any sheet to move out of or into their cascade. Moving
 * a scope to the document it is in with the parent it has is `UNCHANGED`.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (NULL, the document's own scope, a parent that is not a registered scope of `document`, or a scope that was removed); GMARK_CSS_E_REENTRANT;
 *   GMARK_CSS_E_LIMIT_CSSOM (`max_scopes` of the new document); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_scope_reparent(GMARK_CSSOM_Scope * scope, GMARK_CSSOM_Document * document, GMARK_CSSOM_Scope * parent, GMARK_CSSOM_Outcome * outcome);

/* ---- `styleSheets` -------------------------------------------------------------------------------------------------------------------------- */

/** @brief How many owner sheets the scope lists. 0 for NULL. */
GMARK_API size_t gmark_cssom_scope_sheet_count(const GMARK_CSSOM_Scope * scope);

/** @brief `styleSheets[index]`: the sheet at the index, retained, or NULL past the end. */
GMARK_API GMARK_CSSOM_Sheet * gmark_cssom_scope_sheet_at(const GMARK_CSSOM_Scope * scope, size_t index);

/**
 * @brief Put an owner sheet into `styleSheets` at the index (the caller's tree order of the owner nodes).
 *
 * The scope holds the sheet. A sheet that is constructed, that an `@import` holds, that is in a scope already, or that belongs to another document is refused. One `SHEET_ADDED`.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INDEX_SIZE; GMARK_CSS_E_INVALID (NULL, a sheet of another document); GMARK_CSS_E_INVALID_STATE (constructed, owned by an import, or already in a scope);
 *   GMARK_CSS_E_REENTRANT; GMARK_CSS_E_LIMIT_CSSOM; GMARK_CSS_E_OOM. Nothing changes on a failure.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_scope_insert_sheet(GMARK_CSSOM_Scope * scope, GMARK_CSSOM_Sheet * sheet, size_t index, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief Take an owner sheet out of `styleSheets`: it leaves the cascade, **stays a valid, mutable object** with `owner_node` NULL that keeps its rules, and one `SHEET_REMOVED` is sent.
 * @return GMARK_CSS_OK; GMARK_CSS_E_NOT_FOUND (the sheet is not in this scope); GMARK_CSS_E_INVALID; GMARK_CSS_E_REENTRANT; GMARK_CSS_E_LIMIT_CSSOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_scope_remove_sheet(GMARK_CSSOM_Scope * scope, GMARK_CSSOM_Sheet * sheet, GMARK_CSSOM_Outcome * outcome);

/* ---- `adoptedStyleSheets` ------------------------------------------------------------------------------------------------------------------- */

/** @brief How many sheets the scope adopted, a sheet listed twice counted twice. 0 for NULL. */
GMARK_API size_t gmark_cssom_scope_adopted_count(const GMARK_CSSOM_Scope * scope);

/** @brief `adoptedStyleSheets[index]`, retained, or NULL past the end. */
GMARK_API GMARK_CSSOM_Sheet * gmark_cssom_scope_adopted_at(const GMARK_CSSOM_Scope * scope, size_t index);

/**
 * @brief Insert a constructed sheet into the scope's adopted list at the index. O(the length of the list).
 *
 * The sheet must be constructed by the document the scope belongs to now (GMARK_CSS_E_NOT_ALLOWED: CSSOM's NotAllowedError for a sheet that is not constructed or was constructed by
 * another document). The same sheet may be listed more than once; it takes part once, at its last position. One `ADOPTED_CHANGED`. The list is bounded by the document's `max_adopted`.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_NOT_ALLOWED; GMARK_CSS_E_INDEX_SIZE; GMARK_CSS_E_INVALID; GMARK_CSS_E_REENTRANT; GMARK_CSS_E_LIMIT_CSSOM; GMARK_CSS_E_OOM. Nothing changes on a failure.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_scope_adopted_insert(GMARK_CSSOM_Scope * scope, GMARK_CSSOM_Sheet * sheet, size_t index, GMARK_CSSOM_Outcome * outcome);

/** @brief Remove the entry at the index. One `ADOPTED_CHANGED`. @return GMARK_CSS_OK; GMARK_CSS_E_INDEX_SIZE; GMARK_CSS_E_INVALID; GMARK_CSS_E_REENTRANT; GMARK_CSS_E_LIMIT_CSSOM. */
GMARK_API GMARK_CSS_Status gmark_cssom_scope_adopted_remove(GMARK_CSSOM_Scope * scope, size_t index, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief The `adoptedStyleSheets` setter: replace the whole list. Every sheet is checked first (GMARK_CSS_E_NOT_ALLOWED), and the list is left as it was on any failure. A list equal to the
 *   current one is `UNCHANGED`.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_scope_adopted_set(GMARK_CSSOM_Scope * scope, GMARK_CSSOM_Sheet * const * sheets, size_t count, GMARK_CSSOM_Outcome * outcome);

/* ---- the user-agent and user sheets, the environment ---------------------------------------------------------------------------------------- */

/**
 * @brief Register a compiled sheet of the user-agent or user origin (they are immutable and the caller's: no CSSOM object stands for them). The index takes them first, in order of
 *   registration. The sheet is retained. One `SHEET_ADDED` with no sheet object.
 *
 * The rules of the sheet that define a name (`@keyframes`, `@property`, those inside `@private` included, `@function`, `@mixin`, `@counter-style`), and those of the sheets it imported when
 * it was compiled, are read as the author's are (css_cssom_computed.h), under the document's conditions and below the author's.
 *
 * An `@apply` of the registered sheet, or of a sheet it imported, names a mixin of the document, as its `animation-name` and its function calls do: the mixins of the registered sheets and of the
 * author's sheets of the document's own tree scope, the later origin winning. For that a sheet that was compiled with no `mixins` source is compiled again, with the options of its compile and the
 * sheets its imports gave, when the document needs its rules, and again when the mixins or the conditions may have changed; the limits of its compile apply, and a failure is the failure of the
 * call that needed the rules. The sheet the caller holds is not changed. A sheet compiled with a `mixins` source, or from a tree no parse made, stays as it was compiled. The `@font-face`, `@font-feature-values`, `@font-palette-values`, `@color-profile`, `@page`, `@position-try` and `@view-transition` rules are those gmark_cssom_document_resource_rules() looks up.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (NULL, an origin that is neither); GMARK_CSS_E_INVALID_STATE (the sheet is registered already); GMARK_CSS_E_REENTRANT; GMARK_CSS_E_LIMIT_CSSOM;
 *   GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_register_sheet(GMARK_CSSOM_Document * document, GMARK_CSS_Origin origin, GMARK_CSS_Sheet * sheet, GMARK_CSSOM_Outcome * outcome);

/** @brief Take a registered sheet out. @return GMARK_CSS_OK; GMARK_CSS_E_NOT_FOUND; GMARK_CSS_E_INVALID; GMARK_CSS_E_REENTRANT; GMARK_CSS_E_LIMIT_CSSOM. */
GMARK_API GMARK_CSS_Status gmark_cssom_document_unregister_sheet(GMARK_CSSOM_Document * document, GMARK_CSS_Sheet * sheet, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief The conditions object the document evaluates media and supports conditions with, **borrowed**. NULL for NULL.
 *
 * The pointer is valid until gmark_cssom_document_set_conditions() replaces the conditions, or until the document is released: the document lets go of the object it replaces, and
 * the object is freed with the last reference to it. A caller that keeps the pointer across a call that can replace the conditions (a binding that caches it in a wrapper, a
 * callback that runs while the environment changes) takes its own reference with gmark_cssom_document_conditions_retained() instead.
 */
GMARK_API const GMARK_CSS_Conditions * gmark_cssom_document_conditions(const GMARK_CSSOM_Document * document);

/**
 * @brief The conditions object of the document with a reference of the caller's own (gmark_css_conditions_free() gives it back); it stays valid whatever the document does next. The
 *   count is atomic. NULL for NULL.
 */
GMARK_API GMARK_CSS_Conditions * gmark_cssom_document_conditions_retained(const GMARK_CSSOM_Document * document);

/**
 * @brief The environment change (a resize, a scheme switch): the document retains the new conditions object, the generation increases (one `CONDITIONS_CHANGED`), the next ask for the index
 *   builds a new one, and "evaluate media queries and report changes" runs: see the file's description.
 *
 * The evaluation of the lists with listeners is done **before** anything changes, so a failure of it (a unit the environment cannot answer, a limit, memory) leaves the document as it was.
 * The same object as the document has is `UNCHANGED`. Listeners run after the change is complete, may read any object and may not mutate (GMARK_CSS_E_REENTRANT); the first status one of them
 * returns is `outcome->observer_status`, and delivery goes on.
 *
 * @param conditions The new conditions object, made with the document's registry. Not NULL; retained.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_REENTRANT; GMARK_CSS_E_LIMIT_CSSOM; the statuses of evaluating a media query list; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_set_conditions(GMARK_CSSOM_Document * document, const GMARK_CSS_Conditions * conditions, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief "Evaluate media queries and report changes" for the media query lists that name a custom media (`(--name)`), whose definitions change with the sheets and not with the conditions.
 *
 * Call it where the rendering is updated. The listeners of each list with an answer that differs from the one they were last told (or had when the first of them was added) are called, as
 * gmark_cssom_document_set_conditions() calls them; `matches` read in between does not count as told. It returns at once while the document's generation stands. Lists that name no custom media
 * change with the conditions alone and are not asked.
 *
 * @param outcome `CHANGED` when a list's answer changed, and the first status a listener returned (`observer_status`); NULL if not wanted.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_REENTRANT; the statuses of evaluating a media query list (nothing is reported or recorded then); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_report_media_changes(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief The document's frozen rule index (see the file's description). **Borrowed**: valid until the next ask that builds a new one, and until the document is released.
 *
 * @param document The document. Not NULL.
 * @param out Receives the index; written only on success. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_UNSUPPORTED (a unit of a media query that the environment cannot answer); GMARK_CSS_E_INVALID with the registrations contradicting
 *   each other (a shadow tree's context not greater than its host's); the limits of a snapshot and of the index; GMARK_CSS_E_OOM. On any failure the previous index is kept and nothing changed.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_index(GMARK_CSSOM_Document * document, const GMARK_CSS_Rule_Index ** out);

/** @brief The same, with an owner for the caller: release it with gmark_css_rule_index_free(). This is what a reader thread takes while the writer goes on. */
GMARK_API GMARK_CSS_Status gmark_cssom_document_index_retained(GMARK_CSSOM_Document * document, GMARK_CSS_Rule_Index ** out);

/* ---- observers and events ------------------------------------------------------------------------------------------------------------------------------ */

/**
 * @brief The dependency bits of an event whose selectors the library does not list: every `GMARK_CSS_DEP_*` there is. A rule that holds rules (a group), a whole sheet, a sheet-list or
 *   adopted-list change and a finished import affect rules whose selectors the event does not name, so the summary says "anything".
 */
#define GMARK_CSSOM_DEP_ALL 0x7ffffu

/**
 * @struct GMARK_CSSOM_Event
 * @brief One notification, as an observer sees it: valid for the call only.
 *
 * Each mutation that changed something produces **one** event, after the mutation is complete and consistent and before the call returns (or, in a batch, at the end of the outermost
 * batch, in the order the mutations were made). The object pointers are **borrowed**: the document holds them for the delivery even if a later event of the same batch removed or freed them
 * for everyone else, so a binding can queue a record for the object's wrapper. Take your own reference to keep one.
 *
 * **The affected set** is data computed from what the mutation already touched; nothing in it walks the sheet.
 * - A rule event (`RULE_INSERTED`, `RULE_REMOVED`, `RULE_REPLACED`) and a declaration event of a rule's block (`DECLARATIONS_CHANGED`) carry, for a style rule, its selector list
 *   (`selectors`, parsed as the rule reads it, and `selectors_before` for a replace) with the dependency summary of each (`GMARK_CSS_DEP_*` in `kinds`, the state bits and the attribute
 *   names), and, for `@media`, `@import` and `@supports`, the condition dependency summary (`has_condition`, as `gmark_css_media_list_dependencies()` gives it). A rule that holds rules lists no selector (its `descendants` count says how
 *   many it holds), and its `selector_dependencies.kinds` is GMARK_CSSOM_DEP_ALL; so is the summary of a whole-sheet event.
 * - A declaration event lists the changed properties ascending without repeats (a shorthand contributes its longhands), the names of the changed custom properties ascending by bytes, and
 *   whether `all` is among them. An inline-style event also carries the element.
 * - **`summary_complete` false** says the summary could not be made (an allocation failed after the mutation was complete): treat everything as affected.
 */
typedef struct {
  size_t size;                       ///< `sizeof` this struct.
  GMARK_CSSOM_Event_Kind kind;
  uint64_t generation;               ///< The document's generation after the mutation this event is about.
  uint64_t sheet_id;                 ///< The sheet's id, or 0 for none (a user-agent or user sheet, a declaration of no sheet).
  uint64_t rule_id;                  ///< The rule's id, or 0 for none.
  GMARK_CSSOM_Sheet * sheet;         ///< Borrowed. NULL for none.
  GMARK_CSSOM_Rule * rule;           ///< Borrowed. NULL for none (a whole sheet replaced).
  GMARK_CSSOM_Decl * declaration;    ///< Borrowed. The declaration block of a declaration or inline-style event.
  GMARK_CSSOM_Scope * scope;         ///< Borrowed. The tree scope of a sheet-list or adopted-list event.
  const void * element;              ///< The owner element of an inline style (the caller's handle).
  /** The rule's place when the event happened: the indexes from the sheet's `cssRules` down to the rule (a removed rule: where it was). In a batch the graph may have moved on; ids and
   *  pointers are the reliable pair. `has_path` is false for an event with no rule, and when the path could not be made. */
  const size_t * path;
  size_t path_length;
  bool has_path;
  /** The rule is not attached to a sheet now, at delivery: this event removed it, or a later event of the batch did. */
  bool detached_since;
  bool attribute_written;            ///< An inline-style event: the element's `style` attribute was written.
  bool summary_complete;
  size_t descendants;                ///< The rules inside the rule.
  const GMARK_CSS_Selector_List * selectors;          ///< The rule's selector list after the event, or NULL.
  const GMARK_CSS_Selector_List * selectors_before;   ///< ... and before it (a replace), or NULL.
  GMARK_CSS_Selector_Dependencies selector_dependencies;          ///< Of `selectors`; GMARK_CSSOM_DEP_ALL in `kinds` where they are not listed; 0 where selectors are not affected.
  GMARK_CSS_Selector_Dependencies selector_dependencies_before;   ///< Of `selectors_before`.
  bool has_condition;                ///< `condition_dependencies` is filled.
  GMARK_CSS_Condition_Dependencies condition_dependencies;
  const GMARK_CSS_Property_Id * properties;           ///< Changed properties (longhands), ascending.
  size_t property_count;
  bool all_changed;                  ///< `all` is among them.
  const GMARK_CSS_String * custom_names;              ///< Changed custom properties, ascending by bytes.
  size_t custom_count;
} GMARK_CSSOM_Event;

/**
 * @brief An observer: called for each event after the mutation is complete. Callbacks are synchronous, run in registration order, may read any object, and may **not** mutate: a mutation
 *   from inside is GMARK_CSS_E_REENTRANT (so is begin/end of a batch). Registering and removing observers is allowed. A status other than GMARK_CSS_OK is reported as the call's
 *   `observer_status` (the first one), the mutation stays, and the others are called. A callback may release the document handle: the delivery then ends, and no observer is called after the one that released it.
 */
typedef GMARK_CSS_Status (*GMARK_CSSOM_Observer_Fn)(void * user, const GMARK_CSSOM_Event * event);

/** @brief An observer's handle: a number the document never reuses. */
typedef uint64_t GMARK_CSSOM_Observer_Handle;

/**
 * @brief Register an observer. It is called for the events made **after** this call (one registered during a delivery, or between the mutations of a batch, is not called for the events
 *   already made).
 *
 * @param handle Receives the handle; written only on success. May be NULL for an observer that stays until the document goes.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (NULL document or function); GMARK_CSS_E_LIMIT_CSSOM (`max_observers`); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_observe(GMARK_CSSOM_Document * document, GMARK_CSSOM_Observer_Fn fn, void * user, GMARK_CSSOM_Observer_Handle * handle);

/** @brief Remove an observer; it is not called again, not even for an event being delivered. @return GMARK_CSS_OK; GMARK_CSS_E_NOT_FOUND (never registered, or removed); GMARK_CSS_E_INVALID. */
GMARK_API GMARK_CSS_Status gmark_cssom_document_unobserve(GMARK_CSSOM_Document * document, GMARK_CSSOM_Observer_Handle handle);

/** @brief How many observers are registered. 0 for NULL. */
GMARK_API size_t gmark_cssom_document_observer_count(const GMARK_CSSOM_Document * document);

/**
 * @brief Begin a batch (an editor transaction): delivery of the events is deferred to the end of the outermost batch, in the order the mutations were made, while versions and the generation
 *   still move with each mutation. Batches nest. A mutation that finds the batch full (`max_queued_events`), or cannot make room, is refused with nothing changed; the queue's memory counts against `max_live_bytes`, so a batch that has filled that budget refuses the next mutation the same way.
 * @return GMARK_CSS_OK; GMARK_CSS_E_REENTRANT (from an observer); GMARK_CSS_E_LIMIT_CSSOM (the depth would pass 2^32 - 1).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_begin_batch(GMARK_CSSOM_Document * document);

/**
 * @brief End a batch. At the end of the outermost one the queued events are delivered; `outcome->observer_status` is the first failure of an observer.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID_STATE (no batch is open); GMARK_CSS_E_REENTRANT.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_end_batch(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome);

/** @brief How many batches are open. 0 for NULL. */
GMARK_API size_t gmark_cssom_document_batch_depth(const GMARK_CSSOM_Document * document);

/* ---- imports ---------------------------------------------------------------------------------------------------------------------------- */

/* The import callback (GMARK_CSSOM_Import_Fn, GMARK_CSSOM_Import_Request, GMARK_CSSOM_Import_Outcome) is declared in css_cssom_core.h, with the config that names it. */

/** @brief How many `@import` rules of the sheet's own list are pending: what a `replace()` promise (or a load event) waits on. 0 for NULL. */
GMARK_API size_t gmark_cssom_sheet_pending_imports(const GMARK_CSSOM_Sheet * sheet);

/** @brief Whether the `@import` rule is pending (the callback said so and gmark_cssom_import_rule_complete() has not come). */
GMARK_API bool gmark_cssom_import_rule_pending(const GMARK_CSSOM_Rule * rule);

/* ---- MediaQueryList --------------------------------------------------------------------------------------------------------------------- */

/** @brief A `MediaQueryList` (the struct is private). Reference counted like every object: the document's writer thread only. */
typedef struct GMARK_CSSOM_Media_Query_List GMARK_CSSOM_Media_Query_List;

/**
 * @brief A listener: called with the list and its new `matches` when the environment changed the answer. It runs after the change, may read any object and may not mutate.
 * @return GMARK_CSS_OK, or a status that is reported as the call's `observer_status`.
 */
typedef GMARK_CSS_Status (*GMARK_CSSOM_Media_Listener)(void * user, GMARK_CSSOM_Media_Query_List * list, bool matches);

/**
 * @brief `matchMedia(text)`: parse the text as a media query list (an invalid query is `not all`, the empty text matches) and return the object, with one external reference of the caller's.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_LIMIT_CSSOM (`max_media_query_lists`, the objects); the limits of the parse; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_match_media(GMARK_CSSOM_Document * document, const char * text, size_t length, GMARK_CSSOM_Media_Query_List ** out);

/** @brief Take another external reference. @return The list. */
GMARK_API GMARK_CSSOM_Media_Query_List * gmark_cssom_media_query_list_retain(GMARK_CSSOM_Media_Query_List * list);

/** @brief Give one back. NULL is ignored. */
GMARK_API void gmark_cssom_media_query_list_release(GMARK_CSSOM_Media_Query_List * list);

/** @brief `media`: the query list as CSSOM serializes it, in a new buffer (gmark_cssom_buffer_free()). */
GMARK_API GMARK_CSS_Status gmark_cssom_media_query_list_media(const GMARK_CSSOM_Media_Query_List * list, char ** out, size_t * length);

/**
 * @brief `matches`: the list evaluated for the document's conditions, **cached per conditions object**: asking again without an environment change evaluates nothing.
 * @return GMARK_CSS_OK; GMARK_CSS_E_UNSUPPORTED (a unit the environment cannot answer); the limits of the evaluation; GMARK_CSS_E_OOM. After the document handle was released the last answer.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_media_query_list_matches(GMARK_CSSOM_Media_Query_List * list, bool * matches);

/**
 * @brief `addListener` / `addEventListener('change')`: add a listener. The same function and user pair is added once (UNCHANGED). Allowed from inside a listener: the new one is not called for the
 *   event being delivered. A listener (or an observer of the same change) may release the document handle: no listener is called after it. @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_UNSUPPORTED and the other statuses of an evaluation; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_media_query_list_add_listener(GMARK_CSSOM_Media_Query_List * list, GMARK_CSSOM_Media_Listener fn, void * user);

/** @brief `removeListener`: remove the pair; one that is not there is ignored. Allowed from inside a listener: a listener removed is not called for the event being delivered. */
GMARK_API GMARK_CSS_Status gmark_cssom_media_query_list_remove_listener(GMARK_CSSOM_Media_Query_List * list, GMARK_CSSOM_Media_Listener fn, void * user);

/** @brief How many listeners the list has. 0 for NULL. */
GMARK_API size_t gmark_cssom_media_query_list_listener_count(const GMARK_CSSOM_Media_Query_List * list);

/* ---- CSS.supports() ----------------------------------------------------------------------------------------------------------------------- */

/**
 * @brief `CSS.supports(property, value)` over the document's conditions object (css_condition.h): whether the property is supported with the value, with the document's support policy.
 * @param property The property name, NUL-terminated (a custom property is supported with any value). @param value The value text, NUL-terminated.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument); the limits of the evaluation; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_supports(const GMARK_CSSOM_Document * document, const char * property, const char * value, bool * result);

/** @brief `CSS.supports(conditionText)` over the document's conditions object: the text is a `<supports-condition>` (a bare declaration is allowed). */
GMARK_API GMARK_CSS_Status gmark_cssom_supports_text(const GMARK_CSSOM_Document * document, const char * text, size_t length, bool * result);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_CSSOM_DOCUMENT_H
