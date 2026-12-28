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
 * @brief `getComputedStyle()` and resolved values (CSS Object Model, "Extensions to the Window Interface" and "Resolved Values").
 *
 * gmark_cssom_computed_style() returns the **live, read-only** `CSSStyleDeclaration` that `getComputedStyle(element, pseudo)` returns (css_cssom_decl.h: owner COMPUTED;
 * every mutator is GMARK_CSS_E_NO_MODIFICATION and the `cssText` getter is the empty string, as the served text says: "If the computed flag is set, then return the empty string").
 *
 * ## When the declaration is empty
 *
 * Served step 5: the declarations are those of the resolved values "If obj is not null, and elt is connected, part of the flat tree, and its shadow-including root has a browsing
 * context which either doesn't have a browsing context container, or whose browsing context container is being rendered"; otherwise `decls` stays the empty list. Here the three
 * facts are the bits of GMARK_CSSOM_Config::element_state (absent: all true) and the layout interface's `is_rendered` (absent: rendered). A `display: none` element is connected and
 * in the tree, so it has its values. A pseudo-element argument is a string that starts with a colon and parses as a pseudo-element selector; anything else is read as "no
 * pseudo-element", and a `::slotted()` or `::part()` argument makes `obj` null, which is the empty declaration. So does a pseudo-element of a pseudo-element: CSSOM parses one
 * `<pseudo-element-selector>`.
 *
 * **Pseudo-elements of pseudo-elements.** The functions that answer with a style object or a version, and the transition tracker, are not CSSOM's and take a chain as a selector writes
 * it: `::before::marker` and `::after::marker` (CSS Pseudo-Elements 4), and the others the selector grammar admits (`::column::scroll-marker`, `::picker(select)::before`, ...), up to four
 * long, with no `::slotted()` or `::part()` in it. The style of a chain inherits from the style of the chain without its last pseudo-element, which is made the same way from the element's.
 * Being a style, it does not say that the pseudo-element exists: a caller that builds boxes asks first whether the one it is on is generated (`content` of a `::before`), and a `::marker` on
 * one that is not a list item has `content: none`. The layout interface's callbacks are given the chain as a selector list whose one compound has a pseudo-element selector for each link.
 *
 * ## What it holds
 *
 * Every supported longhand in lexicographic order, then the element's custom properties whose computed value is not the guaranteed-invalid value, also in lexicographic order. Each
 * value is the property's **resolved value** (tools/css/resolved_value.tsv): the computed value, except for the properties whose category (CSSOM section 9) says the used value: the
 * colors (`currentcolor` replaced by the element's `color`), and the sizes, margins, paddings, insets, `line-height` and a few others, which are layout's (GMARK_CSSOM_Layout_Interface).
 * A shorthand reads from the resolved longhands (gmark_css_block_shorthand_value()); `getPropertyPriority` is always empty.
 *
 * A property whose resolved value cannot be made (the layout's `used_value` fails for it) is refused alone: the declaration still lists it and every other property reads; a read of
 * it, or of a shorthand that holds it, fails with the status the layout gave (GMARK_CSSOM_Layout_Interface::used_value).
 *
 * ## Live
 *
 * It is live in the way the platform means: every call checks the document's generation and the caller's tree version against those it last read for, and reads again when either
 * moved; it is a pure function of the document and the tree, so two reads at one state are byte-identical. A document with neither a tree version hook nor a notification disables
 * the caching across calls: each call computes its chain again (gmark_cssom_document_counters(): `computed_computes`).
 *
 * `:visited` matches nothing a program asks here: the styles these calls give are those of unvisited links. With a history (gmark_css_markup_adapter_new()'s `visited` option) a style also
 * carries the one it is drawn with (gmark_css_computed_painted()), which is for a painter and not for script.
 *
 * ## Container query lengths
 *
 * `cqw`, `cqh`, `cqi`, `cqb`, `cqmin` and `cqmax` in a style the document computes are answered in one of two ways, and the library has no size of its own in either. `cqi` and `cqb` are the inline
 * and block axes of the element itself (GMARK_CSS_Container_Axis), so the container that answers them is the nearest one that accepts size queries on that physical axis, which may not be
 * the one whose own inline axis it is.
 *
 * **The caller's `container_size` wins.** If the environment the document computes in has a GMARK_CSS_Environment::container_size callback (GMARK_CSSOM_Config::environment, or the environment of a
 * compute context the caller supplies), it answers every `cq*` unit and the document is not consulted: `found` true with the size of the query container of that element on that axis, `found`
 * false for "no eligible query container", which is the small viewport, or a status that is not GMARK_CSS_OK, which fails the computation. The caller then finds the container itself, or
 * through gmark_css_container_environment_size().
 *
 * **Otherwise the document answers**, from what the caller gave for container queries. It finds the query container of each axis as Conditional 5 says ("the nearest ancestor container that accepts
 * container size queries on that axis"; for a pseudo-element the originating element is one, except `::scroll-marker-group` and `::scroll-button()`), reading `container-type` from the styles it
 * computes, and asks the `content_box` callback of the conditions object it evaluates with (GMARK_CSS_Conditions_Options::container) for that container's size: the same call that answers an
 * `@container (width > ...)` condition.
 * - With a `box_contains` callback (GMARK_CSS_Container_Interface, "The box tree"), a container whose box does not contain the element's boxes is passed over the same way, for `@container` size
 *   queries too.
 * - A container `content_box` returns `false` for has no principal box (`display: contents`, an inline box, a table row): it accepts no size queries, so the search goes on above it, as both
 *   browsers do. (An `@container` condition that selects it is unknown.)
 * - No eligible container: the small viewport of the environment, for that axis.
 * - An eligible container and **no `content_box` callback** (a caller with no layout): the read is GMARK_CSS_E_UNSUPPORTED naming `container.size`. Nothing is guessed. A color whose channel uses
 *   such a unit stays as written.
 *
 * So a caller with no layout at all gets the small viewport where no element is a size container, and GMARK_CSS_E_UNSUPPORTED where one is.
 *
 * A style that read a container is kept like any other: tell the document with gmark_cssom_document_containers_changed() when a box changes. Which elements read which container is
 * gmark_cssom_document_track_container_reads().
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_CSSOM_COMPUTED_H
#define GHOTI_IO_GMARK_CSS_CSS_CSSOM_COMPUTED_H

#include <ghoti.io/markup/css/css_atrule_set.h>
#include <ghoti.io/markup/css/css_counter_style.h>
#include <ghoti.io/markup/css/css_cssom_core.h>
#include <ghoti.io/markup/css/css_custom_function.h>
#include <ghoti.io/markup/css/css_cssom_decl.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Where the resolved value of a property came from (gmark_cssom_computed_origin()). */
typedef enum {
  GMARK_CSSOM_ORIGIN_COMPUTED = 0,   ///< The computed value: the property's category says so, or its used value does not apply (the layout said so, or `display` is `none` or `contents`).
  GMARK_CSSOM_ORIGIN_USED,           ///< The used value: from the layout interface, or made here by the property's rule (a color with `currentcolor` replaced, an `auto` that resolves to zero).
  GMARK_CSSOM_ORIGIN_ABSENT_LAYOUT,  ///< The category asks for the used value, layout was not asked (no `used_value` callback) and the computed value stands in.
  GMARK_CSSOM_ORIGIN_ABSENT_TIMELINE ///< An animation of the element targets the property and the layout gave it no time (no `animation_time` callback, or `*known` false): the underlying value stands in.
} GMARK_CSSOM_Origin;

/**
 * @brief `getComputedStyle(element, pseudo)`.
 *
 * @param document The document. Not NULL.
 * @param element The caller's element handle (the element interface knows it). Not NULL.
 * @param pseudo NULL or empty for the element; else a pseudo-element selector as a string (`::before`, `:after`). Not copied beyond the call.
 * @param pseudo_length Its length.
 * @param out Receives a new declaration (a new object each call, as `[NewObject]` says) with one external reference; written only on success. Not NULL.
 * @return GMARK_CSS_OK (also for an element that is not rendered: the declaration is empty); GMARK_CSS_E_INVALID (a NULL argument); GMARK_CSS_E_UNSUPPORTED (the document has no element
 *   interface); GMARK_CSS_E_OOM; GMARK_CSS_E_LIMIT_CSSOM. Computing happens on the first read, whose statuses are those of the read (gmark_cssom_decl_length() and the others): GMARK_CSS_E_UNSUPPORTED
 *   when a callback of the element interface or the layout was needed and absent or failed that way (gmark_cssom_computed_failure() names it), and the limits of the computed layer.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_computed_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GMARK_CSSOM_Decl ** out);

/**
 * @brief Whether the declaration is empty because of the first steps (the element is not connected, not in the flat tree, not rendered, or the pseudo-element is `::slotted()` or `::part()` or not one).
 * @param decl A computed declaration. Not NULL.
 * @param empty Receives the answer. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a declaration that is not a computed one); the statuses of a read.
 */
/**
 * @brief The *after-change style* of an element or one of its pseudo-elements (CSS Transitions 1, "Starting of transitions"): its computed style as of now, computed **without** transitions
 * and inheriting from the after-change style of its parent, for gmark_css_transitions_update().
 *
 * The chain from the root is computed again for every call and nothing is kept (the cache holds the styles a read shows, transitions included). The animations are sampled as the layout
 * interface gives them.
 *
 * @param document The document. @param element The element (the tree's own handle). @param pseudo The pseudo-element (`"::marker"`, or a chain such as `"::before::marker"`), or NULL.
 * @param pseudo_length Its length. @param out Receives a style the caller releases with gmark_css_computed_free(); NULL (with GMARK_CSS_OK) when `pseudo` is not a pseudo-element selector or the
 * element is not rendered, the cases in which `getComputedStyle()` answers an empty declaration. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_UNSUPPORTED (the document has no element interface); GMARK_CSS_E_OOM; any status the tree's callbacks fail with.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_after_change_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    GMARK_CSS_Computed_Style ** out);

/**
 * @brief The computed style of the root element as another viewport would give it, and the compute context that made it, without touching the document's own styles.
 *
 * It is for the page rules of a paged document. A page context inherits from the root element (CSS Paged Media 3), and its margins and size decide the page area that the viewport units
 * of the content are relative to, so the units of the page context and of what it inherits cannot be relative to that area: the caller gives the size they are relative to, and
 * computes the declarations of the page rules in `context` (gmark_css_style_compute()) with `out` for the parent.
 *
 * The style is computed at each call; the context is made once for a size and kept for the size asked for last.
 *
 * @param document The document, with an element interface.
 * @param root The root element. An element with a parent is GMARK_CSS_E_INVALID.
 * @param viewport The size, in CSS pixels, of all three viewports.
 * @param out Receives the style, the caller's until gmark_css_computed_free(); NULL when the element has none.
 * @param context Receives the context, or NULL where `out` is NULL. Borrowed: until the next call with another size, a change of the document's `@property` or `@function` rules,
 *   gmark_cssom_document_set_compute_context(), or the end of the document.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_UNSUPPORTED with no element interface, or when the document computes in a context the caller supplied whose viewports
 *   are not all this size; the statuses of gmark_cssom_document_computed_style(). A callback that reads a style of the document during the call is answered GMARK_CSS_E_REENTRANT.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_root_style_at_viewport(GMARK_CSSOM_Document * document, const void * root, const GMARK_CSS_Size * viewport, GMARK_CSS_Computed_Style ** out,
    const GMARK_CSS_Compute_Context ** context);

/**
 * @brief The style a pseudo-element would have if it were also in the states `state`: the style gmark_cssom_document_computed_style() gives, with these GMARK_CSS_STATE_* bits (css_element.h)
 * added to what the element interface's `pseudo_state` answers for it.
 *
 * For boxes that one pseudo-element selector stands for and that differ in state, which `pseudo_state`, given only the selector, cannot tell apart: the `::column::scroll-marker`s of a
 * multi-column container, one of which is `:target-current` (CSS Overflow 5). The style is made anew at each call and not kept, and gmark_cssom_document_computed_style_version() does not
 * see it. Release it with gmark_css_computed_free().
 *
 * @return As gmark_cssom_document_computed_style(); GMARK_CSS_E_INVALID also for no pseudo-element or a highlight pseudo-element.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_computed_style_in_state(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, uint64_t state,
    GMARK_CSS_Computed_Style ** out);

/**
 * @brief The computed style of an element or one of its pseudo-elements as the document's style cache holds it: the style a read of getComputedStyle() shows (gmark_cssom_computed_style()), with the
 * running transitions and animations the layout interface gives, as a style object and not as a declaration.
 *
 * **Cost.** The cache is filled from the root down: a read of an element finds the nearest cached ancestor, computes the styles below it down to the element and caches each. A walk of the tree
 * parent first therefore costs O(1) amortised for each element (each style is computed once and the read of its parent is a hit), and the first read of an element nothing above it was read for costs
 * the depth of the element. A read after the cache was dropped (see below) starts again. The style of a highlight pseudo-element (`::selection`, `::highlight()`, ...) inherits from the
 * same highlight of the parent element, and is kept with the element's style, so a walk of the tree costs one cascade of it for each element too. The style of any other pseudo-element is made from the style of its element, which is cached;
 * a chain costs a cascade for each of its links.
 *
 * **The cache bound.** The cache holds at most GMARK_CSSOM_Config::max_cached_styles styles (default 65,536) and drops the one cached first when it is full (first in, first out: what it holds is a
 * function of the sequence of reads and never of a clock). The answer never depends on the cache; the cost does. Once a style has been dropped, or a chain is longer than the bound, the document
 * also keeps the styles of the element read last and of its ancestors (as many as the element is deep, beyond the bound and not counted in `cached_styles`), so that a walk in tree order still
 * computes each element once; an order that returns to a subtree whose styles were dropped computes them again, so size the bound to the tree where the order is another. The cache is
 * dropped whole whenever the document, the tree or the compute context moves, and after gmark_cssom_document_containers_changed()
 * (gmark_cssom_document_computed_style_document_version() says when). The ancestors of the element being computed are never dropped under it, so that they are still the query containers of what
 * is inside them.
 *
 * **Lifetime.** The style is the caller's until gmark_css_computed_free(). It stays readable after the cache drops it, after the document's compute context is replaced (a change of its
 * `@property` or `@function` rules, gmark_cssom_document_set_compute_context() for a context the document made) and after the document is released; it is then the style of a state that is
 * gone. The registry must still outlive it, and so must what a compute context of the caller's borrows.
 *
 * @param document The document. @param element The element (the tree's own handle). @param pseudo The pseudo-element (`"::marker"`, or a chain such as `"::before::marker"`), or NULL.
 * @param pseudo_length Its length. @param out Receives a retained style the caller releases with gmark_css_computed_free(); NULL (with GMARK_CSS_OK) when `pseudo` is not a pseudo-element selector
 * (or is `::slotted()` or `::part()`) or the element is not rendered, exactly as for gmark_cssom_document_after_change_style(). Not NULL; written only on success.
 * @return The statuses of gmark_cssom_document_after_change_style(): GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_UNSUPPORTED (the document has no element interface); GMARK_CSS_E_OOM; any
 *   status the tree's callbacks fail with; the limits of the computed layer.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_computed_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GMARK_CSS_Computed_Style ** out);

/**
 * @brief The computed style of an element or pseudo-element made from parents the caller gives: for a box tree in which something does not inherit from its parent in the element tree, which
 * only a layout knows.
 *
 * **What is given.**
 * - `parent`: the style the result is made from *in place of* the one the document would take (the element's inheritance parent, or `::details-content` of it; for a pseudo-element its
 *   originating element; for a chain such as `::before::marker` the pseudo-element before the last). Everything is inherited from it, custom properties included. NULL: the document's own.
 *   Its use is a box that sits inside another box than the element tree says: CSS Pseudo-Elements 4 wraps `::first-letter` "immediately around the first-letter text it represents, even if
 *   that text is in a descendant", so `p::first-letter` whose letter is in a `span` is `element` p, `pseudo` `"::first-letter"` and `parent` the style of the span; and the `::first-line`
 *   and `::first-letter` of an ancestor block are boxes inside the descendant whose text they wrap (below).
 * - `first_line_parent`: what the result inherits from on a first formatted line (GMARK_CSS_Style_Options::first_line_parent, css_style.h, which has the rule): every inherited property
 *   but `writing-mode`, `direction` and `text-orientation` is inherited from it, and everything else from `parent`. NULL: the box is not on a first line.
 *
 * **The styles of a first line.** Let `B` be the block container the line box is in (the innermost block whose first formatted line it is) and `S` its style,
 * gmark_cssom_document_computed_style(document, B, NULL). The blocks whose `::first-line` is on the line are `A1` (the outermost), ..., `An` = `B`. CSS Pseudo-Elements 4 nests these
 * pseudo-elements "in the same order as their originating elements", *inside* `B`, with the line's "inline-level contents ... including its root inline box fragment ... within the
 * innermost": its example is `<P><DIV::first-line><P::first-line>`. So the box tree on the line is `B`, then `A1::first-line`, ..., then `B::first-line`, and each is computed in that
 * order, outermost first, with `B`'s style as the non-pseudo parent:
 * - `L1`: `element` A1, `pseudo` `"::first-line"`, `parent` **S**, `first_line_parent` NULL;
 * - `Lk`, for each further block up to `B`: `element` Ak, `pseudo` `"::first-line"`, `parent` **S**, `first_line_parent` L(k-1). (`parent` may be NULL for `B` itself.)
 *
 * `Ln` is the style of the root inline box on the line. With one block (`n` = 1) it is gmark_cssom_document_computed_style(document, B, "::first-line"). With more, an ancestor's style read
 * without `parent` = `S` is wrong: it takes what its rules do not set from the ancestor, where the line takes it from `B` (and from the boxes between them). An ancestor with no
 * `::first-line` rules may be left out of the list, which changes nothing; `B` is always computed. The properties that are not inherited (`background-color`, `opacity`,
 * `text-decoration-line`) are each box's own, so `L1`, ..., `Ln` are all boxes to be painted, not only `Ln`.
 *
 * A child `C` of `B` that is on the line, an element or a pseudo-element (`::before`), is this function with `first_line_parent` = `Ln`; a child of `C` on the line is it again with the style
 * just made for `C`; and so on. The parts of a box that are not on the first line have the style of gmark_cssom_document_computed_style().
 *
 * **The styles of a first letter.** `T` is the box the letter's text is in (`B`, a descendant of it, or a pseudo-element), `S_T` its style off the line and `T_line` its style on the line
 * (`Ln` when `T` is `B`; NULL when no `::first-line` applies to the line). The `::first-letter`s of the blocks `A1`, ..., `An` that share the letter nest the same way, around the text and so
 * inside `T` and every `::first-line`:
 * - `F1`: `element` A1, `pseudo` `"::first-letter"`, `parent` S_T, `first_line_parent` T_line;
 * - `Fk`: `element` Ak, `pseudo` `"::first-letter"`, `parent` **F(k-1)**, `first_line_parent` NULL (the line is already in `F(k-1)`, and a `first_line_parent` here would take its place).
 *
 * `Fn` is the style of the letter.
 *
 * **The result** has the cascade of the element or pseudo-element as it always is: its own declarations win, the values of its running animations and transitions are in it (sampled as for a
 * read, with keyframes computed against the given parents), and a font metric that had to be assumed is marked (gmark_css_computed_assumed()), marks of the given styles included. Computing
 * it starts, changes and ends no transition: transitions are the tracker's, which sees the styles of gmark_cssom_document_computed_style(). Container queries and units are answered from the
 * element tree, as for a read: the given parents are not query containers. getComputedStyle() does not show these styles.
 *
 * **Caching, versions, invalidation.** The document does not cache the result and holds no version of it: each call runs a cascade (the document's own parent, when it is used, comes from
 * the cache). The result is a function of the state that gmark_cssom_document_computed_style_document_version() counts, the element, the pseudo-element and the *values* of the given
 * styles, so a caller may keep it for as long as that number stands and it passes the same styles; when the number has moved, the given styles and the result are made again.
 * gmark_cssom_document_computed_style_version() of the element does not say whether this style changed: two declarations that give the element the same value can give a different one here.
 *
 * @param document The document. @param element The element. @param pseudo The pseudo-element or chain, or NULL. Not a highlight pseudo-element, which inherits down a chain of its own.
 * @param pseudo_length Its length.
 * @param parent A style made by the document's compute context, or NULL. Not kept; the caller still owns it.
 * @param first_line_parent The same.
 * @param out As for gmark_cssom_document_computed_style(). With both parents NULL the call is that function.
 * @return As gmark_cssom_document_computed_style(). GMARK_CSS_E_INVALID also: a highlight pseudo-element; a parent given for the root element itself (not for its pseudo-elements); a style of
 * another compute context, which a style read before the document's `@property` or `@function` rules changed is (read it again).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_computed_style_with_parents(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * first_line_parent, GMARK_CSS_Computed_Style ** out);

/**
 * @brief gmark_cssom_document_computed_style_with_parents() for an element, a pseudo-element or a fragment box that lives in fragment boxes: what a layout asks for the contents of an element
 * with `continue: fragments` (Overflow 5, "Fragment overflow").
 *
 * The boxes of such an element are made from its style and the `::nth-fragment()` rules: the `n`th is this function (or gmark_cssom_document_computed_style()) with `pseudo` `"::nth-fragment(n)"`,
 * whose `parent`, if one is given, is what the *element* inherits from, and not the element. A fragment box whose `continue` is not `fragments` is the last one, and one whose `display` is `none`
 * is not generated and is counted all the same. What is in a box "must inherit from the fragment box's style (i.e., the pseudo-element style) rather than directly from the element", so the style of a child in
 * the `n`th box has `parent` that style; and rules with `::nth-fragment()` before their subject (`.a::nth-fragment(1) :link`) apply to it for the box it is in, which `places` names. A part of
 * an element in another box is another call, with another style.
 *
 * @param document The document. @param element The element. @param pseudo The pseudo-element, a chain, a fragment box, or NULL. @param pseudo_length Its length.
 * @param places The fragment boxes the styled part is in, one for each element above it that has them (gmark_css_selector_match_set_fragments()). Not kept. NULL with a count of 0: none.
 * @param place_count Their number.
 * @param parent As there. @param first_line_parent As there.
 * @param out As there.
 * @return As there; GMARK_CSS_E_INVALID also for a place with no element or an index of 0.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_computed_style_in_fragments(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    const GMARK_CSS_Fragment_Place * places, size_t place_count, const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * first_line_parent, GMARK_CSS_Computed_Style ** out);

/**
 * @brief The style that declarations of the caller's give a box inside the box of an element, with the document's answers to the container query lengths: for a value that is written in no
 * declaration of the element, such as a length in an attribute of MathML (`<mspace width="10cqw">`), and for an anonymous box.
 *
 * It is gmark_css_compute_style() (css_computed.h) in the document's compute context, and one thing more: a `cqw`, `cqh`, `cqi`, `cqb`, `cqmin` or `cqmax` in the block is answered as in a
 * declaration of `element` ("Container query lengths" above). gmark_css_compute_style() itself has no document to ask, and fails for such a unit with GMARK_CSS_E_UNSUPPORTED where the
 * environment has no `container_size`.
 *
 * **What the result is.** The declarations of `block` and no others: no rule, no `style` attribute, no animation and no transition of the element is in it. What they do not set is inherited
 * from `parent` or initial. So `em` in a property that is not font-affecting is the font size of `parent`, a percentage is what the property makes of it, and
 * gmark_css_computed_effective_zoom() is `parent`'s, times the `zoom` of the block. To read one length, declare it for a property whose grammar is the one wanted and that is not inherited (`offset-distance` for
 * `<length-percentage>`), and read that property of the result.
 *
 * **Whose containers.** `element` is the one querying: its ancestors in the element tree are the candidates, it is not one itself, and the report of
 * gmark_cssom_document_track_container_reads() has the read as a line of it. `cqi` and `cqb` are the axes of the result's own writing mode, which is `parent`'s unless the block sets it.
 *
 * **Caching, versions, invalidation.** As for gmark_cssom_document_computed_style_with_parents(): nothing is cached but the element's and its ancestors' own styles, and the result stands for as
 * long as gmark_cssom_document_computed_style_document_version() does and the block and the values of `parent` are the same. That number moves with
 * gmark_cssom_document_containers_changed(), after which a unit is asked again.
 *
 * @param document The document.
 * @param element The element. Not NULL.
 * @param block The declarations, in ascending priority, made with the registry of the document (gmark_css_block_new()). Not NULL. Not kept.
 * @param parent A style made by the document's compute context, or NULL for the element's own (gmark_cssom_document_computed_style()). Not kept; the caller still owns it.
 * @param out Receives a style the caller releases with gmark_css_computed_free(); NULL (with GMARK_CSS_OK) when the element is not rendered, whatever `parent` is. Not NULL; written only on success.
 * @return The statuses of gmark_cssom_document_computed_style() and of gmark_css_compute_style(); gmark_cssom_computed_failure() names what a failed one was missing. GMARK_CSS_E_INVALID: a
 *   NULL argument, a block of another registry, a style of another compute context (which a style read before the document's `@property` or `@function` rules changed is).
 *   GMARK_CSS_E_UNSUPPORTED naming `container.size`: a container answers the unit and the document has no `content_box` callback.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_block_style(GMARK_CSSOM_Document * document, const void * element, const GMARK_CSS_Declaration_Block * block,
    const GMARK_CSS_Computed_Style * parent, GMARK_CSS_Computed_Style ** out);

/** @brief No entry of `position-try-fallbacks`: the base style (gmark_cssom_document_position_option_style()), or no option recorded (gmark_cssom_document_set_position_option()). */
#define GMARK_CSS_POSITION_OPTION_NONE SIZE_MAX

/**
 * @brief The computed style of an element or pseudo-element with one option of its `position-try-fallbacks` applied (Anchor Positioning 1, "Applying Position Fallback"): what a layout lays the
 * positioned box out with while it chooses among the options.
 *
 * The option is the `index`th of the computed value of `position-try-fallbacks` of gmark_cssom_document_computed_style() (gmark_css_computed_position_option_count() says how many there are;
 * the box's *base style* is that function's result while no option is recorded, which is the first entry of the position options list and is not one of these). A `@position-try` name is looked up in the tree scope of
 * the declaration of `position-try-fallbacks`; try tactics and `position-area` are applied as GMARK_CSS_Position_Option says. Everything else is the element's as for that function: its parents,
 * its animations and transitions (they win over the option), and the size queries it reads are reported like any other.
 *
 * The result is not cached and does not replace the element's style: getComputedStyle() and the transitions see the option recorded with gmark_cssom_document_set_position_option(), and the
 * base style while there is none. An option recorded for the element takes no part here. The accepted properties are not inherited, so a descendant needs
 * this style as its parent only where it says `inherit` (gmark_cssom_document_computed_style_with_parents()).
 *
 * @param document The document. @param element The element. @param pseudo The pseudo-element or chain, or NULL (not a highlight pseudo-element). @param pseudo_length Its length.
 * @param index Which entry, from 0, or GMARK_CSS_POSITION_OPTION_NONE for the base style.
 * @param containing_flow The flow of the box's containing block, or NULL for `horizontal-tb`, `ltr`: the directions of `flip-block`, `flip-inline` and `flip-start`.
 * @param out Receives a style the caller releases with gmark_css_computed_free(); NULL (with GMARK_CSS_OK) when the entry is no option (a name with no `@position-try` rule has "no effect"),
 *   or when gmark_cssom_document_computed_style() would give NULL. Not NULL; written only on success.
 * @return As gmark_cssom_document_computed_style(); GMARK_CSS_E_INVALID also: an index that is not below the count, a highlight pseudo-element.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_position_option_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, size_t index,
    const GMARK_CSS_Flow * containing_flow, GMARK_CSS_Computed_Style ** out);

/**
 * @brief Record the position option a layout settled on for a positioned box, or take it back: from here on the element's computed style is the one with that option applied, in the position
 * fallback origin (Anchor Positioning 1, "Applying Position Fallback": the option affects computed values and can trigger transitions).
 *
 * That is the style of gmark_cssom_document_computed_style() and getComputedStyle(), the one descendants inherit from, the after-change style the transitions are made of
 * (gmark_cssom_transition_tracker_flush()) and the styles of the animations' underlying values. The option is remembered as the entry of `position-try-fallbacks` it is now, and is applied
 * while the entry at `index` still says the same, its `@position-try` rule exists and the box is absolutely positioned: a change of the rule's declarations or of the base style shows in the
 * next read, and no other entry is ever applied in its place.
 *
 * **When to call it.** The specification records the *last successful position option* "at the time that ResizeObserver events are determined and delivered": call it there, not while a layout
 * is choosing (gmark_cssom_document_position_option_style() is for that and changes nothing). A call that records what is recorded already changes nothing. A call that changes it is a change
 * of the document's styles, as gmark_cssom_document_containers_changed() is. The record stays until it is replaced or taken back, or the element is released.
 *
 * @param document The document. @param element The element. @param pseudo The pseudo-element or chain, or NULL (not a highlight pseudo-element). @param pseudo_length Its length.
 * @param index Which entry, from 0, or GMARK_CSS_POSITION_OPTION_NONE to take the record back.
 * @param containing_flow The flow of the box's containing block, or NULL for `horizontal-tb`, `ltr`.
 * @return GMARK_CSS_OK (also for an element with no box of its own, one that is not rendered or has `display: none` or `contents`: it keeps no record); GMARK_CSS_E_INVALID: an index that is not below the count, a highlight pseudo-element, or a call made
 *   from a callback of a read of the document; GMARK_CSS_E_UNSUPPORTED, GMARK_CSS_E_OOM and the statuses of the tree's callbacks.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_set_position_option(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, size_t index,
    const GMARK_CSS_Flow * containing_flow);

/**
 * @brief The position option recorded for an element or pseudo-element, and whether there has been a *fallback-sensitive change* since it was recorded.
 *
 * "At the time that ResizeObserver events are determined and delivered" a box with a last successful option has it removed "if any fallback-sensitive changes have occurred" (Anchor
 * Positioning 1, "Recording the last successful position option"), and determines its fallback styles again. `*changed` says whether one has, of those a style shows: the base style's value of
 * 'position', of a longhand of 'position-try' or of an accepted '@position-try' property (compared without animations and transitions), a '@position-try' rule it names, or the box being gone.
 * A change of the containing block is the caller's to see.
 *
 * @param document The document. @param element The element. @param pseudo The pseudo-element or chain, or NULL. @param pseudo_length Its length.
 * @param index Receives the recorded entry, or GMARK_CSS_POSITION_OPTION_NONE. Not NULL.
 * @param changed Receives the answer (false with no record), or NULL to leave it out, which makes the call read no style.
 * @return As gmark_cssom_document_computed_style().
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_position_option(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, size_t * index, bool * changed);

/**
 * @brief A number that is different whenever anything a computed style is made from may have moved, and the same while nothing has: the cache's own state (the document's generation, the tree's version, the
 * epoch of the `tree_changed` calls and of the `containers_changed` calls, the compute context and the animation timeline's version).
 *
 * It changes exactly when that state does, and only then. It is one more than some earlier value of the same document, never repeated, and not zero. If the document cannot know when its tree changes (no
 * tree version callback, no `tree_changed` calls, and GMARK_CSSOM_Config::computed_trust_tree_changed unset), the cache is never trusted and every call returns a new number. It says nothing about which
 * element changed: for that, gmark_cssom_document_computed_style_version(). Reading styles does not move it, and neither does a read of the after-change style, which drops the cache without anything
 * a style is made from having moved.
 *
 * @param document The document. @param out Receives the number. Not NULL; written only on success.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_UNSUPPORTED (no element interface); GMARK_CSS_E_OOM; any status the tree's callbacks fail with.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_computed_style_document_version(GMARK_CSSOM_Document * document, uint64_t * out);

/**
 * @brief The version of the *value* of the computed style of an element or one of its pseudo-elements (each pseudo-element has its own): it changes if and only if the style's value, or what the value rests on, changes.
 *
 * "The value" is what gmark_css_computed_dump() writes: every property's computed value and every custom property, in a canonical order, and not which declaration it came from. Beside it, and under the same version, are the
 * style's marks of assumed font metrics (gmark_css_computed_assumed(), css_computed.h): a value that stays the same and now rests on an assumption, or no longer does, has a new version, so that what a caller
 * decided about a version holds for as long as the version does. For a style with no mark the version moves with the value alone. The first call for an
 * element gives it a version; a call after anything moved (the tree, the sheets, the cache dropping or evicting the style) recomputes the style and gives the same version if the recomputed style has the
 * same value, and a new one if it does not. So an invalidation that changes nothing for this element (a change to a sibling, a rebuilt cache, an eviction followed by a recompute) leaves it alone, and a
 * change to the element, or to something it inherits, always moves it. Versions are never repeated for the document, so a version seen for one element or handle is never the version of another value later.
 *
 * **How it is decided.** The version stands for a hash of the value, held for each element and pseudo-element a version was asked for (32 bytes, kept until the
 * element handle is released or the document is) and compared at the first call after anything a style is made from may have moved; until then a call gives the version found, and makes no style. The cache does not hold it, so an eviction does not forget it: a style evicted and made again with the same value has the same
 * version. Styles share most of their values (the initial ones, and those inherited), so a value is hashed once, with SHA-256 (the security library's), and keeps its digest; a style's hash is made from
 * the digests of its values in the order of their names, those of its custom properties, and the marks. A sequence of digests is eight sums modulo 2^31 - 1, weighted by the powers of a number the
 * system's generator gives once in a process and nothing gives out.
 *
 * A hash is not a proof of equality. Two different sequences of n values have one hash with a probability below (n / 2^31)^8, over the draw of that number: under 2^-170 for the properties of the
 * registry, under 2^-128 for 32,000 custom properties. That holds for sequences chosen by the author of a page too, who does not know the number and cannot search for a collision of the sums; what can be
 * searched for is two values with one digest, a collision of 248 bits of SHA-256 (some 2^124 steps).
 *
 * The cost of a call is a read of the style (gmark_cssom_document_computed_style(): O(1) amortised in a
 * parent-first walk, subject to the cache bound explained there), a few steps for each property of the registry, and the values that have not been digested: those the element declares or computes anew, and for
 * a custom property the logarithm of the number it has. It does not grow with what the element inherits.
 *
 * Version 0 means no style (the element is not rendered, or `pseudo` is not a pseudo-element selector): the call succeeds, and what was held for the element is dropped, so an element that is rendered again
 * has a new version even if its style is the one it had.
 *
 * @param document The document. @param element The element. @param pseudo The pseudo-element, or NULL. @param pseudo_length Its length.
 * @param out Receives the version. Not NULL; written only on success.
 * @return The statuses of gmark_cssom_document_computed_style(), and GMARK_CSS_E_INTERNAL when the style could not be hashed (the system gave no random number).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_computed_style_version(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, uint64_t * out);

/**
 * @brief Whether anything gives a pseudo-element of an element a value of its own: a declaration of a rule of any origin, a script animation, or a transition.
 *
 * False means that the style of the pseudo-element (gmark_cssom_document_computed_style()) is only what it inherits and the initial values, which a caller can often act on without that style: a `::before` or
 * `::after` whose `content` is `normal` (which computes to `none` there) generates no box, whatever it inherits, and a `::first-line` or `::first-letter` that nothing declares for changes nothing. No style of the pseudo-element is made
 * and none is hashed, so for the many elements with no such rule the question costs the tests of the selectors that could match.
 *
 * What counts is what a style is made from: the matching rules of every sheet that takes part (the user-agent, user and author sheets, those of a shadow tree with `:host`, `::slotted()` and `::part()`, those in
 * `@scope`, `@layer` and nested rules, and those of the `@media`, `@supports` and `@container` rules that hold; not those of `@starting-style`), the effects of script animations on the pseudo-element, and the
 * transitions the layout interface gives for it. An animation of a `@keyframes` rule needs an `animation-name`, which is a declaration, as a `content` that names a counter style is. True does not say that a value
 * differs: a rule may declare what the initial value is, or only properties that do not apply to the pseudo-element; a rule with an empty block declares nothing. A `::nth-fragment()` box is styled as its element
 * is, and the answer for it is true.
 *
 * The container queries the answer rests on are in the report of container reads (gmark_cssom_document_track_container_reads()) under the pseudo-element, as those of its style are. For `::before`, `::after`,
 * `::first-line` and `::first-letter` the answer is kept with the element until anything a style is made from may have moved.
 *
 * @param document The document. @param element The element. @param pseudo The pseudo-element, as for gmark_cssom_document_computed_style(). Not NULL. @param pseudo_length Its length.
 * @param out Receives the answer: false where there is no style (the element is not rendered, or `pseudo` is not a pseudo-element selector). Not NULL; written only on success.
 * @return The statuses of gmark_cssom_document_computed_style(); GMARK_CSS_E_INVALID also for a `pseudo` that is NULL, empty or does not begin with a colon (the element itself).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_pseudo_element_declared(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool * out);

/**
 * @brief Whether anything can give a pseudo-element's `content` a value: gmark_cssom_document_pseudo_element_declared(), with only the rules that declare `content`, `all` or an
 * animation counted.
 *
 * For a pseudo-element that makes a box only when its `content` says so: the HTML user-agent sheets give every `::scroll-button()` the look of a button and no `content`, so
 * the wider question is true of each of them. The effects of script animations and the transitions count, whatever they are of. The answer is not kept with the element.
 *
 * The parameters and statuses are those of gmark_cssom_document_pseudo_element_declared().
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_pseudo_element_content_declared(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool * out);

/**
 * @brief The *starting style* of an element or one of its pseudo-elements (CSS Transitions 2, "Defining before-change style: the @starting-style rule"): "the after-change style with @starting-style
 * rules applied in addition". It is what an element that has no before-change style at a style change event (it was not rendered or not in the document at the previous one) is compared with.
 *
 * The rules inside `@starting-style` "cascade as any other grouped style rules without introducing any new ordering to the cascade" (so they do not necessarily win), they do not apply to the
 * after-change style, and the starting style "inherits from the parent's after-change style just like after-change style does": only the style of `element` (or of its pseudo-element) is made with
 * them, and its ancestors are made without. Everything else is gmark_cssom_document_after_change_style()'s, and so are the parameters, the result and the statuses.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_starting_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    GMARK_CSS_Computed_Style ** out);

/** @brief The transitions of the elements of a document: a set (css_transition.h) and the before-change style for each element and pseudo-element that has been through a style change event. */
typedef struct GMARK_CSSOM_Transition_Tracker GMARK_CSSOM_Transition_Tracker;

/**
 * @brief Make a tracker for a document: the reference consumer of gmark_css_transitions_update() and gmark_cssom_document_after_change_style().
 *
 * The specification makes the implementation keep the running and the completed transitions of each element; the library keeps nothing between calls, so a consumer that wants
 * `getComputedStyle()` to show transitions holds them in a tracker (or in a structure of its own, with the same calls). The tracker is not shared between threads, and it must be freed
 * before the document is.
 *
 * Use: install `gmark_cssom_transition_tracker_lookup()` and `..._version()` from the layout interface's `transitions` and `transition_version`; call
 * gmark_cssom_transition_tracker_flush() when a style change event may have happened for an element (a read that wants an up-to-date style is one, as in browsers); set the time first.
 *
 * @param document The document. @param allocator NULL for the default. @param out Receives the tracker. @return GMARK_CSS_OK, GMARK_CSS_E_INVALID, GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_transition_tracker_new(GMARK_CSSOM_Document * document, const GMARK_Allocator * allocator, GMARK_CSSOM_Transition_Tracker ** out);

/** @brief Release a tracker and every set it holds; NULL is ignored. */
GMARK_API void gmark_cssom_transition_tracker_free(GMARK_CSSOM_Transition_Tracker * tracker);

/** @brief The time of the next style change events and of the current values the layout reports, in milliseconds. It changes the version when it changes. */
GMARK_API void gmark_cssom_transition_tracker_set_time(GMARK_CSSOM_Transition_Tracker * tracker, double time_ms);

/**
 * @brief Whether the frames the tracker takes next are ones at which the transitions are *pending* (gmark_css_transition_set_frame_pending()): a transition that no frame has seen reports its
 * `transitionrun` and stays pending until a frame taken with this off, which reports its start. Off at first. The CSS animations of the tracker are not affected (their pending state
 * ends at the first frame, as before).
 */
GMARK_API void gmark_cssom_transition_tracker_set_frame_pending(GMARK_CSSOM_Transition_Tracker * tracker, bool pending);

/**
 * @brief A style change event for an element and its pseudo-element.
 *
 * The elements from the root down to `element` are brought up to date first (the after-change style of an element inherits from its parent's, and a transition of an inherited property on
 * a parent changes what the child inherits): for each, the after-change style is computed (gmark_cssom_document_after_change_style()), the element's transitions are updated against the style
 * of the previous event (gmark_css_transitions_update(); the first event an element is in has no before-change style, so starts nothing) and the after-change style is kept for the next event.
 * Then the same for the pseudo-element `pseudo` of the element, if there is one. An element that is not rendered, or a pseudo-element that is not a valid one, is left alone.
 *
 * A chain (`::before::marker`) is a pseudo-element of its own, with its own set, and a flush of it does not flush the one it is on. It is not generated where that one is not, and a `::marker`
 * where that one is not a list item; a flush that finds a pseudo-element not generated cancels the transitions of what is on it too.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_transition_tracker_flush(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const char * pseudo, size_t pseudo_length);

/** @brief One element or pseudo-element of gmark_cssom_transition_tracker_flush_many(). */
typedef struct {
  const void * element;   ///< The tree's own handle.
  const char * pseudo;    ///< The pseudo-element, or NULL for the element alone.
  size_t pseudo_length;   ///< Its length.
} GMARK_CSSOM_Flush_Target;

/**
 * @brief One style change event for many elements and pseudo-elements.
 *
 * What gmark_cssom_transition_tracker_flush() does for one, for each of `targets` in order, as one event: an element that is above several targets, or is a target twice, is brought up to date
 * once, and each style is made from its parent's. The cost is then that of the elements and pseudo-elements in question, where a call for each costs the depth of each; give the targets in tree
 * order (any order is right, and one that goes to and fro between deep branches costs the steps between them). A caller that flushes a subtree, or every element of a document, uses this.
 *
 * @param targets `count` of them; NULL with a count of 0.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (no target is flushed); or the first failure, with the targets before it flushed: the call may be made again with the same targets.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_transition_tracker_flush_many(GMARK_CSSOM_Transition_Tracker * tracker, const GMARK_CSSOM_Flush_Target * targets, size_t count);

/**
 * @brief Whether a flush of a pseudo-element can do anything: false for `::before`, `::after` and `::marker` of an element when no rule of the document has a pseudo-element in its subject (so
 * nothing sets `transition-*` or `animation-*` on one), the tracker holds nothing for the element's pseudo-elements, and (for `::marker`) the element is not a list item. Then
 * gmark_cssom_transition_tracker_flush() of the pseudo-element does the flush of the element and nothing else, and a caller that has just flushed the element may leave the pseudo-element
 * out. A chain on `::before` or `::after` is answered as that one is. True for any other pseudo-element, and when it cannot be told.
 */
GMARK_API bool gmark_cssom_transition_tracker_pseudo_possible(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const char * pseudo, size_t pseudo_length);

/**
 * @brief Forget an element and its pseudo-elements ("If an element is no longer in the document, implementations must cancel any running transitions on it and remove transitions on it from the
 * completed transitions"). A transition that an animation frame had seen is cancelled as the specification says, and its transitioncancel is reported by the next gmark_cssom_transition_tracker_events().
 * @param gone Receives how many entries went; may be NULL. @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM (each entry is forgotten whole or not at all: `*gone` says how many were, and the call is made again for the rest).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_transition_tracker_forget(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, size_t * gone);

/** @brief The events of one animation frame of a tracker. Opaque; release with gmark_cssom_transition_events_free(). */
typedef struct GMARK_CSSOM_Transition_Events GMARK_CSSOM_Transition_Events;

/**
 * @struct GMARK_CSSOM_Transition_Event
 * @brief An event of a tracker's frame: what to dispatch (css_transition.h) and at what: the element, and with `pseudo_element` the pseudo-element (`TransitionEvent.pseudoElement`: its name with two
 * colons, as it was first given to gmark_cssom_transition_tracker_flush() with the second colon of the legacy spelling added; empty for the element itself). Valid until the list is freed.
 */
typedef struct {
  const void * element;                     ///< The element (the tree's own handle): "The target for a transition event is the transition's owning element".
  GMARK_CSS_String pseudo_element;
  GMARK_CSS_Transition_Event event;
} GMARK_CSSOM_Transition_Event;

/** @brief How many events. NULL is 0. */
GMARK_API size_t gmark_cssom_transition_events_count(const GMARK_CSSOM_Transition_Events * events);

/** @brief Event `index` in the order to dispatch them. @return false past the end. */
GMARK_API bool gmark_cssom_transition_events_at(const GMARK_CSSOM_Transition_Events * events, size_t index, GMARK_CSSOM_Transition_Event * out);

/** @brief Release a list of events; NULL is ignored. */
GMARK_API void gmark_cssom_transition_events_free(GMARK_CSSOM_Transition_Events * events);

/**
 * @brief One animation frame of the tracker at its time (gmark_cssom_transition_tracker_set_time()): the events of every element and pseudo-element, as gmark_css_transition_set_frame() reports them for
 * each set, and the transitioncancel events of the elements that were forgotten.
 *
 * Order: by scheduled event time first (GMARK_CSS_Transition_Event::scheduled_time_ms: Web Animations 1, "Update animations and send events", a stable sort, so that two elements whose events were
 * scheduled in a different order than the elements are get them in the order of the time), and between equal times by element (the order the tracker first saw it in; a flush brings the ancestors of an element in before it, and the tree order of a document is not something the library sees, so a caller
 * that needs it sorts by element), then the pseudo-elements of one element as Transitions 2, "Animation composite order", sorts them (the element, `::marker`, `::before`, any other by the codepoints
 * of its name, `::after`; a chain follows the pseudo-element it starts from), then the composite order of the set. A frame does not flush: elements whose style changed since their last style change event have not started their transitions until
 * gmark_cssom_transition_tracker_flush() is called for them, as in a browser, where the frame follows the style update.
 *
 * All or nothing: on a failure no set has moved on and nothing is reported.
 *
 * @param out Receives the list (possibly empty), which the caller releases. @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_transition_tracker_events(GMARK_CSSOM_Transition_Tracker * tracker, GMARK_CSSOM_Transition_Events ** out);

/** @brief For GMARK_CSSOM_Layout_Interface::transitions: the set of an element or pseudo-element and the tracker's time. `*set` is NULL for one with no running transition. */
GMARK_API GMARK_CSS_Status gmark_cssom_transition_tracker_lookup(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const GMARK_CSS_Selector_List * pseudo,
    const GMARK_CSS_Transition_Set ** set, double * time_ms);

/**
 * @brief For GMARK_CSSOM_Layout_Interface::animation_time: the current time of a CSS animation of the tracker (animation/css_animations.h): the animation of `element` (or of its pseudo-element) that has the name and the place in the
 * `animation-name` list of `effect`, at the tracker's time. `*known` is false for an animation the tracker has not seen (no style change event of its element has made it): the layout then answers as it would without a tracker.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_transition_tracker_animation_time(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const GMARK_CSS_Selector_List * pseudo,
    const GMARK_CSS_Anim_Effect * effect, double * time_ms, bool * known);

/**
 * @brief "Update their current time and associated ranges" of Scroll-driven Animations 1, "Frame Calculation Details", for the animations of the tracker that are on a scroll, view or named timeline: the timeline of each
 * is measured again through the layout interface's `animation_progress`, its attachment range is resolved again and its start time is aligned. The frame of the world (gmark_anim_world_update()) does this first; this is for a
 * host that scrolls between frames and wants the styles it computes to see it, and for one that has no world. The version of the tracker moves on when something was updated.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM, or the status the callback gave (nothing was applied).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_transition_tracker_update_timelines(GMARK_CSSOM_Transition_Tracker * tracker);

/** @brief For GMARK_CSSOM_Layout_Interface::transition_version. */
GMARK_API uint64_t gmark_cssom_transition_tracker_version(const GMARK_CSSOM_Transition_Tracker * tracker);

GMARK_API GMARK_CSS_Status gmark_cssom_computed_is_empty(GMARK_CSSOM_Decl * decl, bool * empty);

/**
 * @brief Where the resolved value of a property of a computed declaration came from. A shorthand is USED if any longhand is, else ABSENT_LAYOUT or ABSENT_TIMELINE (the first it meets) if any is, else COMPUTED.
 * @param decl A computed declaration. Not NULL.
 * @param name The property (a longhand, a shorthand, or a custom property, which is COMPUTED unless an animation targets it and has no time).
 * @param length Its length.
 * @param origin Receives the origin. Not NULL.
 * @param found Receives whether the declaration has the property (false for an empty declaration or an unsupported property: then `origin` is COMPUTED). Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; the statuses of a read (that of a refused property, for the property and for a shorthand that holds it).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_computed_origin(GMARK_CSSOM_Decl * decl, const char * name, size_t length, GMARK_CSSOM_Origin * origin, bool * found);

/**
 * @struct GMARK_CSSOM_Computed_Failure
 * @brief What the last failed read of a computed declaration was missing: the callback (`attribute`, `used_value` ...) or the property, as the layer that failed names them.
 */
typedef struct {
  GMARK_CSS_Status status;          ///< The status that read failed with, or GMARK_CSS_OK when none has.
  char callback[96];                ///< The callback or the thing that was needed, NUL-terminated ("used_value", "attribute", a unit); empty if none.
  GMARK_CSS_Property_Id property;   ///< The property being read, or 0.
} GMARK_CSSOM_Computed_Failure;

/** @brief The last failure of a read of a computed declaration of the document (it is overwritten by the next failure). @return GMARK_CSS_OK, or GMARK_CSS_E_INVALID. */
GMARK_API GMARK_CSS_Status gmark_cssom_computed_failure(const GMARK_CSSOM_Document * document, GMARK_CSSOM_Computed_Failure * out);

/**
 * @brief The part of a container interface (css_container.h) that a document can answer: fills `size`, `user` (the document) and `computed_style`, and `compute_context` with the
 *   one the document computes in: the one it was given (gmark_cssom_document_set_compute_context(), GMARK_CSSOM_Config::compute_context), else the one it makes for itself. Every other callback is left NULL for the caller to set: a
 *   container's box, scroll state and anchored fallback are facts about a layout.
 *
 * Pass the result as GMARK_CSS_Conditions_Options::container of the conditions object the document evaluates with, then give the document that object
 * (gmark_cssom_document_set_conditions()); a `@container` rule, `if(style())` and a `cq*` unit are then answered from the styles the document computes and the boxes `content_box` gives
 * (see "Container query lengths" above). The conditions object
 * copies the struct, so `compute_context` is the one at the time of the call: make the interface again (and give the document the new conditions object) after replacing the compute context. A context
 * the document made and handed out this way stays alive until the document goes, whatever replaces it, so a conditions object that still holds it is never left with a freed one.
 *
 * `computed_style` returns **the style the document has already computed** for the element in the state of the tree it is computing, and NULL for one it has not (the library asks
 * for the ancestors of the element it is styling, which the chain of a read computes first) or no longer holds (the cache is bounded, GMARK_CSSOM_Config::max_cached_styles).
 * The pointer is borrowed: it is valid until the read that asked ends.
 *
 * @param document The document. Not NULL; it must outlive every conditions object that holds the interface.
 * @param out Receives the interface. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM (the document could not make its compute context).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_container_interface(GMARK_CSSOM_Document * document, GMARK_CSS_Container_Interface * out);

/**
 * @brief Keep (or stop keeping) the container-query dependency report of the document's computations (gmark_css_condition_call_track_reads(), css_condition.h): which element read which query
 *   container, and how, through an `@container` condition, a `style()` query or a `cq*` unit.
 *
 * Turning it on starts an empty report and drops the cached styles, so that every style read afterwards is in it; turning it on again starts again. The report only grows until then: a change of the
 * tree, of a sheet (its `@property` and `@function` rules included), of the compute context (gmark_cssom_document_set_compute_context()) or of a container does not clear it, so it may name an element that no longer reads (or one the caller has since released: its handles are identities to compare), and it never
 * leaves a reader out. One difference from the report of a caller's own call: a pseudo-element's reads are lines of its element, with `pseudo` NULL.
 *
 * With a `container_size` callback of the caller's own that does not go through gmark_css_container_environment_size(), a unit's reader is reported with GMARK_CSS_CONTAINER_READ_UNNAMED.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_REENTRANT (from a callback of a read); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_track_container_reads(GMARK_CSSOM_Document * document, bool track);

/**
 * @brief The call that holds the report, for gmark_css_condition_call_read_count(), gmark_css_condition_call_read() and gmark_css_condition_call_visit_readers(). Borrowed: valid until the report
 *   is turned off or the document is released.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, or the report is not being kept).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_container_reads(const GMARK_CSSOM_Document * document, const GMARK_CSS_Condition_Call ** out);

/**
 * @brief The registrations that the `@property` rules of the document's style sheets make.
 *
 * "If multiple valid @property rules are defined for the same name, the last one wins" (CSS Properties and Values API 1): the rules of the sheets that take part (not disabled, their
 * media true for the conditions) and of the sheets they `@import` (see below), in the order the cascade reads them and by cascade layer, entering `@layer` blocks and the `@media`, `@supports`
 * and `@container` rules whose condition holds. A rule
 * that is not valid is not in the sheet at all (the parse of a sheet drops it, as the browsers do) and registers nothing; the diagnostics the set reports are of the valid rules that another
 * replaced or a caller's registration overrode (css_at_property.h). A name the registry has from a caller's registration is not registered by a rule (the same
 * sentence: "A custom property registration from CSS.registerProperty() further wins over any @property rules").
 *
 * **What it is applied to.** The compute context the document makes for itself is made with this set, so `getComputedStyle()` reads a registered property as its computed value (a
 * `calc()` resolved, a font-relative length absolute, an unset non-inherited property as its initial value) and `if(style())` compares computed values. It is rebuilt when the set
 * changes, which happens when a sheet with such a rule is inserted, removed, disabled or has its rules edited, or the conditions change what a conditional rule holds; a document
 * with no `@property` rule does nothing for them. A compute context the caller supplies (GMARK_CSSOM_Config::compute_context) keeps its own registrations: the rules are reported here
 * and `*applied` is false (the counter `property_unapplied` says how many registrations were not applied).
 *
 * **Imported sheets.** A sheet an `@import` rule loaded takes part where the rule is, before the importing sheet's own rules, when the rule's `supports()` and media hold, in the layer the
 * rule names. The `disabled` flag of an imported sheet takes nothing away (gmark_cssom_sheet_set_disabled()). The same holds for `@function`, `@mixin`, `@keyframes` and `@counter-style` rules.
 *
 * **User-agent and user sheets** (gmark_cssom_document_register_sheet()) take part too: their rules are read, the user-agent sheets' first and then the user sheets', each in order of
 * registration, before the author's. A rule of a later origin wins over one of an earlier origin whatever their layers; within an origin the layers decide, then the order. The same holds
 * for `@function`, `@mixin`, `@keyframes` and `@counter-style` rules.
 *
 * **Lifetime.** The set is the document's: valid until the next call that makes the index current (a read of a computed declaration, gmark_cssom_document_index()) after the sheets changed. A
 * conditions object given the result of gmark_cssom_document_container_interface() holds the compute context at that time, which stays valid, with its registrations, until the
 * document goes; make the interface again after the set changes to see the new ones.
 *
 * @param document The document. Not NULL.
 * @param set Receives the set, or NULL when the rules make no registration and raise no diagnostic (a sheet of style rules alone is not even read). Not NULL.
 * @param applied Receives whether the document's computed styles use it; NULL if not wanted.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; the limits of css_at_property.h (GMARK_CSS_E_LIMIT_REGISTRY ...) when the rules are more than it holds, and the statuses of building the index.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_property_rules(GMARK_CSSOM_Document * document, const GMARK_CSS_At_Property_Set ** set, bool * applied);

/**
 * @brief The custom functions that the `@function` rules of the document's style sheets define.
 *
 * What gmark_cssom_document_property_rules() is for `@property`: the set the document's compute context is made with, so that `getComputedStyle()` evaluates `--name(...)` where a
 * custom property takes a value. "If more than one @function exists for a given name, then the rule in the stronger cascade layer wins, and rules defined later win within the same
 * layer" (CSS Functions and Mixins 1, "Defining Custom Functions"); the rules are those of the sheets that take part (not disabled, media true for the conditions) and of the sheets they `@import`, in the order the cascade
 * reads the sheets, entering `@layer` blocks and the `@media`, `@supports` and `@container` rules whose condition holds. Inspect the set with gmark_css_function_count(),
 * gmark_css_function_at(), gmark_css_function_find() and gmark_css_function_parameter(), and gmark_css_function_diagnostic_total() and gmark_css_function_diagnostic() for the rules that were not valid.
 * The set keeps copies of the rules (`own_rules`), so what it returns for a function stays valid for the set's life.
 *
 * **What it is applied to.** The compute context the document makes for itself is made with this set; it is made again when the set changes (a sheet with such a rule inserted, removed,
 * disabled, or its rules edited, or the conditions changing what a conditional rule holds). A compute context the caller supplies (GMARK_CSSOM_Config::compute_context) keeps its own
 * functions: the rules are reported here and `*applied` is false.
 *
 * **Imported sheets** and the **user-agent and user sheets** take part as for `@property`.
 *
 * **Lifetime.** The set is the document's: valid until the next call that makes the index current after the sheets changed.
 *
 * @param document The document. Not NULL.
 * @param set Receives the set, or NULL when no rule defines a function and none raised a diagnostic (a sheet of style rules alone is not even read). Not NULL.
 * @param applied Receives whether the document's computed styles use it; NULL if not wanted.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; the limits of css_custom_function.h (GMARK_CSS_E_LIMIT_REGISTRY ...) when the rules are more than it holds, and the statuses of building the index.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_function_rules(GMARK_CSSOM_Document * document, const GMARK_CSS_Function_Set ** set, bool * applied);

/**
 * @brief The counter style a name denotes in the document: what `list-style-type: <name>`, `counter()` and `counters()` mean.
 *
 * The `@counter-style` rules over the predefined styles (css_counter_style.h), each tree scope's names its own and those of the trees above it. The rules are those of the sheets that take
 * part (not disabled, media true for the conditions) and of the sheets they `@import` (whose `supports()`, media and `layer` apply), cascaded by layer and order. The style's `extends` and `fallback`
 * chains are resolved: see css_counter_style.h for how to read it.
 *
 * **Which tree scope.** A `<counter-style-name>` is a tree-scoped reference: it means the name as seen from the tree of the declaration that wrote it, which an inherited value keeps and which a
 * `::part()` rule takes from the outer tree. Give `context` as gmark_css_computed_declaration_context(style, property) of the computed style that holds the name (`list-style-type`, or `content` for
 * `counter()`); 0 is the document. The element's own tree is not it.
 *
 * **Lifetime.** `*out` is valid until a call of this function, after the sheets or the conditions changed, finds other rules; `*version` says so: it is the same while the definitions are the same,
 * and gmark_cssom_document_computed_style_version() does not see them. A predefined style is constant data unless a rule replaced a name it refers to.
 *
 * **User-agent and user sheets** (gmark_cssom_document_register_sheet()) take part: an author's rule wins over a user's, a user's over a user-agent's, and each of them over the predefined
 * style of the name, which stands before every sheet (Counter Styles 3). A name that may not be defined (`decimal`, `disc` and the others of that list, and `none`) is not, by any origin.
 *
 * @param document The document. Not NULL.
 * @param name The counter style name; need not be terminated. A predefined name is ASCII case-insensitive. Not NULL.
 * @param length Its length.
 * @param context The tree scope of the reference.
 * @param out Receives the style, or NULL for a name that denotes none (CSS then uses `decimal`). Not NULL.
 * @param version Receives a number that moves when the document's `@counter-style` definitions do; NULL if not wanted.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; the statuses of building the index and of reading the rules.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_counter_style(GMARK_CSSOM_Document * document, const char * name, size_t length, uint32_t context, const GMARK_CSS_Counter_Style ** out,
    uint64_t * version);

/**
 * @brief The `@font-face`, `@font-feature-values`, `@font-palette-values`, `@color-profile`, `@page`, `@position-try` and `@view-transition` rules of the document: what a font stack, a color pipeline, a paged layout, anchor positioning and a cross-document view transition look up.
 *
 * `*set` is a frozen set (css_atrule_set.h) that is asked with its own functions: gmark_css_atrule_set_font_faces_in(), _feature_values_in(), _palette_values_in(), _color_profile_in(), and for
 * pages gmark_css_atrule_set_page_collect(), _page_candidates() and _page_descriptor(). It holds the rules of the sheets that take part (not disabled, media true for the conditions), of the sheets
 * they `@import` (whose `supports()`, media and `layer` apply) and of the registered user-agent and user sheets, in cascade order: origin, then layer, then place. Group rules constrain them as
 * css-conditional-5 says: `@media` and `@supports` do, `@container`, `@scope` and `@starting-style` do not. A rule that defines nothing (an `@font-face` with no family or no `src`) is not what any of the finds returns.
 *
 * **Which tree scope.** The names of `@font-face` and the other rules here are tree-scoped and global (CSS Shadow Module 1): give `context` as gmark_css_computed_declaration_context() of the
 * computed style that names the family, palette or profile; the `_in` functions search that tree scope and then the ones above it. The set returned is the nearest that has any of these rules.
 * `@page` rules are the document's: ask with a `context` of 0; those in the sheets of a shadow tree style no page and are in no set.
 *
 * **Base URLs.** GMARK_CSS_Atrule_Entry::base_url is that of the sheet a rule is from (gmark_cssom_sheet_base_url()), NULL for a registered sheet; a face's rule is GMARK_CSS_Font_Face::rule.
 *
 * `@position-try` names are tree-scoped like the font names (gmark_css_atrule_set_position_try_in(); css-anchor-position-1: the rules "cascade (overriding each other) the same as @keyframes rules do"); the context
 * to ask with is that of the declaration of `position-try-fallbacks`. The `@view-transition` rule is the document's, like `@page`: ask with a `context` of 0; gmark_css_atrule_set_view_transition() is the last in
 * cascade order, the one css-view-transitions-2 resolves ("the last @view-transition rule in |document|"), and its `navigation` and `types` descriptors are the caller's to read.
 *
 * **Lifetime.** `*set`, and everything it returns, is valid until a call of this function, after the sheets or the conditions changed, finds other rules; `*version` says so: it is the same while
 * the rules are the same. The computed style version does not see these rules.
 *
 * @param document The document. Not NULL.
 * @param context The tree scope of the reference; 0 is the document.
 * @param set Receives the set, or NULL when neither the tree scope nor one above it has such a rule. Not NULL.
 * @param version Receives a number that moves when the rules do; NULL if not wanted.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; the statuses of building the index and of reading the rules.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_resource_rules(GMARK_CSSOM_Document * document, uint32_t context, const GMARK_CSS_Atrule_Set ** set, uint64_t * version);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_CSSOM_COMPUTED_H
