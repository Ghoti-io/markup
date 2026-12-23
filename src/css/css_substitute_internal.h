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
 * What the substitution engine (css_substitute.c), the custom property values (css_custom.c) and the computed-value driver (css_compute.c) share. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_SUBSTITUTE_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_SUBSTITUTE_INTERNAL_H

#include "css_digest.h"
#include <ghoti.io/cutil/atomic.h>
#include <ghoti.io/markup/macros.h>

#include "css_compute_internal.h"
#include "css_style_range.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the value of a custom property (css_custom.c) ---------------------------------------------------- */

struct GMARK_CSS_Custom_Value {
  GCU_Atomic_Int refs;
  GMARK_Allocator alloc;
  css_rope * rope;          ///< Never NULL: the empty value is a rope of no bytes.
  uint16_t assumed;         ///< The assumed metrics (GMARK_CSS_Assumed_Metric) behind the value. Set before the value is shared, never after.
  css_digest_cache hash;    ///< The SHA-256 of the value's text and marks, once a version of a style has asked for it.
};

/// A value around a rope (retained). NULL when memory ran out.
GMARK_CSS_Custom_Value * css_cval_new(const GMARK_Allocator * alloc, css_rope * rope);

/// The rope of a value (borrowed).
css_rope * css_cval_rope(const GMARK_CSS_Custom_Value * value);

/// A rope of this text: its tokens counted and its ends classified by reading it as component values. `*out` is NULL when the text could not be read (a limit of the
/// parser). GMARK_CSS_OK, GMARK_CSS_E_OOM, or the limit.
GMARK_CSS_Status css_rope_from_text(const GMARK_Allocator * alloc, const char * text, size_t length, bool tainted, css_rope ** out);

/// The computed value of a registered custom property's initial value (it is computationally independent, so no element is needed): `*out` is a new value, or
/// NULL when the registration has no initial value. `st` is a state to compute in (a context being made, with no style).
GMARK_CSS_Status css_ereg_initial(css_state * st, const css_creg * creg, GMARK_CSS_Custom_Value ** out);

/// The effective registration of a name in a context, or NULL; `*index` receives its place in the context's table.
const css_ereg * css_ctx_find_reg(const GMARK_CSS_Compute_Context * cc, const char * name, size_t length, size_t * index);

/// The compiled form of a syntax string for `attr( ... type(<syntax>) )`: from the context's cache, or compiled now. `*temporary` is set when the caller owns the
/// result (release it with css_compiled_syntax_free()) because the cache is full. GMARK_CSS_E_GRAMMAR: not a syntax string.
GMARK_CSS_Status css_ctx_syntax(const GMARK_CSS_Compute_Context * cc, const char * text, size_t length, const css_compiled_syntax ** out, bool * temporary);

/// Make the registered custom properties of a context from the registry's and the rules' (the caller's win), computing their initial values. Part of making a context.
GMARK_CSS_Status css_ctx_make_regs(GMARK_CSS_Compute_Context * cc, css_state * st);
void css_ctx_free_regs(GMARK_CSS_Compute_Context * cc);

/// A rope of the canonical text of a list of component values (white space collapsed, comments gone), for a value of a syntax that is only identifiers.
GMARK_CSS_Status css_rope_from_list(const GMARK_Allocator * alloc, const GMARK_CSS_Component_Value * values, size_t count, bool tainted, css_rope ** out);

/// The rope of the text of a registered value that was computed by type (sRGB colors written as a computed color is).
GMARK_CSS_Status css_registered_rope(css_state * st, const GMARK_Allocator * alloc, const GMARK_CSS_Value * root, bool tainted, css_rope ** out);

/// The registered values of a style: an array shared by every style that has the same ones (a style with a parent that changes none of them holds the
/// parent's), copied when a style declares one. Memory is a reference for a style that changes nothing, and not an array the length of the registrations.
typedef struct css_regvals css_regvals;
css_regvals * css_regvals_retain(css_regvals * r);
void css_regvals_release(css_regvals * r);

/// A style's registered values start as: the parent's where the property inherits, else the initial value (shared where that is what the parent has).
GMARK_CSS_Status css_style_init_regvals(GMARK_CSS_Computed_Style * style, const GMARK_CSS_Computed_Style * parent, bool every_inherits);

/// The registered value `index` of a style, or NULL (the guaranteed-invalid value).
const GMARK_CSS_Custom_Value * css_style_regval(const GMARK_CSS_Computed_Style * style, size_t index);

