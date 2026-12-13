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
 * @file css_math.h
 * @brief CSS math functions: the calculation tree, its type system, its
 *   simplification and its serialization.
 *
 * Reference: CSS Values and Units Module Level 4, Editor's Draft of 24 August 2026
 * (served 2026-10-22), section 10 (Mathematical Expressions), and Level 5 for the
 * unresolved numeric functions that may stand in a calculation.
 *
 * ## What a calculation is
 *
 * `calc() min() max() clamp() round() mod() rem() sin() cos() tan() asin() acos()
 * atan() atan2() pow() sqrt() hypot() log() exp() abs() sign()` and the constants
 * `e pi infinity -infinity NaN` parse into an immutable tree of
 * @ref GMARK_CSS_Math_Node. Each node has a type in the draft's sense: a map from
 * the base types (length, angle, time, frequency, resolution, flex and percent) to
 * integer exponents, and a percent hint. A node whose type cannot be formed (a
 * length added to a time, `sin()` of a length) makes the whole function invalid:
 * gmark_css_math_parse() reports `*valid == false` and makes nothing, and a
 * grammar match of such a function is "no match". A function that is valid is
 * simplified as it is built, by the draft's algorithm (10.10.1): absolute units are
 * converted to their canonical unit, sums combine terms of one unit, products
 * of numbers and one dimension fold, `min()` and `max()` combine what they can compare,
 * and every function whose arguments are all numbers or absolute quantities is
 * computed.
 *
 * ## Arithmetic
 *
 * All arithmetic is IEEE double, and every function of the C library's `<math.h>`
 * is replaced by the `math` library's (`gmath_sin`, `gmath_atan2` ...), so a result
 * is the same on every host. `asin()` and `acos()` are `atan2` of the argument
 * and `sqrt((1-x)(1+x))`, which is accurate to a few units in the last place (the
 * `math` library has no correctly rounded one yet). `mod()` and `rem()` use an exact
 * remainder (a shift-and-subtract over `gmath_frexp` and `gmath_scalbn`). A result that
 * is not finite, or that is out of the range a property allows, is **kept** by the
 * calculation and clamped only when a value is computed (gmark_css_math_clamp()),
 * as the draft says (10.12, 10.9.2).
 *
 * ## Limits
 *
 * Nesting deeper than @ref GMARK_CSS_Math_Options::max_depth is
 * GMARK_CSS_E_LIMIT_DEPTH, with the place in @ref GMARK_CSS_Math_Result; more
 * nodes than `max_nodes` is GMARK_CSS_E_LIMIT_MATH_NODES. Nothing recurses.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_MATH_H
#define GHOTI_IO_GMARK_CSS_CSS_MATH_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_serialize.h>
#include <ghoti.io/markup/css/css_value.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_escape.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The base types of the draft's type system (the index into
 *  GMARK_CSS_Math_Type::exponent). */
typedef enum {
  GMARK_CSS_MATH_BASE_LENGTH = 0, ///< `length`
  GMARK_CSS_MATH_BASE_ANGLE,      ///< `angle`
  GMARK_CSS_MATH_BASE_TIME,       ///< `time`
  GMARK_CSS_MATH_BASE_FREQUENCY,  ///< `frequency`
  GMARK_CSS_MATH_BASE_RESOLUTION, ///< `resolution`
  GMARK_CSS_MATH_BASE_FLEX,       ///< `flex`
  GMARK_CSS_MATH_BASE_PERCENT,    ///< `percent`
  GMARK_CSS_MATH_BASE_COUNT       ///< The number of base types; not one.
} GMARK_CSS_Math_Base;

/**
 * @struct GMARK_CSS_Math_Type
 * @brief The type of a calculation (Values 4, 10.9): exponents of the base
 *   types, and a percent hint.
 *
 * `{}` (every exponent 0) is a `<number>`; `{length: 1}` a `<length>`;
 * `{percent: 1}` a `<percentage>`; `{length: 2}` an area, which no property
 * accepts (a function of that type is invalid) but which an intermediate result may have.
 */
