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
 * What the rest of src/css/ asks of an element interface that no public function answers (css_element.c). Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_ELEMENT_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_ELEMENT_INTERNAL_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_element.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Whether the element is the HTML element `name`. False, and OK, when the table lacks `local_name` or `namespace_uri`. On a failure `*callback` names the callback.
GMARK_CSS_Status css_element_is_html(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const char * name, bool * yes, const char ** callback);

/**
 * Whether `element`, whose inheritance parent is `parent`, is in the content of a `details`: slotted into the second slot of its shadow tree, the one `::details-content` matches (the HTML
 * Standard, "The details and summary elements": every child but the first `summary`). A caller who models the tree itself (an inheritance parent that is not the tree parent, an assigned slot,
 * a shadow tree on the host) is left to it: false. False, and OK, when the table lacks `local_name` or `namespace_uri`. On a failure `*callback` names the callback.
 */
GMARK_CSS_Status css_element_in_details_content(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, GMARK_CSS_Element_Handle parent, bool * yes,
    const char ** callback);

#ifdef __cplusplus
}
#endif

#endif
