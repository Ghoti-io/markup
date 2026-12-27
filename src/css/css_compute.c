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
 * Computing a style (css_computed.h): the context and its initial values, the order of computation, defaulting (`initial`, `inherit`, `unset`,
 * `all`), the cascade of the members of a logical group as one property, custom properties, inheritance chains, and the accessors of a style.
 *
 * A computed value is a refcounted value set. A style holds one for every property of the registry; what it inherits or takes from the initial
 * values is retained from the parent and the context, not copied.
 */

#include <ghoti.io/markup/css/css_computed.h>

#include <float.h>
#include <stdlib.h>
#include <string.h>

#include "css_intern.h"
#include "css_anim_internal.h"
#include "css_cascade_internal.h"
#include "css_compute_internal.h"
#include "css_cq_unit.h"
#include "css_shorthand_internal.h"
#include "css_substitute_internal.h"

#define DEFAULT_MAX_ELEMENTS 100000u
#define LIMIT_MAX_ELEMENTS ((size_t)1 << 24)
#define DEFAULT_MAX_LIST 65536u
#define LIMIT_MAX_LIST ((size_t)1 << 24)
#define DEFAULT_MAX_NODES ((size_t)1 << 20)
#define LIMIT_MAX_NODES ((size_t)1 << 28)

/* ---- names ----------------------------------------------------------------------------------- */

static const char * const class_names[GMARK_CSS_COMPUTE_CLASS_COUNT] = {
  [GMARK_CSS_COMPUTE_UNIMPLEMENTED] = "unimplemented",
  [GMARK_CSS_COMPUTE_IDENTITY] = "identity",
  [GMARK_CSS_COMPUTE_BY_TYPE] = "by-type",
  [GMARK_CSS_COMPUTE_ALGORITHM] = "algorithm",
  [GMARK_CSS_COMPUTE_SHORTHAND] = "shorthand",
  [GMARK_CSS_COMPUTE_ALIAS] = "alias",
  [GMARK_CSS_COMPUTE_CUSTOM] = "custom",
};

const char * gmark_css_compute_class_name(GMARK_CSS_Compute_Class klass) {
  if ((unsigned)klass >= (unsigned)GMARK_CSS_COMPUTE_CLASS_COUNT) {
    return "unknown";
  }
  return class_names[klass];
}

static const char * const algo_names[GMARK_CSS_ALGO_COUNT] = {
  [GMARK_CSS_ALGO_NONE] = "NONE",
  [GMARK_CSS_ALGO_FONT_SIZE] = "FONT_SIZE",
  [GMARK_CSS_ALGO_FONT_WEIGHT] = "FONT_WEIGHT",
  [GMARK_CSS_ALGO_FONT_WIDTH] = "FONT_WIDTH",
  [GMARK_CSS_ALGO_FONT_STYLE] = "FONT_STYLE",
  [GMARK_CSS_ALGO_LINE_HEIGHT] = "LINE_HEIGHT",
  [GMARK_CSS_ALGO_FONT_SIZE_ADJUST] = "FONT_SIZE_ADJUST",
  [GMARK_CSS_ALGO_BORDER_WIDTH] = "BORDER_WIDTH",
  [GMARK_CSS_ALGO_RULE_WIDTH] = "RULE_WIDTH",
  [GMARK_CSS_ALGO_LINE_OFFSET] = "LINE_OFFSET",
  [GMARK_CSS_ALGO_LINE_WIDTH] = "LINE_WIDTH",
  [GMARK_CSS_ALGO_DISPLAY] = "DISPLAY",
  [GMARK_CSS_ALGO_BIDI] = "BIDI",
  [GMARK_CSS_ALGO_FLOAT] = "FLOAT",
  [GMARK_CSS_ALGO_COLOR] = "COLOR",
  [GMARK_CSS_ALGO_OPACITY] = "OPACITY",
  [GMARK_CSS_ALGO_ZOOM] = "ZOOM",
  [GMARK_CSS_ALGO_OVERLAY] = "OVERLAY",
  [GMARK_CSS_ALGO_MATH_DEPTH] = "MATH_DEPTH",
  [GMARK_CSS_ALGO_TEXT_ALIGN] = "TEXT_ALIGN",
  [GMARK_CSS_ALGO_VOICE_PITCH] = "VOICE_PITCH",
  [GMARK_CSS_ALGO_VOICE_BALANCE] = "VOICE_BALANCE",
  [GMARK_CSS_ALGO_VOICE_VOLUME] = "VOICE_VOLUME",
  [GMARK_CSS_ALGO_VOICE_FAMILY] = "VOICE_FAMILY",
  [GMARK_CSS_ALGO_HYPHENATE_CHARS] = "HYPHENATE_CHARS",
  [GMARK_CSS_ALGO_PAIR_DUP] = "PAIR_DUP",
  [GMARK_CSS_ALGO_BOX4] = "BOX4",
  [GMARK_CSS_ALGO_REPEAT] = "REPEAT",
  [GMARK_CSS_ALGO_POSITION] = "POSITION",
  [GMARK_CSS_ALGO_POSITION_AXIS] = "POSITION_AXIS",
  [GMARK_CSS_ALGO_BG_SIZE] = "BG_SIZE",
  [GMARK_CSS_ALGO_TRANSLATE] = "TRANSLATE",
  [GMARK_CSS_ALGO_SCALE] = "SCALE",
  [GMARK_CSS_ALGO_ROTATE] = "ROTATE",
  [GMARK_CSS_ALGO_SHADOW] = "SHADOW",
  [GMARK_CSS_ALGO_WRAP_FLOW] = "WRAP_FLOW",
  [GMARK_CSS_ALGO_CONTINUE] = "CONTINUE",
  [GMARK_CSS_ALGO_NUMBER_LENGTH] = "NUMBER_LENGTH",
  [GMARK_CSS_ALGO_WORD_SPACING] = "WORD_SPACING",
  [GMARK_CSS_ALGO_LETTER_SPACING] = "LETTER_SPACING",
  [GMARK_CSS_ALGO_DASHARRAY] = "DASHARRAY",
  [GMARK_CSS_ALGO_CARET_COLOR] = "CARET_COLOR",
  [GMARK_CSS_ALGO_KEYWORD_ALIAS] = "KEYWORD_ALIAS",
  [GMARK_CSS_ALGO_TEXT_COMBINE] = "TEXT_COMBINE",
  [GMARK_CSS_ALGO_SHAPE] = "SHAPE",
  [GMARK_CSS_ALGO_GRID_LINE] = "GRID_LINE",
  [GMARK_CSS_ALGO_CUSTOM] = "CUSTOM",
};

const char * gmark_css_compute_algorithm_name(GMARK_CSS_Compute_Algorithm algorithm) {
  if ((unsigned)algorithm >= (unsigned)GMARK_CSS_ALGO_COUNT) {
    return "unknown";
  }
  return algo_names[algorithm];
}

GMARK_CSS_Compute_Options gmark_css_compute_options_default(void) {
  GMARK_CSS_Compute_Options o;
  memset(&o, 0, sizeof o);
  o.max_element_depth = DEFAULT_MAX_ELEMENTS;
  o.max_list_items = DEFAULT_MAX_LIST;
  o.max_value_nodes = DEFAULT_MAX_NODES;
  return o;
}

/* ---- the generated table ------------------------------------------------------------------------ */

const css_tbl_compute * css_compute_row(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id id, GMARK_CSS_Property_Id * generated_id) {
  const size_t ngen = gmark_css_registry_generated_property_count();
  if (id >= 1 && id <= ngen && ngen == gmark_css_tbl_compute_count) {
    if (generated_id) {
      *generated_id = id;
    }
    return &gmark_css_tbl_compute[id - 1];
  }
  GMARK_CSS_Property_Info info;
  if (!gmark_css_registry_property_info(registry, id, &info) || !(info.flags & GMARK_CSS_PROP_OVERRIDE) || ngen != gmark_css_tbl_compute_count) {
    return NULL;
  }
  /* an override has the class of the generated property of its name: the names of the pin are sorted */
  size_t lo = 0, hi = ngen;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    const css_tstr ts = gmark_css_tbl_properties[mid].name;
    const size_t n = ts.len < info.name_length ? ts.len : info.name_length;
    int c = memcmp(gmark_css_tbl_pool + ts.off, info.name, n);
    if (c == 0) {
      c = ts.len < info.name_length ? -1 : ts.len > info.name_length ? 1 : 0;
    }
    if (c == 0) {
      if (generated_id) {
        *generated_id = (GMARK_CSS_Property_Id)(mid + 1);
      }
      return &gmark_css_tbl_compute[mid];
    }
    if (c < 0) {
      lo = mid + 1;
    }
    else {
      hi = mid;
    }
  }
  return NULL;
}

GMARK_CSS_Compute_Class gmark_css_compute_class(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property,
    GMARK_CSS_Compute_Algorithm * algorithm, bool * partial) {
  if (algorithm) {
    *algorithm = GMARK_CSS_ALGO_NONE;
  }
  if (partial) {
    *partial = false;
  }
  GMARK_CSS_Property_Info info;
  if (!registry || !gmark_css_registry_property_info(registry, property, &info)) {
    return GMARK_CSS_COMPUTE_UNIMPLEMENTED;
  }
  const css_tbl_compute * row = css_compute_row(registry, property, NULL);
  if (!row) {
    if (info.flags & GMARK_CSS_PROP_ALIAS) {
      return GMARK_CSS_COMPUTE_ALIAS;
    }
    if (info.flags & GMARK_CSS_PROP_SHORTHAND) {
      return GMARK_CSS_COMPUTE_SHORTHAND;
    }
    return info.computed == GMARK_CSS_COMPUTED_AS_SPECIFIED ? GMARK_CSS_COMPUTE_IDENTITY : GMARK_CSS_COMPUTE_BY_TYPE;
  }
  if (algorithm) {
    *algorithm = (GMARK_CSS_Compute_Algorithm)row->algo;
  }
  if (partial) {
    *partial = (row->flags & CSS_TBL_COMPUTE_PARTIAL) != 0;
  }
  return (GMARK_CSS_Compute_Class)row->klass;
}

bool gmark_css_compute_required(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property) {
  const css_tbl_compute * row = registry ? css_compute_row(registry, property, NULL) : NULL;
  return row && (row->flags & CSS_TBL_COMPUTE_REQUIRED) != 0;
}

size_t gmark_css_compute_order_count(void) {
  return gmark_css_tbl_compute_order_count;
}

const char * gmark_css_compute_order_at(size_t index) {
  if (index >= gmark_css_tbl_compute_order_count) {
    return NULL;
  }
  return css_tstr_c(gmark_css_tbl_properties[gmark_css_tbl_compute_order[index] - 1].name);
}

/* ---- the result ---------------------------------------------------------------------------------- */

static void result_clear(GMARK_CSS_Compute_Result * r) {
  if (r) {
    memset(r, 0, sizeof *r);
    r->status = GMARK_CSS_OK;
    r->message = gmark_css_status_string(GMARK_CSS_OK);
  }
}

GMARK_CSS_Status css_st_fail(css_state * st, GMARK_CSS_Status status, const char * name, const char * detail) {
  if (st->status != GMARK_CSS_OK) {
    return st->status;
  }
  st->status = status;
  if (st->res) {
    st->res->status = status;
    st->res->message = gmark_css_status_string(status);
    st->res->property = st->current;
    st->res->detail = detail;
    st->res->name[0] = '\0';
    if (name) {
      css_copy_name(st->res->name, sizeof st->res->name, name);
    }
    else if (st->current && st->cc && st->current <= st->cc->nprops) {
      css_copy_name(st->res->name, sizeof st->res->name, st->cc->meta[st->current - 1].name);
    }
  }
  return status;
}

static GMARK_CSS_Status result_done(GMARK_CSS_Compute_Result * r, GMARK_CSS_Status status) {
  if (r && r->status == GMARK_CSS_OK) {
    r->status = status;
    r->message = gmark_css_status_string(status);
  }
  return status;
}

/* ---- styles --------------------------------------------------------------------------------------- */

/// One more owner of a context: a style, which reads the context for as long as it lives.
static void context_retain(const GMARK_CSS_Compute_Context * cc) {
  (void)gcu_atomic_int_fetch_add(&((GMARK_CSS_Compute_Context *)(uintptr_t)cc)->refs, 1);
}

static GMARK_CSS_Computed_Style * style_new(const GMARK_CSS_Compute_Context * cc) {
  GMARK_Allocator a = cc->alloc;
  GMARK_CSS_Computed_Style * s = gmark_allocator_calloc(&a, 1, sizeof *s);
  if (!s) {
    return NULL;
  }
  s->cc = cc;
  s->alloc = a;
  gcu_atomic_int_init(&s->refs, 1);
  s->n = cc->nprops;
  /* the sets of the properties, and after them the sets of the initial values that depend on the inheritance parent (one allocation) */
  s->vals = gmark_allocator_calloc(&a, (cc->nprops ? cc->nprops : 1) + cc->nparent_initial, sizeof *s->vals);
  if (!s->vals) {
    gmark_allocator_free(&a, s);
    return NULL;
  }
  s->pinit = s->vals + (cc->nprops ? cc->nprops : 1);
  s->npinit = cc->nparent_initial;
  s->effective_zoom = 1.0;
  context_retain(cc);
  return s;
}

GMARK_CSS_Computed_Style * gmark_css_computed_retain(GMARK_CSS_Computed_Style * style) {
  if (style) {
    (void)gcu_atomic_int_fetch_add(&style->refs, 1);
  }
  return style;
}

void gmark_css_computed_free(GMARK_CSS_Computed_Style * style) {
  if (!style) {
    return;
  }
  if (gcu_atomic_int_fetch_sub(&style->refs, 1) != 1) {
    return;
  }
  GMARK_Allocator a = style->alloc;
  gmark_css_cascaded_free(style->cascaded);
  css_anim_untimed_free(&a, &style->anim_untimed);
  css_anim_untimed_free(&a, &style->anim_applied);
  for (size_t i = 0; i < style->ndiag; i++) {
    gmark_allocator_free(&a, style->diag[i].name_copy);
  }
  gmark_allocator_free(&a, style->diag);
  if (style->shared) {
    css_varray_release(style->shared);
  }
  else {
    for (size_t i = 0; i < style->n; i++) {
      gmark_css_value_set_free(style->vals[i]);
    }
    for (size_t i = 0; i < style->npinit; i++) {
      gmark_css_value_set_free(style->pinit[i]);
    }
    gmark_allocator_free(&a, style->vals);
  }
  gmark_css_computed_free(style->painted);
  css_cmap_release(style->custom);
  css_regvals_release(style->regvals);
  gmark_css_value_set_free(style->static_display);
  gmark_css_value_set_free(style->hl_color);
  gmark_css_value_set_free(style->used_color);
  gmark_css_value_set_free(style->root.family);
  gmark_css_value_set_free(style->root.size_adjust);
  gmark_css_value_set_free(style->root.line_height);
  gmark_allocator_free(&a, style->decl_context);
  gmark_allocator_free(&a, style->assumed);
  const GMARK_CSS_Compute_Context * cc = style->cc;
  gmark_allocator_free(&a, style);
  gmark_css_compute_context_free((GMARK_CSS_Compute_Context *)(uintptr_t)cc);   /* the style's share of it */
}

const GMARK_CSS_Computed_Style * gmark_css_computed_painted(const GMARK_CSS_Computed_Style * style) {
  return style && style->painted ? style->painted : style;
}

static size_t prop_index(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id) {
  const GMARK_CSS_Property_Id r = gmark_css_registry_resolve_alias(style->cc->registry, id);
  if (r == 0 || r > style->n) {
    return (size_t)-1;
  }
  return (size_t)r - 1;
}

