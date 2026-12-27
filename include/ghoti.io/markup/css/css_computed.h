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
 * @file css_computed.h
 * @brief Computed values: from the declarations that won the cascade, the parent's style and the environment, to the computed value of
 *   every property of an element.
 *
 * Reference: CSS Cascade Level 5 ("Resolving the CSS-wide keywords", "Defaulting"), CSS Values and Units Level 4 and 5 (computed values of
 * each value type, section 6 and 10), CSS Writing Modes 4, CSS Logical Properties 1, CSS Fonts 4, CSS Color 4 and 5, and the specification
 * of each property that the registry's `computedValue` sentence points at (every sentence of the pin is classified or listed in
 * `tools/css/computed_rules.tsv`, with the sentence quoted).
 *
 * ## What is computed from what
 *
 * gmark_css_compute_style() takes the winners of the cascade for one element (a @ref GMARK_CSS_Declaration_Block in ascending priority:
 * the cascade (css_cascade.h) builds it; a style attribute or a presentation attribute is one the caller builds), the computed style of the element it inherits from
 * (the **inheritance parent**: not necessarily the tree parent, see css_element.h), and the environment, and makes the style:
 *
 * 1. Each property is the declared value, or if there is none, the parent's computed value when the property is inherited and its initial
 *    value when it is not. `initial`, `inherit` and `unset` (inherit if inherited, else initial) are applied here; `all` (every property except `direction`,
 *    `unicode-bidi` and the custom properties) is a declaration at its place in the block's order, so that a later declaration of a property
 *    beats it and an earlier one does not. `revert` and `revert-layer` are cascade results and are refused as inputs. A **pending** value (one that holds `var()`, `env()`, `attr()`, `if()`,
 *    `inherit()`, `ident()`, `random-item()`, or is a `cycle()`) is substituted here, the custom properties first (css_substitute.h, css_custom.h): a value that
 *    comes to the guaranteed-invalid value, or to text that is not a value of the property, is invalid at computed-value time, which is `unset`. `env()`, `attr()`,
 *    `if()` and the tree counting functions ask the callbacks of the environment and of the element interface (css_element.h): GMARK_CSS_E_UNSUPPORTED naming the
 *    callback when a value needs one that is not there. A registered custom property (css_registry.h, css_at_property.h) is computed by the rules of its syntax. The importance of a declaration (`!important`) is the cascade's and is
 *    not looked at: the block is in ascending priority, and the last declaration of a property is the one that counts.
 * 2. The order of computation is fixed (`tools/css/compute_order.tsv`): `writing-mode`, `direction`, `text-orientation`, the font properties,
 *    `font-size`, `line-height`, the border styles, `position`, `float` (none under an absolutely positioned box), `ruby-position`, `display`, and then every other property. A property reads only what is
 *    above it, or the parent's style. A `ruby-text` in a horizontal ruby with `ruby-position: inter-character` has the computed `writing-mode` `vertical-rl` whatever is
 *    declared (CSS Ruby 1), which computes its `display` ahead of the order.
 * 3. A logical property is mapped to its physical slot by the element's own computed flow (css_logical.h): of the declarations of a group that
 *    map to one slot, the last in the block wins ("cascaded together as one"), and every member of the group that maps to the slot has its value.
 *    Inheritance of a flow-relative property is from the property of the same name on the parent.
 * 4. The value is computed by its **class** (gmark_css_compute_class()): the specified value as it is (`identity`); by the types the value is made
 *    of (`by-type`): absolute lengths to `px`, font-relative lengths against the computed `font-size` of the element (`rem` against the root's), viewport
 *    lengths against the environment's, container lengths by the environment's callback, angles to `deg`, times to `s`, frequencies to `Hz`, resolutions
 *    to `dppx`, numbers and integers as they are, percentages kept, math functions simplified (and clamped to the range of their slot when they
 *    resolve to one number), `light-dark()` resolved from the color scheme, `currentcolor` kept as the keyword, relative URLs resolved against the base
 *    URL, lists item by item; or by the property's own **algorithm** (the font-size keywords, `bolder`, border widths under `none`, blockification
 *    of `display`, ...). A class `unimplemented` is GMARK_CSS_E_UNSUPPORTED naming the property when a declaration needs it computed; never a guess.
 *
 * ## Values are shared
 *
 * A computed value is an immutable @ref GMARK_CSS_Value_Set. A style holds one for every property of the registry; the ones it inherits or takes from
 * the initial values are the very sets of the parent and of the context (retained), and a value that needs no change is the declared set
 * itself. So a style costs one pointer a property plus what it computed, a long chain of inheritance shares what it inherits, and a value
 * outlives the style that made it for as long as anyone holds it (gmark_css_value_set_retain()).
 *
 * ## Colors
 *
 * A computed color is the declared color with `light-dark()` resolved, a calculation in a channel computed, and `currentcolor` kept. `color-mix()`, a relative color,
 * `alpha()` and `contrast-color()` are computed by the library in the form the standard names (Color 5, 11), without gamut mapping (css-color-computation.md). A color
 * only the caller can resolve (a system color, `device-cmyk()`, a custom color space) goes to the environment's color callback if there is one; with none it is returned
 * as it was written, flagged GMARK_CSS_VFLAG_COLOR_UNRESOLVED, and never guessed.
 *
 * ## Limits and reentrancy
 *
 * The depth of an element chain (gmark_css_compute_element()) and the length of a list value are limits, each its own status. Nothing recurses
 * in the library's code; a context is immutable after it is made and may be shared by any number of threads, each computing its own styles; a style
 * is immutable and may be read by any number of threads.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_COMPUTED_H
#define GHOTI_IO_GMARK_CSS_CSS_COMPUTED_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_at_property.h>
#include <ghoti.io/markup/css/css_custom_function.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_custom.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_logical.h>
#include <ghoti.io/markup/css/css_math.h>
#include <ghoti.io/markup/css/css_property.h>
#include <ghoti.io/markup/css/css_registry.h>
#include <ghoti.io/markup/css/css_shorthand.h>
#include <ghoti.io/markup/css/css_substitute.h>
#include <ghoti.io/markup/css/css_value.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_escape.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief How a property's computed value is made (tools/css/computed_phrases.tsv and computed_rules.tsv; the generator reads the enumerators
 *   from this header, in this order).
 */
typedef enum {
  GMARK_CSS_COMPUTE_UNIMPLEMENTED = 0, ///< Not implemented: a declaration that needs it computed is GMARK_CSS_E_UNSUPPORTED.
  GMARK_CSS_COMPUTE_IDENTITY,          ///< The computed value is the specified value.
  GMARK_CSS_COMPUTE_BY_TYPE,           ///< Each value type computes as Values 4 says (see the file's description).
  GMARK_CSS_COMPUTE_ALGORITHM,         ///< The property's own algorithm (gmark_css_compute_class() says which).
  GMARK_CSS_COMPUTE_SHORTHAND,         ///< A shorthand: it has no value, its longhands do.
  GMARK_CSS_COMPUTE_ALIAS,             ///< A legacy name: it is its target.
  GMARK_CSS_COMPUTE_CUSTOM,            ///< The custom property pattern `--*`: carried as the tokens that were declared.
  GMARK_CSS_COMPUTE_CLASS_COUNT        ///< The number of classes; not one.
} GMARK_CSS_Compute_Class;

/**
 * @brief The algorithms of the properties whose computed value the specification writes as prose (the enumerators are in the order of the rows of
 *   tools/css/computed_rules.tsv by name; the generator reads them from this header).
 */
