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
 * @file css_media.h
 * @brief Media Queries 4 and 5: the media environment, the parser of media query lists, and the CSSOM serializer.
 *
 * Normative text: the served Editor's Drafts of Media Queries 4 and 5, CSS Values 4 (ratios, resolutions, lengths) and CSSOM ("serialize a media query
 * list"), read 2026-10-28. The sentences that the tests quote are in tests/unit/test_css_media.cpp. Another implementation's code is not read.
 *
 * ## The parts
 *
 * - @ref GMARK_CSS_Media_Environment: what a media feature is evaluated against. Plain data, **size-prefixed** (a caller built before a field was
 *   added keeps working), nothing read from the process, the clock, the locale or the hardware.
 * - @ref GMARK_CSS_Media_List: the parsed form of a `<media-query-list>`: immutable, atomically reference counted, shareable between threads. It
 *   is a condition **AST**, not a truth value; it is evaluated against an environment by a @ref GMARK_CSS_Conditions (css_condition.h), which
 *   is what makes a resize a new environment and not a new sheet.
 * - gmark_css_media_list_serialize(): CSSOM's "serialize a media query list", canonical; a parse of its output is the same list.
 *
 * ## Error handling (Media Queries 4, 3.2)
 *
 * **An invalid media query is an answer, not a failure**: it is replaced by `not all` (it parses, serializes as `not all` and never matches), the
 * others of its list stand, and the result holds a diagnostic with a span and the sentence that decides it. A failure is an argument, memory or a
 * limit. Which things are invalid and which are unknown:
 *
 * | Input | Result |
 * |---|---|
 * | an empty query, `only` with no type, a missing `and`, `or` beside `and`, `not` where the grammar forbids it, a reserved word as a type | invalid: `not all` |
 * | a known feature written wrongly: a value of the wrong kind (`(width: 5)`, `(color: 20example)`), a range with its comparisons in two directions, a prefix on a discrete feature | one unknown leaf, kept as written (as in browsers: `(color: foo) or (color)` is true) |
 * | an unknown media type (`foo`) | valid, false; `not foo` is true |
 * | an unknown feature name (`(foo: bar)`), or a parenthesized thing the grammar does not read | `<general-enclosed>`: kept, evaluates **unknown** |
 *
 * ## Evaluation
 *
 * Three-valued (Kleene): `GMARK_CSS_Tristate`. `not unknown` is unknown, `false and unknown` is false, `true or unknown` is true, and **unknown at
 * the top is false**. A feature is evaluated only if the environment says it supports it (`supported`): any other is unknown.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_MEDIA_H
#define GHOTI_IO_GMARK_CSS_CSS_MEDIA_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_parse.h>
#include <ghoti.io/markup/css/css_selector.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_escape.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the environment -------------------------------------------------- */

/** @brief The medium of the environment (the media type that matches; `all` always does). */
typedef enum {
  GMARK_CSS_MEDIUM_SCREEN = 0, ///< `screen` matches.
  GMARK_CSS_MEDIUM_PRINT,      ///< `print` matches.
  GMARK_CSS_MEDIUM_SPEECH      ///< Neither matches. (The served text lists `speech` among the deprecated types, which match nothing.)
} GMARK_CSS_Medium;

/** @name Keyword values of the media features
 *  Each feature's field holds one of these (0 is the first, or "none"). A value of a field that is outside its enum is refused by
 *  gmark_css_media_environment_check().
 *  @{ */
