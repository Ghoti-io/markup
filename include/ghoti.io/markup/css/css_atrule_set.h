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
 * @file css_atrule_set.h
 * @brief The at-rules of a document's style sheets, collected in cascade order and found by name: font faces, feature values, palettes, color profiles, counter styles, keyframes,
 *   view transitions, position-try rules and pages.
 *
 * Normative text: CSS Cascading 5 (6.4 "Cascade Layers": a later layer wins; of two rules in one layer the later wins; names are scoped to their context), CSS Fonts 4 (4.3: "the later
 * rule wins" for one family and descriptor set), CSS Animations 1 (3: "If multiple @keyframes rules are defined with the same name, the last one in the highest layer wins"), CSS Counter
 * Styles 3 (2: "if multiple @counter-style rules define the same name, the last one wins"), CSS View Transitions 2 (`@view-transition`: "the last"), CSS Anchor Positioning 1
 * (`@position-try`: "last wins") and CSS Paged Media 3 (4.4, the page cascade), as served 2026-10-29.
 *
 * Make a set with gmark_css_atrule_set_new(), give it each sheet's tree in the order of the document with gmark_css_atrule_set_add_tree() (a conditional group rule holds when the set's
 * conditions say so; `@layer` orders the rules), call gmark_css_atrule_set_freeze(), and ask. Everything the finds return belongs to the set.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_ATRULE_SET_H
#define GHOTI_IO_GMARK_CSS_CSS_ATRULE_SET_H

#include <ghoti.io/markup/css/css_atrule.h>
#include <ghoti.io/markup/css/css_cascade.h>
#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_counter_style.h>
#include <ghoti.io/markup/css/css_font_rules.h>
#include <ghoti.io/markup/css/css_keyframes.h>
#include <ghoti.io/markup/css/css_layer.h>
#include <ghoti.io/markup/css/css_page.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A set of at-rules. */
typedef struct GMARK_CSS_Atrule_Set GMARK_CSS_Atrule_Set;

/** @brief Options. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator;     ///< NULL for the registry's.
  const GMARK_CSS_Conditions * conditions; ///< NULL: a conditional group rule that holds an at-rule the set collects is GMARK_CSS_E_UNSUPPORTED (never a guess).
  GMARK_CSS_Origin origin;               ///< The origin of the sheets (author by default).
  uint32_t context;                      ///< The tree-scoped context (the document is 0; each shadow tree has its own): names are found within one context.
  size_t max_rules;                      ///< Most at-rules the set holds. Default 1,000,000. One more is GMARK_CSS_E_LIMIT_DESCRIPTORS.
  size_t max_rule_depth;                 ///< Deepest nesting of rules read. Default 4,096. One more is GMARK_CSS_E_LIMIT_DEPTH.
  GMARK_CSS_Atrule_Options atrule;       ///< How each rule is read (zeroed: the defaults).
  bool keyframes_only;                   ///< Collect `@keyframes` rules only; the other at-rules are skipped without being read (a document that only samples animations does not read its `@font-face` rules).
} GMARK_CSS_Atrule_Set_Options;

/** @brief The defaults. */
GMARK_API GMARK_CSS_Atrule_Set_Options gmark_css_atrule_set_options_default(void);

/** @brief Make a set. @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM. */
GMARK_API GMARK_CSS_Status gmark_css_atrule_set_new(const GMARK_CSS_Registry * registry, const GMARK_CSS_Atrule_Set_Options * options, GMARK_CSS_Atrule_Set ** out);

/** @brief Release a set and everything it holds; NULL is ignored. */
GMARK_API void gmark_css_atrule_set_free(GMARK_CSS_Atrule_Set * set);

