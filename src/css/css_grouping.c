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
 * The grouping property values of CSS Transforms 2 ("Grouping property values"), read from a computed style, and the used value of `transform-style` they decide
 * (gmark_css_computed_grouping(), gmark_css_computed_used_preserve_3d()).
 */

#include <string.h>

#include <ghoti.io/markup/css.h>

#include "css_compute_internal.h"
#include "css_registry_internal.h"

/// The computed value of a property by name, or NULL.
static const GMARK_CSS_Value * root_of(const GMARK_CSS_Computed_Style * style, const char * name) {
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(style->cc->registry, name, strlen(name));
  return id ? gmark_css_computed_root(style, id) : NULL;
}

static bool is_keyword(const GMARK_CSS_Value * v, const char * kw) {
  const size_t n = strlen(kw);
  return v && v->kind == GMARK_CSS_VAL_KEYWORD && v->text.length == n && memcmp(v->text.data, kw, n) == 0;
}

/// A keyword, or a list of keywords one of which is `kw` (`contain: layout paint`).
static bool has_keyword(const GMARK_CSS_Value * v, const char * kw) {
  if (!v) {
    return false;
  }
  if (v->kind == GMARK_CSS_VAL_LIST) {
    for (size_t i = 0; i < v->child_count; i++) {
      if (has_keyword(&v->children[i], kw)) {
        return true;
      }
    }
    return false;
  }
  return is_keyword(v, kw);
}

/// A value of a property whose initial value is the keyword `kw` (a list of layers for `mask-image`) and that is something other than it: false for a value the style does not have.
static bool other_than(const GMARK_CSS_Value * v, const char * kw) {
  if (!v) {
    return false;
  }
  if (v->kind == GMARK_CSS_VAL_LIST && v->separator == GMARK_CSS_SEP_COMMA) {
    for (size_t i = 0; i < v->child_count; i++) {
      if (other_than(&v->children[i], kw)) {
        return true;
      }
    }
    return false;
  }
  return !is_keyword(v, kw);
}

/// Whether paint containment takes effect on the element's box (CSS Containment 2, "Paint Containment": "has no effect if ... the element does not generate a principal box (as is the case
/// with display: contents or display: none) ... its principal box is an internal table box other than table-cell ... an internal ruby box or a non-atomic inline-level box").
static bool paint_containment_applies(const GMARK_CSS_Computed_Style * style, bool replaced) {
  const GMARK_CSS_Value * d = root_of(style, "display");
  if (!d) {
    return false;
  }
  if (has_keyword(d, "none") || has_keyword(d, "contents")) {
    return false;
  }
  /* "When the display property of a replaced element computes to one of the layout-internal values, it is handled as having a used value of inline" (CSS Display 3), an atomic box */
  static const char * const internal[] = {"table-row-group", "table-header-group", "table-footer-group", "table-row", "table-column-group", "table-column", "ruby-base", "ruby-text",
      "ruby-base-container", "ruby-text-container"};
  for (size_t i = 0; i < sizeof internal / sizeof *internal; i++) {
    if (has_keyword(d, internal[i])) {
      return replaced;
    }
  }
  /* a non-atomic inline-level box: `display: inline` (and `inline flow`, `ruby`, `inline ruby`) of an element that is not replaced; a replaced element's inline box is atomic */
  const bool inline_outer = has_keyword(d, "inline") || is_keyword(d, "ruby");
  const bool atomic_inner = has_keyword(d, "flow-root") || has_keyword(d, "flex") || has_keyword(d, "grid") || has_keyword(d, "grid-lanes") || has_keyword(d, "table") ||
                            has_keyword(d, "inline-block") || has_keyword(d, "inline-flex") || has_keyword(d, "inline-grid") || has_keyword(d, "inline-grid-lanes") || has_keyword(d, "inline-table") || has_keyword(d, "math");
  if (inline_outer && !atomic_inner && !replaced) {
    return false;
  }
  return true;
}

