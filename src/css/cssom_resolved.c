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
 * Resolved values (CSS Object Model, section 9): the block of a computed declaration.
 *
 * "The resolved value for a given longhand property can be determined as follows": the computed value, except for the properties that tools/css/resolved_value.tsv lists, each with
 * the sentence of the served text that says so. The categories are cssom_computed_internal.h's. A used value is a fact about a laid out box; the layout interface of the document
 * (css_cssom_core.h) answers it, and without an answer the computed value stands in and the origin says `ABSENT_LAYOUT`. The colors need no layout: the used value of a color is the
 * computed value with `currentcolor` replaced by the element's `color`, and is made here.
 *
 * The declarations are the supported longhands in lexicographic order (served step 5), then the custom properties whose computed value is not the guaranteed-invalid value.
 */

#include <stdlib.h>
#include <string.h>

#include "css_color_compute.h"
#include "css_compute_internal.h"
#include "css_internal.h"
#include "css_shorthand_internal.h"
#include "cssom_computed_internal.h"
#include "cssom_resolved_tables.h"

css_resolved_category css_resolved_lookup(const char * name, size_t length) {
  size_t lo = 0, hi = CSS_RESOLVED_ROW_COUNT;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    const css_resolved_row * r = &css_resolved_rows[mid];
    const size_t n = length < r->length ? length : r->length;
    int c = memcmp(name, r->name, n);
    if (c == 0) {
      c = length < r->length ? -1 : length > r->length ? 1 : 0;
    }
    if (c == 0) {
      return (css_resolved_category)r->category;
    }
    if (c < 0) {
      hi = mid;
    }
    else {
      lo = mid + 1;
    }
  }
  return CSS_RESOLVED_COMPUTED;
}

size_t css_resolved_row_count(void) {
  return CSS_RESOLVED_ROW_COUNT;
}

/* ---- helpers -------------------------------------------------------------------------------------------------------------------------------------- */

/// The order of the declarations: lexicographic, the names of vendor-prefixed properties (they begin with `-`) after the others, as both browsers list them (the probe of the stage:
/// the served text says "lexicographical order" and does not say where a hyphen sorts).
static int longhand_cmp(const void * a, const void * b) {
  const css_longhand * x = a;
  const css_longhand * y = b;
  const bool xd = x->length && x->name[0] == '-', yd = y->length && y->name[0] == '-';
  if (xd != yd) {
    return xd ? 1 : -1;
  }
  const size_t n = x->length < y->length ? x->length : y->length;
  const int c = memcmp(x->name, y->name, n);
  if (c) {
    return c;
  }
  return x->length < y->length ? -1 : x->length > y->length ? 1 : 0;
}

/// The longhands in the order of the declarations, made at the first resolved read of a document and kept: the registry does not change.
static GMARK_CSS_Status longhands_ready(css_core * core, css_cmps * cs) {
  if (cs->longhands) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Registry * reg = core->registry;
  const size_t nprops = gmark_css_registry_property_count(reg);
  css_longhand * list = gmark_allocator_calloc(&core->alloc, nprops + 1, sizeof *list);
  if (!list) {
    return GMARK_CSS_E_OOM;
  }
  size_t n = 0;
  for (size_t i = 0; i < nprops; i++) {
    const GMARK_CSS_Property_Id id = (GMARK_CSS_Property_Id)(i + 1);
    GMARK_CSS_Property_Info info;
    if (!gmark_css_registry_property_info(reg, id, &info) || (info.flags & (GMARK_CSS_PROP_SHORTHAND | GMARK_CSS_PROP_ALIAS | GMARK_CSS_PROP_CUSTOM))) {
      continue;
    }
    list[n].id = id;
    list[n].name = info.name;
    list[n].length = info.name_length;
    list[n].category = (uint8_t)css_resolved_lookup(info.name, info.name_length);
    n++;
  }
  /* lexicographic, the vendor-prefixed names last: the registry's order is that unless the caller registered some */
  qsort(list, n, sizeof *list, longhand_cmp);
  cs->longhands = list;
  cs->nlonghands = n;
  return GMARK_CSS_OK;
}

void css_resolved_forget_longhands(css_core * core, css_cmps * cs) {
  for (size_t i = 0; i < cs->nlonghands; i++) {
    gmark_css_value_set_free(cs->longhands[i].zero);
  }
  gmark_allocator_free(&core->alloc, cs->longhands);
  cs->longhands = NULL;
  cs->nlonghands = 0;
}

/// The computed value of a property written as text; NULL on failure. Free with gmark_css_serialize_buffer_free().
static char * computed_text(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id, size_t * length, GMARK_CSS_Status * status) {
  const GMARK_CSS_Value * root = gmark_css_computed_root(style, id);
  *status = GMARK_CSS_OK;
  if (!root) {
    return NULL;
  }
  char * out = NULL;
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.numbers = GMARK_CSS_NUMBERS_EXACT;   /* the text is read again, not shown */
  *status = gmark_css_serialize_value_buffer(root, &so, &out, length);
  return *status == GMARK_CSS_OK ? out : NULL;
}

static bool text_is(const char * text, size_t length, const char * word) {
  const size_t n = strlen(word);
  return length == n && memcmp(text, word, n) == 0;
}

static bool ident_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || (unsigned char)c >= 0x80;
}

/// Where `currentcolor` (ASCII case-insensitive, a whole identifier) starts in the text at or after `from`; SIZE_MAX for none.
static size_t find_currentcolor(const char * s, size_t n, size_t from) {
  static const char word[] = "currentcolor";
  const size_t w = sizeof word - 1;
  for (size_t i = from; i + w <= n; i++) {
    if (i > 0 && ident_char(s[i - 1])) {
      continue;
    }
    size_t k = 0;
    while (k < w && (char)(s[i + k] | 0x20) == word[k]) {
      k++;
    }
    if (k == w && (i + w == n || !ident_char(s[i + w]))) {
      return i;
    }
  }
  return SIZE_MAX;
}

typedef struct {
  const css_resolve_in * in;
  const GMARK_CSS_Computed_Style * style;
  GMARK_CSS_Property_Id color_id;
  bool display_hidden;     ///< `display` is `none` or `contents`.
  bool positioned;         ///< `position` is not `static`.
  bool grid_container;     ///< `display` makes a grid container box (`grid`, `inline-grid`, their two-keyword forms, and the grid lanes containers `grid-lanes` and `inline-grid-lanes`).
  const GMARK_CSS_Value_Set * color_set;   ///< The used value of `color` (gmark_css_computed_used_color()).
  css_longhand * longhand;         ///< The longhand being resolved.
  bool have_current;               ///< `cur` and `cur_text` are the used value of the element's `color`.
  bool current_tried;
  css_cc_value cur;
  char cur_text[CSS_CC_TEXT_MAX + 1];
  size_t cur_length;
  bool layout_refused;   ///< The last call of `used_value` failed, other than for want of memory: what refuses one property and not the read.
} rctx;