typedef enum {
  GMARK_CSS_ALGO_NONE = 0,
  GMARK_CSS_ALGO_FONT_SIZE,        ///< `font-size`: the keywords, `larger`, `smaller`, a percentage or `em` against the parent's size.
  GMARK_CSS_ALGO_FONT_WEIGHT,      ///< `font-weight`: `normal`, `bold`, `bolder`, `lighter` to a number.
  GMARK_CSS_ALGO_FONT_WIDTH,       ///< `font-width`: the keywords to a percentage.
  GMARK_CSS_ALGO_FONT_STYLE,       ///< `font-style`: `oblique` with its angle in degrees.
  GMARK_CSS_ALGO_LINE_HEIGHT,      ///< `line-height`: a number kept, a length or percentage to px.
  GMARK_CSS_ALGO_FONT_SIZE_ADJUST, ///< `font-size-adjust`: a lone number gets `ex-height`.
  GMARK_CSS_ALGO_BORDER_WIDTH,     ///< Border and outline widths: keywords to px, snapped to device pixels, whatever the style (a border of style `none` or `hidden` has a used width of 0, which getComputedStyle() answers; the computed value keeps the length).
  GMARK_CSS_ALGO_RULE_WIDTH,       ///< `column-rule-width`, `row-rule-width`: each width of the list, those inside `repeat()` too, as a border width; the rule's style changes neither the computed nor the resolved value.
  GMARK_CSS_ALGO_LINE_WIDTH,       ///< `<line-width>` keywords and numbers to px (`stroke-width`, `-webkit-text-stroke-width`).
  GMARK_CSS_ALGO_DISPLAY,          ///< `display`: blockification under `float`, `position`, the root and a flex, grid or grid lanes parent (an `inline flow-root` and a layout-internal box become `block`); inlinification of the in-flow children of ruby and run-in boxes (a `block` box becomes `inline-block`), and of the children of the inline boxes among them. And a `flow-root` inner type where `flow` was specified, on a box whose `writing-mode` differs from its parent box's.
  GMARK_CSS_ALGO_FLOAT,            ///< `float`: `none` under `position: absolute` and `fixed`.
  GMARK_CSS_ALGO_COLOR,            ///< `color`: a color computed as the other colors are, `currentcolor` kept (its used value is the inherited one, gmark_css_computed_used_color()).
  GMARK_CSS_ALGO_OPACITY,          ///< Opacities: a number or percentage clamped to 0 to 1, as a number.
  GMARK_CSS_ALGO_ZOOM,             ///< `zoom`: a percentage as a number.
  GMARK_CSS_ALGO_OVERLAY,          ///< `overlay`: `auto` is `none` unless the element is in the top layer.
  GMARK_CSS_ALGO_MATH_DEPTH,       ///< `math-depth`: `auto-add`, `add()`.
  GMARK_CSS_ALGO_TEXT_ALIGN,       ///< `text-align-all`, `text-align-last`: `match-parent`.
  GMARK_CSS_ALGO_VOICE_PITCH,      ///< `voice-pitch`, `voice-range`: a lone keyword is itself and a frequency with `absolute` is that frequency; an offset needs a table the environment lacks.
  GMARK_CSS_ALGO_VOICE_BALANCE,    ///< `voice-balance`: a number between -100 and 100.
  GMARK_CSS_ALGO_VOICE_VOLUME,     ///< `voice-volume`: `silent`, or a keyword and an offset in decibels that is not zero.
  GMARK_CSS_ALGO_VOICE_FAMILY,     ///< `voice-family`: each voice name written as identifiers is the string of them joined by one space.
  GMARK_CSS_ALGO_HYPHENATE_CHARS,  ///< `hyphenate-limit-chars`: always three values.
  GMARK_CSS_ALGO_PAIR_DUP,         ///< `border-spacing`: one length is two.
  GMARK_CSS_ALGO_BOX4,             ///< `border-image-outset`, `-slice`, `-width`: one to four values are four.
  GMARK_CSS_ALGO_REPEAT,           ///< `background-repeat` and kin: `repeat-x` and one keyword are a pair.
  GMARK_CSS_ALGO_POSITION,         ///< A `<position>`: two offsets from the top left, as lengths or percentages.
  GMARK_CSS_ALGO_POSITION_AXIS,    ///< `background-position-x` and kin: an offset and its origin.
  GMARK_CSS_ALGO_BG_SIZE,          ///< `background-size` and kin: one value is a pair, `auto` filled in.
  GMARK_CSS_ALGO_TRANSLATE,        ///< `translate`: x, y and z.
  GMARK_CSS_ALGO_SCALE,            ///< `scale`: x, y and z as numbers.
  GMARK_CSS_ALGO_ROTATE,           ///< `rotate`: an axis and an angle.
  GMARK_CSS_ALGO_SHADOW,           ///< `text-shadow`: each shadow with its four lengths and its color.
  GMARK_CSS_ALGO_WRAP_FLOW,        ///< `wrap-flow`: `auto` on a float.
  GMARK_CSS_ALGO_NUMBER_LENGTH,    ///< `stroke-dasharray`, `stroke-dashoffset`: numbers are lengths in px.
  GMARK_CSS_ALGO_WORD_SPACING,     ///< `word-spacing`: `normal` computes to zero.
  GMARK_CSS_ALGO_LETTER_SPACING,   ///< `letter-spacing`: a length of zero is `normal`.
  GMARK_CSS_ALGO_DASHARRAY,        ///< `stroke-dasharray`: numbers are lengths in px, and the values are one comma separated list.
  GMARK_CSS_ALGO_CARET_COLOR,      ///< `caret-color`: a second value of `auto` is the same as none, and is left out.
  GMARK_CSS_ALGO_KEYWORD_ALIAS,    ///< `align-content`, `justify-content`, `align-self`, `justify-self`, `align-items`, `justify-items`: the legacy `flex-start` and `flex-end` are their aliases `flow-start` and `flow-end`; `text-justify`: the legacy `distribute` computes to `inter-character`; `writing-mode`: the obsolete SVG 1.1 values `lr`, `lr-tb`, `rl` and `rl-tb` compute to `horizontal-tb`, `tb` and `tb-rl` to `vertical-rl`; `text-orientation`: the legacy `sideways-right` computes to `sideways`; `-webkit-box-orient`: `inline-axis` computes to `horizontal` and `block-axis` to `vertical`.
  GMARK_CSS_ALGO_TEXT_COMBINE,     ///< `text-combine-upright`: `digits` without its integer computes to `digits 2`.
  GMARK_CSS_ALGO_SHAPE,            ///< `clip-path`, `shape-outside`, `shape-inside`, `offset-path`, `border-shape`, `object-view-box`, `filter`, `backdrop-filter` (filter functions: omitted arguments written, percentages as numbers, amounts clamped) and the image properties (`background-image`, `mask-image`, `border-image-source`, `list-style-image`, `content`): gradients drop their defaults, write positions as percentages and expand double-position stops; `rect()` and `xywh()` are the equivalent `inset()`, positions are percentages, a ray's angle is in degrees, path data is absolute, and a default is not written.
  GMARK_CSS_ALGO_BIDI,             ///< `unicode-bidi`: on a ruby container and on an internal ruby box (a `display` of `ruby`, `ruby-base`, `ruby-text` or one of the two containers), `normal` and `embed` are `isolate` and `bidi-override` is `isolate-override`.
  GMARK_CSS_ALGO_GRID_LINE,        ///< `grid-row-start` and the other three grid lines: a calculation that is zero, which is no line number, makes the line `auto`; one that only the element's environment makes zero is line 1.
  GMARK_CSS_ALGO_CUSTOM,           ///< `--*`.
  GMARK_CSS_ALGO_LINE_OFFSET,      ///< `outline-offset`: a length snapped as a border width, which a negative one is by its absolute value.
  GMARK_CSS_ALGO_CONTINUE,         ///< `continue`: `fragments` is `overflow` on an element with layout containment.
  GMARK_CSS_ALGO_COUNT             ///< The number of algorithms; not one.
} GMARK_CSS_Compute_Algorithm;

/** @brief The name of a class ("identity", "by-type" ...). Static; "unknown" for a value that is not one. */
GMARK_API const char * gmark_css_compute_class_name(GMARK_CSS_Compute_Class klass);

/** @brief The name of an algorithm ("FONT_SIZE" ...). Static; "unknown" for a value that is not one. */
GMARK_API const char * gmark_css_compute_algorithm_name(GMARK_CSS_Compute_Algorithm algorithm);

/**
 * @brief How a property's computed value is made.
 *
 * @param registry The registry. Not NULL.
 * @param property A property of it.
 * @param algorithm Receives the algorithm (GMARK_CSS_ALGO_NONE unless the class is ALGORITHM or CUSTOM); NULL if not wanted.
 * @param partial Receives whether the algorithm leaves something of the specification undone (the row says what); NULL if not wanted.
 * @return The class; GMARK_CSS_COMPUTE_UNIMPLEMENTED for a property the registry lacks. A property the caller registered is BY_TYPE, or
 *   IDENTITY for GMARK_CSS_COMPUTED_AS_SPECIFIED; a caller's override of a generated property has the class of the generated one.
 */
