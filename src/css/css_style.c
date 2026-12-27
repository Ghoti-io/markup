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
 * The computed-style call (css_style.h): the element's attributes and the caller's declaration lists, cascaded and computed.
 */

#include "css_position_try_internal.h"
#include "css_anim_internal.h"
#include "css_cascade_internal.h"
#include "css_compute_internal.h"
#include "css_container_reads.h"
#include "css_cq_unit.h"
#include "css_html_hints_internal.h"
#include "css_html_ua_internal.h"
#include "css_match_internal.h"
#include "css_shorthand_internal.h"

#include <ghoti.io/markup/css/css_atrule.h>
#include <ghoti.io/markup/css/css_color_convert.h>
#include <ghoti.io/markup/css/css_presentation.h>
#include <ghoti.io/markup/css/css_style.h>

#include <string.h>

/** The most diagnostics a style keeps unless the options say another number (candidates.max_diagnostics); the rest are counted. */
#define MAX_KEPT_DIAGNOSTICS 1024u

GMARK_CSS_Style_Options gmark_css_style_options_default(void) {
  GMARK_CSS_Style_Options o;
  memset(&o, 0, sizeof o);
  o.sources = GMARK_CSS_STYLE_PRESENTATION_ATTRIBUTES | GMARK_CSS_STYLE_STYLE_ATTRIBUTE;
  o.presentation = gmark_css_presentation_options_default();
  o.candidates = gmark_css_candidate_options_default();
  o.parse = gmark_css_parse_options_default();
  return o;
}

/* ---- one computation ---------------------------------------------------------------------------- */

typedef struct {
  const GMARK_CSS_Compute_Context * cc;
  const GMARK_CSS_Style_Options * options;
  const GMARK_CSS_Selector_List * box; ///< The fragment box the style is of (`::nth-fragment(n)`), or NULL: its rules are collected beside the element's.
  GMARK_CSS_Compute_Result * res;
  GMARK_CSS_Candidates * set;
  css_style_diag * diag;
  size_t ndiag, capdiag, diag_total;
  uint32_t ordinal; ///< The next `declaration` key.
  size_t work;
  GMARK_CSS_Style_Source hint_source; ///< Where the hints add_html_hint() is given come from (HTML's or MathML's), for its diagnostics.
  bool html_table; ///< The element is an HTML `table` under the Standard's sheet (css_block_set_html_table()).
} build;

static GMARK_CSS_Status fail(build * b, GMARK_CSS_Status status, const char * name, size_t name_length, const char * detail) {
  GMARK_CSS_Compute_Result * r = b->res;
  if (r) {
    r->status = status;
    r->message = gmark_css_status_string(status);
    if (name) {
      char tmp[96];
      size_t n = name_length < sizeof tmp - 1 ? name_length : sizeof tmp - 1;
      memcpy(tmp, name, n);
      tmp[n] = '\0';
      css_copy_name(r->name, sizeof r->name, tmp);
    }
    r->detail = detail;
    r->work = b->work;
  }
  return status;
}

static GMARK_CSS_Status fail_cascade(build * b, GMARK_CSS_Status status, const GMARK_CSS_Cascade_Result * cr) {
  if (b->res) {
    b->res->status = status;
    b->res->message = gmark_css_status_string(status);
    if (cr) {
      css_copy_name(b->res->name, sizeof b->res->name, cr->name);
      b->res->property = cr->property;
      b->res->detail = cr->detail;
    }
    b->res->work = b->work;
  }
  return status;
}

static GMARK_CSS_Status add_diag(build * b, GMARK_CSS_Style_Diagnostic_Kind kind, GMARK_CSS_Style_Source source, size_t entry, const char * name,
    size_t name_length, size_t offset, size_t length, size_t line, size_t column) {
  b->diag_total++;
  /* the bound of the candidate options is the style's too: more are counted and not kept */
  size_t cap = b->options->candidates.max_diagnostics ? b->options->candidates.max_diagnostics : MAX_KEPT_DIAGNOSTICS;
  if (cap > ((size_t)1 << 20)) {
    cap = (size_t)1 << 20;
  }
  if (b->ndiag >= cap) {
    return GMARK_CSS_OK;
  }
  GMARK_Allocator a = b->cc->alloc;
  if (b->ndiag == b->capdiag) {
    const size_t cap = b->capdiag ? b->capdiag * 2 : 8;
    css_style_diag * grown = gmark_allocator_realloc(&a, b->diag, cap * sizeof *grown);
    if (!grown) {
      return GMARK_CSS_E_OOM;
    }
    b->diag = grown;
    b->capdiag = cap;
  }
  char * copy = gmark_allocator_malloc(&a, name_length + 1);
  if (!copy) {
    return GMARK_CSS_E_OOM;
  }
  memcpy(copy, name, name_length);
  copy[name_length] = '\0';
  css_style_diag * d = &b->diag[b->ndiag++];
  d->kind = (int)kind;
  d->source = (int)source;
  d->entry = entry;
  d->name_copy = copy;
  d->name_length = name_length;
  d->offset = offset;
  d->length = length;
  d->line = line;
  d->column = column;
  return GMARK_CSS_OK;
}

/** Add the declarations of a list (a `style` attribute, the body of a rule). */
static uint32_t element_tree_context(const GMARK_CSS_Style_Options * options, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element);

static GMARK_CSS_Status add_list(build * b, const GMARK_CSS_Cascade_Entry * base, const char * text, size_t length, size_t base_offset,
    GMARK_CSS_Style_Source source, size_t entry) {
  GMARK_CSS_Parse_Options po = b->options->parse;
  if (!po.allocator) {
    po.allocator = &b->cc->alloc;
  }
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result pr;
  memset(&pr, 0, sizeof pr);
  GMARK_CSS_Status st = gmark_css_parse_declaration_list(text, length, &po, &tree, &pr);
  if (st != GMARK_CSS_OK) {
    const GMARK_CSS_Status s2 = fail(b, st, NULL, 0, "the declaration list could not be read (a limit of the parse)");
    gmark_css_result_free(&pr);
    return s2;
  }
  b->work += length / 8 + tree->declaration_count;
  GMARK_CSS_Property_Options propo;
  memset(&propo, 0, sizeof propo);
  propo.quirks = b->options->quirks;
  for (size_t i = 0; i < tree->declaration_count && st == GMARK_CSS_OK; i++) {
    const GMARK_CSS_Declaration * d = &tree->declarations[i];
    GMARK_CSS_Cascade_Entry k = *base;
    k.declaration = b->ordinal++;
    GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
    GMARK_CSS_Cascade_Result cr;
    st = gmark_css_candidates_add_declaration(b->set, &k, d, &propo, &outcome, &cr);
    GMARK_CSS_Style_Diagnostic_Kind kind = GMARK_CSS_STYLE_DIAG_INVALID_VALUE;
    bool drop = false;
    if (st == GMARK_CSS_E_UNSUPPORTED) {
      kind = GMARK_CSS_STYLE_DIAG_UNJUDGEABLE;
      drop = true;
      st = GMARK_CSS_OK;
    }
    else if (st != GMARK_CSS_OK) {
      st = fail_cascade(b, st, &cr);
      break;
    }
    else if (outcome == GMARK_CSS_PROP_RESULT_UNKNOWN) {
      kind = GMARK_CSS_STYLE_DIAG_UNKNOWN_PROPERTY;
      drop = true;
    }
    else if (outcome == GMARK_CSS_PROP_RESULT_INVALID) {
      drop = true;
    }
    if (drop) {
      st = add_diag(b, kind, source, entry, d->name.data, d->name.length, base_offset + d->span.offset, d->span.end - d->span.offset, d->span.line,
          d->span.column);
      if (st != GMARK_CSS_OK) {
        fail(b, st, NULL, 0, NULL);
      }
    }
  }
  gmark_css_tree_free(tree);
  gmark_css_result_free(&pr);
  return st;
}

/** Add the declarations of a block as an element's `style` attribute (GMARK_CSS_Style_Options::style_attribute_block): the longhands of one declaration stay one group. */
static GMARK_CSS_Status add_block(build * b, const GMARK_CSS_Cascade_Entry * base, const GMARK_CSS_Declaration_Block * block) {
  const size_t count = gmark_css_block_count(block);
  b->work += count;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  size_t previous = 0;
  uint32_t ordinal = b->ordinal;
  for (size_t i = 0; i < count && st == GMARK_CSS_OK; i++) {
    GMARK_CSS_Declaration_Item it;
    if (!gmark_css_block_item(block, i, &it)) {
      continue;
    }
    if (i == 0 || it.declaration != previous) {
      ordinal = b->ordinal++;
    }
    previous = it.declaration;
    if (it.opaque) {
      GMARK_CSS_Property_Info info;
      if (gmark_css_registry_property_info(b->cc->registry, it.property, &info)) {
        st = add_diag(b, GMARK_CSS_STYLE_DIAG_UNJUDGEABLE, GMARK_CSS_STYLE_SOURCE_STYLE_ATTRIBUTE, 0, info.name, info.name_length, 0, 0, 0, 0);
        if (st != GMARK_CSS_OK) {
          fail(b, st, NULL, 0, NULL);
        }
      }
      continue;
    }
    GMARK_CSS_Cascade_Entry k = *base;
    k.declaration = ordinal;
    k.important = it.important;
    GMARK_CSS_Cascade_Result cr;
    st = css_candidates_add_item(b->set, &k, &it, &cr);
    if (st != GMARK_CSS_OK) {
      st = fail_cascade(b, st, &cr);
    }
  }
  return st;
}

