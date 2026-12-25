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
 * @brief `@counter-style`, typed: the descriptors a rule wrote, the predefined styles, `symbols()`, the resolved `extends` and `fallback` chains, and the text of a counter value.
 *
 * **The predefined styles** are the `@counter-style` rules of the user agent style sheet of CSS Counter Styles 3 (sections "Simple" and "Complex Predefined Counter Styles") and
 * those of Ready-made Counter Styles, which its section "Additional Ready-made Counter Styles" requires (the pin of tools/css/RMCS_COMMIT; where both define a name, the
 * draft's rule is the style), as
 * constant data: gmark_css_counter_style_predefined(). An author rule of the same name replaces one entirely (the user agent's rules lose in the cascade), which a lookup in a
 * set does. `decimal`, `disc`, `circle`, `square`, `disclosure-open` and `disclosure-closed` cannot be replaced. The names the draft
 * defines itself are ASCII case-insensitive; the ready-made ones are case-sensitive, as any other name.
 *
 * **Counter text.** gmark_css_counter_style_generate() is the draft's "generate a counter representation": the range, the system (every one, the algorithmic predefined styles
 * included), the pad, the negative sign and the fallback chain. This library is the one place that turns a counter value into text; a consumer does not keep a generator of its own.
 *
 * - `counter()` and one level of `counters()` are one gmark_css_counter_style_generate() each, appended to one GMARK_CSS_Counter_Text, with gmark_css_counter_text_append() for
 *   the separator of `counters()`. Neither adds a prefix or a suffix.
 * - A `::marker` string (CSS Lists 3, "list-style-type") is gmark_css_counter_style_append_prefix(), gmark_css_counter_style_generate() of the `list-item` value, and
 *   gmark_css_counter_style_append_suffix(), all with the style that was asked for: the prefix and suffix are never those of a fallback style.
 * - A name that denotes no style is `decimal`: pass NULL. `none` and `<string>` values of `list-style-type` are not counter styles and are the caller's.
 * - A `symbols()` value (`list-style-type: symbols(...)`, `counter(x, symbols(...))`) is gmark_css_counter_style_from_symbols().
 *
 * **Which style a name is** is a lookup's answer: gmark_cssom_document_counter_style(), gmark_css_atrule_set_counter_style_in(), or gmark_css_counter_style_predefined().
 *
 * **Reading a style by hand.** For a style found by a lookup, `resolved_system` says how the string is made and `algorithm` what the draft adds to or puts in place of a system. The
 * symbols, the additive tuples and `fixed_first` are those of `base` when `base` is not NULL (an `extends` style), else the style's own. Every other descriptor is read from the style
 * itself: an extending style holds the values it takes from the extended one.
 *
 * Normative text: CSS Counter Styles 3 (the pin of tools/css/DRAFTS_COMMIT).
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_COUNTER_STYLE_H
#define GHOTI_IO_GMARK_CSS_CSS_COUNTER_STYLE_H

#include <ghoti.io/markup/css/css_atrule.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_logical.h>
#include <ghoti.io/markup/css/css_value.h>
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
  GMARK_CSS_COUNTER_ALGORITHMIC  ///< A longhand East Asian style or `ethiopic-numeric`, whose strings the draft makes by an algorithm of its own (`algorithm` says which): it has no symbols. A rule cannot write this.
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
  GMARK_CSS_COUNTER_ALGORITHM_DISCLOSURE_OPEN,         ///< A triangle that points toward the block end of the writing mode (`symbols` holds the one of `horizontal-tb`, U+25BE). The character generated is the one that points there as typeset: it is turned back where the line turns it.
  GMARK_CSS_COUNTER_ALGORITHM_DISCLOSURE_CLOSED,       ///< A triangle that points toward the inline end (`symbols` holds the one of `horizontal-tb` `ltr`, U+25B8).
  GMARK_CSS_COUNTER_ALGORITHM_JAPANESE_INFORMAL,       ///< "Longhand East Asian Counter Styles", `japanese` (also `japanese-informal`).
  GMARK_CSS_COUNTER_ALGORITHM_JAPANESE_FORMAL,         ///< The same with `japanese-formal`.
  GMARK_CSS_COUNTER_ALGORITHM_KOREAN_HANGUL_FORMAL,    ///< The same with `korean-hangul` (also `korean-hangul-formal`).
  GMARK_CSS_COUNTER_ALGORITHM_KOREAN_HANJA_INFORMAL,   ///< The same with `korean-hanja` (also `korean-hanja-informal`).
  GMARK_CSS_COUNTER_ALGORITHM_KOREAN_HANJA_FORMAL      ///< The same with `korean-hanja-formal`.
} GMARK_CSS_Counter_Algorithm;