typedef struct {
  int8_t exponent[GMARK_CSS_MATH_BASE_COUNT]; ///< Indexed by @ref GMARK_CSS_Math_Base.
  uint8_t percent_hint; ///< 0 for null, otherwise a GMARK_CSS_Math_Base plus one.
} GMARK_CSS_Math_Type;

/** @brief What a function resolves to, from its type (Values 4, 10.9). */
typedef enum {
  GMARK_CSS_MATH_CAT_NONE = 0, ///< No type a property can take.
  GMARK_CSS_MATH_CAT_NUMBER,
  GMARK_CSS_MATH_CAT_PERCENTAGE,
  GMARK_CSS_MATH_CAT_LENGTH,
  GMARK_CSS_MATH_CAT_ANGLE,
  GMARK_CSS_MATH_CAT_TIME,
  GMARK_CSS_MATH_CAT_FREQUENCY,
  GMARK_CSS_MATH_CAT_RESOLUTION,
  GMARK_CSS_MATH_CAT_FLEX
} GMARK_CSS_Math_Category;

/** @brief What a node of the calculation tree is. */
typedef enum {
  GMARK_CSS_MATH_NUMBER = 0, ///< A leaf: `value`, no unit.
  GMARK_CSS_MATH_DIMENSION,  ///< A leaf: `value` in `unit` (an absolute unit is already in its canonical one).
  GMARK_CSS_MATH_PERCENT,    ///< A leaf: `value` percent.
  GMARK_CSS_MATH_SUM,        ///< `kids`, added.
  GMARK_CSS_MATH_PRODUCT,    ///< `kids`, multiplied.
  GMARK_CSS_MATH_NEGATE,     ///< The one kid, negated.
  GMARK_CSS_MATH_INVERT,     ///< One over the one kid.
  GMARK_CSS_MATH_MIN,        ///< `min(kids)`
  GMARK_CSS_MATH_MAX,        ///< `max(kids)`
  GMARK_CSS_MATH_CLAMP,      ///< `clamp(minimum, value, maximum)`: three kids (a `none` side has become `min()` or `max()`).
  GMARK_CSS_MATH_ROUND,      ///< `round(strategy, A, B)`: `round` the strategy, one kid (B omitted) or two.
  GMARK_CSS_MATH_MOD,        ///< `mod(A, B)`
  GMARK_CSS_MATH_REM,        ///< `rem(A, B)`
  GMARK_CSS_MATH_SIN,        ///< `sin(A)`
  GMARK_CSS_MATH_COS,        ///< `cos(A)`
  GMARK_CSS_MATH_TAN,        ///< `tan(A)`
  GMARK_CSS_MATH_ASIN,       ///< `asin(A)`
  GMARK_CSS_MATH_ACOS,       ///< `acos(A)`
  GMARK_CSS_MATH_ATAN,       ///< `atan(A)`
  GMARK_CSS_MATH_ATAN2,      ///< `atan2(A, B)`
  GMARK_CSS_MATH_POW,        ///< `pow(A, B)`
  GMARK_CSS_MATH_SQRT,       ///< `sqrt(A)`
  GMARK_CSS_MATH_HYPOT,      ///< `hypot(kids)`
  GMARK_CSS_MATH_LOG,        ///< `log(A)` or `log(A, B)`
  GMARK_CSS_MATH_EXP,        ///< `exp(A)`
  GMARK_CSS_MATH_ABS,        ///< `abs(A)`
  GMARK_CSS_MATH_SIGN,       ///< `sign(A)`
  GMARK_CSS_MATH_PROGRESS,   ///< `progress(value, start, end)` (Values 5): `no_clamp` is `no-clamp`.
  GMARK_CSS_MATH_RANDOM,     ///< `random(key?, min, max, step?)` (Values 5): not computed here; `text` is the key as written.
  GMARK_CSS_MATH_SYMBOL,     ///< A keyword the context defined (a color channel): `text`, no value yet.
  GMARK_CSS_MATH_UNRESOLVED, ///< A numeric function that is not a math function (`sibling-index()`): `text` is its serialization.
  GMARK_CSS_MATH_OP_COUNT    ///< The number of ops; not one.
} GMARK_CSS_Math_Op;

