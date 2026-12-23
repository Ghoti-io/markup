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
 * What `getComputedStyle()` shares between its files (css_cssom_computed.h): the document's session (the compute context, the match context of the caller's tree, the style cache
 * and the registry of computed declarations) and the state of one computed declaration. Private.
 *
 * **One state, three clocks.** Everything the session holds is valid for one *pair* (the document's generation, the caller's tree version) and, with a tree version that comes
 * from `tree_changed` calls, the epoch of those. When a read finds the pair moved, the style cache and the match context (a snapshot of the tree) are dropped whole; they are
 * rebuilt on demand, so the answer never depends on what the cache happened to hold.
 *
 * **Who holds what.** The session holds a style in the cache with one count, dropped when the pair moves, when the document handle is released and when the compute context is
 * replaced (a style belongs to the context that made it). A computed declaration holds the *values* of its block, which are counted and outlive any style.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSSOM_COMPUTED_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSSOM_COMPUTED_INTERNAL_H

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/css/css_cssom.h>
#include <ghoti.io/markup/macros.h>

#include "css_cq_unit.h"
#include "cssom_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// The length of a name in a fixed buffer.
static inline size_t css_name_length(const char * name, size_t cap) {
  size_t n = 0;
  while (n < cap && name[n]) {
    n++;
  }
  return n;
}

/// The categories of a resolved value (tools/css/resolved_value.tsv, generated into cssom_resolved_tables.h).
typedef enum {
  CSS_RESOLVED_COMPUTED = 0,       ///< The computed value.
  CSS_RESOLVED_USED_COLOR,         ///< The used value of a color: the computed value with `currentcolor` replaced.
  CSS_RESOLVED_USED_IF_APPLIES,    ///< The used value if the property applies and `display` is neither `none` nor `contents`, else the computed value.
  CSS_RESOLVED_USED_IF_POSITIONED, ///< The same for a positioned element whose property is not over-constrained.
  CSS_RESOLVED_LINE_HEIGHT,        ///< `normal` if the computed value is, else the used value.
  CSS_RESOLVED_USED,               ///< The property's own specification says the used value (a transform as a matrix).
  CSS_RESOLVED_ANIMATION_DURATION, ///< `auto` is `0s` when `animation-timeline` is `auto` (Animations 2).
  CSS_RESOLVED_MIN_SIZE_AUTO,      ///< `auto` is `0px` for the boxes of the CSS2 display types when `aspect-ratio` is `auto` (Sizing 3).
  CSS_RESOLVED_BORDER_WIDTH,       ///< `0px` when the border style of the same side is `none` or `hidden` (Backgrounds 3: the used width is 0, and the resolved value is the used value).
  CSS_RESOLVED_SHORTEST,           ///< The shortest serialization of the computed value (CSSOM, "serialize a CSS value"): text-shadow without a zero spread, text-emphasis-style without `filled`.
  CSS_RESOLVED_USED_IF_GRID,       ///< The used value when the element generates a grid container box (`display` is `grid` or `inline-grid`), else the computed value (Grid 2: the track sizes the layout gives).
  CSS_RESOLVED_COUNT
} css_resolved_category;

/// The resolved category of a longhand by name (lower case): CSS_RESOLVED_COMPUTED for a name the table does not list.
css_resolved_category css_resolved_lookup(const char * name, size_t length);

/// The row count of the table, for the tests of the generator.
size_t css_resolved_row_count(void);

/// The style of a highlight pseudo-element of one element (CSS Pseudo-Elements 4, "Highlight Inheritance"), which the same highlight of every element below inherits from.
typedef struct css_hl {
  struct css_hl * next;
  size_t kind;                        ///< Which highlight pseudo-element (its row in the list of them).
  size_t length;                      ///< The length of `name`.
  char * name;                        ///< The argument of `::highlight()` (owned), else NULL.
  GMARK_CSS_Computed_Style * style;   ///< One count.
} css_hl;

/// One element's record: its cached style and the computed declarations of it.
typedef struct css_rec css_rec;

