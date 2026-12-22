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
 * @file css_atrule.h
 * @brief The typed model of the at-rules that carry data: `@font-face`, `@font-feature-values`, `@font-palette-values`, `@color-profile`, `@counter-style`, `@page` and its
 *   margin rules, `@keyframes`, `@view-transition`, `@position-try`, `@namespace`, `@import`, `@charset`, and the ones that are recognized and inactive.
 *
 * Normative text: CSS Fonts 4 and 5, CSS Color 5, CSS Counter Styles 3, CSS Paged Media 3, CSS Animations 1 and 2, CSS View Transitions 1 and 2, CSS Anchor Positioning 1 and 2,
 * CSS Namespaces 3, CSSOM (serialize a CSS rule), as served 2026-10-29.
 *
 * ## The model
 *
 * gmark_css_atrule_parse() turns one parsed at-rule (css_core.h) into an immutable, atomically reference counted @ref GMARK_CSS_Atrule of a @ref GMARK_CSS_Atrule_Kind, which keeps
 * the prelude **typed** (the names, the page selectors, the keyframe offsets) and the **descriptors typed** (each is validated by the grammar of the registry, which already holds
 * the pin's descriptors, through the matcher and the value builder the properties use), and gmark_css_atrule_serialize() writes it as CSSOM's "serialize a CSS rule" does. The
 * typed structs of css_font_rules.h, css_counter_style.h, css_page.h and css_keyframes.h are read from it.
 *
 * ## Error handling
 *
 * **An invalid descriptor is dropped with a diagnostic and the rule stands** (Fonts 4: an invalid descriptor is ignored), an unknown descriptor likewise. A rule is **ignored as a
 * whole** only where the served text says so (`@font-face` without `font-family` or `src`; `@font-palette-values` without `font-family`; an invalid prelude; an `@namespace` after a
 * style rule): gmark_css_atrule_parse() then returns OK with no rule and `result->valid` false, and the diagnostics say why. A rule that is valid and defines nothing (a
 * `@counter-style` whose `symbols` are too few for its system) is kept, flagged. The tables are data: tools/css/atrule_required.tsv (the required descriptors) and
 * the `parents` column of tools/css/atrule_kinds.tsv (where each at-rule may be), read by tools/css/gen-atrule-tables.py.
 *
 * ## Limits
 *
 * `max_descriptors` of a rule, `max_children` (keyframe blocks, margin rules, nested at-rules); one more is GMARK_CSS_E_LIMIT_DESCRIPTORS. Nothing recurses.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_ATRULE_H
#define GHOTI_IO_GMARK_CSS_CSS_ATRULE_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_property.h>
#include <ghoti.io/markup/css/css_registry.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_escape.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief What an at-rule is, for the model. */
typedef enum {
  GMARK_CSS_ATRULE_UNKNOWN = 0,   ///< Not an at-rule of the pin: its contents never apply.
  GMARK_CSS_ATRULE_CHARSET,       ///< `@charset` (the decoder has read the bytes by it).
  GMARK_CSS_ATRULE_IMPORT,        ///< `@import`: the typed request.
  GMARK_CSS_ATRULE_NAMESPACE,     ///< `@namespace`.
  GMARK_CSS_ATRULE_LAYER,         ///< `@layer` (names or a block): the model keeps the prelude.
  GMARK_CSS_ATRULE_SCOPE,         ///< `@scope`.
  GMARK_CSS_ATRULE_PROPERTY,      ///< `@property`, a rule or the statement form: the names of its prelude and the descriptors in effect (`syntax` and `inherits` always, with `*` and `true` for what the rule omits; `initial-value` when it has one); css_at_property.h applies it.
  GMARK_CSS_ATRULE_MEDIA,         ///< `@media`.
  GMARK_CSS_ATRULE_SUPPORTS,      ///< `@supports`.
  GMARK_CSS_ATRULE_CONTAINER,     ///< `@container`.
  GMARK_CSS_ATRULE_STARTING_STYLE, ///< `@starting-style`.
  GMARK_CSS_ATRULE_WHEN,          ///< `@when`.
  GMARK_CSS_ATRULE_ELSE,          ///< `@else`.
  GMARK_CSS_ATRULE_CUSTOM_MEDIA,  ///< `@custom-media`.
  GMARK_CSS_ATRULE_FONT_FACE,     ///< `@font-face`.
  GMARK_CSS_ATRULE_FONT_FEATURE_VALUES, ///< `@font-feature-values`: family names, and nested feature blocks.
  GMARK_CSS_ATRULE_FEATURE_BLOCK, ///< `@stylistic`, `@historical-forms`, `@styleset`, `@character-variant`, `@swash`, `@ornaments`, `@annotation`: name to integers.
  GMARK_CSS_ATRULE_FONT_PALETTE_VALUES, ///< `@font-palette-values`.
  GMARK_CSS_ATRULE_COLOR_PROFILE, ///< `@color-profile`.
  GMARK_CSS_ATRULE_COUNTER_STYLE, ///< `@counter-style`.
  GMARK_CSS_ATRULE_PAGE,          ///< `@page`: selectors, descriptors, page properties, margin rules.
  GMARK_CSS_ATRULE_PAGE_MARGIN,   ///< `@top-left` ... `@right-bottom`: a margin rule of a page (its name is the box).
  GMARK_CSS_ATRULE_KEYFRAMES,     ///< `@keyframes` (and `@-webkit-keyframes`).
  GMARK_CSS_ATRULE_KEYFRAME,      ///< One block of `@keyframes`: its offsets and its declarations.
  GMARK_CSS_ATRULE_VIEW_TRANSITION, ///< `@view-transition`.
  GMARK_CSS_ATRULE_POSITION_TRY,  ///< `@position-try`.
  GMARK_CSS_ATRULE_MIXIN,         ///< `@mixin`: a name, parameters and a body that is read as a style rule's is. Applied by `@apply` when a sheet is compiled (css_sheet.h).
  GMARK_CSS_ATRULE_APPLY,         ///< `@apply`: a mixin's name, its arguments, and a block of contents when it has one. Expanded when a sheet is compiled (css_sheet.h).
  GMARK_CSS_ATRULE_CONTENTS,      ///< `@contents`: where a mixin takes the block an `@apply` passes, with a fallback block when it has one. Substituted when a sheet is compiled (css_sheet.h).
  GMARK_CSS_ATRULE_PRESERVED,     ///< Recognized and inactive: `@function`, `@private`, `@custom-selector`, `@navigation`, `@location`, `@supports-condition`.
  GMARK_CSS_ATRULE_KIND_COUNT     ///< The number of kinds; not a kind.
} GMARK_CSS_Atrule_Kind;

/** @brief The name of a kind (`font-face`, `page-margin`, ...). Static. */
GMARK_API const char * gmark_css_atrule_kind_name(GMARK_CSS_Atrule_Kind kind);

/** @brief A parsed at-rule (the struct is private). Immutable, reference counted, shareable between threads. */
typedef struct GMARK_CSS_Atrule GMARK_CSS_Atrule;

/** @brief Where an at-rule is read: a rule may be only in some places (`@font-face` may not be inside a style rule). */
typedef enum {
  GMARK_CSS_ATRULE_PARENT_TOP = 0,        ///< The top level of a style sheet.
  GMARK_CSS_ATRULE_PARENT_GROUP,          ///< Inside a conditional group rule, `@layer` or `@scope`.
  GMARK_CSS_ATRULE_PARENT_STYLE,          ///< Inside a style rule.
  GMARK_CSS_ATRULE_PARENT_PAGE,           ///< Inside `@page` (the margin rules).
  GMARK_CSS_ATRULE_PARENT_FEATURE_VALUES, ///< Inside `@font-feature-values` (the feature blocks).
  GMARK_CSS_ATRULE_PARENT_MIXIN,          ///< Inside a mixin.
  GMARK_CSS_ATRULE_PARENT_PRIVATE         ///< Directly inside an `@private` rule (a `@property` rule there registers a private property).
} GMARK_CSS_Atrule_Parent;

/** @brief What parsing an at-rule may be told. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator;  ///< NULL for the registry's.
  bool quirks;                        ///< Declarations (keyframes, page, position-try) are read in quirks mode (css_property.h).
  size_t max_descriptors;             ///< Most descriptors and declarations of one rule. Default 4,096. One more is GMARK_CSS_E_LIMIT_DESCRIPTORS.
  size_t max_children;                ///< Most nested rules (keyframe blocks, margin rules, feature blocks) of one rule. Default 65,536. One more is GMARK_CSS_E_LIMIT_DESCRIPTORS.
  size_t max_diagnostics;             ///< Most diagnostics kept (the rest are counted). Default 1,024.
  size_t max_list;                    ///< Most entries of a list a rule's prelude or a descriptor holds that the model unfolds (`src` entries, keyframe selectors, unicode ranges, feature settings). Default 65,536.
  GMARK_CSS_Atrule_Parent parent;     ///< Where the rule is read (the default is the top level of a style sheet); a rule the place does not allow is invalid.
  const char * source;                ///< The text the spans of the rule's component values are byte offsets into, when the caller still has it (NULL for none). With it the queries of an `@media`, `@import` or `@container` prelude that keep their text as it was written (a `<general-enclosed>`: `( a )`) are available from gmark_css_atrule_prelude_read().
  size_t source_length;               ///< The length of `source`.
  bool in_mixin;                      ///< Some rule above this one, at any depth, is a `@mixin`: `@contents` is valid here, and `@layer` is not (CSS Functions and Mixins 1, "The Mixin Body").
} GMARK_CSS_Atrule_Options;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSS_Atrule_Options gmark_css_atrule_options_default(void);

/** @brief What was dropped, and why. */
typedef enum {
  GMARK_CSS_ATRULE_DIAG_UNKNOWN_DESCRIPTOR = 0, ///< A descriptor the at-rule does not have: dropped.
  GMARK_CSS_ATRULE_DIAG_INVALID_DESCRIPTOR,     ///< A descriptor whose value is not valid for it: dropped.
  GMARK_CSS_ATRULE_DIAG_UNKNOWN_PROPERTY,       ///< A declaration of a property the registry does not know (a keyframe, a page): dropped.
  GMARK_CSS_ATRULE_DIAG_INVALID_VALUE,          ///< A declaration whose value is not valid for its property: dropped.
  GMARK_CSS_ATRULE_DIAG_NOT_ALLOWED,            ///< A declaration the at-rule does not take (`color` in `@position-try`; `animation-name` in a keyframe): dropped.
  GMARK_CSS_ATRULE_DIAG_IMPORTANT_IGNORED,      ///< `!important` in a keyframe: the declaration is ignored (Animations 1).
  GMARK_CSS_ATRULE_DIAG_INVALID_RULE,           ///< The prelude or the place is not valid: the rule is ignored.
  GMARK_CSS_ATRULE_DIAG_MISSING_REQUIRED,       ///< A descriptor the rule requires is missing: the rule is ignored.
  GMARK_CSS_ATRULE_DIAG_NOT_DEFINED,            ///< Valid, and it defines nothing (a `@counter-style` with too few symbols, or an `extends` one with symbols of its own).
  GMARK_CSS_ATRULE_DIAG_NESTED_RULE             ///< A nested rule the at-rule does not take, or an invalid keyframe selector: dropped.
} GMARK_CSS_Atrule_Diag_Kind;

/** @brief A descriptor, declaration, nested rule or rule that was dropped. */
typedef struct {
  GMARK_CSS_Atrule_Diag_Kind kind;
  GMARK_CSS_Span span;
  const char * reference;  ///< The sentence of the draft that decides it (static, never NULL).
} GMARK_CSS_Atrule_Diagnostic;

/** @brief What parsing reports. Plain data; filled whatever happens. */
typedef struct {
  GMARK_CSS_Status status;  ///< What the call returned.
  const char * message;     ///< A static description; never NULL after a call.
  GMARK_CSS_Span span;      ///< A limit: where.
  char name[96];            ///< What is concerned, cut to fit.
  bool valid;               ///< The rule stands (a rule is returned). False: it is ignored as a whole; see the diagnostics of the call.
  size_t diagnostic_total;  ///< Every diagnostic raised, kept or not.
  size_t diagnostic_count;  ///< Those the call wrote into `diagnostics` (up to its capacity).
} GMARK_CSS_Atrule_Result;

/**
 * @brief Parse one at-rule of a tree (css_core.h) into the model.
 *
 * @param registry The registry (the descriptors and their grammars). Not NULL; it must outlive the rule.
 * @param rule An at-rule (a nested keyframe block is a qualified rule: it is read with its `@keyframes`). Not NULL.
 * @param options NULL for the defaults.
 * @param out Receives the rule (one owner), or NULL when the rule is ignored. Not NULL.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK (also for a rule that is ignored: `result->valid` is false); GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_LIMIT_DESCRIPTORS and the limits of values.
 */
GMARK_API GMARK_CSS_Status gmark_css_atrule_parse(const GMARK_CSS_Registry * registry, const GMARK_CSS_Rule * rule, const GMARK_CSS_Atrule_Options * options,
    GMARK_CSS_Atrule ** out, GMARK_CSS_Atrule_Result * result);

/** @brief Another owner (the rule is freed when the last lets go). Returns `rule`; NULL is ignored. */
GMARK_API GMARK_CSS_Atrule * gmark_css_atrule_retain(const GMARK_CSS_Atrule * rule);

/** @brief One owner fewer; the last frees the rule. NULL is ignored. */
GMARK_API void gmark_css_atrule_free(const GMARK_CSS_Atrule * rule);

/** @brief The kind of the rule. */
GMARK_API GMARK_CSS_Atrule_Kind gmark_css_atrule_kind(const GMARK_CSS_Atrule * rule);

/** @brief The name of the rule as the registry has it, lower case, without the `@` (`font-face`, `top-left`, `webkit-keyframes` for the alias is `keyframes`); valid for the life of the rule. */
GMARK_API const char * gmark_css_atrule_name(const GMARK_CSS_Atrule * rule, size_t * length);

/** @brief The span of the rule in its input. */
GMARK_API GMARK_CSS_Span gmark_css_atrule_span(const GMARK_CSS_Atrule * rule);

/** @brief The prelude as canonical text (`card`, `:first`, `"A", B`); the empty string for a rule with none. Valid for the life of the rule. */
GMARK_API const char * gmark_css_atrule_prelude_text(const GMARK_CSS_Atrule * rule, size_t * length);

/** @brief The queries of a media or container prelude that the model was given the source of (GMARK_CSS_Atrule_Options::source). An `@media` or `@import` has one for each query of its
 *  media query list, an `@container` one; 0 when no query keeps its text as it was written, or no source was given. */
GMARK_API size_t gmark_css_atrule_prelude_read_count(const GMARK_CSS_Atrule * rule);

/** @brief Query `index` of the prelude as it was written (`( a )`, where the canonical text, gmark_css_atrule_prelude_text(), has `(a)`), or NULL when it is written as the canonical
 *  text writes it. Owned by the rule. */
GMARK_API const char * gmark_css_atrule_prelude_read(const GMARK_CSS_Atrule * rule, size_t index, size_t * length);

/** @brief The names of the prelude, decoded, in order: the family names of `@font-feature-values` and `@font-palette-values`, the name of `@counter-style`, `@keyframes`, `@position-try`, `@color-profile`, the names of an `@property` (every name of its prelude; a statement has the one), the namespace prefix, the layer names. */
GMARK_API size_t gmark_css_atrule_name_count(const GMARK_CSS_Atrule * rule);
GMARK_API bool gmark_css_atrule_name_at(const GMARK_CSS_Atrule * rule, size_t index, GMARK_CSS_String * out, bool * quoted);

/** @brief One descriptor or declaration of the rule. The strings and the value are owned by the rule. */
typedef struct {
  const char * name;                 ///< The name, lower case (a custom property keeps its case).
  size_t name_length;
  GMARK_CSS_Descriptor_Id descriptor; ///< The descriptor of the registry (0 for a property declaration or a custom property).
  bool property;                     ///< A declaration of a property (of a keyframe, a page, `@position-try`), not a descriptor.
  GMARK_CSS_Property_Id property_id; ///< The property (0 for a descriptor or a custom property).
  bool important;                    ///< Written `!important`.
  const GMARK_CSS_Value_Set * set;   ///< The typed value (NULL for a custom property).
  GMARK_CSS_String text;             ///< The value as canonical text (always set).
  GMARK_CSS_Id declaration;          ///< The id of the declaration in the syntax tree.
  GMARK_CSS_Span span;
  GMARK_CSS_String exact_text;       ///< `text` with every digit of its numbers (GMARK_CSS_NUMBERS_EXACT), for a caller that reads the value again; `text` rounds them. Always set.
} GMARK_CSS_Atrule_Descriptor;

/** @brief How many valid descriptors and declarations the rule holds, in the order written (a later one of a name replaces the earlier and takes its place at the end, as CSSOM's declaration block does). */
GMARK_API size_t gmark_css_atrule_descriptor_count(const GMARK_CSS_Atrule * rule);

/** @brief The `index`th; false past the end. */
GMARK_API bool gmark_css_atrule_descriptor_at(const GMARK_CSS_Atrule * rule, size_t index, GMARK_CSS_Atrule_Descriptor * out);

/** @brief The descriptor or declaration with this name (ASCII case-insensitive for descriptors and properties); false if the rule has none. */
GMARK_API bool gmark_css_atrule_descriptor_find(const GMARK_CSS_Atrule * rule, const char * name, size_t length, GMARK_CSS_Atrule_Descriptor * out);

/** @brief The nested rules (keyframe blocks, margin rules, feature blocks), in order, borrowed from the rule. */
GMARK_API size_t gmark_css_atrule_child_count(const GMARK_CSS_Atrule * rule);
GMARK_API const GMARK_CSS_Atrule * gmark_css_atrule_child_at(const GMARK_CSS_Atrule * rule, size_t index);

/** @brief Valid, and it defines nothing (a `@counter-style` with too few symbols for its system): see the diagnostics. */
GMARK_API bool gmark_css_atrule_defines_nothing(const GMARK_CSS_Atrule * rule);

/** @brief The diagnostics the parse of the rule kept, and how many it raised. */
GMARK_API size_t gmark_css_atrule_diagnostic_total(const GMARK_CSS_Atrule * rule);
GMARK_API bool gmark_css_atrule_diagnostic(const GMARK_CSS_Atrule * rule, size_t index, GMARK_CSS_Atrule_Diagnostic * out);

/**
 * @brief CSSOM's "serialize a CSS rule" for the rule (its `cssText`): `@font-face { font-family: "A"; src: url("a.woff2") format("woff2"); }`, with the descriptors in order and
 *   each value as the registry serializes it. Parse, serialize, parse is a fixed point.
 */
GMARK_API GMARK_CSS_Status gmark_css_atrule_serialize(const GMARK_CSS_Atrule * rule, const GMARK_Tree_Sink * sink);

/** @brief gmark_css_atrule_serialize() to a new NUL-terminated buffer; free it with gmark_css_atrule_buffer_free(). */
GMARK_API GMARK_CSS_Status gmark_css_atrule_serialize_buffer(const GMARK_CSS_Atrule * rule, const GMARK_Allocator * allocator, char ** out, size_t * length);

/** @brief Release a buffer from gmark_css_atrule_serialize_buffer(). */
GMARK_API void gmark_css_atrule_buffer_free(const GMARK_Allocator * allocator, char * buffer);

/**
 * @brief Parse one descriptor value through the registry: the grammar of the descriptor, the matcher and the value builder the properties use.
 *
 * @param registry The registry. Not NULL.
 * @param descriptor A descriptor of the registry.
 * @param values The component values of the value. NULL only with a count of 0.
 * @param count Their number.
 * @param allocator NULL for the registry's.
 * @param set Receives the typed value (one owner) when the value is valid, else NULL. Not NULL.
 * @return GMARK_CSS_OK (valid or not: `*set` says); GMARK_CSS_E_INVALID (no such descriptor, or it has no grammar); GMARK_CSS_E_OOM and the limits of values.
 */
GMARK_API GMARK_CSS_Status gmark_css_descriptor_parse(const GMARK_CSS_Registry * registry, GMARK_CSS_Descriptor_Id descriptor, const GMARK_CSS_Component_Value * values,
    size_t count, const GMARK_Allocator * allocator, GMARK_CSS_Value_Set ** set);

/**
 * @struct GMARK_CSS_Atrule_Validity
 * @brief The standard's "valid in the current context" for at-rules, to hand to a parse (GMARK_CSS_Parse_Options::validity).
 *
 * "Return the rule if it is valid in the current context": a rule of a kind this model knows is valid when gmark_css_atrule_parse() says so in the place it was read (its parent);
 * every other construct, and every at-rule the pin does not list, is left valid (they are the generic tree's). A parse with the callback keeps exactly the at-rules a parse without it
 * keeps when every one is valid; an invalid one is dropped as the standard says an invalid rule is. The struct must outlive the parse.
 */
typedef struct {
  GMARK_CSS_Validity validity;           ///< Pass this as the parse options' `validity`.
  const GMARK_CSS_Registry * registry;   ///< Private to the callback.
  size_t checked;                        ///< At-rules the callback judged.
  size_t refused;                        ///< ... and found invalid.
} GMARK_CSS_Atrule_Validity;

/** @brief Fill a validity for a registry. `registry` must outlive it. */
GMARK_API void gmark_css_atrule_validity_init(GMARK_CSS_Atrule_Validity * validity, const GMARK_CSS_Registry * registry);

/** @brief The number of rows of the at-rule ledger (tools/css/atrule_depth.tsv): the at-rules of the pin. */
GMARK_API size_t gmark_css_atrule_ledger_count(void);

/** @brief Row `index` of the ledger: the at-rule's name, and what the library does with it (`applies`, `typed`, `serializes`, `preserved`). false past the end. */
GMARK_API bool gmark_css_atrule_ledger_row(size_t index, const char ** name, bool * parses, bool * validates, bool * serializes, bool * applies, bool * typed, bool * preserved);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_ATRULE_H
