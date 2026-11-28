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
 * @file css_typed.h
 * @brief CSS Typed OM, the numeric and keyword values: `CSSKeywordValue`, `CSSUnitValue` and the `CSSMathValue` family, with the arithmetic and the type algebra of `CSSNumericValue`.
 *
 * Normative text: CSS Typed OM Level 1 ("Numeric Values", "Numeric Value Typing", "CSSNumericValue Serialization" and the serialization of keyword values), as pinned in
 * tools/css/DRAFTS_SHA256 (HOUDINI_SHA256); the pinned web-platform-tests of css/css-typed-om/stylevalue-subclasses/numeric-objects are the checks. The interfaces are a C object model with the shape of
 * Web IDL, not a script binding: a method that throws in the specification returns a status (see "Exceptions").
 *
 * **Objects.** A value is a retained, immutable-but-for-`value` object (`CSSUnitValue.value` and `CSSKeywordValue.value` are attributes of the interface; the setters are here). An object holds
 * the values it was made of (a math value holds its operands), so it needs no document and no style. Retain and release follow the other objects of the library; an object is not safe to use from
 * two threads at once (its attributes can be set).
 *
 * **Exceptions.** `TypeError` is GMARK_CSS_E_TYPE_ERROR, `RangeError` GMARK_CSS_E_RANGE_ERROR and `SyntaxError` GMARK_CSS_E_SYNTAX; gmark_typed_error_name() names them. GMARK_CSS_E_INVALID is a
 * misuse of the C API (a NULL output), never content.
 *
 * **Units.** A unit is one of the CSS units of Values 4 and 5 whose type is one of the base types of the draft (length, angle, time, frequency, resolution, flex), `number` and `percent`. It is
 * kept in lower case, as the pinned page cssUnitValue.html expects (`new CSSUnitValue(1, 'Q').unit` is `q`, `CSS.Hz(1).unit` is `hz`; Chromium 156 answers the same, and Firefox 158 has no Typed OM).
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_TYPED_H
#define GHOTI_IO_GMARK_CSS_CSS_TYPED_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_cssom_decl.h>
#include <ghoti.io/markup/css/css_property.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A Typed OM value (numeric or keyword). */
typedef struct GMARK_Typed_Value GMARK_Typed_Value;

/** @brief The interface of a value. */
typedef enum {
  GMARK_TYPED_KEYWORD = 0, ///< `CSSKeywordValue`.
  GMARK_TYPED_UNIT,        ///< `CSSUnitValue`.
  GMARK_TYPED_SUM,         ///< `CSSMathSum`.
  GMARK_TYPED_PRODUCT,     ///< `CSSMathProduct`.
  GMARK_TYPED_NEGATE,      ///< `CSSMathNegate`.
  GMARK_TYPED_INVERT,      ///< `CSSMathInvert`.
  GMARK_TYPED_MIN,         ///< `CSSMathMin`.
  GMARK_TYPED_MAX,         ///< `CSSMathMax`.
  GMARK_TYPED_CLAMP,       ///< `CSSMathClamp`.
  GMARK_TYPED_STYLE,       ///< A plain `CSSStyleValue`: a value the draft has no class for ("reify as a CSSStyleValue"): its text, and the property it is a value of.
  GMARK_TYPED_UNPARSED,    ///< `CSSUnparsedValue`: a list of string fragments and variable references.
  GMARK_TYPED_VARREF,      ///< `CSSVariableReferenceValue` (not a `CSSStyleValue`): a variable name and an optional fallback `CSSUnparsedValue`.
  GMARK_TYPED_STRING,      ///< A `USVString` fragment of a `CSSUnparsedValue` (not a Typed OM object of its own).
  GMARK_TYPED_IMAGE,       ///< `CSSImageValue`: an `<image>` (a `url()`, a gradient, `image-set()`...), opaque: its serialization.
  GMARK_TYPED_TRANSFORM,   ///< `CSSTransformValue`: a list of transform components.
  GMARK_TYPED_TRANSLATE,   ///< `CSSTranslate` (kinds _TRANSLATE to _MATRIX are the `CSSTransformComponent`s).
  GMARK_TYPED_ROTATE,      ///< `CSSRotate`.
  GMARK_TYPED_SCALE,       ///< `CSSScale`.
  GMARK_TYPED_SKEW,        ///< `CSSSkew`.
  GMARK_TYPED_SKEWX,       ///< `CSSSkewX`.
  GMARK_TYPED_SKEWY,       ///< `CSSSkewY`.
  GMARK_TYPED_PERSPECTIVE, ///< `CSSPerspective`.
  GMARK_TYPED_MATRIX,      ///< `CSSMatrixComponent`.
  GMARK_TYPED_RGB,         ///< `CSSRGB` (kinds _RGB to _COLOR are the `CSSColorValue`s).
  GMARK_TYPED_HSL,         ///< `CSSHSL`.
  GMARK_TYPED_HWB,         ///< `CSSHWB`.
  GMARK_TYPED_LAB,         ///< `CSSLab`.
  GMARK_TYPED_LCH,         ///< `CSSLCH`.
  GMARK_TYPED_OKLAB,       ///< `CSSOKLab`.
  GMARK_TYPED_OKLCH,       ///< `CSSOKLCH`.
  GMARK_TYPED_COLOR        ///< `CSSColor`: the `color()` function.
} GMARK_Typed_Kind;

