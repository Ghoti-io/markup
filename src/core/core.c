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
 * Result strings.
 */

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/core.h>

const char * gmark_result_string(GMARK_Result result) {
  switch (result) {
    case GMARK_OK:
      return "No error";
    case GMARK_ERR_IO:
      return "I/O error";
    case GMARK_ERR_FORMAT:
      return "Invalid file format";
    case GMARK_ERR_UNSUPPORTED:
      return "Unsupported feature";
    case GMARK_ERR_LIMIT:
      return "Limit exceeded";
    case GMARK_ERR_CORRUPT:
      return "Corrupt data";
    case GMARK_ERR_OOM:
      return "Out of memory";
    case GMARK_ERR_INVALID:
      return "Invalid argument";
    case GMARK_ERR_INTERNAL:
      return "Internal error";
    case GMARK_RESULT_COUNT:
    default:
      return "Unknown error";
  }
}