/// The position option a layout settled on for an element or one of its pseudo-elements (gmark_cssom_document_set_position_option()). It is state of the document and not of the cache: it goes
/// when the caller takes it back or releases the element.
typedef struct css_choice {
  struct css_choice * next;
  char * key;                                   ///< The pseudo-element as the value versions name it, NULL for the element.
  size_t key_length;
  size_t index;                                 ///< Which entry of `position-try-fallbacks`.
  GMARK_CSS_Flow containing;                    ///< The flow of the containing block.
  char * entry;                                 ///< What the entry said when it was recorded: the option is applied while the entry at `index` still says it.
  size_t entry_length;
  char * base;                                  ///< What the base style said of the fallback-sensitive values when it was recorded.
  size_t base_length;
} css_choice;
struct css_rec {
  const void * element;
  GMARK_CSS_Computed_Style * style;   ///< The cached style (one count), or NULL.
  GMARK_CSS_Computed_Style * content; ///< The style of `::details-content` over `style` (one count), of an HTML `details` whose content was computed; NULL else. It goes with `style`.
  css_rec * hnext;                    ///< The next record of the same bucket.
  css_rec * fprev, * fnext;           ///< The records that hold a style, the one cached first at the head.
  bool in_fifo;
  struct GMARK_CSSOM_Decl * decls;    ///< The computed declarations of this element, linked through their `comp`.
  css_choice * choices;               ///< The position options recorded for the element and its pseudo-elements; they outlive the cached style.
  struct css_ver * vers;              ///< The value versions of the element and its pseudo-elements (gmark_cssom_document_computed_style_version()); they outlive the cached style.
  css_hl * highlights;                ///< The highlight pseudo-element styles kept with `style` (or with the element's place in the spine).
  size_t spine_at;                    ///< One more than the element's place in css_cmps::spine; 0 when it is not in it.
  /* what was found about the element and its ancestors, so that it is found once: current while `epoch` is css_cmps::epoch */
  uint64_t epoch;
  bool connected;                     ///< The top of the element's chain is the document element (false: not known).
  uint8_t hidden;                     ///< Whether the element's ancestors make no box of it (`display: none`): 0 not known, 1 no, 2 yes.
  uint8_t pseudo_asked;               ///< The pseudo-elements gmark_cssom_document_pseudo_element_declared() was asked about, a bit for each of those it keeps the answer of.
  uint8_t pseudo_declared;            ///< ... and those of them something declares for.
};

/// An element of the chain the cache keeps whole, with its style and that of the `::details-content` it gives the element below (each one count; NULL where there is none).
typedef struct {
  const void * element;
  GMARK_CSS_Computed_Style * style;
  GMARK_CSS_Computed_Style * content;
} css_held;

/// A property of a computed declaration whose resolved value could not be made (the layout refused its used value): the declaration keeps every other property, and a read of this one, or of a
/// shorthand that holds it, fails with `status`. The block holds the computed value in its place, which no read gives.
typedef struct {
  GMARK_CSS_Property_Id id;           ///< The longhand.
  GMARK_CSS_Status status;            ///< What the read of it fails with.
  char callback[96];                  ///< As GMARK_CSSOM_Computed_Failure::callback.
} css_refused;