/** @brief The base types of a numeric type, in the draft's order (the index of a power in GMARK_Typed_Type::power). */
typedef enum {
  GMARK_TYPED_BASE_LENGTH = 0,
  GMARK_TYPED_BASE_ANGLE,
  GMARK_TYPED_BASE_TIME,
  GMARK_TYPED_BASE_FREQUENCY,
  GMARK_TYPED_BASE_RESOLUTION,
  GMARK_TYPED_BASE_FLEX,
  GMARK_TYPED_BASE_PERCENT,
  GMARK_TYPED_BASE_COUNT ///< The number of base types; not a type.
} GMARK_Typed_Base;

/** @brief `CSSNumericType`: the power of each base type, and the percent hint (-1 for none, else a GMARK_Typed_Base). A power of 0 is not a member of `type()`'s dictionary. */
typedef struct {
  int32_t power[GMARK_TYPED_BASE_COUNT];
  int32_t percent_hint;
} GMARK_Typed_Type;

/** @brief `CSSNumberish`: a number, or a numeric value (when `value` is not NULL, the number is not read). */
typedef struct {
  double number;
  GMARK_Typed_Value * value;
} GMARK_Typed_Numberish;

/** @brief The name of a status as the JavaScript error or DOMException a binding throws: "TypeError", "RangeError", "SyntaxError"; NULL for any other status. */
GMARK_API const char * gmark_typed_error_name(GMARK_CSS_Status status);

/** @brief Retain a value (a count held by the caller). NULL gives NULL. */
GMARK_API GMARK_Typed_Value * gmark_typed_retain(GMARK_Typed_Value * value);

/** @brief Release a count; the value (and the operands it holds) is freed with the last. NULL is ignored. */
GMARK_API void gmark_typed_release(GMARK_Typed_Value * value);

/** @brief The interface of a value. */
GMARK_API GMARK_Typed_Kind gmark_typed_kind(const GMARK_Typed_Value * value);

/** @brief Whether a value is a `CSSNumericValue` (a unit value or a math value). */
GMARK_API bool gmark_typed_is_numeric(const GMARK_Typed_Value * value);

/** @brief `new CSSKeywordValue(value)`: "If |value| is the empty string, throw a TypeError" (GMARK_CSS_E_TYPE_ERROR). The text is copied. */
GMARK_API GMARK_CSS_Status gmark_typed_keyword_new(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_Typed_Value ** out);

/** @brief `CSSKeywordValue.value`: the text, valid until the value changes or is freed (NUL-terminated); `*length` receives its length when not NULL. NULL for a value that is not a keyword. */
GMARK_API const char * gmark_typed_keyword_value(const GMARK_Typed_Value * value, size_t * length);

/** @brief Set `CSSKeywordValue.value`; the empty text is GMARK_CSS_E_TYPE_ERROR as for the constructor. */
GMARK_API GMARK_CSS_Status gmark_typed_keyword_set_value(GMARK_Typed_Value * value, const char * text, size_t length);

/** @brief `new CSSUnitValue(value, unit)` (and the factory functions of `CSS`, `CSS.px(5)` being unit `px`): a unit the draft has no type for is GMARK_CSS_E_TYPE_ERROR. The unit is kept in lower case. */
GMARK_API GMARK_CSS_Status gmark_typed_unit_new(const GMARK_Allocator * allocator, double number, const char * unit, size_t length, GMARK_Typed_Value ** out);

/** @brief `CSSUnitValue.value`. 0 for a value that is not a unit value. */
GMARK_API double gmark_typed_unit_value(const GMARK_Typed_Value * value);

/** @brief Set `CSSUnitValue.value`. GMARK_CSS_E_INVALID for a value that is not a unit value. */
GMARK_API GMARK_CSS_Status gmark_typed_unit_set_value(GMARK_Typed_Value * value, double number);

/** @brief `CSSUnitValue.unit`: the unit in lower case (`number`, `percent`, `px`...), NUL-terminated, valid while the value lives. NULL for a value that is not a unit value. */
GMARK_API const char * gmark_typed_unit_name(const GMARK_Typed_Value * value);

/**
 * @brief The constructors of the math values: `new CSSMathSum(...args)`, `CSSMathProduct`, `CSSMathMin`, `CSSMathMax` (kind GMARK_TYPED_SUM, _PRODUCT, _MIN, _MAX) of `count` numberish values,
 * `CSSMathNegate(arg)` and `CSSMathInvert(arg)` (kinds _NEGATE, _INVERT; `count` 1) and `CSSMathClamp(lower, value, upper)` (kind _CLAMP; `count` 3).
 *
 * "If |args| is empty, throw a SyntaxError" (no arguments to a sum, a product, a min or a max); "if the types cannot be added (or multiplied, for a product), throw a TypeError". The operands are
 * retained.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_SYNTAX; GMARK_CSS_E_TYPE_ERROR; GMARK_CSS_E_INVALID (a kind that is not a math value, a wrong count); GMARK_CSS_E_OOM; GMARK_CSS_E_LIMIT_MATH_NODES.
 */
GMARK_API GMARK_CSS_Status gmark_typed_math_new(const GMARK_Allocator * allocator, GMARK_Typed_Kind kind, const GMARK_Typed_Numberish * args, size_t count, GMARK_Typed_Value ** out);