/** @brief The strategy of `round()`. */
typedef enum {
  GMARK_CSS_MATH_ROUND_NEAREST = 0, ///< `nearest`, the default
  GMARK_CSS_MATH_ROUND_UP,          ///< `up`
  GMARK_CSS_MATH_ROUND_DOWN,        ///< `down`
  GMARK_CSS_MATH_ROUND_TO_ZERO,     ///< `to-zero`
  GMARK_CSS_MATH_ROUND_LINE_WIDTH   ///< `line-width`
} GMARK_CSS_Math_Round;

/** @brief A node (the struct below). */
typedef struct GMARK_CSS_Math_Node GMARK_CSS_Math_Node;

/** @brief The `<anchor-side>` of an `anchor()` (CSS Anchor Positioning 1). */
typedef enum {
  GMARK_CSS_ANCHOR_SIDE_NONE = 0,   ///< `anchor-size()` has no side.
  GMARK_CSS_ANCHOR_SIDE_PERCENTAGE, ///< A `<percentage>` of the way from the start side to the end side (GMARK_CSS_Anchor_Function::side_percentage).
  GMARK_CSS_ANCHOR_SIDE_INSIDE,     ///< `inside`
  GMARK_CSS_ANCHOR_SIDE_OUTSIDE,    ///< `outside`
  GMARK_CSS_ANCHOR_SIDE_TOP,        ///< `top`
  GMARK_CSS_ANCHOR_SIDE_LEFT,       ///< `left`
  GMARK_CSS_ANCHOR_SIDE_RIGHT,      ///< `right`
  GMARK_CSS_ANCHOR_SIDE_BOTTOM,     ///< `bottom`
  GMARK_CSS_ANCHOR_SIDE_START,      ///< `start`
  GMARK_CSS_ANCHOR_SIDE_END,        ///< `end`
  GMARK_CSS_ANCHOR_SIDE_SELF_START, ///< `self-start`
  GMARK_CSS_ANCHOR_SIDE_SELF_END,   ///< `self-end`
  GMARK_CSS_ANCHOR_SIDE_CENTER      ///< `center`
} GMARK_CSS_Anchor_Side;

/** @brief The `<anchor-size>` keyword of an `anchor-size()`. */
typedef enum {
  GMARK_CSS_ANCHOR_SIZE_OMITTED = 0, ///< None written: the size of the anchor in the axis of the property that has the function (and `anchor()` has none).
  GMARK_CSS_ANCHOR_SIZE_WIDTH,       ///< `width`
  GMARK_CSS_ANCHOR_SIZE_HEIGHT,      ///< `height`
  GMARK_CSS_ANCHOR_SIZE_BLOCK,       ///< `block`
  GMARK_CSS_ANCHOR_SIZE_INLINE,      ///< `inline`
  GMARK_CSS_ANCHOR_SIZE_SELF_BLOCK,  ///< `self-block`
  GMARK_CSS_ANCHOR_SIZE_SELF_INLINE  ///< `self-inline`
} GMARK_CSS_Anchor_Size;

/**
 * @struct GMARK_CSS_Anchor_Function
 * @brief The parts of an `anchor()` or an `anchor-size()`: what a layout resolves against the anchor element's box.
 *
 * A calculation holds the function as a leaf (GMARK_CSS_Math_Node::anchor); a value that is a function of its own (`left: anchor(--a right)`) is read with
 * gmark_css_value_anchor(). In a computed value the lengths of the fallback are absolute.
 *
 * The `name` is a tree-scoped reference (css-shadow-1): it is looked up in the tree of the declaration that has the function, which for a computed style is
 * gmark_css_computed_declaration_context() of the property, also when the text reached the property through `var()`.
 */
