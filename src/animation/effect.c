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
 * Keyframe effects (animation/effect.h): the keyframes and the processing of a `keyframes` argument, the `KeyframeEffect` object, and what the sampler reads of it. Each static function that is a
 * procedure of the specification names its section.
 */

#include <ghoti.io/markup/animation/effect.h>

#include <string.h>

#include <ghoti.io/markup/css/css_cssom_decl.h>
#include <ghoti.io/markup/css/css_keyframes.h>

#include "../css/css_shorthand_internal.h"
#include "animation_internal.h"
#include "world_internal.h"

/* ---- keyframes ----------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  char * name;                          ///< The animation property name as a CSS property (`margin-left`, a custom property's name).
  size_t name_length;
  char * idl;                           ///< Its IDL attribute name (`marginLeft`, `cssFloat`).
  size_t idl_length;
  char * input;                         ///< The name the object had it under (the sort key of the properties of a keyframe-like object).
  size_t input_length;
  char * value;                         ///< The value: as it was read, then (after the parse) serialized with every digit of its numbers. It is what the keyframe is computed from.
  size_t value_length;
  char * shown;                         ///< The value as getKeyframes() shows it (six significant digits of a number); NULL when it is the same text.
  size_t shown_length;
  uint32_t assumed;                     ///< The assumed font metrics behind a computed value (GMARK_CSS_Assumed_Metric): of a CSS animation's or transition's keyframes, and of their copy; 0 for script's text.
} kprop;

typedef struct {
  bool offset_null;
  double offset;
  double computed;                      ///< The computed keyframe offset.
  bool has_range;                       ///< Attached to a named timeline range of a CSS animation's `@keyframes`.
  int range_name;
  double range_percent;
  GMARK_CSS_Easing * easing;            ///< Parsed; NULL is `linear` until the keyframes are final.
  char * easing_text;                   ///< The text as given, then serialized (NULL: `linear`).
  size_t easing_length;
  GMARK_Anim_Keyframe_Composite composite;
  kprop * props;
  size_t nprops;
} kframe;

struct GMARK_Anim_Keyframes {
  GMARK_Allocator alloc;
  kframe * frames;
  size_t n;
  size_t cap;
};

static char * dup_bytes(const GMARK_Allocator * a, const char * s, size_t n) {
  char * p = gmark_allocator_malloc(a, n + 1);
  if (!p) {
    return NULL;
  }
  if (n) {
    memcpy(p, s, n);
  }
  p[n] = '\0';
  return p;
}

static void kprop_free(const GMARK_Allocator * a, kprop * p) {
  gmark_allocator_free(a, p->name);
  gmark_allocator_free(a, p->idl);
  gmark_allocator_free(a, p->input);
  gmark_allocator_free(a, p->value);
  gmark_allocator_free(a, p->shown);
}

static void kframe_free(const GMARK_Allocator * a, kframe * f) {
  for (size_t i = 0; i < f->nprops; i++) {
    kprop_free(a, &f->props[i]);
  }
  gmark_allocator_free(a, f->props);
  gmark_css_easing_free(f->easing);
  gmark_allocator_free(a, f->easing_text);
  memset(f, 0, sizeof *f);
}

static GMARK_Anim_Keyframes * kf_new(const GMARK_Allocator * a) {
  GMARK_Anim_Keyframes * k = gmark_allocator_calloc(a, 1, sizeof *k);
  if (k) {
    k->alloc = *a;
  }
  return k;
}

void gmark_anim_keyframes_free(GMARK_Anim_Keyframes * k) {
  if (!k) {
    return;
  }
  GMARK_Allocator a = k->alloc;
  for (size_t i = 0; i < k->n; i++) {
    kframe_free(&a, &k->frames[i]);
  }
  gmark_allocator_free(&a, k->frames);
  gmark_allocator_free(&a, k);
}

/// Room for one more keyframe; the new one is zeroed and counted.
static kframe * kf_push(GMARK_Anim_Keyframes * k) {
  if (k->n == k->cap) {
    const size_t cap = k->cap ? k->cap * 2 : 4;
    kframe * bigger = gmark_allocator_realloc(&k->alloc, k->frames, cap * sizeof *bigger);
    if (!bigger) {
      return NULL;
    }
    k->frames = bigger;
    k->cap = cap;
  }
  kframe * f = &k->frames[k->n++];
  memset(f, 0, sizeof *f);
  f->offset_null = true;
  return f;
}

static bool kframe_add_prop(const GMARK_Allocator * a, kframe * f, const kprop * p) {
  kprop * bigger = gmark_allocator_realloc(a, f->props, (f->nprops + 1) * sizeof *bigger);
  if (!bigger) {
    return false;
  }
  f->props = bigger;
  f->props[f->nprops++] = *p;
  return true;
}

size_t gmark_anim_keyframes_count(const GMARK_Anim_Keyframes * k) {
  return k ? k->n : 0;
}

bool gmark_anim_keyframes_at(const GMARK_Anim_Keyframes * k, size_t index, GMARK_Anim_Keyframe_Info * out) {
  if (!k || !out || index >= k->n) {
    return false;
  }
  const kframe * f = &k->frames[index];
  out->offset_null = f->offset_null;
  out->offset = f->offset_null ? 0.0 : f->offset;
  out->computed_offset = f->computed;
  out->has_offset_range = f->has_range;
  out->offset_range_name = (GMARK_Anim_Range_Name)f->range_name;
  out->offset_range_percent = f->range_percent;
  out->easing.data = f->easing_text ? f->easing_text : "linear";
  out->easing.length = f->easing_text ? f->easing_length : 6;
  out->composite = f->composite;
  out->property_count = f->nprops;
  return true;
}

bool gmark_anim_keyframes_property_at(const GMARK_Anim_Keyframes * k, size_t index, size_t property, GMARK_CSS_String * name, GMARK_CSS_String * idl_name, GMARK_CSS_String * value) {
  if (!k || index >= k->n || property >= k->frames[index].nprops) {
    return false;
  }
  const kprop * p = &k->frames[index].props[property];
  if (name) {
    *name = (GMARK_CSS_String){p->name, p->name_length};
  }
  if (idl_name) {
    *idl_name = (GMARK_CSS_String){p->idl, p->idl_length};
  }
  if (value) {
    *value = p->shown ? (GMARK_CSS_String){p->shown, p->shown_length} : (GMARK_CSS_String){p->value, p->value_length};
  }
  return true;
}

uint32_t gmark_anim_keyframes_property_assumed(const GMARK_Anim_Keyframes * k, size_t index, size_t property) {
  if (!k || index >= k->n || property >= k->frames[index].nprops) {
    return 0;
  }
  return k->frames[index].props[property].assumed;
}

/* ---- property names --------------------------------------------------------------------------------------------------------------------------- */

static bool text_is(const GMARK_Anim_Text * t, const char * lit) {
  const size_t n = strlen(lit);
  return t->length == n && (n == 0 || memcmp(t->data, lit, n) == 0);
}

static bool is_custom(const char * s, size_t n) {
  return n > 2 && s[0] == '-' && s[1] == '-';
}

/// Whether the property can be animated: it is a longhand whose animation type is not "not animatable", or a shorthand with such a longhand ("a list of property names (including shorthand properties that have
/// longhand sub-properties that are animatable) that can be animated by the UA").
static bool animatable_property(const GMARK_CSS_Registry * reg, GMARK_CSS_Property_Id id) {
  GMARK_CSS_Property_Info pi;
  if (!gmark_css_registry_property_info(reg, id, &pi)) {
    return false;
  }
  if (!(pi.flags & GMARK_CSS_PROP_SHORTHAND)) {
    return pi.animation != GMARK_CSS_ANIM_NOT_ANIMATABLE;
  }
  for (size_t i = 0;; i++) {
    const GMARK_CSS_Property_Id lh = gmark_css_registry_longhand(reg, id, i);
    if (!lh) {
      return false;
    }
    if (animatable_property(reg, lh)) {
      return true;
    }
  }
}

/// "IDL attribute name to animation property name": the CSS property an attribute stands for. `*name` is a new string; `*skip` is set for a name that is not an animatable property (the property is then not a
/// property of the keyframe: "a list of all of the properties that are in both input properties and animatable properties, or ... custom-property-name").
static GMARK_Anim_Status property_from_idl(const GMARK_Anim_World * w, const GMARK_Anim_Text * attr, char ** name, size_t * name_length, bool * skip) {
  *name = NULL;
  *name_length = 0;
  *skip = true;
  if (is_custom(attr->data, attr->length)) {
    *name = dup_bytes(&w->alloc, attr->data, attr->length);
    *name_length = attr->length;
    *skip = false;
    return *name ? GMARK_ANIM_OK : GMARK_ANIM_OOM;
  }
  const char * prop = NULL;
  size_t plen = 0;
  if (text_is(attr, "cssFloat")) {
    prop = "float";
    plen = 5;
  }
  else if (text_is(attr, "cssOffset")) {
    prop = "offset";
    plen = 6;
  }
  else if (text_is(attr, "float") || text_is(attr, "offset") || !gmark_cssom_idl_property(attr->data, attr->length, &prop, &plen)) {
    return GMARK_ANIM_OK;   /* `float` and `offset` are not IDL attributes of animation properties: `cssFloat` and `cssOffset` are */
  }
  const GMARK_CSS_Registry * reg = anim_world_registry(w);
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(reg, prop, plen);
  if (!id || !animatable_property(reg, id)) {
    return GMARK_ANIM_OK;
  }
  *name = dup_bytes(&w->alloc, prop, plen);
  *name_length = plen;
  *skip = false;
  return *name ? GMARK_ANIM_OK : GMARK_ANIM_OOM;
}

/// "Animation property name to IDL attribute name".
static GMARK_Anim_Status idl_from_property(const GMARK_Anim_World * w, const char * name, size_t length, char ** idl, size_t * idl_length) {
  if (is_custom(name, length)) {
    *idl = dup_bytes(&w->alloc, name, length);
  }
  else if (length == 5 && memcmp(name, "float", 5) == 0) {
    *idl = dup_bytes(&w->alloc, "cssFloat", 8);
    length = 8;
  }
  else if (length == 6 && memcmp(name, "offset", 6) == 0) {
    *idl = dup_bytes(&w->alloc, "cssOffset", 9);
    length = 9;
  }
  else {
    const GMARK_CSS_Status st = gmark_cssom_idl_attribute(name, length, &w->alloc, idl, &length);
    if (st != GMARK_CSS_OK) {
      *idl = NULL;
      return st == GMARK_CSS_E_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_INVALID;
    }
  }
  *idl_length = length;
  return *idl ? GMARK_ANIM_OK : GMARK_ANIM_OOM;
}

