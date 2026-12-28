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
 * @file
 *
 * What the matcher asks of css_link_to.c. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_LINK_TO_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_LINK_TO_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_location.h>
#include <ghoti.io/markup/css/css_sheet.h>

#include "css_match_internal.h"

/// Whether the link `e` (the caller has seen that it is one) points where the argument of the `:link-to()` `s` says.
bool css_match_link_to(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e);

/// Give an index the `@location` rules of its sheets, which it then owns.
void css_rule_index_set_locations(GMARK_CSS_Rule_Index * index, GMARK_CSS_Locations * locations);

/// Drop what was compiled and parsed for the snapshot the context is at.
void css_link_cache_free(struct GMARK_CSS_Selector_Match_Context * ctx);

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_LINK_TO_H