typedef struct {
  bool is_size;                  ///< `anchor-size()`; `anchor()` otherwise.
  GMARK_CSS_String name;         ///< The `<anchor-name>` as written (with its `--`); empty when none is written: the default anchor element's.
  GMARK_CSS_Anchor_Side side;    ///< `anchor()`: the side. NONE for `anchor-size()`.
  double side_percentage;        ///< PERCENTAGE: the percentage (50 for `50%`). NaN where it is a calculation that is not a number yet (not in a computed value).
  GMARK_CSS_Anchor_Size size;    ///< `anchor-size()`: the keyword. OMITTED for `anchor()`.
  const GMARK_CSS_Math_Node * side_calculation; ///< PERCENTAGE: the side as a calculation tree; NULL otherwise.
  const GMARK_CSS_Math_Node * fallback;         ///< The fallback of a function that is a leaf of a calculation; NULL when it has none, or for a function that is a value of its own.
  const GMARK_CSS_Value * fallback_value;       ///< The fallback of a function that is a value of its own; NULL when it has none, or for a leaf.
} GMARK_CSS_Anchor_Function;

/**
 * @struct GMARK_CSS_Math_Node
 * @brief A node of a calculation tree: immutable, owned by the @ref GMARK_CSS_Math
 *   (or the value set) that holds it.
 */
struct GMARK_CSS_Math_Node {
  GMARK_CSS_Math_Op op;                      ///< What it is.
  GMARK_CSS_Math_Round round;                ///< ROUND: the strategy (written or the default).
  bool strategy_written;                     ///< ROUND: the strategy was written (it is serialized only then).
  bool no_clamp;                             ///< PROGRESS: `no-clamp` was written.
  GMARK_CSS_Unit unit;                       ///< DIMENSION: the unit.
  double value;                              ///< The leaves' number.
  GMARK_CSS_Math_Type type;                  ///< This node's type.
  const GMARK_CSS_Math_Node * const * kids;  ///< The operands.
  size_t kid_count;                          ///< Their number.
  GMARK_CSS_String text;                     ///< SYMBOL and UNRESOLVED; RANDOM: the key as written (empty when there is none).
  const GMARK_CSS_Anchor_Function * anchor;  ///< UNRESOLVED, for an `anchor()` or `anchor-size()` leaf: its parts (the leaf's `kids` are the fallback when it has one); NULL otherwise.
  GMARK_CSS_Span span;                       ///< The source of a leaf or a function (the zero span for a made node).
  /** The leaves' remainder: the exact value of a leaf is the unevaluated sum `value + value_lo` (two doubles, about 104 bits), where `value` is that sum rounded to a double.
   *  Zero for a leaf that was read as one token. A leaf that the simplification made (`100% / 9`, a sum of percentages, a number times a dimension) keeps what the double
   *  rounding would lose, so that the calculation is rounded once, where it is resolved against a basis or a unit's size (gmark_css_math_resolve()), and not at every fold.
   *  Nothing but the arithmetic reads it: the serialization, the types, the comparisons of min() and max() and the functions use `value`. */
  double value_lo;
};

/**
 * @struct GMARK_CSS_Math
 * @brief A parsed math function: the tree and what it resolves to.
 */
struct GMARK_CSS_Math {
  const GMARK_CSS_Math_Node * root;  ///< The simplified tree.
  GMARK_CSS_Math_Type type;          ///< Its type (the root's).
  GMARK_CSS_Math_Category category;  ///< What it resolves to.
  bool has_percent;                  ///< A percentage was written somewhere in it, even one that simplified away: a slot that does not resolve percentages refuses it.
  bool has_symbols;                  ///< It contains a context keyword or an unresolved function, so it is not a number yet.
  size_t node_count;                 ///< Nodes made, those simplified away included.
  void * owner_;                     ///< Private.
};

