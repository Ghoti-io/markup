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
 * What a reader of the at-rules of a live sheet and the sheets it imports needs of the sets it fills: to read rules into the layer of an `@import`, and to declare that layer; and what
 * every reader of name-defining at-rules needs to follow a conditional rule chain. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_IMPORT_LAYER_H
#define GHOTI_IO_GMARK_SRC_CSS_IMPORT_LAYER_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_at_property.h>
#include <ghoti.io/markup/css/css_custom_function.h>
#include <ghoti.io/markup/css/css_layer.h>

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/// A conditional rule chain (Conditional 5, 4) being read in one list of rules: whether the rule before was a rule of one, and whether one of the chain's rules has held.
/// A zeroed one is the start of a list.
typedef struct {
  bool open;
  bool taken;
} css_chain;

/// The part a rule has in a chain: 0 none (it ends one), 1 a conditional group rule other than `@else` (`@when`, `@media`, `@supports`, `@container`: it begins one), 2 `@else`.
static inline int css_chain_part(const GMARK_CSS_Rule * rule) {
  if (rule->kind != GMARK_CSS_RULE_AT || !rule->has_block || rule->name.length < 4 || rule->name.length > 9) {
    return 0;
  }
  char n[10] = {0};
  for (size_t i = 0; i < rule->name.length; i++) {
    const char c = rule->name.data[i];
    n[i] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
  }
  if (strcmp(n, "else") == 0) {
    return 2;
  }
  return strcmp(n, "when") == 0 || strcmp(n, "media") == 0 || strcmp(n, "supports") == 0 || strcmp(n, "container") == 0;
}

/// Take the next rule of the list, of the part `part`. False: it is an `@else` that is not to be read, because it is in no chain (it is invalid) or an earlier rule of its chain has held
/// ("the conditions of all following conditional group rules in the chain evaluate to false"). Set `chain->taken` when the condition of a rule that is part of a chain holds: a reader with no
/// element does not set it for an `@container`, which holds for some elements and not for others.
static inline bool css_chain_enter(css_chain * chain, int part) {
  if (part == 2) {
    return chain->open && !chain->taken;
  }
  chain->open = part == 1;
  chain->taken = false;
  return true;
}

/// gmark_css_cascade_collect_layers() for the rules of a list given in parts: `chain` (may be NULL) carries the chain of the top level from one call to the next. `every_branch` enters every
/// rule of a chain that the callback accepts, for a caller that declares what each could declare.
GMARK_CSS_Status css_layer_collect_part(GMARK_CSS_Layer_Registry * registry, GMARK_CSS_Origin origin, GMARK_CSS_Layer_Id base, const GMARK_CSS_Tree * tree,
    const GMARK_CSS_Layer_Collect_Options * options, css_chain * chain, bool every_branch, GMARK_CSS_Layer_Result * result);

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

/// css_layer_declare_import() in the layers of the context the set is reading.
GMARK_CSS_Status css_function_import_layer(GMARK_CSS_Function_Set * set, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid);

#endif