/// Set the registered value `index` of a style (the value is retained), copying the shared array first if another style holds it.
GMARK_CSS_Status css_style_set_regval(GMARK_CSS_Computed_Style * style, size_t index, const GMARK_CSS_Custom_Value * value);

/* ---- substitution (css_substitute.c) -------------------------------------------------------------------- */

typedef struct css_sub css_sub;

/// The substitution state of one element's computation: its declared custom properties are indexed. `*out` is NULL when there is nothing to substitute.
GMARK_CSS_Status css_sub_new(css_state * st, css_sub ** out);
void css_sub_free(css_sub * sub);
/// The text `text` computes to as a value of the syntax string `syntax`, with respect to the finished style `st` reads, as a registered custom property of that syntax does; `*out` NULL: it is no
/// such value. GMARK_CSS_E_GRAMMAR: not a syntax string.
GMARK_CSS_Status css_sub_typed_value(css_state * st, const char * syntax, size_t syntax_length, const char * text, size_t length, css_rope ** out);
/// An operand of a style range (Conditional 5, "evaluate a <style-range>", steps 3 and 4), its substitution functions already replaced, computed with respect to the finished style `st` reads and
/// read; `*ok` false: it is no <number>, <percentage>, <length>, <angle>, <time>, <frequency> or <resolution>.
GMARK_CSS_Status css_sub_range_value(css_state * st, const char * text, size_t length, css_range_operand * op, bool * ok);

/// Resolve every custom property the element declares, and put the values in the style (its map and its registered values). A cycle makes the properties in it
/// guaranteed-invalid.
GMARK_CSS_Status css_sub_customs(css_sub * sub);

/// Replace the functions in a pending value (`prop` names the property or shorthand it is the value of, for the keys of random values). `*out` is a new rope,
/// or NULL for the guaranteed-invalid value.
GMARK_CSS_Status css_sub_substitute(css_sub * sub, const char * prop, size_t prop_length, const GMARK_CSS_Value_Set * pending, css_rope ** out);

/// The arguments of a value that is `cycle( <whole-value># )` and nothing else (CSS Values 5, 8.4), each as text. `*is_cycle` is false for any other value. `*invalid` is set when
/// the value is one that "declarations containing such constructs are invalid": an empty argument, or a nested `cycle()`, an `attr()` or a `calc()`. Release `*args`
/// with css_cycle_args_free().
typedef struct {
  char * text;
  size_t length;
} css_cycle_arg;

GMARK_CSS_Status css_sub_cycle(css_sub * sub, const GMARK_CSS_Value_Set * pending, bool * is_cycle, bool * invalid, css_cycle_arg ** args, size_t * nargs);
void css_cycle_args_free(css_sub * sub, css_cycle_arg * args, size_t nargs);

/// The tree scope whose names the declaration substituted next refers to (GMARK_CSS_Declaration_Item::context): where a `--f()` in it is looked up, and the context a custom property of
/// the element is substituted in is its own declaration's. Set before css_sub_substitute() and css_sub_cycle() for each declaration.
void css_sub_set_context(css_sub * sub, uint32_t context);

/// css_sub_substitute() for a text.
GMARK_CSS_Status css_sub_substitute_text(css_sub * sub, const char * prop, size_t prop_length, const char * text, size_t length, css_rope ** out);

/// Write a rope as text for parsing (with the ranges that came from attr()); release `*text` and `*taint` with the allocator of the context.
GMARK_CSS_Status css_sub_flatten(css_sub * sub, const css_rope * rope, char ** text, size_t * length, css_range ** taint, size_t * ntaint);

/// The counters of a finished computation.
void css_sub_report(const css_sub * sub, GMARK_CSS_Compute_Result * result);

/// The random base value of a key written as text (what a `random()` calculation keeps of it; empty is `auto`), for the property being computed. False when the key
/// does not parse. Counts the call as one more random function of the property.
bool css_st_random_base(css_state * st, const char * key, size_t key_length, double * base);

/// min + R * (max - min), or the stepped value of Values 5, 9.3 (`has_step`).
double css_random_pick(double min, double max, double step, bool has_step, double R);

/// The number `sibling-index()` or `sibling-count()` stands for. GMARK_CSS_E_UNSUPPORTED naming the callback when the tree has none.
GMARK_CSS_Status css_st_sibling(css_state * st, bool index, double * out);

/// The same for a declaration of the tree scope `context` (a function body's is the tree scope that defined the function).
GMARK_CSS_Status css_st_sibling_in(css_state * st, bool index, uint32_t context, double * out);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_SUBSTITUTE_INTERNAL_H
