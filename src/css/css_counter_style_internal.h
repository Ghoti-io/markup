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
 * The generated table of the predefined counter styles (css_counter_style_predefined.c, written by tools/css/gen-counter-styles.py), which css_counter_style.c and css_atrule_set.c read. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_COUNTER_STYLE_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_COUNTER_STYLE_INTERNAL_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_counter_style.h>

/** The number of predefined styles; the generated source asserts it. */
#define CSS_COUNTER_STYLE_PREDEFINED_COUNT 61

/** The predefined styles, in the order of the bytes of their names. */
extern const GMARK_CSS_Counter_Style * const gmark_css_tbl_counter_styles[CSS_COUNTER_STYLE_PREDEFINED_COUNT];

#endif // GHOTI_IO_GMARK_SRC_CSS_COUNTER_STYLE_INTERNAL_H