/**
 * @brief Collect the at-rules of a tree, in document order. Rules the pin recognizes but the set does not collect are ignored; an at-rule invalid by the registry is dropped.
 *   The tree is only read: what the set collects is its own, and the tree may be freed as soon as the call returns.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a frozen set); GMARK_CSS_E_UNSUPPORTED (see `conditions`); GMARK_CSS_E_LIMIT_DEPTH; GMARK_CSS_E_LIMIT_DESCRIPTORS; GMARK_CSS_E_LIMIT_LAYERS; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_atrule_set_add_tree(GMARK_CSS_Atrule_Set * set, const GMARK_CSS_Tree * tree);

/**
 * @brief Collect the at-rules of top-level rules that need not belong to one tree (a live style sheet keeps each rule in the tree of its own parse), in order, as gmark_css_atrule_set_add_tree()
 *   collects those of a tree: one more "tree" of the set. The rules are only read, and need not outlive the call.
 *
 * @param rules The rules, nodes of syntax trees. NULL only with a count of 0.
 * @param count Their number.
 * @return As gmark_css_atrule_set_add_tree().
 */
GMARK_API GMARK_CSS_Status gmark_css_atrule_set_add_rules(GMARK_CSS_Atrule_Set * set, const GMARK_CSS_Rule * const * rules, size_t count);

/** @brief Fix the layer ranks and the order; adds are then refused and the finds work. Idempotent. */
GMARK_API GMARK_CSS_Status gmark_css_atrule_set_freeze(GMARK_CSS_Atrule_Set * set);

/** @brief One collected at-rule. */
typedef struct {
  const GMARK_CSS_Atrule * rule;  ///< Borrowed: it lives as long as the set.
  GMARK_CSS_Layer_Id layer;       ///< The layer the rule is in (GMARK_CSS_LAYER_NONE: unlayered).
  size_t layer_rank;              ///< Its rank among the layers of its origin (the unlayered rules are last). Valid after freeze.
  GMARK_CSS_Origin origin;        ///< Its origin: the options' for a set a caller fills. A set a document fills holds the rules of its user-agent and user sheets too, before the author's.
  size_t order;                   ///< The place among the collected rules (document order, across trees).
  size_t tree;                    ///< Which tree: 0 for the first given.
  const char * base_url;          ///< The base URL a relative `url()` of the rule is resolved against: what gmark_css_atrule_set_set_base_url() last said before the rule was added; NULL for none. Owned by the set.
} GMARK_CSS_Atrule_Entry;

/**
 * @brief Say the base URL of the style sheet whose rules are added next (an `@font-face` or `@color-profile` `src` is resolved against its sheet's). The text is copied; it is opaque to the set.
 *
 * @param set The set. Not NULL.
 * @param base_url NUL-terminated, or NULL for none (the default).
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL or frozen set); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_atrule_set_set_base_url(GMARK_CSS_Atrule_Set * set, const char * base_url);

/** @brief How many rules the set holds (all kinds). */
GMARK_API size_t gmark_css_atrule_set_count(const GMARK_CSS_Atrule_Set * set);

/** @brief Entry `index` in cascade order (a later layer, then a later place, is later). False: out of range or not frozen. */
GMARK_API bool gmark_css_atrule_set_entry(const GMARK_CSS_Atrule_Set * set, size_t index, GMARK_CSS_Atrule_Entry * out);

/** @brief The layer registry the set declared (frozen by gmark_css_atrule_set_freeze()). */
GMARK_API const GMARK_CSS_Layer_Registry * gmark_css_atrule_set_layers(const GMARK_CSS_Atrule_Set * set);

/**
 * @brief The defined faces of a family, in cascade order (the last wins where descriptors coincide), as many as `capacity`; the return is the total. A family key is the folded name
 *   (GMARK_CSS_Font_Face::family_key); gmark_css_atrule_set_family_key() makes one.
 */
GMARK_API size_t gmark_css_atrule_set_font_faces(const GMARK_CSS_Atrule_Set * set, const char * family_key, size_t key_length, const GMARK_CSS_Font_Face ** out, size_t capacity);