/* ---- processing a keyframes argument ----------------------------------------------------------------------------------------------------------- */

/// A property of a keyframe-like object, once filtered: it holds the name the object had it under (the sort key) and the pair.
static GMARK_Anim_Status make_prop(const GMARK_Anim_World * w, const GMARK_Anim_Text * input_name, const GMARK_Anim_Text * value, kprop * out, bool * skip) {
  memset(out, 0, sizeof *out);
  GMARK_Anim_Status st = property_from_idl(w, input_name, &out->name, &out->name_length, skip);
  if (st != GMARK_ANIM_OK || *skip) {
    return st;
  }
  st = idl_from_property(w, out->name, out->name_length, &out->idl, &out->idl_length);
  if (st == GMARK_ANIM_OK) {
    out->input = dup_bytes(&w->alloc, input_name->data, input_name->length);
    out->input_length = input_name->length;
    out->value = dup_bytes(&w->alloc, value->data ? value->data : "", value->length);
    out->value_length = value->length;
    if (!out->input || !out->value) {
      st = GMARK_ANIM_OOM;
    }
  }
  if (st != GMARK_ANIM_OK) {
    kprop_free(&w->alloc, out);
    memset(out, 0, sizeof *out);
  }
  return st;
}

static int cmp_bytes(const char * a, size_t an, const char * b, size_t bn) {
  const size_t m = an < bn ? an : bn;
  const int c = m ? memcmp(a, b, m) : 0;
  return c ? c : (an < bn ? -1 : (an > bn ? 1 : 0));
}

/// "Compute missing keyframe offsets": the computed keyframe offsets of a list of keyframes.
static void compute_missing_offsets(kframe * frames, size_t n) {
  for (size_t i = 0; i < n; i++) {
    frames[i].computed = frames[i].offset_null ? 0.0 : frames[i].offset;
  }
  if (!n) {
    return;
  }
  bool first_set = !frames[0].offset_null, last_set = !frames[n - 1].offset_null;
  if (n > 1 && !first_set) {
    frames[0].computed = 0.0;
    first_set = true;
  }
  if (!last_set) {
    frames[n - 1].computed = 1.0;
    last_set = true;
  }
  /* each run of null offsets between two keyframes that have one */
  size_t a = 0;
  bool a_set = first_set && (n > 1 || !frames[0].offset_null);
  if (n == 1) {
    return;
  }
  for (size_t b = 1; b < n; b++) {
    const bool b_set = !frames[b].offset_null || b == n - 1;
    if (!b_set) {
      continue;
    }
    if (a_set) {
      const double oa = frames[a].computed, ob = frames[b].computed;
      const size_t m = b - a;
      for (size_t k = a + 1; k < b; k++) {
        frames[k].computed = oa + (ob - oa) * (double)(k - a) / (double)m;
      }
    }
    a = b;
    a_set = true;
  }
}

/// Parse an easing text for a keyframe ("parsing the easing property ... using the CSS syntax defined for the easing member of EffectTiming": a failure is a TypeError).
static GMARK_Anim_Status keyframe_easing(const GMARK_Anim_World * w, const GMARK_Anim_Text * text, GMARK_CSS_Easing ** out, char ** serialized, size_t * serialized_length) {
  GMARK_CSS_Easing * e = NULL;
  const GMARK_Anim_Status st = gmark_anim_easing_parse(anim_world_registry(w), text->data ? text->data : "linear", text->data ? text->length : 6, &w->alloc, &e);
  if (st != GMARK_ANIM_OK) {
    return st == GMARK_ANIM_INVALID ? GMARK_ANIM_TYPE_ERROR : st;
  }
  if (out) {
    char * text_out = NULL;
    size_t n = 0;
    const GMARK_CSS_Status ss = gmark_css_easing_serialize_buffer(e, &w->alloc, &text_out, &n);
    if (ss != GMARK_CSS_OK) {
      gmark_css_easing_free(e);
      return ss == GMARK_CSS_E_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_INVALID;
    }
    *out = e;
    *serialized = text_out;
    *serialized_length = n;
  }
  else {
    gmark_css_easing_free(e);
  }
  return GMARK_ANIM_OK;
}

/// The text of an easing function with every digit of its numbers, to make the same function again (the text that is shown has six).
static char * easing_exact(const GMARK_Allocator * a, const GMARK_CSS_Easing * easing, size_t * length) {
  char * text = NULL;
  css_exact_numbers_enter();
  const GMARK_CSS_Status st = gmark_css_easing_serialize_buffer(easing, a, &text, length);
  css_exact_numbers_leave();
  return st == GMARK_CSS_OK ? text : NULL;
}

/// The two texts of a parsed value: the exact one, which it is computed from, and the one that is shown (NULL when it is the same text). GMARK_CSS_E_OOM on memory.
static GMARK_CSS_Status value_texts(const GMARK_Allocator * a, const GMARK_CSS_Property_Value * pv, char ** exact, size_t * exact_length, char ** shown, size_t * shown_length) {
  char * made[2] = {NULL, NULL};
  size_t n[2] = {0, 0};
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (int i = 0; i < 2 && st == GMARK_CSS_OK; i++) {
    GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
    so.allocator = a;
    if (i == 0) {
      so.numbers = GMARK_CSS_NUMBERS_EXACT;
    }
    char * text = NULL;
    st = gmark_css_property_value_serialize_buffer(pv, &so, &text, &n[i]);
    if (st == GMARK_CSS_OK) {
      made[i] = dup_bytes(a, text, n[i]);
      gmark_css_serialize_buffer_free(&so, text);
      st = made[i] ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
    }
  }
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(a, made[0]);
    gmark_allocator_free(a, made[1]);
    return st;
  }
  if (n[0] == n[1] && memcmp(made[0], made[1], n[0]) == 0) {
    gmark_allocator_free(a, made[1]);
    made[1] = NULL;
    n[1] = 0;
  }
  *exact = made[0];
  *exact_length = n[0];
  *shown = made[1];
  *shown_length = n[1];
  return GMARK_CSS_OK;
}

/// The shown text of a pair whose value is a computed one with every digit (a CSS animation's or transition's keyframe). A value the parser does not write again as it was given keeps its one text.
static GMARK_Anim_Status show_computed(const GMARK_Anim_World * w, kprop * p) {
  GMARK_CSS_Property_Value pv;
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &w->alloc;
  const GMARK_CSS_Status ps = gmark_css_parse_property_text(anim_world_registry(w), p->name, p->name_length, p->value, p->value_length, &po, &pv);
  GMARK_CSS_Status st = ps == GMARK_CSS_E_OOM ? ps : GMARK_CSS_OK;
  if (ps == GMARK_CSS_OK && pv.outcome == GMARK_CSS_PROP_RESULT_VALID) {
    char *exact = NULL, *shown = NULL;
    size_t ne = 0, ns = 0;
    st = value_texts(&w->alloc, &pv, &exact, &ne, &shown, &ns);
    if (st == GMARK_CSS_OK && shown && ne == p->value_length && memcmp(exact, p->value, ne) == 0) {
      p->shown = shown;
      p->shown_length = ns;
      shown = NULL;
    }
    gmark_allocator_free(&w->alloc, exact);
    gmark_allocator_free(&w->alloc, shown);
  }
  gmark_css_property_value_free(&pv);
  return st == GMARK_CSS_E_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_OK;
}

/// "For each property-value pair in frame, parse the property value using the syntax specified for that property. If the property value is invalid according to the syntax for the property, discard the
/// property-value pair." The value of a pair that stays is serialized as CSSOM serializes a specified value.
static GMARK_Anim_Status finish_props(const GMARK_Anim_World * w, kframe * f) {
  const GMARK_CSS_Registry * reg = anim_world_registry(w);
  size_t kept = 0;
  GMARK_Anim_Status result = GMARK_ANIM_OK;
  for (size_t i = 0; i < f->nprops; i++) {
    kprop * p = &f->props[i];
    GMARK_CSS_Property_Value pv;
    GMARK_CSS_Property_Options po;
    memset(&po, 0, sizeof po);
    po.allocator = &w->alloc;
    const GMARK_CSS_Status ps = gmark_css_parse_property_text(reg, p->name, p->name_length, p->value, p->value_length, &po, &pv);
    bool keep = false;
    if (ps == GMARK_CSS_E_OOM) {
      result = GMARK_ANIM_OOM;
    }
    else if (ps == GMARK_CSS_E_UNSUPPORTED) {
      keep = true;   /* a property the engine cannot judge: its text stands */
    }
    else if (ps == GMARK_CSS_OK && (pv.outcome == GMARK_CSS_PROP_RESULT_VALID || pv.outcome == GMARK_CSS_PROP_RESULT_WIDE || pv.outcome == GMARK_CSS_PROP_RESULT_PENDING)) {
      char *exact = NULL, *shown = NULL;
      size_t ne = 0, ns = 0;
      const GMARK_CSS_Status ss = value_texts(&w->alloc, &pv, &exact, &ne, &shown, &ns);
      if (ss == GMARK_CSS_OK) {
        gmark_allocator_free(&w->alloc, p->value);
        gmark_allocator_free(&w->alloc, p->shown);
        p->value = exact;
        p->value_length = ne;
        p->shown = shown;
        p->shown_length = ns;
        keep = true;
      }
      else if (ss == GMARK_CSS_E_OOM) {
        result = GMARK_ANIM_OOM;
      }
      else {
        keep = true;
      }
    }
    gmark_css_property_value_free(&pv);
    if (result != GMARK_ANIM_OK) {
      /* the pairs before this one are compacted and the slots between them and this one are stale: close the gap, so that the frame owns exactly the pairs it holds */
      memmove(&f->props[kept], &f->props[i], (f->nprops - i) * sizeof *p);
      f->nprops = kept + (f->nprops - i);
      return result;
    }
    if (keep) {
      f->props[kept++] = *p;
    }
    else {
      kprop_free(&w->alloc, p);
    }
  }
  f->nprops = kept;
  return GMARK_ANIM_OK;
}

