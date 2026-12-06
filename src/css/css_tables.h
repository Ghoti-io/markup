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
 * The layout of the generated registry tables (src/css/tables/, written by tools/css/gen-css-tables.py). Private.
 *
 * Every table is const data that holds no pointer, so that the shared library carries no relocation for it: a
 * string is an offset and a length into one pool (css_tables_pool.c, every string NUL-terminated, so that an
 * offset is also a C string), and a reference to another row is that row's index plus one (0 is none). The tables
 * of names are sorted by the bytes of the name, which is a contract with the lookups in css_registry.c.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_TABLES_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_TABLES_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_registry.h>
#include <stddef.h>
#include <stdint.h>

/** A string of the pool: where it starts and its length (not counting the NUL). {0, 0} is the empty string. */
typedef struct {
  uint32_t off;
  uint32_t len;
} css_tstr;

typedef struct {
  css_tstr name, grammar, initial, inherited_raw, animation_raw, computed_value, applies_to, percentages,
      canonical_order, source;
  uint32_t group;                        ///< Logical group index + 1, or 0.
  uint32_t alias_of;                     ///< Property index + 1, or 0.
  uint32_t longhand_first, longhand_count; ///< Into gmark_css_tbl_property_refs.
  uint32_t reset_first, reset_count;     ///< Likewise.
  uint32_t style_first, style_count;     ///< Into gmark_css_tbl_style_names.
  uint8_t inherited;                     ///< GMARK_CSS_Inherit (derived for a shorthand).
  uint8_t animation;                     ///< GMARK_CSS_Animation.
  uint8_t flags;                         ///< GMARK_CSS_PROP_* (the generated bits).
} css_tbl_property;

typedef struct {
  css_tstr name;
  uint32_t first, count;                 ///< Members: into gmark_css_tbl_group_members.
} css_tbl_group;

typedef struct {
  css_tstr name, grammar, source;
  uint32_t scope;                        ///< Property index + 1 of the property that defines it, or 0.
  uint8_t flags;                         ///< GMARK_CSS_TYPE_*.
} css_tbl_type;

typedef struct {
  css_tstr name, grammar, source;
  uint32_t first, count;                 ///< Its descriptors: rows of gmark_css_tbl_descriptors.
  uint8_t declarations;
} css_tbl_at_rule;

typedef struct {
  css_tstr name, grammar, initial;
  uint32_t at_rule;                      ///< At-rule index + 1.
  uint8_t kind;                          ///< GMARK_CSS_Descriptor_Kind.
} css_tbl_descriptor;

typedef struct {
  css_tstr name, syntax, source;
} css_tbl_selector;

/* One specification of the pin (one file of ed/css), whether or not it defines anything. */
typedef struct {
  css_tstr shortname, title, url;
  uint32_t level;                        ///< The trailing -N of the last path segment of the url; 0 when there is none.
  uint32_t property_count, at_rule_count, selector_count, type_count;  ///< What the file lists, before the entries of several files are consolidated.
} css_tbl_source;

typedef struct {
  css_tstr name, measures;
} css_tbl_unit;

extern const char gmark_css_tbl_pool[];
extern const size_t gmark_css_tbl_pool_size;

extern const size_t gmark_css_tbl_property_count;
extern const css_tbl_property gmark_css_tbl_properties[];
extern const uint32_t gmark_css_tbl_property_refs[];
extern const size_t gmark_css_tbl_property_ref_count;
extern const css_tstr gmark_css_tbl_style_names[];
extern const size_t gmark_css_tbl_group_count;
extern const css_tbl_group gmark_css_tbl_groups[];
extern const uint32_t gmark_css_tbl_group_members[];

extern const size_t gmark_css_tbl_type_count;
extern const css_tbl_type gmark_css_tbl_types[];

extern const size_t gmark_css_tbl_at_rule_count;
extern const css_tbl_at_rule gmark_css_tbl_at_rules[];
extern const size_t gmark_css_tbl_descriptor_count;
extern const css_tbl_descriptor gmark_css_tbl_descriptors[];

extern const size_t gmark_css_tbl_source_count;
extern const css_tbl_source gmark_css_tbl_sources[];
extern const size_t gmark_css_tbl_selector_count;
extern const css_tbl_selector gmark_css_tbl_selectors[];
extern const size_t gmark_css_tbl_keyword_count;
extern const css_tstr gmark_css_tbl_keywords[];
extern const size_t gmark_css_tbl_unit_count;
extern const css_tbl_unit gmark_css_tbl_units[];
extern const size_t gmark_css_tbl_function_count;
extern const css_tstr gmark_css_tbl_functions[];
extern const char gmark_css_tbl_pin_commit[];

/** The C string of a pool string, or NULL for the empty one. */
static inline const char * css_tstr_c(css_tstr s) {
  return s.len ? gmark_css_tbl_pool + s.off : NULL;
}

#endif /* GHOTI_IO_GMARK_SRC_CSS_CSS_TABLES_H */
