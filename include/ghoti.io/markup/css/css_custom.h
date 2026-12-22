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
 * @file css_custom.h
 * @brief The computed value of a custom property: an immutable token stream, with the guaranteed-invalid value and the empty value kept apart.
 *
 * Reference: CSS Custom Properties for Cascading Variables Level 1 (served 2026-10-26), sections 2 and 4.1; CSS Properties and Values API Level 1
 * (6 August 2026), 2.4 and 2.7; CSS Values and Units Level 5, Appendix A.
 *
 * ## What a custom property's value is
 *
 * A custom property (`--name`) has no grammar: its value is the stream of tokens that was written, "exactly as specified by the author" (Variables 1, 4.1), so
 * `--uuid: 12345678-12e3-8d9b-a456-426614174000` comes back as it went in, comments and white space between its tokens included. Its **computed value** is
 * that stream with every `var()` and the other arbitrary substitution functions replaced by what they stand for, or the **guaranteed-invalid value**
 * ("the initial value of a custom property"; also what a cycle, a missing variable without a fallback and a value that would be too long make). The
 * guaranteed-invalid value "serializes as the empty string, but actually writing an empty value into a custom property, like `--foo:;`, is a valid
 * (empty) value, not the guaranteed-invalid value": here the first is **no value** (the accessors say so by returning false or NULL) and the second is a
 * @ref GMARK_CSS_Custom_Value of no bytes.
 *
 * A registered custom property (css_registry.h, css_at_property.h) with a syntax other than `*` has as its computed value the tokens its computed typed value
 * is written as (`--x: 8em` with `<length>` at a `font-size` of 10px is `80px`).
 *
 * ## Why it is not a string
 *
 * Substituting a `var()` copies a value, and copying doubles it: `--b: var(--a) var(--a); --c: var(--b) var(--b)` and so on is the "billion laughs" of CSS. A value
 * here is a **rope** (private): an immutable tree whose two halves of a concatenation may be the same node, so that memory stays linear in the text that was
 * written, and the length the value would be written as (gmark_css_custom_value_length(), gmark_css_custom_value_tokens()) is a number that saturates. The text
 * is only made when something asks for it, and the library refuses to make a value whose expanded length passes the budgets of css_substitute.h before anyone could.
 *
 * ## Ownership
 *
 * A value is reference counted (atomically) and immutable: a computed style holds one for each custom property, the ones it inherits are the parent's own,
 * and a value outlives the style that made it for as long as anyone holds it. Any number of threads may read one.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_CUSTOM_H
#define GHOTI_IO_GMARK_CSS_CSS_CUSTOM_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_serialize.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_escape.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The computed value of a custom property (the struct is private). Absent (NULL) is the guaranteed-invalid value. */
typedef struct GMARK_CSS_Custom_Value GMARK_CSS_Custom_Value;

/**
 * @brief A value of these bytes (copied). The text is taken as the tokens of the value: nothing is parsed or checked, and the empty text is the empty value.
 *
 * @param allocator NULL for the default.
 * @param text The bytes; need not be terminated. NULL only with a length of 0.
 * @param length Their number.
 * @param out Receives the value, with one owner; written only on success. Not NULL.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID or GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_custom_value_new(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_CSS_Custom_Value ** out);

/** @brief Another owner of a value (NULL for NULL). */
GMARK_API GMARK_CSS_Custom_Value * gmark_css_custom_value_retain(const GMARK_CSS_Custom_Value * value);

/** @brief One owner fewer; the last frees the value and what only it holds. NULL is ignored. */
GMARK_API void gmark_css_custom_value_free(GMARK_CSS_Custom_Value * value);

/** @brief The number of bytes the value is written as; SIZE_MAX if that is more than a size can say (a value that is held but could not be written). NULL is 0. */
GMARK_API size_t gmark_css_custom_value_length(const GMARK_CSS_Custom_Value * value);

/** @brief The number of tokens (white space is one) it is made of; saturates at SIZE_MAX. NULL is 0. */
GMARK_API size_t gmark_css_custom_value_tokens(const GMARK_CSS_Custom_Value * value);

/**
 * @brief Whether some of it came from an `attr()` (Values 5, 8.7.2: "attr()-tainted"). A tainted token stream is not allowed to become a URL.
 */
GMARK_API bool gmark_css_custom_value_tainted(const GMARK_CSS_Custom_Value * value);

/**
 * @brief Write the value to a sink, in pieces, in order.
 *
 * @param value The value. Not NULL.
 * @param sink Where the text goes. Not NULL, with a `write`.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM (the walk's stack); GMARK_CSS_E_WRITE.
 */
GMARK_API GMARK_CSS_Status gmark_css_custom_value_write(const GMARK_CSS_Custom_Value * value, const GMARK_Tree_Sink * sink);

/**
 * @brief Write the value to a new buffer, NUL-terminated (the NUL is not counted in `out_length`).
 *
 * @param value The value. Not NULL.
 * @param options NULL for the defaults; its allocator makes the buffer and its `max_output_bytes` bounds it. With GMARK_CSS_NUMBERS_EXACT the computed value of a registered
 *   property is written with every digit of its numbers, for a comparison or for text that is read again; otherwise it is the text that is shown, which is also what `var()` substitutes.
 * @param out Receives the text; release it with gmark_css_serialize_buffer_free(). Written only on success.
 * @param out_length Receives its length. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_LIMIT_OUTPUT (the value is longer than `max_output_bytes`).
 */
GMARK_API GMARK_CSS_Status gmark_css_custom_value_text(const GMARK_CSS_Custom_Value * value, const GMARK_CSS_Serialize_Options * options, char ** out,
    size_t * out_length);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_CUSTOM_H
