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
 * What the matcher's files share: the context, the memo, and the evaluation functions of one file that another calls. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_MATCH_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_MATCH_INTERNAL_H

#include <ghoti.io/markup/css/css_match.h>
#include <ghoti.io/markup/css/css_sheet.h>
#include <ghoti.io/markup/macros.h>

#include "css_selector_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef GMARK_CSS_Element_Handle El;

/// What `&` stands for: the list of the parent rule and the context that list is read in; NULL list: the `:scope` element.
typedef struct css_nest {
  const GMARK_CSS_Selector_List * list;
  const struct css_nest * parent;
} css_nest;

/// What a memo entry is the answer to.
enum {
  MK_M = 1,   ///< The element matches the compound of the step and the chain to its left.
  MK_D,       ///< Some proper ancestor of the element is an M of the step.
  MK_S,       ///< Some earlier sibling of the element is an M of the step.
  MK_G,       ///< :has(): the element matches the compound of the step and the chain to its right exists below it.
  MK_H,       ///< :has(): some descendant of the element is a G of the step.
  MK_L,       ///< :has(): some later sibling of the element is a G of the step.
  MK_NTH,     ///< The positions of the element among its siblings (`a` from the start, `b` from the end).
  MK_NTHF,    ///< The same among the siblings that match a selector list, or are of a type.
  MK_CONTEXT, ///< `:host-context()`: the element or one above it in the flat tree matches the argument. The uid is the argument's list.
  MK_SCOPE    ///< The scoping roots of an `@scope` for the element (css_scope_roots.h): the list's address, its low 32 bits in `a` and the rest in `b`. The uid is the placement of the sheet, the step the scope.
};

/// One entry of the memo.
typedef struct {
  size_t uid;       ///< The parse (list) the node belongs to; 0 with val 0: an empty slot.
  const void * elem;
  const void * aux; ///< The scope element the answer depends on (a selector that mentions the scope), else NULL.
  const void * ts;  ///< The tree scope the answer was made in (a sheet shared by two shadow trees is matched in each).
  uint32_t step;    ///< The node's id (or the node's id and the step of a chain).
  uint16_t kind;
  uint16_t val;     ///< 0 empty, 1 false, 2 true, 3 positions known.
  uint32_t a, b;    ///< NTH: the positions. M, D and S of a selector with a `::nth-fragment()` before its subject: the `fragment_run` the answer is of.
} css_memo_ent;