uint32_t gmark_css_computed_grouping(const GMARK_CSS_Computed_Style * style, bool replaced) {
  if (!style) {
    return 0;
  }
  uint32_t g = 0;
  /* "'overflow': any value other than visible or clip". The browsers flatten for `clip` too, in either axis, and the working group's issue on it (w3c/csswg-drafts 6374, open) has
     the editors for that: a clip would have to be cut in each plane of the context otherwise. */
  const GMARK_CSS_Value * ox = root_of(style, "overflow-x");
  const GMARK_CSS_Value * oy = root_of(style, "overflow-y");
  if (other_than(ox, "visible") || other_than(oy, "visible")) {
    g |= GMARK_CSS_GROUPING_OVERFLOW;
  }
  /* "'opacity': any value less than 1" (the computed value is clamped to [0, 1]) */
  const GMARK_CSS_Value * op = root_of(style, "opacity");
  if (op && (op->kind == GMARK_CSS_VAL_NUMBER || op->kind == GMARK_CSS_VAL_INTEGER || op->kind == GMARK_CSS_VAL_ZERO) && op->number < 1.0) {
    g |= GMARK_CSS_GROUPING_OPACITY;
  }
  if (other_than(root_of(style, "filter"), "none")) {
    g |= GMARK_CSS_GROUPING_FILTER;
  }
  if (other_than(root_of(style, "clip"), "auto")) {
    g |= GMARK_CSS_GROUPING_CLIP;
  }
  if (other_than(root_of(style, "clip-path"), "none")) {
    g |= GMARK_CSS_GROUPING_CLIP_PATH;
  }
  /* "'isolation': used value of isolate": the computed `isolate`. Compositing 1 isolates the group of every stacking context, but that is the group and not the property's value: were it the
     value, preserve-3d (which makes a stacking context) would flatten itself always. */
  if (is_keyword(root_of(style, "isolation"), "isolate")) {
    g |= GMARK_CSS_GROUPING_ISOLATION;
  }
  if (other_than(root_of(style, "mask-image"), "none")) {
    g |= GMARK_CSS_GROUPING_MASK_IMAGE;
  }
  /* CSS View Transitions 1, "Rendering Consolidation": an element "whose 'view-transition-name' computed value is not none (at any time)" is flattened in 3D transforms */
  if (other_than(root_of(style, "view-transition-name"), "none")) {
    g |= GMARK_CSS_GROUPING_VIEW_TRANSITION_NAME;
  }
  if (other_than(root_of(style, "mask-border-source"), "none")) {
    g |= GMARK_CSS_GROUPING_MASK_BORDER_SOURCE;
  }
  if (other_than(root_of(style, "mix-blend-mode"), "normal")) {
    g |= GMARK_CSS_GROUPING_MIX_BLEND_MODE;
  }
  /* "'contain': paint and any other property/value combination that causes paint containment": `contain: paint`, `strict` and `content`, and `content-visibility: auto` ("turn on ... paint
     containment") and `hidden` (it "skips its contents", which turns it on), where paint containment takes effect */
  const GMARK_CSS_Value * c = root_of(style, "contain");
  const GMARK_CSS_Value * cv = root_of(style, "content-visibility");
  const bool paint = has_keyword(c, "paint") || has_keyword(c, "strict") || has_keyword(c, "content") || is_keyword(cv, "auto") || is_keyword(cv, "hidden");
  if (paint && paint_containment_applies(style, replaced)) {
    g |= GMARK_CSS_GROUPING_PAINT_CONTAINMENT;
  }
  return g;
}

bool gmark_css_computed_used_preserve_3d(const GMARK_CSS_Computed_Style * style, bool replaced) {
  if (!style) {
    return false;
  }
  static GCU_Atomic_Int transform_style; /* asked of every box's style */
  const GMARK_CSS_Property_Id id = css_registry_find_builtin(style->cc->registry, "transform-style", 15, &transform_style);
  return id && is_keyword(gmark_css_computed_root(style, id), "preserve-3d") && gmark_css_computed_grouping(style, replaced) == 0;
}
