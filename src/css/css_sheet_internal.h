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
 * What a compiled style sheet is made of, shared by the compiler (css_sheet.c) and the rule index (css_rule_index.c). Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_SHEET_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_SHEET_INTERNAL_H

#include <ghoti.io/cutil/atomic.h>
#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_sheet.h>
#include <ghoti.io/markup/macros.h>

#include "css_internal.h"
#include "css_match_internal.h"
#include "css_private_internal.h"
#include "css_selector_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/// Parse the prelude of a style rule as a selector list, as the compiler does (css_sheet.c; the CSSOM rule parse asks the same question). `relative`: a selector with a leading
/// combinator, or without `&`, gets `& ` in front of it (the rule is nested). A list that is not valid is OK with `*out` NULL; any other status is a resource failure.
GMARK_CSS_Status css_sheet_selector_prelude(const GMARK_Allocator * alloc, const GMARK_CSS_Selector_Options * options, const GMARK_CSS_Namespace_Map * namespaces,
    const GMARK_CSS_Component_Value * prelude, size_t count, bool relative, bool in_scope, GMARK_CSS_Selector_List ** out);

/// Read an `@namespace` rule's prelude: `[prefix] string-or-url()`. True when that is all it holds; `*prefix` is NULL for the default namespace, and both point into the rule.
/// `(<start>)? to (<end>)?`, the prelude of an `@scope`: the lists (NULL when not given or not valid) and whether the prelude is not valid. A resource failure is the status.
GMARK_CSS_Status css_sheet_scope_boundaries(const GMARK_Allocator * alloc, const GMARK_CSS_Selector_Options * options, const GMARK_CSS_Namespace_Map * map, const GMARK_CSS_Component_Value * p,
    size_t n, bool relative, bool in_scope, GMARK_CSS_Selector_List ** start_out, GMARK_CSS_Selector_List ** end_out, bool * bad_out);
bool css_sheet_namespace_prelude(const GMARK_CSS_Rule * rule, const GMARK_CSS_String ** prefix, const GMARK_CSS_String ** uri);

/// One valid declaration of a rule, parsed once.
typedef struct {
  GMARK_CSS_Property_Value pv; ///< The typed value (shared by every element the declaration applies to).
  const char * name;           ///< The name as written, NUL-terminated (arena).
  size_t name_len;
  GMARK_CSS_Id id;
  GMARK_CSS_Span span;
  bool important;
  bool custom;
  GCU_Atomic_Ptr longhands;    ///< Of a shorthand, its GMARK_CSS_Longhand_List, made when the first element takes it (css_candidates_add_cached()); NULL until then.
} sheet_decl;

/// The declarations of one rule, in a place among the rules: the order of appearance.
typedef struct {
  sheet_decl * decls;
  size_t ndecl;
  GMARK_CSS_Id rule_id;
  GMARK_CSS_Span span;
  uint64_t source_id;     ///< The `source_id` of the source (gmark_css_sheet_compile_rules()) of the top-level rule it is in; 0 for the tree form.
  size_t source_index;    ///< The index of that top-level rule in the tree or the array.
} sheet_run;

/// One `@scope` rule.
typedef struct sheet_scope {
  const GMARK_CSS_Selector_List * start; ///< NULL: the implicit scoping root of the registration.
  const GMARK_CSS_Selector_List * end;   ///< NULL: no scoping limit. Written with the implied `&` and a descendant combinator.
  const css_nest * outer_nest;           ///< What `&` stands for in `start`: the enclosing rule's selector.
  const struct sheet_scope * parent;     ///< The enclosing `@scope`, or NULL.
  size_t depth;                          ///< 1 for the outermost.
  uint32_t serial;                       ///< Tells the scopes of one sheet apart in a match memo.
} sheet_scope;

