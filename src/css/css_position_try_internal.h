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
 * Position options (Anchor Positioning 1, "Applying Position Fallback"; css_style.h, GMARK_CSS_Position_Option): the execution of a try tactic on computed values, and the reading of the
 * entries of `position-try-fallbacks`. Private.
 */

#ifndef GHOTI_IO_GMARK_CSS_POSITION_TRY_INTERNAL_H
#define GHOTI_IO_GMARK_CSS_POSITION_TRY_INTERNAL_H

#include <ghoti.io/markup/css/css_style.h>
#include <ghoti.io/markup/macros.h>

/// A composed try tactic.
typedef struct css_try {
  uint8_t sides[4];                            ///< For each physical side (GMARK_CSS_Side) the side it is moved to.
  bool swap;                                   ///< The two axes are exchanged.
  GMARK_CSS_Flow containing;                   ///< The flow of the containing block.
  const GMARK_CSS_Computed_Style * source;     ///< The style whose values are flipped (css_try_apply()), or NULL while it is being made: then only the `env()` names are switched.
} css_try;

/// Compose `count` tactics. GMARK_CSS_E_INVALID for one that is not a tactic.
GMARK_CSS_Status css_try_compose(css_try * out, const GMARK_CSS_Try_Tactic * tactics, size_t count, const GMARK_CSS_Flow * containing);

/// The name `env()` reads in place of `name` while a property of `property` is substituted: a direction or axis in the name of a UA-defined variable is switched. False when it is the same.
bool css_try_env_name(const css_try * t, const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property, const GMARK_CSS_String * name, char * out, size_t cap);

/// Declare in `block` (the block of the cascade `cascaded`) the flipped values of the accepted `@position-try` properties that `t->source` has: each in the position of the property it moves
/// to, unless the cascade's winner there is important.
GMARK_CSS_Status css_try_apply(const GMARK_CSS_Compute_Context * cc, const css_try * t, const GMARK_CSS_Cascaded * cascaded, GMARK_CSS_Declaration_Block * block);

/// One entry of `position-try-fallbacks`.
typedef struct {
  GMARK_CSS_String name;                       ///< The `@position-try` name, or empty. Owned by the style.
  GMARK_CSS_Try_Tactic tactics[8];             ///< The try tactics, as written.
  size_t tactic_count;
  char * position_area;                        ///< The `<position-area>` entry as text, or NULL; freed with gmark_css_serialize_buffer_free() and the allocator given.
  size_t position_area_length;
} css_position_entry;

/// Read the entry `index` of the style's `position-try-fallbacks`. GMARK_CSS_E_INVALID for an index that is not below the count.
GMARK_CSS_Status css_position_entry_read(const GMARK_CSS_Computed_Style * style, size_t index, const GMARK_Allocator * alloc, css_position_entry * out);

#endif // GHOTI_IO_GMARK_CSS_POSITION_TRY_INTERNAL_H
