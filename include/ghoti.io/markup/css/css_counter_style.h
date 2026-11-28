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
 * @file css_counter_style.h
 * @brief `@counter-style`, typed: the descriptors a rule wrote and the resolved `extends` and `fallback` chains. The generation algorithm is not here (a layout concern).
 *
 * Normative text: CSS Counter Styles 3 (the descriptors; 2.1 `extends`: "If a @counter-style uses the extends system, it must not contain a symbols or additive-symbols descriptor", and
 * "If the value of the extends descriptor ... forms a cycle, ... the counter styles in the cycle must instead extend the decimal counter style"), as served 2026-10-29.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_COUNTER_STYLE_H
#define GHOTI_IO_GMARK_CSS_CSS_COUNTER_STYLE_H

#include <ghoti.io/markup/css/css_atrule.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The `system` of a counter style. */
typedef enum {
  GMARK_CSS_COUNTER_CYCLIC = 0, GMARK_CSS_COUNTER_NUMERIC, GMARK_CSS_COUNTER_ALPHABETIC, GMARK_CSS_COUNTER_SYMBOLIC, GMARK_CSS_COUNTER_FIXED, GMARK_CSS_COUNTER_ADDITIVE,
  GMARK_CSS_COUNTER_EXTENDS
} GMARK_CSS_Counter_System;

/** @brief A symbol: a string (decoded), an identifier, or an image (as text). */
typedef struct {
  GMARK_CSS_String text;  ///< The string decoded, or the identifier, or the serialized image.
  bool string;            ///< A string (else an identifier or an image).
} GMARK_CSS_Counter_Symbol;

/** @brief One `range` pair; an `infinite` bound is flagged. */
typedef struct {
  bool lower_infinite;
  bool upper_infinite;
  int64_t lower;
  int64_t upper;
} GMARK_CSS_Counter_Range;

/** @brief An additive tuple: a weight and a symbol. */
typedef struct {
  int64_t weight;
  GMARK_CSS_Counter_Symbol symbol;
} GMARK_CSS_Counter_Tuple;

/** @brief What a `@counter-style` rule wrote, with the chains resolved by the set it was found in. */
typedef struct GMARK_CSS_Counter_Style {
  GMARK_CSS_String name;                     ///< The counter style name (decoded).
  GMARK_CSS_Counter_System system;
  int64_t fixed_first;                       ///< `fixed`'s first symbol value (1 when not written).
  GMARK_CSS_String extends_name;             ///< `extends <name>` (data NULL: none).
  bool has_negative;
  GMARK_CSS_Counter_Symbol negative_prefix;  ///< Initially `"-"`.
  GMARK_CSS_Counter_Symbol negative_suffix;
  bool has_prefix;
  GMARK_CSS_Counter_Symbol prefix;
  bool has_suffix;
  GMARK_CSS_Counter_Symbol suffix;           ///< Initially `". "`.
  bool range_auto;                           ///< `range: auto` or not written.
  const GMARK_CSS_Counter_Range * ranges;
  size_t range_count;
  uint32_t pad_length;
  GMARK_CSS_Counter_Symbol pad_symbol;
  GMARK_CSS_String fallback;                 ///< The fallback style name (`decimal` when not written).
  const GMARK_CSS_Counter_Symbol * symbols;
  size_t symbol_count;
  const GMARK_CSS_Counter_Tuple * additive;
  size_t additive_count;
  GMARK_CSS_String speak_as;                 ///< The `speak-as` value as text (`auto` when not written).
  bool valid;                                ///< The symbol counts and weights are valid for the system ("defines nothing" otherwise).
  /* set by gmark_css_atrule_set_counter_style(): */
  GMARK_CSS_Counter_System resolved_system;  ///< The system after following `extends` to a base (a cycle: decimal's `numeric`).
  const struct GMARK_CSS_Counter_Style * base;  ///< The style that supplies the symbols (NULL: this one, or the built-in decimal on a cycle or an unknown base).
  bool extends_cycle;                        ///< `extends` forms a cycle: the style extends `decimal`.
  bool fallback_cycle;                       ///< The `fallback` chain returns to a style already in it: cut, as the draft says, to `decimal`.
  const struct GMARK_CSS_Counter_Style * fallback_style;  ///< The style `fallback` names (NULL: the built-in `decimal`, or none found).
  const GMARK_CSS_Atrule * rule;
  void * priv_;
} GMARK_CSS_Counter_Style;

/** @brief Read a `@counter-style` rule; the chain fields are zero. @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_LIMIT_DESCRIPTORS. */
GMARK_API GMARK_CSS_Status gmark_css_counter_style_from_atrule(const GMARK_CSS_Atrule * rule, GMARK_CSS_Counter_Style ** out);

/** @brief Release a style made by gmark_css_counter_style_from_atrule(); NULL is ignored. Styles found in a set belong to it. */
GMARK_API void gmark_css_counter_style_free(GMARK_CSS_Counter_Style * style);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_COUNTER_STYLE_H
