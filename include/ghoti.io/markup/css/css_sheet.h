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
 * @file css_sheet.h
 * @brief Style sheets, the rule index and the cascade entries of an element.
 *
 * Normative text: CSS Cascading and Inheritance 5 (the order of appearance, layers, `@import`) and 6 (`@scope` and its proximity), CSS Nesting 1, CSS Namespaces 3, CSS Scoping 1
 * and CSS Shadow Parts 1 (the contexts of the shadow trees), as served 2026-10-28.
 *
 * ## The sheet
 *
 * gmark_css_sheet_compile() turns a parsed style sheet (css_core.h) into an immutable, reference counted, thread-shareable @ref GMARK_CSS_Sheet. Its compiled form is one record
 * for each (style rule, complex selector), with the selector (compiled once, css_selector.h), its specificity (with `&` resolved against the parent rule), the typed
 * declarations of the rule (parsed once through the registry and shared by every element they apply to), the rule's layer (a node of the sheet's own layer tree, so a sheet does
 * not depend on a document's registry), its `@scope` chain, and its place among the rules. **Nesting is resolved without textual expansion**: `&` refers to the parent's selector
 * list and the matcher evaluates it as `:is()` of it, so a rule nested d deep inside lists of k selectors costs O(d x k) to compile; a relative nested selector (or one with no
 * `&`) gets the implied `&` and its descendant combinator, with the specificity of an explicit one; a run of declarations after a nested rule (a nested declarations rule)
 * has its own place among the rules, so that a declaration after a nested rule beats the nested rule's declaration of equal specificity. `@namespace` fills the prefix map of
 * the selectors after it; a selector with a prefix it does not declare is invalid. `@layer` statements and blocks, anonymous and nested ones, are recorded. `@import` is read where
 * it may be, and the sheet asks the caller for the imported sheet: the library never fetches.
 *
 * **A sheet keeps its conditions as data.** Compiling evaluates nothing: every conditional group rule (`@media`, `@supports`, `@container`, `@starting-style`, `@when` and `@else`,
 * and the conditions of an `@import`) becomes a **condition node** of the sheet (the parsed condition, immutable, with a link to the node it is inside), and every record, layer occurrence and
 * import carries the node it is under. So the same compiled sheet serves any number of environments: a resize is a new @ref GMARK_CSS_Conditions and a new index, and the sheet is untouched.
 * A condition that cannot be read makes a node that never applies (a media query list replaces an invalid query by `not all`, as Media Queries 4 says), with a diagnostic. Rules nested in a style rule
 * (`.a { @media (...) { color: red; & b { } } }`) are condition nodes over the nested records, a declaration directly in one being the implied `& { }`. `@else` joins the rule before it (the draft's
 * chain, which any conditional group rule other than `@else` begins: `@media`, `@supports`, `@container`, `@when`): it applies only if no rule earlier in its chain did, and after an
 * `@container` that is a matter of the element. `@import ... scope()` wraps the imported sheet's rules in an implicit `@scope`, shared through a prefix link (O(1) a record).
 * The caller's import callback is asked for **every** import, with the conditions parsed in the request, so that a caller can decline to fetch what is false for its environment; the index drops
 * the imports and the records whose conditions are false.
 *
 * **`@apply` is expanded when the sheet is compiled** (CSS Functions and Mixins 1, "The @apply Rule": "''@apply'' rules are processed <em>before</em> any styles are applied, as they effectively
 * modify the stylesheet itself"). An `@apply` in a style rule, or in a conditional group rule in one, is replaced in place by the body of the `@mixin` it names: the declarations of the body
 * are the style rule's own, in the place the `@apply` was among its other declarations (so a later declaration of the rule wins over the mixin's, and an earlier one loses), and the nested
 * rules and group rules of the body are nested in the style rule. The parameters of the mixin are **private properties** of the application (css_private_internal.h, the hygiene is the one of
 * `@private`: a parameter is a custom property of a name no author can write, declared on the element the rule selects with the value of the argument, or the default of the parameter,
 * and a typed parameter is registered with its type, so that the value is computed where it is declared); an `@contents` in the body is replaced by the block the `@apply` passed, or by its own
 * fallback block, and the block is read in the scope of the `@apply`. An `@apply` that names no mixin, that passes more arguments than the mixin has parameters, or that names a mixin that
 * is being applied already (a cycle) does nothing. Where `@apply` finds its mixins is GMARK_CSS_Sheet_Options::mixins; GMARK_CSS_Sheet_Options::max_mixin_depth and
 * ::max_mixin_expansions bound the expansion.
 *
 * ## The index
 *
 * An index is built for one @ref GMARK_CSS_Conditions (GMARK_CSS_Rule_Index_Options::conditions, required when a sheet holds a condition node). It evaluates every node
 * **once**, as the sheet is added (a node under a node is evaluated after its parent, so n nested rules cost O(n)), drops the records and imports whose chain is false, and declares
 * the layers of the occurrences whose chain is true **before** the next occurrence, so a layer introduced by a false `@media` or a false `@import ... supports()` is never declared
 * (Cascade 5, 6.4.3), while one introduced inside an `@container` is, because the condition can differ for elements. A chain with a container node keeps its record flagged
 * element-dependent, and gmark_css_rules_collect() asks the container interface of the conditions about it for the element, after the selector has matched. Records under
 * `@starting-style` are skipped by default and take part in the cascade with GMARK_CSS_Rules_Collect_Options::starting_style.
 *
 * A @ref GMARK_CSS_Rule_Index holds the sheets of a document, flattened: gmark_css_rule_index_add_sheet() merges a sheet's layers into the layer registry of its context, in the
 * order the sheets are added (an imported sheet goes in before the sheet that imports it, at the place of the import), and gives every sheet and rule one order of appearance.
 * The records are in buckets by the id, a class or the local name of the subject (the first of the three that the subject compound has; the rest are in one list), so an
 * element tests the records of the keys it has and the rules with no key. The keys are compared as the match context compares them: `GMARK_CSS_Rule_Index_Options::html_document` and
 * `::quirks` must be what the match context's options are. gmark_css_rules_collect() adds to a candidate set (css_cascade.h) one entry for each matching
 * declaration with every key the cascade defines.
 *
 * **The context number (an open item of the cascade, decided).** An entry's `context` is the number of the tree scope of the sheet that owns the rule, whatever element matched.
 * The caller registers a sheet with its scope handle and its context number, assigned in shadow-including tree order (the document is 0; a shadow root's number is greater than its
 * host's scope's). So the `:host` rules and the `::slotted()` rules of a shadow tree's sheet carry that tree's number and lose, for normal declarations, to rules of the outer tree on
 * the same host, and win for `!important` ones; a `::part()` rule of an outer sheet carries the outer number. The index checks the registrations.
 *
 * **`@scope` proximity (an open item, decided).** A rule in `@scope (start) to (end)` matches an element E when some scoping root R (an element matching `start`, with `:scope`
 * what the enclosing scope's root is) is an inclusive ancestor of E, no element from E up to but excluding R matches `end` (read as the rules inside are, relative to R), and the
 * selector, with the implied `& ` (which is `:where(:scope)` there) in front of it unless it contains `&` or `:scope`, matches with `:scope` = R. The entry is `scoped`, and `scope_distance` is the least number of generational hops from a root
 * that qualifies to E (the subject of a scoped rule is always an inclusive descendant of its root). A rule outside any `@scope` is not scoped. The innermost `@scope` counts.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_SHEET_H
#define GHOTI_IO_GMARK_CSS_CSS_SHEET_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_cascade.h>
#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_custom_function.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_layer.h>
#include <ghoti.io/markup/css/css_match.h>
#include <ghoti.io/markup/css/css_registry.h>
#include <ghoti.io/markup/css/css_selector.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_escape.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A compiled style sheet (the struct is private). Immutable, reference counted, shareable between threads. */
typedef struct GMARK_CSS_Sheet GMARK_CSS_Sheet;

/** @brief The rules of a document's sheets, flattened and indexed (the struct is private). Frozen before it is used; then read-only and shareable. */
typedef struct GMARK_CSS_Rule_Index GMARK_CSS_Rule_Index;

/** @brief What an `@import` asks of the caller. The strings and the parsed conditions are valid for the call. */
typedef struct {
  GMARK_CSS_String url;       ///< The URL as written (a `url()` token's value or a string).
  bool layered;               ///< The import has `layer` or `layer(name)`.
  bool layer_anonymous;       ///< `layer` with no name.
  GMARK_CSS_String layer;     ///< `layer(name)`: the name as CSS text (`a.b`).
  bool has_supports;          ///< The import has `supports(...)`.
  GMARK_CSS_String supports;  ///< Its argument as CSS text.
  bool has_media;             ///< The import has a media query list.
  GMARK_CSS_String media;     ///< It as CSS text.
  bool has_scope;             ///< The import has `scope` or `scope(...)`.
  GMARK_CSS_String scope;     ///< Its argument as CSS text (`(.card) to (.limit)`); empty for `scope` and `scope()`, the implicit scoping root.
  const GMARK_CSS_Media_List * media_list;       ///< The media query list, parsed (NULL if the import has none): evaluate it with gmark_css_conditions_matches_list() to decide whether to fetch.
  const GMARK_CSS_Supports_Condition * supports_condition; ///< The `supports()` condition, parsed (NULL if the import has none): gmark_css_conditions_evaluate_supports().
  const GMARK_CSS_Rule * rule; ///< The `@import` rule (its span, for a diagnostic).
} GMARK_CSS_Import_Request;

/**
 * @brief Give the compiled sheet for an `@import`, or NULL (a failed or refused fetch: it contributes nothing).
 *
 * The library never fetches. The sheet returned is **one owner given to the importing sheet** (return gmark_css_sheet_retain() of a cached one), and it must have been compiled with
 * the same registry. The call is made while the importing sheet is compiled, in the order of the imports.
 */
typedef GMARK_CSS_Sheet * (*GMARK_CSS_Import_Fn)(void * user, const GMARK_CSS_Import_Request * request);

/**
 * @brief Give the set that holds the `@mixin` rules `@apply` may name (a GMARK_CSS_Function_Set made with GMARK_CSS_Function_Options::mixins), or NULL for none. Called at most once in a
 *   compile, the first time it meets an `@apply`; the set must live until the compile returns. A failure is `*status`, and is the compile's.
 */
typedef const GMARK_CSS_Function_Set * (*GMARK_CSS_Mixin_Source_Fn)(void * user, GMARK_CSS_Status * status);

/** @brief What compiling a sheet may be told. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator;  ///< NULL for the registry's.
  bool quirks;                        ///< The sheet is read in quirks mode (a unitless length in a declaration, css_property.h).
  GMARK_CSS_Import_Fn import;         ///< The source of imported sheets; NULL: an import contributes nothing.
  void * import_user;                 ///< Passed to `import`.
  GMARK_CSS_Selector_Options selector; ///< The limits of reading a selector (`mode` and `namespaces` are the sheet's own); NULL fields are the defaults.
  size_t max_rule_depth;              ///< Deepest nesting of rules. Default 64; at most 4,096. One more is GMARK_CSS_E_LIMIT_RULE_NESTING.
  size_t max_compiled_bytes;          ///< Most memory of the compiled form. Default 256 MiB. One more is GMARK_CSS_E_LIMIT_SHEET_SIZE.
  size_t max_diagnostics;             ///< Most diagnostics kept (the rest are counted). Default 1,024.
  size_t max_import_depth;            ///< Deepest chain of imports (an imported sheet's own imports); default 16.
  size_t max_conditions;              ///< Most condition nodes in a sheet. Default 1,048,576. One more is GMARK_CSS_E_LIMIT_CONDITIONS.
  GMARK_CSS_Media_Options condition;  ///< The limits of reading a condition (css_media.h): queries, nodes, depth, diagnostics. Zeroed fields are the defaults.
  GMARK_CSS_Mixin_Source_Fn mixins;   ///< Where `@apply` finds the mixins: asked once, the first time the compile meets an `@apply`. NULL: the `@mixin` rules among the sheet's own rules (top level, and in `@layer`, `@container`, `@scope` and `@starting-style` blocks; the compile evaluates no condition). A sheet compiled with NULL that has an `@apply`, and is registered with a CSSOM document, is compiled again there with the document's mixins.
  void * mixins_user;                 ///< Passed to `mixins`.
  size_t max_mixin_depth;             ///< Deepest chain of mixins applied inside one another. Default 16; at most 256. One more is GMARK_CSS_E_LIMIT_RULE_NESTING.
  size_t max_mixin_expansions;        ///< Most `@apply` rules expanded in a sheet (each application of a mixin, those inside a mixin's body included). Default 65,536. One more is GMARK_CSS_E_LIMIT_WORK.
  const char * base_url;              ///< The sheet's base URL, which a relative `url()` in a declaration of its style rules is resolved against when a value is computed
                                      ///  ("the base URL ... is the URL of the style sheet"). NUL-terminated and copied; NULL: the environment's (GMARK_CSS_Environment::base_url).
} GMARK_CSS_Sheet_Options;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSS_Sheet_Options gmark_css_sheet_options_default(void);

/** @brief What was dropped, and why. */
typedef enum {
  GMARK_CSS_SHEET_DIAG_INVALID_SELECTOR = 0, ///< A style rule's selector is not valid: the rule is dropped.
  GMARK_CSS_SHEET_DIAG_UNKNOWN_PROPERTY,     ///< A declaration's property is not in the registry.
  GMARK_CSS_SHEET_DIAG_INVALID_VALUE,        ///< A declaration's value is not one of the property.
  GMARK_CSS_SHEET_DIAG_UNJUDGEABLE,          ///< The library cannot judge the property (GMARK_CSS_E_UNSUPPORTED): the declaration is dropped.
  GMARK_CSS_SHEET_DIAG_INVALID_RULE,         ///< An at-rule that is not valid where it is (a late `@import`, a bad `@layer` name, a bad `@scope` prelude, ...).
  GMARK_CSS_SHEET_DIAG_IMPORT_FAILED         ///< The import callback gave no sheet.
} GMARK_CSS_Sheet_Diag_Kind;

/** @brief A rule or declaration the sheet dropped. */
typedef struct {
  GMARK_CSS_Sheet_Diag_Kind kind; ///< Why.
  GMARK_CSS_Span span;            ///< Where, in the bytes of the style sheet.
  GMARK_CSS_Id id;                ///< The id of the rule or declaration in the syntax tree.
  const char * reference;         ///< A static reference to the sentence of the draft that decides it, never NULL.
  size_t source_index;            ///< Which top-level rule of the tree or of the array of sources it was in: with the source's `id`, what an id of a syntax tree needs to be told apart from the same number in another tree.
  uint64_t source_id;             ///< The `source_id` of that source (gmark_css_sheet_compile_rules()); 0 for a sheet compiled from one tree.
} GMARK_CSS_Sheet_Diagnostic;

/** @brief What compiling reports. Plain data; filled whatever happens. */
typedef struct {
  GMARK_CSS_Status status;   ///< What the call returned.
  const char * message;      ///< A static description; never NULL after a call.
  GMARK_CSS_Span span;       ///< A limit, or the rule that made the call unsupported: where.
  char name[96];             ///< What is concerned (`conditions`, a property), cut to fit.
  const char * detail;       ///< A static sentence saying which rule was broken, or NULL.
} GMARK_CSS_Sheet_Result;

/**
 * @brief Compile a parsed style sheet.
 *
 * @param tree A tree of a style sheet (GMARK_CSS_TREE_STYLESHEET or _STYLESHEET_CONTENTS). Not NULL. The caller need not keep it: what the sheet needs it copies, except that a sheet with
 *   rules that define a name (`@keyframes`, `@property`, `@function`, `@mixin`, `@counter-style`, `@font-face`, `@font-feature-values`, `@font-palette-values`,
 *   `@color-profile`, `@page`, `@position-try`, `@view-transition`) or order layers, a conditional rule chain with an `@else`, or (compiled with no `mixins` source) an `@apply` here or in
 *   a sheet it imports, keeps an owner of the tree (gmark_css_tree_retain()), so the tree's allocator must outlive the sheet; the bytes of a tree kept count against `max_compiled_bytes`.
 * @param registry The property registry the declarations are resolved through. Not NULL; it must outlive the sheet.
 * @param options NULL for the defaults.
 * @param out Receives the sheet (one owner). Not NULL; written only on success.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_LIMIT_RULE_NESTING, _LIMIT_SHEET_SIZE, _LIMIT_CONDITIONS (`max_conditions`), and the limits of selectors,
 *   layers and conditions; GMARK_CSS_E_LIMIT_WORK and GMARK_CSS_E_LIMIT_RULE_NESTING for the expansion of mixins (`max_mixin_expansions`, `max_mixin_depth`); GMARK_CSS_E_LIMIT_REGISTRY for a
 *   `@property` rule inside an `@private` rule whose name is longer than the registry's limit.
 */
GMARK_API GMARK_CSS_Status gmark_css_sheet_compile(const GMARK_CSS_Tree * tree, const GMARK_CSS_Registry * registry, const GMARK_CSS_Sheet_Options * options,
    GMARK_CSS_Sheet ** out, GMARK_CSS_Sheet_Result * result);

/**
 * @brief One top-level rule of a style sheet and the syntax tree it belongs to: the element of the array form of the compile.
 *
 * A sheet's rules need not come from one tree: a live sheet (css_cssom_sheet.h) holds rules read at different times, each from the tree of its own parse. The tree owns the nodes
 * the ids index, and ids are numbered from 1 **in each tree**, so two rules of different trees may have the same id; nothing is renumbered: a diagnostic and a record say which
 * source they belong to (`source_index`, `source_id`), and a span is a position in the bytes of that source.
 */
typedef struct {
  const GMARK_CSS_Tree * tree;   ///< The tree that holds `rule` (not NULL). It must outlive the call; the sheet takes its own owner where it keeps the tree (gmark_css_sheet_compile()).
  const GMARK_CSS_Rule * rule;   ///< A top-level rule of `tree` (not NULL): a node of `tree->rules`.
  uint64_t source_id;            ///< The caller's number for the bytes this tree's spans index; passed through to the records and diagnostics, never read.
} GMARK_CSS_Rule_Source;

/**
 * @brief Compile the top-level rules of a style sheet given as an array of sources.
 *
 * The same compile as gmark_css_sheet_compile(), which calls it: `sources[i]` is the `i`th top-level rule of the sheet, and the order of appearance, the layers, the
 * namespaces and the imports are those of the array. Compiling the rules of one tree through this function and through gmark_css_sheet_compile() gives sheets with equal dumps.
 *
 * @param sources The rules, in order. NULL with a `count` of 0 is an empty sheet.
 * @param count How many.
 * @param registry The property registry. Not NULL; it must outlive the sheet.
 * @param options NULL for the defaults.
 * @param out Receives the sheet (one owner). Not NULL; written only on success.
 * @param result NULL, or filled.
 * @return As gmark_css_sheet_compile(); GMARK_CSS_E_INVALID for a NULL `sources` with a `count`, a source with no tree or no rule.
 */
GMARK_API GMARK_CSS_Status gmark_css_sheet_compile_rules(const GMARK_CSS_Rule_Source * sources, size_t count, const GMARK_CSS_Registry * registry,
    const GMARK_CSS_Sheet_Options * options, GMARK_CSS_Sheet ** out, GMARK_CSS_Sheet_Result * result);

/** @brief Another owner of the sheet (it is freed when the last lets go). Returns `sheet`; NULL is ignored. */
GMARK_API GMARK_CSS_Sheet * gmark_css_sheet_retain(GMARK_CSS_Sheet * sheet);

/** @brief One owner fewer; the last frees the sheet. NULL is ignored. */
GMARK_API void gmark_css_sheet_free(GMARK_CSS_Sheet * sheet);

/** @brief One record of a sheet: a complex selector of a style rule (or of a nested declarations rule) with what it carries. */
typedef struct {
  const GMARK_CSS_Selector_List * selector; ///< The selector list the record belongs to (shared by the records of its complex selectors; owned by the sheet).
  size_t complex_index;                     ///< Which complex selector of the list.
  GMARK_CSS_Specificity specificity;        ///< With `&` resolved against the parent rule (`&` is zero directly in `@scope`, and (0,1,0) as `:scope` at the top level).
  uint32_t rule;                            ///< The order of appearance of the rule (its run of declarations), from 0 in the sheet.
  size_t declaration_count;                 ///< Declarations of the rule that are valid.
  uint32_t layer;                           ///< The sheet's own layer node (0: unlayered); gmark_css_sheet_layer_path() writes its name.
  bool nested;                              ///< The rule is nested in a style rule (or is its nested declarations).
  size_t scope_depth;                       ///< How many `@scope` rules enclose it.
  uint32_t dependencies;                    ///< GMARK_CSS_DEP_* of the selector.
  uint32_t condition;                       ///< The innermost condition node the rule is under (0: none); gmark_css_sheet_condition() reads it.
  GMARK_CSS_Span span;                      ///< The rule.
  uint64_t source_id;                       ///< The `source_id` of the source the span indexes (gmark_css_sheet_compile_rules()); 0 for a sheet compiled from one tree.
  size_t source_index;                      ///< Which top-level rule of the tree or of the array of sources the record is in.
} GMARK_CSS_Sheet_Record;

/** @brief How many records the sheet has (not those of the sheets it imports). */
GMARK_API size_t gmark_css_sheet_record_count(const GMARK_CSS_Sheet * sheet);

/** @brief The `index`th record, in order of appearance; false past the end. */
GMARK_API bool gmark_css_sheet_record(const GMARK_CSS_Sheet * sheet, size_t index, GMARK_CSS_Sheet_Record * out);

/** @brief The declarations of a record's rule as (property id, important) pairs, in order; returns how many (all of them, however many fit). A custom property has id 0. */
GMARK_API size_t gmark_css_sheet_record_declarations(const GMARK_CSS_Sheet * sheet, size_t index, GMARK_CSS_Property_Id * properties, bool * important,
    size_t capacity);

/** @brief How many layers the sheet's own tree has. */
GMARK_API size_t gmark_css_sheet_layer_count(const GMARK_CSS_Sheet * sheet);

/** @brief The dotted path of a layer of the sheet's tree (as gmark_css_layer_path()); the length of the whole path, as snprintf. */
GMARK_API size_t gmark_css_sheet_layer_path(const GMARK_CSS_Sheet * sheet, uint32_t layer, char * buffer, size_t capacity);

/** @brief How many sheets the sheet imports (the ones that were found, in order). */
GMARK_API size_t gmark_css_sheet_import_count(const GMARK_CSS_Sheet * sheet);

/** @brief The `index`th imported sheet (not retained for you), or NULL. */
GMARK_API const GMARK_CSS_Sheet * gmark_css_sheet_import(const GMARK_CSS_Sheet * sheet, size_t index);

/** @brief How many diagnostics were raised, and the `index`th kept one (the first 1,024). */
GMARK_API size_t gmark_css_sheet_diagnostic_total(const GMARK_CSS_Sheet * sheet);
GMARK_API bool gmark_css_sheet_diagnostic(const GMARK_CSS_Sheet * sheet, size_t index, GMARK_CSS_Sheet_Diagnostic * out);

/** @brief What a condition node is. */
typedef enum {
  GMARK_CSS_SHEET_COND_MEDIA = 1,    ///< `@media`.
  GMARK_CSS_SHEET_COND_SUPPORTS,     ///< `@supports`.
  GMARK_CSS_SHEET_COND_CONTAINER,    ///< `@container`: element-dependent.
  GMARK_CSS_SHEET_COND_STARTING_STYLE, ///< `@starting-style`.
  GMARK_CSS_SHEET_COND_WHEN,         ///< `@when`, `@else` (`else_rule`).
  GMARK_CSS_SHEET_COND_NEVER,        ///< A rule whose condition is not valid (the diagnostic says so), or `@document`: it never applies.
  GMARK_CSS_SHEET_COND_IMPORT        ///< The conditions of an `@import`.
} GMARK_CSS_Sheet_Condition_Kind;

/** @brief A condition node of a sheet. The lists are owned by the sheet and valid for its life. */
typedef struct {
  GMARK_CSS_Sheet_Condition_Kind kind;
  uint32_t parent;                   ///< The enclosing node (0: none).
  uint32_t previous;                 ///< `@else`: the node of the previous rule of the chain, of any conditional kind (0 for every other rule).
  bool else_rule;                    ///< `@else`.
  bool always;                       ///< A bare `@else`: no condition, true unless an earlier rule of the chain applies.
  bool element_dependent;            ///< The node or one it is inside is a container query.
  bool starting_style;               ///< The node or one it is inside is `@starting-style`.
  const GMARK_CSS_Media_List * list; ///< `@media`, `@when`, `@else`, `@container`: the parsed condition; `@supports`: the condition; an `@import`: its media query list. NULL where there is none.
  const GMARK_CSS_Supports_Condition * supports; ///< An `@import`: its `supports()` condition (NULL: none).
  GMARK_CSS_Span span;               ///< The rule.
} GMARK_CSS_Sheet_Condition;

/** @brief How many condition nodes the sheet has (their ids are 1 to this number). */
GMARK_API size_t gmark_css_sheet_condition_count(const GMARK_CSS_Sheet * sheet);

/** @brief The node `id` (from 1); false for an id that is not one. */
GMARK_API bool gmark_css_sheet_condition(const GMARK_CSS_Sheet * sheet, uint32_t id, GMARK_CSS_Sheet_Condition * out);

/** @brief The condition node of import `index` (0: none, the import is unconditional). */
GMARK_API uint32_t gmark_css_sheet_import_condition(const GMARK_CSS_Sheet * sheet, size_t index);

/** @brief The sheet in a canonical, versioned text (`sheet 1`, then its layers, namespaces, imports and records), the same on every platform. */
GMARK_API GMARK_CSS_Status gmark_css_sheet_dump(const GMARK_CSS_Sheet * sheet, const GMARK_Tree_Sink * sink);

/* ---- the index ------------------------------------------------------------------------------------------ */

/** @brief What the index may be told. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator;  ///< NULL for the registry's.
  bool html_document;                 ///< The keys of the buckets for type selectors are lower case (an HTML document): as the match context's option.
  bool quirks;                        ///< The keys of the id and class buckets are lower case: as the match context's option.
  size_t max_records;                 ///< Most records in all. Default 16,777,216.
  const GMARK_CSS_Conditions * conditions; ///< The evaluator the index is built for (retained): required when a sheet holds a condition node, else GMARK_CSS_E_UNSUPPORTED naming `conditions`.
} GMARK_CSS_Rule_Index_Options;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSS_Rule_Index_Options gmark_css_rule_index_options_default(void);

/** @brief What a sheet is registered with. */
typedef struct {
  GMARK_CSS_Origin origin;                 ///< The user-agent, user or author origin (not the animation or transition origins).
  uint32_t context;                        ///< The number of the tree scope the sheet belongs to (see the file's description): the document is 0.
  const void * tree_scope;                 ///< The scope handle (the interface's `tree_scope`) of the tree the sheet is for; NULL: the document.
  bool shadow;                             ///< The scope is a shadow tree.
  const void * parent_scope;               ///< A shadow tree: the scope that holds its host (NULL: the document).
  GMARK_CSS_Element_Handle implicit_root;  ///< The root of an `@scope` with no prelude: the parent of the `<style>` element's owner. NULL: none.
  GMARK_CSS_Layer_Registry * layers;       ///< The layer registry of the context, shared by its sheets and not frozen; NULL: the index makes one for the context.
} GMARK_CSS_Sheet_Registration;

/** @brief What the index calls report. */
typedef struct {
  GMARK_CSS_Status status;   ///< What the call returned.
  const char * message;      ///< A static description; never NULL after a call.
  char name[96];             ///< What is concerned (`context order`, a callback), cut to fit.
  const char * detail;       ///< A static sentence saying which rule was broken, or NULL.
  size_t work;               ///< Units of work done (rules tested, buckets read).
} GMARK_CSS_Rule_Index_Result;

/**
 * @brief Make an empty index.
 *
 * @param registry The property registry. Not NULL; it must outlive the index.
 * @param options NULL for the defaults.
 * @param out Receives it. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_rule_index_new(const GMARK_CSS_Registry * registry, const GMARK_CSS_Rule_Index_Options * options, GMARK_CSS_Rule_Index ** out);

/**
 * @brief One owner more of the index (the count is atomic). Returns `index`; NULL is ignored.
 *
 * A frozen index is read-only and may be read by any number of threads, and a thread that reads one while another builds the next keeps it alive by holding an owner: the
 * writer that replaces an index lets go of its own, and the index is freed when the last reader does. An index that is not frozen has the one owner that made it.
 */
GMARK_API GMARK_CSS_Rule_Index * gmark_css_rule_index_retain(GMARK_CSS_Rule_Index * index);

/** @brief One owner fewer; the last frees the index and releases the sheets it retains. NULL is ignored. (The release of gmark_css_rule_index_new() and of gmark_css_rule_index_retain().) */
GMARK_API void gmark_css_rule_index_free(GMARK_CSS_Rule_Index * index);

/**
 * @brief Add a sheet (and the sheets it imports, before it, in place).
 *
 * Merges the sheet's layers into the layer registry of its context, in order. The sheets of one scope have one context; a registration that contradicts an earlier one is
 * GMARK_CSS_E_INVALID.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a frozen index, an origin without layers, a scope with two contexts); the limits of layers; GMARK_CSS_E_LIMIT_SHEET_SIZE (too many records); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_rule_index_add_sheet(GMARK_CSS_Rule_Index * index, GMARK_CSS_Sheet * sheet, const GMARK_CSS_Sheet_Registration * registration,
    GMARK_CSS_Rule_Index_Result * result);

/**
 * @brief Freeze the layer registries and build the buckets. After it nothing is added and the index may be read by any number of threads.
 *
 * Checks the registrations: a shadow tree's context is greater than the context of the scope that holds its host, else GMARK_CSS_E_INVALID with `name` `context order`.
 */
GMARK_API GMARK_CSS_Status gmark_css_rule_index_freeze(GMARK_CSS_Rule_Index * index, GMARK_CSS_Rule_Index_Result * result);

/* ---- which elements an edit restyles ------------------------------------------------------------------------- */

/** @brief What one edit did (gmark_css_rule_index_restyles()). */
typedef enum {
  GMARK_CSS_EDIT_ATTRIBUTE = 0, ///< An attribute of `element` was set, changed or removed.
  GMARK_CSS_EDIT_CHILDREN,      ///< Children of `element` were put in or taken out at one place. A move is two edits.
  GMARK_CSS_EDIT_TEXT,          ///< The text of a text node whose parent is `element` changed.
  GMARK_CSS_EDIT_STATE,         ///< The dynamic state of `element` changed (GMARK_CSS_STATE_* bits).
  GMARK_CSS_EDIT_SHEETS         ///< Style sheets, the environment the index's conditions were evaluated in, or anything else: every element.
} GMARK_CSS_Edit_Kind;

/**
 * @brief One edit, described against the tree **as it is now**.
 *
 * The states that HTML's attributes decide (`:link`, `:checked`, `:disabled`, `:read-write`, `:placeholder-shown`, `:open` and the like) are followed from the attribute and
 * child edits. A state the caller decides by itself (hover, focus, target, validity it computes from somewhere else) is told with a ::GMARK_CSS_EDIT_STATE for each element
 * whose state changed.
 */
typedef struct {
  GMARK_CSS_Edit_Kind kind;            ///< Which.
  GMARK_CSS_Element_Handle element;    ///< The element (CHILDREN: the parent; TEXT: the text's parent). NULL: the answer is every element.
  GMARK_CSS_String name;               ///< ATTRIBUTE: the local name. `data` NULL: the answer is every element.
  GMARK_CSS_String old_value;          ///< ATTRIBUTE: the value before; `data` NULL if the element had none. Read for `class` and `id` only.
  GMARK_CSS_Element_Handle previous;   ///< CHILDREN: the element child just before the place that changed; NULL: it is at the start.
  GMARK_CSS_Element_Handle next;       ///< CHILDREN: the element child just after it; NULL: at the end. The elements between the two are the ones put in.
  uint64_t state;                      ///< STATE: the bits that changed; 0: a custom state (`:state()`).
} GMARK_CSS_Edit;

/**
 * @brief Tell, from the selectors, which elements one edit restyles.
 *
 * Every element whose computed style differs from before the edit is given to `report`, or lies below one that is (in the element tree). More may be given; none is left
 * out. Elements put in are given (or lie below one that is). For several edits, ask once for each, all against the tree as it is after the last. The answer is from the
 * selectors, `attr()` and the sibling functions of the index's sheets and from what HTML's attributes do: what a box's size decides (container queries, position options),
 * animations and transitions are not edits and are not answered.
 *
 * @param index A frozen index. Not NULL.
 * @param iface The element interface, which answers for the tree as it is now: `parent`, `previous_sibling`, `next_sibling`, `first_child`, `local_name`,
 *   `class_count`, `class_at`, `id` and `attribute`. Not NULL.
 * @param edit The edit. Not NULL.
 * @param report Called for each element to restyle, never for one below another it is called for. Not NULL.
 * @param user Passed to `report`.
 * @param all Set true when every element must be restyled (`report` is then not called). Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, an index that is not frozen); GMARK_CSS_E_UNSUPPORTED (a callback is absent); GMARK_CSS_E_OOM. On a
 *   failure `*all` is true.
 */
GMARK_API GMARK_CSS_Status gmark_css_rule_index_restyles(const GMARK_CSS_Rule_Index * index, const GMARK_CSS_Element_Interface * iface, const GMARK_CSS_Edit * edit,
    void (*report)(void * user, GMARK_CSS_Element_Handle element), void * user, bool * all);

/** @brief The layer registry of a context (frozen after gmark_css_rule_index_freeze()), or NULL for a context no sheet was added for. */
GMARK_API const GMARK_CSS_Layer_Registry * gmark_css_rule_index_layers(const GMARK_CSS_Rule_Index * index, uint32_t context);

/**
 * @brief The context the index gave the tree scope whose handle is `tree_scope` (GMARK_CSS_Sheet_Registration::tree_scope; NULL is the document, context 0).
 *
 * @return true and `*context`; false (and `*context` untouched) for a handle no sheet was registered for, or a NULL index or `context`.
 */
GMARK_API bool gmark_css_rule_index_tree_context(const GMARK_CSS_Rule_Index * index, const void * tree_scope, uint32_t * context);

/** @brief How many records the index holds, and how many sheets (imports included). */
GMARK_API size_t gmark_css_rule_index_record_count(const GMARK_CSS_Rule_Index * index);

/** @brief Whether any sheet of the index has an `@starting-style` rule (so that a consumer that needs the starting style of Transitions 2 can skip computing it when none does). NULL is false. */
GMARK_API bool gmark_css_rule_index_has_starting_style(const GMARK_CSS_Rule_Index * index);

/** @brief Whether any rule of the index has a pseudo-element in its subject (`::before`, `::marker`, `::part()` and the rest, a nested `&::after` too). With none, no element has a
 * pseudo-element that a style sets anything on, so a consumer that visits pseudo-elements (the transition tracker: a pseudo-element can only transition or animate when a rule gives it
 * `transition-*` or `animation-*`) can skip them. Valid once the index is frozen. NULL is false. */
GMARK_API bool gmark_css_rule_index_has_pseudo_element_rules(const GMARK_CSS_Rule_Index * index);

/** @brief Whether the rules with `::nth-fragment()` before their subject (`.a::nth-fragment(1) b`; Overflow 5, "Styling inside fragments") are the same ones for what is in fragment box number `one`
 * of an element as for what is in number `other` of it, whatever the element: true where every such rule names both or neither. 0 is no box at all, which none of them names. So a layout makes the styles
 * of the contents once for all boxes that are alike, where the boxes' own styles give them the same to inherit, and with `other` 0 it is told that the contents have the styles they have without the box.
 * A rule with a pseudo-class after the pseudo-element (`::nth-fragment(n):hover b`) that names both makes them unlike, since their states may differ. A rule counts whether or not its
 * container conditions hold. The cost is that of a test for each such rule. Valid once the index is frozen. NULL has no rules. */
GMARK_API bool gmark_css_rule_index_fragments_alike(const GMARK_CSS_Rule_Index * index, uint64_t one, uint64_t other);

/** @brief The font metrics that the media conditions of the index's sheets (`@media`, the media of `@import`, `media()` of `@when`) were answered from without the media environment's
 * callbacks (GMARK_CSS_Assumed_Metric, css_computed.h; GMARK_CSS_Condition_Call::media_assumed of the call the index evaluates them with): which rules apply may rest on a guess when it is not 0.
 * The conditions are evaluated as the sheets are added, so this is complete once the index is frozen. NULL is 0. */
GMARK_API uint32_t gmark_css_rule_index_media_assumed(const GMARK_CSS_Rule_Index * index);
GMARK_API size_t gmark_css_rule_index_sheet_count(const GMARK_CSS_Rule_Index * index);

/** @brief What collecting may be told. A zeroed struct is the default. */
typedef struct {
  /** Records under `@starting-style`: false (the default) skips them; true lets them take part in the cascade as ordinary records, with their layer, specificity and order, which is
   *  how Transitions 2 defines the starting style. A consumer computes the style twice, once of each; interpolation is not here. */
  bool starting_style;
  /** The context of the container queries of this call: the memo that makes a walk over a tree linear (css_container.h). NULL: one private to the call. */
  GMARK_CSS_Condition_Call * call;
  /** The flow (`writing-mode`, `direction`, `text-orientation`) of the originating element of the pseudo-element asked for, which says which button `::scroll-button(up)` and
   *  `::scroll-button(block-start)` are (gmark_css_selector_match_in_flow()). NULL: the initial values, `horizontal-tb` and `ltr`. Not copied; it must outlive the call. */
  const GMARK_CSS_Flow * flow;
  /** With `::marker`: the originating element's `list-style-position` is `inside`. Of the properties that Lists 3 does not list, CSS Inline 3 makes `initial-letter`,
   *  `initial-letter-align` and `initial-letter-wrap` apply to "inside ::marker boxes" and to no other marker, so a declaration of them on the `::marker` of an element whose
   *  `list-style-position` is not `inside` is left out of the candidates. false (the default) is the initial value, `outside`. gmark_css_style_compute() sets it from the style of
   *  the originating element. */
  bool marker_inside;
  /** The fragment boxes the part the rules are collected for lives in (gmark_css_selector_match_set_fragments()): the match context has them for the call alone, and
   *  none after it. NULL with a count of 0 leaves the context as it is. Not copied. Appended after the fields above. */
  const GMARK_CSS_Fragment_Place * fragments;
  size_t fragment_count;
} GMARK_CSS_Rules_Collect_Options;

/**
 * @brief Add to a candidate set one entry for each declaration of each rule that matches the element (or the pseudo-element of it).
 *
 * Every entry has the keys the cascade defines: `origin`, `important` (the declaration's), `layer` (in the registry of the entry's context, which the call gives the set),
 * `context`, `scoped` and `scope_distance`, `specificity` (the highest of the complex selectors of the rule that match), `sheet` and `rule` (the order of appearance), and
 * `declaration`. A declaration of a fragment box (`pseudo` is `::nth-fragment()` with a number) has `fragment` too: its style is made from these rules and the element's together, so a caller
 * that makes it collects both into one set. A rule that reached the element only by a selector with `::nth-fragment()` before its subject gives the declarations of the properties that apply to
 * `::first-letter` and no others ("the only CSS properties applied by rules with such selectors are those that apply to the ::first-letter pseudo-element", Overflow 5). The result does not depend on the order the sheets were added in beyond the order of appearance they define.
 *
 * @param index A frozen index. Not NULL.
 * @param match The match context (css_match.h) of the element interface and the options (`html_document`, `quirks`, `visited`) the document is read with. Not NULL; the call sets and
 *   restores its `:scope`, `:host` and nesting state.
 * @param element The element. Not NULL.
 * @param pseudo NULL for the element, or the pseudo-element asked for (a list of one complex selector made only of pseudo-elements, as gmark_css_selector_match() takes).
 * @param set The candidate set. Not NULL, not sealed; made on the registry the index has. It is given the layer registry of every context the index has.
 * @param options NULL for the defaults.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (an index that is not frozen, a set that is sealed, a match context whose `html_document` or `quirks` is not the index's); GMARK_CSS_E_UNSUPPORTED (a callback is absent: `name` says which, `container.size` for a size query and a container interface without `content_box`);
 *   GMARK_CSS_E_LIMIT_CONTAINER, _LIMIT_WORK, GMARK_CSS_E_LIMIT_MATCH_WORK, _LIMIT_MATCH_MEMO, _LIMIT_CANDIDATES; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_rules_collect(const GMARK_CSS_Rule_Index * index, GMARK_CSS_Selector_Match_Context * match, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Candidates * set, const GMARK_CSS_Rules_Collect_Options * options, GMARK_CSS_Rule_Index_Result * result);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_SHEET_H