/** @brief `CSSMathValue.operator`: "sum", "product", "negate", "invert", "min", "max" or "clamp"; NULL for a value that is not a math value. */
GMARK_API const char * gmark_typed_math_operator(const GMARK_Typed_Value * value);

/** @brief The number of operands of a math value (`values.length`, 1 for `value` of a negate and an invert, 3 for a clamp: lower, value, upper); 0 for another value. */
GMARK_API size_t gmark_typed_math_count(const GMARK_Typed_Value * value);

/** @brief The operand at an index (borrowed: retain it to keep it past the value), or NULL past the end. */
GMARK_API GMARK_Typed_Value * gmark_typed_math_at(const GMARK_Typed_Value * value, size_t index);

/**
 * @brief `CSSNumericValue.add()`, `sub()`, `mul()`, `div()`, `min()` and `max()` (the `op`): a new value from `this` and the arguments. An invalid combination is GMARK_CSS_E_TYPE_ERROR (types that
 * cannot be added or multiplied), and the inversion of a number that is 0 or -0 GMARK_CSS_E_RANGE_ERROR.
 */
typedef enum { GMARK_TYPED_OP_ADD = 0, GMARK_TYPED_OP_SUB, GMARK_TYPED_OP_MUL, GMARK_TYPED_OP_DIV, GMARK_TYPED_OP_MIN, GMARK_TYPED_OP_MAX } GMARK_Typed_Op;

GMARK_API GMARK_CSS_Status gmark_typed_numeric_op(GMARK_Typed_Value * self, GMARK_Typed_Op op, const GMARK_Typed_Numberish * args, size_t count, GMARK_Typed_Value ** out);

/** @brief `CSSNumericValue.equals()`: whether every argument is an equal numeric value to `this` (exact structure: the order of the operands counts). */
GMARK_API GMARK_CSS_Status gmark_typed_numeric_equals(const GMARK_Typed_Value * self, const GMARK_Typed_Numberish * args, size_t count, bool * out);

/** @brief `CSSNumericValue.type()`: the type of a numeric value. GMARK_CSS_E_TYPE_ERROR for a math value whose operands cannot be combined (not reachable through the constructors, which check). */
GMARK_API GMARK_CSS_Status gmark_typed_numeric_type(const GMARK_Typed_Value * self, GMARK_Typed_Type * out);

/** @brief `CSSNumericValue.to(unit)`: GMARK_CSS_E_SYNTAX for a unit that has no type, GMARK_CSS_E_TYPE_ERROR when the value has no sum value, has more than one term or is not compatible with the unit. */
GMARK_API GMARK_CSS_Status gmark_typed_numeric_to(const GMARK_Typed_Value * self, const char * unit, size_t length, GMARK_Typed_Value ** out);

/**
 * @brief `CSSNumericValue.toSum(...units)`: a `CSSMathSum` of unit values, the units of the sum value sorted by unit when none is asked for, else one value of each asked unit (0 when absent).
 * GMARK_CSS_E_SYNTAX for a unit that has no type, GMARK_CSS_E_TYPE_ERROR for a value with no sum value or with a term that is in none of the units.
 */
GMARK_API GMARK_CSS_Status gmark_typed_numeric_to_sum(const GMARK_Typed_Value * self, const char * const * units, const size_t * lengths, size_t count, GMARK_Typed_Value ** out);

/** @brief `CSSStyleValue.toString()`: "serialize a CSSKeywordValue", "serialize a CSSNumericValue" (a unit value: the number then its unit; a math value: `calc(...)`, `min(...)`...). The text is allocated with the value's allocator; free it with gmark_typed_string_free(). */
GMARK_API GMARK_CSS_Status gmark_typed_to_string(const GMARK_Typed_Value * value, char ** out, size_t * length);

/** @brief Free text from gmark_typed_to_string() (through the allocator of the value it came from, which the caller passes: NULL for the default). */
GMARK_API void gmark_typed_string_free(const GMARK_Allocator * allocator, char * text);

/** @brief A plain `CSSStyleValue` ("reify as a CSSStyleValue"): its serialization and the property it is a value of (`[[associatedProperty]]`, the empty text for none). Both are copied. */
GMARK_API GMARK_CSS_Status gmark_typed_style_new(const GMARK_Allocator * allocator, const char * property, size_t property_length, const char * text, size_t length, GMARK_Typed_Value ** out);

/** @brief The associated property of a plain `CSSStyleValue`, NUL-terminated and valid while the value lives; NULL for another kind. */
GMARK_API const char * gmark_typed_style_property(const GMARK_Typed_Value * value);

/** @brief A `CSSImageValue` ("reify an image", "reify a url"): an opaque object that holds the serialization of the `<image>`, copied. A relative url is not resolved: that is for computation. */
GMARK_API GMARK_CSS_Status gmark_typed_image_new(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_Typed_Value ** out);

/* ---- CSSTransformValue and the CSSTransformComponents -------------------------------------------------------------------------------------------- */