typedef enum { GMARK_CSS_MQ_SCAN_NONE = 0, GMARK_CSS_MQ_SCAN_INTERLACE, GMARK_CSS_MQ_SCAN_PROGRESSIVE } GMARK_CSS_Mq_Scan;
typedef enum { GMARK_CSS_MQ_UPDATE_NONE = 0, GMARK_CSS_MQ_UPDATE_SLOW, GMARK_CSS_MQ_UPDATE_FAST } GMARK_CSS_Mq_Update;
typedef enum { GMARK_CSS_MQ_OVERFLOW_BLOCK_NONE = 0, GMARK_CSS_MQ_OVERFLOW_BLOCK_SCROLL, GMARK_CSS_MQ_OVERFLOW_BLOCK_PAGED } GMARK_CSS_Mq_Overflow_Block;
typedef enum { GMARK_CSS_MQ_OVERFLOW_INLINE_NONE = 0, GMARK_CSS_MQ_OVERFLOW_INLINE_SCROLL } GMARK_CSS_Mq_Overflow_Inline;
/** The widest gamut the device supports; each implies the narrower ones (`NONE` matches no keyword). */
typedef enum { GMARK_CSS_MQ_GAMUT_NONE = 0, GMARK_CSS_MQ_GAMUT_SRGB, GMARK_CSS_MQ_GAMUT_P3, GMARK_CSS_MQ_GAMUT_REC2020 } GMARK_CSS_Mq_Gamut;
/** `high` implies `standard`. */
typedef enum { GMARK_CSS_MQ_RANGE_STANDARD = 0, GMARK_CSS_MQ_RANGE_HIGH } GMARK_CSS_Mq_Dynamic_Range;
typedef enum { GMARK_CSS_MQ_POINTER_NONE = 0, GMARK_CSS_MQ_POINTER_COARSE, GMARK_CSS_MQ_POINTER_FINE } GMARK_CSS_Mq_Pointer;
typedef enum { GMARK_CSS_MQ_HOVER_NONE = 0, GMARK_CSS_MQ_HOVER_HOVER } GMARK_CSS_Mq_Hover;
/** Bits of `any_pointer`. */
#define GMARK_CSS_MQ_ANY_POINTER_NONE 0x1u
#define GMARK_CSS_MQ_ANY_POINTER_COARSE 0x2u
#define GMARK_CSS_MQ_ANY_POINTER_FINE 0x4u
/** Bits of `any_hover`. */
#define GMARK_CSS_MQ_ANY_HOVER_NONE 0x1u
#define GMARK_CSS_MQ_ANY_HOVER_HOVER 0x2u
typedef enum {
  GMARK_CSS_MQ_DISPLAY_MODE_APPLICATION = 0, GMARK_CSS_MQ_DISPLAY_MODE_FULLSCREEN, GMARK_CSS_MQ_DISPLAY_MODE_STANDALONE,
  GMARK_CSS_MQ_DISPLAY_MODE_MINIMAL_UI, GMARK_CSS_MQ_DISPLAY_MODE_BROWSER, GMARK_CSS_MQ_DISPLAY_MODE_PICTURE_IN_PICTURE
} GMARK_CSS_Mq_Display_Mode;
typedef enum {
  GMARK_CSS_MQ_DISPLAY_STATE_NORMAL = 0, GMARK_CSS_MQ_DISPLAY_STATE_MINIMIZED, GMARK_CSS_MQ_DISPLAY_STATE_MAXIMIZED,
  GMARK_CSS_MQ_DISPLAY_STATE_FULLSCREEN
} GMARK_CSS_Mq_Display_State;
typedef enum { GMARK_CSS_MQ_SHAPE_RECT = 0, GMARK_CSS_MQ_SHAPE_ROUND } GMARK_CSS_Mq_Shape;
typedef enum { GMARK_CSS_MQ_BLENDING_OPAQUE = 0, GMARK_CSS_MQ_BLENDING_ADDITIVE, GMARK_CSS_MQ_BLENDING_SUBTRACTIVE } GMARK_CSS_Mq_Blending;
typedef enum { GMARK_CSS_MQ_NAV_NONE = 0, GMARK_CSS_MQ_NAV_BACK } GMARK_CSS_Mq_Nav_Controls;
typedef enum { GMARK_CSS_MQ_INVERTED_NONE = 0, GMARK_CSS_MQ_INVERTED_INVERTED } GMARK_CSS_Mq_Inverted_Colors;
typedef enum { GMARK_CSS_MQ_SCRIPTING_NONE = 0, GMARK_CSS_MQ_SCRIPTING_INITIAL_ONLY, GMARK_CSS_MQ_SCRIPTING_ENABLED } GMARK_CSS_Mq_Scripting;
typedef enum { GMARK_CSS_MQ_FORCED_COLORS_NONE = 0, GMARK_CSS_MQ_FORCED_COLORS_ACTIVE } GMARK_CSS_Mq_Forced_Colors;
typedef enum { GMARK_CSS_MQ_SCHEME_LIGHT = 0, GMARK_CSS_MQ_SCHEME_DARK } GMARK_CSS_Mq_Scheme;
typedef enum {
  GMARK_CSS_MQ_CONTRAST_NO_PREFERENCE = 0, GMARK_CSS_MQ_CONTRAST_LESS, GMARK_CSS_MQ_CONTRAST_MORE, GMARK_CSS_MQ_CONTRAST_CUSTOM
} GMARK_CSS_Mq_Contrast;
typedef enum { GMARK_CSS_MQ_REDUCE_NO_PREFERENCE = 0, GMARK_CSS_MQ_REDUCE_REDUCE } GMARK_CSS_Mq_Reduce;
/** @} */