GMARK_API GMARK_CSS_Compute_Class gmark_css_compute_class(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property,
    GMARK_CSS_Compute_Algorithm * algorithm, bool * partial);

/** @brief How many properties are computed before all others (the table of tools/css/compute_order.tsv). */
GMARK_API size_t gmark_css_compute_order_count(void);

/** @brief The `index`th property of that table, by name; NULL past the end. Static. */
GMARK_API const char * gmark_css_compute_order_at(size_t index);

/** @brief Whether a property must be computed (inherited, or an SVG 2 presentation attribute): never UNIMPLEMENTED. */
GMARK_API bool gmark_css_compute_required(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property);

/* ---- the context ---------------------------------------------------------------------------------- */

/** @brief Everything computing needs besides the declarations: the registry, the environment and the initial values (the struct is private). */
typedef struct GMARK_CSS_Compute_Context GMARK_CSS_Compute_Context;

/** @brief A computed style: the computed value of every property of one element (the struct is private). */
typedef struct GMARK_CSS_Computed_Style GMARK_CSS_Computed_Style;

/** @brief The allocator and limits of computing. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator; ///< NULL for the registry's.
  size_t max_element_depth;          ///< Deepest chain of inheritance parents that gmark_css_compute_element() follows. Default 100,000; at most 2^24. One more is GMARK_CSS_E_LIMIT_ELEMENTS.
  size_t max_list_items;             ///< Most items of any list a computation reads or makes. Default 65,536; at most 2^24. One more is GMARK_CSS_E_LIMIT_LIST.
  size_t max_value_nodes;            ///< Most values one computed value may have. Default 1,048,576; at most 2^28. One more is GMARK_CSS_E_LIMIT_DECLARATIONS.
  uint64_t custom_hash_seed;         ///< Keys the balance of the custom properties' map, which no choice of names an author makes may defeat. 0 (the default): a seed drawn from
                                     ///< the addresses of the context (unpredictable under address randomization). A fixed seed makes a run reproducible, not safer.
  GMARK_CSS_Substitute_Options substitute; ///< The limits of substituting `var()` and the other functions (css_substitute.h). A zeroed struct is the default.
  const GMARK_CSS_Element_Interface * elements; ///< The caller's tree, for the functions that read it (`attr()`, `sibling-index()`, `sibling-count()`, `style()`). Copied; its
                                     ///< `user` must outlive the context. NULL: a computation that needs one is GMARK_CSS_E_UNSUPPORTED, naming the callback. (gmark_css_compute_element() is
                                     ///< given a table of its own and uses that.)
  const GMARK_CSS_At_Property_Set * property_rules; ///< The registrations that `@property` rules made (css_at_property.h), or NULL. Borrowed: it must outlive the context and not change.
  const GMARK_CSS_Function_Set * function_rules; ///< The custom functions that `@function` rules define (css_custom_function.h), or NULL: a `<dashed-function>` call is then the guaranteed-invalid value, as one
                                     ///< of a name no rule defines is. Borrowed: it must outlive the context and not change while the context is used, and so must the trees whose rules it holds. A
                                     ///< function body is read when it is called, and a conditional group rule in it is asked of the environment's `condition` callback (css_element.h).
  bool has_root_scheme;              ///< Whether `root_scheme` is given. False (the default): the page's color scheme is the used scheme of the topmost style of the chain (the root).
  GMARK_CSS_Color_Scheme root_scheme; ///< For a subtree computed without its ancestors: the used color scheme of the page, which an element with `color-scheme: normal` (or none) uses
                                     ///< (Color Adjust 1: "the element color scheme is the same as the page color scheme"). Read only when `has_root_scheme`. A topmost style that declares a scheme of its own uses its own.
  bool html_document;               ///< The elements are of an HTML document: `attr()` finds an attribute of an HTML element whatever the case its name is written in, as an attribute selector does. False
                                    ///< (the default): names are compared as they are.
} GMARK_CSS_Compute_Options;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSS_Compute_Options gmark_css_compute_options_default(void);

/** @brief What a compute call reports. Plain data; filled whatever happens. */
typedef struct {
  GMARK_CSS_Status status;      ///< What the call returned.
  const char * message;         ///< A static description; never NULL after a call.
  GMARK_CSS_Property_Id property; ///< The property being computed when it failed, or 0.
  char name[96];                ///< The thing concerned, cut to fit: for GMARK_CSS_E_UNSUPPORTED the unit (`cqw`), the property or the callback that was needed.
  const char * detail;          ///< A static sentence saying which rule was broken, or NULL.
  size_t depth;                 ///< gmark_css_compute_element(): the depth of the element it was computing.
  size_t work;                  ///< Units of work done (properties computed, value nodes visited and made), for the quadratic suite.
  uint64_t substituted_tokens;  ///< The tokens that the values substituted for this element would have as text, summed (saturating): the counter the budget is held to. Not the time.
  size_t substitution_limited;  ///< How many values the budget (or the byte limit) made the guaranteed-invalid value.
  uint64_t substitution_peak;   ///< The most tokens any one value was found to have, refused ones included (at most twice the budget of a value: it stops there, not at what it would have grown to).
} GMARK_CSS_Compute_Result;

/**
 * @brief Make a context.
 *
 * The initial value of every property is parsed and computed here once; a property whose computed initial value depends on the element (it is
 * `medium`, or has an `em`) is computed again for each style.
 *
 * @param registry The registry. Not NULL; it must outlive the context and every style.
 * @param env The environment, copied (a struct from an older header is read up to its `size`); NULL for gmark_css_environment_default(). Its
 *   strings and `user` must outlive the context.
 * @param options NULL for the defaults.
 * @param out Receives the context; written only on success. Not NULL.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, an environment that does not pass gmark_css_environment_check(), the result says which
 *   field); GMARK_CSS_E_OOM; GMARK_CSS_E_INTERNAL (the generated tables and the registry disagree); the status of a grammar limit
 *   (GMARK_CSS_E_LIMIT_DEFINITION_NODES, GMARK_CSS_E_LIMIT_DEFINITION_DEPTH, GMARK_CSS_E_LIMIT_DEFINITION and the others of
 *   css_grammar.h) when the grammar of a longhand does not fit the limits the registry was made under: the result's `property` and `name` say
 *   which was found first. A context needs the initial value of every longhand. A shorthand whose grammar does not fit does not stop it
 *   (its declarations are unjudgeable, as in a style sheet). The status of a match limit (GMARK_CSS_E_LIMIT_WORK and the others)
 *   when an initial value cannot be parsed under the registry's match options.
 */
GMARK_API GMARK_CSS_Status gmark_css_compute_context_new(const GMARK_CSS_Registry * registry, const GMARK_CSS_Environment * env,
    const GMARK_CSS_Compute_Options * options, GMARK_CSS_Compute_Context ** out, GMARK_CSS_Compute_Result * result);

/**
 * @brief Free a context; NULL is ignored.
 *
 * A style made with the context holds it (and the `@property` registrations it was made with) until the style is freed, so a context may be freed while styles of it are still read. What
 * the context only borrows (the registry, the environment's strings, callbacks and `user`) must still outlive every style.
 */
GMARK_API void gmark_css_compute_context_free(GMARK_CSS_Compute_Context * context);

/** @brief The registry of a context. */
GMARK_API const GMARK_CSS_Registry * gmark_css_compute_context_registry(const GMARK_CSS_Compute_Context * context);

/* ---- computing a style ---------------------------------------------------------------------------- */