/** @brief A keyword a context makes usable in a calculation (Values 4, 10.7.3). */
typedef struct {
  const char * name;                 ///< ASCII lower case, NUL-terminated (`r`, `alpha`).
  GMARK_CSS_Math_Type type;          ///< Its type (a `<number>` is the zero type).
} GMARK_CSS_Math_Keyword;

/** @brief What a calculation is read in. A zeroed struct is the default: no extra keywords. */
typedef struct {
  const GMARK_CSS_Math_Keyword * keywords; ///< The extra keywords, or NULL.
  size_t keyword_count;                    ///< Their number.
  /** The anchor functions the calculation may hold: @ref GMARK_CSS_MATH_ANCHOR for `anchor()` and @ref GMARK_CSS_MATH_ANCHOR_SIZE for `anchor-size()`, ORed. Anchor
   *  Positioning 1: `anchor()` is valid in the inset properties, `anchor-size()` in the sizing, inset and margin ones; zero (the default) allows neither. */
  unsigned anchor_functions;
  /** The property the calculation is a value of, or NULL (the default). Given with @ref random_index, the `<random-key>` of a `random()` is simplified as Values 5, 9.4.1
   *  says at parse time: "If the <random-key> is auto (or omitted), it's turned into element-scoped property-index-scoped", and "If the <random-key> contains
   *  property-scoped or property-index-scoped, that keyword is replaced by a <random-ua-ident>: either ua-PROPERTY ... or ua-PROPERTY-INDEX". Not NUL-terminated. */
  const char * random_property;
  size_t random_property_length;           ///< The length of @ref random_property.
  /** The count of `random()` functions read so far in the declaration; NULL (the default) simplifies nothing. Every `random()` read takes the next number (1 for the first), in
   *  the order the functions begin in the value, and the number is the INDEX of `ua-PROPERTY-INDEX`. The caller keeps it across the calculations of one declaration. */
  uint32_t * random_index;
} GMARK_CSS_Math_Context;

/** @brief Bits of @ref GMARK_CSS_Math_Context::anchor_functions. */
#define GMARK_CSS_MATH_ANCHOR 1u
#define GMARK_CSS_MATH_ANCHOR_SIZE 2u

/** @brief The allocator and limits of reading a calculation. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator; ///< NULL for the default.
  size_t max_depth;                  ///< Nesting of functions and parentheses. Default 256; at most 65,536. One more is GMARK_CSS_E_LIMIT_DEPTH.
  size_t max_nodes;                  ///< Nodes made for one function. Default 65,536; at most 2^24. One more is GMARK_CSS_E_LIMIT_MATH_NODES.
} GMARK_CSS_Math_Options;

/** @brief What reading a calculation reports. Plain data. */
typedef struct {
  GMARK_CSS_Status status; ///< What the call returned.
  const char * message;    ///< A static description.
  GMARK_CSS_Span where;    ///< A limit: the component value where it was reached.
  size_t nodes;            ///< Nodes made.
  size_t work;             ///< Units of work done (component values looked at, nodes made and examined).
} GMARK_CSS_Math_Result;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSS_Math_Options gmark_css_math_options_default(void);

/** @brief Whether a function name is a math function of Values 4 (ASCII case-insensitive). */
GMARK_API bool gmark_css_math_is_function(const char * name, size_t length);

/**
 * @brief Read a math function.
 *
 * @param function A function component value: `calc(`, `min(` ... Not NULL.
 * @param context NULL for none.
 * @param options NULL for the defaults.
 * @param valid Receives whether it is a valid math function (its syntax and its types).
 *   Written on success.
 * @param out Receives the calculation when it is valid; NULL otherwise. Written only on success. Not NULL.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK (valid or not); GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM;
 *   GMARK_CSS_E_LIMIT_DEPTH; GMARK_CSS_E_LIMIT_MATH_NODES.
 */