/**
 * @struct GMARK_CSS_Media_Environment
 * @brief What media features are evaluated against. Initialize it with gmark_css_media_environment_default(), then set what differs.
 *
 * Lengths are CSS pixels, a resolution is in dppx. **A feature is evaluated only if the environment says it supports it**: `supported` has one bit
 * for each media feature of the generated table (use gmark_css_media_environment_set_supported(), not bit arithmetic), and a feature outside it is a
 * feature the "user agent does not support", which Media Queries 4 makes unknown. A zeroed struct supports nothing.
 */
typedef struct {
  size_t size;                       ///< `sizeof` this struct as the caller's header has it; set by gmark_css_media_environment_default().
  uint32_t supported[4];             ///< The features the environment can answer (128 bits; see gmark_css_media_environment_set_supported()).
  GMARK_CSS_Medium medium;           ///< Which media type matches.
  GMARK_CSS_Size viewport;           ///< `width`, `height`, `aspect-ratio`, `orientation`; the viewport units of a feature value. Default 1280 by 800.
  GMARK_CSS_Size device;             ///< `device-width`, `device-height`, `device-aspect-ratio`. Default 1280 by 800.
  double resolution;                 ///< `resolution` and `-webkit-device-pixel-ratio`, in dppx. Default 1.
  bool resolution_infinite;          ///< `resolution` is `infinite` (an output with no physical constraint); `resolution` is then ignored.
  double default_font_size;          ///< What `em` and `rem` are in a feature value (Media Queries 4, 1.3: the initial `font-size`, never the document's). Default 16.
  uint32_t color_bits;               ///< `color`: bits per color component, 0 for a device with no color. Default 8.
  uint32_t color_index;              ///< `color-index`: entries of the color lookup table, 0 for none.
  uint32_t monochrome_bits;          ///< `monochrome`: bits per pixel of a monochrome device, 0 for a color device.
  uint32_t horizontal_viewport_segments; ///< `horizontal-viewport-segments`. Default 1.
  uint32_t vertical_viewport_segments;   ///< `vertical-viewport-segments`. Default 1.
  uint8_t color_gamut;               ///< GMARK_CSS_Mq_Gamut.
  uint8_t video_color_gamut;         ///< GMARK_CSS_Mq_Gamut.
  uint8_t dynamic_range;             ///< GMARK_CSS_Mq_Dynamic_Range.
  uint8_t video_dynamic_range;       ///< GMARK_CSS_Mq_Dynamic_Range.
  uint8_t scan;                      ///< GMARK_CSS_Mq_Scan.
  uint8_t update;                    ///< GMARK_CSS_Mq_Update.
  uint8_t overflow_block;            ///< GMARK_CSS_Mq_Overflow_Block.
  uint8_t overflow_inline;           ///< GMARK_CSS_Mq_Overflow_Inline.
  uint8_t pointer;                   ///< The primary pointing device: GMARK_CSS_Mq_Pointer.
  uint8_t hover;                     ///< The primary pointing device: GMARK_CSS_Mq_Hover.
  uint8_t any_pointer;               ///< A bit set of GMARK_CSS_MQ_ANY_POINTER_*.
  uint8_t any_hover;                 ///< A bit set of GMARK_CSS_MQ_ANY_HOVER_*.
  uint8_t display_mode;              ///< GMARK_CSS_Mq_Display_Mode.
  uint8_t display_state;             ///< GMARK_CSS_Mq_Display_State.
  uint8_t shape;                     ///< GMARK_CSS_Mq_Shape.
  uint8_t environment_blending;      ///< GMARK_CSS_Mq_Blending.
  uint8_t nav_controls;              ///< GMARK_CSS_Mq_Nav_Controls.
  uint8_t inverted_colors;           ///< GMARK_CSS_Mq_Inverted_Colors.
  uint8_t scripting;                 ///< GMARK_CSS_Mq_Scripting.
  uint8_t forced_colors;             ///< GMARK_CSS_Mq_Forced_Colors.
  uint8_t prefers_color_scheme;      ///< GMARK_CSS_Mq_Scheme.
  uint8_t ua_color_scheme;           ///< GMARK_CSS_Mq_Scheme.
  uint8_t prefers_contrast;          ///< GMARK_CSS_Mq_Contrast.
  uint8_t prefers_reduced_motion;    ///< GMARK_CSS_Mq_Reduce.
  uint8_t prefers_reduced_transparency; ///< GMARK_CSS_Mq_Reduce.
  uint8_t prefers_reduced_data;      ///< GMARK_CSS_Mq_Reduce.
  bool grid;                         ///< `grid`: a grid-based device (a terminal).
  bool resizable;                    ///< `resizable`.
  bool transform_3d;                 ///< `-webkit-transform-3d`.
  void * user;                       ///< Passed to the callbacks.
  /** A metric of the initial font, in px, for `ex`, `ch`, `cap`, `ic` and their `r` forms in a feature value. Returns false if the font has none, or the caller cannot tell. NULL, or
   *  false: what CSS Values 4 says to assume is used, as in GMARK_CSS_Environment::font_metric (`ex` and `ch` 0.5em, `ic` 1em, `cap` the ascent, else 0.8em), em being
   *  `default_font_size`, which is also the query's size. A condition is no part of a computed style, so the call it was evaluated with says
   *  that an assumption decided it (GMARK_CSS_Condition_Call::media_assumed; for the rules of a rule index gmark_css_rule_index_media_assumed()). The ascent used for `cap` is not
   *  an assumption, as for a computed value (GMARK_CSS_METRIC_ASCENT). An answer that is not a finite,
   *  non-negative length is GMARK_CSS_E_UNSUPPORTED naming the unit. */
  bool (*font_metric)(void * user, const GMARK_CSS_Font_Query * query, GMARK_CSS_Font_Metric metric, double * px);
  /** The value of a feature the caller defines (a vendor or experimental feature the table does not list: `(-moz-foo)`): `name` is lower case. Returns
   *  GMARK_CSS_TRI_UNKNOWN for a feature it does not know. `value` is the written value as CSS text, or NULL for the boolean form. NULL: every such feature is
   *  unknown. */
  GMARK_CSS_Tristate (*extension_feature)(void * user, const GMARK_CSS_String * name, const GMARK_CSS_String * value);
  /** The used `line-height` of `normal` of the initial font, in px, for `lh` and `rlh` in a feature value (the initial `line-height` is `normal`). Returns false if the caller cannot tell. NULL,
   *  or false: 1.2 `default_font_size` is assumed, as in GMARK_CSS_Environment::normal_line_height, and the call says so (GMARK_CSS_Condition_Call::media_assumed). An answer that is not a finite, non-negative length is GMARK_CSS_E_UNSUPPORTED naming the unit. */
  bool (*normal_line_height)(void * user, const GMARK_CSS_Font_Query * query, double * px);
  /** The value of an environment variable, as CSS text, for an `env()` in a feature value (CSS Environment Variables 1, `env( <custom-ident> <integer>* , fallback )`), as
   *  GMARK_CSS_Environment::env_variable: `name` and the `indices` of the call. Returns false for a name or index the environment does not have, and the call takes its fallback (with none, the
   *  feature is unknown). The text is valid until the next call. NULL: every name is unknown. Appended after the fields above. */
  bool (*env_variable)(void * user, const GMARK_CSS_String * name, const uint32_t * indices, size_t index_count, GMARK_CSS_String * out);
} GMARK_CSS_Media_Environment;