/// The state of a computed declaration.
typedef struct css_comp {
  const void * element;
  GMARK_CSS_Selector_List * pseudo;   ///< The pseudo-element (owned), or NULL for the element.
  bool null_obj;                      ///< `obj` is null: the pseudo-element argument was `::slotted()`, `::part()` or not a pseudo-element selector. Always empty.
  bool valid;                         ///< The declarations are those of `style` for the pair below.
  bool empty;                         ///< The first steps made the list empty.
  bool detached;                      ///< The element was released or the document was: the declarations are frozen as they were.
  uint64_t gen, tree, epoch, cepoch;  ///< The pair (and the epochs) the declarations were made for.
  uint64_t box, report;               ///< ... and the containers' epoch and the dependency report's.
  uint64_t time;                      ///< ... and the version of the animation timeline (GMARK_CSSOM_Layout_Interface::timeline_version) they were sampled at.
  char * untimed_custom;              ///< The custom properties an animation targets and was not sampled for lack of a time, each NUL-terminated, the list ended by an empty name; NULL when none.
  uint8_t * origins;                  ///< GMARK_CSSOM_Origin by property id (`norigins` entries).
  size_t norigins;
  css_refused * refused;              ///< The longhands whose resolved value could not be made (`nrefused` of them, in the block's order); NULL when none.
  size_t nrefused;
  GMARK_CSS_Computed_Style * position_style;   ///< The style the declarations were made from (one count), until `position` has been asked for; NULL after, and for empty declarations.
  char * position;                    ///< The computed `background-position` as the computed layer writes it (two offsets from the top left), made from `position_style` at the first read that asks for it; NULL where there is none (the declarations are the longhands').
  size_t position_length;
  struct GMARK_CSSOM_Decl * rec_prev, * rec_next;   ///< The declarations of one element.
  struct GMARK_CSSOM_Decl * all_prev, * all_next;   ///< Every computed declaration of the document.
  css_rec * rec;                      ///< The record of the element (while the declaration is linked in it).
} css_comp;

/**
 * An element and its inheritance ancestors with their styles, `element[0]` the element and `element[n - 1]` the root: what the container queries and units of a computation read when the cache
 * cannot be relied on to hold every ancestor (it has dropped one, or the pass makes styles that are never cached: the after-change styles). `content[i]` is the style of the `::details-content`
 * of `element[i]`, where `element[i - 1]` is in it. Each style has one count.
 */
typedef struct css_pass {
  const void * const * element;
  GMARK_CSS_Computed_Style ** style;
  GMARK_CSS_Computed_Style ** content;
  size_t n;
  size_t cursor;                      ///< Where the last lookup found its element: the next is usually the one above.
} css_pass;

/// One longhand of the registry as the resolved declarations list it, in their order (cssom_resolved.c). The registry is immutable, so the list is made once for a document.
typedef struct {
  GMARK_CSS_Property_Id id;
  uint8_t category;                   ///< css_resolved_category.
  const char * name;                  ///< The registry's.
  size_t length;
  GMARK_CSS_Value_Set * zero;         ///< The computed value of `0px` for this property, once a read has needed it (one count); NULL until then.
} css_longhand;

