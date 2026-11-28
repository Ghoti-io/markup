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
 * The library's default allocator, which is cutil's, and the accessors that
 * make a NULL allocator mean "use the default" everywhere in the library.
 */

#include <ghoti.io/cutil/allocator.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/allocator.h>

GMARK_API const GMARK_Allocator * gmark_allocator_default(void) {
  return gcu_allocator_default();
}

GMARK_API void * gmark_allocator_malloc(
    const GMARK_Allocator * allocator, size_t size) {
  if (!allocator) {
    allocator = gcu_allocator_default();
  }
  return allocator->malloc_fn(allocator->ctx, size);
}

GMARK_API void * gmark_allocator_calloc(
    const GMARK_Allocator * allocator, size_t nitems, size_t size) {
  if (!allocator) {
    allocator = gcu_allocator_default();
  }
  return allocator->calloc_fn(allocator->ctx, nitems, size);
}

GMARK_API void * gmark_allocator_realloc(
    const GMARK_Allocator * allocator, void * ptr, size_t size) {
  if (!allocator) {
    allocator = gcu_allocator_default();
  }
  return allocator->realloc_fn(allocator->ctx, ptr, size);
}

GMARK_API void gmark_allocator_free(
    const GMARK_Allocator * allocator, void * ptr) {
  if (!ptr) {
    return;
  }
  if (!allocator) {
    allocator = gcu_allocator_default();
  }
  allocator->free_fn(allocator->ctx, ptr);
}