struct GMARK_CSS_Selector_Match_Context {
  GMARK_CSS_Element_Interface iface; ///< A copy, zero past the size the caller gave.
  GMARK_CSS_Selector_Match_Options opt;
  GMARK_Allocator alloc;
  uint64_t avail;                    ///< A bit for each callback the table has.
  css_memo_ent * tab;
  size_t cap;
  size_t used;
  size_t trim_above;                 ///< Not 0: an answer for an element starts with an empty memo, its table freed, once it holds more than this many entries (css_memo_trim()).
  unsigned collecting;               ///< The collections of rules running on this context, nested ones counted: the memo is trimmed only when there is none.
  void * scope_arena;                ///< The lists of scoping roots the MK_SCOPE entries point into (css_scope_roots.c); freed when the memo is cleared.
  size_t scope_arena_bytes;
  GMARK_CSS_Selector_Match_Counters ctr;
  GMARK_CSS_Status status;           ///< Sticky: the first failure of the call.
  const char * missing;
  const char * unsupported;
  GMARK_CSS_Span fail_span;
  size_t max_work;
  El scope;                          ///< The `:scope` element now (NULL: the root).
  const void * tree_scope;
  bool host_arg;                     ///< The argument of `:host()` or `:host-context()` is being matched: the host is seen as the tree it is in sees it.
  bool featureless_hit;              ///< A compound met the featureless host with a simple selector the host may not match (set by css_match_compound(); read and restored by `:not()`).
  bool in_has;                       ///< The argument of a `:has()` is being matched: a selector that a `&` or an `:is()` in it stands for is not valid there if it has a `:has()` itself.
  uint8_t backed;                    ///< GMARK_CSS_Backed_Pseudo: the pseudo-classes being matched follow an element-backed pseudo-element the tree does not hold (`::details-content`), and are its element's.
  const css_nest * nest;
  /* GMARK_CSS_VISITED_RESTRICTED (css_visited.h): the one link that `:visited` may match while the colours of a painted style are cascaded */
  El visited_link;                   ///< Not NULL: this link is seen as visited.
  El paint_link;                     ///< Not NULL: a painted style is being computed, and this is the visited link whose `:visited` colors it takes.
  bool visited_off;                  ///< What is being matched is left of a sibling combinator or in a `:has()`, where `:visited` matches nothing.
  const GMARK_CSS_Complex * implied_cx; ///< A rule of a sheet imported with `scope()` is being matched: this complex has the implied `:where(:scope)` before it (its compounds are inside the scoping root, strictly).
  const void * memo_aux;             ///< The aux key now: the scope element while a scope-dependent selector is read, else NULL.
  const GMARK_CSS_Flow * request_flow; ///< The flow of the originating element of the pseudo-element asked for, for `::scroll-button()`; NULL: the initial one. Set by the call.
  const GMARK_CSS_Selector_List * request_list; ///< The pseudo-element asked for, as the caller gave it (the `pseudo_state` callback is given it), or NULL. Set by the call.
  size_t pseudo_links;               ///< Not 0: the pseudo-classes being matched follow the first this many pseudo-elements of `request_list`, which are no element, and are their state (`pseudo_state`).
  uint64_t pseudo_forced;            ///< State bits a pseudo-element asked for has besides what `pseudo_state` says (gmark_cssom_document_computed_style_in_state()). Set by the call.
  GMARK_CSS_Fragment_Place * fragments; ///< The fragment boxes the part being matched lives in (gmark_css_selector_match_set_fragments()).
  size_t fragment_count, fragment_cap;
  size_t fragment_kept;              ///< The places `fragments` still holds from the last time some were named: naming the same ones again is the same run.
  uint64_t fragment_run;             ///< Counts the changes of `fragments`: an answer kept in another run is not one of this.
  /* :link-to() (css_link_to.c) */
  const char * sheet_base;           ///< The base URL of the sheet the selector being matched is from, or NULL.
  const struct GMARK_CSS_Locations * locations; ///< What the names of `:link-to(--name)` are, or NULL.
  struct css_link_cache * links;     ///< Parsed URLs and compiled patterns of this snapshot.
  /* the ancestor filter */
  uint8_t * bloom;
  bool bloom_live;
  El bloom_for;                      ///< The element the filter holds the ancestors of: the one being visited. A match of another element ignores the filter.
  size_t bloom_depth;
  /* scratch for the walks up the ancestors and along the siblings */
  void ** path;
  uint8_t * pathv;
  size_t path_cap;
};

/// Whether the element interface of the context has a callback.
#define CSS_HAVE(ctx, cb) (((ctx)->avail >> (cb)) & 1u)

/// With GMARK_CSS_VISITED_RESTRICTED, the nearest link that is `element` or an ancestor of it, if it is visited; NULL otherwise, and in any other mode.
El css_match_visited_link(struct GMARK_CSS_Selector_Match_Context * ctx, El element);

/// Make `link` the one link that `:visited` matches (NULL: none, again). The memo is emptied, as its answers are of the other reading.
void css_match_see_visited(struct GMARK_CSS_Selector_Match_Context * ctx, El link);

/* ---- the memo --------------------------------------------------------------------------------------------- */

/// Look an entry up. true: found (in `*out`, a copy).
bool css_memo_get(struct GMARK_CSS_Selector_Match_Context * ctx, size_t uid, uint16_t kind, uint32_t step, const void * elem, const void * aux, css_memo_ent * out);

/// Store (insert or overwrite) an entry; false (and the context failed with GMARK_CSS_E_LIMIT_MATCH_MEMO or OOM) if it could not be kept.
bool css_memo_put(struct GMARK_CSS_Selector_Match_Context * ctx, size_t uid, uint16_t kind, uint32_t step, const void * elem, const void * aux, uint16_t val, uint32_t a,
    uint32_t b);

/// Drop every entry.
void css_memo_clear(struct GMARK_CSS_Selector_Match_Context * ctx);

/// Drop every entry and free the table, if it holds more than `ctx->trim_above` entries (never when that is 0). The memo is what grows with the number of elements matched, so a context that outlives many of them bounds it here.
void css_memo_trim(struct GMARK_CSS_Selector_Match_Context * ctx);

/* ---- failing and counting ---------------------------------------------------------------------------------- */

/// Fail the call (the first failure wins) and return false.
bool css_match_fail(struct GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Status st);

/// A callback the table lacks.
bool css_match_missing(struct GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Callback cb);

/// Count one unit of work; false (and the call failed) past the limit.
bool css_match_work(struct GMARK_CSS_Selector_Match_Context * ctx);

/* ---- the evaluation, across files -------------------------------------------------------------------------- */

/// Whether `element` matches some complex selector of `list` (an `:is()` of it), with no pseudo-element asked for.
bool css_match_any(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, El element);