/// The document's session for `getComputedStyle()`.
typedef struct css_cmps {
  css_longhand * longhands;           ///< Every longhand in the order of the declarations (`nlonghands` entries); NULL until the first resolved read.
  size_t nlonghands;
  GMARK_CSS_Compute_Context * own;    ///< The context the document made for itself (with the registrations of `core->props` at the time).
  bool own_exported;                  ///< gmark_cssom_document_container_interface() handed `own` out: a conditions object may hold it, so a replacement keeps it (`retired`) until the document goes.
  struct css_retired * retired;       ///< Contexts replaced after they were handed out, with the sets they borrow, oldest first.
  size_t nretired, retired_cap;
  const GMARK_CSS_Compute_Context * ctx;   ///< The context in use: the caller's, or `own`.
  GMARK_CSS_Compute_Context * other;  ///< The context of gmark_cssom_document_root_style_at_viewport() for the size it was last asked for, or NULL. No style of the cache is made with it.
  bool elsewhere;                     ///< `ctx` is `other` for the length of that call: no read of the document may run.
  GMARK_CSS_Selector_Match_Context * match;
  GMARK_CSS_Condition_Call call;
  bool call_init;
  bool pair_valid;
  bool links_current;                 ///< The link colors of `own` are those of the tree as it is (the HTML presentational hints).
  uint64_t pgen, ptree, pepoch, pcepoch, ptime, pbox;
  uint64_t cepoch;                    ///< Advances when the compute context is replaced.
  css_rec ** buckets;
  size_t nbuckets, nrecs;
  css_rec * fifo_head, * fifo_tail;
  size_t nstyles;
  struct GMARK_CSSOM_Decl * all_head;
  const void ** released;             ///< Elements released from a callback of a read, whose records go when the outermost read ends.
  size_t nreleased, released_cap;
  uint64_t releases;                  ///< How many elements have been released (css_computed_element_released()).
  bool released_lost;                 ///< One of them could not be written down: the whole computed state goes when the read ends.
  GMARK_CSSOM_Computed_Failure failure;
  uint64_t vseq;                      ///< The last version handed out, by either kind: every new version is one more, so none is made twice (a reused element handle starts from nothing and still differs).
  bool dv_valid;                      ///< `dv_*` is the state the last gmark_cssom_document_computed_style_document_version() saw.
  uint64_t dv_version, dv_gen, dv_tree, dv_epoch, dv_cepoch, dv_time, dv_box;
  bool anim_failed;                   ///< The animation time callback of the layout failed in the style being computed (the failure note names it).
  GMARK_CSS_Selector_List * details_content;   ///< `::details-content`, parsed at the first element under a `details` (owned); NULL until then.
  css_pass * pass;                    ///< The chain of the computation in progress, or NULL: then the records alone are read.
  bool lossy;                         ///< A cached style was dropped since the cache was last emptied: a cached element's ancestors may be missing.
  /* The chain from the root to the element read last, kept beside the cache once the cache cannot be relied on to hold the ancestors of an element (`lossy`, or a chain longer than its
     bound): the next element read is usually a child or a sibling, and costs what is new below the part they share. */
  css_held * spine;                   ///< `spine[0]` is the root.
  size_t nspine, spine_cap;
  bool spine_stale;                   ///< The pair moved in a read made from a callback of another: the outer one still reads the spine, and the next outermost read drops it.
  uint64_t epoch;                     ///< Advances when what the records know of an element's ancestors (css_rec::connected, ::hidden) stops being so.
  GMARK_CSS_Condition_Call unit_call; ///< The memo of the search for the container of a unit when the conditions object cannot read styles itself (kept apart from `call`, whose answers it could not make).
  css_cq_resolver resolver;           ///< The document's answer to a `cq*` unit (css_computed_cq_begin()).
  uint64_t report_epoch;              ///< Advances when the dependency report is started: every computed declaration computes again, and is then in it.
} css_cmps;

/// A compute context that a registration change replaced after the document had handed it out, and the functions it borrows (it keeps its registrations itself).
typedef struct css_retired {
  GMARK_CSS_Compute_Context * ctx;
  GMARK_CSS_Function_Set * fns;
} css_retired;

/// The session, made on first use; NULL on memory.
css_cmps * css_cmps_get(css_core * core);

/// The computed `background-position` of a computed declaration, as the computed layer writes it (valid until the declaration is refreshed); `*text` is NULL where the declaration has none.
/// It is written at the first call, since writing it parses and few reads ask for it. GMARK_CSS_E_OOM and the statuses of writing a shorthand.
GMARK_CSS_Status css_computed_position_text(struct GMARK_CSSOM_Decl * decl, const char ** text, size_t * length);

/// The first read or a later one found the pair moved: make the declarations again. A no-op for a declaration whose state is current.
GMARK_CSS_Status css_computed_refresh(struct GMARK_CSSOM_Decl * decl);
/// The computed style of a computed declaration's element, for computedStyleMap() (cssom_computed.c): one count for the caller, NULL when the element has none.
GMARK_CSS_Status css_computed_style_for(struct GMARK_CSSOM_Decl * decl, GMARK_CSS_Computed_Style ** out);

/// A computed declaration is being freed.
void css_computed_forget(struct GMARK_CSSOM_Decl * decl);

/// The element handle is about to be freed or reused. From a callback of a read the records go when the outermost read ends (the read walks them).
void css_computed_element_released(css_core * core, const void * element);

/// The document handle was released: every style goes, every declaration is frozen, the session is torn down.
void css_computed_teardown(css_core * core);
/// The document handle is gone: tear the computed state down now, or when the read that is running (one of whose callbacks released the handle) ends.
void css_computed_teardown_soon(css_core * core);

/// The registrations of the `@property` rules of the sheets, or the functions of their `@function` rules, changed (cssom_index.c, when it builds an index): `props` and `fns` (taken; NULL for
/// none) replace `core->props` and `core->fns`. The compute context the document made with the old ones, the styles of the cache and the computed declarations read before are dropped;
/// a caller's compute context keeps its own registrations and functions.
void css_computed_properties_changed(css_core * core, GMARK_CSS_At_Property_Set * props, GMARK_CSS_Function_Set * fns);

