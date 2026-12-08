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
 * Carrying a longhand left pending by a shorthand through text. Such a longhand has no text of its own once the shorthand cannot be written (Values 5: "Pending-substitution values must
 * be serialized as the empty string"), so `margin-right: ;` is all a rule's `cssText` can say of it. Where the library reads a text of its own writing back (a changed rule compiled, a
 * typed rule re-read after an edit), the writer notes each such declaration in a css_lost_list, in the order written, and css_pending_patch() puts them back into the tree of the parse:
 * the empty value becomes one component value of a private kind, which gmark_css_parse_property_declaration() reads as the pending value of the longhand. Such a tree is never given to
 * a caller. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_PENDING_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_PENDING_H

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/macros.h>

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/// The kind of the component value that stands for a pending longhand: `value` is the shorthand's text and `delim` the shorthand.
#define CSS_VALUE_PENDING_FROM ((GMARK_CSS_Value_Kind)(GMARK_CSS_VALUE_BLOCK + 1))

/// One declaration that was written with no value.
typedef struct {
  GMARK_CSS_Property_Id property;   ///< The longhand.
  GMARK_CSS_Property_Id shorthand;  ///< The shorthand whose value it is pending on.
  char * text;                      ///< The shorthand's value as written (owned, NUL-terminated).
  size_t length;
} css_lost_item;

/// The declarations a writer wrote with no value, in the order written.
typedef struct {
  GMARK_Allocator alloc;
  css_lost_item * items;
  size_t count, cap;
} css_lost_list;

void css_lost_init(css_lost_list * list, const GMARK_Allocator * alloc);
void css_lost_free(css_lost_list * list);
/// Note one declaration; false on memory.
bool css_lost_add(css_lost_list * list, GMARK_CSS_Property_Id property, GMARK_CSS_Property_Id shorthand, const char * text, size_t length);

/// Put what `list` holds into the tree of the parse of the text it was noted from. GMARK_CSS_E_INTERNAL when the tree does not have each of them, in order, as an empty declaration.
GMARK_CSS_Status css_pending_patch(const GMARK_CSS_Registry * registry, GMARK_CSS_Tree * tree, const css_lost_list * list);

#ifdef __cplusplus
}
#endif

#endif
