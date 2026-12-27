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
 * What the cascade files share: the candidate set, the sort key, and the interface between the driver (css_cascade.c) and the part that decides one
 * property, with its rollbacks (css_revert.c). Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_CASCADE_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_CASCADE_INTERNAL_H

#include <ghoti.io/markup/css/css_shorthand.h>
#include <ghoti.io/cutil/atomic.h>
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/css/css_cascade.h>
#include <ghoti.io/markup/css/css_layer.h>
#include <ghoti.io/markup/macros.h>

#include "css_internal.h"
#include "css_registry_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// The words of a sort key, most significant first. A larger word wins: a criterion that favors the smaller (the outer context for a normal declaration) is
/// stored inverted. The last word is the candidate's position, so that no two keys are equal.
enum {
  CK_TIER = 0,    ///< Origin and importance: 1 normal user-agent, 2 normal user, 3 presentational hints, 4 normal author, 5 animation, 6 important author .. 8 important user-agent, 9 transition.
  CK_CONTEXT,     ///< The context, inverted for a normal declaration.
  CK_ATTACHED,    ///< Element-attached.
  CK_LAYER,       ///< The layer, 0 for a presentational hint, inverted for an important declaration.
  CK_SPEC_A,
  CK_SPEC_B,
  CK_SPEC_C,
  CK_SCOPE,       ///< 0 without a scoping root, else fewer hops is larger.
  CK_SHEET,
  CK_RULE,
  CK_DECLARATION,
  CK_POSITION,
  CK_WORDS
};

#define TIER_NORMAL_UA 1u
#define TIER_NORMAL_USER 2u
#define TIER_HINT 3u
#define TIER_NORMAL_AUTHOR 4u
#define TIER_POSITION_FALLBACK 5u
#define TIER_ANIMATION 6u
#define TIER_IMPORTANT_AUTHOR 7u
#define TIER_IMPORTANT_USER 8u
#define TIER_IMPORTANT_UA 9u
#define TIER_TRANSITION 10u
#define TIER_FRAGMENT 16u          ///< Added to each of the above for a declaration of a fragment box, which is over every one that is not.

typedef enum { CAND_PROPERTY = 0, CAND_ALL, CAND_CUSTOM } cand_kind;

/// One candidate.
typedef struct {
  uint32_t k[CK_WORDS];            ///< The sort key.
  uint32_t context;                ///< The raw context.
  uint32_t names;                  ///< The context of the tree scope whose names the declaration refers to (the context, but for an element-attached declaration).
  uint32_t layer_normal;           ///< The layer word as a normal declaration's (the lowest word of the layer's normal level).
  uint32_t group;                  ///< The add call it came from.
  uint32_t name_off, name_len;     ///< A custom property's name in the set's name buffer.
  uint32_t base_off, base_len;     ///< The base URL of its sheet there; no length is none.
  uint32_t layer;                  ///< The layer id as given.
  uint32_t sheet, rule, declaration;
  uint32_t scope_distance;
  GMARK_CSS_Specificity specificity;
  GMARK_CSS_Id rule_id, declaration_id;
  GMARK_CSS_Span span;
  GMARK_CSS_Property_Id property, shorthand;
  GMARK_CSS_Value_Set * set;       ///< Retained.
  uint8_t origin, level;           ///< The origin; and its level for `revert`: 0 user-agent, 1 user, 2 author, animation and transition.
  uint8_t kind, outcome, wide;
  bool important, hint, attached, scoped;
  bool fragment;                   ///< Of a fragment box (GMARK_CSS_Cascade_Entry::fragment).
} cand;

typedef struct {
  GMARK_CSS_Diagnostic_Kind kind;
  uint32_t name_off, name_len;
  GMARK_CSS_Id declaration;
  GMARK_CSS_Span span;
} cand_diag;

/// What the set knows of one context (css_cascade.h: gmark_css_candidates_use_layers()): the layer registry it was given, and whether it has a candidate.
typedef struct {
  uint32_t context;
  const GMARK_CSS_Layer_Registry * layers;
  uint8_t occupied, used;
} ctx_entry;