/**
 * @brief Compute the style of one element.
 *
 * @param context The context. Not NULL.
 * @param block The declarations that won the cascade, in ascending priority; NULL for none. Its registry must be the context's.
 * @param parent The computed style of the inheritance parent, or NULL for the root of inheritance (the document element): its inherited
 *   properties are initial, `inherit` is `initial`, and `rem` is its own `font-size`.
 * @param element The element, for the callbacks of the environment that take one (container sizes); NULL for none. With an element table in the context
 *   (GMARK_CSS_Compute_Options::elements) it is also read for what the element is: `display: contents` computes to `none` on the elements CSS Display 3, Appendix B names (the replaced
 *   elements and form controls of HTML, every MathML element, and the SVG elements whose children cannot be hoisted). The style is taken to be the element's own: the style of a
 *   pseudo-element is made by gmark_css_style_compute() with its `pseudo` option, which applies none of those.
 * @param quirks Whether the element's document is in quirks mode (GMARK_TREE_MODE_QUIRKS; limited-quirks is not): the absolute `font-size` keywords then take their quirks table
 *   (GMARK_CSS_Environment::default_font_size). The mode is the document's, not the context's: one context computes for documents of either. Give the same value for an element and the
 *   elements it inherits from.
 * @param out Receives the style; written only on success. Free it with gmark_css_computed_free(). Not NULL.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument; a `revert` or a pending value in the block; the registries differ); GMARK_CSS_E_UNSUPPORTED
 *   (a declared property is `unimplemented`, or a callback the environment lacks was needed: the result names it; no style is made); GMARK_CSS_E_OOM;
 *   GMARK_CSS_E_LIMIT_LIST; GMARK_CSS_E_LIMIT_DECLARATIONS.
 */
GMARK_API GMARK_CSS_Status gmark_css_compute_style(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Declaration_Block * block,
    const GMARK_CSS_Computed_Style * parent, GMARK_CSS_Element_Handle element, bool quirks, GMARK_CSS_Computed_Style ** out,
    GMARK_CSS_Compute_Result * result);

/** @brief Where gmark_css_compute_element() asks for the declarations of an element. */
typedef struct {
  void * user; ///< Passed to `declarations`.
  /** Gives the block of an element (borrowed: it must stay valid until the call returns) or NULL for none. Return anything but GMARK_CSS_OK to stop. */
  GMARK_CSS_Status (*declarations)(void * user, GMARK_CSS_Element_Handle element, const GMARK_CSS_Declaration_Block ** block);
} GMARK_CSS_Declaration_Source;

/**
 * @brief Compute the style of an element and, on the way, of every element it inherits from, from the root down.
 *
 * The chain of inheritance parents (css_element.h) is followed iteratively up to `max_element_depth`, and each style is computed from its
 * parent's, so the work is linear in the depth. Only the style of `element` is returned; the others are freed.
 *
 * @param context The context. Not NULL.
 * @param iface The element table; it needs `inheritance_parent` or `parent`. Not NULL.
 * @param source The declarations of an element. Not NULL.
 * @param element The element. Not NULL.
 * @param quirks Whether its document is in quirks mode, for every style of the chain (as for gmark_css_compute_style()).
 * @param out Receives its style. Not NULL.
 * @param result NULL, or filled (its `depth` is where the failure was).
 * @return As gmark_css_compute_style(); GMARK_CSS_E_UNSUPPORTED naming `parent` when the table has neither parent callback;
 *   GMARK_CSS_E_LIMIT_ELEMENTS (the chain is deeper than `max_element_depth`); whatever `declarations` returned.
 */
GMARK_API GMARK_CSS_Status gmark_css_compute_element(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Element_Interface * iface,
    const GMARK_CSS_Declaration_Source * source, GMARK_CSS_Element_Handle element, bool quirks, GMARK_CSS_Computed_Style ** out,
    GMARK_CSS_Compute_Result * result);

/**
 * @brief Let go of a style: the last owner frees it and releases its values (a value retained from it outlives it); NULL is ignored.
 * A style is reference counted (with atomic counts, so any thread may hold and release it); one a call returns has one owner.
 */
GMARK_API void gmark_css_computed_free(GMARK_CSS_Computed_Style * style);

/**
 * @brief The style to draw an element with: `style` itself, or for an element in a visited link the same with the colors that `:visited` rules give it.
 *
 * Only a match context with GMARK_CSS_VISITED_RESTRICTED makes a second style. `style` is what a program may read; what this returns says what was visited, so it is for drawing and
 * is not to be handed to script. It differs from `style` in `color`, `background-color`, the border, outline, column rule, text decoration and text emphasis colors,
 * `-webkit-text-fill-color`, `-webkit-text-stroke-color`, `caret-color`, `fill` and `stroke`, and keeps the alpha `style` has.
 *
 * @param style A computed style, or NULL.
 * @return A style that lives as long as `style` does (retain it to keep it longer); NULL for NULL.
 */
GMARK_API const GMARK_CSS_Computed_Style * gmark_css_computed_painted(const GMARK_CSS_Computed_Style * style);

/** @brief Another owner of the style, to be released with gmark_css_computed_free(). Thread-safe. NULL is returned as NULL. */
GMARK_API GMARK_CSS_Computed_Style * gmark_css_computed_retain(GMARK_CSS_Computed_Style * style);

/**
 * @brief A style with the inherited properties of one style and everything else of another.
 *
 * Every inherited property but `writing-mode`, `direction` and `text-orientation` (what CSS Pseudo-Elements 4 has a box on a first formatted line inherit from the `::first-line`) has the
 * value of `inherited`; those three, every other property, the custom properties, the flow, the zoom and the root are `style`'s. The values are computed already, so nothing is resolved
 * again: a length that `style` gave in `em` stays what it came to at `style`'s own font size. Its use is an atomic inline on a first formatted line, whose font and other inherited
 * properties are the line's while its widths, padding and margins stay what they are off the line, as browsers have it; to compute those against the line too, use
 * gmark_cssom_document_computed_style_with_parents() alone.
 *
 * The result has no cascade of its own (gmark_css_computed_cascaded() is NULL) and no diagnostics; marks of assumed metrics go with the values.
 *
 * @param style The style everything else is taken from. Not NULL. @param inherited The style the inherited properties are taken from. Not NULL.
 * @param out Receives the style, one owner; written only on success. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, or styles of two compute contexts); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_with_inherited(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Computed_Style * inherited,
    GMARK_CSS_Computed_Style ** out);

/**
 * @brief The computed value of a property.
 *
 * @param style The style. Not NULL.
 * @param property A property of the context's registry (an alias is followed; a shorthand has no value).
 * @param set Receives the value, owned by the style (retain it to keep it); NULL if not wanted. A property whose class is `unimplemented`
 *   and that no declaration touched has the value it inherits or its initial value if that exists.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (an id that is not a property, or a shorthand); GMARK_CSS_E_UNSUPPORTED (the property has no value in
 *   this style: it is `unimplemented` and has no initial value).
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_value(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property,
    const GMARK_CSS_Value_Set ** set);

/** @brief The root value of the computed value of a property (gmark_css_value_set_root() of the above); NULL where there is none. */
GMARK_API const GMARK_CSS_Value * gmark_css_computed_root(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property);

/**
 * @brief Whether the computed `text-align-all` is one that an `align` attribute or a `center` element gave, on the element or inherited from an ancestor.
 *
 * HTML's "align descendants" goes with it: browsers align blocks only while that value is in effect, so a declared `text-align` in between ends it, and a
 * `table` element takes `start` instead of it. False for NULL and for every value a style sheet declared.
 */
GMARK_API bool gmark_css_computed_text_align_from_html(const GMARK_CSS_Computed_Style * style);

/**
 * @brief The length of a computed percentage against a basis: `p / 100 * basis`, rounded to a double once.
 *
 * A percentage that a calculation folded (`calc(100% / 9)`, `calc(50% + 50%)`) is the number `p` and the remainder `p` could not hold
 * (GMARK_CSS_Value::number_lo); the length is the exact product of both, rounded once, so that a basis for which the length is exactly
 * halfway between two points of a grid is halfway between them here as well, which `p / 100 * basis` over the double `p` is not. For a
 * percentage that was read as a token the remainder is zero and the result is the nearest double to `p * basis / 100`. A caller that
 * resolves a computed percentage against a basis calls this and not its own arithmetic.
 *
 * @param value A value of kind GMARK_CSS_VAL_PERCENTAGE (not a calculation).
 * @param basis The basis in px (any finite or infinite double; the arithmetic is plain double arithmetic outside the range 1e-100 to 1e100).
 * @param px Receives the length.
 * @return true; false (nothing written) when `value` is NULL or not a percentage, or `px` is NULL.
 */
