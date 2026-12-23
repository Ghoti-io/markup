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
 * @file css_link_params.h
 * @brief Link parameters (CSS Linked Parameters 1): what an element passes to a document it embeds, for the document's `env()`.
 *
 * An image, a background or any other external resource of an element is given a list of named values. They come from three places, in this order, and of two with
 * one name the later is used (2, "Setting a Link Parameter"):
 *
 * 1. the `link-parameters` property of the element (its computed value, a list of `param()`);
 * 2. the fragment directives of the URL (`image.svg#:~:param(--color:green)&param(--stroke:blue)`);
 * 3. the `param()` modifiers of a `url()`.
 *
 * gmark_css_link_parameters_add_element() reads the first, gmark_css_link_parameters_add_fragment() the second and gmark_css_link_parameters_add_value() the third. Each value is made what the linked
 * document is to be given: the default of a `param()` with no value is the element's `color`, `accent-color` or custom property of that name, and a value with
 * a type (`param(--x <length>: 2em)`, and always that of `color` and `accent-color`) is computed against the element, with `currentcolor` the color itself. A value
 * that is not one of its type leaves the list as if the `param()` were not written, and so does a default that is not there. An untyped value is passed as it is.
 *
 * What a loader does with the list is its own: the names are those of environment variables (GMARK_CSS_Environment::env_variable), and `color` and `accent-color`
 * are also given to the root element of an SVG document by the user agent's sheet (3.1).
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_LINK_PARAMS_H
#define GHOTI_IO_GMARK_CSS_CSS_LINK_PARAMS_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_value.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A link parameter: both strings are NUL-terminated and owned by the list. */
typedef struct {
  GMARK_CSS_String name;  ///< A dashed identifier (`--x`), `color` or `accent-color`.
  GMARK_CSS_String value; ///< Its value as CSS text; empty for `param(--x:)`.
} GMARK_CSS_Link_Parameter;

/** @brief A list of link parameters. A zeroed struct with an allocator (or none, for the default) is an empty one. */
typedef struct {
  GMARK_Allocator allocator;        ///< Makes the entries; gmark_css_link_parameters_init() sets it.
  GMARK_CSS_Link_Parameter * items; ///< In the order they were added; one name at most once.
  size_t count;                     ///< Their number.
  size_t capacity;                  ///< Private.
} GMARK_CSS_Link_Parameters;

/** @brief Make an empty list. @param list Not NULL. @param allocator NULL for the default. */
GMARK_API void gmark_css_link_parameters_init(GMARK_CSS_Link_Parameters * list, const GMARK_Allocator * allocator);

/** @brief Free what the list holds; it is empty after. NULL is ignored. */
GMARK_API void gmark_css_link_parameters_clear(GMARK_CSS_Link_Parameters * list);

/**
 * @brief Add the `link-parameters` of an element: gmark_css_link_parameters_add_value() of that property of `style`.
 *
 * @param list The list. Not NULL.
 * @param style The style of the element. Not NULL.
 * @return As gmark_css_link_parameters_add_value().
 */
GMARK_API GMARK_CSS_Status gmark_css_link_parameters_add_element(GMARK_CSS_Link_Parameters * list, const GMARK_CSS_Computed_Style * style);

/**
 * @brief Add the `param()` of a value: a url (its modifiers), or a computed `link-parameters`.
 *
 * @param list The list. Not NULL.
 * @param style The style of the element that names the resource (a pseudo-element's its own). Not NULL.
 * @param value The value; NULL, `none` and a url with no `param()` add nothing.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument); GMARK_CSS_E_OOM; GMARK_CSS_E_UNSUPPORTED (a typed value needs something the environment of the
 *   style does not give); GMARK_CSS_E_LIMIT_OUTPUT. After a failure the list holds what was added before the `param()` that failed.
 */
GMARK_API GMARK_CSS_Status gmark_css_link_parameters_add_value(GMARK_CSS_Link_Parameters * list, const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Value * value);

/**
 * @brief Add the link parameter directives of a URL's fragment (2.4).
 *
 * @param list The list. Not NULL.
 * @param style The style of the element that has the URL. Not NULL.
 * @param fragment The fragment, percent-encoded as in the URL, with or without its `#`; what precedes `:~:` is not read. NULL adds nothing.
 * @param length Its length.
 * @return As gmark_css_link_parameters_add_value(). A directive that is not a `param()` is ignored; one with a `var()`, `attr()` or other substitution function in its value
 *   is GMARK_CSS_E_UNSUPPORTED: it would have to be replaced against the element, which is not done.
 */
GMARK_API GMARK_CSS_Status gmark_css_link_parameters_add_fragment(GMARK_CSS_Link_Parameters * list, const GMARK_CSS_Computed_Style * style, const char * fragment, size_t length);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_LINK_PARAMS_H