static void rctx_free(rctx * r) {
  (void)r;
}

static GMARK_CSS_Status rctx_init(rctx * r, const css_resolve_in * in, const GMARK_CSS_Computed_Style * style) {
  memset(r, 0, sizeof *r);
  r->in = in;
  r->style = style;
  const GMARK_CSS_Registry * reg = in->core->registry;
  r->color_id = gmark_css_registry_find_property(reg, "color", 5);
  GMARK_CSS_Status st = GMARK_CSS_OK;
  const GMARK_CSS_Property_Id display = gmark_css_registry_find_property(reg, "display", 7);
  if (display) {
    size_t n = 0;
    char * t = computed_text(style, display, &n, &st);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    r->display_hidden = t && (text_is(t, n, "none") || text_is(t, n, "contents"));
    /* "A grid lanes container is a grid container" (Grid 3: `display: grid-lanes | inline-grid-lanes`): its track lists are used values too (the pinned grid-lanes pages read them) */
    r->grid_container = t && (text_is(t, n, "grid") || text_is(t, n, "inline-grid") || text_is(t, n, "block grid") || text_is(t, n, "inline grid") || text_is(t, n, "grid-lanes") ||
        text_is(t, n, "inline-grid-lanes"));
    gmark_css_serialize_buffer_free(NULL, t);
  }
  const GMARK_CSS_Property_Id position = gmark_css_registry_find_property(reg, "position", 8);
  if (position) {
    size_t n = 0;
    char * t = computed_text(style, position, &n, &st);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    r->positioned = t && !text_is(t, n, "static");
    gmark_css_serialize_buffer_free(NULL, t);
  }
  if (r->color_id) {
    /* the used value of `color`: its computed value is the keyword `currentcolor` where the declaration said so ("The currentcolor keyword computes to itself"), and "the used value of currentcolor
       is the resolved inherited value". The style knows it, also for a highlight pseudo-element that inherited the keyword (the inherited value of `color` at the root is `currentColor`, CSS
       Pseudo-Elements 4), whose is the color of the originating element, which is the style the pseudo-element is of. */
    if (gmark_css_computed_used_color(style, &r->color_set) != GMARK_CSS_OK) {
      r->color_set = NULL;
    }
  }
  return GMARK_CSS_OK;
}

/// Read `text` as a value of the property and compute that one value against the element's style, so that it is computed as a declared one is: in the element's units and
/// environment (no other property is computed again). `*out` is the computed set (owned), or NULL when the text is not a value of the property (the computed value then stands).
static GMARK_CSS_Status recompute_text(rctx * r, const GMARK_CSS_Property_Info * info, const char * text, size_t length, GMARK_CSS_Value_Set ** out) {
  css_core * core = r->in->core;
  *out = NULL;
  GMARK_CSS_Property_Value pv;
  memset(&pv, 0, sizeof pv);
  GMARK_CSS_Status st = gmark_css_parse_property_text(core->registry, info->name, info->name_length, text, length, NULL, &pv);
  if (st != GMARK_CSS_OK || pv.outcome != GMARK_CSS_PROP_RESULT_VALID || !pv.set) {
    gmark_css_property_value_free(&pv);
    return st;
  }
  GMARK_CSS_Compute_Result res;
  memset(&res, 0, sizeof res);
  const css_cq_resolver * const was = css_computed_cq_begin(core);
  st = css_computed_value_of(r->style, r->in->element, r->in->pseudo != NULL, info->id, pv.set, out, &res);
  css_cq_resolver_set(was);
  if (st != GMARK_CSS_OK) {
    css_computed_note_failure(core, st, res.name, css_name_length(res.name, sizeof res.name), res.property);
  }
  gmark_css_property_value_free(&pv);
  return st;
}

/// The used value of the element's `color`, which `currentcolor` is in every other property (Color 4, 15.5: "In any other property, its used value is the used value of the color
/// property on the same element"): its text, and the color for the mixes that hold `currentcolor`.
static void current_color(rctx * r) {
  if (r->current_tried) {
    return;
  }
  r->current_tried = true;
  const GMARK_CSS_Value * root = r->color_set ? gmark_css_value_set_root(r->color_set) : NULL;
  if (!root || root->kind != GMARK_CSS_VAL_COLOR || !root->color || (root->flags & GMARK_CSS_VFLAG_COLOR_UNRESOLVED)) {
    return;
  }
  css_color_ctx cx;
  memset(&cx, 0, sizeof cx);
  cx.alloc = &r->in->core->alloc;
  cx.scheme = GMARK_CSS_SCHEME_LIGHT;
  bool done = false;
  if (css_color_compute(&cx, root->color, &r->cur, &done) != GMARK_CSS_OK || !done) {
    return;
  }
  /* the computed value of `color` is already the sRGB color a name names (Color 4: "The computed and used value is the corresponding sRGB color"), so its text is the used value */
  if (root->text.data && root->text.length <= CSS_CC_TEXT_MAX) {
    r->cur_length = root->text.length;
    memcpy(r->cur_text, root->text.data, r->cur_length);
    r->cur_text[r->cur_length] = '\0';
  }
  else {
    return;
  }
  r->have_current = true;
}

/// Whether a color node is one whose used value is not what the computed value is written as.
static bool color_needs_use(const rctx * r, const GMARK_CSS_Value * v) {
  const GMARK_CSS_Color * c = v->color;
  if (v->kind != GMARK_CSS_VAL_COLOR || !c) {
    return false;
  }
  if (c->kind == GMARK_CSS_COLOR_KEYWORD) {
    return c->keyword == GMARK_CSS_COLOR_KW_CURRENTCOLOR;
  }
  (void)r;
  return v->text.data && find_currentcolor(v->text.data, v->text.length, 0) != SIZE_MAX;
}

typedef struct {
  const GMARK_CSS_Value * src;
  size_t i;
  GMARK_CSS_Value * kids;
  bool changed;
} uc_frame;

static bool has_kids(const GMARK_CSS_Value * v) {
  return v->children && v->child_count > 0;
}

/// A color of the legacy syntax (`rgb()`, `hsl()`) as it is serialized: commas between the channels and the alpha after a comma in `rgba()` / `hsla()`, where the computed color
/// text (css_color_value_text()) writes the modern `rgb(r g b / a)`. `text` is `n` bytes; the result is NUL-terminated in `out` (at least 2 * n + 4 bytes), and its length returned.
static size_t legacy_color_text(const char * text, size_t n, char * out) {
  size_t o = 0;
  const bool alpha = memchr(text, '/', n) != NULL;
  size_t i = 0;
  while (i < n && text[i] != '(') {
    out[o++] = text[i++];
  }
  if (alpha) {
    out[o++] = 'a';
  }
  while (i < n) {
    if (text[i] == ' ' && i + 2 < n && text[i + 1] == '/' && text[i + 2] == ' ') {
      out[o++] = ',';
      out[o++] = ' ';
      i += 3;
    }
    else if (text[i] == ' ') {
      out[o++] = ',';
      out[o++] = ' ';
      i++;
    }
    else {
      out[o++] = text[i++];
    }
  }
  out[o] = '\0';
  return o;
}