/**
 * @brief The defaults: a screen baseline (a 1280 by 800 viewport and device, 1 dppx, 24-bit color, sRGB, `hover` and a fine pointer, light, no preference,
 *   scripting enabled, progressive scan), with every feature the baseline fills **supported**.
 *
 * @param env The computed-value environment to take the one source of truth from: the viewport (`dynamic_viewport`), `default_font_size`, the device
 *   pixel ratio (as `resolution`) and `color_scheme` (as `prefers_color_scheme`). NULL: the defaults of gmark_css_environment_default().
 */
GMARK_API GMARK_CSS_Media_Environment gmark_css_media_environment_default(const GMARK_CSS_Environment * env);

/**
 * @brief Check an environment: a size or resolution that is not finite and positive, a keyword outside its enumeration, a font size that is not finite and
 *   positive, or a `size` too small for the header are refused.
 *
 * @param env The environment. Not NULL.
 * @param detail NULL, or receives a static sentence naming the field that is wrong.
 * @return GMARK_CSS_OK, or GMARK_CSS_E_INVALID.
 */
GMARK_API GMARK_CSS_Status gmark_css_media_environment_check(const GMARK_CSS_Media_Environment * env, const char ** detail);

/** @brief Say that the environment supports (or no longer supports) the media feature `name` (ASCII case-insensitive). Returns false for a name that is not a feature of the table. */
GMARK_API bool gmark_css_media_environment_set_supported(GMARK_CSS_Media_Environment * env, const char * name, bool supported);

