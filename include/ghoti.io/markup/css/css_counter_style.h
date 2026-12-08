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
 * @brief `@counter-style`, typed: the descriptors a rule wrote, the predefined styles, and the resolved `extends` and `fallback` chains. Making a counter's string is not here (a layout concern).
 *
 * **The predefined styles** are the `@counter-style` rules of the user agent style sheet of CSS Counter Styles 3 (sections "Simple" and "Complex Predefined Counter Styles"), as
 * constant data: gmark_css_counter_style_predefined(). An author rule of the same name replaces one entirely (the user agent's rules lose in the cascade), which a lookup in a
 * set does. `decimal`, `disc`, `circle`, `square`, `disclosure-open` and `disclosure-closed` cannot be replaced. The names are ASCII case-insensitive.
 *
 * **For layout.** For a style found by a lookup, `resolved_system` says how to make the string and `algorithm` what the draft adds to or puts in place of a system. The symbols,
 * the additive tuples and `fixed_first` are those of `base` when `base` is not NULL (an `extends` style), else the style's own. Every other descriptor is read from the style
 * itself: an extending style holds the values it takes from the extended one. When the value is outside the range, or the style cannot represent it, use `fallback_style`, which
 * is never NULL; keep the styles already tried, and use `decimal` on meeting one again (a loop of fallbacks is not an error).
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
  GMARK_CSS_COUNTER_EXTENDS,
  GMARK_CSS_COUNTER_ALGORITHMIC  ///< A predefined style whose strings the draft makes by an algorithm of its own (`algorithm` says which): it has no symbols. A rule cannot write this.
} GMARK_CSS_Counter_System;

/** @brief What CSS Counter Styles 3 defines in words for a predefined style, beyond its `@counter-style` descriptors. An `extends` style takes it from the style it extends. */
typedef enum {
  GMARK_CSS_COUNTER_ALGORITHM_NONE = 0,                ///< Nothing: the system and the symbols say it all.
  GMARK_CSS_COUNTER_ALGORITHM_SIMP_CHINESE,            ///< "Longhand East Asian Counter Styles", the `simp-chinese` characters (also `simp-chinese-informal`).
  GMARK_CSS_COUNTER_ALGORITHM_SIMP_CHINESE_FORMAL,     ///< The same algorithm with the `simp-chinese-formal` characters.
  GMARK_CSS_COUNTER_ALGORITHM_TRAD_CHINESE,            ///< The same with `trad-chinese` (also `trad-chinese-informal`, `cjk-ideographic`).
  GMARK_CSS_COUNTER_ALGORITHM_TRAD_CHINESE_FORMAL,     ///< The same with `trad-chinese-formal`.
  GMARK_CSS_COUNTER_ALGORITHM_ETHIOPIC_NUMERIC,        ///< "Ethiopic Numeric Counter Style".
  GMARK_CSS_COUNTER_ALGORITHM_NKO_ORDINAL,             ///< `numeric` as written, then U+0307 after a final digit of value 1, else U+0323.
  GMARK_CSS_COUNTER_ALGORITHM_DISCLOSURE_OPEN,         ///< The symbol is the draft's example (U+25BE) for a horizontal writing mode: the marker must suit the writing mode.
  GMARK_CSS_COUNTER_ALGORITHM_DISCLOSURE_CLOSED        ///< The symbol is the draft's example for `ltr` (U+25B8); an `rtl` element points the other way (U+25C2), a vertical one as its writing mode says.
} GMARK_CSS_Counter_Algorithm;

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

/**
 * @brief What a `@counter-style` rule wrote, with the chains resolved by the set it was found in, or a predefined style.
 *
 * The `has_` members say what the rule itself wrote. In a style that a lookup returns, an `extends` style's members for descriptors it did not write hold the extended style's values.
 */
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
  bool has_range;
  bool range_auto;                           ///< `range: auto` or not written (and not taken from an extended style): the range is what `resolved_system` gives.
  const GMARK_CSS_Counter_Range * ranges;
  size_t range_count;
  bool has_pad;
  uint32_t pad_length;
  GMARK_CSS_Counter_Symbol pad_symbol;
  bool has_fallback;
  GMARK_CSS_String fallback;                 ///< The fallback style name (`decimal` when not written).
  const GMARK_CSS_Counter_Symbol * symbols;
  size_t symbol_count;
  const GMARK_CSS_Counter_Tuple * additive;
  size_t additive_count;
  bool has_speak_as;
  GMARK_CSS_String speak_as;                 ///< The `speak-as` value as text (`auto` when not written).
  bool valid;                                ///< The symbol counts and weights are valid for the system ("defines nothing" otherwise).
  /* set by the lookups (gmark_css_atrule_set_counter_style(), gmark_css_counter_style_predefined()): */
  GMARK_CSS_Counter_System resolved_system;  ///< The system after following `extends` to a base; never `extends`.
  GMARK_CSS_Counter_Algorithm algorithm;     ///< What the draft adds in words (a predefined style, or one that extends it).
  const struct GMARK_CSS_Counter_Style * base;  ///< An `extends` style: the style that supplies the symbols (`decimal` for an unknown name or a cycle). Else NULL: this one.
  bool extends_cycle;                        ///< `extends` forms a cycle: the style extends `decimal`.
  bool fallback_cycle;                       ///< This style is on a loop of `fallback` names: whoever follows them must watch for it.
  const struct GMARK_CSS_Counter_Style * fallback_style;  ///< The style `fallback` names, or `decimal` for an unknown name. Never NULL after a lookup.
  const GMARK_CSS_Atrule * rule;             ///< The author's rule; NULL for a predefined style.
  void * priv_;
} GMARK_CSS_Counter_Style;

/** @brief Read a `@counter-style` rule; the chain fields are zero. @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_LIMIT_DESCRIPTORS. */
GMARK_API GMARK_CSS_Status gmark_css_counter_style_from_atrule(const GMARK_CSS_Atrule * rule, GMARK_CSS_Counter_Style ** out);

/**
 * @brief The predefined counter style of a name (ASCII case-insensitive), or NULL.
 *
 * Constant data: no allocation, valid for the life of the library, safe to read from any thread. This is the user agent's definition; to find what a name denotes for a document
 * (author rules over this, tree scopes) use gmark_cssom_document_counter_style(), or gmark_css_atrule_set_counter_style_in() on a set of your own.
 */
GMARK_API const GMARK_CSS_Counter_Style * gmark_css_counter_style_predefined(const char * name, size_t length);

/** @brief Release a style made by gmark_css_counter_style_from_atrule(); NULL is ignored. Styles found in a set belong to it. */
GMARK_API void gmark_css_counter_style_free(GMARK_CSS_Counter_Style * style);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_COUNTER_STYLE_H
