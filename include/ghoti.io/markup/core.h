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
 * Result codes and version functions for the Ghoti.io Markup library.
 */

#ifndef GHOTI_IO_GMARK_CORE_H
#define GHOTI_IO_GMARK_CORE_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/libver.h>
#include <ghoti.io/markup/macros.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Result code for markup library operations.
 */
typedef enum {
  GMARK_OK = 0,          ///< Operation succeeded.
  GMARK_ERR_IO,          ///< I/O error (read/write/seek failed).
  GMARK_ERR_FORMAT,      ///< Unrecognized or invalid format.
  GMARK_ERR_UNSUPPORTED, ///< Feature or format not supported.
  GMARK_ERR_LIMIT,       ///< Resource or size limit exceeded.
  GMARK_ERR_CORRUPT,     ///< Corrupt or invalid data.
  GMARK_ERR_OOM,         ///< Out of memory.
  GMARK_ERR_INVALID,     ///< Invalid argument.
  GMARK_ERR_INTERNAL,    ///< Internal library error.
  GMARK_RESULT_COUNT
} GMARK_Result;

/**
 * @brief Convert a result code to a human-readable string.
 *
 * The returned string is statically allocated and must not be freed.
 *
 * @param result The result code, including values outside the enum.
 * @return A description of the result code, never NULL.
 */
GMARK_API const char * gmark_result_string(GMARK_Result result);

/**
 * @brief This build's version, as the string the Makefile generated.
 *
 * @return A static string, never NULL.  "0.0.0", or "0.0.0-dev" when BRANCH
 *   was overridden.
 */
GMARK_API const char * gmark_version_string(void);

/**
 * @brief This build's version, packed as ::GMARK_MAKE_VERSION packs it.
 *
 * @return `(major << 16) | (minor << 8) | patch`.
 */
GMARK_API unsigned gmark_version_number(void);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CORE_H
