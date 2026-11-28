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
 * @file allocator.h
 *
 * Allocator abstraction for the Ghoti.io Markup library.
 *
 * This is cutil's @ref GCU_Allocator under a local name. One definition across
 * the Ghoti.io libraries means an allocator written for any of them works with
 * all of them, rather than needing a near-identical copy per library.
 */

#ifndef GHOTI_IO_GMARK_ALLOCATOR_H
#define GHOTI_IO_GMARK_ALLOCATOR_H

#include <ghoti.io/cutil/allocator.h>
#include <ghoti.io/markup/macros.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Allocator interface used by the library.
 *
 * All function pointers must be non-NULL. Each receives the `ctx` pointer from
 * the struct as its first argument.
 *
 * Two requirements beyond the C library equivalents: `calloc_fn` must treat
 * overflow of `nitems * size` as an allocation failure and return NULL rather
 * than allocating a truncated block, and a zero-size request should return a
 * usable non-NULL pointer, so that NULL always means failure.
 *
 * A NULL `GMARK_Allocator *` anywhere in this library means "use
 * gmark_allocator_default()", so every function taking one may be called
 * without one.
 */
typedef GCU_Allocator GMARK_Allocator;

/**
 * @brief Get the default allocator (stdlib-backed).
 *
 * @return Pointer to a process-global allocator instance.
 */
GMARK_API const GMARK_Allocator * gmark_allocator_default(void);

/**
 * @brief Allocate through an allocator, defaulting when none is supplied.
 *
 * @param allocator The allocator to use, or NULL for the default.
 * @param size The number of bytes requested.
 * @return The allocated memory, or NULL on failure.
 */
GMARK_API void * gmark_allocator_malloc(
    const GMARK_Allocator * allocator, size_t size);

/**
 * @brief Allocate zeroed memory through an allocator.
 *
 * @param allocator The allocator to use, or NULL for the default.
 * @param nitems The number of items to allocate.
 * @param size The size of each item.
 * @return The allocated memory, or NULL on failure (including overflow).
 */
GMARK_API void * gmark_allocator_calloc(
    const GMARK_Allocator * allocator, size_t nitems, size_t size);

/**
 * @brief Resize an allocation through an allocator.
 *
 * @param allocator The allocator to use, or NULL for the default.
 * @param ptr The allocation to resize, or NULL to allocate afresh.
 * @param size The new size in bytes.
 * @return The resized memory, or NULL on failure, in which case `ptr` is
 *   still valid.
 */
GMARK_API void * gmark_allocator_realloc(
    const GMARK_Allocator * allocator, void * ptr, size_t size);

/**
 * @brief Release an allocation through an allocator.
 *
 * @param allocator The allocator to use, or NULL for the default.
 * @param ptr The allocation to release. NULL is ignored.
 */
GMARK_API void gmark_allocator_free(
    const GMARK_Allocator * allocator, void * ptr);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_ALLOCATOR_H
