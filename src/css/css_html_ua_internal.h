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

#ifndef GHOTI_IO_GMARK_CSS_HTML_UA_INTERNAL_H
#define GHOTI_IO_GMARK_CSS_HTML_UA_INTERNAL_H

/**
 * @file
 *
 * The generated table of the HTML Standard's sheets (css_html_ua_table.c, written by tools/css/gen-html-ua-sheet.py), which css_html_ua.c serves.
 */

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_html_ua.h>

#include <stddef.h>

/// One sheet: its text, the length of it, and the blocks of the Standard it was made from.
typedef struct {
  const char * text;
  size_t length;
  size_t blocks;
} css_html_ua_entry;

/// A declaration list as text.
typedef struct {
  const char * text;
  size_t length;
} css_html_ua_summary;

extern const char gmark_css_tbl_html_ua_commit[];
extern const char gmark_css_tbl_html_ua_sha256[];
extern const css_html_ua_entry gmark_css_tbl_html_ua[GMARK_CSS_HTML_UA_KIND_COUNT];
/// The cascade of the default summary of `details`: [0] while it has no `open` attribute, [1] with it.
extern const css_html_ua_summary gmark_css_tbl_html_default_summary[2];

/** The elements with default margins of the margin collapsing quirks, ending in NULL. */
extern const char * const gmark_css_tbl_html_default_margin_elements[];

/** The kinds of the library's sheets an index holds in the user-agent origin, as bits `1u << kind`. */
unsigned css_rule_index_html_ua_kinds(const GMARK_CSS_Rule_Index * index);

/** One declaration of a user-agent rule the Standard states in prose: `property: value`, with the specificity (0, b, c) its selector would have. */
typedef GMARK_CSS_Status (*css_html_ua_emit)(void * user, const char * property, const char * value, unsigned b, unsigned c);

/* A `table` element under the Standard's sheet is told by one call of `emit` with a NULL property: its computed `text-align` is adjusted (css_block_set_html_table()). */
/**
 * The rules of the Rendering section no selector can say, for `element`, whose inheritance parent has the style `parent` (NULL: none): the centering of `th` (with the standard sheet in `kinds`)
 * and, with the quirks sheet, the margin collapsing quirks and the color of a `table`, which is the used `color` of `body` (the style of the document's body element; NULL: there is none, and the color is the initial value). A callback the element interface lacks and a rule needs is GMARK_CSS_E_UNSUPPORTED, `*callback` its name.
 */
GMARK_CSS_Status css_html_ua_prose_rules(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_CSS_Registry * registry,
    const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * body, const GMARK_Allocator * allocator, unsigned kinds, css_html_ua_emit emit, void * user, const char ** callback);

#endif /* GHOTI_IO_GMARK_CSS_HTML_UA_INTERNAL_H */