/// Whether `element` matches a compound selector (not the chain to its left).
bool css_match_compound(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Compound * cmp, El element, size_t limit);

/// Whether `element` matches the compound of a complex selector at `index` and the chain to its left (a memoized M).
bool css_match_chain(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, size_t index, El element);

/// Whether A n + B = pos has a solution n >= 0, exactly, whatever the sizes (css_match_nth.c).
bool css_anb_has(int64_t a, int64_t b, uint64_t pos);

/// The request `::nth-fragment(n)` built in place, for a caller that has the number and no text to parse. It must not move once made.
typedef struct {
  GMARK_CSS_Simple simple;
  GMARK_CSS_Compound compound;
  GMARK_CSS_Complex complex;
  GMARK_CSS_Selector_List list;
} css_fragment_request;
void css_fragment_request_init(css_fragment_request * r, uint64_t index);

/// The number of the fragment box a request names: `::nth-fragment(3)` alone is 3. 0 for any other request (and for a step, which names no one box).
uint64_t css_fragment_requested(const GMARK_CSS_Selector_List * pseudo);

/// The `:nth-*` pseudo-classes (css_match_nth.c): the positions are counted once for each parent.
bool css_match_nth(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El element);

/// `:first-of-type` and kin, with the type taken from the element itself.
bool css_match_of_type(struct GMARK_CSS_Selector_Match_Context * ctx, uint16_t row, El element);

/// `:has()` (css_match_has.c).
bool css_match_has(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El element);

/// RFC 4647 extended filtering, ASCII case-insensitive: whether the language `tag` is in the language `range`.
bool css_lang_range_matches(const char * range, size_t rlen, const char * tag, size_t tlen);

/// `:lang()`.
bool css_match_lang(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El element);

/// Whether a compound has `:host`, `:host()` or `:host-context()` among its simple selectors.
bool css_compound_names_host(const GMARK_CSS_Compound * cmp);

/// Element name comparison under the document's case rules.
bool css_match_is_html(struct GMARK_CSS_Selector_Match_Context * ctx, El element);
/// A `slot` element of a shadow tree: `::slotted()` does not match it when it is assigned to another slot (Scoping 1: the assigned nodes are flattened), what is assigned to it is.
bool css_match_is_shadow_slot(struct GMARK_CSS_Selector_Match_Context * ctx, El element);

/// The ancestor filter (css_match_bloom.c).
void css_bloom_clear(struct GMARK_CSS_Selector_Match_Context * ctx);
bool css_bloom_push(struct GMARK_CSS_Selector_Match_Context * ctx, El element);
bool css_bloom_pop(struct GMARK_CSS_Selector_Match_Context * ctx, El element);
/// false: the filter says the complex selector cannot match an element with the ancestors the filter holds.
bool css_bloom_may_match(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Complex * cx);

/// The inclusive flat-tree parent used by `:host-context()`: the assigned slot, else the parent, else the host of the shadow tree.
El css_flat_parent(struct GMARK_CSS_Selector_Match_Context * ctx, El element);

/// The public match of one complex selector, with the shadow selectors' overrides (the rule index passes the slot and the host it found).
bool css_match_complex_full(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, El element,
    const GMARK_CSS_Complex * request, El slot, El host);

/// Whether a rule that declares something matches the element or pseudo-element: gmark_css_rules_collect() with the same arguments and answers, which stops at the first such rule and makes no
/// candidate (css_rule_index.c). True also where every declaration of it is of a property that does not apply to the pseudo-element. When it is false every condition the answer rests on was evaluated, so the dependency
/// report has the container reads of it.
/// With `n_only`, a rule counts only if it declares one of the properties `only`.
GMARK_CSS_Status css_rules_declare(const GMARK_CSS_Rule_Index * index, GMARK_CSS_Selector_Match_Context * match, GMARK_CSS_Element_Handle element, const GMARK_CSS_Selector_List * pseudo,
    const GMARK_CSS_Rules_Collect_Options * options, const GMARK_CSS_Property_Id * only, size_t n_only, bool * declared, GMARK_CSS_Rule_Index_Result * result);

/// `::scroll-button()`: the slot (0 to 3: block-start, inline-start, inline-end, block-end) of the button the argument of a pseudo-element selector names in `flow`, or -1 for `*` and for a
/// selector that is not one. Two requests for the same button in one flow have the same slot, whatever physical or flow-relative direction each spelled (css_match.c).
int css_scroll_button_slot(const GMARK_CSS_Simple * s, const GMARK_CSS_Flow * flow);

#ifdef __cplusplus
}
#endif


#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_MATCH_INTERNAL_H
