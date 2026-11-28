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
 * @file tree.h
 * @brief Public umbrella header for the markup tree.
 *
 * Include <ghoti.io/markup/tree.h> to reach the document model XML, XHTML and
 * HTML share: the status codes, options and vocabulary in tree_core.h, the
 * tree in tree_document.h, the escaping and lexical checks in
 * tree_escape.h, and the HTML vocabulary in tree_html.h.
 */

#ifndef GHOTI_IO_GMARK_TREE_H
#define GHOTI_IO_GMARK_TREE_H

#include <ghoti.io/markup/macros.h>

/* Core types and definitions */
#include <ghoti.io/markup/tree/tree_core.h>

/* Public module headers */
#include <ghoti.io/markup/tree/tree_escape.h>
#include <ghoti.io/markup/tree/tree_html.h>
#include <ghoti.io/markup/tree/tree_query.h>
#include <ghoti.io/markup/tree/tree_document.h>

#endif // GHOTI_IO_GMARK_TREE_H