static bool finite_offset(const GMARK_Anim_Offset * o) {
  if (o->has_range) {
    /* a point of a named timeline range ("is interpreted as defined for @keyframes": `<timeline-range-name> <percentage [0,100]>`): a name that is a range, and a percentage in the range of the selector */
    return o->range_name >= GMARK_ANIM_RANGE_COVER && o->range_name <= GMARK_ANIM_RANGE_EXIT_CROSSING && o->range_percent >= 0.0 && o->range_percent <= 100.0;
  }
  return o->is_null || (o->value == o->value && o->value - o->value == 0.0);
}

/// Put what an offset said into a keyframe.
static void set_offset(kframe * f, const GMARK_Anim_Offset * o) {
  f->has_range = o->has_range;
  f->range_name = o->has_range ? (int)o->range_name : 0;
  f->range_percent = o->has_range ? o->range_percent : 0.0;
  f->offset_null = o->has_range ? false : o->is_null;
  f->offset = (o->has_range || o->is_null) ? 0.0 : o->value;
}

/// The steps that follow the assembly of "processed keyframes" in both forms.
static GMARK_Anim_Status finish_keyframes(GMARK_Anim_World * w, GMARK_Anim_Keyframes * k, const GMARK_Anim_Text * unused_easings, size_t n_unused) {
  /* "If processed keyframes is not loosely sorted by offset, throw a TypeError" */
  double previous = 0.0;
  bool have_previous = false;
  for (size_t i = 0; i < k->n; i++) {
    if (k->frames[i].offset_null || k->frames[i].has_range) {
      continue;   /* a keyframe attached to a named range has no offset until a timeline places it */
    }
    if (have_previous && k->frames[i].offset < previous) {
      return GMARK_ANIM_TYPE_ERROR;
    }
    previous = k->frames[i].offset;
    have_previous = true;
  }
  /* "If there exist any keyframe in processed keyframes whose keyframe offset is non-null and less than zero or greater than one, throw a TypeError" */
  for (size_t i = 0; i < k->n; i++) {
    if (!k->frames[i].offset_null && !k->frames[i].has_range && (k->frames[i].offset < 0.0 || k->frames[i].offset > 1.0)) {
      return GMARK_ANIM_TYPE_ERROR;
    }
  }
  for (size_t i = 0; i < k->n; i++) {
    GMARK_Anim_Status st = finish_props(w, &k->frames[i]);
    if (st != GMARK_ANIM_OK) {
      return st;
    }
  }
  /* "Let the easing function of frame be the result of parsing the easing property": a failure is a TypeError, after every property was read */
  for (size_t i = 0; i < k->n; i++) {
    kframe * f = &k->frames[i];
    GMARK_Anim_Text t = {f->easing_text, f->easing_length};
    GMARK_CSS_Easing * e = NULL;
    char * ser = NULL;
    size_t sl = 0;
    const GMARK_Anim_Status st = keyframe_easing(w, &t, &e, &ser, &sl);
    if (st != GMARK_ANIM_OK) {
      return st;
    }
    gmark_allocator_free(&w->alloc, f->easing_text);
    f->easing = e;
    f->easing_text = ser;
    f->easing_length = sl;
  }
  /* "Parse each of the values in unused easings ... if any of the values fail to parse, throw a TypeError" */
  for (size_t i = 0; i < n_unused; i++) {
    const GMARK_Anim_Status st = keyframe_easing(w, &unused_easings[i], NULL, NULL, NULL);
    if (st != GMARK_ANIM_OK) {
      return st;
    }
  }
  /* "the ones attached to a named range ... after any <percentage> keyframes" (CSS Animations 2, the computed keyframe order, which `@keyframes` follows and which an offset that is a TimelineRangeOffset is
     "interpreted as defined for"): the keyframes that have an offset or none, in the order they were given, then those attached to a range, in the order they were given. The missing offsets are computed
     among the first, and the computed offset of the others is NaN until a timeline places them. */
  size_t numeric = 0;
  for (size_t i = 0; i < k->n; i++) {
    if (!k->frames[i].has_range) {
      numeric++;
    }
  }
  if (numeric < k->n) {
    kframe * ordered = gmark_allocator_malloc(&w->alloc, k->n * sizeof *ordered);
    if (!ordered) {
      return GMARK_ANIM_OOM;
    }
    size_t at = 0, later = numeric;
    for (size_t i = 0; i < k->n; i++) {
      ordered[k->frames[i].has_range ? later++ : at++] = k->frames[i];
    }
    memcpy(k->frames, ordered, k->n * sizeof *ordered);
    gmark_allocator_free(&w->alloc, ordered);
  }
  compute_missing_offsets(k->frames, numeric);
  for (size_t i = numeric; i < k->n; i++) {
    volatile double zero = 0.0;
    k->frames[i].computed = zero / zero;
  }
  return GMARK_ANIM_OK;
}

/// Set the easing text of a frame to the text the binding read (parsed at the end), or "linear".
static GMARK_Anim_Status set_easing_text(const GMARK_Anim_World * w, kframe * f, const GMARK_Anim_Text * t) {
  gmark_allocator_free(&w->alloc, f->easing_text);
  f->easing_text = NULL;
  f->easing_length = 0;
  if (t->data) {
    f->easing_text = dup_bytes(&w->alloc, t->data, t->length);
    f->easing_length = t->length;
    return f->easing_text ? GMARK_ANIM_OK : GMARK_ANIM_OOM;
  }
  return GMARK_ANIM_OK;
}

/// Insert `p` into the properties of a frame, in the order of the code points of the names the object had them under ("Sort animation properties in ascending order").
static bool insert_sorted(const GMARK_Allocator * a, kframe * f, const kprop * p) {
  if (!kframe_add_prop(a, f, p)) {
    return false;
  }
  size_t i = f->nprops - 1;
  while (i > 0 && cmp_bytes(f->props[i - 1].input, f->props[i - 1].input_length, f->props[i].input, f->props[i].input_length) > 0) {
    const kprop t = f->props[i - 1];
    f->props[i - 1] = f->props[i];
    f->props[i] = t;
    i--;
  }
  return true;
}

static GMARK_Anim_Status process_array(GMARK_Anim_World * w, const GMARK_Anim_Keyframes_Argument * arg, GMARK_Anim_Keyframes * k) {
  for (size_t i = 0; i < arg->array_count; i++) {
    const GMARK_Anim_Keyframe_Like * in = &arg->array[i];
    if (!finite_offset(&in->offset)) {
      return GMARK_ANIM_TYPE_ERROR;
    }
    kframe * f = kf_push(k);
    if (!f) {
      return GMARK_ANIM_OOM;
    }
    if (in->null_entry) {
      continue;   /* a null or undefined element: a keyframe-like object with no members, the defaults */
    }
    set_offset(f, &in->offset);
    f->composite = in->composite;
    GMARK_Anim_Status st = set_easing_text(w, f, &in->easing);
    for (size_t j = 0; j < in->property_count && st == GMARK_ANIM_OK; j++) {
      const GMARK_Anim_Text * name = &in->properties[j].name;
      if (text_is(name, "offset") || text_is(name, "easing") || text_is(name, "composite")) {
        continue;
      }
      kprop p;
      bool skip = false;
      st = make_prop(w, name, &in->properties[j].value, &p, &skip);
      if (st == GMARK_ANIM_OK && !skip && !insert_sorted(&w->alloc, f, &p)) {
        kprop_free(&w->alloc, &p);
        st = GMARK_ANIM_OOM;
      }
    }
    if (st != GMARK_ANIM_OK) {
      return st;
    }
  }
  return finish_keyframes(w, k, NULL, 0);
}

