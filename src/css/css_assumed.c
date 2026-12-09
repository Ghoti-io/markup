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
 * The marks of a computed style that say which of its values rest on an assumed font metric (GMARK_CSS_Assumed_Metric, css_computed.h).
 */

#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_custom.h>
#include <ghoti.io/security/sha256.h>

#include "css_compute_internal.h"
#include "css_substitute_internal.h"

uint16_t css_style_assumed(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id) {
  return style && style->assumed && id && id <= style->n ? style->assumed[id - 1] : 0;
}

bool css_style_set_assumed(GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id, uint16_t mask) {
  if (!id || id > style->n) {
    return true;
  }
  if (!style->assumed) {
    if (!mask) {
      return true;
    }
    style->assumed = gmark_allocator_calloc(&style->alloc, style->n, sizeof *style->assumed);
    if (!style->assumed) {
      return false;
    }
  }
  style->assumed[id - 1] = mask;
  return true;
}

uint16_t css_style_font_assumed(const GMARK_CSS_Computed_Style * style) {
  if (!style || !style->assumed) {
    return 0;
  }
  static const int described_by[] = {CSS_P_FONT_FAMILY, CSS_P_FONT_WEIGHT, CSS_P_FONT_WIDTH, CSS_P_FONT_STYLE, CSS_P_WRITING_MODE, CSS_P_TEXT_ORIENTATION};
  uint16_t mask = 0;
  for (size_t i = 0; i < sizeof described_by / sizeof *described_by; i++) {
    mask |= css_style_assumed(style, style->cc->pid[described_by[i]]);
  }
  return mask;
}

bool css_style_may_be_assumed(const GMARK_CSS_Computed_Style * style) {
  return style && (style->assumed || style->used_color_assumed || style->custom_absent_assumed || style->custom_marked);
}

const char * gmark_css_assumed_metric_name(uint32_t bit) {
  switch (bit) {
  case GMARK_CSS_ASSUMED_EX: return "ex";
  case GMARK_CSS_ASSUMED_CH: return "ch";
  case GMARK_CSS_ASSUMED_CAP: return "cap";
  case GMARK_CSS_ASSUMED_IC: return "ic";
  case GMARK_CSS_ASSUMED_LH: return "lh";
  case GMARK_CSS_ASSUMED_REX: return "rex";
  case GMARK_CSS_ASSUMED_RCH: return "rch";
  case GMARK_CSS_ASSUMED_RCAP: return "rcap";
  case GMARK_CSS_ASSUMED_RIC: return "ric";
  case GMARK_CSS_ASSUMED_RLH: return "rlh";
  case GMARK_CSS_ASSUMED_MATH: return "math";
  default: return NULL;
  }
}

uint32_t gmark_css_computed_assumed(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property) {
  if (!style || (!style->assumed && !style->used_color_assumed)) {
    return 0;
  }
  const GMARK_CSS_Registry * registry = style->cc->registry;
  const GMARK_CSS_Property_Id id = gmark_css_registry_resolve_alias(registry, property);
  GMARK_CSS_Property_Info info;
  if (!id || !gmark_css_registry_property_info(registry, id, &info)) {
    return 0;
  }
  const GMARK_CSS_Property_Id color = style->cc->pid[CSS_P_COLOR];
  if (!info.longhand_count) {
    return css_style_assumed(style, id) | (id == color ? style->used_color_assumed : 0);
  }
  uint32_t mask = 0;
  for (size_t i = 0; i < info.longhand_count; i++) {
    const GMARK_CSS_Property_Id longhand = gmark_css_registry_resolve_alias(registry, gmark_css_registry_longhand(registry, id, i));
    mask |= css_style_assumed(style, longhand) | (longhand == color ? style->used_color_assumed : 0);
  }
  return mask;
}

uint32_t gmark_css_computed_custom_assumed(const GMARK_CSS_Computed_Style * style, const char * name, size_t length) {
  if (!style || !name) {
    return 0;
  }
  const GMARK_CSS_Custom_Value * value = NULL;
  if (gmark_css_computed_custom_find(style, name, length, &value)) {
    return value ? value->assumed : 0;
  }
  return style->custom_absent_assumed;
}

uint32_t gmark_css_computed_assumed_any(const GMARK_CSS_Computed_Style * style) {
  if (!css_style_may_be_assumed(style)) {
    return 0;
  }
  uint32_t mask = style->used_color_assumed | style->custom_absent_assumed;
  for (size_t i = 0; style->assumed && i < style->n; i++) {
    mask |= style->assumed[i];
  }
  if (style->custom_marked) {
    const size_t count = gmark_css_computed_custom_count(style);
    for (size_t i = 0; i < count; i++) {
      const GMARK_CSS_Custom_Value * value = NULL;
      if (gmark_css_computed_custom_at(style, i, NULL, &value) && value) {
        mask |= value->assumed;
      }
    }
  }
  return mask;
}

/// Feed a number to the hash, as four bytes in one order on every machine.
static bool fold_number(GSEC_Sha256 * ctx, size_t n) {
  const unsigned char bytes[4] = {(unsigned char)(n >> 24), (unsigned char)(n >> 16), (unsigned char)(n >> 8), (unsigned char)n};
  return gsec_sha256_update(ctx, bytes, sizeof bytes) == GSEC_OK;
}

GMARK_CSS_Status css_style_fold_assumed(const GMARK_CSS_Computed_Style * style, unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH]) {
  if (!gmark_css_computed_assumed_any(style)) {
    return GMARK_CSS_OK;   /* the hash of a style that rests on no assumption is the hash of its value */
  }
  GSEC_Sha256 ctx;
  bool ok = gsec_sha256_init(&ctx) == GSEC_OK && gsec_sha256_update(&ctx, hash, GMARK_CSS_COMPUTED_HASH_LENGTH) == GSEC_OK;
  for (size_t i = 0; ok && style->assumed && i < style->n; i++) {
    if (style->assumed[i]) {
      ok = fold_number(&ctx, i + 1) && fold_number(&ctx, style->assumed[i]);
    }
  }
  ok = ok && fold_number(&ctx, 0) && fold_number(&ctx, style->used_color_assumed) && fold_number(&ctx, style->custom_absent_assumed);
  const size_t count = ok && style->custom_marked ? gmark_css_computed_custom_count(style) : 0;
  for (size_t i = 0; ok && i < count; i++) {
    GMARK_CSS_String name;
    const GMARK_CSS_Custom_Value * value = NULL;
    if (gmark_css_computed_custom_at(style, i, &name, &value) && value && value->assumed) {
      ok = fold_number(&ctx, name.length) && gsec_sha256_update(&ctx, name.data, name.length) == GSEC_OK && fold_number(&ctx, value->assumed);
    }
  }
  return ok && gsec_sha256_final(&ctx, hash) == GSEC_OK ? GMARK_CSS_OK : GMARK_CSS_E_INTERNAL;
}