/** @brief Whether the environment supports the media feature `name`; false for a name that is not a feature of the table. */
GMARK_API bool gmark_css_media_environment_is_supported(const GMARK_CSS_Media_Environment * env, const char * name);

/** @brief The kind of a media feature of the generated table. */
typedef enum { GMARK_CSS_MEDIA_FEATURE_RANGE = 0, GMARK_CSS_MEDIA_FEATURE_DISCRETE } GMARK_CSS_Media_Feature_Kind;

/** @brief A row of the generated table of media features (tools/css/media-features.tsv). */
typedef struct {
  const char * name;                    ///< The feature, lower case.
  GMARK_CSS_Media_Feature_Kind kind;    ///< Range or discrete.
  int level;                            ///< 4 or 5 (Media Queries), or 0 for another module (Window Management, Round Display, the Compatibility Standard).
  size_t keyword_count;                 ///< A keyword feature's keywords.
  bool implemented;                     ///< Evaluated here (false: parsed and kept, always unknown).
} GMARK_CSS_Media_Feature_Row;

/** @brief The number of media features of the table. */
GMARK_API size_t gmark_css_media_feature_count(void);

/** @brief Row `index` of the table (the bit of `supported`). false past the end. */
GMARK_API bool gmark_css_media_feature_row(size_t index, GMARK_CSS_Media_Feature_Row * out);

/** @brief The row of a feature by name (ASCII case-insensitive), or -1. */
GMARK_API int gmark_css_media_feature_find(const char * name, size_t length);

/* ---- the media query list --------------------------------------------- */

/** @brief The parsed form of a `<media-query-list>`: immutable, reference counted, shareable. See the struct below. */
typedef struct GMARK_CSS_Media_List GMARK_CSS_Media_List;

/** @brief The kinds of diagnostic a parse keeps. */
typedef enum {
  GMARK_CSS_MQDIAG_SYNTAX = 0,   ///< The query does not match the grammar: replaced by `not all`.
  GMARK_CSS_MQDIAG_EMPTY,        ///< An empty query (a comma with nothing on one side): replaced by `not all`.
  GMARK_CSS_MQDIAG_TYPE,         ///< A reserved word as a media type (`or and (color)`): replaced by `not all`.
  GMARK_CSS_MQDIAG_FEATURE,      ///< A known feature written wrongly (a prefix on a discrete feature, a range of a discrete feature, a mixed range): replaced by `not all`.
  GMARK_CSS_MQDIAG_VALUE,        ///< A known feature with a value its grammar does not allow: replaced by `not all`.
  GMARK_CSS_MQDIAG_MIXED,        ///< `and` beside `or` without parentheses: replaced by `not all`.
  GMARK_CSS_MQDIAG_UNKNOWN       ///< An unknown feature or a parenthesized thing the grammar does not read: kept as `<general-enclosed>`, evaluates unknown (not an error).
} GMARK_CSS_Media_Diag_Kind;

/** @brief One diagnostic. */
typedef struct {
  GMARK_CSS_Media_Diag_Kind kind; ///< What.
  GMARK_CSS_Span span;            ///< Where, in the input.
  const char * reference;         ///< A static reference to the sentence of the draft that decides it ("Media Queries 4, 3.2"), never NULL.
} GMARK_CSS_Media_Diagnostic;

