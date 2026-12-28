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
 * @file css_location.h
 * @brief Named URL patterns: the `@location` rules that `:link-to(--name)` names (CSS Navigation Matching, "Declaring named URL patterns").
 *
 * A rule index keeps the ones of the sheets given to a CSSOM document. A caller that matches selectors itself collects them here and gives them to the match context
 * (gmark_css_selector_match_set_locations()).
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_LOCATION_H
#define GHOTI_IO_GMARK_CSS_CSS_LOCATION_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_match.h>
#include <ghoti.io/markup/macros.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The `@location` rules of some sheets (the struct is private). */
typedef struct GMARK_CSS_Locations GMARK_CSS_Locations;

/** @brief An empty set. @param allocator NULL for the default; copied. @param out Receives it. @return GMARK_CSS_OK, GMARK_CSS_E_INVALID or GMARK_CSS_E_OOM. */
GMARK_API GMARK_CSS_Status gmark_css_locations_new(const GMARK_Allocator * allocator, GMARK_CSS_Locations ** out);

/** @brief Free a set; NULL is ignored. No match context may still have it. */
GMARK_API void gmark_css_locations_free(GMARK_CSS_Locations * locations);

/**
 * @brief Add the `@location` rules among the top-level rules of one sheet. Other rules, and a rule that is not valid, are passed over. Of two rules of one name the later wins.
 *
 * @param locations The set.
 * @param rules The rules, in order. Everything needed is copied.
 * @param count Their number.
 * @param base_url The sheet's base URL, or NULL for a sheet with the document's.
 * @return GMARK_CSS_OK, GMARK_CSS_E_INVALID or GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_locations_add_rules(GMARK_CSS_Locations * locations, const GMARK_CSS_Rule * const * rules, size_t count, const char * base_url);

/** @brief The names `:link-to()` may use in matches made with the context. Borrowed: it outlives the context or is taken away with NULL. */
GMARK_API void gmark_css_selector_match_set_locations(GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Locations * locations);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_LOCATION_H