struct GMARK_CSS_Candidates {
  const GMARK_CSS_Registry * registry;
  const GMARK_CSS_Layer_Registry * layers;   ///< The registry of every context that has none of its own; may be NULL.
  ctx_entry * contexts;                      ///< An open-addressing table by context (a power of two long).
  size_t ncontexts, contexts_cap;
  GMARK_Allocator alloc;
  GMARK_CSS_Candidate_Options options;
  cand * items;
  size_t count, cap;
  char * names;
  size_t names_len, names_cap;
  cand_diag * diags;
  size_t ndiags, diag_cap, diag_total;
  uint32_t next_group;
  size_t work;                               ///< Probes of the table of contexts, for the quadratic suite.
  GMARK_CSS_Property_Id all_id, custom_id;
  unsigned pseudo;                           ///< The pseudo-element whose properties are limited (css_pseudo_apply.h), else 0: `all` and a shorthand set only the longhands that apply to it.
  bool marker_inside;                        ///< With `pseudo` the marker: its box is inside.
  GCU_Atomic_Int refs;
  GCU_Atomic_Int sealed;
};

/// The candidate's name, as a string.
static inline const char * cand_name(const GMARK_CSS_Candidates * s, const cand * c) {
  return s->names + c->name_off;
}

/// Compare two keys: -1, 0 or 1 as `a` is weaker than, equal to or stronger than `b`.
static inline int cand_key_cmp(const uint32_t * a, const uint32_t * b) {
  for (size_t i = 0; i < CK_WORDS; i++) {
    if (a[i] != b[i]) {
      return a[i] < b[i] ? -1 : 1;
    }
  }
  return 0;
}

/// The tier of the normal level that a candidate's layer belongs to (a hint's own, else its origin's).
static inline uint32_t cand_normal_tier(const cand * c) {
  const uint32_t box = c->fragment ? TIER_FRAGMENT : 0u;
  if (c->hint) {
    return box + TIER_HINT;
  }
  if (c->origin == GMARK_CSS_ORIGIN_POSITION_FALLBACK) {
    return box + TIER_POSITION_FALLBACK;
  }
  return box + (c->origin == GMARK_CSS_ORIGIN_USER_AGENT ? TIER_NORMAL_UA : c->origin == GMARK_CSS_ORIGIN_USER ? TIER_NORMAL_USER : TIER_NORMAL_AUTHOR);
}

static inline bool cand_rolls(const cand * c) {
  return c->outcome == GMARK_CSS_PROP_RESULT_WIDE &&
      (c->wide == GMARK_CSS_WIDE_REVERT || c->wide == GMARK_CSS_WIDE_REVERT_LAYER || c->wide == GMARK_CSS_WIDE_REVERT_RULE);
}

/// The state of one cascade, shared by the driver and the deciding part.
typedef struct {
  const GMARK_CSS_Candidates * set;
  const cand * c;
  size_t n;
  GMARK_Allocator alloc;
  size_t work;                     ///< Units of work done.
  size_t sort_work;                ///< ... of which the comparisons of the sorts (counted apart from the linear part).
  uint32_t * all;                  ///< The candidates of `all`, in the order added.
  size_t nall;
  uint32_t * all_sorted;           ///< ... in descending order of precedence; made on first need.
  uint32_t * buf_a, * buf_b;       ///< Scratch for sorting.
  size_t buf_cap;
  void * skip;                     ///< The table of what a walk has been told to skip (css_revert.c), reused by every property; NULL until needed.
  size_t skip_cap, skip_used;
  uint32_t skip_gen;
} cascade_run;

/// Decide one unit: its own candidates (indexes, in the order added) and, if `use_all`, those of `all`. `*winner` is the index, or UINT32_MAX for no declared value.
GMARK_CSS_Status cascade_resolve(cascade_run * run, const uint32_t * own, size_t nown, bool use_all, uint32_t * winner, uint32_t * rollbacks);

/// The candidates of a unit in descending order of precedence (the own and, if `use_all`, `all`'s): `*out` is a new array of `*n` indexes (free it with the run's allocator).
GMARK_CSS_Status cascade_sorted(cascade_run * run, const uint32_t * own, size_t nown, bool use_all, uint32_t ** out, size_t * n);