GMARK_API bool gmark_css_percentage_resolve(const GMARK_CSS_Value * value, double basis, double * px);

/**
 * @brief The two arguments of a computed `calc-size()` (CSS Sizing 4, 7 "Calculating With Intrinsic Sizes"): its **basis** and its **calculation**.
 *
 * A sizing property's computed value is a `calc-size()` when one was written or when an interpolation made one (a `calc-size()` with a length or a keyword, or a keyword with a
 * `<length-percentage>` under `interpolate-size: allow-keywords`). "Before used value time, calc-size() functions are not resolved or simplified": the computed value keeps the basis and the
 * calculation, lengths in px, and a layout resolves it.
 *
 * The basis is one of: a keyword (`auto`, `min-content`, `max-content`, `fit-content`, `stretch`, and `content` for `flex-basis`; the alias `-webkit-fill-available` computes to `stretch`), the
 * function `fit-content(<length-percentage>)`, a `<length-percentage>` (a length, a percentage or a calculation of them, flagged GMARK_CSS_VFLAG_MATH_BARE), the keyword `any`, or another
 * `calc-size()` (nesting is kept: `calc-size(calc-size(min-content, size + 20px), 2 * size)`). The calculation is a value with GMARK_CSS_VFLAG_MATH and GMARK_CSS_VFLAG_MATH_BARE whose
 * `math` is the simplified tree, in which `size` is a GMARK_CSS_MATH_SYMBOL leaf, or, when it has no `size` and simplified to one, a length in px, a percentage or a zero
 * (`calc-size(any, 30px)`); resolve either with gmark_css_calc_size_resolve().
 *
 * @param value A computed value (gmark_css_computed_root()).
 * @param basis Receives the basis (may be NULL).
 * @param calculation Receives the calculation (may be NULL).
 * @return true when `value` is a `calc-size()`; false (nothing written) otherwise.
 */
GMARK_API bool gmark_css_calc_size_parts(const GMARK_CSS_Value * value, const GMARK_CSS_Value ** basis, const GMARK_CSS_Value ** calculation);

/**
 * @brief The used size of a computed `calc-size()` (CSS Sizing 4, 7.2 "Resolving calc-size()"): its calculation resolved "by substituting in the used value of the calc-size basis for the
 *   size keyword ... and evaluating any percentages normally (if they are definite) or against 0px (if they are not)".
 *
 * The layout supplies the used size of the basis, which is its own to find: the size the keyword or `fit-content()` gives in the context; a `<length-percentage>` or an
 * `anchor-size()` through gmark_css_value_resolve_length() (a percentage of a basis that is not definite is then whatever the property's percentage behavior says, `auto` for `width`);
 * any number for `any` (a calculation beside `any` has no `size`: "calc-size(any, size / 2) ... declaration is invalid"); and for a nested `calc-size()` the result of this function on it
 * ("The calc-size calculation will use the size of the inner calc-size() as its size keyword").
 *
 * The calculation is resolved in the layout's environment: `env->has_percent_basis` says whether its percentages are definite (without it they are of 0px), `env->anchor` answers its
 * `anchor-size()` functions (Anchor Positioning 1: anchor-size() is a `<length>` of the sizing properties, so of a `calc-size()` too), and the other callbacks are asked for what they
 * answer in gmark_css_math_resolve(). `size` is this function's own and the only keyword such a calculation reads, so `env->symbol` is not asked. The lengths of a computed value are absolute px (unscaled, like every computed
 * length: multiply the result by gmark_css_computed_effective_zoom()), and so are those of `basis_size`, the percentage basis and what `env->anchor` answers. Nothing is clamped (a
 * sizing property's negative used value is the layout's to floor), and the result may be infinite or NaN.
 *
 * @param value A computed `calc-size()`.
 * @param basis_size The used size of its basis, in px.
 * @param env NULL, or the environment.
 * @param allocator NULL for the default; used for the walk's stack.
 * @param px Receives the size; written only when `*resolved`. Not NULL.
 * @param resolved Receives whether everything in the calculation could be resolved. False for an `anchor-size()` that `env->anchor` does not answer and that has no fallback: the
 *   declaration is then invalid at computed-value time (Anchor Positioning 1, "Resolution of anchor-size()"). Written on success. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID when `value` is not a `calc-size()` or an argument is NULL; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_calc_size_resolve(const GMARK_CSS_Value * value, double basis_size, const GMARK_CSS_Math_Env * env, const GMARK_Allocator * allocator, double * px,
    bool * resolved);

/** @brief The used value of `color`: a color, never the keyword. The computed value of `color` is `currentcolor` when that is what the declaration said ("The currentcolor keyword
 *   computes to itself", Color 4), and its used value is then "the resolved inherited value": the used value of `color` of the parent, and at the root the initial value. This is the
 *   color a painter, or a `currentcolor` in any other property, needs. For a highlight pseudo-element that inherited the keyword it is the used `color` of its originating element.
 * @param style The style. @param set Receives the value, owned by the style (retain it to keep it).
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (no style, or a registry with no `color`). */
GMARK_API GMARK_CSS_Status gmark_css_computed_used_color(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Value_Set ** set);

/**
 * @brief The used color scheme of an element, and whether it is the user agent's default (Color Adjust 1, 2.3, "To determine the used color scheme").
 */
typedef struct {
  GMARK_CSS_Color_Scheme scheme; ///< `light` or `dark`.
  bool defaulted;                ///< The scheme is the user agent default, because the page (or the element) names no scheme the user agent supports: "annotate that this color scheme was defaulted".
} GMARK_CSS_Used_Color_Scheme;