/// The kind of a condition node of a sheet.
typedef enum {
  SCK_MEDIA = 1,     ///< `@media`: `list` is the media query list.
  SCK_SUPPORTS,      ///< `@supports`: `list` is the condition.
  SCK_CONTAINER,     ///< `@container`: `list` is the container query list. Element-dependent.
  SCK_STARTING_STYLE, ///< `@starting-style`: always true; the records under it are the starting style's.
  SCK_WHEN,          ///< `@when` or `@else`: `list` is the boolean condition (none: a bare `@else`, always true), `prev` the rule before an `@else` in its chain, which may be an `@media`, `@supports` or `@container` node.
  SCK_NEVER,         ///< A rule whose condition is not valid, or `@document`: it never applies.
  SCK_IMPORT         ///< An `@import` with conditions: `list2` is its `supports()` condition, `list` its media query list (each may be NULL).
} sheet_cond_kind;

#define SCF_ELSE 0x1u      ///< `@else`: it applies only if no earlier rule of its chain does.
#define SCF_STARTING 0x2u  ///< The node is `@starting-style` or inside one.
#define SCF_ELEMENT 0x4u   ///< The node depends on the element: a container query, an `@else` after one, or inside either.

/// A condition node: immutable once the sheet is compiled, shared by every record under it. The ids are from 1, in the order the rules are met (a parent before its children).
typedef struct {
  uint8_t kind;
  uint8_t flags;
  uint32_t parent;                 ///< The enclosing node (0: none).
  uint32_t prev;                   ///< An `@else`: the node of the rule before it in its chain (0: not an `@else`).
  uint32_t unless;                 ///< An `@else` of a chain an `@container` begins: that rule's node; the `@else` applies only to the elements its condition is not true for (0: none).
  GMARK_CSS_Media_List * list;
  GMARK_CSS_Media_List * list2;
  GMARK_CSS_Span span;
} sheet_cond;

/// Record flags.
enum {
  REC_NESTED = 1u,   ///< Nested in a style rule.
  REC_PSEUDO = 2u,   ///< The selector asks for a pseudo-element: it applies to that, and not to the element.
  REC_HOST = 4u,     ///< The subject compound has `:host`, `:host()` or `:host-context()`: it applies to the host of the shadow tree of the sheet.
  REC_SLOTTED = 8u,  ///< The selector begins its pseudo-element chain with `::slotted()`.
  REC_PART = 16u     ///< ... with `::part()`.
};

/// A complex selector of a rule.
typedef struct {
  const GMARK_CSS_Selector_List * list;
  uint32_t cx;
  GMARK_CSS_Specificity spec;
  uint32_t run;
  uint32_t layer;
  const css_nest * nest;
  const sheet_scope * scope;
  uint32_t flags;
  uint32_t cond;   ///< The innermost condition node the rule is under (0: none).
} sheet_record;

/// What the index does with a sheet, in order.
typedef struct {
  uint8_t kind;     ///< 0: declare a layer of the sheet's own tree; 1: place an imported sheet.
  uint32_t node;    ///< 0: the layer node to declare; 1: the layer the import is in (0: none).
  uint32_t import;  ///< 1: which import.
  uint32_t cond;    ///< The condition node the occurrence is under (0: none): the layer is declared, the sheet placed, only where its chain holds.
} sheet_event;

/// A top-level rule that a reader of name-defining at-rules is given (a document reads the ones of its user-agent and user sheets): a `@keyframes`, `@property`, `@function`, `@mixin` or
/// `@counter-style` rule, an `@layer` rule (its place orders the layers), or a group rule that holds one of those. The tree is retained.
typedef struct {
  GMARK_CSS_Tree * tree;
  const GMARK_CSS_Rule * rule;
} sheet_named_rule;

/// An `@import` rule of the sheet that is valid where it is, for the same readers: its layer is declared, and its sheet read, where its conditions hold.
typedef struct {
  uint32_t cond;           ///< Its condition node (0: none).
  uint32_t child;          ///< Which of `imports` it loaded; SHEET_NO_IMPORT when it loaded none.
  bool layered;            ///< It has `layer` or `layer()`.
  const char * layer;      ///< The name (in `arena`), empty for an anonymous layer.
  size_t layer_length;
} sheet_named_import;

#define SHEET_NO_IMPORT UINT32_MAX