/**
 * @brief Whether a numeric value matches a production ("CSSNumericValue/match"): `base` is a GMARK_Typed_Base for `<length>`, `<angle>`, `<time>`, `<frequency>`, `<resolution>` or `<flex>`,
 * GMARK_TYPED_BASE_PERCENT for `<percentage>`, or GMARK_TYPED_BASE_COUNT for `<number>`. With `percentages` the context allows percentages that resolve against that base (`<length-percentage>`
 * is a length with them, or a percentage): the percent hint may then be that base as well (for `<percentage>` and `<number>`, "percent"); without, it must be null.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID (not a numeric value), or GMARK_CSS_E_TYPE_ERROR (a math value whose operands cannot be combined; not reachable through the constructors).
 */
GMARK_API GMARK_CSS_Status gmark_typed_numeric_matches(const GMARK_Typed_Value * value, GMARK_Typed_Base base, bool percentages, bool * out);

/** @brief Which operand of a transform component: the slot index of gmark_typed_component_get() and _set(). translate: X, Y, Z; rotate: X, Y, Z, ANGLE; scale: X, Y, Z; skew: AX, AY; skewX: AX; skewY: AY; perspective: LENGTH. */
typedef enum {
  GMARK_TYPED_SLOT_X = 0, GMARK_TYPED_SLOT_Y = 1, GMARK_TYPED_SLOT_Z = 2, GMARK_TYPED_SLOT_ANGLE = 3,
  GMARK_TYPED_SLOT_AX = 0, GMARK_TYPED_SLOT_AY = 1,
  GMARK_TYPED_SLOT_LENGTH = 0
} GMARK_Typed_Slot;

/** @brief Whether a value is a `CSSTransformComponent` (kind _TRANSLATE to _MATRIX). */
GMARK_API bool gmark_typed_is_transform_component(const GMARK_Typed_Value * value);

/** @brief `new CSSTranslate(x, y[, z])`: GMARK_CSS_E_TYPE_ERROR when x or y does not match `<length-percentage>` or z (NULL: not passed, so 2D, z `0px`) does not match `<length>`. The operands are retained. */
GMARK_API GMARK_CSS_Status gmark_typed_translate_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * x, GMARK_Typed_Value * y, GMARK_Typed_Value * z, GMARK_Typed_Value ** out);

/** @brief `new CSSRotate(angle)`: 2D, the axis (0, 0, 1). GMARK_CSS_E_TYPE_ERROR when the angle does not match `<angle>`. */
GMARK_API GMARK_CSS_Status gmark_typed_rotate_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * angle, GMARK_Typed_Value ** out);

/** @brief `new CSSRotate(x, y, z, angle)`: 3D; the axis are numberish and must match `<number>`. */
GMARK_API GMARK_CSS_Status gmark_typed_rotate3d_new(const GMARK_Allocator * allocator, const GMARK_Typed_Numberish * x, const GMARK_Typed_Numberish * y, const GMARK_Typed_Numberish * z, GMARK_Typed_Value * angle,
    GMARK_Typed_Value ** out);

/** @brief `new CSSScale(x, y[, z])`: numberish, matching `<number>`; with `z` NULL it is 2D and z is 1. */
GMARK_API GMARK_CSS_Status gmark_typed_scale_new(const GMARK_Allocator * allocator, const GMARK_Typed_Numberish * x, const GMARK_Typed_Numberish * y, const GMARK_Typed_Numberish * z, GMARK_Typed_Value ** out);

/** @brief `new CSSSkew(ax, ay)`, `new CSSSkewX(ax)`, `new CSSSkewY(ay)` (`kind` _SKEW, _SKEWX, _SKEWY; `a` is the second angle of a _SKEW, else ignored): angles. Always 2D. */
GMARK_API GMARK_CSS_Status gmark_typed_skew_new(const GMARK_Allocator * allocator, GMARK_Typed_Kind kind, GMARK_Typed_Value * first, GMARK_Typed_Value * second, GMARK_Typed_Value ** out);

/** @brief `new CSSPerspective(length)`: a numeric value matching `<length>`, or a keyword value that is `none` (ASCII case-insensitive). Always 3D. */
GMARK_API GMARK_CSS_Status gmark_typed_perspective_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * length, GMARK_Typed_Value ** out);

/**
 * @brief `new CSSMatrixComponent(matrix, options)`: `m` is a `DOMMatrixReadOnly`'s sixteen numbers in its order (m11, m12, m13, m14, m21 ... m44) and `matrix_is_2d` its `is2D`; `is2d_option` is the
 * `is2D` field of the options when there is one (NULL: the matrix's).
 */
GMARK_API GMARK_CSS_Status gmark_typed_matrix_new(const GMARK_Allocator * allocator, const double m[16], bool matrix_is_2d, const bool * is2d_option, GMARK_Typed_Value ** out);

/** @brief `new CSSTransformValue(transforms)`: GMARK_CSS_E_TYPE_ERROR for none, or a member that is not a component. Retained. */
GMARK_API GMARK_CSS_Status gmark_typed_transform_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * const * components, size_t count, GMARK_Typed_Value ** out);

/** @brief `CSSTransformValue.length`; 0 for another kind. */
GMARK_API size_t gmark_typed_transform_length(const GMARK_Typed_Value * value);

/** @brief The component at an index (borrowed), or NULL. */
GMARK_API GMARK_Typed_Value * gmark_typed_transform_at(const GMARK_Typed_Value * value, size_t index);