/**
 * @brief The used color scheme of the element a style belongs to: its **element color scheme** (Color Adjust 1, 2.3 and 2.4).
 *
 * It is the scheme the user agent uses for the element's system colors, for `light-dark()` (which this library has already resolved in the computed value of every color),
 * for the default colors of its scrollbars and form controls, and, on the root, for the canvas. The function is of the style's own **computed `color-scheme`**, of the
 * environment's `color_scheme` (the user's preference; no preference does not exist, and an overriding preference is not modeled, so the preference is `light` or `dark`),
 * and of the **page color scheme**:
 *
 * - `color-scheme: normal`, or a list that names neither `light` nor `dark`: the element's scheme is the page's (and is `defaulted` if the page's is).
 * - A list that names `light` or `dark`: the preference if the list names it, else the first of `light` and `dark` the list names (`only` forbids overriding and the
 *   preference has no override here, so it changes nothing).
 * - In forced colors mode (css_forced_colors.h) an element that is adjusted has `color-scheme: light dark`, so its scheme is the preference, which a theme of the environment sets.
 * - The page color scheme is the root element's used scheme (the same algorithm over the root's `color-scheme`, a root that says `normal` being the user agent default,
 *   light and `defaulted`, whatever the preference), or, for a subtree computed without its ancestors, GMARK_CSS_Compute_Options::root_scheme (not `defaulted`; a subtree
 *   with no `root_scheme` takes the default, light and `defaulted`).
 *
 * @param style The style. Not NULL.
 * @param out Receives the scheme. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument).
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_used_color_scheme(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Used_Color_Scheme * out);

/**
 * @brief The used color scheme of the page the style belongs to (the root element's): what an element with `color-scheme: normal` uses, and what `prefers-color-scheme` reports
 *   for the document. For a style computed with no ancestors and no GMARK_CSS_Compute_Options::root_scheme it is the user agent default.
 *
 * @param style The style. Not NULL.
 * @param out Receives the scheme. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID.
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_page_color_scheme(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Used_Color_Scheme * out);

/**
 * @brief Whether the computed value of a property of a style is the property's computed initial value, told apart from the reasons it cannot be said.
 *
 * The initial value is the one `property: initial` would have computed to **on this element, in this style's context**, so that a value that depends on the context is
 * compared after it is computed there: `medium` as a border width is 3px, the `font-size` of the environment is `medium`, an initial value with an `em` is made against the
 * element's own `font-size`, the initial `color` is the color of the scheme the element uses, and the blockification of an initial `display` (a root, a floated or absolutely
 * positioned box, an item of a flex or grid container) is applied, so an absolutely positioned element whose `display` is `block` has `display` at its initial value and a
 * child of a block whose `display` is `block` has not. `legacy`, the initial `justify-items`, is the parent's value when that holds `legacy`; a member of a position group
 * (`background-position-inline`) says the slot's initial value in its own words; and the `content` of a `::before` or `::after` is initial as `none`, which is what a `normal` there computes to.
 * A style keeps what it needs of its parent for this (a few value sets, never the parent), so the answer does not depend on the parent being there.
 *
 * Two values are equal when they are the same computed value as the library writes it (gmark_css_computed_serialize()): a calculation the computation kept is equal to another
 * that is written the same, the order of its operands included; a number is equal to the same number however it was spelled (`opacity: 100%`, `1.0` and `1`); and a length is equal to
 * the same length in another unit (`0.3em` at a font size of 10px and `3px`). What is kept as it was written stays different from another way of writing the same thing: a
 * percentage is not a length (`margin-top: 0%` is not `0px`), a calculation that keeps a percentage is not the zero it comes to, `currentcolor` is not the color it stands for, and a color
 * the library keeps as a keyword is not the same color written as a function. The answer for an unstyled element is true for every property that has an initial value; a declaration
 * of the initial value, of `initial`, of `unset` on a property that is not inherited, or of a calculation or `var()` that comes to it, makes it true as well. The answer is about the value:
 * a value that is initial because the parent's is, is initial (gmark_css_computed_specified() says where a value came from). `overflow-x` and `overflow-y` are one pair, and a
 * `visible` that the other makes `auto` is not initial.
 *
 * What the answer is for what is not an ordinary longhand:
 * - **an alias** is its target (as gmark_css_computed_value()), and **a logical property** is asked as it is: it is initial when its value is its own initial value,
 *   which is the initial value of the physical property that shares its slot (said in the member's own words where a position group needs them);
 * - **a shorthand**, and an alias of one, has no value: GMARK_CSS_E_INVALID. Ask its longhands (gmark_css_registry_longhand());
 * - **the custom property pattern `--*`** is not a property with a value of its own: GMARK_CSS_E_INVALID. A custom property is read by its name (gmark_css_computed_custom_find(), where the
 *   guaranteed-invalid value, which is the initial value of one that is not registered, is the absence of the property);
 * - **a property the library computes no value for and that has no initial value** is GMARK_CSS_E_UNSUPPORTED, as in gmark_css_computed_value(). No longhand of the pin is one: the legacy `-webkit-box-*` and
 *   `-webkit-user-select` are aliases, `glyph-orientation-vertical` is a shorthand and `voice-family` has a grammar and a computed value.
 *
 * The style is not changed and may be asked by any number of threads.
 *
 * @param style The style. Not NULL.
 * @param property A property of the context's registry.
 * @param is_initial Receives the answer; written only on GMARK_CSS_OK. Not NULL.
 * @return GMARK_CSS_OK (the answer is in `is_initial`, true or false); GMARK_CSS_E_INVALID (a NULL argument, an id that is not a property of the registry, a shorthand, the custom
 *   property pattern); GMARK_CSS_E_UNSUPPORTED (the style has no value for the property, or the property has no initial value); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_is_initial_status(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property, bool * is_initial);

/** @brief gmark_css_computed_is_initial_status() as a `bool`: true only when the answer is "initial". False means "not initial" and also every status that is not GMARK_CSS_OK (a shorthand, the
 *   custom property pattern, a property with no value, out of memory): a caller that must tell them apart calls the status form. */
GMARK_API bool gmark_css_computed_is_initial(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property);

/** @brief The context (GMARK_CSS_Cascade_Entry::names_context) of the tree scope whose `@keyframes` the `animation-name` of the style names: the tree scope of the declaration that won it (0 when none did, and
 *   for the document). "A tree-scoped reference ... captures the root of the element hosting the stylesheet that the property is declared in": a `::part()` rule of the outer tree names the outer tree's
 *   animations whatever tree the element is in. */
GMARK_API uint32_t gmark_css_computed_animation_context(const GMARK_CSS_Computed_Style * style);

/** @brief The context of the tree scope whose tree-scoped names the computed value of a property refers to (the names `@font-face`, `@font-feature-values`, `@counter-style`, `@color-profile`,
 *   `@font-palette-values` and `@keyframes` define: the value of `font-family`, `font-palette`, `list-style-type` and `animation-name`, a `color()` in any color property, and so on).
 *
 * "A tree-scoped reference ... captures the root of the element hosting the stylesheet that the property is declared in ... This root reference stays with the tree-scoped reference as it is
 * inherited" (CSS Shadow Module 1): it is the context of the declaration that gave the value (GMARK_CSS_Cascade_Entry::names_context), and an inherited value keeps the context its parent's has,
 * so an element of a shadow tree that inherits `font-family` from the document's `body` refers to the document's `@font-face`, and one that a `::part()` rule of the outer tree styles refers to
 * the outer tree's. The context of the document's own tree, of an initial value and of a value with no declaration behind it is 0. Pass it to the finds of a set made for that context
 * (gmark_css_atrule_set_font_faces_in() and the others, which search that set and then the ones above it). 0 for a NULL style or a property the style has none for.
 */
GMARK_API uint32_t gmark_css_computed_declaration_context(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property);

/** @brief The element's flow: its computed `writing-mode`, `direction` and `text-orientation`. */
GMARK_API GMARK_CSS_Flow gmark_css_computed_flow(const GMARK_CSS_Computed_Style * style);

/**
 * @brief The element's **effective zoom** (CSS Viewport 1, "The zoom property"): "the product of its computed value of 'zoom' and all flat tree ancestors' computed values of 'zoom'"
 *   (the inheritance parent is the flat tree parent, css_element.h), a positive finite number; 1 for NULL.
 *
 * Computed values are **unscaled**: no length of a computed style is multiplied by it. The text applies zoom at used-value time ("the used value of a CSS property ... is pre-multiplied
 * (before any other steps in the used value stage) by the used value of 'zoom' for the element", and "The used value for zoom is always its effective zoom"), and `getComputedStyle()`
 * answers unscaled lengths ("Computed style APIs ... that are non-auto and non-percentage lengths must be unscaled"). So a layout multiplies every absolute length of the computed
 * style by this number before it uses it (font sizes, line heights, `em`, `rem`, `lh` and viewport units resolved to px included: the computed px are unscaled, Chromium 156 and Firefox
 * 158 agree), leaves `auto` and percentages alone ("'zoom' has no effect on <length> property values with computed values that are auto or <percentage>"), and multiplies the natural
 * size of replaced elements, background images and nested frames by it. The one computed-time effect is the snapping of a border width (and every length "snapped as a border width"),
 * which is done in the element's device pixels: the device pixel ratio times this number (css_element.h, GMARK_CSS_Environment::device_pixel_ratio).
 */
GMARK_API double gmark_css_computed_effective_zoom(const GMARK_CSS_Computed_Style * style);

/**
 * @brief The device pixel ratio a style was computed at (css_element.h, GMARK_CSS_Environment::device_pixel_ratio); 1 for NULL.
 *
 * A border width of the style is a whole number of device pixels at this ratio and at no other, so a layout that works in device pixels multiplies the lengths of the style by it, times
 * gmark_css_computed_effective_zoom(), and has those widths whole again.
 */
GMARK_API double gmark_css_computed_device_pixel_ratio(const GMARK_CSS_Computed_Style * style);

