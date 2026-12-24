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
 * What the math files share: the builder that makes (and eagerly simplifies)
 * the nodes of a calculation in an arena, the type algebra, and the numeric
 * functions that fold a node whose arguments are known.
 *
 * css_math.c reads the component values of a math function (an explicit stack
 * of frames, so nesting is a limit and not a recursion) and serializes and
 * resolves a tree; css_math_simplify.c holds the node constructors with
 * Values 4, 10.10.1's simplification and the folds of the functions.
 *
 * Reference: CSS Values and Units Module Level 4, Editor's Draft of 24 August
 * 2026, section 10, https://drafts.csswg.org/css-values-4/#calc-func.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_MATH_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_MATH_INTERNAL_H

#include <ghoti.io/markup/css/css_math.h>
#include <ghoti.io/markup/macros.h>

#include "css_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef GMARK_CSS_Math_Node mnode;

/// A builder: the arena the nodes go in, the limits, the scratch stack and what went wrong.
typedef struct {
  css_arena * arena;
  GMARK_Allocator alloc;       ///< Scratch (the stack of operands).
  size_t max_depth, max_nodes;
  size_t anchor_depth;   ///< Anchor functions being read inside the fallback of another (css_math.c: ANCHOR_NEST_BUDGET).
  size_t nodes, work;
  GMARK_CSS_Status status;     ///< OK, or OOM / a limit.
  bool invalid;                ///< The function is not a valid math function.
  GMARK_CSS_Span where;        ///< For a limit.
  bool saw_percent;            ///< A percentage token was read.
  const mnode ** stk;          ///< Scratch: operands, in regions per open frame.
  size_t nstk, capstk;
  const GMARK_CSS_Math_Context * ctx; ///< What the calculation is read in, or NULL (random() keys are simplified from it).
} mbuilder;

/// Set a status once (the first wins).
void mb_fail(mbuilder * mb, GMARK_CSS_Status st);
/// A math function with these operands is not valid.
void mb_invalid(mbuilder * mb);

/// A zeroed node of `op`, counted against the limit (NULL, with the status, when it fails).
mnode * mb_node(mbuilder * mb, GMARK_CSS_Math_Op op);
/// Room for `n` kids in the arena (NULL, with the status, on failure).
const mnode ** mb_kids(mbuilder * mb, size_t n);

/* ---- types ----------------------------------------------------------- */

bool css_math_type_add(const GMARK_CSS_Math_Type * a, const GMARK_CSS_Math_Type * b, GMARK_CSS_Math_Type * out);
bool css_math_type_mul(const GMARK_CSS_Math_Type * a, const GMARK_CSS_Math_Type * b, GMARK_CSS_Math_Type * out);
GMARK_CSS_Math_Type css_math_type_invert(const GMARK_CSS_Math_Type * a);
GMARK_CSS_Math_Category css_math_type_category(const GMARK_CSS_Math_Type * t);
bool css_math_type_is_number(const GMARK_CSS_Math_Type * t);
/// The type of a unit (length for px ...), or the zero type.
GMARK_CSS_Math_Type css_math_unit_type(GMARK_CSS_Unit unit);
/// The canonical unit of a category (NONE for a number or a percentage).
GMARK_CSS_Unit css_math_category_unit(GMARK_CSS_Math_Category cat);

/* ---- leaves ---------------------------------------------------------- */

const mnode * mk_number(mbuilder * mb, double v);
/// A dimension; an absolute unit is converted to its canonical one.
const mnode * mk_dimension(mbuilder * mb, double v, GMARK_CSS_Unit unit);
const mnode * mk_percent(mbuilder * mb, double v);
const mnode * mk_symbol(mbuilder * mb, const char * name, size_t len, const GMARK_CSS_Math_Type * type);
const mnode * mk_unresolved(mbuilder * mb, const char * text, size_t len, const GMARK_CSS_Math_Type * type);
/// An unresolved leaf that holds one operand of its own, which it stands for when it cannot be resolved (the fallback of `anchor()` and `anchor-size()`); `kid` may be NULL.
/// An anchor() or anchor-size() leaf: `parts` (its `side`, `size`, `side_percentage`, `side_calculation` and `is_size`), the name, the side or size text and the fallback text as they are written
/// (NULL for none), and the fallback node (the leaf's kid; NULL for none). The leaf's text is made of them.
const mnode * mk_anchor(mbuilder * mb, const GMARK_CSS_Anchor_Function * parts, const char * name, size_t name_len, const char * word, size_t word_len, const char * fallback_text,
    size_t fallback_len, const mnode * fallback);