/** @brief The indexed setter: replace, or append at the length. GMARK_CSS_E_RANGE_ERROR past the length, GMARK_CSS_E_TYPE_ERROR for a non-component. */
GMARK_API GMARK_CSS_Status gmark_typed_transform_set(GMARK_Typed_Value * value, size_t index, GMARK_Typed_Value * component);

/** @brief `CSSTransformValue.is2D` (every component's) and `CSSTransformComponent.is2D`; a component's setter does nothing for a skew and a perspective ("always 2D", "always 3D"). */
GMARK_API bool gmark_typed_transform_is_2d(const GMARK_Typed_Value * value);
GMARK_API bool gmark_typed_component_is_2d(const GMARK_Typed_Value * component);
GMARK_API GMARK_CSS_Status gmark_typed_component_set_is_2d(GMARK_Typed_Value * component, bool is_2d);

/** @brief An operand of a component (borrowed), or NULL for a slot the kind has not. */
GMARK_API GMARK_Typed_Value * gmark_typed_component_get(const GMARK_Typed_Value * component, GMARK_Typed_Slot slot);

/**
 * @brief The setter of an operand (a numberish is rectified): the same checks as the constructor. For a perspective's length pass a numeric or keyword value in `value`. Retained.
 */
GMARK_API GMARK_CSS_Status gmark_typed_component_set(GMARK_Typed_Value * component, GMARK_Typed_Slot slot, const GMARK_Typed_Numberish * value);

/** @brief The matrix of a `CSSMatrixComponent` (`m` receives its sixteen numbers) and its setter (`is2D` of the component kept). */
GMARK_API GMARK_CSS_Status gmark_typed_matrix_get(const GMARK_Typed_Value * component, double m[16]);
GMARK_API GMARK_CSS_Status gmark_typed_matrix_set(GMARK_Typed_Value * component, const double m[16]);

/**
 * @brief `toMatrix()` of a component or a transform value: the equivalent 4x4 matrix of css-transforms-1 in `DOMMatrix` order, and its `is2D`. GMARK_CSS_E_TYPE_ERROR when a length is not in a unit
 * compatible with `px` (`em`, a percentage), as the draft says.
 */
GMARK_API GMARK_CSS_Status gmark_typed_to_matrix(const GMARK_Typed_Value * value, double m[16], bool * is_2d);

/* ---- CSSColorValue and its subclasses ------------------------------------------------------------------------------------------------------------ */

/** @brief The kinds of a color value are GMARK_TYPED_RGB (`CSSRGB`), _HSL, _HWB, _LAB, _LCH, _OKLAB, _OKLCH and _COLOR (`CSSColor`, the `color()` function). */
GMARK_API bool gmark_typed_is_color(const GMARK_Typed_Value * value);

/** @brief What a color channel argument is: a number, a string (a `CSSKeywordish`) or a value (a numeric or keyword value); the unions of the draft's `CSSColorRGBComp`, `CSSColorPercent`, `CSSColorNumber` and `CSSColorAngle`. */
typedef enum { GMARK_TYPED_CHANNEL_NUMBER = 0, GMARK_TYPED_CHANNEL_STRING, GMARK_TYPED_CHANNEL_VALUE } GMARK_Typed_Channel_Kind;

typedef struct {
  GMARK_Typed_Channel_Kind kind;
  double number;          ///< NUMBER.
  const char * text;      ///< STRING: not terminated.
  size_t length;
  GMARK_Typed_Value * value; ///< VALUE: retained when the color is made.
} GMARK_Typed_Channel;

/**
 * @brief The constructors of the color classes: `new CSSRGB(r, g, b, alpha)`, `CSSHSL(h, s, l, alpha)`, `CSSHWB(h, w, b, alpha)`, `CSSLab(l, a, b, alpha)`, `CSSLCH(l, c, h, alpha)`,
 * `CSSOKLab(l, a, b, alpha)` and `CSSOKLCH(l, c, h, alpha)` (`kind` _RGB to _OKLCH). Each channel is "rectified" as the draft says (a number is a percentage of 100 times its value for a
 * `CSSColorRGBComp`, `CSSColorPercent`; a number for a `CSSColorNumber`; degrees for a `CSSColorAngle`; `none` is the one keyword). `alpha` NULL is 1 (100%).
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_SYNTAX for a channel of the wrong type (a missing one, a keyword that is not `none`, a numeric value of another type: the pinned pages expect it for an angle too,
 * where the draft's last step says TypeError); GMARK_CSS_E_TYPE_ERROR for a `CSSHWB` hue that is not a numeric value (its IDL type is `CSSNumericValue`).
 */
GMARK_API GMARK_CSS_Status gmark_typed_color_new(const GMARK_Allocator * allocator, GMARK_Typed_Kind kind, const GMARK_Typed_Channel * c0, const GMARK_Typed_Channel * c1, const GMARK_Typed_Channel * c2,
    const GMARK_Typed_Channel * alpha, GMARK_Typed_Value ** out);

/** @brief `new CSSColor(colorSpace, channels, alpha)`: the space a keyword (string or keyword value), the channels `CSSColorPercent`s. */
GMARK_API GMARK_CSS_Status gmark_typed_color_function_new(const GMARK_Allocator * allocator, const GMARK_Typed_Channel * color_space, const GMARK_Typed_Channel * channels, size_t count,
    const GMARK_Typed_Channel * alpha, GMARK_Typed_Value ** out);