/** @brief What a parse of media queries may do. Initialize it with gmark_css_media_options_default(). */
typedef struct {
  const GMARK_Allocator * allocator; ///< NULL for the default; it makes the list and the result.
  size_t max_queries;                ///< Most queries in a list. Default 65,536; GMARK_CSS_E_LIMIT_CONDITIONS.
  size_t max_nodes;                  ///< Most condition nodes in a list. Default 1,048,576; GMARK_CSS_E_LIMIT_CONDITIONS.
  size_t max_depth;                  ///< Deepest nesting of conditions (`not (not (...))`, parentheses). Default 256; at most 2^24. GMARK_CSS_E_LIMIT_CONDITION_DEPTH. The parser, the evaluator and the serializer do not recurse in the C stack at any depth.
  size_t max_diagnostics;            ///< Most diagnostics kept (the rest are counted). Default 1,024.
  GMARK_CSS_Parse_Options parse;     ///< For the text entry point: the limits of tokenizing (css_core.h).
  const char * source;               ///< For the entry points that take component values: the text their spans are byte offsets into, when the caller still has it (NULL for none; gmark_css_media_list_parse() uses its own text). With it a `<general-enclosed>` is kept as it was written, white space, comments and escapes included; without it the leaf is written from its component values.
  size_t source_length;              ///< The length of `source`.
  const GMARK_CSS_Namespace_Map * namespaces; ///< The prefixes `selector()` of a supports condition may use, those the sheet declares before the rule; read during the call. NULL (the default): none, so a selector with a prefix is not supported, as in `CSS.supports()`.
} GMARK_CSS_Media_Options;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSS_Media_Options gmark_css_media_options_default(void);

/** @brief What a parse reports. Zero it before the first use; free it with gmark_css_media_result_free(). */
typedef struct {
  GMARK_CSS_Status status;     ///< What the call returned.
  const char * message;        ///< A static description; never NULL after a call.
  GMARK_CSS_Span failure;      ///< For a limit: where it was reached.
  size_t replaced;             ///< Queries replaced by `not all`.
  size_t diagnostic_total;     ///< Every diagnostic raised (more than the kept ones when there were many).
  struct GMARK_CSS_Media_Result_Internal * internal; ///< Private: the kept diagnostics.
} GMARK_CSS_Media_Result;

/** @brief Release what a result holds and reset it. Safe on NULL and on a zeroed result. */
GMARK_API void gmark_css_media_result_free(GMARK_CSS_Media_Result * result);

/** @brief How many diagnostics the result keeps. NULL is 0. */
GMARK_API size_t gmark_css_media_result_diagnostic_count(const GMARK_CSS_Media_Result * result);

/** @brief The `index`th kept diagnostic, in the order raised; false past the end. */
GMARK_API bool gmark_css_media_result_diagnostic(const GMARK_CSS_Media_Result * result, size_t index, GMARK_CSS_Media_Diagnostic * out);

/**
 * @brief Parse a `<media-query-list>` from text: `matchMedia()`'s argument, the `media` attribute, an `@import` tail.
 *
 * "Parse a comma-separated list of component values, then parse each entry as a `<media-query>`." The empty text is the empty list, which is true.
 * An unclosed `(` ends at the end of the input, as CSS Syntax says (`(color` is `(color)`).
 *
 * @param text UTF-8; need not be terminated. NULL only with a `length` of 0.
 * @param length Its length in bytes.
 * @param options NULL for the defaults.
 * @param out Receives the list (one owner); written only on success. Not NULL.
 * @param result NULL, or filled whatever happens.
 * @return GMARK_CSS_OK (also when queries were replaced by `not all`); GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; the limits of the tokenizer, GMARK_CSS_E_LIMIT_CONDITIONS and
 *   GMARK_CSS_E_LIMIT_CONDITION_DEPTH.
 */
GMARK_API GMARK_CSS_Status gmark_css_media_list_parse(const char * text, size_t length, const GMARK_CSS_Media_Options * options,
    GMARK_CSS_Media_List ** out, GMARK_CSS_Media_Result * result);

/**
 * @brief Parse a media query list from component values: the prelude of an `@media` rule, the media of an `@import`, the argument of `media()`.
 *
 * The values must outlive the call only; everything the list keeps is copied. @return As gmark_css_media_list_parse().
 */
GMARK_API GMARK_CSS_Status gmark_css_media_list_parse_values(const GMARK_CSS_Component_Value * values, size_t count, const GMARK_CSS_Media_Options * options,
    GMARK_CSS_Media_List ** out, GMARK_CSS_Media_Result * result);