/** @brief The grouping property values of a computed style (CSS Transforms 2, "Grouping property values"): a bit for each that is present (gmark_css_computed_grouping()). */
typedef enum {
  GMARK_CSS_GROUPING_OVERFLOW = 1u << 0,           ///< `overflow-x` or `overflow-y` other than `visible`.
  GMARK_CSS_GROUPING_OPACITY = 1u << 1,            ///< `opacity` less than 1.
  GMARK_CSS_GROUPING_FILTER = 1u << 2,             ///< `filter` other than `none`.
  GMARK_CSS_GROUPING_CLIP = 1u << 3,               ///< `clip` other than `auto`.
  GMARK_CSS_GROUPING_CLIP_PATH = 1u << 4,          ///< `clip-path` other than `none`.
  GMARK_CSS_GROUPING_ISOLATION = 1u << 5,          ///< `isolation: isolate`.
  GMARK_CSS_GROUPING_MASK_IMAGE = 1u << 6,         ///< A layer of `mask-image` other than `none`.
  GMARK_CSS_GROUPING_MASK_BORDER_SOURCE = 1u << 7, ///< `mask-border-source` other than `none`.
  GMARK_CSS_GROUPING_MIX_BLEND_MODE = 1u << 8,     ///< `mix-blend-mode` other than `normal`.
  GMARK_CSS_GROUPING_PAINT_CONTAINMENT = 1u << 9,  ///< Paint containment that takes effect: `contain: paint`, `strict` or `content`, or `content-visibility: auto` or `hidden`.
  GMARK_CSS_GROUPING_VIEW_TRANSITION_NAME = 1u << 10 ///< `view-transition-name` other than `none` (CSS View Transitions 1, "Rendering Consolidation": such an element is "flattened in 3D transforms", "at any time").
} GMARK_CSS_Grouping;

/**
 * @brief The grouping property values present on an element (CSS Transforms 2, "Grouping property values"): those that "require the user agent to create a flattened representation of the
 *   descendant elements before they can be applied, and therefore force the element to have a used style of flat for preserve-3d". A bit of @ref GMARK_CSS_Grouping for each.
 *
 * Every one is a computed-value matter. `isolation` counts when it is `isolate` (Compositing 1 isolates the group of every stacking context, which is not the property's value). Paint
 * containment counts where CSS Containment 2 lets it take effect: not on an element whose `display` is `none` or `contents`, an internal table box other than `table-cell`, an internal ruby
 * box, or a non-atomic inline-level box, which `display: inline` is unless the element is replaced. `overflow: clip` counts, in either axis, where the text leaves it out: the browsers
 * flatten for it (w3c/csswg-drafts issue 6374).
 *
 * @param style The computed style; NULL is 0.
 * @param replaced Whether the element is a replaced element (its inline-level box is atomic).
 */
GMARK_API uint32_t gmark_css_computed_grouping(const GMARK_CSS_Computed_Style * style, bool replaced);

/**
 * @brief The used value of `transform-style` is `preserve-3d` (CSS Transforms 2: "Used value: flat if a grouping property is present, specified keyword otherwise"): its computed value is
 *   `preserve-3d` and gmark_css_computed_grouping() is 0. Only then does the element establish or extend a 3D rendering context; the computed `preserve-3d` alone makes the stacking context
 *   and the containing block for all descendants.
 *
 * @param style The computed style; NULL is false.
 * @param replaced As for gmark_css_computed_grouping().
 */
GMARK_API bool gmark_css_computed_used_preserve_3d(const GMARK_CSS_Computed_Style * style, bool replaced);

/** @brief Whether the style's box is a vertical legacy box: `display` was specified `-webkit-box` or `-webkit-inline-box` and `-webkit-box-orient` computes to `vertical`.
 *
 * It is the condition under which `continue: -webkit-legacy` takes effect (CSS Overflow 4; `-webkit-line-clamp` sets that value), and `display` alone cannot say it: a box of this kind whose
 * `continue` is not `normal` computes to `flow-root` (`inline-block` for an inline-level one), as an author's `flow-root` does. A caller that lays lines out clamps when the computed
 * `continue` is `collapse` or `discard`, or is `-webkit-legacy` and this is true. NULL, a style of a registry without these properties and a box of any other `display` are false. */
GMARK_API bool gmark_css_computed_is_vertical_webkit_box(const GMARK_CSS_Computed_Style * style);

/**
 * @brief The `display` the box would have if it were neither positioned nor floated: the value the static position of an absolutely positioned box is found with.
 *
 * CSS Positioned Layout 3 ("Calculating the Static Position and the Static-Position Rectangle") assumes that `float` and `position` have their initial values, "and can consequently require
 * assuming a different hypothetical value for `display`". The computed `display` of a floated or absolutely positioned box is already blockified, so it cannot say whether the box was inline
 * level. This value can: it is the computed `display` made again with `float: none` and `position: static`. Every other adjustment is kept: the root, a flex or grid item (an absolutely
 * positioned child of a flex container is taken as its sole item) stays blockified, an in-flow box in a ruby box stays inlinified, a box whose writing mode differs from its parent box's
 * stays `flow-root` or `inline-block`, `contents` and `none` stay, and a `-webkit-box` that clamps stays what it clamps to. For a box that neither `float` nor `position` blockifies the
 * value is the computed `display`.
 *
 * @param style The computed style. NULL gives NULL.
 * @return The value, owned by the style and valid while it lives; NULL where the registry has no `display`.
 */
GMARK_API const GMARK_CSS_Value * gmark_css_computed_static_display(const GMARK_CSS_Computed_Style * style);

/** @brief How many custom properties the style has a value for. NULL is 0. */
GMARK_API size_t gmark_css_computed_custom_count(const GMARK_CSS_Computed_Style * style);

/**
 * @brief The `index`th custom property that has a value, in the order of their names.
 *
 * A custom property whose value is the guaranteed-invalid value is not counted and not returned (css_custom.h). A registered custom property
 * (css_registry.h, css_at_property.h) is, with its initial value when nothing sets it.
 *
 * @param style The style.
 * @param index Which one.
 * @param name Receives the name, owned by the style; NULL if not wanted.
 * @param value Receives its computed value, owned by the style (retain it to keep it); NULL if not wanted.
 * @return true, or false past the end.
 */
GMARK_API bool gmark_css_computed_custom_at(const GMARK_CSS_Computed_Style * style, size_t index, GMARK_CSS_String * name,
    const GMARK_CSS_Custom_Value ** value);

/**
 * @brief The computed value of a custom property, by name (case-sensitive).
 *
 * @param style The style. Not NULL.
 * @param name The name, `--` and the rest.
 * @param length Its length.
 * @param value Receives the value, owned by the style; NULL if not wanted.
 * @return true if the property has a value; false for the guaranteed-invalid value (an unset property, a cycle, a missing variable, a value too long).
 */
GMARK_API bool gmark_css_computed_custom_find(const GMARK_CSS_Computed_Style * style, const char * name, size_t length, const GMARK_CSS_Custom_Value ** value);

/**
 * @brief The font quantities a value was made from that nothing measured: what the style's computation assumed.
 *
 * The units `ex`, `ch`, `cap`, `ic` and `lh`, and their root forms, need numbers only a font has. When the environment's `font_metric` or
 * `normal_line_height` callback (css_element.h) is absent or declines, what CSS Values 4 says to assume (and, where it states no number, the figure
 * the callback's documentation gives) is used, and the value that comes of it carries the bit of the unit that was written. `font-size: math` is the same: where
 * the scale between two levels of `math-depth` depends on the constants of the font's MATH table and the `math_constants` callback is absent or declines, the size is
 * made as for a font with no MATH table and carries GMARK_CSS_ASSUMED_MATH. A caller that must not lay out from a guess refuses a property whose mask is not 0, and names
 * the unit with gmark_css_assumed_metric_name().
 *
 * The mark follows the value, not the declaration:
 * - a length, a number or a calculation made from a marked length (`calc()`, an `em` of a guessed `font-size`, a percentage or a `line-height` number of it, `currentcolor` of a marked `color`);
 * - an inherited value, `inherit`, `unset` and a descendant's `rem` or `rlh` of a guessed root;
 * - a font metric asked of a font that was itself described by a marked value (its size, family, weight, width, style or flow);
 * - a custom property, registered or not, and every `var()`, `inherit()`, `if(style(...))` and custom function that read it;
 * - the values of animations and transitions that were made from marked values (the keyframes' computed values, the underlying value, a transition's start and end);
 * - a value that is the fallback because a marked value was invalid or lost a `style()` query. Where that leaves a custom property with no value at all, every
 *   name with no value in that style and below it answers with the bits (gmark_css_computed_custom_assumed()).
 *
 * The marks say "this was or may have been decided by an assumption". They err on that side: a value that read a marked value carries the bit even if the
 * number it came to would be the same with any metric.
 *
 * What no **style** marks is whether a rule applies at all. A `@container` condition answered with such a length says so in the dependency report of the call, not on the style: the `assumed` of
 * the element's line for that container (css_condition.h, GMARK_CSS_Container_Read), for a caller that turned the report on. A media condition is answered from the environment of
 * the media query, and the call it was evaluated with says which metrics were assumed (GMARK_CSS_Condition_Call::media_assumed): `matchMedia()` and an evaluation of the caller's, and for the
 * `@media`, `@import` and `@when` rules of a rule index gmark_css_rule_index_media_assumed() (a document's: gmark_cssom_document_index()). An `if(media(...))` is the caller's `condition`
 * callback, which answers from a call of its own. The sizes behind the container units are the caller's own (`container_size`).
 *
 * Text that leaves the library beside a computed value carries its marks beside it: commitStyles() (gmark_anim_style_values_assumed()) and the keyframes of a CSS animation or transition from
 * getKeyframes() (gmark_anim_keyframes_property_assumed(), kept when an effect is copied from them). Text a script gives an animation (setKeyframes(), the keyframes argument) is taken as written:
 * it carries no mark in, and the values computed from it on the element are marked there as any other.
 */