/** @brief The channel at a slot (0 to 2; 3 is the alpha) of a color (borrowed), or NULL: for a `CSSColor` the slots are its channels from 0 and 3 is still the alpha. */
GMARK_API GMARK_Typed_Value * gmark_typed_color_get(const GMARK_Typed_Value * color, size_t slot);

/** @brief The setter of a channel: rectified as by the constructor; the same errors. */
GMARK_API GMARK_CSS_Status gmark_typed_color_set(GMARK_Typed_Value * color, size_t slot, const GMARK_Typed_Channel * value);

/** @brief `CSSColor.colorSpace` (a keyword value, borrowed) and its setter; `channels.length`; set at an index (appending at the length) and delete at an index. */
GMARK_API GMARK_Typed_Value * gmark_typed_color_space(const GMARK_Typed_Value * color);
GMARK_API GMARK_CSS_Status gmark_typed_color_set_space(GMARK_Typed_Value * color, const GMARK_Typed_Channel * color_space);
GMARK_API size_t gmark_typed_color_channel_count(const GMARK_Typed_Value * color);
GMARK_API GMARK_CSS_Status gmark_typed_color_channel_set(GMARK_Typed_Value * color, size_t index, const GMARK_Typed_Channel * value);
GMARK_API GMARK_CSS_Status gmark_typed_color_channel_delete(GMARK_Typed_Value * color, size_t index);

/**
 * @brief `CSSColorValue.parse(cssText)`: the text read as a `<color>` and reified ("reify a color value"): `rgb()`, `rgba()`, a hex color, a named color and `transparent` are a `CSSRGB` (the channels as written, the
 * alpha as a percentage), `hsl()`, `hwb()`, `lab()`, `lch()`, `oklab()` and `oklch()` the class of the function, `color()` a `CSSColor`, `currentcolor` and the system colors a keyword value (lower case),
 * and a color that has no class (`color-mix()`, a relative color) a plain `CSSStyleValue`. GMARK_CSS_E_SYNTAX for text that is not a color.
 */
GMARK_API GMARK_CSS_Status gmark_typed_color_parse(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_Typed_Value ** out);

/* ---- StylePropertyMap ---------------------------------------------------------------------------------------------------------------------------- */

/**
 * @brief A value given to `set()` and `append()`: a `CSSStyleValue` (`value`), or a string (`value` NULL: `text`, not terminated).
 */
typedef struct {
  GMARK_Typed_Value * value;
  const char * text;
  size_t length;
} GMARK_Typed_Map_Arg;

/*
 * The `StylePropertyMap` of a declaration (css_cssom_decl.h): `Element.attributeStyleMap` is the map of the element's inline declaration (gmark_cssom_inline_style()), `CSSStyleRule.styleMap` the map of the rule's
 * (the rule's `style`). Each function takes the declaration and answers with the status a binding would throw: GMARK_CSS_E_TYPE_ERROR for a property that is not valid, a value that does not match its grammar
 * and the other TypeErrors of the draft, GMARK_CSS_E_NO_MODIFICATION for a declaration that is read only. A property is lower-cased unless it is a custom property name.
 */

/** @brief `get(property)`: the first iteration of the property's value, reified as `gmark_typed_parse()` does, or NULL in `*out` (`undefined`) when the declaration does not have it. A shorthand is there when it is written out whole. */
GMARK_API GMARK_CSS_Status gmark_typed_map_get(const GMARK_Allocator * allocator, GMARK_CSSOM_Decl * decl, const char * property, size_t property_length, GMARK_Typed_Value ** out);

/** @brief `getAll(property)`: every iteration (`*count` 0 and `*out` NULL when the declaration does not have the property). Free with gmark_typed_list_free(). */
GMARK_API GMARK_CSS_Status gmark_typed_map_get_all(const GMARK_Allocator * allocator, GMARK_CSSOM_Decl * decl, const char * property, size_t property_length, GMARK_Typed_Value *** out, size_t * count);

/** @brief `has(property)`. */
GMARK_API GMARK_CSS_Status gmark_typed_map_has(GMARK_CSSOM_Decl * decl, const char * property, size_t property_length, bool * out);

/** @brief `size`: the number of declarations, as `length` counts them (a shorthand written out is its longhands). */
GMARK_API GMARK_CSS_Status gmark_typed_map_size(GMARK_CSSOM_Decl * decl, size_t * out);

/** @brief The key of the `index`th entry in the declaration's order, for iterating (`entries()`, `keys()`, `values()`): the name in a new buffer (release it with gmark_cssom_buffer_free()), the empty string past the end. */
GMARK_API GMARK_CSS_Status gmark_typed_map_key_at(GMARK_CSSOM_Decl * decl, size_t index, char ** out, size_t * out_length);

/**
 * @brief `set(property, ...values)`: replace the declaration with the values ("create an internal representation" for each: a plain `CSSStyleValue` of another property, an unparsed value among two or more, a value
 * that does not match the property's grammar, and more than one value for a property that is not list-valued are a TypeError; a unit value outside the range of the grammar is accepted as a calculation of itself).
 * With no values the property is removed.
 */
GMARK_API GMARK_CSS_Status gmark_typed_map_set(GMARK_CSSOM_Decl * decl, const char * property, size_t property_length, const GMARK_Typed_Map_Arg * values, size_t count);

