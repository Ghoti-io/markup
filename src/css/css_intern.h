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
 * One copy of what many computed styles of a document hold alike: equal value sets, and the arrays of them. What is shared is never changed afterwards. Everything is counted, and the table a
 * document keeps holds one count on each entry: it lets go of those nothing else holds as it grows, and of all of them when it is freed. A style holds counts of its own, so it may outlive the
 * table. The table is used by the thread that computes the document's styles; the counts are atomic, as a style's readers may be any number of threads.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_INTERN_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_INTERN_H

#include <ghoti.io/markup/macros.h>

#include "css_compute_internal.h"

/// The sets of a computed style's properties, shared by the styles that hold the same ones.
typedef struct css_varray {
  GCU_Atomic_Int refs;
  GMARK_Allocator alloc;
  size_t total;                    ///< Sets (each held once by the array; NULL where none).
  GMARK_CSS_Value_Set * sets[];
} css_varray;

/// Let go of one count of the array, freeing it and its sets with the last.
void css_varray_release(css_varray * a);

typedef struct css_intern css_intern;

/// A table with nothing in it, or NULL (memory).
css_intern * css_intern_new(const GMARK_Allocator * alloc);
/// Free the table and its counts.
void css_intern_free(css_intern * t);

/// Replace what `style` holds with the table's copy of it where the table has an equal one, and give the table what it has not. Nothing else may have borrowed from the style yet. Running out of
/// memory leaves the style as it was, or partly shared: its values are the same either way.
void css_intern_style(css_intern * t, GMARK_CSS_Computed_Style * style);

#endif
