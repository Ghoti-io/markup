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
 * The generated table of the predefined counter styles (css_counter_style_predefined.c, written by tools/css/gen-counter-styles.py), which css_counter_style.c and css_atrule_set.c read. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_COUNTER_STYLE_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_COUNTER_STYLE_INTERNAL_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_atrule_set.h>
#include <ghoti.io/markup/css/css_counter_style.h>

/** The number of predefined styles; the generated source asserts it. */
#define CSS_COUNTER_STYLE_PREDEFINED_COUNT 195

/** The predefined styles, in the order of the bytes of their names. */
extern const GMARK_CSS_Counter_Style * const gmark_css_tbl_counter_styles[CSS_COUNTER_STYLE_PREDEFINED_COUNT];

/** Whether the style at the same place of the table is one of Ready-made Counter Styles, whose name is case-sensitive: the draft's own names are lowercased on parse. */
extern const bool gmark_css_tbl_counter_exact_name[CSS_COUNTER_STYLE_PREDEFINED_COUNT];

/** The writing system of a longhand East Asian style: which of the draft's rules about ones, zeros and spaces apply. */
typedef enum {
  CSS_COUNTER_CHINESE,
  CSS_COUNTER_JAPANESE,
  CSS_COUNTER_KOREAN
} css_counter_family;

/** The characters of one longhand East Asian style. */
typedef struct {
  GMARK_CSS_Counter_Algorithm algorithm;
  css_counter_family family;
  bool informal;
  const char * digits[10];
  const char * markers[3];  ///< After the second, third and fourth digit of a group.
  const char * groups[3];   ///< After the second, third and fourth group of four digits.
} css_counter_longhand;

#define CSS_COUNTER_LONGHAND_COUNT 9

/* generated with the predefined styles */
extern const css_counter_longhand gmark_css_tbl_counter_longhand[CSS_COUNTER_LONGHAND_COUNT];
extern const char * const gmark_css_tbl_counter_ethiopic_units[9];
extern const char * const gmark_css_tbl_counter_ethiopic_tens[9];
extern const char * const gmark_css_tbl_counter_ethiopic_marks[2];  ///< After an odd group, after an even group.
extern const GMARK_CSS_Counter_Symbol gmark_css_tbl_counter_disclosure[3];  ///< Closed ltr, closed rtl, open.

/** Make a set that was just made collect `@counter-style` rules only: the other at-rules are skipped without being read. */
void css_atrule_set_only_counter_styles(GMARK_CSS_Atrule_Set * set);

/** Collect the rules a document looks resources up in: `@font-face`, `@font-feature-values`, `@font-palette-values`, `@color-profile` and, in the document's own tree scope, `@page`. */
void css_atrule_set_only_resources(GMARK_CSS_Atrule_Set * set);
/// Collect `@custom-media` rules only, and the prelude of the `i`th of them in document order (NULL past the last).
void css_atrule_set_only_custom_media(GMARK_CSS_Atrule_Set * set);
const char * css_atrule_set_custom_media(const GMARK_CSS_Atrule_Set * set, size_t i, size_t * length);

/** The origin of the rules added next (the options' until this is called). A document reads the user-agent sheets, the user sheets, then the author's into one set: a later origin wins. */
void css_atrule_set_origin(GMARK_CSS_Atrule_Set * set, GMARK_CSS_Origin origin);

/// gmark_css_atrule_set_keyframes_in() with the base URL of the sheet the rules are from (the set's, or NULL), against which a `url()` in a keyframe is resolved.
const GMARK_CSS_Keyframes * css_atrule_set_keyframes_from(const GMARK_CSS_Atrule_Set * set, const char * name, size_t length, uint32_t * context, const char ** base_url);

/** As gmark_css_atrule_set_add_rules(), with the rules in the layer `layer` (GMARK_CSS_LAYER_NONE: the top level): the rules of a sheet that an `@import ... layer()` brought in. */
GMARK_CSS_Status css_atrule_set_add_rules_in_layer(GMARK_CSS_Atrule_Set * set, const GMARK_CSS_Rule * const * rules, size_t count, GMARK_CSS_Layer_Id layer);

/**
 * The layer of an `@import`'s `layer` or `layer(name)` under `parent`: `name` as `CSSImportRule.layerName` writes it, empty for an anonymous layer. `*valid` false: the name is not a layer name.
 */
GMARK_CSS_Status css_atrule_set_import_layer(GMARK_CSS_Atrule_Set * set, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid);

#endif // GHOTI_IO_GMARK_SRC_CSS_COUNTER_STYLE_INTERNAL_H
