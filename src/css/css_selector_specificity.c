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
 * The specificity of a compiled selector with `&` standing for a given specificity, what a list asks of the caller's element interface, and the dependency
 * summary (css_selector.h).
 */

#include <string.h>

#include "css_selector_internal.h"

static GMARK_CSS_Specificity spec_zero(void) {
  return gmark_css_specificity_make(0, 0, 0);
}

static GMARK_CSS_Specificity list_spec(const GMARK_CSS_Selector_List * l, GMARK_CSS_Specificity nesting) {
  if (!l) {
    return spec_zero();
  }
  if (!l->has_nesting) {
    return l->max_specificity;
  }
  GMARK_CSS_Specificity m = spec_zero();
  for (size_t i = 0; i < l->count; i++) {
    const GMARK_CSS_Specificity c = gmark_css_complex_specificity(&l->complex[i], nesting);
    if (gmark_css_specificity_compare(c, m) > 0) {
      m = c;
    }
  }
  return m;
}

GMARK_CSS_Specificity css_selector_simple_specificity(const GMARK_CSS_Simple * s, GMARK_CSS_Specificity nesting) {
  switch (s->kind) {
  case GMARK_CSS_SIMPLE_TYPE: return gmark_css_specificity_make(0, 0, 1);
  case GMARK_CSS_SIMPLE_UNIVERSAL: return spec_zero();
  case GMARK_CSS_SIMPLE_ID: return gmark_css_specificity_make(1, 0, 0);
  case GMARK_CSS_SIMPLE_CLASS:
  case GMARK_CSS_SIMPLE_ATTRIBUTE: return gmark_css_specificity_make(0, 1, 0);
  case GMARK_CSS_SIMPLE_NESTING: return nesting;
  case GMARK_CSS_SIMPLE_PSEUDO_CLASS:
  case GMARK_CSS_SIMPLE_PSEUDO_ELEMENT: break;
  }
  const sel_row * r = css_sel_row_of(s);
  switch ((sel_spec)r->spec) {
  case SELSPEC_CLASS: return gmark_css_specificity_make(0, 1, 0);
  case SELSPEC_ELEMENT:
    /* css-view-transitions-2: a named view transition pseudo-element with a custom-ident name, or with a class, "is equivalent to a type selector"; with a `*` and no class it "is zero" */
    if (r->arg == SELARG_PT_NAME && s->anb_a == 1 && s->string_count == 1) {
      return spec_zero();
    }
    return gmark_css_specificity_make(0, 0, 1);
  case SELSPEC_ID: return gmark_css_specificity_make(1, 0, 0);
  case SELSPEC_ZERO: return spec_zero();
  case SELSPEC_MAX: return list_spec(s->list, nesting);
  case SELSPEC_NTH: return gmark_css_specificity_add(gmark_css_specificity_make(0, 1, 0), s->has_of ? list_spec(s->list, nesting) : spec_zero());
  case SELSPEC_HOSTFN: return gmark_css_specificity_add(gmark_css_specificity_make(0, 1, 0), list_spec(s->list, nesting));
  case SELSPEC_SLOTTED: return gmark_css_specificity_add(gmark_css_specificity_make(0, 0, 1), list_spec(s->list, nesting));
  case SELSPEC_NESTING: return nesting;
  }
  return spec_zero();
}

GMARK_CSS_Specificity gmark_css_complex_specificity(const GMARK_CSS_Complex * complex, GMARK_CSS_Specificity nesting) {
  if (!complex) {
    return spec_zero();
  }
  if (!complex->has_nesting) {
    return complex->specificity;
  }
  GMARK_CSS_Specificity sp = spec_zero();
  for (size_t i = 0; i < complex->compound_count; i++) {
    const GMARK_CSS_Compound * cmp = &complex->compounds[i];
    for (size_t k = 0; k < cmp->simple_count; k++) {
      sp = gmark_css_specificity_add(sp, css_selector_simple_specificity(&cmp->simples[k], nesting));
    }
  }
  return sp;
}

GMARK_CSS_Specificity gmark_css_selector_list_specificity(const GMARK_CSS_Selector_List * list, GMARK_CSS_Specificity nesting) {
  return list_spec(list, nesting);
}

void gmark_css_selector_requires(const GMARK_CSS_Selector_List * list, GMARK_CSS_Selector_Requires * out) {
  if (!out) {
    return;
  }
  memset(out, 0, sizeof *out);
  if (!list) {
    return;
  }
  out->callbacks = list->callbacks;
  out->state = list->state;
  out->unmatchable = list->unmatchable;
}

GMARK_CSS_Status gmark_css_selector_check_interface(const GMARK_CSS_Element_Interface * iface, const GMARK_CSS_Selector_List * list,
    GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Element_Callback need[GMARK_CSS_ELEMENT_CB_COUNT];
  size_t n = 0;
  if (!list) {
    if (result) {
      memset(result, 0, sizeof *result);
      result->status = GMARK_CSS_E_INVALID;
      result->message = gmark_css_status_string(GMARK_CSS_E_INVALID);
    }
    return GMARK_CSS_E_INVALID;
  }
  for (int cb = 0; cb < (int)GMARK_CSS_ELEMENT_CB_COUNT; cb++) {
    if (list->callbacks & (1ull << cb)) {
      need[n++] = (GMARK_CSS_Element_Callback)cb;
    }
  }
  return gmark_css_element_check(iface, n ? need : NULL, n, result);
}

void gmark_css_selector_dependencies(const GMARK_CSS_Selector_List * list, GMARK_CSS_Selector_Dependencies * out) {
  if (!out) {
    return;
  }
  memset(out, 0, sizeof *out);
  if (!list) {
    return;
  }
  if (list->internal) {
    *out = list->internal->dep;
    return;
  }
  out->kinds = list->dependencies;
  out->state = list->state;
}

static const GMARK_CSS_String any_namespace = {"*", 1};

const GMARK_CSS_String * gmark_css_namespace_any(void) {
  return &any_namespace;
}