/** @brief As gmark_css_atrule_set_font_faces(), for a reference of a nested tree scope (gmark_css_atrule_set_set_parent()): the faces of the nearest tree scope, this set's or one above it, that defines
 *   the family; `*context` (if not NULL) is that set's context. 0 is returned, and `*context` is not written, when none does. */
GMARK_API size_t gmark_css_atrule_set_font_faces_in(const GMARK_CSS_Atrule_Set * set, const char * family_key, size_t key_length, const GMARK_CSS_Font_Face ** out, size_t capacity,
    uint32_t * context);

/** @brief The folded key of a family name for the finds (written into `buffer`; the return is the length, 0 on a failure). */
GMARK_API size_t gmark_css_atrule_set_family_key(const char * family, size_t length, char * buffer, size_t capacity);

/**
 * @brief The `@font-feature-values` of a family merged in cascade order: for each feature type, a later name replaces an earlier one. The result belongs to the set. NULL: none.
 */
GMARK_API const GMARK_CSS_Feature_Values * gmark_css_atrule_set_feature_values(const GMARK_CSS_Atrule_Set * set, const char * family_key, size_t key_length);

/** @brief As gmark_css_atrule_set_feature_values(), from the nearest tree scope that has the family (gmark_css_atrule_set_font_faces_in()); the values of two trees are not merged. */
GMARK_API const GMARK_CSS_Feature_Values * gmark_css_atrule_set_feature_values_in(const GMARK_CSS_Atrule_Set * set, const char * family_key, size_t key_length, uint32_t * context);

/** @brief The `@font-palette-values` with this dashed name for this family (the last in the highest layer wins). NULL: none. */
GMARK_API const GMARK_CSS_Palette_Values * gmark_css_atrule_set_palette_values(const GMARK_CSS_Atrule_Set * set, const char * name, size_t name_length, const char * family_key,
    size_t key_length);

/** @brief As gmark_css_atrule_set_palette_values(), from the nearest tree scope that has the name for the family (gmark_css_atrule_set_font_faces_in()). */
GMARK_API const GMARK_CSS_Palette_Values * gmark_css_atrule_set_palette_values_in(const GMARK_CSS_Atrule_Set * set, const char * name, size_t name_length, const char * family_key,
    size_t key_length, uint32_t * context);

/** @brief The `@color-profile` of this name (the last wins). NULL: none. */
GMARK_API const GMARK_CSS_Color_Profile * gmark_css_atrule_set_color_profile(const GMARK_CSS_Atrule_Set * set, const char * name, size_t length);

/** @brief As gmark_css_atrule_set_color_profile(), from the nearest tree scope that has the name (gmark_css_atrule_set_font_faces_in()). */
GMARK_API const GMARK_CSS_Color_Profile * gmark_css_atrule_set_color_profile_in(const GMARK_CSS_Atrule_Set * set, const char * name, size_t length, uint32_t * context);

/**
 * @brief The counter style a name denotes: the `@counter-style` of this name (the last in the highest layer wins), else the predefined style (css_counter_style.h), its `extends` and `fallback` chains
 *   resolved. A predefined name is ASCII case-insensitive. NULL: no such style, for which CSS uses `decimal`.
 *
 * A predefined style whose `extends` or `fallback` names a style that a rule of the outermost set defines refers to that rule's style (the user agent's rules lose in the cascade). Pointers are
 * valid while the set is, and until gmark_css_atrule_set_set_parent() resolves it again.
 */
GMARK_API const GMARK_CSS_Counter_Style * gmark_css_atrule_set_counter_style(const GMARK_CSS_Atrule_Set * set, const char * name, size_t length);

/** @brief As gmark_css_atrule_set_counter_style(), from the nearest tree scope that has the name (gmark_css_atrule_set_font_faces_in()). The `extends` and `fallback` chains of the style it returns
 *   were resolved in its own tree scope and the ones above it. `context` (may be NULL) is that of the set whose rule it is, and of the outermost set for a predefined style. */