static GMARK_Anim_Status process_indexed(GMARK_Anim_World * w, const GMARK_Anim_Keyframes_Argument * arg, GMARK_Anim_Keyframes * k) {
  const GMARK_Anim_Property_Indexed * in = arg->indexed;
  if (!in) {
    return GMARK_ANIM_INVALID;
  }
  for (size_t i = 0; i < in->offset_count; i++) {
    if (!finite_offset(&in->offsets[i])) {
      return GMARK_ANIM_TYPE_ERROR;
    }
  }
  /* the properties, sorted by the names they were given under (the order of "animation properties") */
  const size_t np = in->property_count;
  size_t * order = gmark_allocator_malloc(&w->alloc, (np ? np : 1) * sizeof *order);
  if (!order) {
    return GMARK_ANIM_OOM;
  }
  for (size_t i = 0; i < np; i++) {
    size_t j = i;
    while (j > 0 && cmp_bytes(in->properties[order[j - 1]].name.data, in->properties[order[j - 1]].name.length, in->properties[i].name.data, in->properties[i].name.length) > 0) {
      order[j] = order[j - 1];
      j--;
    }
    order[j] = i;
  }
  GMARK_Anim_Status st = GMARK_ANIM_OK;
  /* "For each member m: skip composite, easing and offset; for each value v a new keyframe with a null offset and the pair; compute missing keyframe offsets; add them to processed keyframes" */
  double * computed = NULL;
  size_t ncomputed = 0, capcomputed = 0;
  for (size_t oi = 0; oi < np && st == GMARK_ANIM_OK; oi++) {
    const GMARK_Anim_Property_List_Input * m = &in->properties[order[oi]];
    if (text_is(&m->name, "offset") || text_is(&m->name, "easing") || text_is(&m->name, "composite")) {
      continue;
    }
    kprop proto;
    bool skip = false;
    st = make_prop(w, &m->name, &(GMARK_Anim_Text){"", 0}, &proto, &skip);
    if (st != GMARK_ANIM_OK || skip) {
      continue;
    }
    const size_t first = k->n;
    for (size_t vi = 0; vi < m->value_count && st == GMARK_ANIM_OK; vi++) {
      kframe * f = kf_push(k);
      if (!f) {
        st = GMARK_ANIM_OOM;
        break;
      }
      if (ncomputed == capcomputed) {
        const size_t cap = capcomputed ? capcomputed * 2 : 8;
        double * bigger = gmark_allocator_realloc(&w->alloc, computed, cap * sizeof *bigger);
        if (!bigger) {
          st = GMARK_ANIM_OOM;
          break;
        }
        computed = bigger;
        capcomputed = cap;
      }
      computed[ncomputed++] = 0.0;
      kprop p = {0};
      p.name = dup_bytes(&w->alloc, proto.name, proto.name_length);
      p.name_length = proto.name_length;
      p.idl = dup_bytes(&w->alloc, proto.idl, proto.idl_length);
      p.idl_length = proto.idl_length;
      p.input = dup_bytes(&w->alloc, proto.input, proto.input_length);
      p.input_length = proto.input_length;
      p.value = dup_bytes(&w->alloc, m->values[vi].data ? m->values[vi].data : "", m->values[vi].length);
      p.value_length = m->values[vi].length;
      if (!p.name || !p.idl || !p.input || !p.value || !kframe_add_prop(&w->alloc, f, &p)) {
        kprop_free(&w->alloc, &p);
        st = GMARK_ANIM_OOM;
      }
    }
    kprop_free(&w->alloc, &proto);
    if (st == GMARK_ANIM_OK) {
      const size_t count = k->n - first;
      for (size_t vi = 0; vi < count; vi++) {
        computed[first + vi] = count > 1 ? (double)vi / (double)(count - 1) : 1.0;
      }
    }
  }
  gmark_allocator_free(&w->alloc, order);
  if (st != GMARK_ANIM_OK) {
    gmark_allocator_free(&w->alloc, computed);
    return st;
  }
  /* "Sort processed keyframes by the computed keyframe offset of each keyframe in increasing order", stably */
  for (size_t i = 1; i < k->n; i++) {
    size_t j = i;
    while (j > 0 && computed[j - 1] > computed[j]) {
      const double td = computed[j - 1];
      computed[j - 1] = computed[j];
      computed[j] = td;
      const kframe tf = k->frames[j - 1];
      k->frames[j - 1] = k->frames[j];
      k->frames[j] = tf;
      j--;
    }
  }
  /* "Merge adjacent keyframes in processed keyframes when they have equal computed keyframe offsets": into a new array, so that a failure leaves nothing half moved (a keyframe that was moved is zeroed) */
  size_t groups = 0;
  for (size_t i = 0; i < k->n; i++) {
    groups += !(i > 0 && computed[i] == computed[i - 1]);
  }
  kframe * merged = gmark_allocator_calloc(&w->alloc, groups ? groups : 1, sizeof *merged);
  if (!merged) {
    gmark_allocator_free(&w->alloc, computed);
    return GMARK_ANIM_OOM;
  }
  size_t g = 0;
  for (size_t i = 0; i < k->n && st == GMARK_ANIM_OK; i++) {
    if (i > 0 && computed[i] == computed[i - 1]) {
      kframe * into = &merged[g - 1];
      kprop * bigger = gmark_allocator_realloc(&w->alloc, into->props, (into->nprops + k->frames[i].nprops + 1) * sizeof *bigger);
      if (!bigger) {
        st = GMARK_ANIM_OOM;
        break;
      }
      into->props = bigger;
      for (size_t j = 0; j < k->frames[i].nprops; j++) {
        into->props[into->nprops++] = k->frames[i].props[j];
      }
      gmark_allocator_free(&w->alloc, k->frames[i].props);
      gmark_allocator_free(&w->alloc, k->frames[i].easing_text);
      memset(&k->frames[i], 0, sizeof k->frames[i]);
      continue;
    }
    merged[g++] = k->frames[i];
    memset(&k->frames[i], 0, sizeof k->frames[i]);
  }
  gmark_allocator_free(&w->alloc, computed);
  if (st != GMARK_ANIM_OK) {
    for (size_t i = 0; i < g; i++) {
      kframe_free(&w->alloc, &merged[i]);
    }
    gmark_allocator_free(&w->alloc, merged);
    return st;
  }
  gmark_allocator_free(&w->alloc, k->frames);
  k->frames = merged;
  k->n = groups;
  k->cap = groups ? groups : 1;
  /* "Assign each value in offsets to the keyframe offset of the keyframe with the corresponding position, until the end of either sequence is reached" */
  for (size_t i = 0; i < in->offset_count && i < k->n; i++) {
    set_offset(&k->frames[i], &in->offsets[i]);
  }
  /* "easings": as given, or linear, repeated to the number of keyframes; the excess is validated */
  const size_t ne = in->easing_count;
  GMARK_Anim_Text linear = {NULL, 0};
  for (size_t i = 0; i < k->n && st == GMARK_ANIM_OK; i++) {
    st = set_easing_text(w, &k->frames[i], ne ? &in->easings[i % ne] : &linear);
  }
  /* "composite modes": repeated; `auto` is the default and assigned nothing */
  const size_t nc = in->composite_count;
  for (size_t i = 0; nc && i < k->n; i++) {
    k->frames[i].composite = in->composites[i % nc];
  }
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  return finish_keyframes(w, k, ne > k->n ? in->easings + k->n : NULL, ne > k->n ? ne - k->n : 0);
}

GMARK_Anim_Status gmark_anim_offset_parse(GMARK_Anim_World * world, const char * text, size_t length, GMARK_Anim_Offset * out) {
  if (!world || !out || (!text && length)) {
    return GMARK_ANIM_INVALID;
  }
  memset(out, 0, sizeof *out);
  bool valid = false;
  GMARK_CSS_Keyframe_Selector sel;
  const GMARK_CSS_Status st = gmark_css_keyframe_selector_parse(text, length, &world->alloc, &valid, &sel);
  if (st == GMARK_CSS_E_OOM) {
    return GMARK_ANIM_OOM;
  }
  if (st != GMARK_CSS_OK || !valid) {
    return GMARK_ANIM_TYPE_ERROR;   /* "If the DOMString fails to parse as a valid <keyframe-selector>, then the keyframe is invalid, and will throw a TypeError when processed" */
  }
  if (sel.has_range) {
    out->has_range = true;
    out->range_name = (GMARK_Anim_Range_Name)sel.range_name;   /* the two enums of the named ranges are in one order */
    out->range_percent = sel.range_percent;
  }
  else {
    out->value = sel.offset;
  }
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_keyframes_process(GMARK_Anim_World * world, const GMARK_Anim_Keyframes_Argument * arg, GMARK_Anim_Keyframes ** out) {
  if (!world || !out) {
    return GMARK_ANIM_INVALID;
  }
  *out = NULL;
  GMARK_Anim_Keyframes * k = kf_new(&world->alloc);
  if (!k) {
    return GMARK_ANIM_OOM;
  }
  GMARK_Anim_Status st = GMARK_ANIM_OK;
  if (arg && arg->kind == GMARK_ANIM_KEYFRAMES_ARRAY) {
    st = process_array(world, arg, k);
  }
  else if (arg && arg->kind == GMARK_ANIM_KEYFRAMES_INDEXED) {
    st = process_indexed(world, arg, k);
  }
  else if (arg && arg->kind != GMARK_ANIM_KEYFRAMES_NULL) {
    st = GMARK_ANIM_INVALID;
  }
  if (st != GMARK_ANIM_OK) {
    gmark_anim_keyframes_free(k);
    return st;
  }
  *out = k;
  return GMARK_ANIM_OK;
}

/* ---- the effect ---------------------------------------------------------------------------------------------------------------------------------- */

struct GMARK_Anim_Effect {
  GMARK_Anim_World * world;
  GMARK_Anim_Animation * animation;       ///< The animation that holds it (its timing is the animation's), or NULL.
  const void * target;
  char * pseudo;                          ///< The pseudo-element selector with two colons, or NULL.
  size_t pseudo_length;
  char * key;                             ///< The key of the pseudo-element as the tracker has it: the name without colons ("" for the element).
  size_t key_length;
  GMARK_Anim_Composite composite;
  GMARK_Anim_Iteration_Composite iteration;
  GMARK_Anim_Effect_Timing timing;
  GMARK_CSS_Easing * easing;              ///< The effect easing function (owned): `timing.easing` points at it.
  char * easing_text;                     ///< Its serialization (owned).
  size_t easing_length;
  GMARK_Anim_Keyframes * keyframes;       ///< The keyframes (owned); NULL for an effect that is a view of a CSS animation or transition.
  bool released;                          ///< The binding says nothing refers to the effect object any more (gmark_anim_world_release_effect()).
  GMARK_Anim_Kind css_kind;               ///< Not 0: the effect is the view of a CSS animation or transition (its keyframes, timing and target are the style's, which this object reads).
  uint64_t css_id;
  /* the keyframes as the sampler reads them (built on demand, dropped when the keyframes change) */
  GMARK_CSS_Keyframe * sframes;
  GMARK_CSS_Keyframe_Property * sprops;
  const GMARK_CSS_Easing ** seasings;
  signed char * scomposites;
  size_t sn;                              ///< How many keyframes the sampler has: all of them, less those attached to a range that the timeline has none of.
  bool sampler_ready;
};

static void effect_touch(GMARK_Anim_Effect * e) {
  anim_world_touch(e->world);
}

static void sampler_drop(GMARK_Anim_Effect * e) {
  const GMARK_Allocator * a = &e->world->alloc;
  gmark_allocator_free(a, e->sframes);
  gmark_allocator_free(a, e->sprops);
  gmark_allocator_free(a, (void *)e->seasings);
  gmark_allocator_free(a, e->scomposites);
  e->sframes = NULL;
  e->sprops = NULL;
  e->seasings = NULL;
  e->scomposites = NULL;
  e->sn = 0;
  e->sampler_ready = false;
}

static void effect_free(GMARK_Anim_Effect * e) {
  if (!e) {
    return;
  }
  const GMARK_Allocator * a = &e->world->alloc;
  sampler_drop(e);
  gmark_allocator_free(a, e->pseudo);
  gmark_allocator_free(a, e->key);
  gmark_css_easing_free(e->easing);
  gmark_allocator_free(a, e->easing_text);
  gmark_anim_keyframes_free(e->keyframes);
  gmark_allocator_free(a, e);
}

static GMARK_Anim_Status effect_alloc(GMARK_Anim_World * w, GMARK_Anim_Effect ** out) {
  GMARK_Anim_Effect * e = gmark_allocator_calloc(&w->alloc, 1, sizeof *e);
  if (!e) {
    return GMARK_ANIM_OOM;
  }
  e->world = w;
  e->timing = gmark_anim_timing_default();
  GMARK_Anim_Effect ** bigger = w->neffects == w->capeffects ? gmark_allocator_realloc(&w->alloc, w->effects, (w->capeffects ? w->capeffects * 2 : 8) * sizeof *bigger) : w->effects;
  if (!bigger) {
    gmark_allocator_free(&w->alloc, e);
    return GMARK_ANIM_OOM;
  }
  if (w->neffects == w->capeffects) {
    w->capeffects = w->capeffects ? w->capeffects * 2 : 8;
  }
  w->effects = bigger;
  w->effects[w->neffects++] = e;
  *out = e;
  return GMARK_ANIM_OK;
}

/// Take an effect that was added to the world's list and is not made out of it again.
static void effect_discard(GMARK_Anim_World * w, GMARK_Anim_Effect * e) {
  for (size_t i = 0; i < w->neffects; i++) {
    if (w->effects[i] == e) {
      memmove(&w->effects[i], &w->effects[i + 1], (w->neffects - i - 1) * sizeof *w->effects);
      w->neffects--;
      break;
    }
  }
  effect_free(e);
}

void anim_effects_free(GMARK_Anim_World * w) {
  for (size_t i = 0; i < w->neffects; i++) {
    effect_free(w->effects[i]);
  }
  gmark_allocator_free(&w->alloc, w->effects);
  w->effects = NULL;
  w->neffects = w->capeffects = 0;
}

/// Parse the text of an `easing` member: the easing function, its serialization.
static GMARK_Anim_Status parse_timing_easing(GMARK_Anim_World * w, const GMARK_Anim_Text * text, GMARK_CSS_Easing ** easing, char ** serialized, size_t * length) {
  return keyframe_easing(w, text, easing, serialized, length);
}

static bool ascii_ieq(const char * a, const char * lower, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const char c = a[i] >= 'A' && a[i] <= 'Z' ? (char)(a[i] + 32) : a[i];
    if (c != lower[i]) {
      return false;
    }
  }
  return true;
}