/// A color node as its used value: a new node with the text of the used color.
static GMARK_CSS_Status use_color_leaf(rctx * r, css_vb * vb, const GMARK_CSS_Value * src, GMARK_CSS_Value * out, bool * changed) {
  const GMARK_CSS_Color * c = src->color;
  char buf[CSS_CC_TEXT_MAX + 1];
  const char * rep = NULL;
  size_t rl = 0;
  if (c->kind == GMARK_CSS_COLOR_KEYWORD) {
    /* a name and `transparent` are computed to their sRGB color already; `currentcolor` is the element's used color */
    if (c->keyword == GMARK_CSS_COLOR_KW_CURRENTCOLOR) {
      current_color(r);
      if (r->have_current) {
        rep = r->cur_text;
        rl = r->cur_length;
      }
    }
  }
  else {
    /* a mix, a relative color or a light-dark() that holds currentcolor: computed again with the element's color in its place */
    current_color(r);
    if (r->have_current) {
      css_color_ctx cx;
      memset(&cx, 0, sizeof cx);
      cx.alloc = &r->in->core->alloc;
      /* the element's color scheme and its environment's system colors, as the computed value of a mix without currentcolor has them */
      css_state state;
      css_computed_color_environment(r->style, r->in->element, r->in->pseudo != NULL, &state, &cx);
      cx.has_current = true;
      cx.current = r->cur;
      cx.current_anywhere = true;
      css_cc_value v;
      bool done = false;
      const GMARK_CSS_Status st = css_color_compute(&cx, c, &v, &done);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      if (done) {
        rl = css_color_value_text(&v, buf, NULL);
        rep = buf;
        if (v.legacy && (strncmp(buf, "rgb(", 4) == 0 || strncmp(buf, "hsl(", 4) == 0)) {
          char legacy[2 * CSS_CC_TEXT_MAX + 8];
          const size_t ll = legacy_color_text(buf, rl, legacy);
          if (ll < sizeof buf) {
            memcpy(buf, legacy, ll + 1);
            rl = ll;
          }
        }
      }
    }
  }
  if (!rep) {
    return GMARK_CSS_OK;
  }
  const char * text = css_vb_str(vb, rep, rl);
  if (!text) {
    return vb->status;
  }
  *out = *src;
  out->text.data = text;
  out->text.length = rl;
  out->color = NULL;   /* the text is the value: the color is the computed one */
  out->flags &= ~(uint32_t)GMARK_CSS_VFLAG_COLOR_UNRESOLVED;
  *changed = true;
  return GMARK_CSS_OK;
}

/// The used value of the colors in a computed value (Color 4, 15: "The resolved value of a <color> is its used value"; 16.2: "For the computed and used value, the corresponding
/// sRGB value is used"): a keyword (`red`, `transparent`) is its sRGB color, `currentcolor` is the element's color, and a mix or a relative color that held `currentcolor` is
/// computed with it. The tree is copied without recursion, as the computed layer copies one: what does not change is shared with the set it came from. `*out` is the new set
/// (owned), or NULL when no color of the value changes. `auto_is_current` makes the keyword `auto` the current color.
static GMARK_CSS_Status use_colors(rctx * r, const GMARK_CSS_Value_Set * set, bool auto_is_current, GMARK_CSS_Value_Set ** out) {
  css_core * core = r->in->core;
  *out = NULL;
  bool substituted = false;
  if (auto_is_current) {
    const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
    if (root && root->kind == GMARK_CSS_VAL_KEYWORD && root->text.length == 4 && memcmp(root->text.data, "auto", 4) == 0 && r->color_set) {
      set = r->color_set;   /* the used value of auto is the current color: both browsers answer so */
      substituted = true;
    }
  }
  const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
  if (!root) {
    return GMARK_CSS_OK;
  }
  /* is there anything to change? */
  GMARK_Allocator alloc = core->alloc;
  size_t cap = 16, top = 0;
  const GMARK_CSS_Value ** stack = gmark_allocator_malloc(&alloc, cap * sizeof *stack);
  if (!stack) {
    return GMARK_CSS_E_OOM;
  }
  bool need = false;
  stack[top++] = root;
  while (top && !need) {
    const GMARK_CSS_Value * v = stack[--top];
    if (color_needs_use(r, v)) {
      need = true;
      break;
    }
    if (has_kids(v)) {
      if (top + v->child_count > cap) {
        size_t grown = cap;
        while (grown < top + v->child_count) {
          grown *= 2;
        }
        const GMARK_CSS_Value ** bigger = gmark_allocator_realloc(&alloc, (void *)stack, grown * sizeof *stack);
        if (!bigger) {
          gmark_allocator_free(&alloc, (void *)stack);
          return GMARK_CSS_E_OOM;
        }
        stack = bigger;
        cap = grown;
      }
      for (size_t k = 0; k < v->child_count; k++) {
        stack[top++] = &v->children[k];
      }
    }
  }
  gmark_allocator_free(&alloc, (void *)stack);
  if (!need) {
    if (substituted) {
      *out = gmark_css_value_set_retain(set);   /* the element's color, which needs nothing, is the used value of `auto` */
    }
    return GMARK_CSS_OK;
  }
  css_vb vb;
  if (!css_vb_begin(&vb, &alloc, 0)) {
    return GMARK_CSS_E_OOM;
  }
  uc_frame * frames = NULL;
  size_t nframes = 0, capframes = 0;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  GMARK_CSS_Value result;
  bool changed = false;
  memset(&result, 0, sizeof result);
  if (!has_kids(root)) {
    status = use_color_leaf(r, &vb, root, &result, &changed);
  }
  else {
    capframes = 16;
    frames = gmark_allocator_malloc(&alloc, capframes * sizeof *frames);
    if (!frames) {
      status = GMARK_CSS_E_OOM;
    }
    else {
      frames[0] = (uc_frame){root, 0, NULL, false};
      nframes = 1;
    }
    while (status == GMARK_CSS_OK && nframes) {
      uc_frame * f = &frames[nframes - 1];
      if (f->i < f->src->child_count) {
        const GMARK_CSS_Value * kid = &f->src->children[f->i];
        if (has_kids(kid)) {
          if (nframes == capframes) {
            if (capframes > SIZE_MAX / 2 / sizeof *frames) {
              status = GMARK_CSS_E_OOM;
              break;
            }
            uc_frame * grown = gmark_allocator_realloc(&alloc, frames, capframes * 2 * sizeof *frames);
            if (!grown) {
              status = GMARK_CSS_E_OOM;
              break;
            }
            frames = grown;
            capframes *= 2;
            f = &frames[nframes - 1];
          }
          frames[nframes++] = (uc_frame){kid, 0, NULL, false};
          continue;
        }
        GMARK_CSS_Value kres;
        bool kchanged = false;
        memset(&kres, 0, sizeof kres);
        if (color_needs_use(r, kid)) {
          status = use_color_leaf(r, &vb, kid, &kres, &kchanged);
          if (status != GMARK_CSS_OK) {
            break;
          }
        }
        if (kchanged) {
          if (!f->kids) {
            f->kids = css_vb_values(&vb, f->src->child_count);
            if (!f->kids) {
              status = vb.status;
              break;
            }
            memcpy(f->kids, f->src->children, f->src->child_count * sizeof *f->kids);
          }
          f->kids[f->i] = kres;
          f->changed = true;
        }
        f->i++;
        continue;
      }
      GMARK_CSS_Value done = *f->src;
      const bool node_changed = f->changed;
      if (node_changed) {
        done.children = f->kids;
      }
      nframes--;
      if (nframes == 0) {
        result = done;
        changed = node_changed;
        break;
      }
      uc_frame * parent = &frames[nframes - 1];
      if (node_changed) {
        if (!parent->kids) {
          parent->kids = css_vb_values(&vb, parent->src->child_count);
          if (!parent->kids) {
            status = vb.status;
            break;
          }
          memcpy(parent->kids, parent->src->children, parent->src->child_count * sizeof *parent->kids);
        }
        parent->kids[parent->i] = done;
        parent->changed = true;
      }
      parent->i++;
    }
  }
  gmark_allocator_free(&alloc, frames);
  if (status == GMARK_CSS_OK && vb.status != GMARK_CSS_OK) {
    status = vb.status;
  }
  if (status != GMARK_CSS_OK || !changed) {
    css_vb_abort(&vb);
    return status;
  }
  GMARK_CSS_Value * rv = css_vb_value(&vb);
  if (!rv || !css_vb_dep(&vb, set)) {
    status = vb.status ? vb.status : GMARK_CSS_E_OOM;
    css_vb_abort(&vb);
    return status;
  }
  *rv = result;
  GMARK_CSS_Value_Set * made = css_vb_finish(&vb, rv);
  if (!made) {
    return GMARK_CSS_E_OOM;
  }
  *out = made;
  return GMARK_CSS_OK;
}