GMARK_API const GMARK_CSS_Counter_Style * gmark_css_atrule_set_counter_style_in(const GMARK_CSS_Atrule_Set * set, const char * name, size_t length, uint32_t * context);

/**
 * @brief Say that the tree scope of this set is nested in the tree scope of `parent`: its root is a shadow root whose host is in `parent`'s tree.
 *
 * "If a tree-scoped name is global (such as @font-face names), then when a tree-scoped reference is dereferenced to find it, first search only the tree-scoped names associated with the same
 * root as the tree-scoped reference. If no relevant tree-scoped name is found, and the root is a shadow root, then repeat this search in the root's host's node tree (recursively)" (CSS Shadow
 * Module 1, "Tree-Scoped Names and References"). The functions that look a global name up for a tree scope that is nested (the `@keyframes`, `@font-face`, `@font-feature-values`,
 * `@font-palette-values`, `@color-profile` and `@counter-style` finds) look in this set and then in the parent's, and the parent's own parent; a name the nearer tree has hides the one above.
 * The `extends` and `fallback` names of a counter style that the set does not define are looked up in the same way. The parent is borrowed: it must outlive the set, and must not be changed.
 * A set has one parent; no parent (the default) is the end of the search. Link the sets from the outside in (a set to its parent before the sets below it): the counter styles of a frozen set
 * are resolved against its parent when it is given one, and a parent that is given its own parent later is not followed.
 *
 * @param set The set. Not NULL.
 * @param parent The set of the tree scope above, or NULL. It must not be `set` or have `set` among its own ancestors.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL set, or a parent that would make a cycle); GMARK_CSS_E_OOM (a frozen set could not resolve its counter styles again: the parent is kept).
 */
GMARK_API GMARK_CSS_Status gmark_css_atrule_set_set_parent(GMARK_CSS_Atrule_Set * set, const GMARK_CSS_Atrule_Set * parent);

/** @brief The context the set was made for (GMARK_CSS_Atrule_Set_Options::context); 0 for NULL. */
GMARK_API uint32_t gmark_css_atrule_set_context(const GMARK_CSS_Atrule_Set * set);

/** @brief The `@keyframes` of this name (the last in the highest layer wins) that a reference from this set's tree scope finds: the set's own, else the parent's (gmark_css_atrule_set_set_parent()), else
 *   the parent's parent's. NULL: none. */
GMARK_API const GMARK_CSS_Keyframes * gmark_css_atrule_set_keyframes(const GMARK_CSS_Atrule_Set * set, const char * name, size_t length);

/** @brief As gmark_css_atrule_set_keyframes(), and `*context` (if not NULL) is the context of the set the rules were found in: the tree scope that declared them, whose names the declarations in them refer to. */
GMARK_API const GMARK_CSS_Keyframes * gmark_css_atrule_set_keyframes_in(const GMARK_CSS_Atrule_Set * set, const char * name, size_t length, uint32_t * context);

/** @brief The applicable `@view-transition`: the last in cascade order of this set (origin, then layer, then place), "the last @view-transition rule in |document|" of css-view-transitions-2. NULL: none.
 *   The rule is a descriptor block (`navigation`, `types`); one in a conditional group rule that does not hold was not collected. */
GMARK_API const GMARK_CSS_Atrule * gmark_css_atrule_set_view_transition(const GMARK_CSS_Atrule_Set * set);

/** @brief The `@position-try` of this dashed name that a reference from this set's tree scope finds (the last in the highest layer wins; a set's own, else its parent's, as for `@keyframes`:
 *   "they cascade (overriding each other) the same as @keyframes rules do", and a name that other constructs refer to is a tree-scoped name, CSS Shadow Module 1). NULL: none. */
GMARK_API const GMARK_CSS_Atrule * gmark_css_atrule_set_position_try(const GMARK_CSS_Atrule_Set * set, const char * name, size_t length);

/** @brief As gmark_css_atrule_set_position_try(), and `*context` (if not NULL) is the context of the set the rule was found in. */
GMARK_API const GMARK_CSS_Atrule * gmark_css_atrule_set_position_try_in(const GMARK_CSS_Atrule_Set * set, const char * name, size_t length, uint32_t * context);

