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

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_PSEUDO_APPLY_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_PSEUDO_APPLY_H

#include <ghoti.io/markup/macros.h>

#include <stdbool.h>

#include <ghoti.io/markup/css/css_registry.h>
#include <ghoti.io/markup/css/css_selector.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Whether a declaration of the property takes part in the cascade of the pseudo-element (a `GMARK_CSS_SEL_PE_*` enumerator): false for a property that does not apply to
/// ::first-line, ::first-letter or ::marker. True for every other pseudo-element and for a custom property. `marker_inside` says, for ::marker, that the originating element's
/// `list-style-position` is `inside`: the properties of CSS Inline 3 that apply to "inside ::marker boxes" (initial-letter and its two companions) apply to it and to no other marker.
bool css_pseudo_applies(unsigned pseudo, const GMARK_CSS_Property_Info * info, bool marker_inside);

/// The pseudo-element a simple selector stands for: its own `pseudo` (a `GMARK_CSS_SEL_PE_*` enumerator), except that `::-webkit-input-placeholder` is `::placeholder` (the
/// Compatibility Standard's pseudo-element alias). Defined in css_match.c with the rule that two such selectors are the same pseudo-element.
unsigned css_pe_effective(const GMARK_CSS_Simple * s);

#ifdef __cplusplus
}
#endif

#endif