struct GMARK_CSSOM_Transition_Tracker;
struct GMARK_CSS_Transition_Set;
struct GMARK_Anim_Css_Set;
struct GMARK_Anim_Events;
struct GMARK_Anim_Animation;

/// The CSS animations and transitions of a tracker's entries, for the world (animation/world.h): one entry for each element and pseudo-element that has been through a style change event.
typedef struct {
  const void * element;
  const char * pseudo;                          ///< The pseudo-element's name with two colons, or "".
  size_t pseudo_length;
  int pseudo_rank;                              ///< Its place among the pseudo-elements of one element (Transitions 2, "Animation composite order").
  uint64_t element_seq;                         ///< The order the tracker first saw the element in.
  const struct GMARK_CSS_Transition_Set * transitions;
  const struct GMARK_Anim_Css_Set * animations;
} css_tracker_entry_view;

size_t css_tracker_entry_count(struct GMARK_CSSOM_Transition_Tracker * tracker);
/** The entries of one element, for css_tracker_entry_at(): the index + 1 of the first (0: none) and of the one after `at`. */
size_t css_tracker_element_first(const struct GMARK_CSSOM_Transition_Tracker * tracker, const void * element);
size_t css_tracker_element_next(const struct GMARK_CSSOM_Transition_Tracker * tracker, size_t at);
bool css_tracker_entry_at(const struct GMARK_CSSOM_Transition_Tracker * tracker, size_t index, css_tracker_entry_view * out);
/// The tracker's time.
double css_tracker_time(const struct GMARK_CSSOM_Transition_Tracker * tracker);
/// The compute context the tracker's document computes styles in.
GMARK_CSS_Status css_tracker_context(struct GMARK_CSSOM_Transition_Tracker * tracker, const GMARK_CSS_Compute_Context ** ctx);
/// One animation frame of the CSS animations of the tracker at its time: the events of every element and pseudo-element, in the order of the entries (the order of the transitions' events), each with its element and
/// pseudo-element. All or nothing. The release of a retired entry waits for both this and gmark_cssom_transition_tracker_events().
GMARK_CSS_Status css_tracker_animation_events(struct GMARK_CSSOM_Transition_Tracker * tracker, struct GMARK_Anim_Events ** out);

/// The CSS animation `id` of the tracker, wherever it is: with an Animation (NULL only looks) give it that Animation to hold its timing state (gmark_anim_css_set_bind()) and say what it is the animation of. `*pseudo` is valid until the
/// tracker is updated. GMARK_ANIM_INVALID: no such animation, or it has one already.
GMARK_CSS_Status css_tracker_bind_animation(struct GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id, struct GMARK_Anim_Animation * animation, const void ** element, const char ** pseudo, size_t * pseudo_length);
/// Every record of the tracker lets go of the Animation of CSS animation `id` (the owner is about to free it).
void css_tracker_detach_animation(struct GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id);

/// The Animation of CSS animation `id` when the tracker made it (an animation on a progress-based timeline, which has one from the start) and still owns it, else NULL; and the world takes it (it is the world's to free).
struct GMARK_Anim_Animation * css_tracker_peek_animation(struct GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id);
bool css_tracker_adopt_animation(struct GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id);

/// The same for a CSS transition: bind `animation` to the running transition `id` of the tracker's sets, or with NULL only find it (its owning element and pseudo-element); a failed bind changes nothing.
/// Script replaced the effect of the Animation of CSS animation or transition `id`: the record of the tracker is told (gmark_anim_css_set_replace(), gmark_css_transition_set_replace()). `has_effect` false is a null effect.
GMARK_CSS_Status css_tracker_replace(struct GMARK_CSSOM_Transition_Tracker * tracker, bool transition, uint64_t id, bool has_effect);
GMARK_CSS_Status css_tracker_bind_transition(struct GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id, struct GMARK_Anim_Animation * animation, const void ** element, const char ** pseudo, size_t * pseudo_length);