/// Stable merge sort of `a[0..n)` by `cmp`, with `tmp` of the same size. The comparison count is added to `*work`.
typedef int (*cascade_cmp)(const void * ctx, uint32_t x, uint32_t y);
void cascade_msort(uint32_t * a, uint32_t * tmp, size_t n, cascade_cmp cmp, const void * ctx, size_t * work);

/// gmark_css_candidates_add(), with a place to keep the longhands of a shorthand value, so that a declaration that applies to many elements is expanded once and its longhand values are shared:
/// `cache` (NULL: none) holds nothing until the first call, and afterwards a list from `cache_alloc` that its owner frees. `value` and its registry are the same at every call. Any number of threads.
GMARK_CSS_Status css_candidates_add_cached(GMARK_CSS_Candidates * set, const GMARK_CSS_Cascade_Entry * keys, const GMARK_CSS_Property_Value * value,
    GCU_Atomic_Ptr * cache, const GMARK_Allocator * cache_alloc, GMARK_CSS_Cascade_Result * result);

/// Give back the room of `set` for candidates that were never added: a set is kept as long as the style made from it. Call before the set is cascaded, while one thread has it.
GMARK_CSS_Status css_candidates_trim(GMARK_CSS_Candidates * set);

/// The block's push (css_block.c).
GMARK_CSS_Status css_block_push(GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const char * custom_name, size_t custom_length,
    bool important, GMARK_CSS_Property_Outcome outcome, GMARK_CSS_Wide_Keyword wide, const GMARK_CSS_Value_Set * set, GMARK_CSS_Property_Id shorthand,
    size_t declaration, uint32_t context);

/// Append a longhand pending on `shorthand`, whose value `set` is (a keyframe's, css_anim_sample.c).
GMARK_CSS_Status css_block_add_pending(GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const GMARK_CSS_Value_Set * set, GMARK_CSS_Property_Id shorthand);

/// The context of the tree scope the element a block is for is in, which the cascade does not know and the tree-counting functions need (a declaration of an outer tree that reaches an element
/// of an inner one, through `::part()`, counts nothing of the inner tree's). Set by whoever made the block from a cascade; 0, the document's, for any other; copied by gmark_css_block_clone().
void css_block_set_tree_context(GMARK_CSS_Declaration_Block * block, uint32_t context);
uint32_t css_block_tree_context(const GMARK_CSS_Declaration_Block * block);

/// The block is of a fragment box of an element whose own style is `style`, which must outlive the block; NULL (any other block). Copied by gmark_css_block_clone().
void css_block_set_fragment_element(GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Computed_Style * style);
const GMARK_CSS_Computed_Style * css_block_fragment_element(const GMARK_CSS_Declaration_Block * block);

/// The block is of an HTML `table` element, whose computed `text-align` does not keep what an alignment attribute or `center` gave. Copied by gmark_css_block_clone().
void css_block_set_html_table(GMARK_CSS_Declaration_Block * block, bool table);
bool css_block_html_table(const GMARK_CSS_Declaration_Block * block);

/// Mark the most recently added declaration as one of the fragment box's own (its rule has `::nth-fragment()`), and whether the last declaration of a property (or custom property, by name)
/// is one: what the animations and transitions of the element do not override. A clone copies the mark.
void css_block_mark_last_fragment(GMARK_CSS_Declaration_Block * block);
bool css_block_fragment_declares(const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const char * name, size_t name_length);

/// Put the fragment box's own declarations of `base` back over whatever `sampled` (a copy of it that the animations or the transitions of the element were declared in) has for their
/// properties, in their order: "declarations in ::nth-fragment() pseudo-elements override declarations in rules without the pseudo-element" (Overflow 5).
GMARK_CSS_Status css_block_restore_fragment(GMARK_CSS_Declaration_Block * sampled, const GMARK_CSS_Declaration_Block * base);

/// Give `into` what `from` declares of the `n` longhands `properties` (an id of 0 is skipped), and take what it declared of them where `from` declares nothing.
GMARK_CSS_Status css_block_take(GMARK_CSS_Declaration_Block * into, const GMARK_CSS_Declaration_Block * from, const GMARK_CSS_Property_Id * properties, size_t n);