/** @brief One `@page` rule that matches a page. */
typedef struct {
  const GMARK_CSS_Atrule * rule;
  GMARK_CSS_Page_Specificity specificity;  ///< The highest of the selectors that match.
  GMARK_CSS_Layer_Id layer;
  size_t layer_rank;
  size_t order;
  GMARK_CSS_Origin origin;
} GMARK_CSS_Page_Match;

/**
 * @brief The `@page` rules that match a page, in the order the page cascade applies their normal declarations: origin, layer rank, specificity (f, g, h), place; the later wins. The return is
 *   the total; when it is more than `capacity`, call again with room for all, since what was written is not the first `capacity` of the order. Its margin rules and declarations are on the rule
 *   (child rules of kind GMARK_CSS_ATRULE_PAGE_MARGIN, descriptors). `!important` reverses the order of origins and layers: use gmark_css_atrule_set_page_candidates() for the cascaded values.
 */
GMARK_API size_t gmark_css_atrule_set_page_collect(const GMARK_CSS_Atrule_Set * set, const GMARK_CSS_Page_Context * page, GMARK_CSS_Page_Match * out, size_t capacity);

/**
 * @brief The declarations of the page context of a page, or of one of its margin boxes, as the candidates of a cascade (Paged Media 3: "Declarations in page and margin contexts cascade just like
 *   declarations in style rule for elements"): gmark_css_cascade() then gives the winners by origin, importance, layer, specificity and order, shorthands expanded, and the caller computes them with
 *   the page's inheritance parent (the root element's style for the page context, the page context's for a margin box).
 *
 * Each declaration of a property, a custom property included, of every `@page` rule that matches (or of its margin rule of that name) is added with the rule's origin and layer, the specificity of
 * the most specific selector of the rule that matches, as (f, g, h), and its place. The descriptors (`size`, `page-orientation`, `marks`, `bleed`, `page-margin-safety`) are not properties:
 * gmark_css_atrule_set_page_descriptor() cascades those.
 *
 * @param set A frozen set. Not NULL.
 * @param page The page. Not NULL.
 * @param margin The name of a margin box (`top-left`; ASCII case-insensitive), or NULL for the page context.
 * @param margin_length Its length.
 * @param candidates A set made with gmark_css_candidates_new() with the set's registry and gmark_css_atrule_set_layers(). Not NULL.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; the statuses of gmark_css_candidates_add().
 */
GMARK_API GMARK_CSS_Status gmark_css_atrule_set_page_candidates(const GMARK_CSS_Atrule_Set * set, const GMARK_CSS_Page_Context * page, const char * margin, size_t margin_length,
    GMARK_CSS_Candidates * candidates, GMARK_CSS_Cascade_Result * result);

/**
 * @brief The cascaded descriptor of a name (`size`, `page-orientation`, `marks`, `bleed`, `page-margin-safety`) for a page, or for one of its margin boxes, which has `page-margin-safety` alone:
 *   the winner among the `@page` rules that match, by importance, origin, layer, specificity and place, as a property would be.
 *
 * @param set A frozen set. Not NULL.
 * @param page The page. Not NULL.
 * @param margin The name of a margin box (`top-left`; ASCII case-insensitive), or NULL for the page context.
 * @param margin_length Its length.
 * @param name The descriptor's name (ASCII case-insensitive). Not NULL.
 * @param length Its length.
 * @param out Receives the descriptor; its pointers are owned by the set. Not NULL.
 * @return Whether one was written.
 */
GMARK_API bool gmark_css_atrule_set_page_descriptor(const GMARK_CSS_Atrule_Set * set, const GMARK_CSS_Page_Context * page, const char * margin, size_t margin_length, const char * name,
    size_t length, GMARK_CSS_Atrule_Descriptor * out);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_ATRULE_SET_H