/// "Pseudo-element parsing": the selector with two colons, and its key. `text` NULL is `null`.
static GMARK_Anim_Status parse_pseudo_target(GMARK_Anim_World * w, const GMARK_Anim_Text * text, char ** pseudo, size_t * pseudo_length, char ** key, size_t * key_length) {
  *pseudo = NULL;
  *pseudo_length = 0;
  *key = NULL;
  *key_length = 0;
  if (!text || !text->data) {
    return GMARK_ANIM_OK;
  }
  bool valid = false;
  GMARK_CSS_Status cs = css_pseudo_target(anim_world_core(w), &w->alloc, text->data, text->length, key, key_length, &valid);
  if (cs == GMARK_CSS_E_OOM) {
    return GMARK_ANIM_OOM;
  }
  if (cs != GMARK_CSS_OK || !valid) {
    return GMARK_ANIM_SYNTAX_ERROR;
  }
  /* "If value is one of the legacy Selectors Level 2 single-colon selectors (':before', ':after', ':first-letter', or ':first-line'), then return the equivalent two-colon selector" */
  const bool legacy = text->length >= 2 && text->data[0] == ':' && text->data[1] != ':' &&
      ((text->length == 7 && ascii_ieq(text->data, ":before", 7)) || (text->length == 6 && ascii_ieq(text->data, ":after", 6)) ||
       (text->length == 13 && ascii_ieq(text->data, ":first-letter", 13)) || (text->length == 11 && ascii_ieq(text->data, ":first-line", 11)));
  char * copy = gmark_allocator_malloc(&w->alloc, text->length + 2);
  if (!copy) {
    gmark_allocator_free(&w->alloc, *key);
    *key = NULL;
    return GMARK_ANIM_OOM;
  }
  size_t at = 0;
  if (legacy) {
    copy[at++] = ':';
  }
  memcpy(copy + at, text->data, text->length);
  at += text->length;
  copy[at] = '\0';
  *pseudo = copy;
  *pseudo_length = at;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_world_effect_new(GMARK_Anim_World * w, const void * target, const GMARK_Anim_Keyframes_Argument * keyframes, const GMARK_Anim_Effect_Options * options,
    GMARK_Anim_Effect ** out) {
  if (!w || !out) {
    return GMARK_ANIM_INVALID;
  }
  *out = NULL;
  GMARK_Anim_Effect * e = NULL;
  GMARK_Anim_Status st = effect_alloc(w, &e);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  e->target = target;
  /* the effect's easing function: linear */
  GMARK_Anim_Text linear = {NULL, 0};
  st = parse_timing_easing(w, &linear, &e->easing, &e->easing_text, &e->easing_length);
  if (st == GMARK_ANIM_OK && options && options->has_pseudo) {
    st = parse_pseudo_target(w, &options->pseudo, &e->pseudo, &e->pseudo_length, &e->key, &e->key_length);
  }
  if (st == GMARK_ANIM_OK && options) {
    /* "Update the timing properties of an animation effect": the members that exist are validated, then assigned */
    GMARK_Anim_Optional_Timing in = options->timing;
    GMARK_CSS_Easing * easing = NULL;
    char * text = NULL;
    size_t tl = 0;
    if (in.present & GMARK_ANIM_TIMING_EASING) {
      st = parse_timing_easing(w, &options->easing, &easing, &text, &tl);
      in.values.easing = easing;
    }
    if (st == GMARK_ANIM_OK) {
      st = gmark_anim_timing_update(&e->timing, &in);
    }
    if (st == GMARK_ANIM_OK && easing) {
      gmark_css_easing_free(e->easing);
      gmark_allocator_free(&w->alloc, e->easing_text);
      e->easing = easing;
      e->easing_text = text;
      e->easing_length = tl;
    }
    else {
      gmark_css_easing_free(easing);
      gmark_allocator_free(&w->alloc, text);
    }
    if (st == GMARK_ANIM_OK && options->has_composite) {
      e->composite = options->composite;
    }
    if (st == GMARK_ANIM_OK && options->has_iteration_composite) {
      e->iteration = options->iteration_composite;
    }
  }
  e->timing.easing = e->easing;
  if (st == GMARK_ANIM_OK) {
    st = gmark_anim_keyframes_process(w, keyframes, &e->keyframes);
  }
  if (st != GMARK_ANIM_OK) {
    effect_discard(w, e);
    return st;
  }
  *out = e;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_world_effect_copy(GMARK_Anim_World * w, const GMARK_Anim_Effect * src, GMARK_Anim_Effect ** out) {
  if (!w || !src || !out) {
    return GMARK_ANIM_INVALID;
  }
  *out = NULL;
  GMARK_Anim_Effect * e = NULL;
  GMARK_Anim_Status st = effect_alloc(w, &e);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  e->target = src->target;
  e->composite = src->composite;
  e->iteration = src->iteration;
  if (src->pseudo) {
    e->pseudo = dup_bytes(&w->alloc, src->pseudo, src->pseudo_length);
    e->pseudo_length = src->pseudo_length;
    e->key = dup_bytes(&w->alloc, src->key, src->key_length);
    e->key_length = src->key_length;
    if (!e->pseudo || !e->key) {
      st = GMARK_ANIM_OOM;
    }
  }
  GMARK_Anim_Effect_Timing t;
  GMARK_CSS_String easing_text = {NULL, 0};
  if (st == GMARK_ANIM_OK) {
    st = gmark_anim_effect_get_timing(src, &t, &easing_text);
  }
  if (st == GMARK_ANIM_OK) {
    size_t n = 0;
    char * exact = t.easing ? easing_exact(&w->alloc, t.easing, &n) : NULL;
    GMARK_Anim_Text text = {exact ? exact : easing_text.data, exact ? n : easing_text.length};
    st = t.easing && !exact ? GMARK_ANIM_OOM : parse_timing_easing(w, &text, &e->easing, &e->easing_text, &e->easing_length);
    gmark_allocator_free(&w->alloc, exact);
    e->timing = t;
    e->timing.easing = e->easing;
  }
  if (st == GMARK_ANIM_OK) {
    st = gmark_anim_effect_get_keyframes((GMARK_Anim_Effect *)(uintptr_t)src, &e->keyframes);
  }
  if (st != GMARK_ANIM_OK) {
    effect_discard(w, e);
    return st;
  }
  *out = e;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_world_effect_of(GMARK_Anim_World * w, GMARK_Anim_Animation * a, GMARK_Anim_Effect ** out) {
  if (!w || !a || !out) {
    return GMARK_ANIM_INVALID;
  }
  *out = gmark_anim_animation_effect(a);
  if (*out) {
    (*out)->released = false;   /* the binding holds the effect again (a new wrapper) */
    return GMARK_ANIM_OK;
  }
  const control_t * c = NULL;
  for (size_t i = 0; i < w->ncontrols; i++) {
    if (w->controls[i].animation == a) {
      c = &w->controls[i];
    }
  }
  GMARK_Anim_Animation_State s;
  if (!c || c->kind == GMARK_ANIM_KIND_SCRIPT || gmark_anim_animation_state(a, anim_world_now(w), &s) != GMARK_ANIM_OK || !s.has_effect) {
    return GMARK_ANIM_OK;   /* an animation with no effect (idle, `effect = null`): NULL */
  }
  GMARK_Anim_Effect * e = NULL;
  GMARK_Anim_Status st = effect_alloc(w, &e);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  e->css_kind = c->kind;
  e->css_id = c->id;
  e->target = c->element;
  if (c->pseudo_length) {
    e->pseudo = dup_bytes(&w->alloc, c->pseudo, c->pseudo_length);
    e->pseudo_length = c->pseudo_length;
    e->key = dup_bytes(&w->alloc, c->key ? c->key : "", c->key_length);   /* the owner's key, as an effect's target has it */
    e->key_length = c->key_length;
    if (!e->pseudo || !e->key) {
      st = GMARK_ANIM_OOM;
    }
  }
  GMARK_Anim_Text linear = {NULL, 0};
  if (st == GMARK_ANIM_OK) {
    st = parse_timing_easing(w, &linear, &e->easing, &e->easing_text, &e->easing_length);
  }
  if (st != GMARK_ANIM_OK) {
    effect_discard(w, e);
    return st;
  }
  e->animation = a;
  anim_effect_put(a, e);
  *out = e;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Animation * gmark_anim_effect_animation(const GMARK_Anim_Effect * e) {
  return e ? e->animation : NULL;
}

GMARK_Anim_Status gmark_anim_effect_get_target(const GMARK_Anim_Effect * e, const void ** element, GMARK_CSS_String * pseudo) {
  if (!e || !element) {
    return GMARK_ANIM_INVALID;
  }
  *element = e->target;
  if (pseudo) {
    *pseudo = (GMARK_CSS_String){e->pseudo ? e->pseudo : "", e->pseudo ? e->pseudo_length : 0};
  }
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_effect_set_target(GMARK_Anim_Effect * e, const void * element) {
  if (!e) {
    return GMARK_ANIM_INVALID;
  }
  if (e->css_kind) {
    return GMARK_ANIM_NOT_SUPPORTED;
  }
  e->target = element;
  effect_touch(e);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_effect_set_pseudo(GMARK_Anim_Effect * e, const char * text, size_t length) {
  if (!e || (!text && length)) {
    return GMARK_ANIM_INVALID;
  }
  if (e->css_kind) {
    return GMARK_ANIM_NOT_SUPPORTED;
  }
  GMARK_Anim_Text t = {text, length};
  char * pseudo = NULL;
  char * key = NULL;
  size_t pl = 0, kl = 0;
  const GMARK_Anim_Status st = parse_pseudo_target(e->world, text ? &t : NULL, &pseudo, &pl, &key, &kl);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  gmark_allocator_free(&e->world->alloc, e->pseudo);
  gmark_allocator_free(&e->world->alloc, e->key);
  e->pseudo = pseudo;
  e->pseudo_length = pl;
  e->key = key;
  e->key_length = kl;
  effect_touch(e);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Composite gmark_anim_effect_get_composite(const GMARK_Anim_Effect * e) {
  if (e && e->css_kind == GMARK_ANIM_KIND_CSS_ANIMATION) {
    bool found = false;
    GMARK_Anim_Info info;
    if (gmark_anim_world_find(e->world, e->css_kind, e->css_id, &found, &info) == GMARK_ANIM_OK && found) {
      return info.composite;
    }
  }
  return e ? e->composite : GMARK_ANIM_COMPOSITE_REPLACE;
}

GMARK_Anim_Status gmark_anim_effect_set_composite(GMARK_Anim_Effect * e, GMARK_Anim_Composite c) {
  if (!e || (c != GMARK_ANIM_COMPOSITE_REPLACE && c != GMARK_ANIM_COMPOSITE_ADD && c != GMARK_ANIM_COMPOSITE_ACCUMULATE)) {
    return GMARK_ANIM_INVALID;
  }
  if (e->css_kind) {
    return GMARK_ANIM_NOT_SUPPORTED;
  }
  e->composite = c;
  effect_touch(e);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Iteration_Composite gmark_anim_effect_get_iteration_composite(const GMARK_Anim_Effect * e) {
  return e ? e->iteration : GMARK_ANIM_ITERATION_REPLACE;
}

GMARK_Anim_Status gmark_anim_effect_set_iteration_composite(GMARK_Anim_Effect * e, GMARK_Anim_Iteration_Composite c) {
  if (!e || (c != GMARK_ANIM_ITERATION_REPLACE && c != GMARK_ANIM_ITERATION_ACCUMULATE)) {
    return GMARK_ANIM_INVALID;
  }
  e->iteration = c;
  effect_touch(e);
  return GMARK_ANIM_OK;
}

/// The effect of a CSS animation or transition shows the timing the Animation holds; its easing is serialized by the record that owns it, and copied here when asked.
static GMARK_Anim_Status css_view_easing(GMARK_Anim_Effect * e) {
  bool found = false;
  GMARK_Anim_Info info;
  GMARK_Anim_Status st = gmark_anim_world_find(e->world, e->css_kind, e->css_id, &found, &info);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  if (!found) {
    return GMARK_ANIM_OK;   /* the animation has left the document: the easing it had stays */
  }
  char * copy = dup_bytes(&e->world->alloc, info.easing.data ? info.easing.data : "linear", info.easing.data ? info.easing.length : 6);
  if (!copy) {
    return GMARK_ANIM_OOM;
  }
  gmark_allocator_free(&e->world->alloc, e->easing_text);
  e->easing_text = copy;
  e->easing_length = info.easing.data ? info.easing.length : 6;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_effect_get_timing(const GMARK_Anim_Effect * e, GMARK_Anim_Effect_Timing * timing, GMARK_CSS_String * easing) {
  if (!e) {
    return GMARK_ANIM_INVALID;
  }
  if (e->css_kind) {
    const GMARK_Anim_Status st = css_view_easing((GMARK_Anim_Effect *)(uintptr_t)e);
    if (st != GMARK_ANIM_OK) {
      return st;
    }
  }
  if (timing) {
    *timing = e->timing;
    if (e->animation) {
      (void)gmark_anim_animation_get_timing(e->animation, timing);
    }
  }
  if (easing) {
    *easing = (GMARK_CSS_String){e->easing_text, e->easing_length};
  }
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_effect_update_timing(GMARK_Anim_Effect * e, const GMARK_Anim_Optional_Timing * input, const GMARK_Anim_Text * easing, GMARK_Anim_Time now) {
  if (!e || !input) {
    return GMARK_ANIM_INVALID;
  }
  GMARK_Anim_World * w = e->world;
  if (e->css_kind == GMARK_ANIM_KIND_CSS_TRANSITION) {
    return GMARK_ANIM_NOT_SUPPORTED;   /* the timing of a CSS transition is its style change event's: Transitions 2 has no rule for a script that changes it */
  }
  if (e->css_kind == GMARK_ANIM_KIND_CSS_ANIMATION) {
    const GMARK_Anim_Status us = css_tracker_update_animation_timing(w->tracker, anim_world_registry(w), e->css_id, input, easing ? easing->data : NULL, easing ? easing->length : 0);
    if (us == GMARK_ANIM_OK) {
      effect_touch(e);
    }
    return us;
  }
  GMARK_Anim_Optional_Timing in = *input;
  GMARK_CSS_Easing * next = NULL;
  char * text = NULL;
  size_t tl = 0;
  GMARK_Anim_Status st = GMARK_ANIM_OK;
  if (in.present & GMARK_ANIM_TIMING_EASING) {
    st = parse_timing_easing(w, easing ? easing : &(GMARK_Anim_Text){NULL, 0}, &next, &text, &tl);
    in.values.easing = next;
  }
  if (st == GMARK_ANIM_OK) {
    if (e->animation) {
      st = gmark_anim_animation_update_effect_timing(e->animation, &in, now);
      if (st == GMARK_ANIM_OK) {
        (void)gmark_anim_animation_get_timing(e->animation, &e->timing);
      }
    }
    else {
      GMARK_Anim_Effect_Timing t = e->timing;
      st = gmark_anim_timing_update(&t, &in);
      if (st == GMARK_ANIM_OK) {
        GMARK_Anim_Computed_Timing c;
        st = gmark_anim_computed_timing(&t, (GMARK_Anim_Time){false, 0.0}, 1.0, false, &c);
      }
      if (st == GMARK_ANIM_OK) {
        e->timing = t;
      }
    }
  }
  if (st == GMARK_ANIM_OK && next) {
    gmark_css_easing_free(e->easing);
    gmark_allocator_free(&w->alloc, e->easing_text);
    e->easing = next;
    e->easing_text = text;
    e->easing_length = tl;
    next = NULL;
    text = NULL;
  }
  gmark_css_easing_free(next);
  gmark_allocator_free(&w->alloc, text);
  if (st == GMARK_ANIM_OK) {
    effect_touch(e);
  }
  return st;
}

static GMARK_Anim_Status effect_computed_timing(const GMARK_Anim_Effect * e, GMARK_Anim_Time now, bool endpoint_inclusive, GMARK_Anim_Computed_Timing * out);

GMARK_Anim_Status gmark_anim_effect_get_computed_timing(const GMARK_Anim_Effect * e, GMARK_Anim_Time now, GMARK_Anim_Computed_Timing * out) {
  return effect_computed_timing(e, now, false, out);
}

static GMARK_Anim_Status effect_computed_timing(const GMARK_Anim_Effect * e, GMARK_Anim_Time now, bool endpoint_inclusive, GMARK_Anim_Computed_Timing * out) {
  if (!e || !out) {
    return GMARK_ANIM_INVALID;
  }
  GMARK_Anim_Effect_Timing t;
  (void)gmark_anim_effect_get_timing(e, &t, NULL);
  if (e->animation) {
    /* the timing the animation plays with: normalized to the attachment range under a progress-based timeline (Web Animations 2) */
    GMARK_Anim_Effect_Timing used;
    if (gmark_anim_animation_used_timing(e->animation, &used) == GMARK_ANIM_OK) {
      t = used;
    }
  }
  GMARK_Anim_Time local = {false, 0.0};
  double rate = 1.0;
  if (e->animation) {
    GMARK_Anim_Animation_State s;
    if (gmark_anim_animation_state(e->animation, now, &s) == GMARK_ANIM_OK) {
      local = s.current_time;
      rate = s.playback_rate;
    }
  }
  return gmark_anim_computed_timing(&t, local, rate, endpoint_inclusive, out);
}

/* ---- the keyframes of an effect ----------------------------------------------------------------------------------------------------------------- */

static bool effect_place(const GMARK_Anim_Effect * e, int range_name, double percent, double * offset);

static GMARK_Anim_Keyframes * kf_clone(GMARK_Anim_World * w, const GMARK_Anim_Keyframes * src) {
  GMARK_Anim_Keyframes * k = kf_new(&w->alloc);
  if (!k) {
    return NULL;
  }
  for (size_t i = 0; i < src->n; i++) {
    const kframe * f = &src->frames[i];
    kframe * c = kf_push(k);
    if (!c) {
      gmark_anim_keyframes_free(k);
      return NULL;
    }
    c->offset_null = f->offset_null;
    c->offset = f->offset;
    c->computed = f->computed;
    c->has_range = f->has_range;
    c->range_name = f->range_name;
    c->range_percent = f->range_percent;
    c->composite = f->composite;
    GMARK_Anim_Status st = GMARK_ANIM_OK;
    if (f->easing_text) {
      c->easing_text = dup_bytes(&w->alloc, f->easing_text, f->easing_length);
      c->easing_length = f->easing_length;
      st = c->easing_text ? GMARK_ANIM_OK : GMARK_ANIM_OOM;
    }
    if (st == GMARK_ANIM_OK && f->easing) {
      /* the easing function is made again from its serialization with every digit: the text the call serializes it to is the one that is held already */
      GMARK_Anim_Text t = {NULL, 0};
      char * exact = easing_exact(&w->alloc, f->easing, &t.length);
      t.data = exact;
      char * again = NULL;
      size_t again_length = 0;
      st = exact ? keyframe_easing(w, &t, &c->easing, &again, &again_length) : GMARK_ANIM_OOM;
      gmark_allocator_free(&w->alloc, exact);
      gmark_allocator_free(&w->alloc, again);
    }
    for (size_t j = 0; j < f->nprops && st == GMARK_ANIM_OK; j++) {
      kprop p = {0};
      p.name = dup_bytes(&w->alloc, f->props[j].name, f->props[j].name_length);
      p.name_length = f->props[j].name_length;
      p.idl = dup_bytes(&w->alloc, f->props[j].idl, f->props[j].idl_length);
      p.idl_length = f->props[j].idl_length;
      p.input = dup_bytes(&w->alloc, f->props[j].input ? f->props[j].input : "", f->props[j].input_length);
      p.input_length = f->props[j].input_length;
      p.value = dup_bytes(&w->alloc, f->props[j].value, f->props[j].value_length);
      p.value_length = f->props[j].value_length;
      p.shown = f->props[j].shown ? dup_bytes(&w->alloc, f->props[j].shown, f->props[j].shown_length) : NULL;
      p.shown_length = f->props[j].shown_length;
      p.assumed = f->props[j].assumed;
      if (!p.name || !p.idl || !p.input || !p.value || (f->props[j].shown && !p.shown) || !kframe_add_prop(&w->alloc, c, &p)) {
        kprop_free(&w->alloc, &p);
        st = GMARK_ANIM_OOM;
      }
    }
    if (st != GMARK_ANIM_OK) {
      gmark_anim_keyframes_free(k);
      return NULL;
    }
  }
  return k;
}

/// The keyframes of the effect of a CSS transition: two, at 0 and 1, of the property it transitions, with the computed values of its start and its end ("the transition's effect ... a keyframe effect with two keyframes",
/// Transitions 2, "Animations"); their easing is linear (the transition's timing function is the effect's) and their composite operation is auto. A transition that has left the document has none.
static GMARK_Anim_Status transition_keyframes(GMARK_Anim_Effect * e, GMARK_Anim_Keyframes ** out) {
  GMARK_Anim_World * w = e->world;
  bool found = false;
  GMARK_Anim_Info info;
  GMARK_Anim_Status st = gmark_anim_world_find(w, e->css_kind, e->css_id, &found, &info);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  GMARK_Anim_Keyframes * k = kf_new(&w->alloc);
  if (!k) {
    return GMARK_ANIM_OOM;
  }
  for (size_t i = 0; found && i < 2 && st == GMARK_ANIM_OK; i++) {
    kframe * f = kf_push(k);
    if (!f) {
      st = GMARK_ANIM_OOM;
      break;
    }
    f->offset_null = false;
    f->offset = f->computed = (double)i;
    f->easing_text = dup_bytes(&w->alloc, "linear", 6);
    f->easing_length = 6;
    kprop p = {0};
    GMARK_CSS_String value = i ? info.end_value : info.start_value;
    if (info.name.length > 2 && info.name.data[0] == '-' && info.name.data[1] == '-' && value.length == 7 && memcmp(value.data, "initial", 7) == 0) {
      /* the transition writes the guaranteed-invalid value of a custom property as `initial`, which no computed value is (css_transition.c, value_text()); a keyframe has it as the empty value
         ("unset" on a custom property: the pinned custom-property-and-allow-discrete pages expect the empty string) */
      value.data = "";
      value.length = 0;
    }
    p.name = dup_bytes(&w->alloc, info.name.data, info.name.length);
    p.name_length = info.name.length;
    p.value = dup_bytes(&w->alloc, value.data ? value.data : "", value.length);
    p.value_length = value.length;
    p.assumed = i ? info.end_assumed : info.start_assumed;
    p.input = dup_bytes(&w->alloc, "", 0);
    if (!f->easing_text || !p.name || !p.value || !p.input) {
      st = GMARK_ANIM_OOM;
    }
    else {
      st = idl_from_property(w, p.name, p.name_length, &p.idl, &p.idl_length);
    }
    if (st == GMARK_ANIM_OK) {
      st = show_computed(w, &p);
    }
    if (st == GMARK_ANIM_OK && !kframe_add_prop(&w->alloc, f, &p)) {
      st = GMARK_ANIM_OOM;
    }
    if (st != GMARK_ANIM_OK) {
      kprop_free(&w->alloc, &p);
    }
  }
  if (st != GMARK_ANIM_OK) {
    gmark_anim_keyframes_free(k);
    return st;
  }
  *out = k;
  return GMARK_ANIM_OK;
}

/// The keyframes of the effect of a CSS animation as getKeyframes() has them (CSS Animations 2, "Processing Keyframes"): the document's style of the target is asked for them (css_document_keyframes_probe()), because
/// the values are computed ones: a `var()`, an `em` and a shorthand are what they are on the element, and a property a keyframe lacks at 0% or 100% has the element's computed value. A CSS animation that has left the
/// document, or whose `@keyframes` rule is gone, has none.
static GMARK_Anim_Status animation_keyframes(GMARK_Anim_Effect * e, GMARK_Anim_Keyframes ** out) {
  GMARK_Anim_World * w = e->world;
  bool found = false;
  GMARK_Anim_Info info;
  GMARK_Anim_Status st = gmark_anim_world_find(w, e->css_kind, e->css_id, &found, &info);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  GMARK_Anim_Keyframes * k = kf_new(&w->alloc);
  if (!k) {
    return GMARK_ANIM_OOM;
  }
  GMARK_CSS_Keyframes_Probe probe;
  memset(&probe, 0, sizeof probe);
  probe.size = sizeof probe;
  probe.index = info.order;
  probe.allocator = &w->alloc;
  if (found) {
    const GMARK_CSS_Status cs = css_document_keyframes_probe(w->doc, e->target, info.pseudo_element.length ? info.pseudo_element.data : NULL, info.pseudo_element.length, &probe);
    if (cs != GMARK_CSS_OK) {
      st = cs == GMARK_CSS_E_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_INVALID_STATE;
    }
  }
  for (size_t i = 0; i < probe.keyframe_count && st == GMARK_ANIM_OK; i++) {
    const GMARK_CSS_Computed_Keyframe * ck = &probe.keyframes[i];
    kframe * f = kf_push(k);
    if (!f) {
      st = GMARK_ANIM_OOM;
      break;
    }
    f->offset_null = false;
    f->offset = f->computed = ck->offset;
    f->has_range = ck->has_range;
    f->range_name = ck->range_name;
    f->range_percent = ck->range_percent;
    const GMARK_Anim_Text easing = {ck->easing, ck->easing_length};
    st = keyframe_easing(w, &easing, &f->easing, &f->easing_text, &f->easing_length);
    f->composite = ck->composite < 0 ? GMARK_ANIM_KF_COMPOSITE_AUTO : (GMARK_Anim_Keyframe_Composite)(GMARK_ANIM_KF_COMPOSITE_REPLACE + ck->composite);
    for (size_t j = 0; j < ck->property_count && st == GMARK_ANIM_OK; j++) {
      kprop p = {0};
      p.name = dup_bytes(&w->alloc, ck->properties[j].name, ck->properties[j].name_length);
      p.name_length = ck->properties[j].name_length;
      p.value = dup_bytes(&w->alloc, ck->properties[j].value, ck->properties[j].value_length);
      p.value_length = ck->properties[j].value_length;
      p.assumed = ck->properties[j].assumed;
      p.input = dup_bytes(&w->alloc, "", 0);
      if (!p.name || !p.value || !p.input) {
        st = GMARK_ANIM_OOM;
      }
      else {
        st = idl_from_property(w, p.name, p.name_length, &p.idl, &p.idl_length);
      }
      if (st == GMARK_ANIM_OK) {
        st = show_computed(w, &p);
      }
      if (st == GMARK_ANIM_OK && !kframe_add_prop(&w->alloc, f, &p)) {
        st = GMARK_ANIM_OOM;
      }
      if (st != GMARK_ANIM_OK) {
        kprop_free(&w->alloc, &p);
      }
    }
  }
  gmark_css_keyframes_probe_free(&probe);
  if (st != GMARK_ANIM_OK) {
    gmark_anim_keyframes_free(k);
    return st;
  }
  *out = k;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_effect_get_keyframes(GMARK_Anim_Effect * e, GMARK_Anim_Keyframes ** out) {
  if (!e || !out) {
    return GMARK_ANIM_INVALID;
  }
  *out = NULL;
  if (e->css_kind && !e->keyframes) {
    return e->css_kind == GMARK_ANIM_KIND_CSS_TRANSITION ? transition_keyframes(e, out) : animation_keyframes(e, out);
  }
  GMARK_Anim_Keyframes * k = kf_clone(e->world, e->keyframes);
  if (!k) {
    return GMARK_ANIM_OOM;
  }
  /* "computedOffset" of a keyframe attached to a named range is the offset the effect's timeline places it at, and NaN (`null`) where it has none */
  for (size_t i = 0; i < k->n; i++) {
    double off;
    if (k->frames[i].has_range && effect_place(e, k->frames[i].range_name, k->frames[i].range_percent, &off)) {
      k->frames[i].computed = off;
    }
  }
  *out = k;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_effect_set_keyframes(GMARK_Anim_Effect * e, const GMARK_Anim_Keyframes_Argument * keyframes) {
  if (!e) {
    return GMARK_ANIM_INVALID;
  }
  GMARK_Anim_Keyframes * k = NULL;
  const GMARK_Anim_Status st = gmark_anim_keyframes_process(e->world, keyframes, &k);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  /* the effect of a CSS animation or transition: "After a successful call to setKeyframes() on the KeyframeEffect associated with a CSSAnimation, any subsequent change to matching @keyframes rules or the
     resolved value of the animation-timing-function property will not be reflected in that animation" (CSS Animations 2): the keyframes are script's from now on, and the style's timing stays its own */
  if (e->css_kind == GMARK_ANIM_KIND_CSS_TRANSITION) {
    /* the transition applies no value of its own from now on: the effect with these keyframes is stacked in its place (it stays running for what the style does to a transition, and for its events) */
    const GMARK_CSS_Status cs = css_tracker_replace(e->world->tracker, true, e->css_id, true);
    if (cs != GMARK_CSS_OK) {
      gmark_anim_keyframes_free(k);
      return cs == GMARK_CSS_E_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_INVALID_STATE;
    }
  }
  gmark_anim_keyframes_free(e->keyframes);
  e->keyframes = k;
  sampler_drop(e);
  effect_touch(e);
  return GMARK_ANIM_OK;
}

/* ---- the animation's effect ---------------------------------------------------------------------------------------------------------------------- */

/// The control of an Animation that holds a CSS animation or transition (NULL for a script animation, or one the world does not know).
static control_t * css_control_of(GMARK_Anim_World * w, const GMARK_Anim_Animation * a) {
  for (size_t i = 0; w && i < w->ncontrols; i++) {
    if (w->controls[i].animation == a && w->controls[i].kind != GMARK_ANIM_KIND_SCRIPT) {
      return &w->controls[i];
    }
  }
  return NULL;
}

GMARK_Anim_Status gmark_anim_animation_set_effect_object(GMARK_Anim_Animation * a, GMARK_Anim_Effect * effect, GMARK_Anim_Time now) {
  if (!a) {
    return GMARK_ANIM_INVALID;
  }
  GMARK_Anim_Effect * old = gmark_anim_animation_effect(a);
  if (old == effect) {
    return GMARK_ANIM_OK;
  }
  /* the view of a CSS animation or transition is the style's: it reads the record and cannot be given to another Animation (it has nothing of its own to move: its keyframes are computed from the rule, and
     its timing is the record's); an effect script made can replace it ("After successfully setting the effect of a CSSAnimation to null or some AnimationEffect other than the original KeyframeEffect") */
  if (effect && effect->css_kind) {
    return GMARK_ANIM_NOT_SUPPORTED;
  }
  GMARK_Anim_World * world = old ? old->world : (effect ? effect->world : NULL);
  control_t * css = old && old->css_kind ? css_control_of(world, a) : (world ? css_control_of(world, a) : NULL);
  if (old && old->css_kind && !css) {
    return GMARK_ANIM_NOT_SUPPORTED;   /* a view whose Animation the world does not know */
  }
  GMARK_Anim_Animation * previous = effect ? effect->animation : NULL;
  if (previous == a) {
    previous = NULL;
  }
  /* "If new effect is not null and if new effect is the associated effect of another previous animation, run the procedure to set the associated effect of previous animation to null": the room for what
     the two calls make is reserved first, so that a failure leaves both as they were */
  GMARK_Anim_Status st = gmark_anim_animation_reserve_calls(a, 2);
  if (st == GMARK_ANIM_OK && previous) {
    st = gmark_anim_animation_reserve_calls(previous, 2);
  }
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  if (previous) {
    st = gmark_anim_animation_set_effect_object(previous, NULL, now);
    if (st != GMARK_ANIM_OK) {
      return st;
    }
  }
  GMARK_Anim_Effect_Timing before;
  const bool had = old && gmark_anim_animation_get_timing(a, &before) == GMARK_ANIM_OK;
  st = gmark_anim_animation_set_effect(a, effect ? &effect->timing : NULL, now);
  if (st != GMARK_ANIM_OK) {
    return st;   /* the timing of the effect was invalid: nothing changed (an effect of the model always is valid) */
  }
  anim_effect_put(a, effect);
  if (css) {
    /* the record of the style is told that the effect is script's: its timing is the Animation's from now on, and what the style says of the effect (the timing properties, the `@keyframes`) is not reflected */
    css->replaced = true;
    (void)css_tracker_replace(world->tracker, css->kind == GMARK_ANIM_KIND_CSS_TRANSITION, css->id, effect != NULL);
  }
  if (old) {
    if (had && !old->css_kind) {
      old->timing = before;
    }
    old->animation = NULL;
    effect_touch(old);
    if (old->released && !old->css_kind) {
      effect_discard(old->world, old);   /* the binding had let go of it, and nothing holds it now */
    }
  }
  if (effect) {
    effect->animation = a;
    effect_touch(effect);
  }
  return GMARK_ANIM_OK;
}

/* ---- what the sampler reads ------------------------------------------------------------------------------------------------------------------------ */

/// Where the timeline of the effect's animation puts the point of a named range, as an offset of the animation (Scroll-driven Animations 1, "Named Timeline Range Keyframe Selectors"). False: the effect has no
/// animation, or it is not on a measured scroll or view timeline, or the timeline has no such range.
static bool effect_place(const GMARK_Anim_Effect * e, int range_name, double percent, double * offset) {
  const GMARK_Anim_Timeline * tl = e->animation ? gmark_anim_animation_progress_timeline(e->animation) : NULL;
  GMARK_Anim_Range_Offset start, end;
  double from, to;
  return tl && gmark_anim_animation_range_offsets(e->animation, &start, &end) && gmark_anim_timeline_attachment_range(tl, &start, &end, &from, &to)
      && gmark_anim_timeline_place_keyframe(tl, from, to, (GMARK_Anim_Range_Name)range_name, percent, offset);
}

/// The keyframes of an effect as the sampler reads them (css_style.h, GMARK_CSS_Script_Effect). The arrays are built once and kept until the keyframes change, or, for keyframes attached to named ranges (which
/// the timeline places, and the timeline moves), at every sample: "The used order of keyframes ... is found by attaching the keyframes onto the animation effect's timeline ... and ordering them from earliest to
/// latest, breaking ties by using the computed keyframe order"; a keyframe the timeline has no range for is ignored.
static GMARK_Anim_Status sampler_build(GMARK_Anim_Effect * e) {
  const GMARK_Anim_Keyframes * k = e->keyframes;
  bool ranged = false;
  for (size_t i = 0; i < k->n; i++) {
    ranged = ranged || k->frames[i].has_range;
  }
  if (e->sampler_ready && !ranged) {
    return GMARK_ANIM_OK;
  }
  sampler_drop(e);
  const GMARK_Allocator * al = &e->world->alloc;
  const GMARK_CSS_Registry * reg = anim_world_registry(e->world);
  size_t total = 0;
  for (size_t i = 0; i < k->n; i++) {
    total += k->frames[i].nprops;
  }
  /* the keyframes that are used, in the used order: the placed ones by offset, ties in the computed order (a stable sort) */
  size_t * order = gmark_allocator_malloc(al, (k->n ? k->n : 1) * sizeof *order);
  double * offsets = gmark_allocator_malloc(al, (k->n ? k->n : 1) * sizeof *offsets);
  e->sframes = gmark_allocator_calloc(al, k->n + 1, sizeof *e->sframes);
  e->sprops = gmark_allocator_calloc(al, total + 1, sizeof *e->sprops);
  e->seasings = gmark_allocator_calloc(al, k->n + 1, sizeof *e->seasings);
  e->scomposites = gmark_allocator_calloc(al, k->n + 1, sizeof *e->scomposites);
  if (!order || !offsets || !e->sframes || !e->sprops || !e->seasings || !e->scomposites) {
    gmark_allocator_free(al, order);
    gmark_allocator_free(al, offsets);
    sampler_drop(e);
    return GMARK_ANIM_OOM;
  }
  size_t used = 0;
  for (size_t i = 0; i < k->n; i++) {
    const kframe * f = &k->frames[i];
    double off = f->computed;
    if (f->has_range && !effect_place(e, f->range_name, f->range_percent, &off)) {
      continue;
    }
    offsets[i] = off;
    size_t j = used++;
    while (j > 0 && offsets[order[j - 1]] > off) {
      order[j] = order[j - 1];
      j--;
    }
    order[j] = i;
  }
  size_t at = 0;
  for (size_t u = 0; u < used; u++) {
    const kframe * f = &k->frames[order[u]];
    e->sframes[u].offset = offsets[order[u]];
    e->sframes[u].properties = &e->sprops[at];
    e->sframes[u].property_count = f->nprops;
    for (size_t j = 0; j < f->nprops; j++) {
      GMARK_CSS_Keyframe_Property * p = &e->sprops[at++];
      p->property = is_custom(f->props[j].name, f->props[j].name_length) ? 0 : gmark_css_registry_find_property(reg, f->props[j].name, f->props[j].name_length);
      p->name = (GMARK_CSS_String){f->props[j].name, f->props[j].name_length};
      p->text = (GMARK_CSS_String){f->props[j].value, f->props[j].value_length};
      p->set = NULL;
      p->assumed = f->props[j].assumed;
    }
    e->seasings[u] = f->easing;
    e->scomposites[u] = f->composite == GMARK_ANIM_KF_COMPOSITE_AUTO ? (signed char)-1 : (signed char)(f->composite - GMARK_ANIM_KF_COMPOSITE_REPLACE);
  }
  gmark_allocator_free(al, order);
  gmark_allocator_free(al, offsets);
  e->sn = used;
  e->sampler_ready = true;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status anim_effect_sample(GMARK_Anim_Effect * e, GMARK_Anim_Time now, bool endpoint_inclusive, GMARK_CSS_Script_Effect * out, bool * in_effect) {
  *in_effect = false;
  if (e->css_kind && !e->keyframes) {
    return GMARK_ANIM_OK;   /* the view of a CSS animation or transition: the style samples it */
  }
  GMARK_Anim_Computed_Timing c;
  GMARK_Anim_Status st = effect_computed_timing(e, now, endpoint_inclusive, &c);
  if (st != GMARK_ANIM_OK || !c.in_effect || !c.has_progress) {
    return st;
  }
  st = sampler_build(e);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  memset(out, 0, sizeof *out);
  out->frames = e->sframes;
  out->frame_count = e->sn;
  out->easings = e->seasings;
  out->composites = e->scomposites;
  out->composite = (GMARK_CSS_Anim_Composite)gmark_anim_effect_get_composite(e);
  out->iteration_accumulate = e->iteration == GMARK_ANIM_ITERATION_ACCUMULATE;
  out->progress = c.progress;
  out->current_iteration = c.has_current_iteration ? c.current_iteration : 0.0;
  out->before_flag = c.before_flag;
  *in_effect = true;
  return GMARK_ANIM_OK;
}

void anim_effect_detach(GMARK_Anim_Effect * e) {
  e->animation = NULL;
}

bool anim_effect_has_script_keyframes(const GMARK_Anim_Effect * e) {
  return e->keyframes != NULL;
}

const char * anim_effect_key(const GMARK_Anim_Effect * e, size_t * length) {
  *length = e->key ? e->key_length : 0;
  return e->key ? e->key : "";
}

const void * anim_effect_target(const GMARK_Anim_Effect * e) {
  return e->target;
}

/* ---- letting go ---------------------------------------------------------------------------------------------------------------------------------- */

bool anim_effect_is_released(const GMARK_Anim_Effect * e) {
  return e->released;
}

void anim_effect_drop(GMARK_Anim_World * w, GMARK_Anim_Effect * e) {
  effect_discard(w, e);
}

GMARK_Anim_Status gmark_anim_world_release_effect(GMARK_Anim_World * w, GMARK_Anim_Effect * effect) {
  if (!w || !effect || effect->world != w) {
    return GMARK_ANIM_INVALID;
  }
  if (effect->css_kind) {
    return GMARK_ANIM_OK;   /* the view of a CSS animation or transition is the style's, and goes with the world */
  }
  effect->released = true;
  if (!effect->animation) {
    effect_discard(w, effect);   /* nothing holds it: it is dropped now */
  }
  return GMARK_ANIM_OK;
}
