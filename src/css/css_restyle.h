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
 * Between the rule index (css_rule_index.c) and what tells from its selectors which elements an edit restyles (css_restyle.c). Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_RESTYLE_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_RESTYLE_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_sheet.h>

#include "css_sheet_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

struct css_restyle;

/// The map of a filled index, or NULL with no memory.
struct css_restyle * css_restyle_build(const GMARK_CSS_Rule_Index * index);
void css_restyle_free(struct css_restyle * restyle);

const GMARK_Allocator * css_rule_index_allocator(const GMARK_CSS_Rule_Index * index);
const struct css_restyle * css_rule_index_restyle(const GMARK_CSS_Rule_Index * index);
bool css_rule_index_reaches_shadow(const GMARK_CSS_Rule_Index * index);
size_t css_rule_index_entry_count(const GMARK_CSS_Rule_Index * index);
const sheet_record * css_rule_index_entry(const GMARK_CSS_Rule_Index * index, size_t i, const sheet_scope ** import_scope);
size_t css_rule_index_placement_count(const GMARK_CSS_Rule_Index * index);
const GMARK_CSS_Sheet * css_rule_index_placement_sheet(const GMARK_CSS_Rule_Index * index, size_t i);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_RESTYLE_H