struct GMARK_CSS_Sheet {
  GCU_Atomic_Int refs;
  GMARK_Allocator alloc;
  css_arena arena;
  const GMARK_CSS_Registry * registry;
  sheet_run * runs;
  size_t nruns, capruns;
  sheet_record * recs;
  size_t nrecs, caprecs;
  const GMARK_CSS_Selector_List ** lists; ///< Every list the records use (owned).
  size_t nlists, caplists;
  GMARK_CSS_Layer_Registry * layers; ///< The sheet's own layer tree (author origin).
  uint32_t first_id;                 ///< The registry's id of its first layer: the sheet's layer numbers are dense from 1, `id - first_id + 1`.
  sheet_event * events;
  size_t nevents, capevents;
  GMARK_CSS_Sheet ** imports;
  size_t nimports, capimports, capimport_aux;
  uint32_t * import_cond;               ///< By import: its `SCK_IMPORT` node (0: none).
  const sheet_scope ** import_scope;    ///< By import: the `@scope` its `scope()` wraps its records in (NULL: none).
  sheet_cond * conds;                   ///< The condition nodes, id - 1.
  size_t nconds, capconds;
  size_t import_depth;
  GMARK_CSS_Namespace * ns;
  size_t nns;
  const char * default_ns;
  const char * base_url;                ///< GMARK_CSS_Sheet_Options::base_url, in `arena`; NULL for none.
  css_priv_reg * pregs;                 ///< The registrations of the private properties of its style rules (the strings are in `arena`).
  size_t npregs;
  GMARK_CSS_Sheet_Diagnostic * diags;
  size_t ndiags, capdiags, diag_total;
  size_t bytes;
  bool quirks;
  uint8_t html_ua;                      ///< A sheet of the HTML Standard's Rendering section (gmark_css_html_ua_sheet_new()): its kind plus one; 0 for any other.
  sheet_named_rule * named;             ///< The rules above, in order.
  size_t nnamed, capnamed;
  size_t nnamed_head;                   ///< How many of them are before the first `@import`: what the imports come after.
  sheet_named_import * named_imports;
  size_t nnamed_imports, capnamed_imports;
  bool uses_mixins;                     ///< The sheet, or a sheet it imports, has an `@apply` that was expanded or looked for a mixin: what it compiled to depends on the `@mixin` rules it was given.
  /* What css_sheet_expand() compiles again: kept by a sheet that `uses_mixins` and was compiled with no source of mixins, NULL otherwise. */
  GMARK_CSS_Rule_Source * again;        ///< Its top-level rules, each with an owner of its tree.
  size_t nagain;
  GMARK_CSS_Sheet_Options * again_options; ///< The options of the compile, without what pointed at the caller's memory.
  bool again_imports;                   ///< The compile had a source of imported sheets.
  /* What the values of the sheet read that no selector says (css_restyle.c): the attributes of `attr()`, and `sibling-index()` / `sibling-count()`. */
  const char ** attr_names;             ///< In `arena`.
  size_t nattr_names, capattr_names;
  bool attr_any;                        ///< An `attr()` whose name is not written out.
  bool sibling_functions;
};

/// Note what a rule's values read (css_restyle.c). False: no memory.
bool css_restyle_scan_rule(struct GMARK_CSS_Sheet * sheet, const GMARK_CSS_Rule * rule);

/// Whether a sheet is one css_sheet_expand() compiles again.
bool css_sheet_expands(const GMARK_CSS_Sheet * sheet);

/// A sheet registered for the user-agent or user origin may apply the mixins of the document it is registered in, which its compile did not have. Compile it again, with the sheets it imported,
/// finding mixins in `mixins`. `*out` is an owner: of the sheet itself where there is nothing to compile again (css_sheet_expands()).
GMARK_CSS_Status css_sheet_expand(GMARK_CSS_Sheet * sheet, GMARK_CSS_Mixin_Source_Fn mixins, void * user, GMARK_CSS_Sheet ** out);

/// The layer registry's id of a layer number of the sheet (0 stays 0).
static inline uint32_t sheet_layer_id(const struct GMARK_CSS_Sheet * s, uint32_t n) {
  return n ? s->first_id + n - 1 : 0;
}

/// The number of the sheet's layer for a registry id.
static inline uint32_t sheet_layer_no(const struct GMARK_CSS_Sheet * s, uint32_t id) {
  return id ? id - s->first_id + 1 : 0;
}

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_SHEET_INTERNAL_H
