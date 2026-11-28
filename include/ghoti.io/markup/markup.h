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
 * Umbrella header for the Ghoti.io Markup library: every module's header.
 *
 * Each module also has an umbrella of its own (`css.h`, `html.h`, `xml.h`,
 * `tree.h`, `animation.h`, `encoding.h`), and a caller that uses one module
 * can include just that.
 */

#ifndef GHOTI_IO_GMARK_MARKUP_H
#define GHOTI_IO_GMARK_MARKUP_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/core.h>
#include <ghoti.io/markup/libver.h>
#include <ghoti.io/markup/macros.h>

#include <ghoti.io/markup/animation.h>
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/encoding.h>
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>
#include <ghoti.io/markup/xml.h>

#endif // GHOTI_IO_GMARK_MARKUP_H
