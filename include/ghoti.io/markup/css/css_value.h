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
 * @file css_value.h
 * @brief CSS typed values: the value model, the units of Values 4 and 5, the
 *   keyword atoms, and specified-value serialization (CSSOM).
 *
 * A component value (css_core.h) is what was written. A @ref GMARK_CSS_Value
 * is what a grammar (css_grammar.h) decided it means: a keyword, a number with
 * a unit, a list, a function. Every layer above syntax (math, colors, the
 * property registry, computed values, the cascade) works on this one model.
 *
 * ## Ownership
 *
 * A value is immutable and is owned by a @ref GMARK_CSS_Value_Set, which is
 * freed in one call. Every pointer in a value (its text, its children) points
 * into memory the set owns, and nothing in a value points at the component
 * values it was read from, so a set may outlive the tree that was matched. A
 * set is read-only after the match and may be read from any number of threads.
 *
 * ## Shape
 *
 * A match produces at most one value for a node of the grammar:
 *
 * - a terminal (a keyword, `<length>`, `<string>` ...) is one value;
 * - a juxtaposition (`a b`) is a list with the space separator of the values
 *   its present items produced, in grammar order; an `a / b` or `a , b` whose
 *   segments cannot be empty is a list with the slash or the comma separator;
 * - `||` and `&&` are lists of the members that are present, **in grammar
 *   order** whatever order the input had, the absent ones omitted;
 * - a multiplier whose largest count is more than one (`*`, `+`, `{1,4}`, `#`)
 *   is a list of what each repetition produced (comma separated for `#`), and
 *   `?` is the value itself or nothing; a multiplier on a multiplier is both, as written
 *   (`[ a* ]+` is a list of lists, `[ a? ]*` a list of the `a`s);
 * - `name( ... )` is a function whose children are what the arguments
 *   produced; `{ ... }` and `( ... )` blocks are block values likewise;
 * - `|` and `[ ]` add no node of their own.
 *
 * Every value records the grammar slot that matched it (an index that
 * gmark_css_compiled_slot_text() turns back into the grammar's own text), the
 * component value and span it was read from, and an interpolation class, so
 * that animation can be added without changing the representation.
 *
 * ## Numbers and units
 *
 * `number` is the double the token held (correctly rounded by the math
 * library). An absolute unit converts to its canonical unit by the fixed ratios
 * of Values 4 section 6 in IEEE double, by gmark_css_unit_to_canonical(); a
 * relative unit (font-relative, viewport, container) is never resolved here:
 * what it is relative to is the environment, which belongs to the computed-value
 * layer.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_VALUE_H
#define GHOTI_IO_GMARK_CSS_CSS_VALUE_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_serialize.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_escape.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A parsed math function (css_math.h). */
typedef struct GMARK_CSS_Math GMARK_CSS_Math;

/** @brief A parsed color (css_color.h). */
typedef struct GMARK_CSS_Color GMARK_CSS_Color;

/* ---- atoms ------------------------------------------------------------ */

/** @brief An interned keyword: 0 is none, and two keywords that differ only in
 *  ASCII case are the same atom. */
typedef uint32_t GMARK_CSS_Atom;

/** @brief The atom of nothing. */
#define GMARK_CSS_ATOM_NONE ((GMARK_CSS_Atom)0)

/** @brief A table of keyword atoms (the struct is private). */
typedef struct GMARK_CSS_Atom_Table GMARK_CSS_Atom_Table;

/**
 * @brief Make an empty atom table.
 *
 * @param allocator NULL for the default.
 * @param out Receives it; written only on success. Not NULL.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID or GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_atom_table_new(const GMARK_Allocator * allocator,
    GMARK_CSS_Atom_Table ** out);

/** @brief Free a table and every name in it; NULL is ignored. */
GMARK_API void gmark_css_atom_table_free(GMARK_CSS_Atom_Table * table);

/**
 * @brief Bound a table: the most atoms and the most bytes of spelling (each NUL counted).
 *
 * The defaults are 16,777,216 atoms and 1 GiB, which are also the most a limit can be
 * (an atom is a 32-bit number and so is an offset into the spellings); a larger value is
 * that maximum and 0 selects the default. A table that holds more than a new limit
 * keeps what it has and refuses more.
 *
 * @param table The table. Not NULL.
 * @param max_atoms The most atoms, or 0.
 * @param max_bytes The most bytes of spelling, or 0.
 * @return GMARK_CSS_OK or GMARK_CSS_E_INVALID.
 */
GMARK_API GMARK_CSS_Status gmark_css_atom_table_limits(GMARK_CSS_Atom_Table * table, size_t max_atoms, size_t max_bytes);

/**
 * @brief The atom of a keyword, made if it is new.
 *
 * Keywords are compared by ASCII case folding, and the spelling kept is that of
 * the first one interned (the grammar's spelling, because a compiled grammar
 * interns its keywords before anything is matched).
 *
 * @param table The table. Not NULL.
 * @param text The keyword; need not be terminated.
 * @param length Its length; 0 is refused.
 * @param out Receives the atom; written only on success. Not NULL.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID, GMARK_CSS_E_OOM, or GMARK_CSS_E_LIMIT_ATOMS when
 *   the table's atom or byte limit is reached (nothing is added).
 */
GMARK_API GMARK_CSS_Status gmark_css_atom_intern(GMARK_CSS_Atom_Table * table,
    const char * text, size_t length, GMARK_CSS_Atom * out);

/** @brief The atom of a keyword, or GMARK_CSS_ATOM_NONE if it was never
 *  interned. Never makes one. */
GMARK_API GMARK_CSS_Atom gmark_css_atom_lookup(const GMARK_CSS_Atom_Table * table,
    const char * text, size_t length);

/**
 * @brief The spelling of an atom.
 *
 * @param table The table.
 * @param atom An atom of it.
 * @param length Receives the length (NULL if not wanted).
 * @return A NUL-terminated string owned by the table, or NULL for an atom it
 *   does not hold (GMARK_CSS_ATOM_NONE included).
 */
GMARK_API const char * gmark_css_atom_name(const GMARK_CSS_Atom_Table * table,
    GMARK_CSS_Atom atom, size_t * length);

/** @brief How many atoms the table holds. NULL is 0. */
GMARK_API size_t gmark_css_atom_count(const GMARK_CSS_Atom_Table * table);

/* ---- units ------------------------------------------------------------ */

/** @brief What a unit measures. */
typedef enum {
  GMARK_CSS_UNIT_TYPE_NONE = 0,   ///< Not a unit.
  GMARK_CSS_UNIT_TYPE_LENGTH,     ///< `<length>`
  GMARK_CSS_UNIT_TYPE_ANGLE,      ///< `<angle>`
  GMARK_CSS_UNIT_TYPE_TIME,       ///< `<time>`
  GMARK_CSS_UNIT_TYPE_FREQUENCY,  ///< `<frequency>`
  GMARK_CSS_UNIT_TYPE_RESOLUTION, ///< `<resolution>`
  GMARK_CSS_UNIT_TYPE_FLEX,       ///< `<flex>`
  GMARK_CSS_UNIT_TYPE_DECIBEL,    ///< `<decibel>` (CSS Speech 1)
  GMARK_CSS_UNIT_TYPE_SEMITONES   ///< `<semitones>` (CSS Speech 1)
} GMARK_CSS_Unit_Type;

/**
 * @brief Every unit of CSS Values 4 and 5, by a number that does not change
 *   between releases.
 */
typedef enum {
  GMARK_CSS_UNIT_NONE = 0, ///< No unit (a plain number); also what an unknown unit has.

  /* absolute lengths (Values 4, 6.2) */
  GMARK_CSS_UNIT_CM = 1, GMARK_CSS_UNIT_MM, GMARK_CSS_UNIT_Q, GMARK_CSS_UNIT_IN,
  GMARK_CSS_UNIT_PC, GMARK_CSS_UNIT_PT, GMARK_CSS_UNIT_PX,

  /* font-relative lengths (6.1) */
  GMARK_CSS_UNIT_EM = 8, GMARK_CSS_UNIT_REM, GMARK_CSS_UNIT_EX, GMARK_CSS_UNIT_REX,
  GMARK_CSS_UNIT_CAP, GMARK_CSS_UNIT_RCAP, GMARK_CSS_UNIT_CH, GMARK_CSS_UNIT_RCH,
  GMARK_CSS_UNIT_IC, GMARK_CSS_UNIT_RIC, GMARK_CSS_UNIT_LH, GMARK_CSS_UNIT_RLH,

  /* viewport-percentage lengths (6.1.2): the plain, small, large and dynamic forms */
  GMARK_CSS_UNIT_VW = 20, GMARK_CSS_UNIT_SVW, GMARK_CSS_UNIT_LVW, GMARK_CSS_UNIT_DVW,
  GMARK_CSS_UNIT_VH, GMARK_CSS_UNIT_SVH, GMARK_CSS_UNIT_LVH, GMARK_CSS_UNIT_DVH,
  GMARK_CSS_UNIT_VI, GMARK_CSS_UNIT_SVI, GMARK_CSS_UNIT_LVI, GMARK_CSS_UNIT_DVI,
  GMARK_CSS_UNIT_VB, GMARK_CSS_UNIT_SVB, GMARK_CSS_UNIT_LVB, GMARK_CSS_UNIT_DVB,
  GMARK_CSS_UNIT_VMIN, GMARK_CSS_UNIT_SVMIN, GMARK_CSS_UNIT_LVMIN, GMARK_CSS_UNIT_DVMIN,
  GMARK_CSS_UNIT_VMAX, GMARK_CSS_UNIT_SVMAX, GMARK_CSS_UNIT_LVMAX, GMARK_CSS_UNIT_DVMAX,

  /* container query lengths (Containment 3) */
  GMARK_CSS_UNIT_CQW = 44, GMARK_CSS_UNIT_CQH, GMARK_CSS_UNIT_CQI, GMARK_CSS_UNIT_CQB,
  GMARK_CSS_UNIT_CQMIN, GMARK_CSS_UNIT_CQMAX,

  /* angles (6.3) */
  GMARK_CSS_UNIT_DEG = 50, GMARK_CSS_UNIT_GRAD, GMARK_CSS_UNIT_RAD, GMARK_CSS_UNIT_TURN,
  /* times (6.4) */
  GMARK_CSS_UNIT_S = 54, GMARK_CSS_UNIT_MS,
  /* frequencies (6.5) */
  GMARK_CSS_UNIT_HZ = 56, GMARK_CSS_UNIT_KHZ,
  /* resolutions (6.6) */
  GMARK_CSS_UNIT_DPI = 58, GMARK_CSS_UNIT_DPCM, GMARK_CSS_UNIT_DPPX, GMARK_CSS_UNIT_X,
  /* flexible lengths (CSS Grid) */
  GMARK_CSS_UNIT_FR = 62,
  /* the dimensions of CSS Speech 1: `<decibel>` is "a dimension with a "dB" (decibel unit) unit identifier", `<semitones>` one with the unit identifier st (6.1, 11.3).
     They are not Values units: no calculation takes them. */
  GMARK_CSS_UNIT_DB = 63, GMARK_CSS_UNIT_ST,

  GMARK_CSS_UNIT_COUNT ///< The number of units; not a unit.
} GMARK_CSS_Unit;

/**
 * @brief The unit with this name.
 *
 * @param name The unit as written, ASCII case-insensitive (`PX`, `Q`, `q`,
 *   `kHz`); need not be terminated.
 * @param length Its length.
 * @return The unit, or GMARK_CSS_UNIT_NONE when the name is not one of the
 *   units of Values 4 and 5.
 */
GMARK_API GMARK_CSS_Unit gmark_css_unit_lookup(const char * name, size_t length);

/**
 * @brief The spelling a unit is serialized in: lower case (Values 4: "Units are
 *   ASCII case-insensitive and serialize as lowercase, for example 1Q serializes
 *   as 1q").
 *
 * @param unit Any value.
 * @return A static string, or NULL for NONE and for anything that is not a unit.
 */
GMARK_API const char * gmark_css_unit_name(GMARK_CSS_Unit unit);

/** @brief What a unit measures (GMARK_CSS_UNIT_TYPE_NONE for NONE or a non-unit). */
GMARK_API GMARK_CSS_Unit_Type gmark_css_unit_type(GMARK_CSS_Unit unit);

/** @brief Whether a unit has a fixed ratio to its canonical unit: every angle,
 *  time, frequency, resolution and flex unit, and the absolute lengths. The
 *  font-relative, viewport and container lengths are not. */
GMARK_API bool gmark_css_unit_is_absolute(GMARK_CSS_Unit unit);

/** @brief The canonical unit of a unit's type (px, deg, s, Hz, dppx, fr), or
 *  NONE for NONE or a non-unit. A relative length's is px too (the unit that
 *  lengths are serialized in once computed): it names the type's unit, and
 *  gmark_css_unit_to_canonical() does not convert a relative unit to it. */
GMARK_API GMARK_CSS_Unit gmark_css_unit_canonical(GMARK_CSS_Unit unit);

/**
 * @brief Convert a quantity of an absolute unit to its canonical unit.
 *
 * The ratios are the draft's: 1in = 2.54cm = 25.4mm = 101.6Q = 72pt = 6pc =
 * 96px; 1turn = 360deg = 400grad = 2 pi rad; 1s = 1000ms; 1kHz = 1000Hz; 1dppx
 * = 1x = 96dpi = 96/2.54 dpcm. Each is applied as `value * numerator /
 * denominator` in IEEE double, so the result is the same on every host.
 *
 * @param unit The unit.
 * @param value The quantity.
 * @param out Receives the quantity in the canonical unit; written only on
 *   success. Not NULL.
 * @return true, or false for a relative unit, a non-unit or a NULL `out`.
 */
GMARK_API bool gmark_css_unit_to_canonical(GMARK_CSS_Unit unit, double value, double * out);

/* ---- values ----------------------------------------------------------- */

/** @brief What a typed value is. */
typedef enum {
  GMARK_CSS_VAL_KEYWORD = 0, ///< A keyword (`text` is the grammar's spelling for a
                             ///< keyword the grammar names, the input's for `<ident>`; `atom` is set when the grammar names it).
  GMARK_CSS_VAL_CUSTOM_IDENT, ///< `<custom-ident>`: `text`, case preserved.
  GMARK_CSS_VAL_DASHED_IDENT, ///< `<dashed-ident>`: `text`, case preserved, begins `--`.
  GMARK_CSS_VAL_STRING,       ///< `<string>`: `text` is the string's value.
  GMARK_CSS_VAL_URL,          ///< `<url>`: `text` is the URL; `children` any url modifiers.
  GMARK_CSS_VAL_NUMBER,       ///< `<number>`: `number`.
  GMARK_CSS_VAL_INTEGER,      ///< `<integer>`: `number`, an integer.
  GMARK_CSS_VAL_PERCENTAGE,   ///< `<percentage>`: `number` (50 for `50%`).
  GMARK_CSS_VAL_DIMENSION,    ///< A number and a unit: `number`, `unit`; an unknown unit
                              ///< (`<dimension>`) has unit NONE and its spelling in `text`.
  GMARK_CSS_VAL_RATIO,        ///< `<ratio>`: `number` over `number2`; written with both ("<ratio> is always serialized with
                              ///< both components"). A component that is a math function makes `children` its two
                              ///< components (a number or the function) and sets GMARK_CSS_VFLAG_MATH.
  GMARK_CSS_VAL_ZERO,         ///< `<zero>`: the number 0.
  GMARK_CSS_VAL_LIST,         ///< A list: `children`, joined by `separator`.
  GMARK_CSS_VAL_FUNCTION,     ///< A function: `text` is its name, `children` its arguments' values.
  GMARK_CSS_VAL_UNICODE_RANGE, ///< `<urange>`: `range_start` to `range_end`.
  GMARK_CSS_VAL_PENDING,      ///< A value with `var()`, `env()` or `attr()` in it: valid
                              ///< now, and meaningful only after substitution. `text` is its
                              ///< serialization.
  GMARK_CSS_VAL_UNPARSED,     ///< `<any-value>`, `<declaration-value>` and the like: `text`
                              ///< is the serialization of the component values.
  GMARK_CSS_VAL_TOKEN,        ///< A preserved token (`<delim-token>`, a literal `/`, ...): `text` is its serialization.
  GMARK_CSS_VAL_BLOCK,        ///< A `{}`, `[]` or `()` block of a grammar: `children`; `text` is the
                              ///< opening character.
  GMARK_CSS_VAL_COLOR,        ///< A `<color>`: `color`, and `text` its serialization (the declared form).
  GMARK_CSS_VAL_KIND_COUNT    ///< The number of kinds; not a kind.
} GMARK_CSS_Val_Kind;

/** @brief How a value interpolates (animation is added in a later layer; the
 *  class is kept so that it can be without changing the representation). */
typedef enum {
  GMARK_CSS_INTERP_DISCRETE = 0, ///< Flips at 50%: keywords, identifiers, strings, urls, and the frequency, resolution and flex dimensions.
  GMARK_CSS_INTERP_NUMBER,       ///< `<number>`, `<integer>`, `<ratio>`.
  GMARK_CSS_INTERP_LENGTH,       ///< `<length>`.
  GMARK_CSS_INTERP_PERCENTAGE,   ///< `<percentage>`.
  GMARK_CSS_INTERP_ANGLE,        ///< `<angle>`.
  GMARK_CSS_INTERP_TIME,         ///< `<time>`.
  GMARK_CSS_INTERP_COLOR,        ///< Reserved for colors (a later layer).
  GMARK_CSS_INTERP_LIST          ///< A list, interpolated item by item.
} GMARK_CSS_Interp;

/** @brief How a list's items are joined when it is written. */
typedef enum {
  GMARK_CSS_SEP_SPACE = 0, ///< `" "`
  GMARK_CSS_SEP_COMMA,     ///< `", "`
  GMARK_CSS_SEP_SLASH      ///< `" / "`
} GMARK_CSS_List_Separator;

/** @name Value flags
 * Bits of GMARK_CSS_Value::flags.
 * @{ */
/** A math function (`calc()`, `min()`, ...) that matched the type by name only:
 *  its argument types are checked, and its value clamped to the slot's range at
 *  computed-value time, by the math layer. `range_lo`/`range_hi` are the range. */
#define GMARK_CSS_VFLAG_MATH 0x01u
/** The unitless `0` that matched `<length>`: 0px. */
#define GMARK_CSS_VFLAG_ZERO_LENGTH 0x02u
/** A bare number accepted as a length because the parser option for HTML quirks
 *  was set: `unit` is px. */
#define GMARK_CSS_VFLAG_UNITLESS_LENGTH 0x04u
/** A ratio that was written with a denominator (`16 / 9`). */
#define GMARK_CSS_VFLAG_RATIO_DENOMINATOR 0x08u
/** The component value was an integer token (a `<number>` that happened to be written as one). */
#define GMARK_CSS_VFLAG_WRITTEN_INTEGER 0x10u
/** The number's source spelling was inexact (GMARK_CSS_FLAG_NUMBER_INEXACT). */
#define GMARK_CSS_VFLAG_INEXACT 0x20u
/** A math function that contains a percentage (it is a `<percentage>`, or its percent hint names a base type): a
 *  `<length>` slot refused it, a `<length-percentage>` slot took it. */
#define GMARK_CSS_VFLAG_MATH_PERCENT 0x40u
/** A `<url>` written `src()` (Values 4, 5.1.1), which serializes as `src(`. */
#define GMARK_CSS_VFLAG_SRC 0x80u
/** A computed `<color>` that needs a conversion the computed-value layer does not make (`color-mix()`, a relative color, a system color,
 *  with no color callback in the environment): it is the color as it was written, and its `text` is its declared serialization. */
#define GMARK_CSS_VFLAG_COLOR_UNRESOLVED 0x100u
/** A value a shorthand made for a component the author left out (its initial value, for that layer), in a block's longhands: only the writing of `box-shadow` back
 *  reads it, to tell a blur or a spread of `0px` that was written from one that was not. Set by shorthand expansion on the layer's item; never by parsing. */
#define GMARK_CSS_VFLAG_DEFAULTED 0x200u
/** A calculation that is an argument of `calc-size()` (Sizing 4, 7): it is written as the inside of a `calc()`, without the `calc(` and its parenthesis
 *  (`calc-size(auto, 30% + 50px)`), and `size` is a length in it. Set with GMARK_CSS_VFLAG_MATH; kept when the value is computed. */
#define GMARK_CSS_VFLAG_MATH_BARE 0x400u
/** A KEYWORD that an author's `<ident>` matched, not one the grammar names: its text is the spelling the declaration used, and it is written so (the keywords a grammar
 *  names are written in lower case, which Chromium and Firefox both do). */
#define GMARK_CSS_VFLAG_IDENT 0x800u
/** An item of a list, not its first, that the serialization of the list leaves out because it says what its absence says (CSSOM, "serialize a CSS value": the shortest form). The item is
 *  there with its value all the same: a consumer of the typed value reads it as any other. Set on the third item of a computed `transform-origin` whose depth is the length zero
 *  (Transforms 1: "If one or two values are specified, the third value is assumed to be 0px"). */
#define GMARK_CSS_VFLAG_OMITTABLE 0x1000u
/** A number near zero that the page wrote as a number, and not the result of a calculation (`calc(0.1 + 0.2 - 0.3)`), which may be no more than the rounding of the arithmetic: below 1e-9
 *  the written one is shown with an exponent (`1.5e-10`), and the other as `0`. Kept when the value is computed. */
#define GMARK_CSS_VFLAG_WRITTEN_SMALL 0x2000u
/** @} */

/** @brief A typed value (the struct below). */
typedef struct GMARK_CSS_Value GMARK_CSS_Value;

/**
 * @struct GMARK_CSS_Value
 * @brief A typed value: immutable, owned by a @ref GMARK_CSS_Value_Set.
 *
 * Which fields mean something depends on `kind` (the table in the kind's
 * comment); the others are zero.
 */
struct GMARK_CSS_Value {
  GMARK_CSS_Val_Kind kind;          ///< What it is.
  GMARK_CSS_Atom atom;              ///< A keyword the grammar names: its atom.
  double number;                    ///< The number (a ratio's numerator).
  double number2;                   ///< A ratio's denominator.
  GMARK_CSS_Unit unit;              ///< A dimension's unit.
  GMARK_CSS_Interp interp;          ///< How it interpolates.
  GMARK_CSS_List_Separator separator; ///< A list's separator.
  uint32_t flags;                   ///< GMARK_CSS_VFLAG_* bits.
  uint32_t slot;                    ///< The grammar node that matched it (gmark_css_compiled_slot_text()).
  GMARK_CSS_Id component;           ///< The id of the component value it was read from, or 0 for a list, a function
                                    ///< or a block made of several (and for a component value with no id).
  GMARK_CSS_Span span;              ///< The input it covers: the component value's span, or from the first
                                    ///< child's start to the last child's end.
  GMARK_CSS_String text;            ///< See the kinds; NUL-terminated, owned by the set.
  const GMARK_CSS_Value * children; ///< A list's items, a function's or a block's contents, a url's modifiers.
  size_t child_count;               ///< Their number.
  uint32_t range_start;             ///< A unicode range's first code point.
  uint32_t range_end;               ///< Its last.
  double range_lo;                  ///< For a math function: the slot's range, lower bound (canonical unit).
  double range_hi;                  ///< Its upper bound.
  const GMARK_CSS_Math * math;      ///< A math function: its calculation (css_math.h); `text` is its specified-value serialization.
  const GMARK_CSS_Color * color;    ///< A `<color>` (GMARK_CSS_VAL_COLOR): the color (css_color.h); `text` is its serialization.
  const double * range_set;         ///< For a math function whose slot is one of several ranges of the same type (`<integer [-inf,-1]> | <integer
                                    ///< [1,inf]>`): the ranges, as `range_set_count` pairs of (lower, upper), starting with the one that matched, or NULL. The value is
                                    ///< clamped to the nearest bound of the union, a tie to the higher one, instead of to `range_lo`/`range_hi`.
  size_t range_set_count;           ///< The number of pairs in `range_set`.
  double number_lo;                 ///< A computed percentage that a calculation folded: `number + number_lo` is its exact value (an unevaluated sum of two
                                    ///< doubles, `number` being the sum rounded), so that a percentage such as `calc(100% / 9)` is rounded once, where it is resolved
                                    ///< against a basis (gmark_css_percentage_resolve()). Zero for a value that was read as a token and for every value that is not a
                                    ///< folded percentage; nothing but gmark_css_percentage_resolve() reads it.
};

/** @brief A set of typed values and the memory they live in (the struct is private). */
typedef struct GMARK_CSS_Value_Set GMARK_CSS_Value_Set;

/**
 * @brief The value a match produced.
 *
 * @param set A set a match returned.
 * @return The root value, or NULL when the grammar matched and produced nothing
 *   (an empty input against `a?`) or the set is NULL.
 */
GMARK_API const GMARK_CSS_Value * gmark_css_value_set_root(const GMARK_CSS_Value_Set * set);

/** @brief How many values the set holds, the root and every descendant. NULL is 0. */
GMARK_API size_t gmark_css_value_set_count(const GMARK_CSS_Value_Set * set);

/**
 * @brief Take another owner of a set.
 *
 * A set is reference counted: a match returns one with a single owner, and every
 * gmark_css_value_set_free() gives one owner up. A computed value (css_computed.h) is such a set, shared
 * by every style that has it, so a value outlives the call that made it for as long as anyone holds it. The
 * count changes atomically; the values never change, so a set may be read by any number of threads.
 *
 * @param set The set. NULL is ignored.
 * @return `set`, now with one more owner (NULL for NULL).
 */
GMARK_API GMARK_CSS_Value_Set * gmark_css_value_set_retain(const GMARK_CSS_Value_Set * set);

/**
 * @brief Give up one owner of a set; the last one frees the set and every value in it.
 *
 * The pointer is dead after the call unless the caller holds another owner, as is every pointer into the
 * set. A set that was made to point into other sets (a computed value shares what it did not change) lets
 * those go with it. NULL is ignored. Releasing is iterative: a long chain of sets is not a stack depth.
 */
GMARK_API void gmark_css_value_set_free(GMARK_CSS_Value_Set * set);

/* ---- the request of a url() ------------------------------------------- */

/** @brief The `cross-origin()` modifier of a `url()`. */
typedef enum {
  GMARK_CSS_CROSS_ORIGIN_UNSET = 0,       ///< Not written.
  GMARK_CSS_CROSS_ORIGIN_ANONYMOUS,       ///< `anonymous`: request mode "cors", credentials "same-origin".
  GMARK_CSS_CROSS_ORIGIN_USE_CREDENTIALS  ///< `use-credentials`: request mode "cors", credentials "include".
} GMARK_CSS_Cross_Origin;

/**
 * @brief What the request modifiers of a `url()` ask of the request (css-values-5 #request-url-modifiers).
 *
 * Whoever fetches the resource applies them: this library fetches nothing. A `url()` with two modifiers of one of these names is
 * invalid, so there is one of each at most. A resource that does not match `integrity` (W3C Subresource Integrity) failed to load.
 */
typedef struct {
  GMARK_CSS_Cross_Origin cross_origin;
  const char * referrer_policy; ///< The keyword of `referrer-policy()`, in lower case; NULL when it was not written. Static.
  bool has_integrity;           ///< `integrity()` was written.
  GMARK_CSS_String integrity;   ///< ... its string, decoded: the request's integrity metadata, not parsed.
} GMARK_CSS_Url_Request;

/**
 * @brief The request modifiers of a url value.
 *
 * A caller that loads what a `GMARK_CSS_VAL_URL` names must ask for them: a loader that reads only the URL silently leaves out a check
 * the author asked for.
 *
 * @param url A value of kind GMARK_CSS_VAL_URL.
 * @param out Receives the modifiers, to be freed with gmark_css_url_request_free(), or NULL when the url has none of the three.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID (a NULL argument, or a value of another kind) or GMARK_CSS_E_OOM. `*out` is NULL on failure.
 */
GMARK_API GMARK_CSS_Status gmark_css_url_request_from_value(const GMARK_CSS_Value * url, GMARK_CSS_Url_Request ** out);

/** @brief Free what gmark_css_url_request_from_value() gave. NULL is ignored. */
GMARK_API void gmark_css_url_request_free(GMARK_CSS_Url_Request * request);

/** @brief The name of a value kind ("keyword", "dimension", "list", ...). A
 *  value that is not a kind returns "unknown". Static. */
GMARK_API const char * gmark_css_val_kind_name(GMARK_CSS_Val_Kind kind);

/* ---- substitution ----------------------------------------------------- */

/**
 * @brief Whether component values contain an arbitrary substitution function.
 *
 * A value that holds `var()`, `env()` or `attr()` anywhere, however deep in
 * functions and blocks (the name matched ASCII case-insensitively), cannot be
 * checked against a grammar until it is substituted; a match reports it as a
 * GMARK_CSS_VAL_PENDING value, valid at parse time as CSS Variables requires.
 *
 * @param values The values; NULL only with a count of 0.
 * @param count Their number.
 * @param allocator NULL for the default; used for the walk's stack (nothing
 *   recurses).
 * @param found Receives the answer; written only on success. Not NULL.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID or GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_has_arbitrary_substitution(
    const GMARK_CSS_Component_Value * values, size_t count,
    const GMARK_Allocator * allocator, bool * found);

/* ---- serialization ---------------------------------------------------- */

/**
 * @brief Write a value as CSSOM writes a specified value.
 *
 * - numbers by the shortest digits that round to the value, laid out as CSSOM's
 *   `<number>` is (base ten, no exponent, six significant digits as browsers write
 *   them: GMARK_CSS_NUMBERS_CSSOM), through the math library; a percentage adds `%`, a dimension the unit in its canonical
 *   spelling (gmark_css_unit_name()) and an unknown unit as it was written;
 * - identifiers by CSSOM's "serialize an identifier" and strings by "serialize a
 *   string", through the serializers of css_serialize.h; a keyword in the
 *   grammar's spelling, a custom identifier with its case;
 * - `url("...")`;
 * - list separators `" "`, `", "` and `" / "`, and a list nested in a list
 *   written as it is, with no parentheses;
 * - a function as `name(` its children `)`.
 *
 * Writing a value, parsing the text and matching it again, and writing that,
 * gives the same text (the fixed point) for every value a grammar produced.
 *
 * @param value The value. Not NULL.
 * @param options NULL for the defaults (`numbers` is ignored: numbers are always CSSOM's).
 * @param sink Where the text goes. Not NULL, with a `write`.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM (the walk's stack);
 *   GMARK_CSS_E_WRITE; GMARK_CSS_E_LIMIT_OUTPUT.
 */
GMARK_API GMARK_CSS_Status gmark_css_serialize_value(const GMARK_CSS_Value * value,
    const GMARK_CSS_Serialize_Options * options, const GMARK_Tree_Sink * sink);

/**
 * @brief Write a value to a new buffer.
 *
 * @param value The value. Not NULL.
 * @param options NULL for the defaults; its allocator makes the buffer.
 * @param out Receives the text, NUL-terminated (not counted in `out_length`);
 *   release it with gmark_css_serialize_buffer_free(). Written only on success.
 * @param out_length Receives its length. Not NULL.
 * @return As gmark_css_serialize_value(); a failure leaves no buffer.
 */
GMARK_API GMARK_CSS_Status gmark_css_serialize_value_buffer(const GMARK_CSS_Value * value,
    const GMARK_CSS_Serialize_Options * options, char ** out, size_t * out_length);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_VALUE_H