GMARK_API GMARK_CSS_Status gmark_css_math_parse(const GMARK_CSS_Component_Value * function,
    const GMARK_CSS_Math_Context * context, const GMARK_CSS_Math_Options * options,
    bool * valid, GMARK_CSS_Math ** out, GMARK_CSS_Math_Result * result);

/** @brief Free a calculation made by gmark_css_math_parse(); NULL is ignored. A
 *  calculation held by a value set is freed with the set. */
GMARK_API void gmark_css_math_free(GMARK_CSS_Math * math);

/**
 * @brief Write a calculation as a specified value is serialized (Values 4, 10.13).
 *
 * `calc(1px + 2px)` is `calc(3px)`, `calc(20px + 2em)` is `calc(2em + 20px)`, an
 * infinite or NaN result is `calc(infinity * 1px)`, a root that is a function is
 * written as that function (`min(20px, 10%)`).
 *
 * @param math The calculation. Not NULL.
 * @param options NULL for the defaults.
 * @param sink Where the text goes. Not NULL, with a `write`.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_WRITE; GMARK_CSS_E_LIMIT_OUTPUT.
 */
GMARK_API GMARK_CSS_Status gmark_css_math_serialize(const GMARK_CSS_Math * math,
    const GMARK_CSS_Serialize_Options * options, const GMARK_Tree_Sink * sink);

/** @brief gmark_css_math_serialize() to a new buffer (NUL-terminated; release with gmark_css_serialize_buffer_free()). */
GMARK_API GMARK_CSS_Status gmark_css_math_serialize_buffer(const GMARK_CSS_Math * math,
    const GMARK_CSS_Serialize_Options * options, char ** out, size_t * out_length);

/**
 * @brief Whether the whole calculation is one number, and which.
 *
 * True when the simplified root is a leaf: a number, a dimension in a unit that has
 * no environment to resolve (a canonical absolute unit, or a relative one), or a percentage.
 *
 * @param math The calculation.
 * @param value Receives its value (may be infinite or NaN; -0 is kept). Not NULL.
 * @param unit Receives the unit (GMARK_CSS_UNIT_NONE for a number or a percentage). NULL if not wanted.
 * @param percent Receives whether it is a percentage. NULL if not wanted.
 * @return Whether the root is a leaf; false leaves the outputs alone.
 */
GMARK_API bool gmark_css_math_numeric(const GMARK_CSS_Math * math, double * value,
    GMARK_CSS_Unit * unit, bool * percent);

/** @brief The environment a calculation is resolved in. A zeroed struct resolves nothing that is relative. */
typedef struct {
  /** The size of one unit of a relative unit, in the canonical unit of its type (px for a length), or false for
   *  one this environment does not know. NULL knows none. */
  bool (*unit_size)(void * user, GMARK_CSS_Unit unit, double * canonical);
  /** The value of a context keyword, or false. NULL knows none. */
  bool (*symbol)(void * user, const char * name, double * value);
  void * user;               ///< Passed to the callbacks.
  bool has_percent_basis;    ///< The percentage resolves against `percent_basis`.
  double percent_basis;      ///< In the canonical unit of the calculation's type.
  /** The value of `sibling-index()` (`index` true) or `sibling-count()` for the element the calculation belongs to
   *  (Values 5, 6.1: "an <integer>"), or false when this environment has no element or no table that counts the tree.
   *  NULL knows neither: such a calculation is not resolved. */
  bool (*tree_count)(void * user, bool index, double * value);
  /** As `unit_size`, for an environment whose unit is a ratio of two doubles: one unit is `*num / *den` px (a viewport or a container unit is a hundredth of a
   *  size, and a hundredth is not a double). A value of `n` units is then `n * num / den` rounded once, which `n * unit_size` is not: `5vw` of 1280 px is 64, and
   *  5 times the double nearest 12.8 is within an ulp of it. Asked first; when it is NULL or returns false, `unit_size` is. */
  bool (*unit_ratio)(void * user, GMARK_CSS_Unit unit, double * num, double * den);
  /** The px of an `anchor()` or `anchor-size()`: the layout's. `function` says which anchor, side or size is asked for; the property that holds the value, which gives the
   *  axis, is the caller's to know. Return false when the function is not resolvable (Anchor Positioning 1, "Resolution of anchor()"): the fallback is then computed in
   *  this environment, and a function with no fallback leaves the calculation unresolved (the declaration is invalid at computed-value time: what that does to the box is the
   *  caller's). Each anchor function of the calculation is asked for once. NULL: a calculation with an anchor function is not resolved. */
  bool (*anchor)(void * user, const GMARK_CSS_Anchor_Function * function, double * px);
} GMARK_CSS_Math_Env;

