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
 * What a reader of the at-rules of a live sheet and the sheets it imports needs of the sets it fills: to read rules into the layer of an `@import`, and to declare that layer. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_IMPORT_LAYER_H
#define GHOTI_IO_GMARK_SRC_CSS_IMPORT_LAYER_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_at_property.h>
#include <ghoti.io/markup/css/css_custom_function.h>
#include <ghoti.io/markup/css/css_layer.h>

#include <stdbool.h>
#include <stddef.h>

/// The layer an `@import` with `layer` or `layer(name)` names under `parent`, declared in `registry` ("" is an anonymous one, a new one each time). `*valid` is false for a name that is none.
GMARK_CSS_Status css_layer_declare_import(GMARK_CSS_Layer_Registry * registry, GMARK_Allocator * alloc, GMARK_CSS_Origin origin, GMARK_CSS_Layer_Id parent, const char * name, size_t length,
    GMARK_CSS_Layer_Id * out, bool * valid);

/// The origin of the sheets the set reads next (the author's, until said otherwise). A document reads the user-agent sheets first, then the user sheets, then the author's: a rule of a later
/// origin replaces one of an earlier one, whatever their layers.
void css_at_property_set_origin(GMARK_CSS_At_Property_Set * set, GMARK_CSS_Origin origin);
void css_function_set_origin(GMARK_CSS_Function_Set * set, GMARK_CSS_Origin origin);

/// gmark_css_at_property_collect_rules() with the rules in the layer `layer`; `new_sheet` is false for a further part of the sheet of the call before (what a diagnostic's `sheet` counts).
GMARK_CSS_Status css_at_property_collect_in_layer(GMARK_CSS_At_Property_Set * set, const GMARK_CSS_Rule * const * rules, size_t count, GMARK_CSS_Layer_Id layer, bool new_sheet);

/// css_layer_declare_import() in the layers of the set.
GMARK_CSS_Status css_at_property_import_layer(GMARK_CSS_At_Property_Set * set, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid);

/// As css_at_property_collect_in_layer(), for `@function` and `@mixin` rules, in the layers of the context the set is reading.
GMARK_CSS_Status css_function_collect_in_layer(GMARK_CSS_Function_Set * set, const GMARK_CSS_Rule * const * rules, size_t count, GMARK_CSS_Layer_Id layer, bool new_sheet);

/// Read no `@mixin` rule that is inside a conditional group rule, while still entering those whose conditions hold for the layers they declare, which order the mixins that are read: where a
/// mixin is applied is decided when a sheet is compiled.
void css_function_set_mixins_outside_conditions(GMARK_CSS_Function_Set * set);

/// css_layer_declare_import() in the layers of the context the set is reading.
GMARK_CSS_Status css_function_import_layer(GMARK_CSS_Function_Set * set, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid);

#endif