/** Read an attribute through the table of the caller's element interface. */
static GMARK_CSS_Status read_attribute(build * b, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const char * name,
    size_t name_length, GMARK_CSS_String * out, bool * found) {
  GMARK_CSS_String n = {name, name_length};
  GMARK_CSS_Element_Result er;
  const GMARK_CSS_Status st = gmark_css_element_get_attribute(iface, element, NULL, &n, out, found, &er);
  if (st != GMARK_CSS_OK) {
    return fail(b, st, er.callback ? er.callback : "attribute", er.callback ? strlen(er.callback) : 9, "the element interface lacks a callback the style needs");
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status add_presentation_attributes(build * b, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element) {
  const GMARK_CSS_Presentation_Options * po = &b->options->presentation;
  const GMARK_CSS_Presentation_Table * table = po->table ? po->table : gmark_css_presentation_table_svg2();
  GMARK_CSS_Element_Result er;
  GMARK_CSS_String local = {NULL, 0}, ns = {NULL, 0};
  bool have_local = false, have_ns = false;
  GMARK_CSS_Status st = gmark_css_element_get_local_name(iface, element, &local, &have_local, &er);
  if (st != GMARK_CSS_OK) {
    return fail(b, st, er.callback ? er.callback : "local_name", er.callback ? strlen(er.callback) : 10, "the presentation attributes need the element's name");
  }
  st = gmark_css_element_get_namespace_uri(iface, element, &ns, &have_ns, &er);
  if (st != GMARK_CSS_OK) {
    return fail(b, st, er.callback ? er.callback : "namespace_uri", er.callback ? strlen(er.callback) : 13, "the presentation attributes need the element's namespace");
  }
  if (!have_local) {
    return GMARK_CSS_OK; /* an element with no name has no attributes of the table */
  }
  /* the strings of the interface are valid until the next call of a callback: copy the name and the namespace */
  char lbuf[128], nbuf[128];
  if (local.length >= sizeof lbuf || (have_ns && ns.length >= sizeof nbuf)) {
    return GMARK_CSS_OK; /* no element of a table has a name this long */
  }
  memcpy(lbuf, local.data, local.length);
  const size_t ll = local.length;
  size_t nl = 0;
  if (have_ns) {
    memcpy(nbuf, ns.data, ns.length);
    nl = ns.length;
  }
  for (size_t i = 0; i < table->count; i++) {
    const GMARK_CSS_Presentation_Row * row = &table->rows[i];
    if (!css_presentation_applies(row, have_ns ? nbuf : NULL, nl, lbuf, ll)) {
      continue;
    }
    GMARK_CSS_String value = {NULL, 0};
    bool found = false;
    st = read_attribute(b, iface, element, row->attribute, strlen(row->attribute), &value, &found);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (!found) {
      continue;
    }
    GMARK_CSS_Cascade_Entry keys;
    memset(&keys, 0, sizeof keys);
    keys.declaration = b->ordinal++;
    GMARK_CSS_Presentation_Diagnostic pd;
    GMARK_CSS_Cascade_Result cr;
    b->work += value.length / 8 + 1;
    st = gmark_css_candidates_add_presentation(b->set, &keys, row, value.data, value.length, po, &pd, &cr);
    if (st != GMARK_CSS_OK) {
      return fail_cascade(b, st, &cr);
    }
    if (pd.outcome != GMARK_CSS_PRESENTATION_OK) {
      GMARK_CSS_Style_Diagnostic_Kind kind = GMARK_CSS_STYLE_DIAG_INVALID_VALUE;
      if (pd.outcome == GMARK_CSS_PRESENTATION_UNKNOWN_PROPERTY) {
        kind = GMARK_CSS_STYLE_DIAG_UNKNOWN_PROPERTY;
      }
      else if (pd.outcome == GMARK_CSS_PRESENTATION_UNJUDGEABLE) {
        kind = GMARK_CSS_STYLE_DIAG_UNJUDGEABLE;
      }
      st = add_diag(b, kind, GMARK_CSS_STYLE_SOURCE_PRESENTATION, 0, row->attribute, strlen(row->attribute), pd.offset, 0, 0, 0);
      if (st != GMARK_CSS_OK) {
        return fail(b, st, NULL, 0, NULL);
      }
    }
  }
  return GMARK_CSS_OK;
}

/* ---- the presentational hints of HTML attributes --------------------------------------------------------- */

/** One hint into the set: the author presentational hint origin, after the hints that are rules (css_html_hints.h). */
static GMARK_CSS_Status add_html_hint(void * user, const css_html_hint * hint) {
  build * b = user;
  GMARK_CSS_Cascade_Entry keys;
  memset(&keys, 0, sizeof keys);
  keys.origin = GMARK_CSS_ORIGIN_AUTHOR;
  keys.presentational_hint = true;
  keys.sheet = UINT32_MAX; /* among hints the later wins, and the Standard's prose overrides its CSS (a quirks `td nowrap` with a width) */
  keys.declaration = b->ordinal++;
  const char * name = hint->property;
  const size_t name_length = strlen(name);
  b->work += hint->length / 8 + 1;
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &b->cc->alloc;
  GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  bool usable = true;
  if (hint->literal) {
    /* the attribute is the value itself: a keyword of every property, or a function that would be substituted, is no value of it */
    GMARK_CSS_Property_Value pv;
    st = gmark_css_parse_property_text(b->cc->registry, name, name_length, hint->value, hint->length, &po, &pv);
    if (st == GMARK_CSS_OK) {
      usable = pv.outcome == GMARK_CSS_PROP_RESULT_VALID;
      outcome = pv.outcome;
    }
    gmark_css_property_value_free(&pv);
  }
  GMARK_CSS_Cascade_Result cr;
  memset(&cr, 0, sizeof cr);
  if (st == GMARK_CSS_OK && usable) {
    st = gmark_css_candidates_add_text(b->set, &keys, name, name_length, hint->value, hint->length, &po, &outcome, &cr);
  }
  GMARK_CSS_Style_Diagnostic_Kind kind = GMARK_CSS_STYLE_DIAG_INVALID_VALUE;
  if (st == GMARK_CSS_E_UNSUPPORTED) {
    kind = GMARK_CSS_STYLE_DIAG_UNJUDGEABLE;
    usable = false;
    st = GMARK_CSS_OK;
  }
  if (st != GMARK_CSS_OK) {
    return fail_cascade(b, st, &cr);
  }
  if (!usable || outcome == GMARK_CSS_PROP_RESULT_INVALID || outcome == GMARK_CSS_PROP_RESULT_UNKNOWN) {
    if (outcome == GMARK_CSS_PROP_RESULT_UNKNOWN && kind != GMARK_CSS_STYLE_DIAG_UNJUDGEABLE) {
      kind = GMARK_CSS_STYLE_DIAG_UNKNOWN_PROPERTY;
    }
    st = add_diag(b, kind, b->hint_source, 0, hint->attribute, strlen(hint->attribute), 0, 0, 0, 0);
    if (st != GMARK_CSS_OK) {
      return fail(b, st, NULL, 0, NULL);
    }
  }
  return GMARK_CSS_OK;
}

bool css_style_options_quirks(const GMARK_CSS_Style_Options * options) {
  return options->match ? options->match->opt.quirks : options->quirks;
}

static GMARK_CSS_Status add_html_hints(build * b, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element) {
  const char * callback = NULL;
  b->hint_source = GMARK_CSS_STYLE_SOURCE_HTML_HINT;
  const bool quirks = css_style_options_quirks(b->options);
  const GMARK_CSS_Status st = css_html_hints_element(iface, element, b->options->html_hints, quirks, &b->cc->alloc, add_html_hint, b, &callback);
  if (st != GMARK_CSS_OK && (!b->res || b->res->status == GMARK_CSS_OK)) {
    return fail(b, st, callback, callback ? strlen(callback) : 0, callback ? "the element interface lacks a callback the presentational hints need" : NULL);
  }
  return st;
}

/** The presentational hints of MathML Core (css_mathml_hints.c), in the same origin as HTML's. */
static GMARK_CSS_Status add_mathml_hints(build * b, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element) {
  const char * callback = NULL;
  b->hint_source = GMARK_CSS_STYLE_SOURCE_MATHML_HINT;
  const GMARK_CSS_Status st = css_mathml_hints_element(iface, element, b->cc->registry, &b->cc->alloc, add_html_hint, b, &callback);
  if (st != GMARK_CSS_OK && (!b->res || b->res->status == GMARK_CSS_OK)) {
    return fail(b, st, callback, callback ? strlen(callback) : 0, callback ? "the element interface lacks a callback the presentational hints need" : NULL);
  }
  return st;
}

/** What MathML 4 has beyond Core (css_mathml_hints.c), in the same origin. */
static GMARK_CSS_Status add_mathml_extensions(build * b, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element) {
  const char * callback = NULL;
  b->hint_source = GMARK_CSS_STYLE_SOURCE_MATHML_HINT;
  const GMARK_CSS_Status st = css_mathml_extension_element(iface, element, b->options->sources & GMARK_CSS_STYLE_MATHML_EXTENSIONS, &b->cc->alloc, add_html_hint, b, &callback);
  if (st != GMARK_CSS_OK && (!b->res || b->res->status == GMARK_CSS_OK)) {
    return fail(b, st, callback, callback ? strlen(callback) : 0, callback ? "the element interface lacks a callback the extensions of MathML 4 need" : NULL);
  }
  return st;
}

/* ---- highlight inheritance ---------------------------------------------------------------------------- */

/* CSS Pseudo-Elements 4, "Styling Highlights": "The following properties apply to the highlight pseudo-elements: 'color', 'background-color', 'text-decoration' and its associated properties
   (including 'text-underline-position' and 'text-underline-offset'), 'text-shadow', 'stroke-color', 'fill-color', and 'stroke-width', custom properties". */
static const char * const HIGHLIGHT_PROPERTIES[] = {"color", "background-color", "text-decoration-line", "text-decoration-style", "text-decoration-color", "text-decoration-thickness",
    "text-decoration-skip-ink", "text-decoration-trim", "text-underline-position", "text-underline-offset", "text-shadow", "stroke-color", "fill-color", "stroke-width"};

/// Whether the cascade gave the property a value that is its own: "When any supported property is not given a value by the cascade, or given a value of inherit or unset, its specified value is
/// determined by inheritance from the corresponding highlight pseudo-element of its originating element's parent element." The keyword `currentcolor` for `color` is a
/// value of its own, and not `inherit` as elsewhere (Color 4, 4.4): it stands for the color of the layer below, "falling back finally to the colors that would otherwise have been used" ("Styling
/// Highlights"), and the style is as if no other highlight applied (w3c/csswg-drafts issue 6818), so its used value is the originating element's color.
static bool highlight_given(const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id id) {
  GMARK_CSS_Declaration_Item it;
  if (!block || !gmark_css_block_find(block, id, NULL, 0, &it)) {
    return false;
  }
  if (it.outcome == GMARK_CSS_PROP_RESULT_WIDE) {
    return it.wide != GMARK_CSS_WIDE_INHERIT && it.wide != GMARK_CSS_WIDE_UNSET;
  }
  return true;
}

/// Whether a color holds `currentcolor` somewhere inside a function: a `color-mix()` operand, the origin of a relative color or a branch of `light-dark()`. The bare keyword is not one (the
/// highlights below inherit it as the keyword). `depth` bounds the walk: a color nested deeper than the reader allows is not here.
static bool color_holds_currentcolor_inside(const GMARK_CSS_Color * c, size_t depth) {
  if (!c || depth > 5000) {
    return false;
  }
  if (c->kind == GMARK_CSS_COLOR_KEYWORD) {
    return c->keyword == GMARK_CSS_COLOR_KW_CURRENTCOLOR && depth > 0;
  }
  if (color_holds_currentcolor_inside(c->origin, depth + 1)) {
    return true;
  }
  for (size_t i = 0; i < c->item_count; i++) {
    if (color_holds_currentcolor_inside(c->items[i], depth + 1)) {
      return true;
    }
  }
  return false;
}

/// The specified `color` of the block when it has a value of its own that holds `currentcolor` inside a function (and is not `inherit` or `unset`): the set, not retained; else NULL.
static const GMARK_CSS_Value_Set * highlight_own_color_holding_currentcolor(const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id color) {
  GMARK_CSS_Declaration_Item it;
  if (!block || !gmark_css_block_find(block, color, NULL, 0, &it) || it.outcome != GMARK_CSS_PROP_RESULT_VALID || !it.set) {
    return NULL;
  }
  const GMARK_CSS_Value * v = gmark_css_value_set_root(it.set);
  return v && v->kind == GMARK_CSS_VAL_COLOR && color_holds_currentcolor_inside(v->color, 0) ? it.set : NULL;
}

/// The computed `color` of a highlight whose specified `color` is `spec`, for the element whose style is `origin`: the value is computed as the declaration of the highlight's own, which reads
/// `currentcolor` as the originating element's color ("is inherited down the highlight chain unresolved, so that each element resolves currentcolor against its own color").
static GMARK_CSS_Status highlight_color_for(const GMARK_CSS_Compute_Context * cc, GMARK_CSS_Property_Id color, const GMARK_CSS_Value_Set * spec, const GMARK_CSS_Computed_Style * origin,
    GMARK_CSS_Element_Handle element, GMARK_CSS_Value_Set ** out, uint16_t * assumed) {
  GMARK_CSS_Declaration_Options bo = gmark_css_declaration_options_default();
  bo.allocator = &cc->alloc;
  GMARK_CSS_Declaration_Block * tmp = NULL;
  GMARK_CSS_Status st = gmark_css_block_new(cc->registry, &bo, &tmp);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Property_Value pv;
  memset(&pv, 0, sizeof pv);
  pv.outcome = GMARK_CSS_PROP_RESULT_VALID;
  pv.named = color;
  pv.property = color;
  pv.set = (GMARK_CSS_Value_Set *)spec;   /* block_add retains it; pv is not freed */
  st = gmark_css_block_add(tmp, &pv, false, NULL);
  GMARK_CSS_Computed_Style * made = NULL;
  if (st == GMARK_CSS_OK) {
    GMARK_CSS_Compute_Result res;
    memset(&res, 0, sizeof res);
    st = css_compute_style_rolling(cc, tmp, origin, element, NULL, true, true, false, false, origin && origin->quirks, &made, &res, NULL);
  }
  gmark_css_block_free(tmp);
  if (st == GMARK_CSS_OK) {
    *out = gmark_css_value_set_retain(made->vals[color - 1]);
    *assumed = css_style_assumed(made, color);
  }
  gmark_css_computed_free(made);
  return st;
}

/// The computed value of `color` that is the keyword `currentcolor`: the inherited value of `color` of a highlight of the root element, which stands for the originating element's color.
static GMARK_CSS_Status highlight_current_color(const GMARK_CSS_Compute_Context * cc, GMARK_CSS_Property_Id color, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &cc->alloc;
  GMARK_CSS_Property_Value pv;
  memset(&pv, 0, sizeof pv);
  const css_pmeta * m = &cc->meta[color - 1];
  GMARK_CSS_Status st = gmark_css_parse_property_text(cc->registry, m->name, m->name_length, "currentcolor", 12, &po, &pv);
  if (st == GMARK_CSS_OK && (pv.outcome != GMARK_CSS_PROP_RESULT_VALID || !gmark_css_value_set_root(pv.set))) {
    st = GMARK_CSS_E_UNSUPPORTED;
  }
  if (st == GMARK_CSS_OK) {
    *out = gmark_css_value_set_retain(pv.set);
  }
  gmark_css_property_value_free(&pv);
  return st;
}

/// Highlight inheritance (css_style.h, GMARK_CSS_Style_Options::highlight): the supported properties the cascade gave no value take the parent highlight's, or at the root the initial value.
static GMARK_CSS_Status highlight_inherit(const GMARK_CSS_Compute_Context * cc, const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Computed_Style * style,
    const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * origin, GMARK_CSS_Element_Handle element) {
  const GMARK_CSS_Property_Id color = cc->pid[CSS_P_COLOR];
  GMARK_CSS_Property_Id supported[sizeof HIGHLIGHT_PROPERTIES / sizeof *HIGHLIGHT_PROPERTIES];
  for (size_t k = 0; k < sizeof supported / sizeof *supported; k++) {
    supported[k] = gmark_css_registry_find_property(cc->registry, HIGHLIGHT_PROPERTIES[k], strlen(HIGHLIGHT_PROPERTIES[k]));
  }
  if (origin) {
    /* "For any properties not listed above, but which are required to resolve the values of applicable properties, their computed values are copied from those of the originating
       element, ignoring any values specified on the highlight pseudo-element itself." (Custom properties are on the list, and keep what the cascade made of them.) */
    for (GMARK_CSS_Property_Id id = 1; id <= cc->nprops && id <= origin->n && id <= style->n; id++) {
      bool listed = false;
      for (size_t k = 0; k < sizeof supported / sizeof *supported; k++) {
        listed = listed || supported[k] == id;
      }
      if (!listed) {
        GMARK_CSS_Value_Set * copy = gmark_css_value_set_retain(origin->vals[id - 1]);
        gmark_css_value_set_free(style->vals[id - 1]);
        style->vals[id - 1] = copy;
        if (!css_style_set_assumed(style, id, css_style_assumed(origin, id))) {
          return GMARK_CSS_E_OOM;
        }
      }
    }
    style->flow = origin->flow;
    style->effective_zoom = origin->effective_zoom; /* `zoom` is not listed: copied with the rest, and so is the product it gives */
    /* the values of the properties not listed were copied, and so were the initial values that go with them (a parent-dependent one is of a property that is not listed) */
    for (size_t k = 0; k < style->npinit && k < origin->npinit; k++) {
      GMARK_CSS_Value_Set * copy = gmark_css_value_set_retain(origin->pinit[k]);
      gmark_css_value_set_free(style->pinit[k]);
      style->pinit[k] = copy;
    }
  }
  for (size_t k = 0; k < sizeof HIGHLIGHT_PROPERTIES / sizeof *HIGHLIGHT_PROPERTIES; k++) {
    const char * name = HIGHLIGHT_PROPERTIES[k];
    const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(cc->registry, name, strlen(name));
    if (!id || id > cc->nprops) {
      continue;
    }
    if (highlight_given(block, id)) {
      if (id == color && !style->hl_color) {
        /* a color of its own that holds currentcolor: the highlights below inherit it as it was specified */
        const GMARK_CSS_Value_Set * own = highlight_own_color_holding_currentcolor(block, id);
        style->hl_color = own ? gmark_css_value_set_retain(own) : NULL;
      }
      continue;
    }
    GMARK_CSS_Value_Set * set = NULL;
    uint16_t assumed = 0;
    if (parent && id == color && parent->hl_color) {
      /* "inherited down the highlight chain unresolved": the parent's specified color, resolved against this element's own color */
      const GMARK_CSS_Status st = highlight_color_for(cc, id, parent->hl_color, origin, element, &set, &assumed);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      gmark_css_value_set_free(style->hl_color);
      style->hl_color = gmark_css_value_set_retain(parent->hl_color);
    }
    else if (parent) {
      set = gmark_css_value_set_retain(parent->vals[id - 1]);
      assumed = css_style_assumed(parent, id);
    }
    else if (id == color) {
      const GMARK_CSS_Status st = highlight_current_color(cc, id, &set);
      if (st != GMARK_CSS_OK) {
        return st;
      }
    }
    else if (cc->meta[id - 1].initial && !cc->meta[id - 1].initial_dependent && !(cc->meta[id - 1].initial_zoom && style->effective_zoom != 1.0)) {
      set = gmark_css_value_set_retain(cc->meta[id - 1].initial);
    }
    else {
      continue;   /* an initial value that depends on the element: the style's own, computed without a parent value, stands */
    }
    gmark_css_value_set_free(style->vals[id - 1]);
    style->vals[id - 1] = set;
    if (!css_style_set_assumed(style, id, assumed)) {
      return GMARK_CSS_E_OOM;
    }
  }
  if (color) {
    /* the used color of a highlight whose `color` is the keyword (the root's inherits it, "which stands for the originating element's color") is the originating element's */
    const GMARK_CSS_Value_Set * used = NULL;
    uint16_t used_assumed = origin ? origin->used_color_assumed : 0;
    if (!origin || gmark_css_computed_used_color(origin, &used) != GMARK_CSS_OK) {
      used = cc->meta[color - 1].initial;
      used_assumed = 0;
    }
    css_style_set_used_color(style, used, used_assumed);
  }
  return GMARK_CSS_OK;
}

/// Whether the pseudo-element list ends in `::before` or `::after` (`::before`, `::details-content::after`; the single-colon spelling reads as the same simple selector).
static bool is_before_after(const GMARK_CSS_Selector_List * pseudo) {
  if (!pseudo || pseudo->count != 1 || pseudo->complex[0].compound_count != 1 || !pseudo->complex[0].compounds[0].simple_count) {
    return false;
  }
  const GMARK_CSS_Compound * c = &pseudo->complex[0].compounds[0];
  const GMARK_CSS_Simple * s = &c->simples[c->simple_count - 1];
  if (s->kind != GMARK_CSS_SIMPLE_PSEUDO_ELEMENT) {
    return false;
  }
  return (s->name.length == 6 && memcmp(s->name.data, "before", 6) == 0) || (s->name.length == 5 && memcmp(s->name.data, "after", 5) == 0);
}

static bool last_pseudo_is(const GMARK_CSS_Selector_List * pseudo, const char * name) {
  if (!pseudo || pseudo->count != 1 || !pseudo->complex[0].compound_count) {
    return false;
  }
  const GMARK_CSS_Compound * c = &pseudo->complex[0].compounds[pseudo->complex[0].compound_count - 1];
  if (!c->simple_count) {
    return false;
  }
  const GMARK_CSS_Simple * s = &c->simples[c->simple_count - 1];
  const size_t n = strlen(name);
  return s->kind == GMARK_CSS_SIMPLE_PSEUDO_ELEMENT && s->name.length == n && memcmp(s->name.data, name, n) == 0;
}

/// Whether the pseudo-element list ends in `::marker` (`::marker`, `::before::marker`, `::after::marker`).
static bool is_marker(const GMARK_CSS_Selector_List * pseudo) {
  return last_pseudo_is(pseudo, "marker");
}

bool css_style_pseudo_is_backdrop(const GMARK_CSS_Selector_List * pseudo) {
  return last_pseudo_is(pseudo, "backdrop");
}

bool css_style_pseudo_box_is_elsewhere(const GMARK_CSS_Selector_List * pseudo) {
  return last_pseudo_is(pseudo, "scroll-marker") || last_pseudo_is(pseudo, "scroll-marker-group") || last_pseudo_is(pseudo, "scroll-button");
}

bool css_computed_is_list_item(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id display) {
  const GMARK_CSS_Value * root = display ? gmark_css_computed_root(style, display) : NULL;
  if (!root) {
    return false;
  }
  const size_t n = root->kind == GMARK_CSS_VAL_LIST ? root->child_count : 1;
  for (size_t i = 0; i < n; i++) {
    const GMARK_CSS_Value * v = root->kind == GMARK_CSS_VAL_LIST ? &root->children[i] : root;
    if (v->kind == GMARK_CSS_VAL_KEYWORD && v->text.length == 9 && memcmp(v->text.data, "list-item", 9) == 0) {
      return true;
    }
  }
  return false;
}

bool css_computed_marker_inside(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id list_style_position) {
  const GMARK_CSS_Value * root = style && list_style_position ? gmark_css_computed_root(style, list_style_position) : NULL;
  return root && root->kind == GMARK_CSS_VAL_KEYWORD && root->text.length == 6 && memcmp(root->text.data, "inside", 6) == 0;
}

/// The pseudo-elements whose `content` has `none` for its computed initial value. For ::before and ::after (`every` false) a `normal` is `none`: both browsers answer so
/// (css/css-content/computed-value.html: "initial computed value of content for elements is not none", where the pseudo-element's is). For the `::marker` of what is not a list item
/// (`every` true) every value is: "Marker boxes only exist for list items: on any other element, the ::marker pseudo-element's content property must compute to none" (CSS Lists 3).
static GMARK_CSS_Status content_computes_to_none(const GMARK_CSS_Compute_Context * cc, GMARK_CSS_Computed_Style * style, bool every) {
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(cc->registry, "content", 7);
  if (!id || id > cc->nprops || id > style->n || !cc->content_none) {
    return GMARK_CSS_OK;
  }
  /* the value of the initial `normal` here is `none` (gmark_css_computed_is_initial() compares against that) */
  style->content_initial_none = true;
  if (!every && !css_val_is_keyword(gmark_css_value_set_root(style->vals[id - 1]), "normal")) {
    return GMARK_CSS_OK;
  }
  gmark_css_value_set_free(style->vals[id - 1]);
  style->vals[id - 1] = gmark_css_value_set_retain(cc->content_none);
  (void)css_style_set_assumed(style, id, 0);   /* (cannot fail: a mark of 0 allocates nothing) */
  return GMARK_CSS_OK;
}

/// The candidates of one element: the style rules that match it, the presentation attributes, the `style` attribute and the caller's entries. `*early` is set when a failure was reported
/// and the set is already freed (b->set is then NULL); on another failure the set is left for the caller to free.
/** One declaration of a user-agent rule the Standard states in prose (css_html_ua_internal.h) into the set: user-agent origin, after the rules of the sheets. */
static GMARK_CSS_Status add_ua_prose(void * user, const char * property, const char * value, unsigned class_count, unsigned type_count) {
  build * b = user;
  if (!property) {
    b->html_table = true;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Cascade_Entry keys;
  memset(&keys, 0, sizeof keys);
  keys.origin = GMARK_CSS_ORIGIN_USER_AGENT;
  keys.specificity = gmark_css_specificity_make(0, class_count, type_count);
  keys.sheet = UINT32_MAX;
  keys.declaration = b->ordinal++;
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &b->cc->alloc;
  GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
  GMARK_CSS_Cascade_Result cr;
  memset(&cr, 0, sizeof cr);
  b->work++;
  const GMARK_CSS_Status st = gmark_css_candidates_add_text(b->set, &keys, property, strlen(property), value, strlen(value), &po, &outcome, &cr);
  return st == GMARK_CSS_OK ? st : fail_cascade(b, st, &cr);
}

/** The user-agent `!important` declaration `overlay: auto` of an element in the top layer: attached to the element, so that it is over the `* { overlay: none !important }` of the sheet. */
static GMARK_CSS_Status add_top_layer_rule(build * b, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element) {
  bool in_top_layer = false;
  GMARK_CSS_Status st = gmark_css_element_get_top_layer(iface, element, &in_top_layer, NULL);
  if (st != GMARK_CSS_OK) {
    return fail(b, st, "top_layer", 9, NULL);
  }
  if (!in_top_layer || !b->cc->pid[CSS_P_OVERLAY]) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Cascade_Entry keys;
  memset(&keys, 0, sizeof keys);
  keys.origin = GMARK_CSS_ORIGIN_USER_AGENT;
  keys.important = true;
  keys.element_attached = true;
  keys.context = element_tree_context(b->options, iface, element);
  keys.names_context = keys.context;
  keys.declaration = b->ordinal++;
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &b->cc->alloc;
  GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
  GMARK_CSS_Cascade_Result cr;
  memset(&cr, 0, sizeof cr);
  b->work++;
  st = gmark_css_candidates_add_text(b->set, &keys, "overlay", 7, "auto", 4, &po, &outcome, &cr);
  return st == GMARK_CSS_OK ? st : fail_cascade(b, st, &cr);
}

/// The declarations of a position option, in the position fallback origin: the `@position-try` rule's, or the one `position-area`.
static GMARK_CSS_Status add_position_option(build * b, const GMARK_CSS_Position_Option * option) {
  GMARK_CSS_Cascade_Entry keys;
  memset(&keys, 0, sizeof keys);
  keys.origin = GMARK_CSS_ORIGIN_POSITION_FALLBACK;
  keys.context = option->rule_context;
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &b->cc->alloc;
  po.quirks = b->options->quirks;
  GMARK_CSS_Property_Outcome outcome;
  GMARK_CSS_Cascade_Result cr;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (option->position_area) {
    st = gmark_css_candidates_add_text(b->set, &keys, "position-area", 13, option->position_area, option->position_area_length, &po, &outcome, &cr);
    if (st == GMARK_CSS_OK && outcome == GMARK_CSS_PROP_RESULT_INVALID) {
      return fail(b, GMARK_CSS_E_INVALID, "position-area", 13, "the position option's position-area is not a <position-area>");
    }
  }
  const size_t n = option->rule ? gmark_css_atrule_descriptor_count(option->rule) : 0;
  for (size_t i = 0; st == GMARK_CSS_OK && i < n; i++) {
    GMARK_CSS_Atrule_Descriptor d;
    if (gmark_css_atrule_descriptor_at(option->rule, i, &d) && d.property) {
      keys.declaration = (uint32_t)i;
      st = gmark_css_candidates_add_text(b->set, &keys, d.name, d.name_length, d.exact_text.data ? d.exact_text.data : "", d.exact_text.length, &po, &outcome, &cr);
    }
  }
  return st == GMARK_CSS_OK ? st : fail_cascade(b, st, &cr);
}

static GMARK_CSS_Status fill_candidates(build * b, GMARK_CSS_Element_Handle element, const GMARK_CSS_Element_Interface * iface, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Style_Entry * entries, size_t count, bool * early) {
  const GMARK_CSS_Compute_Context * context = b->cc;
  const GMARK_CSS_Style_Options * options = b->options;
  *early = false;
  GMARK_CSS_Candidate_Options co = options->candidates;
  if (!co.allocator) {
    co.allocator = &context->alloc;
  }
  GMARK_CSS_Status st = gmark_css_candidates_new(context->registry, options->layers, &co, &b->set);
  if (st != GMARK_CSS_OK) {
    *early = true;
    return fail(b, st, NULL, 0, NULL);
  }
  if (options->rules) {
    GMARK_CSS_Rule_Index_Result rr;
    if (!options->match || !element) {
      gmark_css_candidates_free(b->set);
      b->set = NULL;
      *early = true;
      return fail(b, GMARK_CSS_E_INVALID, NULL, 0, "style rules are given with no match context or no element");
    }
    GMARK_CSS_Rules_Collect_Options ro;
    memset(&ro, 0, sizeof ro);
    ro.starting_style = options->starting_style;
    ro.call = options->container_call;
    ro.flow = options->pseudo_flow;
    ro.marker_inside = css_computed_marker_inside(parent, context->pid[CSS_P_LIST_STYLE_POSITION]);
    ro.fragments = options->fragments;
    ro.fragment_count = options->fragment_count;
    st = gmark_css_rules_collect(options->rules, options->match, element, options->pseudo, b->set, &ro, &rr);
    b->work += rr.work;
    if (st == GMARK_CSS_OK && b->box) {
      st = gmark_css_rules_collect(options->rules, options->match, element, b->box, b->set, &ro, &rr);
      b->work += rr.work;
    }
    if (st != GMARK_CSS_OK) {
      gmark_css_candidates_free(b->set);
      b->set = NULL;
      *early = true;
      return fail(b, st, rr.name, strlen(rr.name), rr.detail);
    }
    if (!options->pseudo) {
      const char * callback = NULL;
      st = css_html_ua_prose_rules(iface, element, context->registry, parent, options->body_style, &context->alloc, css_rule_index_html_ua_kinds(options->rules), add_ua_prose, b, &callback);
      if (st != GMARK_CSS_OK && callback) {
        st = fail(b, st, callback, strlen(callback), "the element interface lacks a callback the user-agent rules of the HTML Standard need");
      }
    }
  }
  if (st == GMARK_CSS_OK && (options->sources & GMARK_CSS_STYLE_PRESENTATION_ATTRIBUTES)) {
    st = add_presentation_attributes(b, iface, element);
  }
  if (st == GMARK_CSS_OK && (options->sources & GMARK_CSS_STYLE_HTML_PRESENTATIONAL_HINTS) && !options->pseudo) {
    st = add_html_hints(b, iface, element);
  }
  if (st == GMARK_CSS_OK && (options->sources & GMARK_CSS_STYLE_MATHML_EXTENSIONS) && !options->pseudo) {
    st = add_mathml_extensions(b, iface, element); /* before Core's, so that the `scriptlevel` of `mscarries` wins over what the element is */
  }
  if (st == GMARK_CSS_OK && (options->sources & GMARK_CSS_STYLE_MATHML_PRESENTATIONAL_HINTS) && !options->pseudo) {
    st = add_mathml_hints(b, iface, element);
  }
  if (st == GMARK_CSS_OK && (options->sources & GMARK_CSS_STYLE_STYLE_ATTRIBUTE) && options->style_attribute_block) {
    GMARK_CSS_Cascade_Entry keys;
    memset(&keys, 0, sizeof keys);
    keys.origin = GMARK_CSS_ORIGIN_AUTHOR;
    keys.element_attached = true;
    keys.names_context = element_tree_context(options, iface, element);
    st = add_block(b, &keys, options->style_attribute_block);
  }
  else if (st == GMARK_CSS_OK && (options->sources & GMARK_CSS_STYLE_STYLE_ATTRIBUTE)) {
    GMARK_CSS_String value = {NULL, 0};
    bool found = false;
    if (options->style_attribute_text) {
      value.data = options->style_attribute_text;
      value.length = options->style_attribute_text_length;
      found = true;
    }
    else {
      st = read_attribute(b, iface, element, "style", 5, &value, &found);
    }
    if (st == GMARK_CSS_OK && found) {
      GMARK_CSS_Cascade_Entry keys;
      memset(&keys, 0, sizeof keys);
      keys.origin = GMARK_CSS_ORIGIN_AUTHOR;
      keys.element_attached = true;
      keys.names_context = element_tree_context(options, iface, element);
      st = add_list(b, &keys, value.data, value.length, options->style_attribute_offset, GMARK_CSS_STYLE_SOURCE_STYLE_ATTRIBUTE, 0);
    }
  }
  /* Positioned Layout 4, "add an element to the top layer": "At the UA !important cascade origin, add a rule targeting el containing an overlay: auto declaration." No selector says which
     elements have one, so it is not in a sheet: the element interface does */
  if (st == GMARK_CSS_OK && !options->pseudo && element && iface && gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_TOP_LAYER)) {
    st = add_top_layer_rule(b, iface, element);
  }
  if (st == GMARK_CSS_OK && options->position_option) {
    st = add_position_option(b, options->position_option);
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < count; i++) {
    GMARK_CSS_Cascade_Entry keys = entries[i].keys;
    keys.presentational_hint = false;
    keys.element_attached = false;
    st = add_list(b, &keys, entries[i].text.data ? entries[i].text.data : "", entries[i].text.length, entries[i].base_offset, GMARK_CSS_STYLE_SOURCE_ENTRY, i);
  }
  return st;
}

/// The context of the tree scope `element` is in, for the names its `style` attribute refers to ("the root of the element hosting the stylesheet that the property or descriptor is
/// declared in": the attribute's stylesheet is the element's own tree's): the document's (0) when the element is in no shadow tree, the style rules are not given, or the index does not
/// know the tree.
static uint32_t element_tree_context(const GMARK_CSS_Style_Options * options, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element) {
  if (options->tree_context) {
    return options->tree_context;
  }
  uint32_t context = 0;
  GMARK_CSS_Element_Handle host = NULL;
  const void * scope = NULL;
  if (options->rules && iface && gmark_css_element_get_containing_host(iface, element, &host, NULL) == GMARK_CSS_OK && host &&
      gmark_css_element_get_tree_scope(iface, element, &scope, NULL) == GMARK_CSS_OK && scope) {
    gmark_css_rule_index_tree_context(options->rules, scope, &context);
  }
  return context;
}

/// The tree context a block of the element's (or pseudo-element's) declarations says the element is in, for its tree-counting functions (css_block_set_tree_context()): a `::details-content`
/// is the content slot of the `details`, a real element of its user-agent shadow tree (Values 5: on an element-backed pseudo-element that is a real element they "resolve for that real element"),
/// which every rule's reference fails to reach; another pseudo-element resolves against its ultimate originating element.
static uint32_t block_tree_context(const GMARK_CSS_Style_Options * options, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element) {
  const GMARK_CSS_Selector_List * p = options->pseudo;
  if (p && p->count == 1 && p->complex[0].compound_count == 1 && p->complex[0].compounds[0].simple_count) {
    const GMARK_CSS_Compound * c = &p->complex[0].compounds[0];
    const GMARK_CSS_Simple * s = &c->simples[c->simple_count - 1];
    if (s->kind == GMARK_CSS_SIMPLE_PSEUDO_ELEMENT && s->pseudo == GMARK_CSS_SEL_PE_DETAILS_CONTENT) {
      return CSS_TREE_CONTEXT_USER_AGENT_SHADOW;
    }
  }
  return element_tree_context(options, iface, element);
}

/// `revert` in a keyframe (css_anim_internal.h, css_anim_rollback): the cascade of the same element again, with `name: revert` declared in the animation origin on top of everything, which the
/// cascade rolls back to the value of the user and user-agent origins by its own rules (css_revert.c). The first cascade is sealed, so the candidates are collected anew; this is asked
/// only when a keyframe holds a `revert`, once for each name in it.
typedef struct {
  const GMARK_CSS_Compute_Context * cc;
  const GMARK_CSS_Style_Options * options;
  const GMARK_CSS_Selector_List * box;
  GMARK_CSS_Element_Handle element;
  const GMARK_CSS_Element_Interface * iface;
  const GMARK_CSS_Computed_Style * parent;
  const GMARK_CSS_Style_Entry * entries;
  size_t count;
} style_roll;

static GMARK_CSS_Status style_roll_back(void * user, const char * name, size_t name_length, GMARK_CSS_Declaration_Block ** out) {
  const style_roll * r = user;
  build rb;
  memset(&rb, 0, sizeof rb);
  rb.cc = r->cc;
  rb.options = r->options;
  rb.box = r->box;
  bool early = false;
  GMARK_CSS_Status st = fill_candidates(&rb, r->element, r->iface, r->parent, r->entries, r->count, &early);
  GMARK_CSS_Tree * tree = NULL;
  char * text = NULL;
  if (st == GMARK_CSS_OK) {
    text = gmark_allocator_malloc(&r->cc->alloc, name_length + 9);
    if (!text) {
      st = GMARK_CSS_E_OOM;
    }
    else {
      memcpy(text, name, name_length);
      memcpy(text + name_length, ": revert", 8);
      GMARK_CSS_Parse_Options po = r->options->parse;
      if (!po.allocator) {
        po.allocator = &r->cc->alloc;
      }
      st = gmark_css_parse_declaration_list(text, name_length + 8, &po, &tree, NULL);
    }
  }
  if (st == GMARK_CSS_OK && tree->declaration_count >= 1) {
    GMARK_CSS_Cascade_Entry k;
    memset(&k, 0, sizeof k);
    k.origin = GMARK_CSS_ORIGIN_ANIMATION;
    k.declaration = rb.ordinal++;
    GMARK_CSS_Property_Options propo;
    memset(&propo, 0, sizeof propo);
    propo.quirks = r->options->quirks;
    GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
    GMARK_CSS_Cascade_Result cr;
    st = gmark_css_candidates_add_declaration(rb.set, &k, &tree->declarations[0], &propo, &outcome, &cr);
  }
  GMARK_CSS_Cascaded * cascaded = NULL;
  if (st == GMARK_CSS_OK) {
    GMARK_CSS_Cascade_Options cascade;
    memset(&cascade, 0, sizeof cascade);
    cascade.allocator = &r->cc->alloc;
    GMARK_CSS_Flow pf;
    if (r->parent) {
      pf = gmark_css_computed_flow(r->parent);
      cascade.parent_flow = &pf;
    }
    cascade.hash_seed = r->cc->options.custom_hash_seed;
    GMARK_CSS_Cascade_Result cr;
    memset(&cr, 0, sizeof cr);
    st = css_candidates_trim(rb.set);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_cascade(rb.set, &cascade, &cascaded, &cr);
    }
  }
  if (st == GMARK_CSS_OK) {
    st = gmark_css_cascaded_to_block(cascaded, NULL, out);
    if (st == GMARK_CSS_OK) {
      css_block_set_tree_context(*out, block_tree_context(r->options, r->iface, r->element));
    }
  }
  gmark_css_cascaded_free(cascaded);
  gmark_css_tree_free(tree);
  gmark_allocator_free(&r->cc->alloc, text);
  if (!early) {
    gmark_css_candidates_free(rb.set);
  }
  for (size_t i = 0; i < rb.ndiag; i++) {
    gmark_allocator_free(&r->cc->alloc, rb.diag[i].name_copy);
  }
  gmark_allocator_free(&r->cc->alloc, rb.diag);
  return st;
}

static GMARK_CSS_Status highlight_current_color(const GMARK_CSS_Compute_Context * cc, GMARK_CSS_Property_Id color, GMARK_CSS_Value_Set ** out);

/* ---- visited links (GMARK_CSS_VISITED_RESTRICTED) ----------------------------------------------- */

/* What a `:visited` rule may give: these, and the logical names that the border colors are also declared by. The physical ones, first, are those the computed style is adjusted in. */
static const char * const VISITED_COLORS[] = {"color", "background-color", "border-top-color", "border-right-color", "border-bottom-color", "border-left-color", "outline-color",
    "column-rule-color", "text-decoration-color", "text-emphasis-color", "-webkit-text-fill-color", "-webkit-text-stroke-color", "caret-color", "fill", "stroke",
    "border-block-start-color", "border-block-end-color", "border-inline-start-color", "border-inline-end-color"};
#define VISITED_COLORS_N (sizeof VISITED_COLORS / sizeof *VISITED_COLORS)
#define VISITED_PHYSICAL_N 15
#define VISITED_COLUMN_RULE 7

static void visited_ids(const GMARK_CSS_Compute_Context * cc, GMARK_CSS_Property_Id ids[VISITED_COLORS_N]) {
  for (size_t i = 0; i < VISITED_COLORS_N; i++) {
    ids[i] = gmark_css_registry_find_property(cc->registry, VISITED_COLORS[i], strlen(VISITED_COLORS[i]));
  }
}

/// The one color a value is, or the keyword that stands for the current one (`currentcolor`, and the `auto` of the outline and the caret): NULL for `none`, `url()` and a list of colors.
/// A gap decoration and the caret write one color as a list of one.
static const GMARK_CSS_Value * one_color(const GMARK_CSS_Value * v) {
  while (v && v->kind == GMARK_CSS_VAL_LIST && v->child_count == 1) {
    v = &v->children[0];
  }
  return v && (v->kind == GMARK_CSS_VAL_COLOR || css_value_is_currentcolor(v) || css_val_is_keyword(v, "auto")) ? v : NULL;
}

static bool stands_for_current(const GMARK_CSS_Value * v) {
  return css_value_is_currentcolor(v) || css_val_is_keyword(v, "auto");
}

/// The sRGB numbers and alpha of the color `v` in `style`; false where `v` is no color, or one that needs a caller to resolve.
static bool painted_rgba(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Value * v, double rgba[4]) {
  const GMARK_CSS_Value * used = css_computed_used_color_root(style);
  if (stands_for_current(v)) {
    v = used;
  }
  if (!v || v->kind != GMARK_CSS_VAL_COLOR || !v->color) {
    return false;
  }
  GMARK_CSS_Color_Paint_Options o = gmark_css_color_paint_options_default();
  o.allocator = &style->cc->alloc;
  o.system_color_palette = true;
  GMARK_CSS_Used_Color_Scheme scheme;
  if (gmark_css_computed_used_color_scheme(style, &scheme) == GMARK_CSS_OK) {
    o.scheme = scheme.scheme;
  }
  o.current_color = used && used->kind == GMARK_CSS_VAL_COLOR && !css_value_is_currentcolor(used) ? used->color : NULL;
  bool resolved = false;
  return gmark_css_color_to_rgba(v->color, &o, GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_NONE, rgba, &resolved) == GMARK_CSS_OK && resolved;
}

/// Put `set` (retained here) in the place of the value of the longhand `id` of a style that shares its values with no other.
static void painted_set(GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * set) {
  GMARK_CSS_Value_Set * const kept = gmark_css_value_set_retain((GMARK_CSS_Value_Set *)(uintptr_t)set);
  gmark_css_value_set_free(style->vals[id - 1]);
  style->vals[id - 1] = kept;
  if (id == style->cc->pid[CSS_P_COLOR]) {
    gmark_css_value_set_free(style->used_color);
    style->used_color = NULL;
  }
}

/// Whether two computed values are written the same; false on memory.
static bool same_text(const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  GMARK_CSS_Serialize_Options o = gmark_css_serialize_options_default();
  char * s = NULL, * t = NULL;
  size_t n = 0, m = 0;
  const bool same = a && b && gmark_css_serialize_value_buffer(a, &o, &s, &n) == GMARK_CSS_OK && gmark_css_serialize_value_buffer(b, &o, &t, &m) == GMARK_CSS_OK && n == m && memcmp(s, t, n) == 0;
  gmark_css_serialize_buffer_free(&o, s);
  gmark_css_serialize_buffer_free(&o, t);
  return same;
}

/// The computed value of the longhand `id` that is the keyword `currentcolor`, put in `style`.
static GMARK_CSS_Status painted_current(GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id) {
  GMARK_CSS_Value_Set * set = NULL;
  const GMARK_CSS_Status st = highlight_current_color(style->cc, id, &set);
  if (st == GMARK_CSS_OK) {
    painted_set(style, id, set);
    gmark_css_value_set_free(set);
  }
  return st;
}

/// What browsers make of the colors the `:visited` rules gave (`painted`) beside the unvisited ones (`plain`): the alpha is the unvisited color's, `transparent` gives nothing, `fill`
/// and `stroke` change only from a color to a color, and `column-rule-color` only from one color to one color.
static GMARK_CSS_Status visited_adjust(GMARK_CSS_Computed_Style * painted, const GMARK_CSS_Computed_Style * plain) {
  const GMARK_CSS_Compute_Context * const cc = painted->cc;
  GMARK_CSS_Property_Id ids[VISITED_COLORS_N];
  visited_ids(cc, ids);
  if (painted->shared) {
    return GMARK_CSS_OK;
  }
  /* `color` is first: the others that are currentcolor resolve against what it becomes */
  for (size_t i = 0; i < VISITED_PHYSICAL_N; i++) {
    const GMARK_CSS_Property_Id id = ids[i];
    if (!id || id > painted->n || id > plain->n || painted->vals[id - 1] == plain->vals[id - 1] || !painted->vals[id - 1] || !plain->vals[id - 1]) {
      continue;
    }
    const GMARK_CSS_Value * const was = one_color(gmark_css_value_set_root(plain->vals[id - 1]));
    const GMARK_CSS_Value * const now = one_color(gmark_css_value_set_root(painted->vals[id - 1]));
    if (was && now && stands_for_current(was) && stands_for_current(now)) {
      continue;
    }
    if (!was || !now) {
      /* `none`, `url()` and a list of colors stay as they were; but a gap decoration whose visited colors are another list is drawn in the current color */
      if (i == VISITED_COLUMN_RULE && !now && !same_text(gmark_css_value_set_root(plain->vals[id - 1]), gmark_css_value_set_root(painted->vals[id - 1]))) {
        const GMARK_CSS_Status st = painted_current(painted, id);
        if (st != GMARK_CSS_OK) {
          return st;
        }
        continue;
      }
      painted_set(painted, id, plain->vals[id - 1]);
      continue;
    }
    double u[4], v[4];
    if (!painted_rgba(plain, was, u) || !painted_rgba(painted, now, v)) {
      continue;
    }
    if (!stands_for_current(now) && v[0] == 0 && v[1] == 0 && v[2] == 0 && v[3] == 0) {
      painted_set(painted, id, plain->vals[id - 1]);
      continue;
    }
    if (u[3] - v[3] < 1e-9 && v[3] - u[3] < 1e-9) {
      continue;
    }
    char text[300] = "color(srgb";
    size_t length = strlen(text);
    for (int k = 0; k < 4; k++) {
      if (k == 3) {
        memcpy(text + length, " /", 2);
        length += 2;
      }
      text[length++] = ' ';
      length += css_exact_number(k < 3 ? v[k] : u[3], text + length);
    }
    text[length++] = ')';
    text[length] = '\0';
    GMARK_CSS_Property_Options po;
    memset(&po, 0, sizeof po);
    po.allocator = &cc->alloc;
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    const css_pmeta * const m = &cc->meta[id - 1];
    const GMARK_CSS_Status st = gmark_css_parse_property_text(cc->registry, m->name, m->name_length, text, length, &po, &pv);
    if (st == GMARK_CSS_OK && pv.outcome == GMARK_CSS_PROP_RESULT_VALID) {
      painted_set(painted, id, pv.set);
    }
    gmark_css_property_value_free(&pv);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  return GMARK_CSS_OK;
}

/// The block the cascade makes of the element with `:visited` matching the link the match context is painting: the colors of a painted style are read from it.
static GMARK_CSS_Status visited_block(const style_roll * r, GMARK_CSS_Declaration_Block ** out) {
  GMARK_CSS_Selector_Match_Context * const m = r->options->match;
  build rb;
  memset(&rb, 0, sizeof rb);
  rb.cc = r->cc;
  rb.options = r->options;
  rb.box = r->box;
  bool early = false;
  css_match_see_visited(m, m->paint_link);
  GMARK_CSS_Status st = fill_candidates(&rb, r->element, r->iface, r->parent, r->entries, r->count, &early);
  css_match_see_visited(m, NULL);
  GMARK_CSS_Cascaded * cascaded = NULL;
  if (st == GMARK_CSS_OK) {
    GMARK_CSS_Cascade_Options cascade;
    memset(&cascade, 0, sizeof cascade);
    cascade.allocator = &r->cc->alloc;
    GMARK_CSS_Flow pf;
    if (r->parent) {
      pf = gmark_css_computed_flow(r->parent);
      cascade.parent_flow = &pf;
    }
    cascade.hash_seed = r->cc->options.custom_hash_seed;
    GMARK_CSS_Cascade_Result cr;
    memset(&cr, 0, sizeof cr);
    st = css_candidates_trim(rb.set);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_cascade(rb.set, &cascade, &cascaded, &cr);
    }
  }
  if (st == GMARK_CSS_OK) {
    st = gmark_css_cascaded_to_block(cascaded, NULL, out);
  }
  gmark_css_cascaded_free(cascaded);
  if (!early) {
    gmark_css_candidates_free(rb.set);
  }
  for (size_t i = 0; i < rb.ndiag; i++) {
    gmark_allocator_free(&r->cc->alloc, rb.diag[i].name_copy);
  }
  gmark_allocator_free(&r->cc->alloc, rb.diag);
  return st;
}

/// The candidates of the set that a pass replaced with a rolling keyword for the next (a declaration whose functions were replaced and came to `revert`, `revert-layer` or
/// `revert-rule`: the cascade was over when that was known, so the cascade is run again with the declaration replaced by the keyword, which it rolls back from by its own
/// rules, and the element is computed again). The index is the candidate's place in the set, which collecting the same sources again gives the same.
typedef struct {
  size_t index;
  GMARK_CSS_Wide_Keyword kind;
} style_pick;

typedef struct {
  style_pick * v;
  size_t n, cap;
} style_picks;

/// How many times a computation is made again for the declarations that roll back (each pass takes one more step down the layers a chain of them goes through).
#define MAX_ROLL_PASSES 8u

/// The picks the requests of a pass add: `*added` says whether any is new.
static GMARK_CSS_Status style_add_picks(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Cascaded * cascaded, const css_roll_set * roll, style_picks * picks, bool * added) {
  *added = false;
  GMARK_Allocator a = context->alloc;
  for (size_t i = 0; i < roll->n; i++) {
    GMARK_CSS_Cascade_Entry entry;
    if (!gmark_css_cascaded_find(cascaded, roll->v[i].property, roll->v[i].name, roll->v[i].name_length, &entry)) {
      continue;
    }
    bool have = false;
    for (size_t k = 0; k < picks->n && !have; k++) {
      have = picks->v[k].index == entry.index;
    }
    if (have) {
      continue;
    }
    if (picks->n == picks->cap) {
      const size_t cap = picks->cap ? picks->cap * 2 : 4;
      style_pick * grown = gmark_allocator_realloc(&a, picks->v, cap * sizeof *grown);
      if (!grown) {
        return GMARK_CSS_E_OOM;
      }
      picks->v = grown;
      picks->cap = cap;
    }
    picks->v[picks->n++] = (style_pick){entry.index, roll->v[i].kind};
    *added = true;
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status style_compute_pass(const GMARK_CSS_Compute_Context * context, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Computed_Style * parent_style, const GMARK_CSS_Style_Entry * entries, size_t count, const GMARK_CSS_Style_Options * options,
    const GMARK_CSS_Selector_List * box, style_picks * picks, bool final, bool * again, const css_try * try_, GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result) {
  *again = false;
  if (result) {
    memset(result, 0, sizeof *result);
    result->message = gmark_css_status_string(GMARK_CSS_OK);
  }
  GMARK_CSS_Style_Options def;
  if (!options) {
    def = gmark_css_style_options_default();
    options = &def;
  }
  build b;
  memset(&b, 0, sizeof b);
  b.cc = context;
  b.options = options;
  b.box = box;
  b.res = result;
  if (!context || !out || (!entries && count)) {
    return fail(&b, GMARK_CSS_E_INVALID, NULL, 0, "a NULL argument");
  }
  for (size_t i = 0; i < count; i++) {
    if (!entries[i].text.data && entries[i].text.length) {
      return fail(&b, GMARK_CSS_E_INVALID, NULL, 0, "an entry has a length and no text");
    }
  }
  if (parent_style && parent_style->cc != context) {
    return fail(&b, GMARK_CSS_E_INVALID, NULL, 0, "the parent style was made for another context");
  }
  if (options->highlight_parent && (options->highlight_parent->cc != context || !options->highlight)) {
    return fail(&b, GMARK_CSS_E_INVALID, NULL, 0, "the highlight parent was made for another context, or the style is not a highlight's");
  }
  if (options->sources != 0 && !element) {
    return fail(&b, GMARK_CSS_E_INVALID, NULL, 0, "attributes are read, and there is no element");
  }
  if (box && (!options->fragment_element || options->fragment_element->cc != context)) {
    return fail(&b, GMARK_CSS_E_INVALID, NULL, 0, "the style of a fragment box is asked for with no style of its element, or one made for another context");
  }
  const GMARK_CSS_Element_Interface * iface = context->has_iface ? &context->iface : NULL;
  if (options->sources != 0 && !iface) {
    return fail(&b, GMARK_CSS_E_UNSUPPORTED, "attribute", 9, "the context has no element interface to read attributes through");
  }
  bool early = false;
  GMARK_CSS_Status st = fill_candidates(&b, element, iface, parent_style, entries, count, &early);
  if (early) {
    return st;
  }
  GMARK_CSS_Cascaded * cascaded = NULL;
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Computed_Style * style = NULL;
  for (size_t i = 0; st == GMARK_CSS_OK && i < picks->n; i++) {
    /* a declaration that an earlier pass found to be a rolling keyword once its functions were replaced */
    st = css_candidates_roll(b.set, picks->v[i].index, picks->v[i].kind);
    if (st != GMARK_CSS_OK) {
      fail(&b, st, NULL, 0, "a declaration could not be replaced by the keyword it came to");
    }
  }
  if (st == GMARK_CSS_OK) {
    GMARK_CSS_Cascade_Options cascade;
    memset(&cascade, 0, sizeof cascade);
    cascade.allocator = &context->alloc;
    GMARK_CSS_Flow pf;
    if (parent_style) {
      pf = gmark_css_computed_flow(parent_style);
      cascade.parent_flow = &pf;
    }
    cascade.hash_seed = context->options.custom_hash_seed;
    GMARK_CSS_Cascade_Result cr;
    memset(&cr, 0, sizeof cr);
    st = css_candidates_trim(b.set);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_cascade(b.set, &cascade, &cascaded, &cr);
    }
    b.work += cr.work + gmark_css_candidates_count(b.set);
    if (st != GMARK_CSS_OK) {
      fail_cascade(&b, st, &cr);
    }
  }
  if (st == GMARK_CSS_OK) {
    st = gmark_css_cascaded_to_block(cascaded, NULL, &block);
    if (st != GMARK_CSS_OK) {
      fail(&b, st, NULL, 0, "the winners could not be made a block");
    }
    else {
      css_block_set_tree_context(block, block_tree_context(options, iface, element));
      css_block_set_fragment_element(block, box ? options->fragment_element : NULL);
      css_block_set_html_table(block, b.html_table && !box);
    }
  }
  if (st == GMARK_CSS_OK && options->match && options->match->paint_link) {
    /* a painted style: every declaration is that of the unvisited link but the colors */
    const style_roll of = {context, options, box, element, iface, parent_style, entries, count};
    GMARK_CSS_Declaration_Block * seen = NULL;
    GMARK_CSS_Property_Id ids[VISITED_COLORS_N];
    visited_ids(context, ids);
    st = visited_block(&of, &seen);
    if (st == GMARK_CSS_OK) {
      st = css_block_take(block, seen, ids, VISITED_COLORS_N);
    }
    gmark_css_block_free(seen);
    if (st != GMARK_CSS_OK) {
      fail(&b, st, NULL, 0, "the colors of the visited link could not be cascaded");
    }
  }
  if (st == GMARK_CSS_OK && try_ && try_->source) {
    /* the flipped values of a try tactic, in the place of the position fallback origin: before the animations, which win over it and take their underlying values from it */
    st = css_try_apply(context, try_, cascaded, block);
    if (st != GMARK_CSS_OK) {
      fail(&b, st, NULL, 0, "the try tactic could not be executed");
    }
  }
  css_anim_untimed untimed, applied_by_animation;
  memset(&untimed, 0, sizeof untimed);
  memset(&applied_by_animation, 0, sizeof applied_by_animation);
  if (st == GMARK_CSS_OK && options->animation) {
    /* the animations of the element, sampled at the times the caller gave: their values are declared in the animation origin, over the winners of the cascade */
    GMARK_CSS_Declaration_Block * animated = NULL;
    GMARK_CSS_Compute_Result sampled;
    memset(&sampled, 0, sizeof sampled);
    style_roll roll = {context, options, box, element, iface, parent_style, entries, count};
    css_anim_rollback rollback = {style_roll_back, &roll};
    st = css_anim_sample(context, options, element, parent_style, block, &rollback, &animated, &untimed, &applied_by_animation, &sampled);
    if (st != GMARK_CSS_OK) {
      if (result && sampled.status == st) {
        *result = sampled;   /* the compute of a keyframe failed: it says which callback or property it lacked */
      }
      else {
        fail(&b, st, NULL, 0, "the animations of the element could not be sampled");
      }
    }
    else if (animated) {
      if (box && !css_block_fragment_declares(block, context->pid[CSS_P_ANIMATION_NAME], NULL, 0)) {
        st = css_block_restore_fragment(animated, block);
        if (st != GMARK_CSS_OK) {
          fail(&b, st, NULL, 0, "the declarations of the fragment box could not be put over the animations of its element");
        }
      }
      gmark_css_block_free(block);
      block = animated;
    }
  }
  if (st == GMARK_CSS_OK && options->transitions && options->transitions->set) {
    /* the running transitions of the element: their current values are declared at the transition origin, above every other, over the winners and the animated values */
    GMARK_CSS_Declaration_Block * transitioned = NULL;
    GMARK_CSS_Compute_Result sampled;
    memset(&sampled, 0, sizeof sampled);
    st = css_transition_sample(context, options, element, parent_style, block, &applied_by_animation, &transitioned, &sampled);
    if (st != GMARK_CSS_OK) {
      if (result && st == sampled.status) {
        *result = sampled;
      }
      else {
        fail(&b, st, NULL, 0, "the transitions of the element could not be sampled");
      }
    }
    else if (transitioned) {
      if (box) {
        st = css_block_restore_fragment(transitioned, block);
        if (st != GMARK_CSS_OK) {
          fail(&b, st, NULL, 0, "the declarations of the fragment box could not be put over the transitions of its element");
        }
      }
      gmark_css_block_free(block);
      block = transitioned;
    }
  }
  css_roll_set roll;
  memset(&roll, 0, sizeof roll);
  if (st == GMARK_CSS_OK) {
    const size_t before = b.work;
    GMARK_CSS_Compute_Result cres;
    st = css_compute_style_rolling(context, block, parent_style, element, final ? NULL : &roll, css_pseudo_queries_originating(options->pseudo, iface, element), options->pseudo != NULL, css_style_pseudo_is_backdrop(options->pseudo), css_style_pseudo_box_is_elsewhere(options->pseudo), css_style_options_quirks(options), &style, &cres,
        try_ && !try_->source ? try_ : NULL);
    if (result) {
      *result = cres;
      result->work += before;
    }
    else {
      (void)before;
    }
  }
  if (st == GMARK_CSS_OK && roll.n) {
    /* the declarations that rolled back: the cascade is run again without them, and this style, made with them invalid, is dropped */
    bool added = false;
    st = style_add_picks(context, cascaded, &roll, picks, &added);
    if (st != GMARK_CSS_OK) {
      gmark_css_computed_free(style);   /* made, and not handed out: the style of a pass that failed after it is this pass's to free */
      style = NULL;
      fail(&b, st, NULL, 0, "the declarations to roll back could not be listed");
    }
    else if (added) {
      *again = true;
      gmark_css_computed_free(style);
      style = NULL;
    }
  }
  css_roll_set_free(&context->alloc, &roll);
  /* the originating element (or, for `::before::marker`, the pseudo-element) is the inheritance parent: without its style nothing says what it is, and the value stays */
  const bool no_marker = parent_style && is_marker(options->pseudo) && !css_computed_is_list_item(parent_style, context->pid[CSS_P_DISPLAY]);
  if (st == GMARK_CSS_OK && !*again && (is_before_after(options->pseudo) || no_marker)) {
    st = content_computes_to_none(context, style, no_marker);
    if (st != GMARK_CSS_OK) {
      gmark_css_computed_free(style);
      style = NULL;
      fail(&b, st, NULL, 0, "the computed content could not be made");
    }
  }
  if (st == GMARK_CSS_OK && !*again && options->highlight) {
    st = highlight_inherit(context, block, style, options->highlight_parent, parent_style, element);
    if (st != GMARK_CSS_OK) {
      gmark_css_computed_free(style);
      style = NULL;
      fail(&b, st, NULL, 0, "the highlight's inherited values could not be made");
    }
  }
  gmark_css_block_free(block);
  gmark_css_candidates_free(b.set);
  if (st != GMARK_CSS_OK || *again) {
    gmark_css_cascaded_free(cascaded);
    for (size_t i = 0; i < b.ndiag; i++) {
      gmark_allocator_free(&context->alloc, b.diag[i].name_copy);
    }
    gmark_allocator_free(&context->alloc, b.diag);
    css_anim_untimed_free(&context->alloc, &untimed);
    css_anim_untimed_free(&context->alloc, &applied_by_animation);
    return st;
  }
  style->anim_untimed = untimed;
  style->anim_applied = applied_by_animation;
  style->cascaded = cascaded;
  style->diag = b.diag;
  style->ndiag = b.ndiag;
  style->diag_total = b.diag_total;
  *out = style;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status style_compute_once(const GMARK_CSS_Compute_Context * context, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Computed_Style * parent_style, const GMARK_CSS_Style_Entry * entries, size_t count, const GMARK_CSS_Style_Options * options,
    const css_try * try_, GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result) {
  style_picks picks;
  memset(&picks, 0, sizeof picks);
  GMARK_CSS_Status st;
  /* a fragment box is styled as its element, by the element's rules and its own (GMARK_CSS_Style_Options::fragment_element) */
  const GMARK_CSS_Selector_List * const box = options && css_fragment_requested(options->pseudo) ? options->pseudo : NULL;
  GMARK_CSS_Style_Options of_box;
  if (box) {
    of_box = *options;
    of_box.pseudo = NULL;
    options = &of_box;
  }
  GMARK_CSS_Computed_Style * line = NULL;   /* what a box on a first line inherits from (GMARK_CSS_Style_Options::first_line_parent) */
  if (options && options->first_line_parent) {
    const char * detail = NULL;
    if (!parent_style || options->highlight) {
      detail = "a first-line parent is given with no parent style, or for a highlight";
    }
    else if (parent_style->cc != context || options->first_line_parent->cc != context) {
      detail = "the parent style or the first-line parent was made for another context";
    }
    st = detail ? GMARK_CSS_E_INVALID : css_computed_first_line_parent(parent_style, options->first_line_parent, &line);
    if (st != GMARK_CSS_OK) {
      if (result) {
        memset(result, 0, sizeof *result);
        result->status = st;
        result->message = gmark_css_status_string(st);
        result->detail = detail;
      }
      return st;
    }
    parent_style = line;
  }
  /* the container-query dependency report (css_condition.h): the reads of the rules' conditions and of the units are this element's and this pseudo-element's, and a read that could not
     be kept fails the computation, so that no style is handed out whose report is missing a line */
  css_cq_frame frame;
  css_cq_frame_begin(&frame, options ? options->container_call : NULL, element, box ? box : options ? options->pseudo : NULL);
  /* and who a size query of this computation is asked for, by name (GMARK_CSS_Container_Interface::box_contains) */
  const css_cq_style_pseudo outer_pseudo = css_cq_style_pseudo_set((css_cq_style_pseudo){options && options->pseudo ? element : NULL, options ? options->pseudo : NULL});
  GMARK_CSS_Computed_Style * held = NULL;
  GMARK_CSS_Computed_Style ** target = frame.ci && out ? &held : out;
  for (unsigned pass = 1;; pass++) {
    bool again = false;
    st = style_compute_pass(context, element, parent_style, entries, count, options, box, &picks, pass >= MAX_ROLL_PASSES, &again, try_, target, result);
    if (st != GMARK_CSS_OK || !again) {
      break;
    }
  }
  css_cq_style_pseudo_set(outer_pseudo);
  if (!css_cq_frame_end(&frame) && st == GMARK_CSS_OK) {
    gmark_css_computed_free(held);
    held = NULL;
    st = GMARK_CSS_E_OOM;
    if (result) {
      result->status = st;
      result->message = gmark_css_status_string(st);
      result->detail = "a container read could not be kept in the dependency report";
    }
  }
  if (target == &held && st == GMARK_CSS_OK) {
    *out = held;
  }
  gmark_css_computed_free(line);
  if (picks.v) {
    GMARK_Allocator a = context->alloc;
    gmark_allocator_free(&a, picks.v);
  }
  return st;
}

static GMARK_CSS_Status invalid_option(GMARK_CSS_Compute_Result * result, const char * detail) {
  if (result) {
    memset(result, 0, sizeof *result);
    result->status = GMARK_CSS_E_INVALID;
    result->message = gmark_css_status_string(GMARK_CSS_E_INVALID);
    result->detail = detail;
  }
  return GMARK_CSS_E_INVALID;
}

static GMARK_CSS_Status style_compute_one(const GMARK_CSS_Compute_Context * context, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Computed_Style * parent_style, const GMARK_CSS_Style_Entry * entries, size_t count, const GMARK_CSS_Style_Options * options,
    GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result) {
  const GMARK_CSS_Position_Option * option = options ? options->position_option : NULL;
  if (!option) {
    return style_compute_once(context, element, parent_style, entries, count, options, NULL, out, result);
  }
  if ((option->tactic_count && !option->tactics) || (option->position_area && (option->rule || option->tactic_count))) {
    return invalid_option(result, "a position option with tactics and no list of them, or with a position-area and a rule or a tactic");
  }
  if (!option->tactic_count) {
    return style_compute_once(context, element, parent_style, entries, count, options, NULL, out, result);
  }
  css_try try_;
  if (css_try_compose(&try_, option->tactics, option->tactic_count, &option->containing_flow) != GMARK_CSS_OK) {
    return invalid_option(result, "a try tactic is not one");
  }
  /* the specified values the tactic moves are the element's with the rule applied and no animation or transition; the option made of them is then applied to the element as it is */
  GMARK_CSS_Style_Options base = *options;
  base.animation = NULL;
  base.transitions = NULL;
  GMARK_CSS_Computed_Style * source = NULL;
  GMARK_CSS_Status st = style_compute_once(context, element, parent_style, entries, count, &base, &try_, &source, result);
  if (st == GMARK_CSS_OK) {
    try_.source = source;
    st = style_compute_once(context, element, parent_style, entries, count, options, &try_, out, result);
  }
  gmark_css_computed_free(source);
  return st;
}

GMARK_CSS_Status gmark_css_style_compute(const GMARK_CSS_Compute_Context * context, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Computed_Style * parent_style, const GMARK_CSS_Style_Entry * entries, size_t count, const GMARK_CSS_Style_Options * options,
    GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result) {
  GMARK_CSS_Selector_Match_Context * const m = options ? options->match : NULL;
  if (!m) {
    return style_compute_one(context, element, parent_style, entries, count, options, out, result);
  }
  /* a style computed while another is (a container's, say) is its own: what that one was seeing is put aside */
  GMARK_CSS_Element_Handle const painting = m->paint_link, seeing = m->visited_link;
  m->paint_link = NULL;
  if (seeing) {
    css_match_see_visited(m, NULL);
  }
  GMARK_CSS_Status st = style_compute_one(context, element, parent_style, entries, count, options, out, result);
  GMARK_CSS_Element_Handle const link = st == GMARK_CSS_OK && element ? css_match_visited_link(m, element) : NULL;
  const bool inherits = (parent_style && parent_style->painted) || (options->first_line_parent && options->first_line_parent->painted);
  if (st == GMARK_CSS_OK && (link || inherits)) {
    GMARK_CSS_Style_Options of = *options;
    of.first_line_parent = gmark_css_computed_painted(of.first_line_parent);
    of.highlight_parent = gmark_css_computed_painted(of.highlight_parent);
    of.fragment_element = gmark_css_computed_painted(of.fragment_element);
    GMARK_CSS_Computed_Style * painted = NULL;
    m->paint_link = link;
    st = style_compute_one(context, element, gmark_css_computed_painted(parent_style), entries, count, &of, &painted, NULL);
    m->paint_link = NULL;
    if (st == GMARK_CSS_OK) {
      st = visited_adjust(painted, *out);
    }
    if (st == GMARK_CSS_OK) {
      (*out)->painted = painted;
    }
    else {
      gmark_css_computed_free(painted);
      gmark_css_computed_free(*out);
      *out = NULL;
      if (result) {
        result->status = st;
        result->message = gmark_css_status_string(st);
        result->detail = "the style a visited link is drawn with could not be made";
      }
    }
  }
  m->paint_link = painting;
  if (seeing) {
    css_match_see_visited(m, seeing);
  }
  return st;
}

/* ---- reads -------------------------------------------------------------------------------------- */

bool gmark_css_computed_specified(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property, GMARK_CSS_Cascade_Entry * entry) {
  if (!style || !style->cascaded || property == 0) {
    return false;
  }
  GMARK_CSS_Cascade_Entry scratch;
  return gmark_css_cascaded_find(style->cascaded, property, NULL, 0, entry ? entry : &scratch);
}

bool gmark_css_computed_specified_custom(const GMARK_CSS_Computed_Style * style, const char * name, size_t length, GMARK_CSS_Cascade_Entry * entry) {
  if (!style || !style->cascaded || !name) {
    return false;
  }
  GMARK_CSS_Cascade_Entry scratch;
  return gmark_css_cascaded_find(style->cascaded, 0, name, length, entry ? entry : &scratch);
}

bool gmark_css_computed_animation_applied(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property) {
  if (!style) {
    return false;
  }
  for (size_t i = 0; i < style->anim_applied.nids; i++) {
    if (style->anim_applied.ids[i] == property) {
      return true;
    }
  }
  return false;
}

GMARK_CSS_Status css_computed_anim_underlying(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id, const char * name, size_t name_length, const GMARK_Allocator * alloc, char ** text,
    size_t * length, uint16_t * assumed) {
  *text = NULL;
  *length = 0;
  *assumed = 0;
  if (!style) {
    return GMARK_CSS_OK;
  }
  const css_anim_untimed * u = &style->anim_applied;
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = alloc;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  if (id) {
    for (size_t i = 0; u->id_under && i < u->nids; i++) {
      const GMARK_CSS_Value * root = u->ids[i] == id && u->id_under[i] ? gmark_css_value_set_root(u->id_under[i]) : NULL;
      if (root) {
        *assumed = u->id_under_assumed ? u->id_under_assumed[i] : 0;
        return gmark_css_serialize_value_buffer(root, &so, text, length);
      }
    }
    return GMARK_CSS_OK;
  }
  for (size_t i = 0; u->name_under && i < u->nnames; i++) {
    if (u->name_under[i] && u->name_lengths[i] == name_length && memcmp(u->names[i], name, name_length) == 0) {
      /* a buffer the serializer's free releases: one made by the same allocator */
      GMARK_Allocator a = *(alloc ? alloc : gmark_allocator_default());
      char * copy = gmark_allocator_malloc(&a, u->name_under_lengths[i] + 1);
      if (!copy) {
        return GMARK_CSS_E_OOM;
      }
      memcpy(copy, u->name_under[i], u->name_under_lengths[i] + 1);
      *text = copy;
      *length = u->name_under_lengths[i];
      *assumed = u->name_under_assumed ? u->name_under_assumed[i] : 0;
      return GMARK_CSS_OK;
    }
  }
  return GMARK_CSS_OK;
}

bool gmark_css_computed_animation_untimed(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property) {
  if (!style || !property) {
    return false;
  }
  const GMARK_CSS_Property_Id id = gmark_css_registry_resolve_alias(style->cc->registry, property);
  for (size_t i = 0; i < style->anim_untimed.nids; i++) {
    if (style->anim_untimed.ids[i] == id) {
      return true;
    }
  }
  return false;
}

bool gmark_css_computed_animation_untimed_custom(const GMARK_CSS_Computed_Style * style, const char * name, size_t length) {
  if (!style || !name) {
    return false;
  }
  for (size_t i = 0; i < style->anim_untimed.nnames; i++) {
    if (style->anim_untimed.name_lengths[i] == length && memcmp(style->anim_untimed.names[i], name, length) == 0) {
      return true;
    }
  }
  return false;
}

const GMARK_CSS_Cascaded * gmark_css_computed_cascaded(const GMARK_CSS_Computed_Style * style) {
  return style ? style->cascaded : NULL;
}

size_t gmark_css_computed_diagnostic_total(const GMARK_CSS_Computed_Style * style) {
  return style ? style->diag_total : 0;
}

bool gmark_css_computed_diagnostic(const GMARK_CSS_Computed_Style * style, size_t index, GMARK_CSS_Style_Diagnostic * out) {
  if (!style || !out || index >= style->ndiag) {
    return false;
  }
  const css_style_diag * d = &style->diag[index];
  out->kind = (GMARK_CSS_Style_Diagnostic_Kind)d->kind;
  out->source = (GMARK_CSS_Style_Source)d->source;
  out->entry = d->entry;
  out->name.data = d->name_copy;
  out->name.length = d->name_length;
  out->offset = d->offset;
  out->length = d->length;
  out->line = d->line;
  out->column = d->column;
  return true;
}