/**
 * @brief Compute a calculation in an environment (Values 4, 10.11): the value of the whole in the canonical unit of its type.
 *
 * Nothing is clamped: the result may be infinite or NaN (gmark_css_math_clamp() censors it).
 *
 * @param math The calculation.
 * @param env NULL, or the environment.
 * @param allocator NULL for the default; used for the walk's stack.
 * @param value Receives the value; written only when `*resolved`. Not NULL.
 * @param resolved Receives whether everything in the tree could be resolved. Written on success. Not NULL.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID or GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_math_resolve(const GMARK_CSS_Math * math, const GMARK_CSS_Math_Env * env,
    const GMARK_Allocator * allocator, double * value, bool * resolved);

/**
 * @brief Whether a value is an `anchor()` or an `anchor-size()`, and its parts.
 *
 * True for a value that is such a function itself (`max-width: anchor-size(width, 28%)`) and for a math value whose whole calculation is one. A calculation that holds the
 * function among other terms is not one: its leaves have GMARK_CSS_Math_Node::anchor, and gmark_css_math_resolve() asks for each.
 *
 * @param value The value. NULL is not one.
 * @param out Receives the parts; they point into the value and live as long as it does. Not NULL.
 */
GMARK_API bool gmark_css_value_anchor(const GMARK_CSS_Value * value, GMARK_CSS_Anchor_Function * out);

/**
 * @brief The px of a computed length, percentage, calculation or anchor function.
 *
 * Takes a `<length>` (px, or a unit the environment sizes), a `<percentage>` against `env->percent_basis`, a math value (gmark_css_math_resolve(), with the result clamped to the
 * range of the slot the value is for, gmark_css_math_clamp()), and an `anchor()` or `anchor-size()` value (`env->anchor`, and its fallback when that says no). Any other value
 * (`auto`, a keyword, `calc-size()`) is not resolved.
 *
 * @param value The value. Not NULL.
 * @param env NULL, or the environment.
 * @param allocator NULL for the default; used for the walk's stack.
 * @param px Receives the length; written only when `*resolved`. Not NULL.
 * @param resolved Receives whether the value could be resolved. Written on success. Not NULL.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID or GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_value_resolve_length(const GMARK_CSS_Value * value, const GMARK_CSS_Math_Env * env,
    const GMARK_Allocator * allocator, double * px, bool * resolved);

/**
 * @brief The range check of a top-level calculation (Values 4, 10.9.2, 10.12): NaN becomes 0, an infinity
 *   becomes the nearest bound, and a value out of [lo, hi] the nearer bound.
 *
 * Signed zeros are not kept (a result of -0 is 0).
 */
GMARK_API double gmark_css_math_clamp(double value, double lo, double hi);

/** @brief The type of a category (a number is `{}`). */
GMARK_API GMARK_CSS_Math_Type gmark_css_math_category_type(GMARK_CSS_Math_Category category);

/** @brief The name of an op ("sum", "min", "sin" ...). Static; "unknown" for a value that is not one. */
GMARK_API const char * gmark_css_math_op_name(GMARK_CSS_Math_Op op);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_MATH_H