/** @brief A symbol: a string (decoded), an identifier, or an image (as text). */
typedef struct {
  GMARK_CSS_String text;  ///< The string decoded, or the identifier, or the serialized image.
  bool string;            ///< A string (else an identifier or an image).
  bool image;             ///< An `<image>`: it is no text. A representation that holds it says where it stands (GMARK_CSS_Counter_Image).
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
 * @brief The predefined counter style of a name, or NULL. A name CSS Counter Styles 3 defines itself matches ASCII case-insensitively; a name of Ready-made Counter Styles, which
 * the draft requires beside them, is case-sensitive.
 *
 * Constant data: no allocation, valid for the life of the library, safe to read from any thread. This is the user agent's definition; to find what a name denotes for a document
 * (author rules over this, tree scopes) use gmark_cssom_document_counter_style(), or gmark_css_atrule_set_counter_style_in() on a set of your own.
 */
GMARK_API const GMARK_CSS_Counter_Style * gmark_css_counter_style_predefined(const char * name, size_t length);

/**
 * @brief The anonymous counter style of a `symbols()` value (CSS Counter Styles 3, "symbols()").
 *
 * Its name is empty, its prefix empty, its suffix one space, its range `auto`, its fallback `decimal`, its negative sign `-`, with no pad; the system is the one written, else
 * `symbolic`, and `fixed` starts at 1.
 *
 * @param value The `symbols()` function value, as a computed or specified value holds it. Not NULL.
 * @param allocator NULL for the default. The style keeps a copy of everything it reads: the value may be freed at once.
 * @param out Receives the style, to free with gmark_css_counter_style_free(); written only on success. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (not a `symbols()` function, no symbol, fewer than two for `numeric` or `alphabetic`); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_counter_style_from_symbols(const GMARK_CSS_Value * value, const GMARK_Allocator * allocator, GMARK_CSS_Counter_Style ** out);

/** @brief Release a style made by gmark_css_counter_style_from_atrule() or gmark_css_counter_style_from_symbols(); NULL is ignored. Styles found in a set belong to it. */
GMARK_API void gmark_css_counter_style_free(GMARK_CSS_Counter_Style * style);

/* ---- counter text ------------------------------------------------------ */

/** @brief The most code points of a representation that repeats symbols an author-chosen number of times, when the options do not say (Firefox's figure; Chromium's is 120). */
#define GMARK_CSS_COUNTER_DEFAULT_CODEPOINTS 150
/** @brief The least that limit can be: "User agents must support representations at least 60 Unicode codepoints long". A smaller option is this. */
#define GMARK_CSS_COUNTER_MIN_CODEPOINTS 60
/** @brief The most code points of any other representation (a numeric, alphabetic, cyclic or fixed one made of long symbols), unless the option's limit is larger. */
#define GMARK_CSS_COUNTER_PLAIN_CODEPOINTS 4096

/** @brief How a representation is generated. A zeroed struct is the default. */
typedef struct {
  size_t max_codepoints;  ///< The limit described at gmark_css_counter_style_generate(); 0 is GMARK_CSS_COUNTER_DEFAULT_CODEPOINTS.
  GMARK_CSS_Flow flow;    ///< The flow of the element that shows the counter: only `disclosure-open` and `disclosure-closed` (and styles that extend them) read it.
} GMARK_CSS_Counter_Options;

/** @brief An image symbol within a text: it stands before the byte at `offset` (several at one offset are in order). */
typedef struct {
  size_t offset;
  const GMARK_CSS_Counter_Symbol * symbol;  ///< `symbol->text` is the serialized `<image>`. It is the style's: valid while the style is.
} GMARK_CSS_Counter_Image;

/**
 * @brief Where counter text is appended. A zeroed struct is empty and uses the default allocator; gmark_css_counter_text_init() chooses another.
 *
 * `data` is UTF-8 with a NUL after `length` bytes (the text may itself hold NUL: use `length`). It is NULL until the text first grows, which every successful call that appends
 * does, an empty representation included. Images are not bytes of it: they are
 * listed in `images`, in order, and are empty unless a style has an `<image>` symbol (the draft marks them at risk, and neither pinned browser takes them).
 */
typedef struct {
  char * data;
  size_t length;
  GMARK_CSS_Counter_Image * images;
  size_t image_count;
  size_t capacity;                   ///< Private.
  size_t image_capacity;             ///< Private.
  const GMARK_Allocator * allocator; ///< NULL for the default. Read at each growth and at release.
} GMARK_CSS_Counter_Text;

/** @brief Make an empty text. `allocator` (NULL for the default) must live as long as the text. */
GMARK_API void gmark_css_counter_text_init(GMARK_CSS_Counter_Text * text, const GMARK_Allocator * allocator);

/** @brief Empty a text and keep its memory; NULL is ignored. */
GMARK_API void gmark_css_counter_text_clear(GMARK_CSS_Counter_Text * text);

/** @brief Free a text's memory and leave it empty, with its allocator; NULL is ignored. */
GMARK_API void gmark_css_counter_text_release(GMARK_CSS_Counter_Text * text);

/** @brief Append bytes (the separator of `counters()`, other generated content). `bytes` must not point into the text. @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM (the text is unchanged). */
GMARK_API GMARK_CSS_Status gmark_css_counter_text_append(GMARK_CSS_Counter_Text * text, const char * bytes, size_t length);

/**
 * @brief Append the representation of a counter value: CSS Counter Styles 3, "generate a counter representation". No prefix and no suffix.
 *
 * The steps are the draft's. A value outside the style's range, or one its system cannot represent (`fixed` past its symbols, `alphabetic` and `symbolic` below 1, an `additive`
 * sum that does not come out, a longhand East Asian style at 10^16 and beyond), goes to the fallback style, then to that style's, and to `decimal` on a loop. A NULL style, and a
 * rule that defines no counter style, are `decimal`. `pad` counts extended grapheme clusters, an image as one.
 *
 * **Length.** A representation of the `symbolic` or `additive` system, or one the pad lengthens, that would be more than `max_codepoints` code points goes to the fallback style,
 * as the draft allows; so does any other representation of more than the larger of `max_codepoints` and GMARK_CSS_COUNTER_PLAIN_CODEPOINTS. An image counts as one code point.
 * `decimal` always fits. The work is bounded by the limit and by the size of the styles on the fallback chain, never by the value or by a number the author wrote.
 *
 * **Empty symbols** make an empty representation, which is a representation.
 *
 * The longhand East Asian styles have the draft's optional extended range (to 10^16, exclusive), as Firefox and web-platform-tests do. Their informal Japanese and Korean forms drop
 * every 1 that precedes a digit marker, as the required rules of the limited range do.
 *
 * Thread-safe over styles that are not being changed. Does not allocate except to grow `out`.
 *
 * @param style A style a lookup returned, a predefined one, one of gmark_css_counter_style_from_symbols(), or NULL for `decimal`. A style of gmark_css_counter_style_from_atrule()
 *   may be used if it does not extend another (its `fallback` then names a predefined style, else `decimal`).
 * @param value The counter value. The whole range is accepted.
 * @param options NULL for the defaults.
 * @param out The text appended to. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (no `out`, or an unresolved `extends` style); GMARK_CSS_E_OOM. After an error `out` holds what it held.
 */
GMARK_API GMARK_CSS_Status gmark_css_counter_style_generate(const GMARK_CSS_Counter_Style * style, int64_t value, const GMARK_CSS_Counter_Options * options, GMARK_CSS_Counter_Text * out);

/** @brief Append the style's `prefix` (NULL or a rule that defines nothing: `decimal`'s, which is empty). @return as gmark_css_counter_style_generate(). */
GMARK_API GMARK_CSS_Status gmark_css_counter_style_append_prefix(const GMARK_CSS_Counter_Style * style, GMARK_CSS_Counter_Text * out);

/** @brief Append the style's `suffix` (NULL or a rule that defines nothing: `decimal`'s, `". "`). @return as gmark_css_counter_style_generate(). */
GMARK_API GMARK_CSS_Status gmark_css_counter_style_append_suffix(const GMARK_CSS_Counter_Style * style, GMARK_CSS_Counter_Text * out);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_COUNTER_STYLE_H