/// The tree context of the content slot of a `details` (`::details-content`): an element of the user-agent shadow tree of the `details`, a tree below every tree a style sheet is in, so a
/// tree-counting function of any rule that reaches it is a reference that fails to match (css_st_sibling_in()).
#define CSS_TREE_CONTEXT_USER_AGENT_SHADOW UINT32_MAX

/// The names context (GMARK_CSS_Declaration_Item::context) of the declarations a block got after `mark` (css_block_mark() before they were added): a caller that writes the declarations of another tree
/// scope's rule into a block (the keyframes of a shadow tree's `@keyframes`) says whose names they refer to.
size_t css_block_mark(const GMARK_CSS_Declaration_Block * block);
void css_block_set_context_since(GMARK_CSS_Declaration_Block * block, size_t mark, uint32_t context);

/// The base URL (GMARK_CSS_Declaration_Item::base_url) of the declaration at `mark` (css_block_mark() before it was added), copied; NULL for none. GMARK_CSS_E_OOM.
GMARK_CSS_Status css_block_set_base(GMARK_CSS_Declaration_Block * block, size_t mark, const char * base_url);

/// Mark the most recently added declaration of a block as an attr()-tainted custom property value (the current value of a transition that began or ends at one), and read the mark of
/// the index-th live declaration. gmark_css_block_clone() copies the mark. A declaration so marked is read as if the value had been made by an attr(): "the substitution value of an arbitrary substitution function is
/// attr()-tainted as a whole if any attr()-tainted values were involved in creating it" (Values 5, attr() security).
void css_block_mark_last_tainted(GMARK_CSS_Declaration_Block * block);
bool css_block_item_tainted(const GMARK_CSS_Declaration_Block * block, size_t index);

/// The same for the assumed metrics a sampled value was made from (GMARK_CSS_Assumed_Metric): added to the most recently added declaration, read of the index-th live one, copied by a clone.
void css_block_mark_last_assumed(GMARK_CSS_Declaration_Block * block, uint16_t assumed);
/// Mark the last declaration added as holding a computed value: the computation takes it as it is (a flipped value of a try tactic, css_position_try.c, whose lengths are absolute already).
void css_block_mark_last_computed(GMARK_CSS_Declaration_Block * block);
bool css_block_item_computed(const GMARK_CSS_Declaration_Block * block, size_t index);
/// css_block_mark_last_assumed() for every item from index `mark` (css_block_mark()) on: the longhands one declaration added.
void css_block_mark_assumed_since(GMARK_CSS_Declaration_Block * block, size_t mark, uint16_t assumed);
uint16_t css_block_item_assumed(const GMARK_CSS_Declaration_Block * block, size_t index);

/// Mark the declaration pushed last as a presentational hint's, and ask whether the one at `index` is.
void css_block_mark_last_hint(GMARK_CSS_Declaration_Block * block);
bool css_block_item_hint(const GMARK_CSS_Declaration_Block * block, size_t index);

#define CASCADE_NONE UINT32_MAX

/// Add one declaration of a block as it holds it (a longhand pending from a shorthand keeps the shorthand and the pending value, which no text of a longhand can say).
GMARK_CSS_Status css_candidates_add_item(GMARK_CSS_Candidates * set, const GMARK_CSS_Cascade_Entry * keys, const GMARK_CSS_Declaration_Item * item,
    GMARK_CSS_Cascade_Result * result);

/* A cascade result shared by styles that have equal ones (css_intern.h): counted, and gmark_css_cascaded_free() lets one count go. */
GMARK_CSS_Cascaded * css_cascaded_retain(GMARK_CSS_Cascaded * c);
bool css_cascaded_alone(const GMARK_CSS_Cascaded * c);
uint64_t css_cascaded_hash(const GMARK_CSS_Cascaded * c);
/* Whether two results say the same of the same declarations. */
bool css_cascaded_same(const GMARK_CSS_Cascaded * a, const GMARK_CSS_Cascaded * b);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_CASCADE_INTERNAL_H