/**
 * @brief Parse one `<media-query>` (the `media()` of `@when`, or a single entry): a comma is a syntax error, and the query is the whole list.
 *
 * @return As gmark_css_media_list_parse(). The list holds exactly one query.
 */
GMARK_API GMARK_CSS_Status gmark_css_media_query_parse_values(const GMARK_CSS_Component_Value * values, size_t count, const GMARK_CSS_Media_Options * options,
    GMARK_CSS_Media_List ** out, GMARK_CSS_Media_Result * result);

/** @brief Another owner of the list (it is freed when the last lets go). Returns `list`; NULL is ignored. */
GMARK_API GMARK_CSS_Media_List * gmark_css_media_list_retain(const GMARK_CSS_Media_List * list);

/** @brief One owner fewer; the last frees the list. NULL is ignored. */
GMARK_API void gmark_css_media_list_free(const GMARK_CSS_Media_List * list);

/** @brief The number of queries (0 for the empty list). */
GMARK_API size_t gmark_css_media_list_query_count(const GMARK_CSS_Media_List * list);

/** @brief Whether query `index` was replaced by `not all` because it was invalid (an authored `not all` is not). */
GMARK_API bool gmark_css_media_list_query_replaced(const GMARK_CSS_Media_List * list, size_t index);

/** @brief The number of condition nodes in the list (queries included): the size the limit counts. */
GMARK_API size_t gmark_css_media_list_node_count(const GMARK_CSS_Media_List * list);

/**
 * @brief CSSOM's "serialize a media query list": the queries joined by `, `, the empty list as the empty string.
 *
 * Feature names and keywords are lower case, a prefixed name stays prefixed, a range keeps its range form, a ratio is `n / d` with both numbers, a math
 * function is serialized as a specified value is (`calc(3dppx)`), and `<general-enclosed>` as written. The output of a serialization parses to a list
 * that serializes to the same text.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_WRITE.
 */
GMARK_API GMARK_CSS_Status gmark_css_media_list_serialize(const GMARK_CSS_Media_List * list, const GMARK_Tree_Sink * sink);

/** @brief gmark_css_media_list_serialize() to a new NUL-terminated buffer; release it with gmark_css_media_buffer_free(). */
GMARK_API GMARK_CSS_Status gmark_css_media_list_serialize_buffer(const GMARK_CSS_Media_List * list, const GMARK_Allocator * allocator, char ** out, size_t * out_length);

/**
 * @brief Whether the text of some query as it was read differs from its canonical text: a `<general-enclosed>` with white space or a comment inside it that the canonical text does not
 * keep (`( a )`), or one that the end of the input closed (`screen and (`). Always false for a list made without its source text (GMARK_CSS_Media_Options::source).
 */
GMARK_API bool gmark_css_media_list_as_read_differs(const GMARK_CSS_Media_List * list);

/** @brief gmark_css_media_list_serialize_buffer() with each `<general-enclosed>` as it was read (see gmark_css_media_list_serialize_query_buffer()); the same text when nothing differs. */
GMARK_API GMARK_CSS_Status gmark_css_media_list_serialize_as_read_buffer(const GMARK_CSS_Media_List * list, const GMARK_Allocator * allocator, char ** out, size_t * out_length);

/**
 * @brief The text of query `index` (0 to gmark_css_media_list_query_count() - 1) to a new NUL-terminated buffer: as gmark_css_media_list_serialize_buffer() writes it, or, when
 * `as_read`, with each `<general-enclosed>` as it was read, which is what Chromium and Firefox write (`screen and (`, where the closed text is `screen and ()`; `( a )`, where it is `(a)`). The
 * canonical text is the one that reads back as the same list, closed; the as-read text is for display and for comparing a medium with the items of a CSSOM `MediaList`. Release the buffer with
 * gmark_css_media_buffer_free().
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument or an index past the end); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_media_list_serialize_query_buffer(const GMARK_CSS_Media_List * list, size_t index, bool as_read, const GMARK_Allocator * allocator, char ** out, size_t * out_length);

/** @brief Release a buffer from gmark_css_media_list_serialize_buffer(). */
GMARK_API void gmark_css_media_buffer_free(const GMARK_Allocator * allocator, char * buffer);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_MEDIA_H
