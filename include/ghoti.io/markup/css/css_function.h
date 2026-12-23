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
 * @file css_function.h
 * @brief The function types of the drafts that are grammar-defined (images, gradients,
 *   transforms, easing, shapes, substitution and generated content), and the typed
 *   views of the ones that have a post-parse algorithm or a serialization of their own.
 *
 * Reference (Editor's Drafts served 2026-10-22): CSS Images 3 and 4, Transforms 1 and 2, Easing
 * Functions 1 and 2, Shapes 1, Masking 1, Values 4 and 5, Variables 1, Environment 1,
 * Lists 3, Counter Styles 3, Color 5 (the interpolation method of a gradient).
 *
 * ## Types in the engine
 *
 * Almost all of these functions are only a grammar: `<transform-function>`, `<basic-shape>`,
 * `<gradient>`, `<image>`, `<easing-function>` and the rest are Value Definition Syntax text, which
 * the engine of css_grammar.h matches into function values. The text is here, in
 * @ref GMARK_CSS_Function_Types, a resolver for gmark_css_definition_link(): every type
 * and the two properties the shapes name (`fill-rule`, `border-radius`), looked up by the
 * name a link asks for (`image`, `linear-gradient()`, `'border-radius'`). A caller that has the
 * generated registry (a later phase) chains it first, so its grammars win. The native types of the
 * engine (`<color>`, `<length-percentage>`, `<number>` ...) are not here: they are code.
 *
 * ## Typed views
 *
 * What the draft does after parsing is code, and is given as a view of a matched value (the value
 * set stays the owner): `linear()` canonicalization and the range of `steps()` for an easing
 * function; the arguments of a transform function by name; the stops of a gradient, with their limit,
 * and the serialization that omits what is the default; the kind of a shape and its fill rule; the options of
 * `image-set()`; and what each substitution function needs (an element, the environment) before it
 * can be resolved.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_FUNCTION_H
#define GHOTI_IO_GMARK_CSS_CSS_FUNCTION_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_grammar.h>
#include <ghoti.io/markup/css/css_value.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_escape.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the grammars -------------------------------------------------------- */

/**
 * @brief The definitions of the function types (the struct is private). Each definition is parsed the first time a link asks for it, so until
 *   every one has been asked for (gmark_css_function_types_prepare() asks for all of them) the object changes under a link and is not safe to
 *   share between threads; after prepare it is immutable and its resolver may be used by any number of links at once.
 */
typedef struct GMARK_CSS_Function_Types GMARK_CSS_Function_Types;

/** @brief The allocator and chaining of a @ref GMARK_CSS_Function_Types. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator;        ///< NULL for the default.
  GMARK_CSS_Resolver fallback;              ///< Asked first (the generated registry), or NULL.
  void * fallback_user;                     ///< Passed to `fallback`.
  const GMARK_CSS_Grammar_Options * grammar; ///< The options definitions are parsed under (NULL for the defaults).
} GMARK_CSS_Function_Types_Options;

/**
 * @brief Make the definitions of the function types.
 *
 * Nothing is parsed until a type is asked for, and each is parsed once.
 *
 * @param options NULL for the defaults.
 * @param out Receives the types; written only on success. Not NULL.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID or GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_function_types_new(const GMARK_CSS_Function_Types_Options * options,
    GMARK_CSS_Function_Types ** out);

/** @brief Free the types and every definition they made; NULL is ignored. Definitions handed to a link stay valid until this call. */
GMARK_API void gmark_css_function_types_free(GMARK_CSS_Function_Types * types);

/**
 * @brief Parse every definition now (in the order of the tables), so that the object does not change afterward.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (NULL); the failure of the first definition that could not be made (out of memory, or a limit of
 *   the grammar options), after which the call may be repeated.
 */
GMARK_API GMARK_CSS_Status gmark_css_function_types_prepare(GMARK_CSS_Function_Types * types);

/**
 * @brief The failure behind the last NULL of gmark_css_function_types_resolve(): GMARK_CSS_E_OOM (or a limit) when a definition could not be made
 *   for lack of memory, GMARK_CSS_OK when the name is simply not one of the types (the link then reports the missing reference). A failed
 *   definition is not remembered as bad: asking again tries again. Cleared by gmark_css_function_types_prepare().
 */
GMARK_API GMARK_CSS_Status gmark_css_function_types_status(const GMARK_CSS_Function_Types * types);

/** @brief A GMARK_CSS_Resolver: pass this function and the types as the `user` pointer to gmark_css_definition_link(). */
GMARK_API const GMARK_CSS_Definition * gmark_css_function_types_resolve(void * user, GMARK_CSS_Ref_Kind kind,
    const char * name, size_t length);

/** @brief The number of types the library knows. */
GMARK_API size_t gmark_css_function_type_count(void);

/**
 * @brief The `index`th type: its name, what it is and its grammar text.
 *
 * @return false when there is no such type; the pointers are static.
 */
GMARK_API bool gmark_css_function_type_at(size_t index, const char ** name, GMARK_CSS_Ref_Kind * kind, const char ** grammar);

/* ---- the families -------------------------------------------------------- */

/** @brief Which draft a function belongs to. */
typedef enum {
  GMARK_CSS_FN_FAMILY_NONE = 0,
  GMARK_CSS_FN_FAMILY_MATH,         ///< `calc()` and the others of css_math.h.
  GMARK_CSS_FN_FAMILY_COLOR,        ///< `rgb()`, `color-mix()` ... (css_color.h).
  GMARK_CSS_FN_FAMILY_IMAGE,        ///< `url()`, `src()`, `image()`, `image-set()`, `cross-fade()`, `element()`, `paint()`, `filter()`.
  GMARK_CSS_FN_FAMILY_GRADIENT,     ///< The linear, radial and conic gradients and their repeating forms.
  GMARK_CSS_FN_FAMILY_TRANSFORM,    ///< `matrix()` ... `perspective()`.
  GMARK_CSS_FN_FAMILY_EASING,       ///< `linear()`, `cubic-bezier()`, `steps()`.
  GMARK_CSS_FN_FAMILY_SHAPE,        ///< `inset()` ... `shape()`.
  GMARK_CSS_FN_FAMILY_SUBSTITUTION  ///< `var()`, `env()`, `attr()`, `if()` ... and the generated-content functions.
} GMARK_CSS_Function_Family;

/**
 * @brief The family of a function name (ASCII case-insensitive).
 *
 * The families are a **closed list**: exactly the functions whose types this layer defines (gmark_css_function_type_at() lists them) plus the
 * math and color functions. A function of another module is NONE: the filter functions (`blur()` ...), `anchor()` and `anchor-size()`
 * (Anchor Positioning), `ray()` (Motion Path), `fit-content()`, `repeat()` and `minmax()` (Grid). The four prefixed gradients (`-webkit-linear-gradient()` and the rest) are
 * GRADIENT: the Compatibility Standard makes them aliases of the unprefixed ones. `url()` and `src()` are the same family as `image()`: an image, with the kind told apart by
 * gmark_css_image_kind(). A caller must not read NONE as "not a function".
 */
GMARK_API GMARK_CSS_Function_Family gmark_css_function_family(const char * name, size_t length);

/* ---- easing -------------------------------------------------------------- */

/** @brief What an easing function is. */
typedef enum {
  GMARK_CSS_EASING_LINEAR = 0,  ///< The keyword `linear`.
  GMARK_CSS_EASING_LINEAR_POINTS, ///< `linear(...)`: `points`.
  GMARK_CSS_EASING_CUBIC_BEZIER,  ///< A keyword (`ease` ...) or `cubic-bezier()`: `x1 y1 x2 y2`.
  GMARK_CSS_EASING_STEPS          ///< `step-start`, `step-end`, `steps()`.
} GMARK_CSS_Easing_Kind;

/** @brief The keyword an easing function was written as, if it was. */
typedef enum {
  GMARK_CSS_EASING_KW_NONE = 0, ///< A function.
  GMARK_CSS_EASING_KW_EASE, GMARK_CSS_EASING_KW_EASE_IN, GMARK_CSS_EASING_KW_EASE_OUT, GMARK_CSS_EASING_KW_EASE_IN_OUT,
  GMARK_CSS_EASING_KW_STEP_START, GMARK_CSS_EASING_KW_STEP_END
} GMARK_CSS_Easing_Keyword;

/** @brief The jump terms of a step easing function. */
typedef enum {
  GMARK_CSS_STEP_JUMP_START = 0, ///< `jump-start` and `start`.
  GMARK_CSS_STEP_JUMP_END,       ///< `jump-end` and `end`, the default.
  GMARK_CSS_STEP_JUMP_NONE,
  GMARK_CSS_STEP_JUMP_BOTH
} GMARK_CSS_Step_Position;

/** @brief A control point of `linear()` after canonicalization (Easing 2, 2.1). */
typedef struct {
  double input;        ///< The input progress, 0 to 1 and not decreasing along the list.
  double output;       ///< The output progress.
  bool input_written;  ///< The input was written (serialization depends on it).
} GMARK_CSS_Easing_Point;

/** @brief A typed easing function (the struct below; made by gmark_css_easing_from_value()). */
typedef struct GMARK_CSS_Easing GMARK_CSS_Easing;

/** @struct GMARK_CSS_Easing @brief An easing function with its fixups applied. */
struct GMARK_CSS_Easing {
  GMARK_CSS_Easing_Kind kind;           ///< Which.
  GMARK_CSS_Easing_Keyword keyword;     ///< The keyword it was written as, or NONE.
  double x1, y1, x2, y2;                ///< The control points of a cubic Bezier.
  int64_t steps;                        ///< The number of steps.
  GMARK_CSS_Step_Position position;     ///< The jump term.
  bool position_written;                ///< The jump term was written.
  bool position_short;                  ///< It was written `start` or `end` (not `jump-start`, `jump-end`).
  GMARK_CSS_Easing_Point * points;      ///< The control points of `linear()`, canonicalized (two inputs of one argument are two points).
  size_t point_count;                   ///< Their number.
  GMARK_Allocator allocator_;           ///< Private.
};

/**
 * @brief Read an easing function from a value matched by `<easing-function>`.
 *
 * Applies the draft's parse-time checks and fixups: the integer of `steps()` is at least 1 (at least 2 with
 * `jump-none`), and the control points of `linear()` are canonicalized (the first input 0, the last 1, an input
 * below an earlier one raised to it, runs of missing inputs spaced evenly).
 *
 * @param value The matched value. Not NULL.
 * @param allocator NULL for the default.
 * @param valid Receives whether the function is valid (a `steps(0)` is not). Written on success. Not NULL.
 * @param out Receives the easing function when valid; release it with gmark_css_easing_free(). Written only on success. Not NULL.
 * @return GMARK_CSS_OK (with `*valid` false and `*out` NULL for a value that is not a valid easing function: another
 *   function or keyword, a `steps(0)`, a `cubic-bezier()` with an x outside [0,1]); GMARK_CSS_E_INVALID only for a call
 *   with a NULL argument; GMARK_CSS_E_OOM. `*out` is NULL whenever the result is not OK or not valid.
 */
GMARK_API GMARK_CSS_Status gmark_css_easing_from_value(const GMARK_CSS_Value * value, const GMARK_Allocator * allocator,
    bool * valid, GMARK_CSS_Easing ** out);

/** @brief Free an easing function; NULL is ignored. */
GMARK_API void gmark_css_easing_free(GMARK_CSS_Easing * easing);

/** @brief Write an easing function as Easing 1 and 2 serialize it (the keywords as themselves, `steps(n)` without a `jump-end`, `linear()` by its points). */
GMARK_API GMARK_CSS_Status gmark_css_easing_serialize_buffer(const GMARK_CSS_Easing * easing, const GMARK_Allocator * allocator,
    char ** out, size_t * out_length);

/* ---- transforms ---------------------------------------------------------- */

/** @brief Which transform function. */
typedef enum {
  GMARK_CSS_TRANSFORM_MATRIX = 0, GMARK_CSS_TRANSFORM_TRANSLATE, GMARK_CSS_TRANSFORM_TRANSLATE_X, GMARK_CSS_TRANSFORM_TRANSLATE_Y,
  GMARK_CSS_TRANSFORM_TRANSLATE_Z, GMARK_CSS_TRANSFORM_TRANSLATE_3D, GMARK_CSS_TRANSFORM_SCALE, GMARK_CSS_TRANSFORM_SCALE_X,
  GMARK_CSS_TRANSFORM_SCALE_Y, GMARK_CSS_TRANSFORM_SCALE_Z, GMARK_CSS_TRANSFORM_SCALE_3D, GMARK_CSS_TRANSFORM_ROTATE,
  GMARK_CSS_TRANSFORM_ROTATE_X, GMARK_CSS_TRANSFORM_ROTATE_Y, GMARK_CSS_TRANSFORM_ROTATE_Z, GMARK_CSS_TRANSFORM_ROTATE_3D,
  GMARK_CSS_TRANSFORM_SKEW, GMARK_CSS_TRANSFORM_SKEW_X, GMARK_CSS_TRANSFORM_SKEW_Y, GMARK_CSS_TRANSFORM_MATRIX_3D,
  GMARK_CSS_TRANSFORM_PERSPECTIVE, GMARK_CSS_TRANSFORM_COUNT
} GMARK_CSS_Transform_Op;

/** @brief What an argument of a transform function is. */
typedef enum {
  GMARK_CSS_TARG_NUMBER = 0, ///< A number.
  GMARK_CSS_TARG_PERCENT,    ///< A percentage (`value` percent).
  GMARK_CSS_TARG_LENGTH,     ///< A length: `value` in `unit`.
  GMARK_CSS_TARG_ANGLE,      ///< An angle, in degrees (a unitless zero is 0).
  GMARK_CSS_TARG_NONE,       ///< The keyword `none` (`perspective(none)`).
  GMARK_CSS_TARG_MATH        ///< A math function: `source`.
} GMARK_CSS_Transform_Arg_Kind;

/** @brief An argument of a transform function. */
typedef struct {
  GMARK_CSS_Transform_Arg_Kind kind;
  double value;
  GMARK_CSS_Unit unit;
  const GMARK_CSS_Value * source; ///< The value it was read from (owned by the value set).
} GMARK_CSS_Transform_Arg;

/** @brief A transform function. */
typedef struct {
  GMARK_CSS_Transform_Op op;
  size_t arg_count;
  GMARK_CSS_Transform_Arg args[16];
} GMARK_CSS_Transform_Function;

/**
 * @brief Read a transform function from a value matched by `<transform-function>`.
 *
 * A length argument is in the unit it was written in, or the unit of the one value a calculation came to
 * (`translateX(calc(1em + 2em))` is 3 `em`); a calculation that needs an environment is @ref GMARK_CSS_TARG_MATH
 * with its `source`, and its `value` 0.
 *
 * @param value The function value. Not NULL.
 * @param allocator NULL for the default (used for scratch only; nothing is returned that needs freeing).
 * @param valid Receives whether the value is a transform function. Written on success. Not NULL.
 * @param out Receives it (zeroed when it is not valid). Not NULL.
 * @return GMARK_CSS_OK (valid or not); GMARK_CSS_E_INVALID for a NULL argument; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_transform_function_from_value(const GMARK_CSS_Value * value, const GMARK_Allocator * allocator,
    bool * valid, GMARK_CSS_Transform_Function * out);

/** @brief The name of a transform function as it is written (`translateX`, `matrix3d`). Static; NULL for a value that is not one. */
GMARK_API const char * gmark_css_transform_op_name(GMARK_CSS_Transform_Op op);

/* ---- gradients ----------------------------------------------------------- */

/** @brief The kind of a gradient. */
typedef enum {
  GMARK_CSS_GRADIENT_LINEAR = 0,
  GMARK_CSS_GRADIENT_RADIAL,
  GMARK_CSS_GRADIENT_CONIC
} GMARK_CSS_Gradient_Kind;

/** @brief A color stop or a color hint of a gradient. */
typedef struct {
  const GMARK_CSS_Value * color;      ///< The stop's color (a VAL_COLOR value); NULL for a hint.
  const GMARK_CSS_Value * position;   ///< The first position (a length, an angle, a percentage, a zero or a math function), or NULL. A hint's only position.
  const GMARK_CSS_Value * position2;  ///< The second position of a double stop, or NULL.
} GMARK_CSS_Gradient_Stop;

/** @brief A gradient read from a matched value. */
typedef struct {
  GMARK_CSS_Gradient_Kind kind;         ///< Linear, radial or conic.
  bool repeating;                       ///< A `repeating-` form.
  bool legacy;                          ///< A `-webkit-` form: an alias, "as defined in [css3-images-20110217]" (Compatibility Standard), of the unprefixed function, whose configuration is not Images 4's: a linear gradient names the side or corner it starts at (`top`, `left top`) or an angle counted counterclockwise from east (`0deg` points right, `90deg` up), a radial gradient has no `at` (its position comes first, then the shape and the size or two lengths) and neither has a color interpolation method. The stops are the same.
  GMARK_CSS_Gradient_Stop * stops;      ///< The stops and hints in order.
  size_t stop_count;                    ///< Their number (hints included).
  const GMARK_CSS_Value * value;        ///< The function value: borrowed, it must outlive the gradient (the value set that holds it is not freed first).
  GMARK_Allocator allocator_;           ///< Private.
} GMARK_CSS_Gradient;

/**
 * @brief Read a gradient from a value matched by `<gradient>`.
 *
 * @param value The function value. Not NULL.
 * @param max_stops The most stops and hints; 0 for 65,536. One more is GMARK_CSS_E_LIMIT_STOPS.
 * @param allocator NULL for the default.
 * @param valid Receives whether it is a gradient with well-formed stops (a segment after the first that has neither a color
 *   nor one position, or a keyword among its stops, is not). Written on success. Not NULL.
 * @param out Receives the gradient (NULL when not valid); release with gmark_css_gradient_free(). Not NULL.
 * @return GMARK_CSS_OK (valid or not); GMARK_CSS_E_INVALID for a NULL argument; GMARK_CSS_E_OOM; GMARK_CSS_E_LIMIT_STOPS.
 */
GMARK_API GMARK_CSS_Status gmark_css_gradient_from_value(const GMARK_CSS_Value * value, size_t max_stops,
    const GMARK_Allocator * allocator, bool * valid, GMARK_CSS_Gradient ** out);

/** @brief Free a gradient; NULL is ignored. */
GMARK_API void gmark_css_gradient_free(GMARK_CSS_Gradient * gradient);

/**
 * @brief Write a gradient as Images 4, section 8 asks: in the order of its grammar, "omitting components when
 *   possible without changing the meaning" (the default direction `to bottom`, a first position of 0%, a last of 100%).
 *
 * @param gradient The gradient. Not NULL.
 * @param allocator NULL for the default.
 * @param out Receives the text (NUL-terminated); release with gmark_css_serialize_buffer_free() given the same allocator.
 * @param out_length Receives its length.
 */
GMARK_API GMARK_CSS_Status gmark_css_gradient_serialize_buffer(const GMARK_CSS_Gradient * gradient, const GMARK_Allocator * allocator,
    char ** out, size_t * out_length);

/* ---- images -------------------------------------------------------------- */

/** @brief What an `<image>` value is. */
typedef enum {
  GMARK_CSS_IMAGE_NONE = 0,
  GMARK_CSS_IMAGE_URL,        ///< `url()` or `src()`.
  GMARK_CSS_IMAGE_IMAGE,      ///< `image(<color>)`.
  GMARK_CSS_IMAGE_IMAGE_SET,  ///< `image-set()` or `-webkit-image-set()`.
  GMARK_CSS_IMAGE_CROSS_FADE,
  GMARK_CSS_IMAGE_ELEMENT,
  GMARK_CSS_IMAGE_PAINT,
  GMARK_CSS_IMAGE_FILTER,     ///< `filter( <image>, <filter-value-list> )` (Filter Effects 1).
  GMARK_CSS_IMAGE_GRADIENT
} GMARK_CSS_Image_Kind;

/** @brief The kind of an image value. */
GMARK_API GMARK_CSS_Image_Kind gmark_css_image_kind(const GMARK_CSS_Value * value);

/** @brief An option of an `image-set()`. */
typedef struct {
  const GMARK_CSS_Value * image;   ///< The image, or the string that stands for a url.
  double resolution;               ///< In dppx (1 when not written; Images 4: "it behaves as 1x").
  bool resolution_written;
  const GMARK_CSS_Value * type;    ///< The `type()` string value, or NULL.
} GMARK_CSS_Image_Set_Option;

/**
 * @brief The options of an `image-set()` value, in order (an array of `*count`; release with gmark_allocator_free()).
 *
 * @param valid Receives whether the value is an `image-set()` with at least one option. Written on success. Not NULL.
 * @return GMARK_CSS_OK (valid or not; `*options` NULL and `*count` 0 when not valid); GMARK_CSS_E_INVALID for a NULL
 *   argument; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_image_set_options(const GMARK_CSS_Value * value, const GMARK_Allocator * allocator, bool * valid,
    GMARK_CSS_Image_Set_Option ** options, size_t * count);

/* ---- shapes -------------------------------------------------------------- */

/** @brief The kind of a basic shape. */
typedef enum {
  GMARK_CSS_SHAPE_NONE = 0,
  GMARK_CSS_SHAPE_INSET, GMARK_CSS_SHAPE_XYWH, GMARK_CSS_SHAPE_RECT, GMARK_CSS_SHAPE_CIRCLE, GMARK_CSS_SHAPE_ELLIPSE,
  GMARK_CSS_SHAPE_POLYGON, GMARK_CSS_SHAPE_PATH, GMARK_CSS_SHAPE_SHAPE
} GMARK_CSS_Shape_Kind;

/**
 * @brief A basic shape function, read from a matched value: its kind, its fill rule, whether `round` was written and the
 *   string of `path()`. The other arguments (the lengths of `inset()`, the radius and position of `circle()`, the vertices of
 *   `polygon()`, the commands of `shape()`) are in the matched value itself, typed by the grammar (the function value's `children`); this view
 *   does not repeat them.
 */
typedef struct {
  GMARK_CSS_Shape_Kind kind;
  bool even_odd;                       ///< `fill-rule: evenodd` was written (`polygon()`, `path()`, `shape()`).
  bool fill_rule_written;
  bool has_round;                      ///< `round` was written (`inset()`, `xywh()`, `rect()`, `polygon()`).
  const GMARK_CSS_Value * path;        ///< `path()`: the string.
} GMARK_CSS_Shape;

/**
 * @brief Read a shape from a value matched by `<basic-shape>`.
 *
 * @param allocator NULL for the default (scratch only).
 * @param valid Receives whether the value is a basic-shape function. Written on success. Not NULL.
 * @param out Receives it (zeroed when not valid). Not NULL.
 * @return GMARK_CSS_OK (valid or not); GMARK_CSS_E_INVALID for a NULL argument; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_shape_from_value(const GMARK_CSS_Value * value, const GMARK_Allocator * allocator, bool * valid,
    GMARK_CSS_Shape * out);

/* ---- substitution and generated content ----------------------------------- */

/** @brief Which function of the substitution family. */
typedef enum {
  GMARK_CSS_SUBST_NONE = 0,
  GMARK_CSS_SUBST_VAR, GMARK_CSS_SUBST_ENV, GMARK_CSS_SUBST_ATTR, GMARK_CSS_SUBST_IF, GMARK_CSS_SUBST_FIRST_VALID,
  GMARK_CSS_SUBST_RANDOM, GMARK_CSS_SUBST_RANDOM_ITEM, GMARK_CSS_SUBST_SIBLING_INDEX, GMARK_CSS_SUBST_SIBLING_COUNT,
  GMARK_CSS_SUBST_PROGRESS, GMARK_CSS_SUBST_INHERIT, GMARK_CSS_SUBST_IDENT, GMARK_CSS_SUBST_STRING,
  GMARK_CSS_SUBST_COUNTER, GMARK_CSS_SUBST_COUNTERS, GMARK_CSS_SUBST_CALC_SIZE
} GMARK_CSS_Substitution_Kind;

/** @brief What a substitution function needs before it has a value. */
typedef enum {
  GMARK_CSS_NEEDS_NOTHING = 0,
  GMARK_CSS_NEEDS_VARIABLES,   ///< The custom properties of the element.
  GMARK_CSS_NEEDS_ENVIRONMENT, ///< The user agent's environment variables.
  GMARK_CSS_NEEDS_ELEMENT,     ///< The element: its attributes, its place among its siblings, its counters, its style.
  GMARK_CSS_NEEDS_LAYOUT,      ///< Layout (the intrinsic size `calc-size()` computes with).
  GMARK_CSS_NEEDS_PROPERTY     ///< The grammar of the property the value is in (`first-valid()`).
} GMARK_CSS_Needs;

/** @brief The substitution function of a name, or NONE. */
GMARK_API GMARK_CSS_Substitution_Kind gmark_css_substitution_kind(const char * name, size_t length);

/** @brief What the function needs before it can be resolved (a function that needs the element's context stays unresolved without it). `progress()` and `ident()` need
 *  nothing themselves: their arguments are scanned for the functions that do. */
GMARK_API GMARK_CSS_Needs gmark_css_substitution_needs(GMARK_CSS_Substitution_Kind kind);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_FUNCTION_H