/// Something a style is sampled from changed without the tracker being told (an Animation that holds a transition or a CSS animation was played, paused, seeked ...): the version a layout reads moves on.
void css_tracker_touch(struct GMARK_CSSOM_Transition_Tracker * tracker);

/// `effect.updateTiming()` of the CSS animation `id` wherever it is in the tracker (gmark_anim_css_set_update_timing(), whose statuses it gives; GMARK_ANIM_INVALID: no such animation).
GMARK_Anim_Status css_tracker_update_animation_timing(struct GMARK_CSSOM_Transition_Tracker * tracker, const GMARK_CSS_Registry * registry, uint64_t id, const GMARK_Anim_Optional_Timing * input, const char * easing,
    size_t easing_length);

/// A transition lets go of its Animation (the world is about to free it).
void css_tracker_detach_transition(struct GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id);

/// Whether `text` is a valid pseudo-element selector (one pseudo-element and the whole text) and, if so, its key as the tracker has it (the pseudo-element's name without colons, a new string of
/// `allocator`; `::slotted()` and `::part()` are valid selectors). `*valid` false for anything else (`*key` NULL). GMARK_CSS_OK, GMARK_CSS_E_OOM.
GMARK_CSS_Status css_pseudo_target(css_core * core, const GMARK_Allocator * allocator, const char * text, size_t length, char ** key, size_t * key_length, bool * valid);

/// The session's memory (at the last release of the core).
void css_computed_free(css_core * core);

/// How many records the cache holds (for the counters).
size_t css_computed_cached_styles(const css_core * core);

/// The document's index for the pair (cssom_index.c).
GMARK_CSS_Status css_index_current(css_core * core, const GMARK_CSS_Rule_Index ** out);

/* ---- the resolved values (cssom_resolved.c) --------------------------------------------------------------------------------------------------- */

/// Whether a read of property `id` (a longhand or a shorthand) of a computed declaration is refused: then the failure is noted for gmark_cssom_computed_failure() and the status is returned.
/// GMARK_CSS_OK for every other declaration and property.
GMARK_CSS_Status css_computed_refusal(struct GMARK_CSSOM_Decl * decl, GMARK_CSS_Property_Id id);

/// What making the resolved declarations of one element needs from the session.
typedef struct {
  css_core * core;
  css_cmps * cs;
  const void * element;
  const GMARK_CSS_Selector_List * pseudo;
  const GMARK_CSS_Rule_Index * index;                 ///< The index the styles were computed with.
  const GMARK_CSS_Computed_Style * element_style;     ///< For a pseudo-element: the style of its originating element.
} css_resolve_in;

/// Whether an ancestor of the element (or, for a pseudo-element, the originating element itself) has `display: none`: the element generates no box.
GMARK_CSS_Status css_computed_in_display_none(const css_resolve_in * in, bool * yes);

/// The style of the parent of the element a block is made for (the originating element, for a pseudo-element): `*out` has one count of the caller's, and is NULL at the root.
GMARK_CSS_Status css_computed_parent_style(const css_resolve_in * in, GMARK_CSS_Computed_Style ** out);

/// The list of longhands css_resolved_build() keeps in the session, freed with it.
void css_resolved_forget_longhands(css_core * core, css_cmps * cs);

/// Make the block of the resolved values of a style: every supported longhand in lexicographic order, then the custom properties. `*origins` is an array indexed by property id.
GMARK_CSS_Status css_resolved_build(const css_resolve_in * in, const GMARK_CSS_Computed_Style * style, GMARK_CSS_Declaration_Block ** block, uint8_t ** origins, size_t * norigins,
    char ** untimed_custom, css_refused ** refused, size_t * nrefused);

/// Note why a read failed (for gmark_cssom_computed_failure()).
void css_computed_note_failure(css_core * core, GMARK_CSS_Status status, const char * callback, size_t callback_length, GMARK_CSS_Property_Id property);

/// Make the document the one that answers `cq*` units on this thread; give the result to css_cq_resolver_set() when the computation is done.
const css_cq_resolver * css_computed_cq_begin(css_core * core);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSSOM_COMPUTED_INTERNAL_H