/** @brief `append(property, ...values)`: only for a list-valued property whose value has no `var()`, and no unparsed value. */
GMARK_API GMARK_CSS_Status gmark_typed_map_append(GMARK_CSSOM_Decl * decl, const char * property, size_t property_length, const GMARK_Typed_Map_Arg * values, size_t count);

/** @brief `delete(property)` (a shorthand removes its longhands) and `clear()`. */
GMARK_API GMARK_CSS_Status gmark_typed_map_delete(GMARK_CSSOM_Decl * decl, const char * property, size_t property_length);
GMARK_API GMARK_CSS_Status gmark_typed_map_clear(GMARK_CSSOM_Decl * decl);

/*
 * `Element.computedStyleMap()` ("Computed StylePropertyMap"): the map of the computed values of an element, over the computed declaration gmark_cssom_computed_style() returns for it (the declaration is
 * live, so the map is). The values are the *computed* values, not the resolved values `getComputedStyle()` gives (a `width` of `50%` stays `50%`, a computed length is in its canonical unit). The entries are every
 * longhand the library computes (the standard names in increasing order, the vendor-prefixed after them), then the custom properties that have a value, in increasing code-point order; a shorthand is
 * there too, as a plain `CSSStyleValue`. An element with no style (disconnected, not rendered) has no entries. Errors as for the declared maps; GMARK_CSS_E_INVALID for a declaration that is not a computed one.
 */

/** @brief `get()`, `getAll()` and `has()` of a computed map: as gmark_typed_map_get(), gmark_typed_map_get_all() and gmark_typed_map_has(). */
GMARK_API GMARK_CSS_Status gmark_typed_computed_get(const GMARK_Allocator * allocator, GMARK_CSSOM_Decl * decl, const char * property, size_t property_length, GMARK_Typed_Value ** out);
GMARK_API GMARK_CSS_Status gmark_typed_computed_get_all(const GMARK_Allocator * allocator, GMARK_CSSOM_Decl * decl, const char * property, size_t property_length, GMARK_Typed_Value *** out, size_t * count);
GMARK_API GMARK_CSS_Status gmark_typed_computed_has(GMARK_CSSOM_Decl * decl, const char * property, size_t property_length, bool * out);

/** @brief The keys of the map in its order (`size` is `*count`, and `entries()`, `keys()` and `values()` iterate them), each a NUL-terminated name; free the array with gmark_typed_keys_free(). */
GMARK_API GMARK_CSS_Status gmark_typed_computed_keys(const GMARK_Allocator * allocator, GMARK_CSSOM_Decl * decl, char *** out, size_t * count);

/** @brief Free the keys of gmark_typed_computed_keys() (the allocator they were made with, NULL for the default). */
GMARK_API void gmark_typed_keys_free(const GMARK_Allocator * allocator, char ** keys, size_t count);

/**
 * @brief "Reify" the value a declaration has (css_property.h: the result of parsing it, or the value of a computed style) as the Typed OM object the draft says its property gets
 * (the section "Property-specific Rules", read by tools/css/gen-typed-reify.py into the rules of the library): a keyword value, a unit or math value, or a plain `CSSStyleValue`.
 *
 * A CSS-wide keyword (`inherit`, `initial`, `unset`, `revert`...) is a keyword value for every property. An `<image>` or a `url()` is a `CSSImageValue`, a `<position>` a plain `CSSStyleValue` ("Dropped CSSPositionValue from this level" in the draft's changes), and a value no rule of the property takes is "reified as a CSSStyleValue" ("Unrepresentable
 * Values"). A *computed* value is reified with the canonical unit of its type, which the computed value already has.
 *
 * A value with a `var()` (outcome PENDING) is a `CSSUnparsedValue` whatever the property, a registered custom property's value is one too, and a property the draft names no rule for (a shorthand)
 * is a plain `CSSStyleValue`. For a list-valued property the value is the first iteration ("reify the first item", what `get()` answers); gmark_typed_reify_all() has them all.
 *
 * @param property The property name, lower case, not NUL-terminated.
 * @param value The parsed value: outcome VALID, WIDE or PENDING.
 * @param computed Whether the value is a computed one.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a value that is not VALID, WIDE or PENDING, or has no value); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_typed_reify(const GMARK_Allocator * allocator, const char * property, size_t property_length, const GMARK_CSS_Property_Value * value, bool computed,
    GMARK_Typed_Value ** out);

/**
 * @brief The iterations of a declaration's value, each reified (what `getAll()` answers): one for each item of a comma-separated list, one otherwise. `*out` is an array of `*count` values (never
 * empty); free it with gmark_typed_list_free(). Errors as gmark_typed_reify().
 */
GMARK_API GMARK_CSS_Status gmark_typed_reify_all(const GMARK_Allocator * allocator, const char * property, size_t property_length, const GMARK_CSS_Property_Value * value, bool computed,
    GMARK_Typed_Value *** out, size_t * count);

/** @brief Release a list of values and the list (the allocator it was made with, NULL for the default). A NULL list is ignored. */
GMARK_API void gmark_typed_list_free(const GMARK_Allocator * allocator, GMARK_Typed_Value ** values, size_t count);

