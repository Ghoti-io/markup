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
 * What the tests read of the Markup element interface (css_markup.h) that is no part of its API.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_MARKUP_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_MARKUP_INTERNAL_H

#include <ghoti.io/markup/css/css_markup.h>
#include <ghoti.io/markup/macros.h>

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// The nodes the adapter has visited to answer about ancestors, `dir=auto` text, forms and radio groups since it was made: the work the tests bound.
uint64_t css_markup_walk_steps(const GMARK_CSS_Markup_Adapter * adapter);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_MARKUP_INTERNAL_H