/// The computed value of `0px` for a longhand: an absolute length computes to itself (Values 4) whatever the element, so it is parsed once for the document and not computed.
static GMARK_CSS_Status zero_px(rctx * r, const GMARK_CSS_Property_Info * info, GMARK_CSS_Value_Set ** out) {
  *out = NULL;
  css_longhand * l = r->longhand;
  if (!l->zero) {
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    const GMARK_CSS_Status st = gmark_css_parse_property_text(r->in->core->registry, info->name, info->name_length, "0px", 3, NULL, &pv);
    if (st == GMARK_CSS_OK && pv.outcome == GMARK_CSS_PROP_RESULT_VALID && pv.set) {
      l->zero = gmark_css_value_set_retain(pv.set);
    }
    gmark_css_property_value_free(&pv);
    if (!l->zero) {
      return st;
    }
  }
  *out = gmark_css_value_set_retain(l->zero);
  return GMARK_CSS_OK;
}

/// Whether a computed length is the length zero (a calculation that is not a number yet is not).
static bool zero_length(const GMARK_CSS_Value * v) {
  if (v->flags & GMARK_CSS_VFLAG_MATH) {
    return false;
  }
  return v->kind == GMARK_CSS_VAL_ZERO || (v->kind == GMARK_CSS_VAL_DIMENSION && v->number == 0.0);
}

/// Whether an item of a `text-shadow` list is a color, four lengths and maybe `inset` whose fourth length (the spread) is zero.
static bool shadow_has_zero_spread(const GMARK_CSS_Value * item) {
  return item->kind == GMARK_CSS_VAL_LIST && item->child_count >= 5 && item->children[0].kind == GMARK_CSS_VAL_COLOR && zero_length(&item->children[4]);
}

/// The item without its spread; `*out` is a node of the set under construction.
static void shadow_without_spread(css_vb * vb, const GMARK_CSS_Value * item, GMARK_CSS_Value * out) {
  GMARK_CSS_Value * kids = css_vb_values(vb, item->child_count - 1);
  if (!kids) {
    return;
  }
  memcpy(kids, item->children, 4 * sizeof *kids);
  memcpy(kids + 4, item->children + 5, (item->child_count - 5) * sizeof *kids);
  *out = *item;
  out->children = kids;
  out->child_count = item->child_count - 1;
}