typedef enum {
  GMARK_CSS_ASSUMED_EX = 1 << 0,   ///< `ex`.
  GMARK_CSS_ASSUMED_CH = 1 << 1,   ///< `ch`.
  GMARK_CSS_ASSUMED_CAP = 1 << 2,  ///< `cap`: neither the cap height nor the ascent was given (an ascent is the value CSS Values 4 defines without a cap height: GMARK_CSS_METRIC_ASCENT).
  GMARK_CSS_ASSUMED_IC = 1 << 3,   ///< `ic`.
  GMARK_CSS_ASSUMED_LH = 1 << 4,   ///< `lh` of a `normal` line height.
  GMARK_CSS_ASSUMED_REX = 1 << 5,  ///< `rex`.
  GMARK_CSS_ASSUMED_RCH = 1 << 6,  ///< `rch`.
  GMARK_CSS_ASSUMED_RCAP = 1 << 7, ///< `rcap`.
  GMARK_CSS_ASSUMED_RIC = 1 << 8,  ///< `ric`.
  GMARK_CSS_ASSUMED_RLH = 1 << 9,  ///< `rlh` of a `normal` line height of the root.
  /** The scale of `font-size: math` between two levels of `math-depth` that depends on the font's OpenType MATH table, which nothing gave (GMARK_CSS_Environment::math_constants):
   *  the font size was made as for a font without one. */
  GMARK_CSS_ASSUMED_MATH = 1 << 10
} GMARK_CSS_Assumed_Metric;

/** @brief The unit of one bit of GMARK_CSS_Assumed_Metric (`"ex"`, `"rlh"`; `"math"` for GMARK_CSS_ASSUMED_MATH, the keyword of `font-size` it is behind); NULL for 0, for more than one bit and for a bit that is none. */
GMARK_API const char * gmark_css_assumed_metric_name(uint32_t bit);

/**
 * @brief The assumptions behind the computed value of a property: bits of GMARK_CSS_Assumed_Metric, 0 when the value rests on none.
 *
 * An alias is its target. A shorthand is the union of its longhands. A property the style has no value for, an id the registry does not have and a NULL
 * style are 0. A used value that the library gives is covered by its property (gmark_css_computed_used_color() by `color`). The marks are no part of
 * gmark_css_computed_dump() or gmark_css_computed_hash(), which are the values alone; the version of a document's computed style
 * (gmark_cssom_document_computed_style_version()) moves with them too.
 */
GMARK_API uint32_t gmark_css_computed_assumed(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property);

/** @brief gmark_css_computed_assumed() for a custom property, by name (case-sensitive). For a name with no value it is the assumptions that may have left it
 *   without one (see GMARK_CSS_Assumed_Metric); 0 otherwise. */
GMARK_API uint32_t gmark_css_computed_custom_assumed(const GMARK_CSS_Computed_Style * style, const char * name, size_t length);

/** @brief The union of the marks of every property and every custom property of the style: 0 when nothing in it rests on an assumption. */
GMARK_API uint32_t gmark_css_computed_assumed_any(const GMARK_CSS_Computed_Style * style);

/** @brief Write the computed value of a property as a value is serialized (css_value.h). @return As gmark_css_serialize_value(); GMARK_CSS_E_UNSUPPORTED if there is no value. */
GMARK_API GMARK_CSS_Status gmark_css_computed_serialize(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property,
    const GMARK_CSS_Serialize_Options * options, const GMARK_Tree_Sink * sink);

/** @brief The version of the text gmark_css_computed_dump() writes. It changes with any change of the format, and the golden files of the tests are regenerated in the same commit. */
#define GMARK_CSS_COMPUTED_DUMP_VERSION 5

/**
 * @brief Write the whole style in a canonical, versioned text.
 * The first line is `css-computed 5` (GMARK_CSS_COMPUTED_DUMP_VERSION), the second `registry ` and the commit of the pin the registry's generated
 * properties come from, then, only for a box whose `display` was computed from a vertical `-webkit-box` that clamps its lines (gmark_css_computed_is_vertical_webkit_box()), the line
 * `(vertical-webkit-box)`; then, only where it differs from the computed `display`, the line `(static-display VALUE)` (gmark_css_computed_static_display()); then one line `name: value` for every property that has a value, **in the byte order of the names** (the custom properties, whose
 * names begin with `--`, sort among the others by the same rule), each value written as a computed value is serialized (gmark_css_computed_serialize()).
 * Which declaration a value came from is not in it: two cascades with equal results give equal text, and the text of a style is the same on every host.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_WRITE.
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_dump(const GMARK_CSS_Computed_Style * style, const GMARK_Tree_Sink * sink);

/** @brief The length of a hash, GMARK_CSS_COMPUTED_HASH_LENGTH bytes: SHA-256. */
#define GMARK_CSS_COMPUTED_HASH_LENGTH 32u

/**
 * @brief The SHA-256 of the text gmark_css_computed_dump() writes, with every number in it exact (GMARK_CSS_NUMBERS_EXACT), so that two styles whose dumps differ only in digits that are
 * not shown have two hashes (through the security library): for a document dump that wants one number for a style.
 * @param hash Receives GMARK_CSS_COMPUTED_HASH_LENGTH bytes. Not NULL.
 * @return OK, E_INVALID or E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_hash(const GMARK_CSS_Computed_Style * style, unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH]);

/* ---- reads that name what they could not give ------------------------------------------------------------ */

/**
 * @brief The computed value of a property, as gmark_css_computed_value() gives it, with the property named when the style cannot give one.
 * @param style The style. Not NULL.
 * @param property A property of the context's registry (an alias is followed).
 * @param set Receives the value, owned by the style; NULL if not wanted.
 * @param result NULL, or filled: for GMARK_CSS_E_UNSUPPORTED its `name` is the property the engine cannot compute and `property` its id.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (not a property, or a shorthand); GMARK_CSS_E_UNSUPPORTED (the engine cannot compute it and it has no initial value).
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_get(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property,
    const GMARK_CSS_Value_Set ** set, GMARK_CSS_Compute_Result * result);

/** @brief gmark_css_computed_get() by name (ASCII case-insensitive for a property of the registry; a custom property is not one: GMARK_CSS_E_INVALID, use gmark_css_computed_custom_find()). */
GMARK_API GMARK_CSS_Status gmark_css_computed_get_by_name(const GMARK_CSS_Computed_Style * style, const char * name, size_t length,
    const GMARK_CSS_Value_Set ** set, GMARK_CSS_Compute_Result * result);

/**
 * @brief Walk the properties that have a computed value, in the order of the registry (the sorted order of the pin's names, the caller's after).
 * @param style The style. Not NULL.
 * @param cursor Where to continue: set it to 0 to begin; it is advanced.
 * @param property Receives the property; NULL if not wanted.
 * @param set Receives the value, owned by the style; NULL if not wanted.
 * @return true, or false when there are no more.
 */
GMARK_API bool gmark_css_computed_next(const GMARK_CSS_Computed_Style * style, size_t * cursor, GMARK_CSS_Property_Id * property,
    const GMARK_CSS_Value_Set ** set);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_COMPUTED_H