/* ---- operators (each simplifies the node it makes, its operands being simplified) ---- */

const mnode * mk_sum(mbuilder * mb, const mnode * const * terms, size_t n);
const mnode * mk_product(mbuilder * mb, const mnode * const * factors, size_t n);
const mnode * mk_negate(mbuilder * mb, const mnode * x);
const mnode * mk_invert(mbuilder * mb, const mnode * x);
/// What a function carries besides its operands: round()'s strategy and whether it was written, progress()'s `no-clamp`, random()'s key.
typedef struct {
  GMARK_CSS_Math_Round round;  ///< ROUND: the strategy (NEAREST when not written).
  bool strategy_written;       ///< ROUND: the strategy was written.
  bool no_clamp;               ///< PROGRESS: `no-clamp`.
  const char * key;            ///< RANDOM: the key as written (in the arena), or NULL.
  size_t key_len;
} mfn_opts;

/// A function: `args` are its operands in order (a `none` of clamp() is NULL); `opts` may be NULL for the defaults.
const mnode * mk_fn(mbuilder * mb, GMARK_CSS_Math_Op op, const mnode * const * args, size_t n, const mfn_opts * opts);

/// Whether a node is a numeric leaf.
bool css_math_is_numeric(const mnode * n);
/// The root of a computed calculation: the percentage alone where it is the sum of one percentage and a zero length (`calc(10% + 0px)` computes to `10%` in Chromium and Firefox, in a sum that is
/// the whole value only, and a table cell of that width has a percentage width), else `root` itself. Values 4, 10.10 keeps the zero term of a *specified* sum.
const mnode * css_math_computed_root(const mnode * root);

/* ---- the numeric functions (exposed for the tests of the instrument) ---- */

/// The exact remainder of x by y: the sign of x, the magnitude below |y|, no rounding (shift and subtract).
GMARK_INTERNAL_API double css_math_fmod_exact(double x, double y);
/// The value of the unary/binary/n-ary function `op` over canonical doubles; false for an op it does not compute.
GMARK_INTERNAL_API bool css_math_apply(GMARK_CSS_Math_Op op, GMARK_CSS_Math_Round round, const double * a, size_t n, double * out);
/// css_math_apply() with progress()'s `no-clamp` (ignored by the other functions).
GMARK_INTERNAL_API bool css_math_apply_ex(GMARK_CSS_Math_Op op, GMARK_CSS_Math_Round round, bool no_clamp, const double * a, size_t n, double * out);

/* ---- reading the component values --------------------------------------- */

/// Whether a function name is a math function or a numeric function that stands in a calculation (sibling-index() ...).
bool css_math_accepts_function(const char * name, size_t length);

/// Build the calculation of `function` into `arena`. The status is OK with *valid false when it is not valid.
GMARK_CSS_Status css_math_build(css_arena * arena, const GMARK_Allocator * scratch, const GMARK_CSS_Component_Value * function,
    const GMARK_CSS_Math_Context * ctx, size_t max_depth, size_t max_nodes, GMARK_CSS_Math ** out, bool * valid,
    GMARK_CSS_Math_Result * result);

/// css_math_serialize_to() for a calculation that is a calc-size() argument: the inside of the calc() (Sizing 4, 7): `30% + 50px`, `2 * size`, `25em`.
GMARK_CSS_Status css_math_serialize_bare_to(const GMARK_CSS_Math * math, const GMARK_Allocator * alloc, size_t max_bytes,
    char ** out, size_t * out_len);

/// One node as it is written inside an anchor function: a quantity or an anchor function alone, a calculation in its calc().
GMARK_CSS_Status css_math_node_text(const mnode * n, const GMARK_Allocator * alloc, size_t max_bytes, char ** out, size_t * out_len);

/// The text a value keeps of its calculation (GMARK_CSS_Value::text): what is shown, also when it is made in an exact scope. Where every digit is needed the calculation itself is written.
GMARK_CSS_Status css_math_kept_text(const GMARK_CSS_Math * math, bool bare, const GMARK_Allocator * alloc, size_t max_bytes, char ** out, size_t * out_len);

/// The keyword of the side of an anchor() or of the size of an anchor-size(); NULL when it has none.
const char * css_math_anchor_word(const GMARK_CSS_Anchor_Function * a);

/// Serialize a calculation into a growable byte buffer; false on OOM or the limit (status says).
GMARK_CSS_Status css_math_serialize_to(const GMARK_CSS_Math * math, const GMARK_Allocator * alloc, size_t max_bytes,
    char ** out, size_t * out_len);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_MATH_INTERNAL_H
