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

#ifndef GHOTI_IO_GMARK_SRC_CSS_TYPED_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_TYPED_INTERNAL_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_math.h>
#include <ghoti.io/markup/css/css_typed.h>

/// The deepest tree of math values (a value made of values made of values...): the algorithms below recurse on it, so a value deeper than this is refused when it is made.
#define TYPED_MAX_DEPTH 256
/// The most terms a sum value may hold, and the most units in the map of one term.
#define TYPED_MAX_TERMS 4096
#define TYPED_MAX_UNITS 16
#define TYPED_UNIT_BYTES 16

struct GMARK_Typed_Value {
  GMARK_Allocator alloc;
  size_t refs;
  GMARK_Typed_Kind kind;
  size_t depth;                      ///< 1 for a leaf; 1 + the deepest operand for a math value.
  double number;                     ///< `CSSUnitValue.value`.
  char unit[TYPED_UNIT_BYTES];       ///< `CSSUnitValue.unit`, in lower case.
  char * text;                       ///< `CSSKeywordValue.value`; the serialization of a plain CSSStyleValue.
  char * property;                   ///< A plain CSSStyleValue: its associated property.
  bool is_2d;                        ///< A transform component: `is2D`.
  bool from_cssom;                   ///< A value reified from a declaration, not made by a constructor: it serializes as the CSSOM writes its value where the draft's constructor rules differ.
  double * matrix;                   ///< A `CSSMatrixComponent`: sixteen numbers in DOMMatrix order.
  size_t text_length;
  char * exact;                      ///< A plain CSSStyleValue or an image: the text with every digit of its numbers, which a declaration made of it is read from; NULL when `text` has them.
  size_t exact_length;
  GMARK_Typed_Value ** items;        ///< The operands of a math value.
  size_t count;
};

/// Give a value made of text with every digit (`text`) the text it is shown as; the first is kept as `exact`. Nothing happens when they are the same.
GMARK_INTERNAL_API GMARK_CSS_Status typed_set_shown(GMARK_Typed_Value * value, const char * shown, size_t length);

/// "Rectify a numberish value": a retained numeric value (a number is a unit value `number`); GMARK_CSS_E_TYPE_ERROR for a value that is not numeric (typed_numeric.c).
GMARK_INTERNAL_API GMARK_CSS_Status typed_rectify(const GMARK_Allocator * allocator, const GMARK_Typed_Numberish * n, GMARK_Typed_Value ** out);

/// The serialization of a transform value or component (typed_transform.c); the text is allocated with the value's allocator.
GMARK_INTERNAL_API GMARK_CSS_Status typed_transform_serialize(const GMARK_Typed_Value * value, char ** out, size_t * length);
/// As typed_transform_serialize(); with `declaration` the text is the one written into a declaration (a perspective length is wrapped in calc() only when it is below 0).
GMARK_INTERNAL_API GMARK_CSS_Status typed_transform_serialize_decl(const GMARK_Typed_Value * value, bool declaration, char ** out, size_t * length);

/// The serialization of a color value (typed_color.c); the text is allocated with the value's allocator.
GMARK_INTERNAL_API GMARK_CSS_Status typed_color_serialize(const GMARK_Typed_Value * value, char ** out, size_t * length);

/// A new value of `kind` with one reference (typed_numeric.c).
GMARK_INTERNAL_API GMARK_Typed_Value * typed_node_new(const GMARK_Allocator * allocator, GMARK_Typed_Kind kind);

/// "reify a math expression" from a calculation of the math layer (typed_numeric.c).
GMARK_INTERNAL_API GMARK_CSS_Status typed_reify_math(const GMARK_Allocator * allocator, const GMARK_CSS_Math * math, GMARK_Typed_Value ** out);

/// Whether (`*need`; GMARK_CSS_OK, or GMARK_CSS_E_OOM) two fragments of text written one after the other (an unparsed value's strings, a string and a reference) must be kept apart by an empty comment, as the serializer would between the last
/// component value of the first and the first of the second (typed_unparsed.c).
GMARK_INTERNAL_API GMARK_CSS_Status typed_fragments_need_comment(const GMARK_Allocator * allocator, const char * first, size_t first_length, const char * second, size_t second_length,
    bool * need);

/// `gmark_typed_reify_all()`, with the choice of splitting a top-level comma list into iterations (a shorthand is one value whatever it holds).
/// Whether a shorthand is a CSSStyleValue as a whole: the draft's list has no rule for it, or has "reify as a CSSStyleValue". A shorthand with another rule (a property the list has from before it
/// was made a shorthand, such as text-align) is reified by it.
GMARK_INTERNAL_API bool typed_shorthand_is_style_value(const char * property, size_t length);

GMARK_INTERNAL_API GMARK_CSS_Status typed_reify_iterations(const GMARK_Allocator * allocator, const char * property, size_t property_length, const GMARK_CSS_Property_Value * value, bool computed,
    bool split, GMARK_Typed_Value *** out, size_t * count);

#endif