/**
 * @brief `CSSStyleValue.parse()` and `parseAll()` ("parse a CSSStyleValue"): the text read as a value of the property, and reified. The property is lower-cased unless it is a custom property name;
 * a name the registry does not know, a value the property does not take, and an empty value of a custom property are GMARK_CSS_E_TYPE_ERROR (the `TypeError` of the draft). A custom property's value is
 * a `CSSUnparsedValue`. With `multiple` false `*count` is 1; with it true a list-valued longhand gives one value for each item of its top-level comma list.
 *
 * @param registry The registry that says what the properties are. Not NULL.
 * @return GMARK_CSS_OK, GMARK_CSS_E_TYPE_ERROR, GMARK_CSS_E_INVALID, GMARK_CSS_E_OOM, or a limit of the parser. Free `*out` with gmark_typed_list_free().
 */
GMARK_API GMARK_CSS_Status gmark_typed_parse(const GMARK_Allocator * allocator, const GMARK_CSS_Registry * registry, const char * property, size_t property_length, const char * text, size_t length,
    bool multiple, GMARK_Typed_Value *** out, size_t * count);

/**
 * @brief `CSSNumericValue.parse(cssText)`: a number, a percentage or a dimension token as a unit value ("reify a numeric value"). GMARK_CSS_E_SYNTAX for anything else, a dimension with a unit that
 * has no type included.
 */
GMARK_API GMARK_CSS_Status gmark_typed_numeric_parse(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_Typed_Value ** out);

/* ---- CSSUnparsedValue and CSSVariableReferenceValue ------------------------------------------------------------------------------------------------ */

/** @brief A string fragment (`USVString`) of an unparsed value: copied. The empty string is a fragment. Free it with gmark_typed_release() like every value; read it with gmark_typed_string_text(). */
GMARK_API GMARK_CSS_Status gmark_typed_string_new(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_Typed_Value ** out);

/** @brief The text of a fragment (NUL-terminated, valid while the value lives; its length in `length` when not NULL); NULL for another kind. */
GMARK_API const char * gmark_typed_string_text(const GMARK_Typed_Value * value, size_t * length);

/**
 * @brief `new CSSUnparsedValue(members)`: the fragments (kind _STRING or _VARREF, retained, in order; a value shared by two places is allowed). GMARK_CSS_E_TYPE_ERROR for a member of another kind.
 */
GMARK_API GMARK_CSS_Status gmark_typed_unparsed_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * const * members, size_t count, GMARK_Typed_Value ** out);

/** @brief `CSSUnparsedValue.length`; 0 for another kind. */
GMARK_API size_t gmark_typed_unparsed_length(const GMARK_Typed_Value * value);

/** @brief The fragment at an index (borrowed), or NULL past the end and for another kind (the indexed getter's `undefined`). */
GMARK_API GMARK_Typed_Value * gmark_typed_unparsed_at(const GMARK_Typed_Value * value, size_t index);

/**
 * @brief The indexed setter: replace the fragment at an index, or append when the index is the length ("set the value of a new indexed property"). GMARK_CSS_E_RANGE_ERROR for an index past the length,
 * GMARK_CSS_E_TYPE_ERROR for a member that is not a fragment, or that holds `value` (a fallback that held the value that holds it would be a cycle, which no serialization or release could end: the draft
 * says nothing about it and the pinned crash test only asks that it does not crash), GMARK_CSS_E_INVALID for a value that is not an unparsed value. The member is retained.
 */
GMARK_API GMARK_CSS_Status gmark_typed_unparsed_set(GMARK_Typed_Value * value, size_t index, GMARK_Typed_Value * member);

/**
 * @brief `new CSSVariableReferenceValue(variable, fallback)`: GMARK_CSS_E_TYPE_ERROR when `variable` is not a custom property name (`--` and at least one more code point), or the fallback is not an
 * unparsed value. The fallback (NULL for none) is retained.
 */
GMARK_API GMARK_CSS_Status gmark_typed_varref_new(const GMARK_Allocator * allocator, const char * variable, size_t length, GMARK_Typed_Value * fallback, GMARK_Typed_Value ** out);

/** @brief `CSSVariableReferenceValue.variable` (NUL-terminated, valid until it is set again or the value dies); NULL for another kind. */
GMARK_API const char * gmark_typed_varref_variable(const GMARK_Typed_Value * value, size_t * length);

/** @brief The setter of `variable`: GMARK_CSS_E_TYPE_ERROR (and no change) for a text that is not a custom property name. */
GMARK_API GMARK_CSS_Status gmark_typed_varref_set_variable(GMARK_Typed_Value * value, const char * variable, size_t length);

/** @brief `CSSVariableReferenceValue.fallback` (borrowed), or NULL for none and for another kind. */
GMARK_API GMARK_Typed_Value * gmark_typed_varref_fallback(const GMARK_Typed_Value * value);

/**
 * @brief "Reify a list of component values": the text read as component values, every `var()` reference (at any depth of functions and blocks) a variable reference with the fallback reified the same way,
 * the maximal runs of the rest each a string of their serialization. GMARK_CSS_E_SYNTAX for text that is not a list of component values, GMARK_CSS_E_LIMIT_DEPTH for references nested past the limit.
 */
GMARK_API GMARK_CSS_Status gmark_typed_unparsed_from_text(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_Typed_Value ** out);

#ifdef __cplusplus
}
#endif

#endif
