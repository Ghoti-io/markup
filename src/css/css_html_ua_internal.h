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

#endif /* GHOTI_IO_GMARK_CSS_HTML_UA_INTERNAL_H */