GMARK_CSS_Status gmark_css_computed_value(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property,
    const GMARK_CSS_Value_Set ** set) {
  if (!style) {
    return GMARK_CSS_E_INVALID;
  }
  const size_t i = prop_index(style, property);
  if (i == (size_t)-1 || style->cc->meta[i].shorthand) {
    return GMARK_CSS_E_INVALID;
  }
  if (!style->vals[i]) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  if (set) {
    *set = style->vals[i];
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_computed_get(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property, const GMARK_CSS_Value_Set ** set,
    GMARK_CSS_Compute_Result * result) {
  result_clear(result);
  const GMARK_CSS_Status st = gmark_css_computed_value(style, property, set);
  if (st == GMARK_CSS_E_UNSUPPORTED && result) {
    const size_t i = prop_index(style, property);
    result->property = (GMARK_CSS_Property_Id)(i + 1);
    css_copy_name(result->name, sizeof result->name, style->cc->meta[i].name);
    result->detail = "the engine cannot compute this property";
  }
  return result_done(result, st);
}

GMARK_CSS_Status gmark_css_computed_get_by_name(const GMARK_CSS_Computed_Style * style, const char * name, size_t length,
    const GMARK_CSS_Value_Set ** set, GMARK_CSS_Compute_Result * result) {
  result_clear(result);
  if (!style || !name) {
    return result_done(result, GMARK_CSS_E_INVALID);
  }
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(style->cc->registry, name, length);
  if (id == 0 || (length >= 2 && name[0] == '-' && name[1] == '-')) {
    return result_done(result, GMARK_CSS_E_INVALID);
  }
  return gmark_css_computed_get(style, id, set, result);
}

bool css_style_visible(const GMARK_CSS_Computed_Style * style, size_t i) {
  /* a generated property that a caller overrode is still in the style (relations made by id use it) but the name belongs to the override */
  if (!style->vals[i]) {
    return false;
  }
  if (gmark_css_registry_override_count(style->cc->registry) == 0) {
    return true;
  }
  const css_pmeta * m = &style->cc->meta[i];
  return gmark_css_registry_find_property(style->cc->registry, m->name, m->name_length) == (GMARK_CSS_Property_Id)(i + 1);
}

bool gmark_css_computed_next(const GMARK_CSS_Computed_Style * style, size_t * cursor, GMARK_CSS_Property_Id * property, const GMARK_CSS_Value_Set ** set) {
  if (!style || !cursor) {
    return false;
  }
  for (size_t i = *cursor; i < style->n; i++) {
    if (css_style_visible(style, i)) {
      *cursor = i + 1;
      if (property) {
        *property = (GMARK_CSS_Property_Id)(i + 1);
      }
      if (set) {
        *set = style->vals[i];
      }
      return true;
    }
  }
  *cursor = style->n;
  return false;
}

bool gmark_css_computed_text_align_from_html(const GMARK_CSS_Computed_Style * style) {
  const GMARK_CSS_Property_Id id = style ? style->cc->pid[CSS_P_TEXT_ALIGN_ALL] : 0;
  return id && id <= style->n && style->vals[id - 1] && style->vals[id - 1]->html_align;
}

const GMARK_CSS_Value * gmark_css_computed_root(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property) {
  const GMARK_CSS_Value_Set * set = NULL;
  if (gmark_css_computed_value(style, property, &set) != GMARK_CSS_OK) {
    return NULL;
  }
  return gmark_css_value_set_root(set);
}

const GMARK_CSS_Value * gmark_css_computed_static_display(const GMARK_CSS_Computed_Style * style) {
  if (!style) {
    return NULL;
  }
  if (style->static_display) {
    return gmark_css_value_set_root(style->static_display);
  }
  const GMARK_CSS_Property_Id display = style->cc->pid[CSS_P_DISPLAY];
  return display ? gmark_css_computed_root(style, display) : NULL;
}

bool gmark_css_computed_is_vertical_webkit_box(const GMARK_CSS_Computed_Style * style) {
  if (!style) {
    return false;
  }
  if (style->legacy_clamp) {
    return true;
  }
  const GMARK_CSS_Property_Id display = style->cc->pid[CSS_P_DISPLAY], orient = style->cc->pid[CSS_P_BOX_ORIENT];
  if (!display || !orient) {
    return false;
  }
  const GMARK_CSS_Value * d = gmark_css_computed_root(style, display);
  const GMARK_CSS_Value * o = gmark_css_computed_root(style, orient);
  return d && o && d->kind == GMARK_CSS_VAL_KEYWORD && o->kind == GMARK_CSS_VAL_KEYWORD && (strcmp(d->text.data, "-webkit-box") == 0 || strcmp(d->text.data, "-webkit-inline-box") == 0) &&
         strcmp(o->text.data, "vertical") == 0;
}

uint32_t gmark_css_computed_animation_context(const GMARK_CSS_Computed_Style * style) {
  return style ? style->animation_context : 0;
}

uint32_t gmark_css_computed_declaration_context(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property) {
  if (!style || !style->decl_context) {
    return 0;
  }
  const size_t i = prop_index(style, property);
  return i < style->n ? style->decl_context[i] : 0;
}

GMARK_CSS_Flow gmark_css_computed_flow(const GMARK_CSS_Computed_Style * style) {
  GMARK_CSS_Flow f;
  memset(&f, 0, sizeof f);
  if (style) {
    f = style->flow;
  }
  return f;
}

/* ---- reading the style under construction -------------------------------------------------------------- */

const GMARK_CSS_Value_Set * css_st_get(css_state * st, GMARK_CSS_Property_Id id) {
  id = gmark_css_registry_resolve_alias(st->cc->registry, id);
  if (id == 0 || id > st->cc->nprops) {
    css_st_fail(st, GMARK_CSS_E_INTERNAL, NULL, "a computation read a property the registry does not have");
    return NULL;
  }
  if (!st->done[id - 1]) {
    css_st_fail(st, GMARK_CSS_E_INTERNAL, st->cc->meta[id - 1].name,
        "a computation read a property of the same element that is not computed yet (tools/css/compute_order.tsv)");
    return NULL;
  }
  st->assumed |= css_style_assumed(st->style, id);
  return st->style->vals[id - 1];
}

const GMARK_CSS_Value * css_st_root(css_state * st, GMARK_CSS_Property_Id id) {
  return gmark_css_value_set_root(css_st_get(st, id));
}

const GMARK_CSS_Value_Set * css_st_parent_get(css_state * st, GMARK_CSS_Property_Id id) {
  id = gmark_css_registry_resolve_alias(st->cc->registry, id);
  if (id == 0 || id > st->cc->nprops) {
    return NULL;
  }
  if (st->parent) {
    st->assumed |= css_style_assumed(st->parent, id);
    return st->parent->vals[id - 1];
  }
  return st->cc->meta[id - 1].initial;
}

const GMARK_CSS_Value * css_st_parent_root(css_state * st, GMARK_CSS_Property_Id id) {
  return gmark_css_value_set_root(css_st_parent_get(st, id));
}

bool css_value_is_currentcolor(const GMARK_CSS_Value * v) {
  return v && v->kind == GMARK_CSS_VAL_COLOR && v->color && v->color->kind == GMARK_CSS_COLOR_KEYWORD && v->color->keyword == GMARK_CSS_COLOR_KW_CURRENTCOLOR;
}

const GMARK_CSS_Value_Set * css_st_parent_used_color(css_state * st) {
  const GMARK_CSS_Property_Id id = st->cc->pid[CSS_P_COLOR];
  if (!id) {
    return NULL;
  }
  if (st->parent) {
    st->assumed |= st->parent->used_color ? st->parent->used_color_assumed : css_style_assumed(st->parent, id);
    return st->parent->used_color ? st->parent->used_color : st->parent->vals[id - 1];
  }
  return st->cc->meta[id - 1].initial;
}

const GMARK_CSS_Value * css_st_used_color_root(css_state * st) {
  st->assumed |= st->style->used_color_assumed;
  return gmark_css_value_set_root(st->style->used_color);
}

const GMARK_CSS_Value * css_computed_used_color_root(const GMARK_CSS_Computed_Style * style) {
  const GMARK_CSS_Property_Id id = style ? style->cc->pid[CSS_P_COLOR] : 0;
  if (!id) {
    return NULL;
  }
  return gmark_css_value_set_root(style->used_color ? style->used_color : style->vals[id - 1]);
}

GMARK_CSS_Status gmark_css_computed_used_color(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Value_Set ** set) {
  const GMARK_CSS_Property_Id id = style ? style->cc->pid[CSS_P_COLOR] : 0;
  if (!id) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Value_Set * used = style->used_color ? style->used_color : style->vals[id - 1];
  if (!used) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  if (set) {
    *set = used;
  }
  return GMARK_CSS_OK;
}

static void page_scheme_of(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Used_Color_Scheme * out) {
  if (style->root.valid) {
    out->scheme = style->root.scheme;
    out->defaulted = style->root.scheme_defaulted;
    return;
  }
  const GMARK_CSS_Compute_Options * o = &style->cc->options;
  out->scheme = o->has_root_scheme ? o->root_scheme : GMARK_CSS_SCHEME_LIGHT;
  out->defaulted = !o->has_root_scheme;
}

GMARK_CSS_Status gmark_css_computed_page_color_scheme(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Used_Color_Scheme * out) {
  if (!style || !out) {
    return GMARK_CSS_E_INVALID;
  }
  page_scheme_of(style, out);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_computed_used_color_scheme(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Used_Color_Scheme * out) {
  if (!style || !out) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Compute_Context * cc = style->cc;
  const GMARK_CSS_Color_Scheme preference = css_env_scheme_preference(&cc->env);
  const GMARK_CSS_Property_Id id = cc->pid[CSS_P_COLOR_SCHEME];
  if (!id || !style->vals[id - 1]) {
    out->scheme = preference;
    out->defaulted = false;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Used_Color_Scheme page;
  page_scheme_of(style, &page);
  out->scheme = css_scheme_resolve(gmark_css_value_set_root(style->vals[id - 1]), preference, page.scheme, page.defaulted, &out->defaulted);
  return GMARK_CSS_OK;
}

void css_style_set_used_color(GMARK_CSS_Computed_Style * style, const GMARK_CSS_Value_Set * fallback, uint16_t fallback_assumed) {
  const GMARK_CSS_Property_Id id = style->cc->pid[CSS_P_COLOR];
  if (!id) {
    return;
  }
  const bool keyword = css_value_is_currentcolor(gmark_css_value_set_root(style->vals[id - 1]));
  style->used_color_assumed = keyword ? (uint16_t)(css_style_assumed(style, id) | fallback_assumed) : css_style_assumed(style, id);
  GMARK_CSS_Value_Set * used = gmark_css_value_set_retain(keyword ? fallback : style->vals[id - 1]);
  gmark_css_value_set_free(style->used_color);
  style->used_color = used;
}

static GMARK_CSS_Status initial_value(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out);

/// Whether the computed forced colors mode adjusts the element (Color Adjust 1, "Opting Out of a Forced Color Palette"): `*mode` is 0 when it does not (the environment is not in the mode, or
/// `forced-color-adjust` is `none`), 1 for `auto`, and 2 for `preserve-parent-color`.
static GMARK_CSS_Status forced_mode_of(css_state * st, int * mode) {
  *mode = 0;
  const GMARK_CSS_Property_Id fca = st->cc->pid[CSS_P_FORCED_COLOR_ADJUST];
  if (css_env_forced_colors(st->env) == GMARK_CSS_FORCED_COLORS_NONE || !fca) {
    return GMARK_CSS_OK;
  }
  bool cycle = false;
  const GMARK_CSS_Status status = css_st_ensure(st, fca, &cycle);
  if (status != GMARK_CSS_OK || cycle || !st->style->vals[fca - 1]) {
    return status;
  }
  const GMARK_CSS_Value * v = gmark_css_value_set_root(st->style->vals[fca - 1]);
  *mode = css_val_is_keyword(v, "none") ? 0 : css_val_is_keyword(v, "preserve-parent-color") ? 2 : 1;
  return GMARK_CSS_OK;
}

/// Whether a computed `<color>` is a system color, which forced colors mode leaves alone ("if its computed value is a color other than a system color, its used value is instead forced").
/// A system color the environment resolved into an `rgb()` (a callback, the default palette, a theme) is no longer told from the color it came to.
static bool color_is_system(const GMARK_CSS_Value * v) {
  return v && v->kind == GMARK_CSS_VAL_COLOR && v->color && v->color->kind == GMARK_CSS_COLOR_KEYWORD &&
      (v->color->keyword == GMARK_CSS_COLOR_KW_SYSTEM || v->color->keyword == GMARK_CSS_COLOR_KW_DEPRECATED);
}

/// `color` of the style being computed is in: its used value is its computed value, or, for the keyword `currentcolor` ("the used value of currentcolor is the resolved inherited value", Color 4),
/// the used value of the parent's (the initial value at the root, which is computed for the element when it depends on the element).
static GMARK_CSS_Status set_used_color(css_state * st) {
  const GMARK_CSS_Property_Id id = st->cc->pid[CSS_P_COLOR];
  GMARK_CSS_Value_Set * used = NULL;
  if (!css_value_is_currentcolor(gmark_css_value_set_root(st->style->vals[id - 1]))) {
    used = gmark_css_value_set_retain(st->style->vals[id - 1]);
  }
  else if (st->parent) {
    used = gmark_css_value_set_retain(css_st_parent_used_color(st));
  }
  else {
    const GMARK_CSS_Status s = initial_value(st, id, &used);
    if (s != GMARK_CSS_OK) {
      return s;
    }
  }
  /* Color Adjust 1, "Properties Affected by Forced Colors Mode": the used value of `color` of an element that forced colors mode adjusts is "forced to a system color" unless its
     computed value is one already; with no author style sheet that is the initial value, `CanvasText` (the accessors of css_forced_colors.h take the user agent's own colors into account) */
  int fmode = 0;
  GMARK_CSS_Status fs = forced_mode_of(st, &fmode);
  if (fs != GMARK_CSS_OK) {
    gmark_css_value_set_free(used);
    return fs;
  }
  st->style->forced_adjusted = fmode == 1;
  if (fmode == 1 && !color_is_system(gmark_css_value_set_root(st->style->vals[id - 1]))) {
    gmark_css_value_set_free(used);
    used = NULL;
    fs = initial_value(st, id, &used);
    if (fs != GMARK_CSS_OK) {
      return fs;
    }
  }
  gmark_css_value_set_free(st->style->used_color);
  st->style->used_color = used;
  st->style->used_color_assumed = css_style_assumed(st->style, id);
  if (st->parent && css_value_is_currentcolor(gmark_css_value_set_root(st->style->vals[id - 1]))) {
    st->style->used_color_assumed |= st->parent->used_color_assumed;
  }
  return GMARK_CSS_OK;
}

bool css_val_is_keyword(const GMARK_CSS_Value * v, const char * word) {
  if (!v || v->kind != GMARK_CSS_VAL_KEYWORD || !v->text.data) {
    return false;
  }
  const size_t n = strlen(word);
  if (v->text.length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    char a = v->text.data[i];
    if (a >= 'A' && a <= 'Z') {
      a = (char)(a - 'A' + 'a');
    }
    if (a != word[i]) {
      return false;
    }
  }
  return true;
}

/* ---- the context --------------------------------------------------------------------------------- */

static uint64_t fnv_names(const GMARK_CSS_Registry * registry, size_t n, bool * ok) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (size_t id = 1; id <= n; id++) {
    GMARK_CSS_Property_Info info;
    if (!gmark_css_registry_property_info(registry, (GMARK_CSS_Property_Id)id, &info)) {
      *ok = false;
      return 0;
    }
    for (size_t i = 0; i <= info.name_length; i++) {
      h ^= (unsigned char)(i == info.name_length ? 0 : info.name[i]);
      h *= 0x100000001b3ULL;
    }
  }
  return h;
}

static char * dup_str(const GMARK_Allocator * a, const char * s) {
  if (!s) {
    return NULL;
  }
  const size_t n = strlen(s);
  char * d = gmark_allocator_malloc((GMARK_Allocator *)a, n + 1);
  if (d) {
    memcpy(d, s, n + 1);
  }
  return d;
}

/// Whether the text of an initial value has a length in a unit that is computed against the element itself (a font-relative unit, or a container's): the probes of the initial values
/// vary the color scheme and the parent but not the element's own font, so a value like that is told apart here.
static bool initial_has_element_unit(const char * text, size_t length) {
  static const char * const units[] = {"em", "ex", "ch", "cap", "ic", "lh", "rem", "rex", "rch", "rcap", "ric", "rlh", "cqw", "cqh", "cqi", "cqb", "cqmin", "cqmax"};
  for (size_t i = 0; text && i < length; i++) {
    const bool digit = text[i] >= '0' && text[i] <= '9';
    if (!digit || (i + 1 < length && text[i + 1] >= '0' && text[i + 1] <= '9') || (i + 1 < length && text[i + 1] == '.')) {
      continue;   /* the last digit of a number */
    }
    size_t j = i + 1;
    while (j < length && ((text[j] >= 'a' && text[j] <= 'z') || (text[j] >= 'A' && text[j] <= 'Z'))) {
      j++;
    }
    for (size_t k = 0; k < sizeof units / sizeof *units; k++) {
      const size_t n = strlen(units[k]);
      if (j - i - 1 == n) {
        size_t c = 0;
        while (c < n && (text[i + 1 + c] | 0x20) == units[k][c]) {
          c++;
        }
        if (c == n) {
          return true;
        }
      }
    }
  }
  return false;
}

void gmark_css_compute_context_free(GMARK_CSS_Compute_Context * cc) {
  if (!cc || gcu_atomic_int_fetch_sub(&cc->refs, 1) != 1) {
    return;
  }
  GMARK_Allocator a = cc->alloc;
  for (size_t i = 0; cc->meta && i < cc->nprops; i++) {
    gmark_css_value_set_free(cc->meta[i].initial);
    gmark_css_value_set_free(cc->meta[i].initial_spec);
  }
  gmark_css_value_set_free(cc->content_none);
  gmark_allocator_free(&a, cc->all_done);
  gmark_allocator_free(&a, cc->meta);
  gmark_allocator_free(&a, cc->groups);
  gmark_allocator_free(&a, cc->order);
  gmark_allocator_free(&a, cc->by_name);
  gmark_allocator_free(&a, cc->base_url);
  gmark_allocator_free(&a, cc->language);
  css_ctx_free_regs(cc);
  const uintptr_t rules = (uintptr_t)cc->rules;
  gmark_css_at_property_set_free((GMARK_CSS_At_Property_Set *)rules);   /* the context's share, after the registrations that point into it */
  for (size_t i = 0; i < cc->nsyntax; i++) {
    css_compiled_syntax_free(cc->syntax_cache[i]);
  }
  gmark_allocator_free(&a, cc->syntax_cache);
  if (cc->syntax_lock_made) {
    GCU_MUTEX_DESTROY(cc->syntax_lock);
  }
  gmark_allocator_free(&a, cc);
}

const GMARK_CSS_Registry * gmark_css_compute_context_registry(const GMARK_CSS_Compute_Context * cc) {
  return cc ? cc->registry : NULL;
}

static const struct { int slot; const char * name; } well_known[] = {
  {CSS_P_WRITING_MODE, "writing-mode"}, {CSS_P_DIRECTION, "direction"}, {CSS_P_TEXT_ORIENTATION, "text-orientation"},
  {CSS_P_FONT_FAMILY, "font-family"}, {CSS_P_FONT_STYLE, "font-style"}, {CSS_P_FONT_WEIGHT, "font-weight"},
  {CSS_P_FONT_WIDTH, "font-width"}, {CSS_P_FONT_SYNTHESIS_STYLE, "font-synthesis-style"}, {CSS_P_FONT_SIZE, "font-size"}, {CSS_P_FONT_SIZE_ADJUST, "font-size-adjust"},
  {CSS_P_LINE_HEIGHT, "line-height"}, {CSS_P_FLOAT, "float"}, {CSS_P_POSITION, "position"}, {CSS_P_DISPLAY, "display"},
  {CSS_P_COLOR, "color"}, {CSS_P_MATH_DEPTH, "math-depth"}, {CSS_P_MATH_STYLE, "math-style"}, {CSS_P_TEXT_ALIGN_ALL, "text-align-all"},
  {CSS_P_ALL, "all"}, {CSS_P_UNICODE_BIDI, "unicode-bidi"}, {CSS_P_COLOR_SCHEME, "color-scheme"}, {CSS_P_CUSTOM, "--*"}, {CSS_P_ANIMATION_NAME, "animation-name"},
  {CSS_P_OVERFLOW_X, "overflow-x"}, {CSS_P_OVERFLOW_Y, "overflow-y"}, {CSS_P_CONTENT, "content"}, {CSS_P_BOX_ORIENT, "-webkit-box-orient"}, {CSS_P_CONTINUE, "continue"}, {CSS_P_CONTAIN, "contain"},
  {CSS_P_CONTENT_VISIBILITY, "content-visibility"},
  {CSS_P_LIST_STYLE_POSITION, "list-style-position"}, {CSS_P_ZOOM, "zoom"}, {CSS_P_RUBY_POSITION, "ruby-position"}, {CSS_P_OVERLAY, "overlay"},
  {CSS_P_FORCED_COLOR_ADJUST, "forced-color-adjust"}, {CSS_P_TEXT_SHADOW, "text-shadow"}, {CSS_P_BACKGROUND_IMAGE, "background-image"},
  {CSS_P_SCROLLBAR_COLOR, "scrollbar-color"}, {CSS_P_ACCENT_COLOR, "accent-color"}, {CSS_P_FONT_VARIANT_EMOJI, "font-variant-emoji"},
};

/// The property of a name, 0 if there is none.
static GMARK_CSS_Property_Id find_named(const GMARK_CSS_Registry * registry, const char * name) {
  return gmark_css_registry_find_property(registry, name, strlen(name));
}

/// Parse a property's initial value text into a set; NULL (OK) when it has none that parses. A limit of the registry's match options is the caller's to hear of: a value left
/// out for it would be a context that computes wrong styles without saying so.
static GMARK_CSS_Status parse_initial(const GMARK_CSS_Compute_Context * cc, GMARK_CSS_Property_Id id, const char * text, size_t length,
    GMARK_CSS_Value_Set ** out) {
  *out = NULL;
  GMARK_CSS_Property_Info info;
  if (!text || !gmark_css_registry_property_info(cc->registry, id, &info)) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &cc->alloc;
  GMARK_CSS_Property_Value pv;
  memset(&pv, 0, sizeof pv);
  GMARK_CSS_Status st = gmark_css_parse_property_text(cc->registry, info.name, info.name_length, text, length, &po, &pv);
  if (st == GMARK_CSS_OK && pv.outcome == GMARK_CSS_PROP_RESULT_VALID) {
    *out = pv.set;
    pv.set = NULL;
  }
  gmark_css_property_value_free(&pv);
  /* GMARK_CSS_E_UNSUPPORTED: a property whose grammar the pin leaves open */
  return st == GMARK_CSS_E_UNSUPPORTED ? GMARK_CSS_OK : st;
}

/// Name the property a context could not be made for.
static void result_name_property(GMARK_CSS_Compute_Result * result, GMARK_CSS_Property_Id id, const css_pmeta * m, const char * detail) {
  if (!result) {
    return;
  }
  result->property = id;
  const size_t n = m->name_length < sizeof result->name - 1 ? m->name_length : sizeof result->name - 1;
  memcpy(result->name, m->name, n);
  result->name[n] = '\0';
  result->detail = detail;
}

/// Whether a longhand's grammar was left uncompiled by a limit of the registry (a gap of the pin, a text that is no definition, is GMARK_CSS_E_GRAMMAR and is tolerated). The
/// context cannot hold the initial value of such a property, so it is not made: `*limit` is the status of the limit, GMARK_CSS_OK when the grammar is as good as it can be.
static GMARK_CSS_Status longhand_limit(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id id, GMARK_CSS_Status * limit) {
  GMARK_CSS_Grammar_State state = GMARK_CSS_GRAMMAR_NOT_COMPILED;
  GMARK_CSS_Grammar_Result grammar;
  memset(&grammar, 0, sizeof grammar);
  *limit = GMARK_CSS_OK;
  const GMARK_CSS_Status st = gmark_css_registry_property_state(registry, id, &state, &grammar);
  if (st == GMARK_CSS_OK && state == GMARK_CSS_GRAMMAR_FAILED && grammar.status != GMARK_CSS_E_GRAMMAR) {
    *limit = grammar.status;
  }
  return st;
}

static void state_init(css_state * st, const GMARK_CSS_Compute_Context * cc, GMARK_CSS_Compute_Result * res) {
  memset(st, 0, sizeof *st);
  st->cc = cc;
  st->env = &cc->env;
  st->res = res;
  st->status = GMARK_CSS_OK;
}

static GMARK_CSS_Status run_pipeline(css_state * st);

/// Whether two computed values are the same (by their serialization).
static bool same_value(const GMARK_CSS_Value_Set * a, const GMARK_CSS_Value_Set * b) {
  if (a == b) {
    return true;
  }
  if (!a || !b) {
    return false;
  }
  const GMARK_CSS_Value * ra = gmark_css_value_set_root(a);
  const GMARK_CSS_Value * rb = gmark_css_value_set_root(b);
  if (!ra || !rb) {
    return ra == rb;
  }
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  char *sa = NULL, *sb = NULL;
  size_t la = 0, lb = 0;
  if (gmark_css_serialize_value_buffer(ra, &so, &sa, &la) != GMARK_CSS_OK) {
    return false;
  }
  if (gmark_css_serialize_value_buffer(rb, &so, &sb, &lb) != GMARK_CSS_OK) {
    gmark_css_serialize_buffer_free(NULL, sa);
    return false;
  }
  const bool same = la == lb && memcmp(sa, sb, la) == 0;
  gmark_css_serialize_buffer_free(NULL, sa);
  gmark_css_serialize_buffer_free(NULL, sb);
  return same;
}

/// Compute a probe style (no declarations) in `env` under a parent; the context is `building`.
static GMARK_CSS_Status probe_style(GMARK_CSS_Compute_Context * cc, const GMARK_CSS_Environment * env, const GMARK_CSS_Computed_Style * parent,
    int force_scheme, GMARK_CSS_Computed_Style ** out) {
  css_state st;
  state_init(&st, cc, NULL);
  st.env = env;
  st.parent = parent;
  st.probing = true;
  st.force_scheme = force_scheme;
  GMARK_CSS_Computed_Style * style = style_new(cc);
  if (!style) {
    return GMARK_CSS_E_OOM;
  }
  st.style = style;
  st.done = gmark_allocator_calloc(&cc->alloc, cc->nprops ? cc->nprops : 1, 1);
  st.busy = gmark_allocator_calloc(&cc->alloc, cc->nprops ? cc->nprops : 1, 1);
  st.own = gmark_allocator_calloc(&cc->alloc, cc->nprops ? cc->nprops : 1, sizeof *st.own);
  if (!st.done || !st.busy || !st.own) {
    gmark_allocator_free(&cc->alloc, st.done);
    gmark_allocator_free(&cc->alloc, st.busy);
    gmark_allocator_free(&cc->alloc, st.own);
    gmark_css_computed_free(style);
    return GMARK_CSS_E_OOM;
  }
  /* text a computation writes is read again by it, and is never shown: every number keeps its digits */
  css_exact_numbers_enter();
  GMARK_CSS_Status status = run_pipeline(&st);
  css_exact_numbers_leave();
  css_sub_free(st.sub);
  gmark_allocator_free(&cc->alloc, st.done);
  gmark_allocator_free(&cc->alloc, st.busy);
  gmark_allocator_free(&cc->alloc, st.own);
  if (status != GMARK_CSS_OK) {
    gmark_css_computed_free(style);
    return status;
  }
  *out = style;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_compute_context_new(const GMARK_CSS_Registry * registry, const GMARK_CSS_Environment * env,
    const GMARK_CSS_Compute_Options * options, GMARK_CSS_Compute_Context ** out, GMARK_CSS_Compute_Result * result) {
  result_clear(result);
  if (!registry || !out) {
    return result_done(result, GMARK_CSS_E_INVALID);
  }
  GMARK_CSS_Environment e = gmark_css_environment_default();
  if (env) {
    const char * detail = NULL;
    GMARK_CSS_Status chk = gmark_css_environment_check(env, &detail);
    if (chk != GMARK_CSS_OK) {
      if (result) {
        result->detail = detail;
      }
      return result_done(result, chk);
    }
    memcpy(&e, env, env->size < sizeof e ? env->size : sizeof e);
    e.size = sizeof e;
  }
  GMARK_CSS_Compute_Options o = options ? *options : gmark_css_compute_options_default();
  if (o.max_element_depth == 0) {
    o.max_element_depth = DEFAULT_MAX_ELEMENTS;
  }
  if (o.max_element_depth > LIMIT_MAX_ELEMENTS) {
    o.max_element_depth = LIMIT_MAX_ELEMENTS;
  }
  if (o.max_list_items == 0) {
    o.max_list_items = DEFAULT_MAX_LIST;
  }
  if (o.max_list_items > LIMIT_MAX_LIST) {
    o.max_list_items = LIMIT_MAX_LIST;
  }
  if (o.max_value_nodes == 0) {
    o.max_value_nodes = DEFAULT_MAX_NODES;
  }
  if (o.max_value_nodes > LIMIT_MAX_NODES) {
    o.max_value_nodes = LIMIT_MAX_NODES;
  }
  const GMARK_Allocator * al = (options && options->allocator) ? options->allocator : css_registry_allocator(registry);
  GMARK_Allocator alloc = *al;
  o.allocator = NULL;

  const size_t ngen = gmark_css_registry_generated_property_count();
  bool names_ok = true;
  if (ngen != gmark_css_tbl_compute_count || fnv_names(registry, ngen, &names_ok) != gmark_css_tbl_compute_names_hash || !names_ok) {
    if (result) {
      result->detail = "the generated computed-value table is not the one of the registry's properties (run tools/css/gen-compute-tables.py)";
    }
    return result_done(result, GMARK_CSS_E_INTERNAL);
  }

  GMARK_CSS_Compute_Context * cc = gmark_allocator_calloc(&alloc, 1, sizeof *cc);
  if (!cc) {
    return result_done(result, GMARK_CSS_E_OOM);
  }
  gcu_atomic_int_init(&cc->refs, 1);
  cc->registry = registry;
  cc->alloc = alloc;
  cc->options = o;
  if (cc->options.custom_hash_seed == 0) {
    /* no clock and no process state are read: the addresses of this allocation, the stack and the registry (randomized by the system) are the seed */
    uint64_t seed = (uint64_t)(uintptr_t)cc * 0x9E3779B97F4A7C15ULL;
    seed ^= ((uint64_t)(uintptr_t)&o + (uint64_t)(uintptr_t)registry) * 0xC2B2AE3D27D4EB4FULL;
    seed ^= seed >> 29;
    cc->options.custom_hash_seed = seed ? seed : 0x5851F42D4C957F2DULL;
  }
  cc->env = e;
  if (options && options->elements) {
    memset(&cc->iface, 0, sizeof cc->iface);
    memcpy(&cc->iface, options->elements, options->elements->size < sizeof cc->iface ? options->elements->size : sizeof cc->iface);
    cc->iface.size = options->elements->size < sizeof cc->iface ? options->elements->size : sizeof cc->iface;
    cc->has_iface = true;
  }
  cc->options.elements = NULL;
  cc->sub = cc->options.substitute;
  cc->rules = css_at_property_set_retain(cc->options.property_rules);   /* the registrations are read through the styles too */
  cc->functions = cc->options.function_rules;
  if (GCU_MUTEX_CREATE(cc->syntax_lock) != 0) {
    gmark_css_compute_context_free(cc);
    return result_done(result, GMARK_CSS_E_INVALID);
  }
  cc->syntax_lock_made = true;
  cc->nprops = gmark_css_registry_property_count(registry);
  cc->meta = gmark_allocator_calloc(&alloc, cc->nprops ? cc->nprops : 1, sizeof *cc->meta);
  cc->base_url = dup_str(&alloc, e.base_url);
  cc->language = dup_str(&alloc, e.language);
  cc->all_done = gmark_allocator_malloc(&alloc, cc->nprops ? cc->nprops : 1);
  if (cc->all_done) {
    memset(cc->all_done, 1, cc->nprops ? cc->nprops : 1);
  }
  if (!cc->meta || !cc->all_done || (e.base_url && !cc->base_url) || (e.language && !cc->language)) {
    gmark_css_compute_context_free(cc);
    return result_done(result, GMARK_CSS_E_OOM);
  }
  cc->env.base_url = cc->base_url;
  cc->env.language = cc->language;

  /* the table: one row of meta for each property */
  for (size_t i = 0; i < cc->nprops; i++) {
    css_pmeta * m = &cc->meta[i];
    const GMARK_CSS_Property_Id id = (GMARK_CSS_Property_Id)(i + 1);
    GMARK_CSS_Property_Info info;
    if (!gmark_css_registry_property_info(registry, id, &info)) {
      gmark_css_compute_context_free(cc);
      return result_done(result, GMARK_CSS_E_INTERNAL);
    }
    m->name = info.name;
    m->name_length = info.name_length;
    m->generated = (info.flags & GMARK_CSS_PROP_GENERATED) != 0;
    m->inherited = info.inherited == GMARK_CSS_INHERIT_YES;
    m->shorthand = (info.flags & GMARK_CSS_PROP_SHORTHAND) != 0;
    m->group = -1;
    m->alias_of = (info.flags & GMARK_CSS_PROP_ALIAS) ? gmark_css_registry_resolve_alias(registry, id) : 0;
    GMARK_CSS_Compute_Algorithm algo = GMARK_CSS_ALGO_NONE;
    bool partial = false;
    m->klass = (uint8_t)gmark_css_compute_class(registry, id, &algo, &partial);
    m->algo = (uint8_t)algo;
    m->flags = partial ? CSS_TBL_COMPUTE_PARTIAL : 0;
    if (m->shorthand || m->alias_of) {
      continue;
    }
    GMARK_CSS_Status limit = GMARK_CSS_OK;
    const GMARK_CSS_Status state_status = longhand_limit(registry, id, &limit);
    if (state_status != GMARK_CSS_OK || limit != GMARK_CSS_OK) {
      if (limit != GMARK_CSS_OK) {
        result_name_property(result, id, m, "the grammar of a longhand does not fit the grammar limits of the registry");
      }
      gmark_css_compute_context_free(cc);
      return result_done(result, state_status != GMARK_CSS_OK ? state_status : limit);
    }
  }
  for (size_t w = 0; w < sizeof well_known / sizeof *well_known; w++) {
    cc->pid[well_known[w].slot] = find_named(registry, well_known[w].name);
  }

  /* the logical groups */
  cc->groups = gmark_allocator_calloc(&alloc, 32, sizeof *cc->groups);
  if (!cc->groups) {
    gmark_css_compute_context_free(cc);
    return result_done(result, GMARK_CSS_E_OOM);
  }
  for (size_t i = 0; i < cc->nprops; i++) {
    GMARK_CSS_Property_Info info;
    gmark_css_registry_property_info(registry, (GMARK_CSS_Property_Id)(i + 1), &info);
    if (!info.logical_group) {
      continue;
    }
    size_t g = 0;
    for (; g < cc->ngroups; g++) {
      if (strcmp(cc->groups[g].name, info.logical_group) == 0) {
        break;
      }
    }
    if (g == cc->ngroups) {
      if (g == 32) {
        continue;
      }
      css_group * grp = &cc->groups[g];
      grp->name = info.logical_group;
      const size_t gl = strlen(info.logical_group);
      const size_t nm = gmark_css_registry_logical_group_size(info.logical_group, gl);
      css_lmember lm0;
      bool ok = nm > 0 && nm <= 8;
      for (size_t k = 0; ok && k < nm; k++) {
        const GMARK_CSS_Property_Id member = gmark_css_registry_logical_group_member(registry, info.logical_group, gl, k);
        GMARK_CSS_Property_Info mi;
        if (!member || !gmark_css_registry_property_info(registry, member, &mi) || !css_logical_describe(info.logical_group, mi.name, mi.name_length, &lm0)) {
          ok = false;
          break;
        }
        grp->kind = (GMARK_CSS_Logical_Kind)lm0.kind;
        grp->members[k] = member;
        grp->described[k] = lm0;
        if (!lm0.logical) {
          grp->physical[lm0.slot] = member;
        }
      }
      if (ok) {
        const size_t slots = grp->kind == GMARK_CSS_LOGICAL_AXES ? 2 : 4;
        for (size_t s = 0; s < slots; s++) {
          if (!grp->physical[s]) {
            ok = false;
          }
        }
      }
      if (!ok) {
        memset(grp, 0, sizeof *grp);
        grp->name = info.logical_group;
        grp->kind = GMARK_CSS_LOGICAL_NONE;
      }
      else {
        grp->nmembers = nm;
      }
      cc->ngroups++;
    }
    (void)g;
  }
  for (size_t g = 0; g < cc->ngroups; g++) {
    css_group * grp = &cc->groups[g];
    if (grp->kind == GMARK_CSS_LOGICAL_NONE) {
      continue;
    }
    for (size_t k = 0; k < grp->nmembers; k++) {
      const css_lmember lm = grp->described[k];
      css_pmeta * m = &cc->meta[grp->members[k] - 1];
      m->group = (int32_t)g;
      m->member_kind = lm.logical;
      m->member_slot = lm.slot;
    }
  }
  /* the order of computation: the table's, then every other property by id */
  cc->order = gmark_allocator_calloc(&alloc, cc->nprops ? cc->nprops : 1, sizeof *cc->order);
  if (!cc->order) {
    gmark_css_compute_context_free(cc);
    return result_done(result, GMARK_CSS_E_OOM);
  }
  unsigned char * seen = gmark_allocator_calloc(&alloc, cc->nprops ? cc->nprops : 1, 1);
  if (!seen) {
    gmark_css_compute_context_free(cc);
    return result_done(result, GMARK_CSS_E_OOM);
  }
  for (size_t k = 0; k < gmark_css_tbl_compute_order_count; k++) {
    const GMARK_CSS_Property_Id id = gmark_css_tbl_compute_order[k];
    if (id && id <= cc->nprops && !seen[id - 1]) {
      seen[id - 1] = 1;
      cc->order[cc->norder++] = id;
    }
  }
  cc->nfirst = cc->norder;
  for (size_t i = 0; i < cc->nprops; i++) {
    const css_pmeta * m = &cc->meta[i];
    if (!seen[i] && !m->shorthand && !m->alias_of && m->klass != GMARK_CSS_COMPUTE_SHORTHAND && m->klass != GMARK_CSS_COMPUTE_ALIAS &&
        m->klass != GMARK_CSS_COMPUTE_CUSTOM) {
      cc->order[cc->norder++] = (GMARK_CSS_Property_Id)(i + 1);
    }
  }
  gmark_allocator_free(&alloc, seen);
  if (!css_context_order_names(cc)) {
    gmark_css_compute_context_free(cc);
    return result_done(result, GMARK_CSS_E_OOM);
  }

  /* the initial values: parsed, then computed in a probe style of a root, then in two more: one in the other color scheme and one below it */
  for (size_t i = 0; i < cc->nprops; i++) {
    css_pmeta * m = &cc->meta[i];
    if (m->shorthand || m->alias_of || m->klass == GMARK_CSS_COMPUTE_CUSTOM) {
      continue;
    }
    GMARK_CSS_Property_Id gen = 0;
    const css_tbl_compute * row = css_compute_row(registry, (GMARK_CSS_Property_Id)(i + 1), &gen);
    const char * text = NULL;
    size_t tl = 0;
    if (row && row->initial_len) {
      text = gmark_css_tbl_compute_pool + row->initial_off;
      tl = row->initial_len;
    }
    else {
      GMARK_CSS_Property_Info info;
      gmark_css_registry_property_info(registry, (GMARK_CSS_Property_Id)(i + 1), &info);
      text = info.initial;
      tl = text ? strlen(text) : 0;
    }
    if (cc->pid[CSS_P_FONT_FAMILY] && i + 1 == cc->pid[CSS_P_FONT_FAMILY] && e.default_font_family) {
      text = e.default_font_family;
      tl = strlen(text);
    }
    GMARK_CSS_Status st = parse_initial(cc, (GMARK_CSS_Property_Id)(i + 1), text, tl, &m->initial_spec);
    if (st != GMARK_CSS_OK) {
      result_name_property(result, (GMARK_CSS_Property_Id)(i + 1), m, "an initial value could not be parsed under the match limits of the registry");
      gmark_css_compute_context_free(cc);
      return result_done(result, st);
    }
    m->initial_dependent = true;
    m->initial_unit = initial_has_element_unit(text, tl);
  }
  cc->building = true;
  GMARK_CSS_Computed_Style *base = NULL, *other = NULL, *child = NULL, *scheme_light = NULL, *scheme_dark = NULL, *zoomed = NULL;
  GMARK_CSS_Status st = probe_style(cc, &cc->env, NULL, 0, &base);
  GMARK_CSS_Environment perturbed = cc->env;
  /* the one thing an initial value can depend on that a probe of a root does not show: the color scheme (the system colors are the element's), which a
     context's environment cannot make constant per element; the viewport, the pixel ratio and the default font size are the context's own and the same
     for every style, so an initial value that depends on them is computed once */
  perturbed.color_scheme = cc->env.color_scheme == GMARK_CSS_SCHEME_LIGHT ? GMARK_CSS_SCHEME_DARK : GMARK_CSS_SCHEME_LIGHT;
  if (st == GMARK_CSS_OK) {
    st = probe_style(cc, &perturbed, NULL, 0, &other);
  }
  if (st == GMARK_CSS_OK) {
    st = probe_style(cc, &cc->env, base, 0, &child);
  }
  /* an element's own `color-scheme` also chooses the scheme, which the environment's preference does not show once `normal` is the user agent default */
  if (st == GMARK_CSS_OK) {
    st = probe_style(cc, &cc->env, NULL, 1, &scheme_light);
  }
  if (st == GMARK_CSS_OK) {
    st = probe_style(cc, &cc->env, NULL, 2, &scheme_dark);
  }
  /* the effective zoom (CSS Viewport 1) is the element's, not the context's: a width snapped as a border width is a whole number of the element's device pixels, which are its effective zoom
     times the pixel ratio (css_compute_algo.c, snap_border()). A child of a parent whose effective zoom is not 1 shows which initial values depend on it: those are computed for each
     style whose effective zoom is not 1 (css_pmeta::initial_zoom), and the shared one serves the others. The probe's device pixel is 64 computed px, larger than any initial width, so every
     initial value that is snapped differs at any pixel ratio (a probe near 1 missed `medium` at a ratio of 2, where 3px x 2 x 1.5 is a whole number). */
  if (st == GMARK_CSS_OK) {
    const double ratio = cc->env.device_pixel_ratio;
    base->effective_zoom = ratio >= DBL_MIN && ratio <= DBL_MAX / 64.0 ? 1.0 / (64.0 * ratio) : 1.0 / 64.0;
    st = probe_style(cc, &cc->env, base, 0, &zoomed);
    base->effective_zoom = 1.0;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_computed_free(base);
    gmark_css_computed_free(other);
    gmark_css_computed_free(child);
    gmark_css_computed_free(scheme_light);
    gmark_css_computed_free(scheme_dark);
    gmark_css_computed_free(zoomed);
    cc->building = false;
    gmark_css_compute_context_free(cc);
    if (result) {
      result->detail = "an initial value could not be computed";
    }
    return result_done(result, st == GMARK_CSS_E_UNSUPPORTED ? GMARK_CSS_E_INTERNAL : st);
  }
  bool group_member = false;
  for (size_t i = 0; i < cc->nprops; i++) {
    css_pmeta * m = &cc->meta[i];
    if (!base->vals[i]) {
      m->initial_dependent = false;
      continue;
    }
    const bool dependent = !same_value(base->vals[i], other->vals[i]) || !same_value(base->vals[i], child->vals[i]) ||
        !same_value(base->vals[i], scheme_light->vals[i]) || !same_value(base->vals[i], scheme_dark->vals[i]);
    /* Box Alignment 3: the initial value of justify-items is `legacy`, which computes to the inherited value when that includes `legacy`: it depends on the parent, which the probe
       of a child (whose parent holds no legacy value) cannot show */
    const GMARK_CSS_Value * spec = m->initial_spec ? gmark_css_value_set_root(m->initial_spec) : NULL;
    const bool legacy = css_val_is_keyword(spec, "legacy");
    /* Ruby 1: the initial `unicode-bidi` is `isolate` on a ruby box, which no probe is */
    m->initial_dependent = dependent || legacy || m->initial_unit || m->algo == GMARK_CSS_ALGO_BIDI;
    m->initial_zoom = !same_value(child->vals[i], zoomed->vals[i]);
    m->initial = gmark_css_value_set_retain(base->vals[i]);
    /* a value that is not the same under a parent as under none depends on the inheritance parent, which a style does not keep: it records the initial value it computed
       (record_parent_initial()) */
    if (legacy || !same_value(base->vals[i], child->vals[i])) {
      /* a member of a logical group is computed with the others of its slot, and the record is made where one property is computed */
      group_member = group_member || (m->group >= 0 && cc->groups[m->group].kind != GMARK_CSS_LOGICAL_NONE);
      m->parent_initial = (uint32_t)++cc->nparent_initial;
    }
  }
  /* the registered custom properties: the initial value of each is computed in the root's probe, being computationally independent */
  if (group_member) {
    st = GMARK_CSS_E_INTERNAL;
  }
  else {
    css_state rst;
    state_init(&rst, cc, NULL);
    rst.style = base;
    rst.probing = true;
    rst.done = gmark_allocator_malloc(&alloc, cc->nprops ? cc->nprops : 1);
    rst.busy = gmark_allocator_calloc(&alloc, cc->nprops ? cc->nprops : 1, 1);
    rst.own = gmark_allocator_calloc(&alloc, cc->nprops ? cc->nprops : 1, sizeof *rst.own);
    if (rst.done) {
      memset(rst.done, 1, cc->nprops ? cc->nprops : 1);
    }
    if (!rst.done || !rst.busy || !rst.own) {
      st = GMARK_CSS_E_OOM;
    }
    else {
      st = css_ctx_make_regs(cc, &rst);
    }
    gmark_allocator_free(&alloc, rst.done);
    gmark_allocator_free(&alloc, rst.busy);
    gmark_allocator_free(&alloc, rst.own);
  }
  gmark_css_computed_free(base);
  gmark_css_computed_free(other);
  gmark_css_computed_free(child);
  gmark_css_computed_free(scheme_light);
  gmark_css_computed_free(scheme_dark);
  gmark_css_computed_free(zoomed);
  cc->building = false;
  const char * failed_at = "the initial value of a registered custom property could not be computed";
  if (st == GMARK_CSS_OK && gmark_css_registry_find_property(registry, "content", 7)) {
    failed_at = "the value `none` of `content` could not be parsed";
    GMARK_CSS_Property_Options po;
    memset(&po, 0, sizeof po);
    po.allocator = &cc->alloc;
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    st = gmark_css_parse_property_text(registry, "content", 7, "none", 4, &po, &pv);
    if (st == GMARK_CSS_OK && pv.outcome == GMARK_CSS_PROP_RESULT_VALID && gmark_css_value_set_root(pv.set)) {
      cc->content_none = gmark_css_value_set_retain(pv.set);
    }
    else if (st == GMARK_CSS_OK) {
      st = GMARK_CSS_E_INTERNAL;
    }
    gmark_css_property_value_free(&pv);
  }
  if (st != GMARK_CSS_OK) {
    if (result) {
      result->detail = failed_at;
    }
    gmark_css_compute_context_free(cc);
    return result_done(result, st == GMARK_CSS_E_UNSUPPORTED ? GMARK_CSS_E_INTERNAL : st);
  }
  *out = cc;
  return result_done(result, GMARK_CSS_OK);
}


/* ---- one property -------------------------------------------------------------------------------- */

typedef enum { SRC_NONE = 0, SRC_ITEM, SRC_ALL } src_kind;

typedef struct {
  src_kind kind;
  size_t index;             ///< The item's index in the block.
} css_source;

/// Whether `all` applies to a property: every property but `direction`, `unicode-bidi` and the custom properties.
static bool all_applies(const css_state * st, GMARK_CSS_Property_Id id) {
  return id != st->cc->pid[CSS_P_DIRECTION] && id != st->cc->pid[CSS_P_UNICODE_BIDI] && id != st->cc->pid[CSS_P_CUSTOM];
}

/// The declaration that decides a property: the later of its own and of `all`.
static css_source pick_source(const css_state * st, GMARK_CSS_Property_Id id) {
  css_source s = {SRC_NONE, 0};
  const uint32_t own = st->own[id - 1];
  const uint32_t all = all_applies(st, id) ? st->all_pos : 0;
  if (own && own > all) {
    s.kind = SRC_ITEM;
    s.index = own - 1;
  }
  else if (all) {
    s.kind = SRC_ALL;
    s.index = all - 1;
  }
  return s;
}

/// The effective position of a member's declaration (0 for none), and whether it is `all`'s.
static uint32_t effective(const css_state * st, GMARK_CSS_Property_Id id, bool * from_all) {
  const css_source s = pick_source(st, id);
  *from_all = s.kind == SRC_ALL;
  return s.kind == SRC_NONE ? 0 : (uint32_t)s.index + 1;
}

static GMARK_CSS_Status invalid_at_computed_time(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out);
static GMARK_CSS_Status compute_value_of_class(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, bool declared,
    GMARK_CSS_Value_Set ** out) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  st->work++;
  switch ((GMARK_CSS_Compute_Class)m->klass) {
  case GMARK_CSS_COMPUTE_IDENTITY:
    /* the specified value: but a calculation of numbers is a number (z-index: calc(1.5) is 2) */
    return css_cv_by_type_ex(st, src, id, CV_MATH_NUMBERS_ONLY, out);
  case GMARK_CSS_COMPUTE_BY_TYPE:
    return css_cv_by_type(st, src, id, out);
  case GMARK_CSS_COMPUTE_ALGORITHM:
    return css_algo_compute(st, id, m, src, out);
  case GMARK_CSS_COMPUTE_UNIMPLEMENTED:
    if (declared) {
      return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, m->name, "the computed value of this property is not implemented");
    }
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  default:
    return css_st_fail(st, GMARK_CSS_E_INTERNAL, m->name, "a property that has no computed value of its own was computed");
  }
}

static GMARK_CSS_Status compute_value(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, bool declared, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Status status = compute_value_of_class(st, id, src, declared, out);
  if (st->range_invalid) {
    /* a calculation in a slot that rejects instead of clamping (CV_REJECT_RANGE) was out of its range: the declaration is invalid at computed-value time, as if it had been specified as
       `unset` (the value that was made is dropped; the inherited or initial value is computed after the flag is down) */
    st->range_invalid = false;
    if (status == GMARK_CSS_OK) {
      gmark_css_value_set_free(*out);
      *out = NULL;
      return declared ? invalid_at_computed_time(st, id, out) : css_st_fail(st, GMARK_CSS_E_INTERNAL, st->cc->meta[id - 1].name, "an initial value is out of its range");
    }
  }
  return status;
}

static GMARK_CSS_Status initial_value(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  *out = NULL;
  if (!st->cc->building && !m->initial_dependent && m->initial && !(m->initial_zoom && css_st_effective_zoom(st) != 1.0)) {
    *out = gmark_css_value_set_retain(m->initial);
    return GMARK_CSS_OK;
  }
  if (m->initial_spec) {
    return compute_value(st, id, m->initial_spec, false, out);
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_st_inherit(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out);

static GMARK_CSS_Status inherit_value(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out) {
  if (st->parent) {
    st->assumed |= css_style_assumed(st->parent, id);
    *out = gmark_css_value_set_retain(st->parent->vals[id - 1]);
    return GMARK_CSS_OK;
  }
  return initial_value(st, id, out);
}

GMARK_CSS_Status css_st_inherit(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out) {
  return inherit_value(st, id, out);
}

/* ---- what a box on a first formatted line inherits from ------------------------------------------------------ */

GMARK_CSS_Status css_computed_first_line_parent(const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * line, GMARK_CSS_Computed_Style ** out) {
  *out = NULL;
  const GMARK_CSS_Compute_Context * cc = parent->cc;
  GMARK_CSS_Computed_Style * s = style_new(cc);
  if (!s) {
    return GMARK_CSS_E_OOM;
  }
  s->element = parent->element;
  s->quirks = parent->quirks;
  s->flow = parent->flow;
  s->effective_zoom = parent->effective_zoom;
  s->item_container = parent->item_container;
  s->inlinifies_children = parent->inlinifies_children;
  s->box_writing_mode = parent->box_writing_mode;
  s->annotations_vertical = parent->annotations_vertical;
  s->legacy_clamp = parent->legacy_clamp;
  s->static_display = gmark_css_value_set_retain(parent->static_display);
  s->backdrop = parent->backdrop;
  s->content_initial_none = parent->content_initial_none;
  s->animation_context = parent->animation_context;
  s->root = parent->root;
  gmark_css_value_set_retain(s->root.family);
  gmark_css_value_set_retain(s->root.size_adjust);
  gmark_css_value_set_retain(s->root.line_height);
  s->custom = css_cmap_retain(parent->custom);
  s->custom_marked = parent->custom_marked;
  s->custom_absent_assumed = parent->custom_absent_assumed;
  s->regvals = css_regvals_retain(parent->regvals);
  for (size_t i = 0; i < s->npinit && i < parent->npinit; i++) {
    s->pinit[i] = gmark_css_value_set_retain(parent->pinit[i]);
  }
  for (size_t i = 0; i < s->n; i++) {
    const GMARK_CSS_Property_Id id = (GMARK_CSS_Property_Id)(i + 1);
    const bool of_line = cc->meta[i].inherited && id != cc->pid[CSS_P_WRITING_MODE] && id != cc->pid[CSS_P_DIRECTION] && id != cc->pid[CSS_P_TEXT_ORIENTATION];
    const GMARK_CSS_Computed_Style * from = of_line ? line : parent;
    s->vals[i] = gmark_css_value_set_retain(from->vals[i]);
    if (!css_style_set_assumed(s, id, css_style_assumed(from, id))) {
      gmark_css_computed_free(s);
      return GMARK_CSS_E_OOM;
    }
    if (from->decl_context && from->decl_context[i]) {
      if (!s->decl_context) {
        s->decl_context = gmark_allocator_calloc(&s->alloc, s->n, sizeof *s->decl_context);
        if (!s->decl_context) {
          gmark_css_computed_free(s);
          return GMARK_CSS_E_OOM;
        }
      }
      s->decl_context[i] = from->decl_context[i];
    }
  }
  s->used_color = gmark_css_value_set_retain(line->used_color);   /* of `color`, an inherited property */
  s->used_color_assumed = line->used_color_assumed;
  s->forced_adjusted = line->forced_adjusted;
  *out = s;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_computed_with_inherited(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Computed_Style * inherited, GMARK_CSS_Computed_Style ** out) {
  if (!style || !inherited || !out || style->cc != inherited->cc) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Computed_Style * made = NULL;
  const GMARK_CSS_Status st = css_computed_first_line_parent(style, inherited, &made);
  if (st == GMARK_CSS_OK) {
    *out = made;
  }
  return st;
}

/* ---- is a computed value its initial value ----------------------------------------------------------------- */

/// Whether two computed values are equal, by what they serialize to (the equality of same_value(), with a failure to serialize told apart from a difference).
static GMARK_CSS_Status sets_equal(const GMARK_CSS_Compute_Context * cc, const GMARK_CSS_Value_Set * a, const GMARK_CSS_Value_Set * b, bool * equal) {
  *equal = false;
  if (a == b) {
    *equal = true;
    return GMARK_CSS_OK;
  }
  if (!a || !b) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * ra = gmark_css_value_set_root(a);
  const GMARK_CSS_Value * rb = gmark_css_value_set_root(b);
  if (!ra || !rb) {
    *equal = ra == rb;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = &cc->alloc;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  char *sa = NULL, *sb = NULL;
  size_t la = 0, lb = 0;
  GMARK_CSS_Status status = gmark_css_serialize_value_buffer(ra, &so, &sa, &la);
  if (status == GMARK_CSS_OK) {
    status = gmark_css_serialize_value_buffer(rb, &so, &sb, &lb);
  }
  if (status == GMARK_CSS_OK) {
    *equal = la == lb && memcmp(sa, sb, la) == 0;
  }
  gmark_css_serialize_buffer_free(&so, sa);
  gmark_css_serialize_buffer_free(&so, sb);
  return status;
}

static GMARK_CSS_Property_Id physical_member_of_slot(const css_state * st, const css_group * g, size_t slot);

/// What the name of `id`, a member of the group `g`, says: read once when the context was made (css_group.described), so computing a member does not parse the names
/// of its group's members again.
static css_lmember member_described(const css_group * g, GMARK_CSS_Property_Id id) {
  for (size_t k = 0; k < g->nmembers; k++) {
    if (g->members[k] == id) {
      return g->described[k];
    }
  }
  css_lmember none;
  memset(&none, 0, sizeof none);
  return none;
}

/// The initial value of a property in the style `st` is reading: `initial_value()`, except for a member of a position-axis group (`background-position-inline`), whose slot has the
/// physical member's initial value when nothing is declared in it, said in the member's own words, as compute_group() makes it.
static GMARK_CSS_Status initial_in_context(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  if (m->group < 0 || m->algo != GMARK_CSS_ALGO_POSITION_AXIS || st->cc->groups[m->group].kind == GMARK_CSS_LOGICAL_NONE) {
    return initial_value(st, id, out);
  }
  const css_group * g = &st->cc->groups[m->group];
  const css_lmember ml = member_described(g, id);
  const GMARK_CSS_Property_Id physical = physical_member_of_slot(st, g, css_logical_slot_of(&ml, &st->style->flow));
  if (!physical || physical == id) {
    return initial_value(st, id, out);
  }
  GMARK_CSS_Value_Set * set = NULL;
  GMARK_CSS_Status status = initial_value(st, physical, &set);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  const css_lmember dl = member_described(g, physical);
  GMARK_CSS_Value_Set * mapped = NULL;
  if (set && dl.logical != ml.logical) {
    status = css_algo_axis_remap(st, set, dl.logical != 0, dl.desc == 0, ml.logical != 0, ml.desc == 0, &mapped);
  }
  if (status != GMARK_CSS_OK) {
    gmark_css_value_set_free(set);
    return status;
  }
  if (mapped) {
    gmark_css_value_set_free(set);
    *out = mapped;
  }
  else {
    *out = set;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_computed_is_initial_status(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property, bool * is_initial) {
  if (!style || !is_initial) {
    return GMARK_CSS_E_INVALID;
  }
  const size_t i = prop_index(style, property);
  if (i == (size_t)-1) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Compute_Context * cc = style->cc;
  const css_pmeta * m = &cc->meta[i];
  const GMARK_CSS_Property_Id id = (GMARK_CSS_Property_Id)(i + 1);
  if (m->shorthand || m->klass == GMARK_CSS_COMPUTE_CUSTOM) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Value_Set * current = style->vals[i];
  if (!current) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  /* the computed initial value in this style's context: the one the style recorded where it depends on the parent, the pseudo-element's `none` for `content`, the context's where
     it depends on nothing, and otherwise the specified initial value computed against this style (the font size, the writing mode, the color scheme: what `initial` would give) */
  /* the initial `position` of a box the top layer styles computes to `absolute` (force_top_layer_position()) */
  if (id == cc->pid[CSS_P_POSITION]) {
    const GMARK_CSS_Property_Id overlay = cc->pid[CSS_P_OVERLAY];
    if (style->backdrop || (overlay && css_val_is_keyword(gmark_css_value_set_root(style->vals[overlay - 1]), "auto"))) {
      *is_initial = css_val_is_keyword(gmark_css_value_set_root(current), "absolute");
      return GMARK_CSS_OK;
    }
  }
  const GMARK_CSS_Value_Set * initial = NULL;
  GMARK_CSS_Value_Set * made = NULL;
  /* the members of a position-axis group say the slot's initial value in their own words, which depend on the flow that the probes of the context do not vary */
  const bool axis_member = m->group >= 0 && m->algo == GMARK_CSS_ALGO_POSITION_AXIS && cc->groups[m->group].kind != GMARK_CSS_LOGICAL_NONE;
  if (m->parent_initial) {
    initial = m->parent_initial <= style->npinit ? style->pinit[m->parent_initial - 1] : NULL;
  }
  else if (id == cc->pid[CSS_P_CONTENT] && style->content_initial_none && cc->content_none) {
    initial = cc->content_none;
  }
  else if (!m->initial_dependent && !axis_member && !(m->initial_zoom && style->effective_zoom != 1.0)) {
    initial = m->initial;
  }
  else if (m->initial_spec) {
    css_state st;
    state_init(&st, cc, NULL);
    /* the style is finished and is read, never written: the algorithms are told so, and every property of it is there to be read */
    st.style = (GMARK_CSS_Computed_Style *)style;
    st.done = cc->all_done;
    st.read_only = true;
    st.element = style->element;
    st.iface = cc->has_iface ? &cc->iface : NULL;
    st.current = id;
    const GMARK_CSS_Status status = initial_in_context(&st, id, &made);
    if (status != GMARK_CSS_OK) {
      gmark_css_value_set_free(made);
      return status == GMARK_CSS_E_UNSUPPORTED || status == GMARK_CSS_E_INVALID ? GMARK_CSS_E_INTERNAL : status;
    }
    initial = made;
  }
  if (!initial) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  bool equal = false;
  const GMARK_CSS_Status status = sets_equal(cc, current, initial, &equal);
  gmark_css_value_set_free(made);
  if (status == GMARK_CSS_OK) {
    *is_initial = equal;
  }
  return status;
}

/// The state of one more value computed against a finished style: the style is read, never written, and every property of it is done.
static void state_of_finished(css_state * st, const GMARK_CSS_Computed_Style * style, GMARK_CSS_Element_Handle element, bool of_pseudo, GMARK_CSS_Compute_Result * result) {
  const GMARK_CSS_Compute_Context * cc = style->cc;
  state_init(st, cc, result);
  st->style = (GMARK_CSS_Computed_Style *)style;
  st->done = cc->all_done;
  st->read_only = true;
  st->element = element;
  st->iface = cc->has_iface ? &cc->iface : NULL;
  st->quirks = style->quirks;
  st->pseudo = of_pseudo;
  st->of_pseudo = of_pseudo;
}

GMARK_CSS_Status css_computed_value_of(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Element_Handle element, bool of_pseudo, GMARK_CSS_Property_Id property, const GMARK_CSS_Value_Set * src,
    GMARK_CSS_Value_Set ** out, GMARK_CSS_Compute_Result * result) {
  *out = NULL;
  result_clear(result);
  if (property == 0 || property > style->cc->nprops || !src) {
    return result_done(result, GMARK_CSS_E_INVALID);
  }
  css_state st;
  state_of_finished(&st, style, element, of_pseudo, result);
  st.current = property;
  const css_cq_subject was = css_cq_subject_set((css_cq_subject){element, of_pseudo});
  GMARK_CSS_Value_Set * made = NULL;
  css_exact_numbers_enter();   /* as in compute_style_with() */
  const GMARK_CSS_Status status = compute_value(&st, property, src, true, &made);
  css_exact_numbers_leave();
  css_cq_subject_set(was);
  css_sub_free(st.sub);
  if (status != GMARK_CSS_OK) {
    gmark_css_value_set_free(made);
    return result_done(result, st.status != GMARK_CSS_OK ? st.status : status);
  }
  *out = made;
  return result_done(result, GMARK_CSS_OK);
}

void css_computed_color_environment(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Element_Handle element, bool of_pseudo, css_state * state, css_color_ctx * cx) {
  state_of_finished(state, style, element, of_pseudo, NULL);
  css_st_color_environment(state, cx);
}

GMARK_CSS_Status css_computed_typed_text(const GMARK_CSS_Computed_Style * style, const char * syntax, size_t syntax_length, const char * text, size_t length, const GMARK_Allocator * alloc,
    char ** out, size_t * out_length, bool * matched) {
  *out = NULL;
  *out_length = 0;
  *matched = false;
  css_state st;
  state_of_finished(&st, style, style->element, false, NULL);
  const css_cq_subject was = css_cq_subject_set((css_cq_subject){style->element, false});
  css_rope * rope = NULL;
  css_exact_numbers_enter();   /* as in compute_style_with() */
  GMARK_CSS_Status status = css_sub_typed_value(&st, syntax, syntax_length, text, length, &rope);
  css_exact_numbers_leave();
  css_cq_subject_set(was);
  if (status == GMARK_CSS_E_GRAMMAR) {
    return GMARK_CSS_OK;
  }
  if (status != GMARK_CSS_OK || !rope) {
    return status;
  }
  size_t work = 0;
  status = css_rope_flatten_exact(alloc, rope, SIZE_MAX / 2, out, out_length, &work);
  css_rope_release(rope);
  const GMARK_CSS_String made = {*out, *out_length};
  if (status == GMARK_CSS_OK && css_ascii_ieq(&made, "currentcolor") && style->used_color) {
    GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
    GMARK_Allocator a = *alloc;
    so.allocator = alloc;
    so.numbers = GMARK_CSS_NUMBERS_EXACT;
    gmark_allocator_free(&a, *out);
    *out = NULL;
    status = gmark_css_serialize_value_buffer(gmark_css_value_set_root(style->used_color), &so, out, out_length);
  }
  *matched = status == GMARK_CSS_OK;
  return status;
}

GMARK_CSS_Status css_computed_range_operand(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Element_Handle element, bool of_pseudo, uint32_t decl_context, uint32_t element_context,
    const char * text, size_t length, css_range_operand * op, bool * ok, uint16_t * assumed) {
  css_state st;
  state_init(&st, style->cc, NULL);
  st.style = (GMARK_CSS_Computed_Style *)style; /* finished: read, never written */
  st.done = style->cc->all_done;
  st.read_only = true;
  st.element = element;
  st.iface = style->cc->has_iface ? &style->cc->iface : NULL;
  st.quirks = style->quirks;
  st.pseudo = of_pseudo;
  st.of_pseudo = of_pseudo;
  st.decl_context = decl_context;
  st.element_context = element_context;
  /* a `cq*` unit is read from the container's own query container (for a pseudo-element, its element too), as it is in a declaration of the container */
  const css_cq_subject was = css_cq_subject_set((css_cq_subject){element, of_pseudo});
  /* the one querying is the container, not the pseudo-element a style is being made of */
  const css_cq_style_pseudo outer = css_cq_style_pseudo_set((css_cq_style_pseudo){NULL, NULL});
  css_exact_numbers_enter();   /* as in compute_style_with() */
  const GMARK_CSS_Status status = css_sub_range_value(&st, text, length, op, ok);
  css_exact_numbers_leave();
  css_cq_style_pseudo_set(outer);
  css_cq_subject_set(was);
  *assumed |= st.assumed;
  return status;
}

bool gmark_css_computed_is_initial(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property) {
  bool initial = false;
  return gmark_css_computed_is_initial_status(style, property, &initial) == GMARK_CSS_OK && initial;
}

/// A declared `inherit`. The adjustments that `display`, `float` and `unicode-bidi` make for the element's own box (blockification and inlinification; `float: none` under an absolutely
/// positioned box; the bidi isolation of a ruby box) are made to an inherited value as to any other.
static GMARK_CSS_Status declared_inherit(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out) {
  if (!st->parent || (id != st->cc->pid[CSS_P_DISPLAY] && id != st->cc->pid[CSS_P_FLOAT] && id != st->cc->pid[CSS_P_UNICODE_BIDI])) {
    return inherit_value(st, id, out);
  }
  st->assumed |= css_style_assumed(st->parent, id);
  return compute_value(st, id, st->parent->vals[id - 1], true, out);
}

static GMARK_CSS_Status from_wide(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Wide_Keyword wide, GMARK_CSS_Value_Set ** out) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  switch (wide) {
  case GMARK_CSS_WIDE_INITIAL:
    return initial_value(st, id, out);
  case GMARK_CSS_WIDE_INHERIT:
    return declared_inherit(st, id, out);
  case GMARK_CSS_WIDE_UNSET:
    return m->inherited ? inherit_value(st, id, out) : initial_value(st, id, out);
  default:
    return css_st_fail(st, GMARK_CSS_E_INVALID, m->name, "revert and revert-layer are the cascade's: they are resolved before a style is computed");
  }
}

/* ---- values with a substitution function in them ----------------------------------------------------------------- */

/// Invalid at computed-value time: "the property's inherited value or its initial value depending on whether the property is inherited or not, respectively, as
/// if the property's value had been specified as the unset keyword" (Values 5, Appendix A, "Invalid Substitution").
static GMARK_CSS_Status invalid_at_computed_time(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out) {
  return st->cc->meta[id - 1].inherited ? inherit_value(st, id, out) : initial_value(st, id, out);
}

/// Whether a parsed value holds a URL (or a function that takes one) made from an attr() ("Using an attr()-tainted value as or in a <url> makes a declaration
/// invalid at computed-value time ... as are functions that contain an attr()-tainted value"). `taint` are the tainted ranges of the text the value was read from.
static GMARK_CSS_Status tainted_url(css_state * st, const GMARK_CSS_Value * root, const css_range * taint, size_t ntaint, bool * found) {
  *found = false;
  if (!root || !ntaint) {
    return GMARK_CSS_OK;
  }
  typedef struct {
    const GMARK_CSS_Value * v;
    size_t n, i;
  } fr;
  GMARK_Allocator a = st->cc->alloc;
  size_t cap = 16, len = 0;
  fr * stack = gmark_allocator_malloc(&a, cap * sizeof *stack);
  if (!stack) {
    return GMARK_CSS_E_OOM;
  }
  stack[len++] = (fr){root, 1, 0};
  while (len && !*found) {
    fr * f = &stack[len - 1];
    if (f->i >= f->n) {
      len--;
      continue;
    }
    const GMARK_CSS_Value * v = &f->v[f->i++];
    bool overlaps_self = false;
    for (size_t k = 0; k < ntaint; k++) {
      overlaps_self = overlaps_self || (v->span.offset < taint[k].end && v->span.end > taint[k].begin);
    }
    if (v->kind == GMARK_CSS_VAL_URL && overlaps_self) {
      *found = true;
    }
    if (v->kind == GMARK_CSS_VAL_FUNCTION && v->text.data && overlaps_self) {
      /* a function that takes a URL: what is tainted among its arguments, a string or a url or a function that builds one (not a color, a number ...), is the URL
         made of it ("functions that contain an attr()-tainted value are tainted") */
      static const char * const names[] = {"url", "src", "image", "image-set", "-webkit-image-set", "cross-fade", "-webkit-cross-fade", "element", "paint", "filter"};
      bool takes_url = false;
      const GMARK_CSS_String fname = {v->text.data, v->text.length};
      for (size_t k = 0; k < sizeof names / sizeof names[0]; k++) {
        takes_url = takes_url || css_ascii_ieq(&fname, names[k]);
      }
      if (!takes_url) {
        /* the text of a function value may be written `name(`: compare up to the parenthesis */
        size_t nl = 0;
        while (nl < v->text.length && v->text.data[nl] != '(') {
          nl++;
        }
        const GMARK_CSS_String head = {v->text.data, nl};
        for (size_t k = 0; k < sizeof names / sizeof names[0]; k++) {
          takes_url = takes_url || css_ascii_ieq(&head, names[k]);
        }
      }
      /* the arguments, looking through the lists that group them: every one of them, however many (a list of options has no bound) */
      size_t wcap = 32, nwork = 0;
      const GMARK_CSS_Value ** work = takes_url ? gmark_allocator_malloc(&a, wcap * sizeof *work) : NULL;
      if (takes_url && !work) {
        gmark_allocator_free(&a, stack);
        return GMARK_CSS_E_OOM;
      }
      for (size_t c = 0; takes_url && c < v->child_count; c++) {
        if (nwork == wcap) {
          const GMARK_CSS_Value ** g = gmark_allocator_realloc(&a, work, wcap * 2 * sizeof *g);
          if (!g) {
            gmark_allocator_free(&a, work);
            gmark_allocator_free(&a, stack);
            return GMARK_CSS_E_OOM;
          }
          work = g;
          wcap *= 2;
        }
        work[nwork++] = &v->children[c];
      }
      while (nwork && !*found) {
        const GMARK_CSS_Value * arg = work[--nwork];
        if (arg->kind == GMARK_CSS_VAL_LIST) {
          for (size_t c = 0; c < arg->child_count; c++) {
            if (nwork == wcap) {
              const GMARK_CSS_Value ** g = gmark_allocator_realloc(&a, work, wcap * 2 * sizeof *g);
              if (!g) {
                gmark_allocator_free(&a, work);
                gmark_allocator_free(&a, stack);
                return GMARK_CSS_E_OOM;
              }
              work = g;
              wcap *= 2;
            }
            work[nwork++] = &arg->children[c];
          }
          continue;
        }
        if (arg->kind != GMARK_CSS_VAL_STRING && arg->kind != GMARK_CSS_VAL_URL && arg->kind != GMARK_CSS_VAL_FUNCTION && arg->kind != GMARK_CSS_VAL_PENDING &&
            arg->kind != GMARK_CSS_VAL_UNPARSED && arg->kind != GMARK_CSS_VAL_TOKEN) {
          continue;
        }
        for (size_t k = 0; k < ntaint; k++) {
          if (arg->span.offset < taint[k].end && arg->span.end > taint[k].begin) {
            *found = true;
          }
        }
      }
      gmark_allocator_free(&a, work);
    }
    if (v->child_count && !*found) {
      if (len == cap) {
        fr * g = gmark_allocator_realloc(&a, stack, cap * 2 * sizeof *g);
        if (!g) {
          gmark_allocator_free(&a, stack);
          return GMARK_CSS_E_OOM;
        }
        stack = g;
        cap *= 2;
      }
      stack[len++] = (fr){v->children, v->child_count, 0};
    }
  }
  gmark_allocator_free(&a, stack);
  return GMARK_CSS_OK;
}

void css_roll_set_free(const GMARK_Allocator * alloc, css_roll_set * set) {
  if (!set) {
    return;
  }
  GMARK_Allocator a = *alloc;
  for (size_t i = 0; i < set->n; i++) {
    gmark_allocator_free(&a, set->v[i].name);
  }
  gmark_allocator_free(&a, set->v);
  memset(set, 0, sizeof *set);
}

bool css_st_roll(css_state * st, GMARK_CSS_Property_Id property, const char * name, size_t name_length, GMARK_CSS_Wide_Keyword kind) {
  css_roll_set * set = st->roll;
  if (!set) {
    return true;
  }
  for (size_t i = 0; i < set->n; i++) {
    const css_roll_request * r = &set->v[i];
    if (r->property == property && r->name_length == name_length && (name_length == 0 || memcmp(r->name, name, name_length) == 0)) {
      return true;   /* asked for already: one candidate is replaced once */
    }
  }
  GMARK_Allocator a = st->cc->alloc;
  if (set->n == set->cap) {
    const size_t cap = set->cap ? set->cap * 2 : 4;
    css_roll_request * grown = gmark_allocator_realloc(&a, set->v, cap * sizeof *grown);
    if (!grown) {
      css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
      return false;
    }
    set->v = grown;
    set->cap = cap;
  }
  char * copy = NULL;
  if (name_length) {
    copy = gmark_allocator_malloc(&a, name_length);
    if (!copy) {
      css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
      return false;
    }
    memcpy(copy, name, name_length);
  }
  set->v[set->n++] = (css_roll_request){property, copy, name_length, kind};
  return true;
}

/// A parsed value, applied to the property: a typed value is computed as any is; a CSS-wide keyword is "determined as if that keyword were its specified value all
/// along"; anything else is invalid at computed-value time. (`revert` and its kin cannot be resolved here, the cascade being over: they are taken as `unset`.)
static GMARK_CSS_Status apply_parsed(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Property_Outcome outcome, GMARK_CSS_Wide_Keyword wide,
    const GMARK_CSS_Value_Set * set, GMARK_CSS_Value_Set ** out) {
  switch (outcome) {
  case GMARK_CSS_PROP_RESULT_VALID:
    return compute_value(st, id, set, true, out);
  case GMARK_CSS_PROP_RESULT_WIDE:
    if (wide == GMARK_CSS_WIDE_INITIAL || wide == GMARK_CSS_WIDE_INHERIT || wide == GMARK_CSS_WIDE_UNSET) {
      return from_wide(st, id, wide, out);
    }
    if ((wide == GMARK_CSS_WIDE_REVERT || wide == GMARK_CSS_WIDE_REVERT_LAYER || wide == GMARK_CSS_WIDE_REVERT_RULE) && !css_st_roll(st, id, NULL, 0, wide)) {
      return st->status;
    }
    return invalid_at_computed_time(st, id, out);
  default:
    return invalid_at_computed_time(st, id, out);
  }
}

/// Replace the functions of a text, and read what is left as the value of `name` (a property, or a shorthand's name). `*done` is false when the value is the
/// guaranteed-invalid value or does not parse (it is invalid at computed-value time).
static GMARK_CSS_Status substitute_and_parse_text(css_state * st, const char * name, size_t name_length, const char * input, size_t input_length,
    GMARK_CSS_Property_Value * pv, bool * done) {
  *done = false;
  memset(pv, 0, sizeof *pv);
  css_sub * sub = st->sub;
  if (!sub) {
    return css_st_fail(st, GMARK_CSS_E_INTERNAL, name, "a value with a substitution function in it was reached with no substitution state");
  }
  css_rope * rope = NULL;
  GMARK_CSS_Status status = css_sub_substitute_text(sub, name, name_length, input, input_length, &rope);
  if (status != GMARK_CSS_OK) {
    return status == GMARK_CSS_E_OOM || status == GMARK_CSS_E_UNSUPPORTED || status == GMARK_CSS_E_LIMIT_DEPTH ? status : css_st_fail(st, status, name, NULL);
  }
  if (!rope) {
    return GMARK_CSS_OK;
  }
  char * text = NULL;
  size_t length = 0;
  css_range * taint = NULL;
  size_t ntaint = 0;
  status = css_sub_flatten(sub, rope, &text, &length, &taint, &ntaint);
  css_rope_release(rope);
  if (status != GMARK_CSS_OK) {
    return css_st_fail(st, status, name, NULL);
  }
  if (!text) {
    return GMARK_CSS_OK; /* too long */
  }
  GMARK_Allocator a = st->cc->alloc;
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &a;
  status = gmark_css_parse_property_text(st->cc->registry, name, name_length, text, length, &po, pv);
  if (status == GMARK_CSS_OK && pv->outcome == GMARK_CSS_PROP_RESULT_VALID && ntaint) {
    bool bad = false;
    status = tainted_url(st, gmark_css_value_set_root(pv->set), taint, ntaint, &bad);
    if (status == GMARK_CSS_OK && bad) {
      gmark_css_property_value_free(pv);
      pv->outcome = GMARK_CSS_PROP_RESULT_INVALID;
    }
  }
  gmark_allocator_free(&a, text);
  gmark_allocator_free(&a, taint);
  if (status != GMARK_CSS_OK) {
    gmark_css_property_value_free(pv);
    return status == GMARK_CSS_E_OOM ? status : css_st_fail(st, status, name, "a value could not be read once its functions were replaced");
  }
  *done = pv->outcome == GMARK_CSS_PROP_RESULT_VALID || pv->outcome == GMARK_CSS_PROP_RESULT_WIDE;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status substitute_and_parse(css_state * st, const char * name, size_t name_length, const GMARK_CSS_Value_Set * pending, GMARK_CSS_Property_Value * pv,
    bool * done) {
  const GMARK_CSS_Value * root = gmark_css_value_set_root(pending);
  return substitute_and_parse_text(st, name, name_length, root && root->text.data ? root->text.data : "", root && root->text.data ? root->text.length : 0, pv, done);
}

static css_short_result * shorthand_lookup(css_state * st, size_t declaration) {
  for (size_t i = 0; i < st->nshort; i++) {
    if (st->shorts[i].declaration == declaration) {
      return &st->shorts[i];
    }
  }
  return NULL;
}

/// "To determine the computed value of cycle(), first evaluate each argument as if it were the sole value of the property ... called Cn. Then, compare the property's
/// inherited value with each Cn. For the earliest Cn that matches the inherited value, the computed value of cycle() is Cn+1. If the match was the last argument in the
/// list, or there was no match, the computed value of cycle() is the computed value that the first argument represents." `cands` are the Cn; `*out` is one, retained.
static GMARK_CSS_Status cycle_pick(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set * const * cands, size_t n, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * inherited = NULL;
  GMARK_CSS_Status status = inherit_value(st, id, &inherited);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  size_t pick = 0;
  for (size_t k = 0; k < n; k++) {
    st->work++;
    if (same_value(cands[k], inherited)) {
      pick = k + 1 < n ? k + 1 : 0;
      break;
    }
  }
  gmark_css_value_set_free(inherited);
  *out = gmark_css_value_set_retain(cands[pick]);
  return GMARK_CSS_OK;
}

/// The value of `cycle()` on a longhand: each argument is the whole value of the property.
static GMARK_CSS_Status compute_cycle_longhand(css_state * st, GMARK_CSS_Property_Id id, const css_cycle_arg * args, size_t n, GMARK_CSS_Value_Set ** out) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  GMARK_Allocator a = st->cc->alloc;
  GMARK_CSS_Value_Set ** cands = gmark_allocator_calloc(&a, n, sizeof *cands);
  if (!cands) {
    return css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
  }
  GMARK_CSS_Status status = GMARK_CSS_OK;
  bool all = true;
  for (size_t k = 0; k < n && status == GMARK_CSS_OK && all; k++) {
    GMARK_CSS_Property_Value pv;
    bool done = false;
    status = substitute_and_parse_text(st, m->name, m->name_length, args[k].text, args[k].length, &pv, &done);
    if (status != GMARK_CSS_OK) {
      break;
    }
    if (!done || pv.outcome != GMARK_CSS_PROP_RESULT_VALID) {
      all = false; /* an argument that is no value of the property makes the declaration invalid */
    }
    else {
      status = compute_value(st, id, pv.set, true, &cands[k]);
    }
    gmark_css_property_value_free(&pv);
  }
  if (status == GMARK_CSS_OK) {
    status = all ? cycle_pick(st, id, cands, n, out) : invalid_at_computed_time(st, id, out);
  }
  for (size_t k = 0; k < n; k++) {
    gmark_css_value_set_free(cands[k]);
  }
  gmark_allocator_free(&a, cands);
  return status;
}

/// The longhands of a system font, from the environment: CSS Fonts 4, "System fonts can only be set as a whole". Without a callback (or with one that has no answer) every one is its
/// initial value, the user agent's default font the draft permits.
static GMARK_CSS_Status system_font_list(css_state * st, GMARK_CSS_Property_Id font, GMARK_CSS_System_Font which, GMARK_CSS_Longhand_List ** out) {
  GMARK_CSS_System_Font_Description d;
  memset(&d, 0, sizeof d);
  if (st->env->system_font && !st->env->system_font(st->env->user, which, &d)) {
    memset(&d, 0, sizeof d);   /* what an answer of false wrote is no answer */
  }
  const char * why = NULL;
  const GMARK_CSS_Status status = css_system_font_longhands(st->cc->registry, &st->cc->alloc, font, &d, out, &why);
  return status == GMARK_CSS_OK ? status : css_st_fail(st, status, "system_font", why);
}

static GMARK_CSS_Status compute_pending(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Declaration_Item * it, GMARK_CSS_Value_Set ** out) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  *out = NULL;
  GMARK_CSS_Status status;
  if (st->sub) {
    css_sub_set_context(st->sub, it->context);   /* a `--f()` in the declaration is looked up as its own tree scope looks it up */
  }
  if (it->property == st->cc->pid[CSS_P_ALL] || (it->shorthand && it->shorthand == st->cc->pid[CSS_P_ALL])) {
    /* `all: var(--x)`: the value takes only a CSS-wide keyword, which is known once the functions are replaced; once for the declaration, however many properties read it */
    if (!st->all_state) {
      GMARK_CSS_Property_Value apv;
      bool adone = false;
      const uint16_t before = st->assumed;
      st->assumed = 0;
      status = substitute_and_parse(st, "all", 3, it->set, &apv, &adone);
      if (status != GMARK_CSS_OK) {
        return status;
      }
      st->all_assumed = st->assumed;
      st->assumed |= before;
      st->all_state = adone && apv.outcome == GMARK_CSS_PROP_RESULT_WIDE ? 2 : 1;
      st->all_wide = apv.wide;
      gmark_css_property_value_free(&apv);
    }
    st->assumed |= st->all_assumed;
    return st->all_state == 2 ? apply_parsed(st, id, GMARK_CSS_PROP_RESULT_WIDE, st->all_wide, NULL, out) : invalid_at_computed_time(st, id, out);
  }
  if (it->shorthand) {
    /* "after substitution, the shorthand must be parsed and the longhands must be given their appropriate values at that point": once for the declaration,
       however many longhands read it */
    css_short_result * r = shorthand_lookup(st, it->declaration);
    bool made = false;
    uint16_t before = 0;
    if (!r) {
      made = true;
      before = st->assumed;
      st->assumed = 0;
      if (st->nshort == st->capshort) {
        const size_t cap = st->capshort ? st->capshort * 2 : 4;
        GMARK_Allocator a = st->cc->alloc;
        css_short_result * g = gmark_allocator_realloc(&a, st->shorts, cap * sizeof *g);
        if (!g) {
          return css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
        }
        st->shorts = g;
        st->capshort = cap;
      }
      GMARK_CSS_Property_Info info;
      if (!gmark_css_registry_property_info(st->cc->registry, it->shorthand, &info)) {
        return css_st_fail(st, GMARK_CSS_E_INTERNAL, m->name, "the shorthand of a pending value is not in the registry");
      }
      css_short_result fresh;
      memset(&fresh, 0, sizeof fresh);
      fresh.declaration = it->declaration;
      GMARK_CSS_Property_Value pv;
      bool done = false;
      GMARK_CSS_System_Font system_font;
      if (css_system_font_pending(it->set, &system_font)) {
        status = system_font_list(st, it->shorthand, system_font, &fresh.list);
        if (status != GMARK_CSS_OK) {
          return status;
        }
        st->shorts[st->nshort++] = fresh;
        r = &st->shorts[st->nshort - 1];
        goto have_result;
      }
      bool is_cycle = false, cycle_invalid = false;
      css_cycle_arg * cargs = NULL;
      size_t ncargs = 0;
      status = css_sub_cycle(st->sub, it->set, &is_cycle, &cycle_invalid, &cargs, &ncargs);
      if (status != GMARK_CSS_OK) {
        return css_st_fail(st, status, info.name, NULL);
      }
      if (is_cycle) {
        /* "If cycle() is used on a shorthand property, it sets each of its longhands to a cycle() value with arguments corresponding to what the longhand would have
           received had each of the original cycle() arguments been the sole value of the shorthand": the shorthand is expanded once for each argument */
        memset(&pv, 0, sizeof pv);
        GMARK_Allocator a = st->cc->alloc;
        fresh.cycle = gmark_allocator_calloc(&a, ncargs ? ncargs : 1, sizeof *fresh.cycle);
        if (!fresh.cycle) {
          css_cycle_args_free(st->sub, cargs, ncargs);
          return css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
        }
        fresh.invalid = cycle_invalid;
        for (size_t k = 0; k < ncargs && !fresh.invalid && status == GMARK_CSS_OK; k++) {
          GMARK_CSS_Property_Value apv;
          bool adone = false;
          status = substitute_and_parse_text(st, info.name, info.name_length, cargs[k].text, cargs[k].length, &apv, &adone);
          if (status != GMARK_CSS_OK) {
            break;
          }
          GMARK_CSS_System_Font argument_font;
          if (!adone || apv.outcome != GMARK_CSS_PROP_RESULT_VALID) {
            fresh.invalid = true;
          }
          else if (info.longhand_count && gmark_css_shorthand_kind(st->cc->registry, it->shorthand) == GMARK_CSS_SHORTHAND_FONT && css_system_font_value(&apv, &argument_font)) {
            status = system_font_list(st, it->shorthand, argument_font, &fresh.cycle[k]);
            if (status == GMARK_CSS_OK) {
              fresh.ncycle = k + 1;
            }
          }
          else {
            GMARK_CSS_Shorthand_Result sr;
            status = gmark_css_shorthand_expand(st->cc->registry, &apv, &a, &fresh.cycle[k], &sr);
            if (status == GMARK_CSS_E_UNSUPPORTED || status == GMARK_CSS_E_INVALID) {
              fresh.invalid = true;
              status = GMARK_CSS_OK;
            }
            else if (status == GMARK_CSS_OK) {
              fresh.ncycle = k + 1;
            }
          }
          gmark_css_property_value_free(&apv);
        }
        css_cycle_args_free(st->sub, cargs, ncargs);
        fresh.ncycle = ncargs;
        if (status != GMARK_CSS_OK) {
          for (size_t k = 0; k < ncargs; k++) {
            gmark_css_longhand_list_free(fresh.cycle[k]);
          }
          gmark_allocator_free(&a, fresh.cycle);
          return css_st_fail(st, status, info.name, NULL);
        }
        st->shorts[st->nshort++] = fresh;
        r = &st->shorts[st->nshort - 1];
        goto have_result;
      }
      css_cycle_args_free(st->sub, cargs, ncargs);
      status = substitute_and_parse(st, info.name, info.name_length, it->set, &pv, &done);
      if (status != GMARK_CSS_OK) {
        return status;
      }
      if (!done) {
        fresh.invalid = true;
      }
      else if (pv.outcome == GMARK_CSS_PROP_RESULT_WIDE) {
        fresh.wide = pv.wide;
      }
      else if (gmark_css_shorthand_kind(st->cc->registry, it->shorthand) == GMARK_CSS_SHORTHAND_FONT && css_system_font_value(&pv, &system_font)) {
        status = system_font_list(st, it->shorthand, system_font, &fresh.list);   /* `font: var(--x)` where the value is `menu` */
      }
      else {
        GMARK_CSS_Shorthand_Result sr;
        GMARK_Allocator a = st->cc->alloc;
        status = gmark_css_shorthand_expand(st->cc->registry, &pv, &a, &fresh.list, &sr);
        if (status == GMARK_CSS_E_UNSUPPORTED || status == GMARK_CSS_E_INVALID) {
          fresh.invalid = true;
          status = GMARK_CSS_OK;
        }
      }
      gmark_css_property_value_free(&pv);
      if (status != GMARK_CSS_OK) {
        return css_st_fail(st, status, info.name, NULL);
      }
      st->shorts[st->nshort++] = fresh;
      r = &st->shorts[st->nshort - 1];
    }
  have_result:
    if (made) {
      r->assumed = st->assumed;
      st->assumed |= before;
    }
    else {
      st->assumed |= r->assumed;
    }
    if (r->invalid) {
      return invalid_at_computed_time(st, id, out);
    }
    if (r->cycle) {
      GMARK_Allocator a = st->cc->alloc;
      GMARK_CSS_Value_Set ** cands = gmark_allocator_calloc(&a, r->ncycle ? r->ncycle : 1, sizeof *cands);
      if (!cands) {
        return css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
      }
      bool all = true;
      status = GMARK_CSS_OK;
      for (size_t k = 0; k < r->ncycle && status == GMARK_CSS_OK && all; k++) {
        bool found = false;
        GMARK_CSS_Longhand lh;
        for (size_t i = 0; gmark_css_longhand_list_at(r->cycle[k], i, &lh); i++) {
          if (gmark_css_registry_resolve_alias(st->cc->registry, lh.property) == id) {
            found = true;
            if (lh.outcome != GMARK_CSS_PROP_RESULT_VALID) {
              all = false;
            }
            else {
              status = compute_value(st, id, lh.set, true, &cands[k]);
            }
            break;
          }
        }
        all = all && found;
      }
      if (status == GMARK_CSS_OK) {
        status = all ? cycle_pick(st, id, cands, r->ncycle, out) : invalid_at_computed_time(st, id, out);
      }
      for (size_t k = 0; k < r->ncycle; k++) {
        gmark_css_value_set_free(cands[k]);
      }
      gmark_allocator_free(&a, cands);
      return status;
    }
    if (r->wide != GMARK_CSS_WIDE_NONE) {
      return apply_parsed(st, id, GMARK_CSS_PROP_RESULT_WIDE, r->wide, NULL, out);
    }
    GMARK_CSS_Longhand lh;
    for (size_t i = 0; gmark_css_longhand_list_at(r->list, i, &lh); i++) {
      if (gmark_css_registry_resolve_alias(st->cc->registry, lh.property) == id) {
        return apply_parsed(st, id, lh.outcome, lh.wide, lh.set, out);
      }
    }
    return invalid_at_computed_time(st, id, out);
  }
  {
    bool is_cycle = false, cycle_invalid = false;
    css_cycle_arg * cargs = NULL;
    size_t ncargs = 0;
    status = css_sub_cycle(st->sub, it->set, &is_cycle, &cycle_invalid, &cargs, &ncargs);
    if (status != GMARK_CSS_OK) {
      return css_st_fail(st, status, m->name, NULL);
    }
    if (is_cycle) {
      status = cycle_invalid ? invalid_at_computed_time(st, id, out) : compute_cycle_longhand(st, id, cargs, ncargs, out);
      css_cycle_args_free(st->sub, cargs, ncargs);
      return status;
    }
  }
  GMARK_CSS_Property_Value pv;
  bool done = false;
  status = substitute_and_parse(st, m->name, m->name_length, it->set, &pv, &done);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  if (!done) {
    gmark_css_property_value_free(&pv);
    return invalid_at_computed_time(st, id, out);
  }
  status = apply_parsed(st, id, pv.outcome, pv.wide, pv.set, out);
  gmark_css_property_value_free(&pv);
  return status;
}

/// Keep the context of the tree scope whose tree-scoped names the value of `id` refers to: "A tree-scoped reference ... captures the root of the element hosting the stylesheet that the property is
/// declared in ... This root reference stays with the tree-scoped reference as it is inherited" (CSS Shadow Module 1). The table is made when the first context that is not 0 is kept, so a document
/// with no shadow tree allocates nothing.
static GMARK_CSS_Status context_store(css_state * st, GMARK_CSS_Property_Id id, uint32_t context) {
  GMARK_CSS_Computed_Style * style = st->style;
  if (!style->decl_context) {
    if (context == 0) {
      return GMARK_CSS_OK;
    }
    style->decl_context = gmark_allocator_calloc(&style->alloc, style->n ? style->n : 1, sizeof *style->decl_context);
    if (!style->decl_context) {
      return css_st_fail(st, GMARK_CSS_E_OOM, st->cc->meta[id - 1].name, "the table of the tree scopes of the values could not be allocated");
    }
  }
  style->decl_context[id - 1] = context;
  return GMARK_CSS_OK;
}

/// The value `set` was made for `id` from a declaration of the context `declared` (0 when from none): a value that is the parent's own, retained, keeps the context the parent's has.
static GMARK_CSS_Status context_record(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** set, uint32_t declared) {
  uint32_t context = declared;
  if (*set && st->parent && st->parent->vals[id - 1] == *set) {
    context = gmark_css_computed_declaration_context(st->parent, id);
  }
  const GMARK_CSS_Status status = context_store(st, id, context);
  if (status != GMARK_CSS_OK) {
    gmark_css_value_set_free(*set);
    *set = NULL;
  }
  return status;
}

/// Make `*set`, the computed `text-align-all` of a presentational hint, a set of its own that says it is one.
static GMARK_CSS_Status mark_html_align(css_state * st, GMARK_CSS_Value_Set ** set) {
  static const char * const WORDS[] = {"left", "center", "right", "justify"};
  const GMARK_CSS_Value * v = gmark_css_value_set_root(*set);
  for (size_t i = 0; i < sizeof WORDS / sizeof WORDS[0]; i++) {
    if (css_val_is_keyword(v, WORDS[i])) {
      GMARK_CSS_Value_Set * own = NULL;
      const GMARK_CSS_Status status = css_algo_emit_keyword(st, WORDS[i], &own);
      gmark_css_value_set_free(*set);
      *set = own;
      if (status == GMARK_CSS_OK) {
        own->html_align = true;
      }
      return status;
    }
  }
  return GMARK_CSS_OK;
}

static void set_entry(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set * set);

/// "Align descendants" does not reach into a table: both browsers give a `table` element `start` where its computed `text-align` is one that `center` or an `align` attribute gave, however it came
/// by it (by inheritance or a declared `inherit`); a value a sheet declared stands. The rendering section states a reset for quirks mode alone.
static GMARK_CSS_Status table_align(css_state * st, GMARK_CSS_Property_Id id) {
  const GMARK_CSS_Value_Set * set = st->style->vals[id - 1];
  if (!set || !set->html_align || css_val_is_keyword(gmark_css_value_set_root(set), "justify")) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value_Set * start = NULL;
  const GMARK_CSS_Status status = css_algo_emit_keyword(st, "start", &start);
  if (status == GMARK_CSS_OK) {
    set_entry(st, id, start);
  }
  return status;
}

/// Compute the value of `id` from the declaration `src` (or from nothing), into `*out`.
static GMARK_CSS_Status compute_from_source(css_state * st, GMARK_CSS_Property_Id id, css_source src, GMARK_CSS_Value_Set ** out) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  *out = NULL;
  if (src.kind == SRC_NONE) {
    const GMARK_CSS_Status none = m->inherited ? inherit_value(st, id, out) : initial_value(st, id, out);
    return none == GMARK_CSS_OK ? context_record(st, id, out, 0) : none;
  }
  GMARK_CSS_Declaration_Item it;
  if (!gmark_css_block_item(st->block, src.index, &it)) {
    return css_st_fail(st, GMARK_CSS_E_INTERNAL, m->name, "the block changed while it was read");
  }
  /* another property computed on the way (an `em` reads font-size) sets its own and gives it back */
  const uint32_t outer = st->decl_context;
  const char * const outer_base = st->base_url;
  st->decl_context = it.context;
  st->base_url = it.base_url;
  st->assumed |= css_block_item_assumed(st->block, src.index);   /* a sampled value of an animation or a transition */
  if (id == st->cc->pid[CSS_P_ANIMATION_NAME]) {
    st->style->animation_context = it.context;   /* "the names of @keyframes are tree-scoped": the reference is the tree scope of the declaration that names the animation */
  }
  GMARK_CSS_Status status;
  if (css_block_item_computed(st->block, src.index)) {
    *out = gmark_css_value_set_retain(it.set);
    st->decl_context = outer;
    st->base_url = outer_base;
    return context_record(st, id, out, it.context);
  }
  switch (it.outcome) {
  case GMARK_CSS_PROP_RESULT_WIDE:
    status = from_wide(st, id, it.wide, out);
    break;
  case GMARK_CSS_PROP_RESULT_VALID:
    status = compute_value(st, id, it.set, true, out);
    break;
  default:
    {
      const css_set_namespaces * const outer_namespaces = st->namespaces;
      st->namespaces = it.set ? it.set->namespaces : NULL;
      status = compute_pending(st, id, &it, out);
      st->namespaces = outer_namespaces;
    }
    break;
  }
  st->decl_context = outer;
  st->base_url = outer_base;
  if (status == GMARK_CSS_OK && id == st->cc->pid[CSS_P_TEXT_ALIGN_ALL] && css_block_item_hint(st->block, src.index)) {
    status = mark_html_align(st, out);
  }
  return status == GMARK_CSS_OK ? context_record(st, id, out, it.context) : status;
}

static void set_entry(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set * set) {
  gmark_css_value_set_free(st->style->vals[id - 1]);
  st->style->vals[id - 1] = set;
  st->done[id - 1] = 1;
  if (!css_style_set_assumed(st->style, id, st->assumed)) {
    css_st_fail(st, GMARK_CSS_E_OOM, st->cc->meta[id - 1].name, "the table of the assumed metrics could not be allocated");
  }
}

/// The member of a logical group whose slot is `slot` and that is physical (the one the others of the slot say in their own words, `background-position-x` for
/// `background-position-inline`), 0 if there is none.
static GMARK_CSS_Property_Id physical_member_of_slot(const css_state * st, const css_group * g, size_t slot) {
  for (size_t k = 0; k < g->nmembers; k++) {
    const css_lmember ml = g->described[k];
    if (!ml.logical && css_logical_slot_of(&ml, &st->style->flow) == slot) {
      return g->members[k];
    }
  }
  return 0;
}

/// The members of a logical group that share the slot of `id`, computed once: the declaration that is last among them decides.
static GMARK_CSS_Status compute_group(css_state * st, GMARK_CSS_Property_Id id) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  const css_group * g = &st->cc->groups[m->group];
  /* the slot of this member, and the winner among the members of that slot */
  const css_lmember lm = member_described(g, id);
  const size_t slot = css_logical_slot_of(&lm, &st->style->flow);
  GMARK_CSS_Property_Id winner = 0;
  uint32_t win_eff = 0;
  bool win_all = false;
  for (size_t k = 0; k < g->nmembers; k++) {
    const GMARK_CSS_Property_Id member = g->members[k];
    const css_lmember ml = g->described[k];
    if (css_logical_slot_of(&ml, &st->style->flow) != slot) {
      continue;
    }
    bool from_all = false;
    const uint32_t eff = effective(st, member, &from_all);
    if (eff == 0) {
      continue;
    }
    const bool better = eff > win_eff || (eff == win_eff && from_all && win_all && ml.logical == 0 && st->cc->meta[winner - 1].member_kind != 0);
    if (!winner || better) {
      winner = member;
      win_eff = eff;
      win_all = from_all;
    }
  }
  GMARK_CSS_Property_Id deciding = winner ? winner : id;
  if (!winner && m->algo == GMARK_CSS_ALGO_POSITION_AXIS) {
    /* Nothing is declared in the slot, and its members write an origin keyword in their own words (`left` / `start`): the slot has one value, the physical member's
       initial value, which the others say in their words (the members are one property under another name). */
    const GMARK_CSS_Property_Id physical = physical_member_of_slot(st, g, slot);
    if (physical) {
      deciding = physical;
    }
  }
  st->current = deciding;
  GMARK_CSS_Value_Set * set = NULL;
  const css_source src = pick_source(st, deciding);
  GMARK_CSS_Status status = compute_from_source(st, deciding, src, &set);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  const css_lmember dl = member_described(g, deciding);
  for (size_t k = 0; k < g->nmembers; k++) {
    const GMARK_CSS_Property_Id member = g->members[k];
    const css_lmember ml = g->described[k];
    if (css_logical_slot_of(&ml, &st->style->flow) == slot && !st->done[member - 1]) {
      if (member != deciding) {
        const GMARK_CSS_Status cs = context_store(st, member, gmark_css_computed_declaration_context(st->style, deciding));
        if (cs != GMARK_CSS_OK) {
          gmark_css_value_set_free(set);
          return cs;
        }
      }
      if (member != deciding && st->cc->meta[member - 1].algo == GMARK_CSS_ALGO_POSITION_AXIS && st->cc->meta[deciding - 1].algo == GMARK_CSS_ALGO_POSITION_AXIS &&
          dl.logical != ml.logical) {
        /* the members write the origin keyword in their own words (`left` / `start`): the same physical side, said in the member's */
        GMARK_CSS_Value_Set * mapped = NULL;
        const GMARK_CSS_Status ms = css_algo_axis_remap(st, set, dl.logical != 0, dl.desc == 0, ml.logical != 0, ml.desc == 0, &mapped);
        if (ms != GMARK_CSS_OK) {
          gmark_css_value_set_free(set);
          return ms;
        }
        if (mapped) {
          set_entry(st, member, mapped);
          continue;
        }
      }
      set_entry(st, member, gmark_css_value_set_retain(set));
    }
  }
  gmark_css_value_set_free(set);
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status compute_property_inner(css_state * st, GMARK_CSS_Property_Id id) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  st->current = id;
  st->random_index = 0;
  if (m->group >= 0 && st->cc->groups[m->group].kind != GMARK_CSS_LOGICAL_NONE) {
    return compute_group(st, id);
  }
  GMARK_CSS_Value_Set * set = NULL;
  GMARK_CSS_Status status = compute_from_source(st, id, pick_source(st, id), &set);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  set_entry(st, id, set);
  return GMARK_CSS_OK;
}

static void read_flow(css_state * st);
static double effective_zoom_of(css_state * st);
static void root_fill(css_state * st, int slot);

/// The computed initial value of a property that depends on the inheritance parent (css_pmeta::parent_initial), kept in the style: the style does not keep its parent, and the
/// initial value is what `initial` would have been here, now that the property is computed in the state it is computed in (the same reads, the same parent). The algorithms
/// are told not to write the style (`read_only`): the value that was just computed stands.
static GMARK_CSS_Status record_parent_initial(css_state * st, GMARK_CSS_Property_Id id) {
  const css_pmeta * m = &st->cc->meta[id - 1];
  GMARK_CSS_Value_Set * initial = NULL;
  const bool was = st->read_only;
  st->read_only = true;
  const GMARK_CSS_Status status = initial_value(st, id, &initial);
  st->read_only = was;
  if (status != GMARK_CSS_OK) {
    return status;
  }
  gmark_css_value_set_free(st->style->pinit[m->parent_initial - 1]);
  st->style->pinit[m->parent_initial - 1] = initial;
  return GMARK_CSS_OK;
}

/* CSS Ruby 1, "ruby-position", `inter-character`: "This forces the computed value of 'writing-mode' of the ruby annotation children of this ruby annotation container to be
   vertical-rl." Called when `writing-mode` has just been computed on a child of a box that asks for it, before anything maps a logical property by it. Whether the child is an
   annotation is its computed `display`, which a float or a position blockifies; so those are computed here, ahead of their place in the order. `display` asks for the writing
   mode only to say whether a `flow` box is a `flow-root`, which a `ruby-text` cannot say, so what it computes with the value not yet forced stands. */
static GMARK_CSS_Status force_annotation_writing_mode(css_state * st) {
  const GMARK_CSS_Compute_Context * cc = st->cc;
  const GMARK_CSS_Property_Id writing_mode = cc->pid[CSS_P_WRITING_MODE], display = cc->pid[CSS_P_DISPLAY];
  if (!display || st->busy[display - 1]) {
    return GMARK_CSS_OK;   /* what reads the writing mode on the way to `display` reads the value not yet forced */
  }
  static const int reads[] = {CSS_P_POSITION, CSS_P_FLOAT, CSS_P_BOX_ORIENT, CSS_P_CONTAIN, CSS_P_CONTENT_VISIBILITY, CSS_P_CONTINUE, CSS_P_DISPLAY};
  for (size_t k = 0; k < sizeof reads / sizeof *reads; k++) {
    bool cycle = false;
    if (cc->pid[reads[k]]) {
      const GMARK_CSS_Status status = css_st_ensure(st, cc->pid[reads[k]], &cycle);
      if (status != GMARK_CSS_OK) {
        return status;
      }
    }
  }
  if (!css_val_is_keyword(gmark_css_value_set_root(st->style->vals[display - 1]), "ruby-text")) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value_Set * vertical = NULL;
  const GMARK_CSS_Status status = css_algo_emit_keyword(st, "vertical-rl", &vertical);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  st->assumed = css_style_assumed(st->style, writing_mode);
  set_entry(st, writing_mode, vertical);
  /* its children are in a vertical box; a ruby it holds is vertical, where `inter-character` is `over` */
  st->style->box_writing_mode = GMARK_CSS_WRITING_MODE_VERTICAL_RL;
  st->style->annotations_vertical = false;
  return st->status;
}

bool css_st_top_layer_styled(css_state * st) {
  if (st->style->backdrop) {
    return true;
  }
  const GMARK_CSS_Property_Id overlay = st->cc->pid[CSS_P_OVERLAY];
  if (!overlay) {
    return false;
  }
  bool cycle = false;
  if (css_st_ensure(st, overlay, &cycle) != GMARK_CSS_OK || cycle) {
    return false; /* a failure is the computation's (st->status); `overlay` has no value that could reach itself */
  }
  return css_val_is_keyword(gmark_css_value_set_root(st->style->vals[overlay - 1]), "auto");
}

/* CSS Positioned Layout 4, "Top Layer Styling": "If its specified position property is not absolute or fixed, it computes to position: absolute." Called when `position` has just been
   computed, whatever it came from (a declaration, the initial value, `inherit`), and before anything reads it (`float`, `display`). */
static GMARK_CSS_Status force_top_layer_position(css_state * st) {
  const GMARK_CSS_Property_Id position = st->cc->pid[CSS_P_POSITION];
  const GMARK_CSS_Value * v = gmark_css_value_set_root(st->style->vals[position - 1]);
  if (css_val_is_keyword(v, "absolute") || css_val_is_keyword(v, "fixed") || !css_st_top_layer_styled(st)) {
    return st->status;
  }
  GMARK_CSS_Value_Set * absolute = NULL;
  const GMARK_CSS_Status status = css_algo_emit_keyword(st, "absolute", &absolute);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  st->assumed = css_style_assumed(st->style, position);
  set_entry(st, position, absolute);
  return st->status;
}

/* Color Adjust 1, "Properties Affected by Forced Colors Mode", "Additionally": with `forced-color-adjust: auto` in forced colors mode `box-shadow` and `text-shadow` compute to `none`,
   `background-image` to `none` "unless the original value contains a url() function", `color-scheme` to `light dark`, `scrollbar-color` and `accent-color` to `auto`, and `font-variant-emoji`
   `normal` or `unicode` to `text` ("UAs should force any emoji on the page to its monochrome variant"). Called when the property has just been computed. */
static GMARK_CSS_Status forced_colors_fixup(css_state * st, GMARK_CSS_Property_Id id) {
  const GMARK_CSS_Compute_Context * cc = st->cc;
  int which = 0;
  if (id == cc->pid[CSS_P_TEXT_SHADOW]) {
    which = 1;
  }
  else if (cc->meta[id - 1].name_length > 11 && memcmp(cc->meta[id - 1].name, "box-shadow-", 11) == 0) {
    which = 6;   /* `box-shadow` is a shorthand of the pinned Backgrounds 4: `none` is the initial value of each of its longhands */
  }
  else if (id == cc->pid[CSS_P_BACKGROUND_IMAGE]) {
    which = 2;
  }
  else if (id == cc->pid[CSS_P_COLOR_SCHEME]) {
    which = 3;
  }
  else if (id == cc->pid[CSS_P_SCROLLBAR_COLOR] || id == cc->pid[CSS_P_ACCENT_COLOR]) {
    which = 4;
  }
  else if (id == cc->pid[CSS_P_FONT_VARIANT_EMOJI]) {
    which = 5;
  }
  if (!which || !st->style->vals[id - 1] || css_env_forced_colors(st->env) == GMARK_CSS_FORCED_COLORS_NONE) {
    return GMARK_CSS_OK;
  }
  int mode = 0;
  GMARK_CSS_Status status = forced_mode_of(st, &mode);
  if (status != GMARK_CSS_OK || mode != 1) {
    return status;
  }
  const GMARK_CSS_Value * v = gmark_css_value_set_root(st->style->vals[id - 1]);
  GMARK_CSS_Value_Set * set = NULL;
  switch (which) {
  case 1:
    if (!css_val_is_keyword(v, "none")) {
      status = css_algo_emit_keyword(st, "none", &set);
    }
    break;
  case 2:
    if (!css_val_is_keyword(v, "none") && !css_value_has_url(v)) {
      status = css_algo_emit_keyword(st, "none", &set);
    }
    break;
  case 3:
    if (!(v && v->kind == GMARK_CSS_VAL_LIST && v->child_count == 2 && css_val_is_keyword(&v->children[0], "light") && css_val_is_keyword(&v->children[1], "dark"))) {
      status = css_algo_emit_keyword_pair(st, "light", "dark", &set);
    }
    break;
  case 4:
    if (!css_val_is_keyword(v, "auto")) {
      status = css_algo_emit_keyword(st, "auto", &set);
    }
    break;
  case 6:
    status = initial_value(st, id, &set);
    break;
  default:
    if (css_val_is_keyword(v, "normal") || css_val_is_keyword(v, "unicode")) {
      status = css_algo_emit_keyword(st, "text", &set);
    }
    break;
  }
  if (status != GMARK_CSS_OK || !set) {
    return status;
  }
  st->assumed = css_style_assumed(st->style, id);
  set_entry(st, id, set);
  return st->status;
}

/* Color Adjust 1, `forced-color-adjust: preserve-parent-color`: "if the color property inherits from its parent ... it computes to the used color of the parent's color property". The used color of a
   parent that forced colors mode adjusts is the forced one; of any other, its used color. Called when `color` has just been computed. */
static GMARK_CSS_Status forced_color_preserve(css_state * st) {
  const GMARK_CSS_Property_Id id = st->cc->pid[CSS_P_COLOR];
  int mode = 0;
  GMARK_CSS_Status status = forced_mode_of(st, &mode);
  if (status != GMARK_CSS_OK || mode != 2 || !st->parent) {
    return status;
  }
  const GMARK_CSS_Value_Set * mine = st->style->vals[id - 1];
  if (!mine || !(css_value_is_currentcolor(gmark_css_value_set_root(mine)) || mine == st->parent->vals[id - 1])) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value_Set * set = NULL;
  if (st->parent->forced_adjusted) {
    status = initial_value(st, id, &set);
    if (status != GMARK_CSS_OK) {
      return status;
    }
  }
  else {
    set = gmark_css_value_set_retain(css_st_parent_used_color(st));
  }
  if (!set) {
    return GMARK_CSS_OK;
  }
  st->assumed = css_style_assumed(st->style, id);
  set_entry(st, id, set);
  return st->status;
}

/// Compute a property (once), with what the others need to be able to be computed after it: the root's font when it is the font size or the line height, the flow
/// when it completes it. A property whose value reaches itself through a custom property (a registered `<length>` in `em` read by `font-size`) is found by `busy`.
static GMARK_CSS_Status compute_property(css_state * st, GMARK_CSS_Property_Id id) {
  if (st->done[id - 1]) {
    return GMARK_CSS_OK;
  }
  st->busy[id - 1] = 1;
  /* what this value reads is its own: a property computed on the way for it gives the accumulator back, and the value takes the marks of what it reads (css_st_get() and the others) */
  const uint16_t outer = st->assumed;
  st->assumed = 0;
  GMARK_CSS_Status status = compute_property_inner(st, id);
  const bool in_cycle = st->busy[id - 1] == 2;
  st->busy[id - 1] = 0;
  if (status == GMARK_CSS_OK && in_cycle && st->done[id - 1]) {
    /* something it read (a registered `<length>` in `em`, through var()) reached it again: the property is in a dependency cycle, "invalid at computed-value time"
       whatever the value it read became */
    GMARK_CSS_Value_Set * inv = NULL;
    status = invalid_at_computed_time(st, id, &inv);
    if (status == GMARK_CSS_OK) {
      set_entry(st, id, inv);
    }
  }
  if (status != GMARK_CSS_OK) {
    st->assumed = outer;
    return status;
  }
  const GMARK_CSS_Compute_Context * cc = st->cc;
  if (id == cc->pid[CSS_P_TEXT_ALIGN_ALL] && css_block_html_table(st->block)) {
    status = table_align(st, id);
    if (status != GMARK_CSS_OK) {
      return status;
    }
  }
  if (id == cc->pid[CSS_P_WRITING_MODE] && st->parent && st->parent->annotations_vertical) {
    status = force_annotation_writing_mode(st);
    if (status != GMARK_CSS_OK) {
      return status;
    }
  }
  if (cc->meta[id - 1].parent_initial) {
    status = record_parent_initial(st, id);
    if (status != GMARK_CSS_OK) {
      return status;
    }
  }
  if (id == cc->pid[CSS_P_POSITION]) {
    status = force_top_layer_position(st);
    if (status != GMARK_CSS_OK) {
      return status;
    }
  }
  if (css_env_forced_colors(st->env) != GMARK_CSS_FORCED_COLORS_NONE) {
    status = id == cc->pid[CSS_P_COLOR] ? forced_color_preserve(st) : forced_colors_fixup(st, id);
    if (status != GMARK_CSS_OK) {
      return status;
    }
  }
  if (id == cc->pid[CSS_P_COLOR]) {
    status = set_used_color(st);
    if (status != GMARK_CSS_OK) {
      return status;
    }
  }
  if (id == cc->pid[CSS_P_COLOR_SCHEME] && !st->parent) {
    /* the page's color scheme is the root's used scheme (Color Adjust 1); every style below it carries it (css_root_info) */
    st->style->root.scheme = css_st_used_scheme(st);
    st->style->root.scheme_defaulted = css_st_scheme_defaulted(st);
  }
  if (id == cc->pid[CSS_P_ZOOM]) {
    st->style->effective_zoom = effective_zoom_of(st);
  }
  if (id == cc->pid[CSS_P_FONT_SIZE]) {
    root_fill(st, CSS_P_FONT_SIZE);
  }
  else if (id == cc->pid[CSS_P_FONT_SIZE_ADJUST]) {
    root_fill(st, CSS_P_FONT_SIZE_ADJUST);
  }
  else if (id == cc->pid[CSS_P_LINE_HEIGHT]) {
    root_fill(st, CSS_P_LINE_HEIGHT);
  }
  else if ((id == cc->pid[CSS_P_WRITING_MODE] || id == cc->pid[CSS_P_DIRECTION] || id == cc->pid[CSS_P_TEXT_ORIENTATION]) && cc->pid[CSS_P_WRITING_MODE] &&
      cc->pid[CSS_P_DIRECTION] && cc->pid[CSS_P_TEXT_ORIENTATION] && st->done[cc->pid[CSS_P_WRITING_MODE] - 1] && st->done[cc->pid[CSS_P_DIRECTION] - 1] &&
      st->done[cc->pid[CSS_P_TEXT_ORIENTATION] - 1]) {
    read_flow(st);
    if (st->status != GMARK_CSS_OK) {
      return st->status;
    }
  }
  st->assumed = outer;
  return st->status;
}

GMARK_CSS_Status css_st_ensure(css_state * st, GMARK_CSS_Property_Id id, bool * cycle) {
  *cycle = false;
  id = gmark_css_registry_resolve_alias(st->cc->registry, id);
  if (id == 0 || id > st->cc->nprops || st->done[id - 1]) {
    return GMARK_CSS_OK;
  }
  if (st->busy[id - 1]) {
    st->busy[id - 1] = 2; /* it is part of a cycle: compute_property() finds it when it comes back */
    *cycle = true;
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Property_Id saved = st->current;
  const GMARK_CSS_Status status = compute_property(st, id);
  st->current = saved;
  return status;
}

bool css_st_is_done(const css_state * st, GMARK_CSS_Property_Id id) {
  return id && id <= st->cc->nprops && st->done[id - 1];
}

/* ---- the effective zoom ---------------------------------------------------------------------------------- */

/* CSS Viewport 1, "The zoom property": "The effective zoom of an element is the product of its computed value of 'zoom' and all flat tree ancestors' computed values of 'zoom'." The
   inheritance parent is the flat tree parent (css_element.h), and its own effective zoom is that product already. The computed value is a positive number (a 0 is 1, algo_zoom()); a value that
   is not a number (none is: the grammar is a number or a percentage, and a calculation of one is simplified) leaves the parent's. The product is kept in a double's range of positive numbers, so
   that a consumer can always divide by it ("The unscaled value of a CSS length relative to an element is the scaled value divided by the element's effective zoom"). */
static double effective_zoom_of(css_state * st) {
  const double inherited = st->parent ? st->parent->effective_zoom : 1.0;
  const GMARK_CSS_Value * z = css_st_root(st, st->cc->pid[CSS_P_ZOOM]);
  double own = 1.0;
  if (z && (z->kind == GMARK_CSS_VAL_NUMBER || z->kind == GMARK_CSS_VAL_INTEGER) && z->number > 0.0 && z->number <= DBL_MAX) {
    own = z->number;
  }
  const double product = inherited * own;
  if (!(product <= DBL_MAX)) {
    return DBL_MAX;
  }
  return product < DBL_MIN ? DBL_MIN : product;
}

double css_st_effective_zoom(css_state * st) {
  const GMARK_CSS_Property_Id zoom = st->cc->pid[CSS_P_ZOOM];
  if (!zoom || !st->style) {
    return 1.0;
  }
  /* a failure is the computation's (css_st_ensure() records it), and the style is not kept; a cycle cannot reach `zoom`, whose value has no length */
  bool cycle = false;
  (void)css_st_ensure(st, zoom, &cycle);
  return st->style->effective_zoom;
}

double gmark_css_computed_effective_zoom(const GMARK_CSS_Computed_Style * style) {
  return style ? style->effective_zoom : 1.0;
}

double gmark_css_computed_device_pixel_ratio(const GMARK_CSS_Computed_Style * style) {
  return style ? style->cc->env.device_pixel_ratio : 1.0;
}

/* ---- the flow and the root ----------------------------------------------------------------------------- */

static void read_flow(css_state * st) {
  GMARK_CSS_Flow f;
  memset(&f, 0, sizeof f);
  const GMARK_CSS_Value * wm = css_st_root(st, st->cc->pid[CSS_P_WRITING_MODE]);
  const GMARK_CSS_Value * dir = css_st_root(st, st->cc->pid[CSS_P_DIRECTION]);
  const GMARK_CSS_Value * to = css_st_root(st, st->cc->pid[CSS_P_TEXT_ORIENTATION]);
  if (css_val_is_keyword(wm, "vertical-rl")) {
    f.writing_mode = GMARK_CSS_WRITING_MODE_VERTICAL_RL;
  }
  else if (css_val_is_keyword(wm, "vertical-lr")) {
    f.writing_mode = GMARK_CSS_WRITING_MODE_VERTICAL_LR;
  }
  else if (css_val_is_keyword(wm, "sideways-rl")) {
    f.writing_mode = GMARK_CSS_WRITING_MODE_SIDEWAYS_RL;
  }
  else if (css_val_is_keyword(wm, "sideways-lr")) {
    f.writing_mode = GMARK_CSS_WRITING_MODE_SIDEWAYS_LR;
  }
  f.direction = css_val_is_keyword(dir, "rtl") ? GMARK_CSS_DIRECTION_RTL : GMARK_CSS_DIRECTION_LTR;
  if (css_val_is_keyword(to, "upright")) {
    f.text_orientation = GMARK_CSS_TEXT_ORIENTATION_UPRIGHT;
  }
  else if (css_val_is_keyword(to, "sideways")) {
    f.text_orientation = GMARK_CSS_TEXT_ORIENTATION_SIDEWAYS;
  }
  st->style->flow = f;
}

void css_st_font_query_of(const GMARK_CSS_Computed_Style * style, double size_px, GMARK_CSS_Font_Query * q) {
  memset(q, 0, sizeof *q);
  const GMARK_CSS_Compute_Context * cc = style->cc;
  q->element = style->element;
  q->size_px = size_px;
  q->weight = 400.0;
  q->width_percent = 100.0;
  q->writing_mode = style->flow.writing_mode;
  q->text_orientation = style->flow.text_orientation;
  if (cc->pid[CSS_P_FONT_FAMILY]) {
    q->family = gmark_css_value_set_root(style->vals[cc->pid[CSS_P_FONT_FAMILY] - 1]);
  }
  if (cc->pid[CSS_P_FONT_SIZE_ADJUST]) {
    q->size_adjust = gmark_css_value_set_root(style->vals[cc->pid[CSS_P_FONT_SIZE_ADJUST] - 1]);
  }
  if (cc->pid[CSS_P_FONT_WEIGHT]) {
    const GMARK_CSS_Value * w = gmark_css_value_set_root(style->vals[cc->pid[CSS_P_FONT_WEIGHT] - 1]);
    if (w && (w->kind == GMARK_CSS_VAL_NUMBER || w->kind == GMARK_CSS_VAL_INTEGER)) {
      q->weight = w->number;
    }
  }
  if (cc->pid[CSS_P_FONT_WIDTH]) {
    const GMARK_CSS_Value * w = gmark_css_value_set_root(style->vals[cc->pid[CSS_P_FONT_WIDTH] - 1]);
    if (w && w->kind == GMARK_CSS_VAL_PERCENTAGE) {
      q->width_percent = w->number;
    }
  }
  if (cc->pid[CSS_P_FONT_STYLE]) {
    const GMARK_CSS_Value * v = gmark_css_value_set_root(style->vals[cc->pid[CSS_P_FONT_STYLE] - 1]);
    /* the computed value is a keyword, or a list of `oblique` and, if one was specified, its angle */
    const bool list = v && v->kind == GMARK_CSS_VAL_LIST && v->child_count >= 1;
    const GMARK_CSS_Value * word = list ? &v->children[0] : v;
    q->style = css_val_is_keyword(word, "italic") ? GMARK_CSS_FONT_STYLE_ITALIC
        : css_val_is_keyword(word, "oblique") ? GMARK_CSS_FONT_STYLE_OBLIQUE
        : css_val_is_keyword(word, "left") ? GMARK_CSS_FONT_STYLE_LEFT
        : css_val_is_keyword(word, "right") ? GMARK_CSS_FONT_STYLE_RIGHT : GMARK_CSS_FONT_STYLE_NORMAL;
    if (list && v->child_count >= 2 && v->children[1].kind == GMARK_CSS_VAL_DIMENSION) {
      q->has_oblique_angle = true;
      q->oblique_degrees = v->children[1].number;
    }
  }
  if (cc->pid[CSS_P_FONT_SYNTHESIS_STYLE]) {
    q->oblique_only = css_val_is_keyword(gmark_css_value_set_root(style->vals[cc->pid[CSS_P_FONT_SYNTHESIS_STYLE] - 1]), "oblique-only");
  }
}

/// The root's font, its adjustment and its line height, each once `slot` is computed (font-size, font-size-adjust or line-height): for `rem` and the `r` units.
static void root_fill(css_state * st, int slot) {
  if (st->parent) {
    return;
  }
  GMARK_CSS_Computed_Style * s = st->style;
  const GMARK_CSS_Compute_Context * cc = st->cc;
  if (slot == CSS_P_FONT_SIZE) {
    GMARK_CSS_Font_Query q;
    const GMARK_CSS_Value * fs = css_st_root(st, cc->pid[CSS_P_FONT_SIZE]);
    s->root.font_px = fs && fs->kind == GMARK_CSS_VAL_DIMENSION ? fs->number : st->env->default_font_size;
    css_st_font_query_of(s, s->root.font_px, &q);
    s->root.weight = q.weight;
    s->root.width_percent = q.width_percent;
    s->root.style = q.style;
    s->root.has_oblique_angle = q.has_oblique_angle;
    s->root.oblique_degrees = q.oblique_degrees;
    s->root.oblique_only = q.oblique_only;
    s->root.writing_mode = q.writing_mode;
    s->root.text_orientation = q.text_orientation;
    s->root.size_assumed = css_style_assumed(s, cc->pid[CSS_P_FONT_SIZE]);
    s->root.font_assumed = css_style_font_assumed(s);
    gmark_css_value_set_free(s->root.family);
    s->root.family = cc->pid[CSS_P_FONT_FAMILY] ? gmark_css_value_set_retain(s->vals[cc->pid[CSS_P_FONT_FAMILY] - 1]) : NULL;
    s->root.valid = true;
  }
  else if (slot == CSS_P_FONT_SIZE_ADJUST) {
    s->root.font_assumed = css_style_font_assumed(s);
    gmark_css_value_set_free(s->root.size_adjust);
    s->root.size_adjust = gmark_css_value_set_retain(s->vals[cc->pid[CSS_P_FONT_SIZE_ADJUST] - 1]);
  }
  else {
    s->root.line_height_assumed = css_style_assumed(s, cc->pid[CSS_P_LINE_HEIGHT]);
    gmark_css_value_set_free(s->root.line_height);
    s->root.line_height = cc->pid[CSS_P_LINE_HEIGHT] ? gmark_css_value_set_retain(s->vals[cc->pid[CSS_P_LINE_HEIGHT] - 1]) : NULL;
  }
}

/* ---- the pipeline -------------------------------------------------------------------------------------- */

/* Overflow 3: "a specified value of visible computes to auto" in an axis when the other axis is scrollable (hidden, scroll or auto; clip is not scrollable). Both axes
   read the specified values, so the answer does not depend on the order they were computed in; a logical member (overflow-block, overflow-inline) that shares the set of the
   axis it maps to takes the same value. */
static bool overflow_scrollable(const GMARK_CSS_Value * v) {
  return css_val_is_keyword(v, "hidden") || css_val_is_keyword(v, "scroll") || css_val_is_keyword(v, "auto");
}

static GMARK_CSS_Status overflow_fixup(css_state * st) {
  const GMARK_CSS_Compute_Context * cc = st->cc;
  const GMARK_CSS_Property_Id x = cc->pid[CSS_P_OVERFLOW_X], y = cc->pid[CSS_P_OVERFLOW_Y];
  if (!x || !y || !st->done[x - 1] || !st->done[y - 1]) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value_Set * const ox = st->style->vals[x - 1];
  GMARK_CSS_Value_Set * const oy = st->style->vals[y - 1];
  const GMARK_CSS_Value * vx = gmark_css_value_set_root(ox);
  const GMARK_CSS_Value * vy = gmark_css_value_set_root(oy);
  const bool fix_x = css_val_is_keyword(vx, "visible") && overflow_scrollable(vy);
  const bool fix_y = css_val_is_keyword(vy, "visible") && overflow_scrollable(vx);
  if (!fix_x && !fix_y) {
    return GMARK_CSS_OK;
  }
  const uint16_t both = (uint16_t)(css_style_assumed(st->style, x) | css_style_assumed(st->style, y));
  GMARK_CSS_Value_Set * auto_set = NULL;
  GMARK_CSS_Status status = css_algo_emit_keyword(st, "auto", &auto_set);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  const css_pmeta * m = &cc->meta[x - 1];
  const size_t n = m->group >= 0 ? cc->groups[m->group].nmembers : 2;
  for (size_t k = 0; k < n; k++) {
    const GMARK_CSS_Property_Id id = m->group >= 0 ? cc->groups[m->group].members[k] : (k == 0 ? x : y);
    GMARK_CSS_Value_Set * const cur = st->style->vals[id - 1];
    if ((fix_x && cur == ox) || (fix_y && cur == oy)) {
      st->style->vals[id - 1] = gmark_css_value_set_retain(auto_set);
      if (!css_style_set_assumed(st->style, id, both)) {   /* each axis is decided by the other's value */
        gmark_css_value_set_free(auto_set);
        return css_st_fail(st, GMARK_CSS_E_OOM, st->cc->meta[id - 1].name, NULL);
      }
      gmark_css_value_set_free(cur);
    }
  }
  gmark_css_value_set_free(auto_set);
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status run_pipeline(css_state * st) {
  const GMARK_CSS_Compute_Context * cc = st->cc;
  GMARK_CSS_Computed_Style * style = st->style;
  style->element = st->element;
  const size_t nitems = st->block ? gmark_css_block_count(st->block) : 0;
  for (size_t i = 0; i < nitems; i++) {
    GMARK_CSS_Declaration_Item it;
    if (!gmark_css_block_item(st->block, i, &it)) {
      return css_st_fail(st, GMARK_CSS_E_INTERNAL, NULL, "the block changed while it was read");
    }
    if (it.property == cc->pid[CSS_P_ALL]) {
      st->all_pos = (uint32_t)(i + 1);
    }
    else if (it.property && it.property != cc->pid[CSS_P_CUSTOM] && it.property <= cc->nprops) {
      st->own[it.property - 1] = (uint32_t)(i + 1);
    }
  }
  style->root.forced_colors = (uint8_t)css_env_forced_colors(st->env);
  if (st->parent) {
    style->root = st->parent->root;
    gmark_css_value_set_retain(style->root.family);
    gmark_css_value_set_retain(style->root.size_adjust);
    gmark_css_value_set_retain(style->root.line_height);
    /* the parent's own references are the ones retained above; the struct copy shares them */
  }
  /* the custom properties first: any property may read them. The map starts as the parent's, shared; the registered ones as the parent's or their initial values */
  style->custom = css_cmap_retain(st->parent ? st->parent->custom : NULL);
  style->custom_marked = st->parent && st->parent->custom_marked;   /* the values the two share carry their own marks */
  style->custom_absent_assumed = st->parent ? st->parent->custom_absent_assumed : 0;
  GMARK_CSS_Status early = css_style_init_regvals(style, st->parent, st->query);
  if (early == GMARK_CSS_OK) {
    early = css_sub_new(st, &st->sub);
  }
  if (early == GMARK_CSS_OK && st->sub) {
    st->current = 0; /* an error in a custom property names none of the properties computed before it */
    early = css_sub_customs(st->sub);
  }
  if (early != GMARK_CSS_OK) {
    return st->status != GMARK_CSS_OK ? st->status : css_st_fail(st, early, NULL, NULL);
  }
  /* the flow first: a logical property is mapped by it */
  static const int flow_props[] = {CSS_P_WRITING_MODE, CSS_P_DIRECTION, CSS_P_TEXT_ORIENTATION};
  for (size_t k = 0; k < sizeof flow_props / sizeof *flow_props; k++) {
    if (cc->pid[flow_props[k]]) {
      GMARK_CSS_Status status = compute_property(st, cc->pid[flow_props[k]]);
      if (status != GMARK_CSS_OK) {
        return status;
      }
    }
  }
  if (cc->pid[CSS_P_WRITING_MODE] && cc->pid[CSS_P_DIRECTION] && cc->pid[CSS_P_TEXT_ORIENTATION]) {
    read_flow(st);
    if (st->status != GMARK_CSS_OK) {
      return st->status;
    }
  }
  for (size_t k = 0; k < cc->norder; k++) {
    const GMARK_CSS_Property_Id id = cc->order[k];
    GMARK_CSS_Status status = compute_property(st, id);
    if (status != GMARK_CSS_OK) {
      return status;
    }
  }
  return overflow_fixup(st);
}

/* ---- computing ---------------------------------------------------------------------------------------- */

static GMARK_CSS_Status compute_style_with(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Declaration_Block * block,
    const GMARK_CSS_Computed_Style * parent, GMARK_CSS_Element_Handle element, const GMARK_CSS_Element_Interface * iface, css_roll_set * roll, bool pseudo,
    bool of_pseudo, bool backdrop, bool box_elsewhere, bool quirks, bool query, const css_query_parent * query_parent, const struct css_try * try_env, GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result);

GMARK_CSS_Status gmark_css_compute_style(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Declaration_Block * block,
    const GMARK_CSS_Computed_Style * parent, GMARK_CSS_Element_Handle element, bool quirks, GMARK_CSS_Computed_Style ** out,
    GMARK_CSS_Compute_Result * result) {
  return compute_style_with(context, block, parent, element, context && context->has_iface ? &context->iface : NULL, NULL, false, false, false, false, quirks, false, NULL, NULL, out, result);
}

GMARK_CSS_Status css_compute_style_rolling(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Computed_Style * parent,
    GMARK_CSS_Element_Handle element, css_roll_set * roll, bool pseudo, bool of_pseudo, bool backdrop, bool box_elsewhere, bool quirks, GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result,
    const struct css_try * try_env) {
  return compute_style_with(context, block, parent, element, context && context->has_iface ? &context->iface : NULL, roll, pseudo, of_pseudo, backdrop, box_elsewhere, quirks, false, NULL, try_env, out, result);
}

GMARK_CSS_Status css_compute_query_style(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Computed_Style * parent,
    const css_query_parent * query_parent, GMARK_CSS_Element_Handle element, bool of_pseudo, bool quirks, GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result) {
  return compute_style_with(context, block, parent, element, context && context->has_iface ? &context->iface : NULL, NULL, of_pseudo, of_pseudo, false, false, quirks, true, query_parent, NULL, out, result);
}

static GMARK_CSS_Status compute_style_with(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Declaration_Block * block,
    const GMARK_CSS_Computed_Style * parent, GMARK_CSS_Element_Handle element, const GMARK_CSS_Element_Interface * iface, css_roll_set * roll, bool pseudo,
    bool of_pseudo, bool backdrop, bool box_elsewhere, bool quirks, bool query, const css_query_parent * query_parent, const struct css_try * try_env, GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result) {
  result_clear(result);
  if (!context || !out) {
    return result_done(result, GMARK_CSS_E_INVALID);
  }
  if ((block && css_block_registry(block) != context->registry) || (parent && parent->cc != context)) {
    if (result) {
      result->detail = "the block or the parent style was made for another registry or context";
    }
    return result_done(result, GMARK_CSS_E_INVALID);
  }
  css_state st;
  state_init(&st, context, result);
  st.block = block;
  st.parent = parent;
  st.element = element;
  st.iface = iface;
  st.roll = roll;
  st.try_env = try_env;
  st.pseudo = pseudo;
  st.of_pseudo = of_pseudo;
  st.box_elsewhere = box_elsewhere;
  st.quirks = quirks;
  st.query = query;
  st.query_parent = query ? query_parent : NULL;
  GMARK_CSS_Computed_Style * style = style_new(context);
  GMARK_Allocator a = context->alloc;
  if (!style) {
    return result_done(result, GMARK_CSS_E_OOM);
  }
  style->quirks = quirks;
  style->backdrop = backdrop;
  st.style = style;
  st.done = gmark_allocator_calloc(&a, context->nprops ? context->nprops : 1, 1);
  st.busy = gmark_allocator_calloc(&a, context->nprops ? context->nprops : 1, 1);
  st.own = gmark_allocator_calloc(&a, context->nprops ? context->nprops : 1, sizeof *st.own);
  if (!st.done || !st.busy || !st.own) {
    gmark_allocator_free(&a, st.done);
    gmark_allocator_free(&a, st.busy);
    gmark_allocator_free(&a, st.own);
    gmark_css_computed_free(style);
    return result_done(result, GMARK_CSS_E_OOM);
  }
  const css_cq_subject was = css_cq_subject_set((css_cq_subject){element, pseudo});
  /* the computation of a `style()` query's value is the container's; any other keeps the pseudo-element the style is of */
  css_cq_style_pseudo outer = {NULL, NULL};
  if (query) {
    outer = css_cq_style_pseudo_set(outer);
  }
  /* text a computation writes is read again by it, and is never shown: every number keeps its digits */
  css_exact_numbers_enter();
  GMARK_CSS_Status status = run_pipeline(&st);
  css_exact_numbers_leave();
  if (query) {
    css_cq_style_pseudo_set(outer);
  }
  css_cq_subject_set(was);
  if (result) {
    result->work = st.work;
    css_sub_report(st.sub, result);
  }
  css_sub_free(st.sub);
  for (size_t i = 0; i < st.nshort; i++) {
    gmark_css_longhand_list_free(st.shorts[i].list);
    for (size_t k = 0; k < st.shorts[i].ncycle; k++) {
      gmark_css_longhand_list_free(st.shorts[i].cycle[k]);
    }
    gmark_allocator_free(&a, st.shorts[i].cycle);
  }
  gmark_allocator_free(&a, st.shorts);
  gmark_allocator_free(&a, st.done);
  gmark_allocator_free(&a, st.busy);
  gmark_allocator_free(&a, st.own);
  if (status != GMARK_CSS_OK) {
    gmark_css_computed_free(style);
    return result_done(result, status);
  }
  *out = style;
  return result_done(result, GMARK_CSS_OK);
}

GMARK_CSS_Status gmark_css_compute_element(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Element_Interface * iface,
    const GMARK_CSS_Declaration_Source * source, GMARK_CSS_Element_Handle element, bool quirks, GMARK_CSS_Computed_Style ** out,
    GMARK_CSS_Compute_Result * result) {
  result_clear(result);
  if (!context || !iface || !source || !source->declarations || !element || !out) {
    return result_done(result, GMARK_CSS_E_INVALID);
  }
  GMARK_CSS_Element_Result er;
  GMARK_CSS_Element_Callback need[] = {GMARK_CSS_ELEMENT_CB_INHERITANCE_PARENT};
  GMARK_CSS_Status st = gmark_css_element_check(iface, need, 1, &er);
  if (st != GMARK_CSS_OK) {
    if (result) {
      css_copy_name(result->name, sizeof result->name, st == GMARK_CSS_E_UNSUPPORTED ? "parent" : "");
      result->detail = "the element table needs an inheritance_parent or a parent callback";
    }
    return result_done(result, st);
  }
  GMARK_Allocator a = context->alloc;
  size_t cap = 16, n = 0;
  GMARK_CSS_Element_Handle * chain = gmark_allocator_malloc(&a, cap * sizeof *chain);
  if (!chain) {
    return result_done(result, GMARK_CSS_E_OOM);
  }
  GMARK_CSS_Element_Handle e = element;
  while (e) {
    if (n == context->options.max_element_depth) {
      gmark_allocator_free(&a, chain);
      if (result) {
        result->depth = n;
      }
      return result_done(result, GMARK_CSS_E_LIMIT_ELEMENTS);
    }
    if (n == cap) {
      if (cap > SIZE_MAX / 2 / sizeof *chain) {
        gmark_allocator_free(&a, chain);
        return result_done(result, GMARK_CSS_E_OOM);
      }
      GMARK_CSS_Element_Handle * grown = gmark_allocator_realloc(&a, chain, cap * 2 * sizeof *chain);
      if (!grown) {
        gmark_allocator_free(&a, chain);
        return result_done(result, GMARK_CSS_E_OOM);
      }
      chain = grown;
      cap *= 2;
    }
    chain[n++] = e;
    GMARK_CSS_Element_Handle next = NULL;
    st = gmark_css_element_get_inheritance_parent(iface, e, &next, NULL);
    if (st != GMARK_CSS_OK) {
      gmark_allocator_free(&a, chain);
      return result_done(result, st);
    }
    e = next;
  }
  GMARK_CSS_Computed_Style * prev = NULL;
  size_t work = 0;
  for (size_t i = n; i-- > 0;) {
    const GMARK_CSS_Declaration_Block * block = NULL;
    st = source->declarations(source->user, chain[i], &block);
    GMARK_CSS_Computed_Style * cur = NULL;
    GMARK_CSS_Compute_Result r;
    if (st == GMARK_CSS_OK) {
      st = compute_style_with(context, block, prev, chain[i], iface, NULL, false, false, false, false, quirks, false, NULL, NULL, &cur, &r);
      work += r.work;
      if (st != GMARK_CSS_OK && result) {
        *result = r;
      }
    }
    gmark_css_computed_free(prev);
    prev = cur;
    if (st != GMARK_CSS_OK) {
      gmark_allocator_free(&a, chain);
      if (result) {
        result->depth = n - 1 - i;
        result->work = work;
      }
      return result_done(result, st);
    }
  }
  gmark_allocator_free(&a, chain);
  if (result) {
    result->work = work;
    result->depth = n;
  }
  *out = prev;
  return result_done(result, GMARK_CSS_OK);
}

/* ---- serialization of a style ----------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_css_computed_serialize(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property,
    const GMARK_CSS_Serialize_Options * options, const GMARK_Tree_Sink * sink) {
  const GMARK_CSS_Value_Set * set = NULL;
  GMARK_CSS_Status st = gmark_css_computed_value(style, property, &set);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
  if (!root) {
    return sink && sink->write ? GMARK_CSS_OK : GMARK_CSS_E_INVALID;
  }
  return gmark_css_serialize_value(root, options, sink);
}