/// A used `transform-origin` (the layout's set) in the form of the computed one: three components, a depth of zero, written or left out by the layout, marked as one the serialization
/// leaves out (GMARK_CSS_VFLAG_OMITTABLE). `*out` is the new set (owned), or NULL when there is nothing to change.
static GMARK_CSS_Status flat_origin(rctx * r, const GMARK_CSS_Property_Info * info, const GMARK_CSS_Value_Set * set, GMARK_CSS_Value_Set ** out) {
  *out = NULL;
  if (info->name_length != 16 || memcmp(info->name, "transform-origin", 16) != 0) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
  if (!root || root->kind != GMARK_CSS_VAL_LIST || root->child_count < 2 || root->child_count > 3 || (root->child_count == 3 && !zero_length(&root->children[2]))) {
    return GMARK_CSS_OK;
  }
  css_vb vb;
  if (!css_vb_begin(&vb, &r->in->core->alloc, 0)) {
    return GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Value * rv = css_vb_value(&vb);
  GMARK_CSS_Value * kids = css_vb_values(&vb, 3);
  if (!rv || !kids || !css_vb_dep(&vb, set)) {
    const GMARK_CSS_Status status = vb.status ? vb.status : GMARK_CSS_E_OOM;
    css_vb_abort(&vb);
    return status;
  }
  memcpy(kids, root->children, root->child_count * sizeof *kids);
  if (root->child_count == 2) {
    css_v_dimension(&kids[2], 0.0, GMARK_CSS_UNIT_PX);
  }
  css_value_mark_omittable_zero(&kids[2]);
  css_v_list(rv, kids, 3, GMARK_CSS_SEP_SPACE);
  GMARK_CSS_Value_Set * made = css_vb_finish(&vb, rv);
  if (!made) {
    return GMARK_CSS_E_OOM;
  }
  *out = made;
  return GMARK_CSS_OK;
}

/// Whether the property is one whose shorter forms are a prefix of its components (leading_components()).
static bool is_component_list(const GMARK_CSS_Property_Info * info) {
  static const char * const names[] = {"border-spacing", "hyphenate-limit-chars", "text-emphasis-position"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (info->name_length == strlen(names[i]) && memcmp(info->name, names[i], info->name_length) == 0) {
      return true;
    }
  }
  return false;
}

static bool is_word(const GMARK_CSS_Value * v, const char * word) {
  return v->kind == GMARK_CSS_VAL_KEYWORD && text_is(v->text.data, v->text.length, word);
}

/// Whether two computed components are the same length.
static bool same_length(const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  if ((a->flags | b->flags) & GMARK_CSS_VFLAG_MATH) {
    return false;
  }
  if (zero_length(a) || zero_length(b)) {
    return zero_length(a) && zero_length(b);
  }
  return a->kind == b->kind && a->unit == b->unit && a->number == b->number;
}

/// The number of leading components of `root` that say the whole value, when fewer than all of them (else 0): `border-spacing` with one vertical length equal to the horizontal ("If one length
/// is specified, it gives both", Tables 3); `hyphenate-limit-chars`, whose third value "if missing, is the same as the second" and whose second is `auto` when missing (Text 4);
/// `text-emphasis-position`, whose `right` is what an omitted side means (Text Decoration 3).
static size_t leading_components(const GMARK_CSS_Property_Info * info, const GMARK_CSS_Value * root) {
  if (!is_component_list(info) || root->kind != GMARK_CSS_VAL_LIST) {
    return 0;
  }
  const GMARK_CSS_Value * c = root->children;
  if (info->name[0] == 'b') {
    return root->child_count == 2 && same_length(&c[0], &c[1]) ? 1 : 0;
  }
  if (info->name[0] == 't') {
    return root->child_count == 2 && is_word(&c[1], "right") ? 1 : 0;
  }
  if (root->child_count != 3) {
    return 0;
  }
  const bool same_last = (is_word(&c[1], "auto") && is_word(&c[2], "auto")) || (c[1].kind == GMARK_CSS_VAL_NUMBER && c[2].kind == GMARK_CSS_VAL_NUMBER && c[1].number == c[2].number) ||
      (c[1].kind == GMARK_CSS_VAL_INTEGER && c[2].kind == GMARK_CSS_VAL_INTEGER && c[1].number == c[2].number);
  if (!same_last) {
    return 0;
  }
  return is_word(&c[1], "auto") ? 1 : 2;
}

/// The list of the first `n` items of `root` (the item itself when `n` is one), as a new set.
static GMARK_CSS_Status first_items(rctx * r, const GMARK_CSS_Value_Set * set, const GMARK_CSS_Value * root, size_t n, GMARK_CSS_Value_Set ** out) {
  css_vb vb;
  if (!css_vb_begin(&vb, &r->in->core->alloc, 0)) {
    return GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Value * rv = css_vb_value(&vb);
  GMARK_CSS_Value * kids = n > 1 ? css_vb_values(&vb, n) : NULL;
  if (!rv || (n > 1 && !kids) || !css_vb_dep(&vb, set)) {
    const GMARK_CSS_Status status = vb.status ? vb.status : GMARK_CSS_E_OOM;
    css_vb_abort(&vb);
    return status;
  }
  if (n > 1) {
    memcpy(kids, root->children, n * sizeof *kids);
    *rv = *root;
    rv->children = kids;
    rv->child_count = n;
  }
  else {
    *rv = root->children[0];
  }
  GMARK_CSS_Value_Set * made = css_vb_finish(&vb, rv);
  if (!made) {
    return GMARK_CSS_E_OOM;
  }
  *out = made;
  return GMARK_CSS_OK;
}

/// The shortest serialization of the computed value (CSSOM, "serialize a CSS value": "If component values can be omitted or replaced with a shorter representation without changing the
/// meaning of the value, omit/replace them."). `text-shadow` has four lengths as a computed value (Text Decoration 4: "four absolute lengths plus a computed color") and a spread of zero
/// is what none written means, so it is left out; `text-emphasis-style` is a pair, and "If a shape keyword is specified but neither of filled nor open is specified, filled is assumed",
/// so `filled` is left out. `*out` is the new set (owned), or NULL when the value is already the shortest.
static GMARK_CSS_Status shortest_form(rctx * r, const GMARK_CSS_Property_Info * info, const GMARK_CSS_Value_Set * set, GMARK_CSS_Value_Set ** out) {
  *out = NULL;
  const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
  if (!root || root->kind != GMARK_CSS_VAL_LIST) {
    return GMARK_CSS_OK;
  }
  const bool emphasis = info->name_length == 19 && memcmp(info->name, "text-emphasis-style", 19) == 0;
  /* lists whose computed value names every component: how many of the leading ones say the same value */
  const size_t kept = leading_components(info, root);
  if (kept) {
    return first_items(r, set, root, kept, out);
  }
  if (is_component_list(info)) {
    return GMARK_CSS_OK;
  }
  bool need = false;
  if (emphasis) {
    need = root->child_count == 2 && root->children[0].kind == GMARK_CSS_VAL_KEYWORD && root->children[0].text.length == 6 && memcmp(root->children[0].text.data, "filled", 6) == 0;
  }
  else if (root->separator == GMARK_CSS_SEP_COMMA) {
    for (size_t i = 0; i < root->child_count && !need; i++) {
      need = shadow_has_zero_spread(&root->children[i]);
    }
  }
  else {
    need = shadow_has_zero_spread(root);
  }
  if (!need) {
    return GMARK_CSS_OK;
  }
  css_vb vb;
  if (!css_vb_begin(&vb, &r->in->core->alloc, 0)) {
    return GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Value * rv = css_vb_value(&vb);
  if (!rv) {
    const GMARK_CSS_Status status = vb.status ? vb.status : GMARK_CSS_E_OOM;
    css_vb_abort(&vb);
    return status;
  }
  if (emphasis) {
    *rv = root->children[1];
  }
  else if (root->separator == GMARK_CSS_SEP_COMMA) {
    GMARK_CSS_Value * kids = css_vb_values(&vb, root->child_count);
    for (size_t i = 0; kids && i < root->child_count; i++) {
      if (shadow_has_zero_spread(&root->children[i])) {
        shadow_without_spread(&vb, &root->children[i], &kids[i]);
      }
      else {
        kids[i] = root->children[i];
      }
    }
    *rv = *root;
    rv->children = kids;
  }
  else {
    shadow_without_spread(&vb, root, rv);
  }
  if (vb.status != GMARK_CSS_OK || !css_vb_dep(&vb, set)) {
    const GMARK_CSS_Status status = vb.status ? vb.status : GMARK_CSS_E_OOM;
    css_vb_abort(&vb);
    return status;
  }
  GMARK_CSS_Value_Set * made = css_vb_finish(&vb, rv);
  if (!made) {
    return GMARK_CSS_E_OOM;
  }
  *out = made;
  return GMARK_CSS_OK;
}

/// Ask the layout for the used value. `*out` is the set (owned) when the layout gave one; `*asked` says whether the callback exists.
static GMARK_CSS_Status ask_layout(rctx * r, const GMARK_CSS_Property_Info * info, bool * asked, GMARK_CSS_Value_Set ** out) {
  css_core * core = r->in->core;
  *out = NULL;
  *asked = core->has_layout && core->layout.used_value;
  if (!*asked) {
    return GMARK_CSS_OK;
  }
  bool applies = false;
  GMARK_CSS_Value_Set * set = NULL;
  core->counters.computed_layout_calls++;
  const GMARK_CSS_Status st = core->layout.used_value(core->layout.user, r->in->element, r->in->pseudo, info->id, &applies, &set);
  r->layout_refused = st != GMARK_CSS_OK && st != GMARK_CSS_E_OOM;
  if (st != GMARK_CSS_OK) {
    css_computed_note_failure(core, st, "used_value", 10, info->id);
    return st;
  }
  if (applies && set) {
    *out = set;
  }
  else {
    gmark_css_value_set_free(set);
  }
  return GMARK_CSS_OK;
}

/// Whether the property's computed value is exactly this word.
static bool computed_is(const rctx * r, const char * property, size_t property_length, const char * word, GMARK_CSS_Status * st) {
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(r->in->core->registry, property, property_length);
  *st = GMARK_CSS_OK;
  if (!id) {
    return false;
  }
  size_t n = 0;
  char * t = computed_text(r->style, id, &n, st);
  const bool yes = t && text_is(t, n, word);
  gmark_css_serialize_buffer_free(NULL, t);
  return yes;
}

/// "the resolved value of auto for animation-duration is 0s" when `animation-timeline` is `auto`.
static GMARK_CSS_Status animation_duration(rctx * r, const GMARK_CSS_Property_Info * info, GMARK_CSS_Value_Set ** out) {
  css_core * core = r->in->core;
  *out = NULL;
  GMARK_CSS_Status st;
  if (!computed_is(r, "animation-timeline", 18, "auto", &st) || st != GMARK_CSS_OK) {
    return st;
  }
  size_t n = 0;
  char * text = computed_text(r->style, info->id, &n, &st);
  if (!text) {
    return st;
  }
  char * made = gmark_allocator_malloc(&core->alloc, n * 2 + 8);
  if (!made) {
    gmark_css_serialize_buffer_free(NULL, text);
    return GMARK_CSS_E_OOM;
  }
  size_t w = 0, i = 0;
  bool changed = false;
  while (i <= n) {
    size_t j = i;
    while (j < n && text[j] != ',') {
      j++;
    }
    size_t a = i, b = j;
    while (a < b && text[a] == ' ') {
      a++;
    }
    while (b > a && text[b - 1] == ' ') {
      b--;
    }
    if (b - a == 4 && memcmp(text + a, "auto", 4) == 0) {
      memcpy(made + w, text + i, a - i);
      w += a - i;
      memcpy(made + w, "0s", 2);
      w += 2;
      memcpy(made + w, text + b, j - b);
      w += j - b;
      changed = true;
    }
    else {
      memcpy(made + w, text + i, j - i);
      w += j - i;
    }
    if (j < n) {
      made[w++] = ',';
    }
    i = j + 1;
  }
  gmark_css_serialize_buffer_free(NULL, text);
  made[w] = '\0';
  st = changed ? recompute_text(r, info, made, w, out) : GMARK_CSS_OK;
  gmark_allocator_free(&core->alloc, made);
  return st;
}

/// Whether the display value (a computed one, `flex`, `inline-flex`, `grid`, `inline-grid`, a grid lanes container) makes the box a flex or grid container.
static bool is_flex_or_grid(const char * t, size_t n) {
  static const char * const words[] = {"flex", "inline-flex", "grid", "inline-grid", "block flex", "inline flex", "block grid", "inline grid", "grid-lanes", "inline-grid-lanes"};
  for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
    if (text_is(t, n, words[i])) {
      return true;
    }
  }
  return false;
}

/// "For backwards-compatibility, the resolved value of this keyword is zero for boxes of all [CSS2] display types ... when aspect-ratio is auto. It also resolves to zero when no box is
/// generated." The served text names the display types of the box; both browsers answer 0px for a flex or grid container that is not itself an item, and `auto` for a flex or grid
/// item, so the automatic minimum size stays `auto` for the items of a flex or grid container (a box in the flow of one) and is zero for every other box; and `auto` when `aspect-ratio`
/// is not (the browsers differ there: Firefox follows the sentence).
static GMARK_CSS_Status min_size_auto(rctx * r, const GMARK_CSS_Property_Info * info, GMARK_CSS_Value_Set ** out) {
  *out = NULL;
  GMARK_CSS_Status st;
  size_t n = 0;
  char * t = computed_text(r->style, info->id, &n, &st);
  const bool is_auto = t && text_is(t, n, "auto");
  gmark_css_serialize_buffer_free(NULL, t);
  if (!is_auto) {
    return st;
  }
  bool zero = r->display_hidden;
  if (!zero) {
    st = css_computed_in_display_none(r->in, &zero);   /* "It also resolves to zero when no box is generated": a box in a display: none subtree has none either */
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  if (!zero && computed_is(r, "aspect-ratio", 12, "auto", &st) && st == GMARK_CSS_OK) {
    bool item = false;
    const GMARK_CSS_Registry * reg = r->in->core->registry;
    const GMARK_CSS_Property_Id position = gmark_css_registry_find_property(reg, "position", 8);
    size_t pn = 0;
    char * pt = position ? computed_text(r->style, position, &pn, &st) : NULL;
    const bool out_of_flow = pt && (text_is(pt, pn, "absolute") || text_is(pt, pn, "fixed"));
    gmark_css_serialize_buffer_free(NULL, pt);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    GMARK_CSS_Computed_Style * parent = NULL;
    if (!out_of_flow) {
      st = css_computed_parent_style(r->in, &parent);
      if (st != GMARK_CSS_OK) {
        return st;
      }
    }
    const GMARK_CSS_Property_Id display = gmark_css_registry_find_property(reg, "display", 7);
    if (parent && display) {
      size_t dn = 0;
      char * d = computed_text(parent, display, &dn, &st);
      item = d && is_flex_or_grid(d, dn);
      gmark_css_serialize_buffer_free(NULL, d);
    }
    gmark_css_computed_free(parent);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    zero = !item;
  }
  return zero ? zero_px(r, info, out) : GMARK_CSS_OK;
}

/// "If the border-style corresponding to a given border-width is none or hidden, then the used width is 0" (Backgrounds 3, 4.3), and "the resolved value for the border-width properties is
/// the used value": the computed value keeps its length, which is what a child inherits, and what getComputedStyle() answers is `0px` when the style of the same side makes the width
/// not drawn. The style is the property whose name is the width's with `-width` replaced by `-style` (a logical side has its logical style).
static GMARK_CSS_Status border_width(rctx * r, const GMARK_CSS_Property_Info * info, GMARK_CSS_Value_Set ** out) {
  *out = NULL;
  static const char suffix[] = "-width";
  const size_t sl = sizeof suffix - 1;
  char buf[160];
  if (info->name_length <= sl || info->name_length - sl + 6 >= sizeof buf || memcmp(info->name + info->name_length - sl, suffix, sl) != 0) {
    return GMARK_CSS_OK;
  }
  memcpy(buf, info->name, info->name_length - sl);
  memcpy(buf + info->name_length - sl, "-style", 6);
  const GMARK_CSS_Property_Id style_id = gmark_css_registry_find_property(r->in->core->registry, buf, info->name_length - sl + 6);
  if (!style_id) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Status st;
  size_t n = 0;
  char * t = computed_text(r->style, style_id, &n, &st);
  const bool hidden = t && (text_is(t, n, "none") || text_is(t, n, "hidden"));
  gmark_css_serialize_buffer_free(NULL, t);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  return hidden ? zero_px(r, info, out) : GMARK_CSS_OK;
}

/// `caret-color` and `outline-color`: the used value of `auto` is the current color, as both browsers answer (the probe of the stage; the served text leaves it to the user agent).
static bool auto_is_current(const GMARK_CSS_Property_Info * info) {
  return (info->name_length == 11 && memcmp(info->name, "caret-color", 11) == 0) || (info->name_length == 13 && memcmp(info->name, "outline-color", 13) == 0);
}

/// One longhand: the set to put in the block (`*owned` is set when the caller must free it) and its origin.
static GMARK_CSS_Status resolve_one(rctx * r, const GMARK_CSS_Property_Info * info, const GMARK_CSS_Value_Set * computed, css_resolved_category cat, GMARK_CSS_Value_Set ** owned,
    GMARK_CSSOM_Origin * origin) {
  *owned = NULL;
  *origin = GMARK_CSSOM_ORIGIN_COMPUTED;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  switch (cat) {
  case CSS_RESOLVED_COMPUTED:
  case CSS_RESOLVED_USED_COLOR:
    /* every <color> in a value is resolved to its used value ("The resolved value of a <color> is its used value"), in a property CSSOM lists or not */
    st = use_colors(r, computed, auto_is_current(info), owned);
    *origin = *owned ? GMARK_CSSOM_ORIGIN_USED : GMARK_CSSOM_ORIGIN_COMPUTED;
    return st;
  case CSS_RESOLVED_SHORTEST: {
    st = use_colors(r, computed, auto_is_current(info), owned);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    *origin = *owned ? GMARK_CSSOM_ORIGIN_USED : GMARK_CSSOM_ORIGIN_COMPUTED;
    GMARK_CSS_Value_Set * made = NULL;
    st = shortest_form(r, info, *owned ? *owned : computed, &made);
    if (st != GMARK_CSS_OK) {
      gmark_css_value_set_free(*owned);
      *owned = NULL;
      return st;
    }
    if (made) {
      gmark_css_value_set_free(*owned);   /* the new set holds its own count of what it shares */
      *owned = made;
    }
    return GMARK_CSS_OK;
  }
  case CSS_RESOLVED_OFFSET:
    return css_algo_axis_offsets(r->style->cc, computed, owned);
  case CSS_RESOLVED_ANIMATION_DURATION:
    st = animation_duration(r, info, owned);
    *origin = *owned ? GMARK_CSSOM_ORIGIN_USED : GMARK_CSSOM_ORIGIN_COMPUTED;
    return st;
  case CSS_RESOLVED_BORDER_WIDTH:
    st = border_width(r, info, owned);
    *origin = *owned ? GMARK_CSSOM_ORIGIN_USED : GMARK_CSSOM_ORIGIN_COMPUTED;
    return st;
  case CSS_RESOLVED_MIN_SIZE_AUTO:
    st = min_size_auto(r, info, owned);
    *origin = *owned ? GMARK_CSSOM_ORIGIN_USED : GMARK_CSSOM_ORIGIN_COMPUTED;
    return st;
  case CSS_RESOLVED_USED_IF_APPLIES:
  case CSS_RESOLVED_USED_IF_POSITIONED:
  case CSS_RESOLVED_USED_IF_GRID:
    /* "When an element generates a grid container box, the resolved value ... is the used value": an element that does not is not asked, and its resolved value is the computed value, as the other
       resolved values are ("Any other property: The resolved value is the computed value"; the pinned grid-template-*-neutral-keyframe pages read the track list of a block, and both browsers answer
       the computed value) */
    if (r->display_hidden || (cat == CSS_RESOLVED_USED_IF_POSITIONED && !r->positioned) || (cat == CSS_RESOLVED_USED_IF_GRID && !r->grid_container)) {
      return GMARK_CSS_OK;   /* "Otherwise the resolved value is the computed value" */
    }
    break;
  case CSS_RESOLVED_LINE_HEIGHT: {
    size_t n = 0;
    char * t = computed_text(r->style, info->id, &n, &st);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    const bool normal = t && text_is(t, n, "normal");
    gmark_css_serialize_buffer_free(NULL, t);
    if (normal) {
      return GMARK_CSS_OK;
    }
    /* an absolute length is its own used value: no box is needed to know it (CSS Inline 3: "Computed value: for <length> the absolute length") */
    const GMARK_CSS_Value * root = gmark_css_value_set_root(computed);
    if (root && !(root->flags & GMARK_CSS_VFLAG_MATH) && (root->kind == GMARK_CSS_VAL_ZERO || (root->kind == GMARK_CSS_VAL_DIMENSION && root->unit == GMARK_CSS_UNIT_PX))) {
      *owned = gmark_css_value_set_retain(computed);
      *origin = GMARK_CSSOM_ORIGIN_USED;
      return GMARK_CSS_OK;
    }
    break;
  }
  case CSS_RESOLVED_USED: {
    /* "When the computed value is a <transform-list>, the resolved value is one <matrix()> function or one <matrix3d()> function": `none` is not a list, so its resolved value is the computed value, which
       needs no box (the pinned animation-play-state-005 page reads `none` of a box that has no animation any more) */
    const GMARK_CSS_Value * root = computed ? gmark_css_value_set_root(computed) : NULL;
    if (info->name_length == 9 && memcmp(info->name, "transform", 9) == 0 && root && root->kind == GMARK_CSS_VAL_KEYWORD && root->text.length == 4 && memcmp(root->text.data, "none", 4) == 0) {
      return GMARK_CSS_OK;
    }
    break;
  }
  default:
    break;
  }
  bool asked = false;
  st = ask_layout(r, info, &asked, owned);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!asked) {
    *origin = GMARK_CSSOM_ORIGIN_ABSENT_LAYOUT;
  }
  else if (*owned) {
    *origin = GMARK_CSSOM_ORIGIN_USED;
    GMARK_CSS_Value_Set * made = NULL;
    st = flat_origin(r, info, *owned, &made);
    if (st != GMARK_CSS_OK) {
      gmark_css_value_set_free(*owned);
      *owned = NULL;
      return st;
    }
    if (made) {
      gmark_css_value_set_free(*owned);   /* the new set holds its own count of what it shares */
      *owned = made;
    }
  }
  (void)computed;
  return GMARK_CSS_OK;
}

/* ---- the block ------------------------------------------------------------------------------------------------------------------------------------- */


GMARK_CSS_Status css_resolved_build(const css_resolve_in * in, const GMARK_CSS_Computed_Style * style, GMARK_CSS_Declaration_Block ** out_block, uint8_t ** out_origins,
    size_t * out_norigins, char ** out_untimed_custom,
    css_refused ** out_refused, size_t * out_nrefused) {
  css_core * core = in->core;
  const GMARK_CSS_Registry * reg = core->registry;
  *out_block = NULL;
  *out_origins = NULL;
  *out_norigins = 0;
  *out_untimed_custom = NULL;
  *out_refused = NULL;
  *out_nrefused = 0;
  css_refused * refused = NULL;
  size_t nrefused = 0, refused_cap = 0;
  char * untimed_custom = NULL;
  size_t untimed_length = 0;
  rctx r;
  GMARK_CSS_Status st = rctx_init(&r, in, style);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = longhands_ready(core, in->cs);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const size_t norigins = gmark_css_registry_property_count(reg) + 2;
  uint8_t * origins = gmark_allocator_calloc(&core->alloc, norigins, 1);
  GMARK_CSS_Declaration_Block * block = NULL;
  if (!origins) {
    st = GMARK_CSS_E_OOM;
  }
  else {
    GMARK_CSS_Declaration_Options bo = gmark_css_declaration_options_default();
    bo.allocator = &core->alloc;
    bo.max_declarations = core->config.max_declarations;
    bo.max_output_bytes = core->config.max_output_bytes;
    st = gmark_css_block_new(reg, &bo, &block);
    if (st == GMARK_CSS_OK) {
      st = css_block_room(block, in->cs->nlonghands);
    }
  }
  /* the supported longhands: those that have a computed value */
  for (size_t i = 0; st == GMARK_CSS_OK && i < in->cs->nlonghands; i++) {
    css_longhand * l = &in->cs->longhands[i];
    if (l->id > style->n || !css_style_visible(style, l->id - 1u) || !style->vals[l->id - 1u]) {
      continue;
    }
    const GMARK_CSS_Value_Set * computed = style->vals[l->id - 1u];
    GMARK_CSS_Property_Info info;
    gmark_css_registry_property_info(reg, l->id, &info);
    GMARK_CSS_Value_Set * owned = NULL;
    GMARK_CSSOM_Origin origin = GMARK_CSSOM_ORIGIN_COMPUTED;
    r.longhand = l;
    /* A resolved value that cannot be made refuses its own property and no other (a used value is not inherited, and no other property's resolved value reads it): the failure the callback
       noted is kept with the property, and the note of the last failed read is left as it was, since no read has failed yet */
    const GMARK_CSSOM_Computed_Failure last = in->cs->failure;
    memset(&in->cs->failure, 0, sizeof in->cs->failure);
    r.layout_refused = false;
    st = resolve_one(&r, &info, computed, (css_resolved_category)l->category, &owned, &origin);
    if (st != GMARK_CSS_OK && r.layout_refused) {
      if (nrefused == refused_cap) {
        const size_t cap = refused_cap ? refused_cap * 2u : 8u;
        css_refused * bigger = gmark_allocator_realloc(&core->alloc, refused, cap * sizeof *bigger);
        if (bigger) {
          refused = bigger;
          refused_cap = cap;
        }
      }
      if (nrefused < refused_cap) {
        refused[nrefused].id = l->id;
        refused[nrefused].status = st;
        memcpy(refused[nrefused].callback, in->cs->failure.callback, sizeof refused[nrefused].callback);
        nrefused++;
        st = GMARK_CSS_OK;
      }
      else {
        st = GMARK_CSS_E_OOM;
      }
    }
    if (st != GMARK_CSS_OK) {
      break;   /* the note is the failed read's */
    }
    in->cs->failure = last;
    if (origin == GMARK_CSSOM_ORIGIN_COMPUTED && gmark_css_computed_animation_untimed(style, l->id)) {
      origin = GMARK_CSSOM_ORIGIN_ABSENT_TIMELINE;   /* an animation targets it and the caller gave no time: the underlying value stands */
    }
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    pv.outcome = GMARK_CSS_PROP_RESULT_VALID;
    pv.property = pv.named = l->id;
    pv.set = owned ? owned : (GMARK_CSS_Value_Set *)(uintptr_t)computed;
    st = gmark_css_block_add(block, &pv, false, NULL);
    gmark_css_value_set_free(owned);   /* the block took its own count */
    if (st == GMARK_CSS_OK && l->id < norigins) {
      origins[l->id] = (uint8_t)origin;
    }
  }
  /* the custom properties whose computed value is not the guaranteed-invalid value, in the order of their names */
  for (size_t i = 0; st == GMARK_CSS_OK; i++) {
    GMARK_CSS_String name;
    const GMARK_CSS_Custom_Value * value = NULL;
    if (!gmark_css_computed_custom_at(style, i, &name, &value)) {
      break;
    }
    char * text = NULL;
    size_t len = 0;
    GMARK_CSS_Serialize_Options so;
    memset(&so, 0, sizeof so);
    so.allocator = &core->alloc;
    so.max_output_bytes = core->config.max_output_bytes;
    st = gmark_css_custom_value_text(value, &so, &text, &len);
    if (st != GMARK_CSS_OK) {
      break;
    }
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    st = gmark_css_parse_property_text(reg, name.data, name.length, text, len, NULL, &pv);
    if (st == GMARK_CSS_OK && (pv.outcome == GMARK_CSS_PROP_RESULT_VALID || pv.outcome == GMARK_CSS_PROP_RESULT_PENDING)) {
      /* the parse took the white space off the ends, as a declaration's value is trimmed; the computed value is what substitution made, and has what it left */
      st = css_property_value_keep_text(&pv, text, len);
    }
    gmark_css_serialize_buffer_free(&so, text);
    if (st == GMARK_CSS_OK && (pv.outcome == GMARK_CSS_PROP_RESULT_VALID || pv.outcome == GMARK_CSS_PROP_RESULT_PENDING || pv.outcome == GMARK_CSS_PROP_RESULT_WIDE)) {
      st = gmark_css_block_add_custom(block, name.data, name.length, &pv, false);
    }
    gmark_css_property_value_free(&pv);
    if (st == GMARK_CSS_OK && gmark_css_computed_animation_untimed_custom(style, name.data, name.length)) {
      char * bigger = gmark_allocator_realloc(&core->alloc, untimed_custom, untimed_length + name.length + 2);
      if (!bigger) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      untimed_custom = bigger;
      memcpy(untimed_custom + untimed_length, name.data, name.length);
      untimed_custom[untimed_length + name.length] = '\0';
      untimed_length += name.length + 1;
      untimed_custom[untimed_length] = '\0';
    }
  }
  rctx_free(&r);
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(block);
    gmark_allocator_free(&core->alloc, origins);
    gmark_allocator_free(&core->alloc, untimed_custom);
    gmark_allocator_free(&core->alloc, refused);
    return st;
  }
  *out_refused = refused;
  *out_nrefused = nrefused;
  *out_untimed_custom = untimed_custom;
  *out_block = block;
  *out_origins = origins;
  *out_norigins = norigins;
  return GMARK_CSS_OK;
}
