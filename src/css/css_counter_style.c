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
 * `@counter-style` as a typed struct (css_counter_style.h). Parses the canonical descriptor text the registry produced.
 */

#include <stdlib.h>
#include <string.h>

#include <ghoti.io/markup/css/css_counter_style.h>
#include <ghoti.io/markup/css/css_math.h>
#include <ghoti.io/math/math.h>

#include "css_atrule_internal.h"
#include "css_counter_style_internal.h"

/// Compare a name, ASCII lowercased, with a lowercase one.
static int predefined_cmp(const char * name, size_t length, const GMARK_CSS_String * with) {
  const size_t m = length < with->length ? length : with->length;
  for (size_t i = 0; i < m; i++) {
    const unsigned char a = (unsigned char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    const unsigned char b = (unsigned char)with->data[i];
    if (a != b) {
      return a < b ? -1 : 1;
    }
  }
  return length < with->length ? -1 : (length > with->length);
}

const GMARK_CSS_Counter_Style * gmark_css_counter_style_predefined(const char * name, size_t length) {
  if (!name) {
    return NULL;
  }
  size_t lo = 0, hi = CSS_COUNTER_STYLE_PREDEFINED_COUNT;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    const int c = predefined_cmp(name, length, &gmark_css_tbl_counter_styles[mid]->name);
    if (!c) {
      return gmark_css_tbl_counter_styles[mid];
    }
    if (c < 0) {
      hi = mid;
    }
    else {
      lo = mid + 1;
    }
  }
  return NULL;
}

/// "The names defined in this specification are ASCII lowercased on parse wherever they are used as counter styles": a reference of a rule to one is kept in its lowercase spelling.
static void lower_predefined(GMARK_CSS_String * name) {
  const GMARK_CSS_Counter_Style * p = gmark_css_counter_style_predefined(name->data, name->length);
  if (p) {
    *name = p->name;
  }
}

static GMARK_CSS_Counter_Symbol symbol_of(holder * h, const GMARK_CSS_Component_Value * v, bool * oom, const GMARK_Allocator * alloc) {
  GMARK_CSS_Counter_Symbol s;
  memset(&s, 0, sizeof s);
  if (v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_STRING) {
    s.text = copy_string(h, &v->value, oom);
    s.string = true;
  }
  else if (v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_IDENT) {
    s.text = copy_string(h, &v->value, oom);
  }
  else {
    s.image = true;
    GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
    so.allocator = alloc;
    char * buf = NULL;
    size_t bl = 0;
    if (gmark_css_serialize_values_buffer(v, 1, &so, &buf, &bl) == GMARK_CSS_OK) {
      s.text.data = css_arena_strdup(&h->arena, buf, bl);
      s.text.length = bl;
      gmark_css_serialize_buffer_free(&so, buf);
    }
    if (!s.text.data) {
      *oom = true;
    }
  }
  return s;
}

/// The number of comma separated groups, and the span [start, end) of group g.
static size_t groups_of(const GMARK_CSS_Tree * t) {
  size_t n = 1;
  for (size_t i = 0; i < t->value_count; i++) {
    n += is_comma(&t->values[i]);
  }
  return n;
}

static void group_span(const GMARK_CSS_Tree * t, size_t g, size_t * from, size_t * to) {
  size_t cur = 0, i = 0;
  while (cur < g && i < t->value_count) {
    if (is_comma(&t->values[i])) {
      cur++;
    }
    i++;
  }
  size_t j = i;
  while (j < t->value_count && !is_comma(&t->values[j])) {
    j++;
  }
  *from = i;
  *to = j;
}

void gmark_css_counter_style_free(GMARK_CSS_Counter_Style * style) {
  if (style && style->priv_) {   /* a predefined style is constant data */
    holder * h = style->priv_;
    const GMARK_Allocator a = h->alloc;
    holder_free(h);
    gmark_allocator_free(&a, style);
  }
}

/// The parts of a `symbols()` value: the keyword and the symbols lie in the lists its grammar made; an image is a url or a function and is not looked into.
typedef struct {
  const GMARK_CSS_Value * type;
  const GMARK_CSS_Value ** items;
  size_t count;
} symbols_parts;

/// Walk the lists of a value with a stack of its own (nothing recurses). With `p->items` NULL it only counts.
static bool symbols_walk(const GMARK_CSS_Value * fn, symbols_parts * p) {
  /* the grammar of symbols() nests its values three lists deep at most */
  const GMARK_CSS_Value * stack[16];
  size_t at[16];
  size_t depth = 0;
  stack[0] = fn;
  at[0] = 0;
  p->count = 0;
  p->type = NULL;
  for (;;) {
    if (at[depth] >= stack[depth]->child_count) {
      if (!depth) {
        return true;
      }
      depth--;
      continue;
    }
    const GMARK_CSS_Value * v = &stack[depth]->children[at[depth]++];
    if (v->kind == GMARK_CSS_VAL_LIST) {
      if (depth + 1 == sizeof stack / sizeof stack[0]) {
        return false;
      }
      stack[++depth] = v;
      at[depth] = 0;
    }
    else if (v->kind == GMARK_CSS_VAL_KEYWORD) {
      p->type = v;
    }
    else if (v->kind == GMARK_CSS_VAL_STRING || v->kind == GMARK_CSS_VAL_URL || v->kind == GMARK_CSS_VAL_FUNCTION) {
      if (p->items) {
        p->items[p->count] = v;
      }
      p->count++;
    }
  }
}

static bool value_is_word(const GMARK_CSS_String * s, const char * word) {
  const size_t n = strlen(word);
  if (s->length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    const char c = s->data[i];
    if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != word[i]) {
      return false;
    }
  }
  return true;
}

GMARK_CSS_Status gmark_css_counter_style_from_symbols(const GMARK_CSS_Value * value, const GMARK_Allocator * allocator, GMARK_CSS_Counter_Style ** out) {
  if (!value || !out || value->kind != GMARK_CSS_VAL_FUNCTION || !value->text.data || !value_is_word(&value->text, "symbols")) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator * al = allocator ? allocator : gmark_allocator_default();
  symbols_parts parts = {NULL, NULL, 0};
  if (!symbols_walk(value, &parts) || !parts.count) {
    return GMARK_CSS_E_INVALID;
  }
  static const struct { const char * word; GMARK_CSS_Counter_System system; } types[] = {{"cyclic", GMARK_CSS_COUNTER_CYCLIC}, {"numeric", GMARK_CSS_COUNTER_NUMERIC},
      {"alphabetic", GMARK_CSS_COUNTER_ALPHABETIC}, {"symbolic", GMARK_CSS_COUNTER_SYMBOLIC}, {"fixed", GMARK_CSS_COUNTER_FIXED}};
  GMARK_CSS_Counter_System system = GMARK_CSS_COUNTER_SYMBOLIC;
  if (parts.type) {
    bool known = false;
    for (size_t k = 0; k < sizeof types / sizeof types[0]; k++) {
      if (parts.type->text.data && value_is_word(&parts.type->text, types[k].word)) {
        system = types[k].system;
        known = true;
      }
    }
    if (!known) {
      return GMARK_CSS_E_INVALID;
    }
  }
  if (parts.count < ((system == GMARK_CSS_COUNTER_NUMERIC || system == GMARK_CSS_COUNTER_ALPHABETIC) ? 2u : 1u)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Counter_Style * c = gmark_allocator_calloc(al, 1, sizeof *c);
  holder * h = c ? holder_new(al) : NULL;
  if (!h) {
    gmark_allocator_free(al, c);
    return GMARK_CSS_E_OOM;
  }
  c->priv_ = h;
  bool oom = false;
  parts.items = css_arena_alloc(&h->arena, parts.count * sizeof *parts.items);
  GMARK_CSS_Counter_Symbol * symbols = parts.items ? css_arena_alloc(&h->arena, parts.count * sizeof *symbols) : NULL;
  if (!symbols) {
    oom = true;
  }
  else {
    (void)symbols_walk(value, &parts);
    for (size_t i = 0; i < parts.count && !oom; i++) {
      const GMARK_CSS_Value * v = parts.items[i];
      memset(&symbols[i], 0, sizeof symbols[i]);
      if (v->kind == GMARK_CSS_VAL_STRING) {
        symbols[i].string = true;
        symbols[i].text = copy_string(h, &v->text, &oom);
      }
      else {
        GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
        so.allocator = al;
        so.numbers = GMARK_CSS_NUMBERS_EXACT;   /* a layout reads the image */
        char * buf = NULL;
        size_t length = 0;
        symbols[i].image = true;
        const GMARK_CSS_Status st = gmark_css_serialize_value_buffer(v, &so, &buf, &length);
        if (st != GMARK_CSS_OK) {
          gmark_css_counter_style_free(c);
          return st;
        }
        symbols[i].text.data = css_arena_strdup(&h->arena, buf, length);
        symbols[i].text.length = length;
        gmark_css_serialize_buffer_free(&so, buf);
        oom = !symbols[i].text.data;
      }
    }
  }
  if (oom) {
    gmark_css_counter_style_free(c);
    return GMARK_CSS_E_OOM;
  }
  c->name.data = "";
  c->system = system;
  c->resolved_system = system;
  c->fixed_first = 1;
  c->range_auto = true;
  c->negative_prefix.text.data = "-";
  c->negative_prefix.text.length = 1;
  c->negative_prefix.string = true;
  c->has_prefix = true;
  c->prefix.text.data = "";
  c->prefix.string = true;
  c->has_suffix = true;
  c->suffix.text.data = " ";
  c->suffix.text.length = 1;
  c->suffix.string = true;
  c->pad_symbol.text.data = "";
  c->fallback.data = "decimal";
  c->fallback.length = 7;
  c->speak_as.data = "auto";
  c->speak_as.length = 4;
  c->symbols = symbols;
  c->symbol_count = parts.count;
  c->valid = true;
  c->fallback_style = gmark_css_counter_style_predefined("decimal", 7);
  *out = c;
  return GMARK_CSS_OK;
}

/// A descriptor has no element: a font-relative unit in its math is of the initial font (`16px` medium, and half of it for the units that measure a glyph); no other relative unit has a size.
static bool initial_unit_size(void * user, GMARK_CSS_Unit unit, double * canonical) {
  (void)user;
  switch (unit) {
  case GMARK_CSS_UNIT_EM:
  case GMARK_CSS_UNIT_REM:
  case GMARK_CSS_UNIT_IC:
  case GMARK_CSS_UNIT_RIC:
    *canonical = 16;
    return true;
  case GMARK_CSS_UNIT_EX:
  case GMARK_CSS_UNIT_REX:
  case GMARK_CSS_UNIT_CH:
  case GMARK_CSS_UNIT_RCH:
    *canonical = 8;
    return true;
  default:
    return false;
  }
}

/**
 * An `<integer>` of a descriptor: a number token, or a math function, which is rounded to the nearest integer (half toward plus infinity; NaN is 0) and clamped to `least`
 * (Values 4: a calculation out of its slot's range is clamped, not invalid). False: neither, or a calculation that needs a context a descriptor has not.
 */
static bool read_int(const GMARK_Allocator * alloc, const GMARK_CSS_Component_Value * v, int64_t least, int64_t * out, bool * oom) {
  if (v && v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_NUMBER) {
    *out = clamp_i64(v->number);
    return true;
  }
  if (!v || v->kind != GMARK_CSS_VALUE_FUNCTION) {
    return false;
  }
  GMARK_CSS_Math_Options options = gmark_css_math_options_default();
  options.allocator = alloc;
  GMARK_CSS_Math * math = NULL;
  bool valid = false, resolved = false;
  double value = 0;
  GMARK_CSS_Status st = gmark_css_math_parse(v, NULL, &options, &valid, &math, NULL);
  if (st == GMARK_CSS_OK && valid) {
    GMARK_CSS_Math_Env env;
    memset(&env, 0, sizeof env);
    env.unit_size = initial_unit_size;
    st = gmark_css_math_resolve(math, &env, alloc, &value, &resolved);
  }
  gmark_css_math_free(math);
  if (st == GMARK_CSS_E_OOM) {
    *oom = true;
  }
  if (st != GMARK_CSS_OK || !resolved) {
    return false;
  }
  *out = value != value ? 0 : clamp_i64(gmath_floor(value + 0.5));
  if (*out < least) {
    *out = least;
  }
  return true;
}

/// Whether a component value is a symbol (a string, an identifier or an image) and not the integer beside it in `pad` and an additive tuple.
static bool is_integer_value(const GMARK_CSS_Component_Value * v) {
  if (v->kind == GMARK_CSS_VALUE_TOKEN) {
    return v->type == GMARK_CSS_TOKEN_NUMBER;
  }
  return v->kind == GMARK_CSS_VALUE_FUNCTION && gmark_css_math_is_function(v->value.data, v->value.length);
}

GMARK_CSS_Status gmark_css_counter_style_from_atrule(const GMARK_CSS_Atrule * rule, GMARK_CSS_Counter_Style ** out) {
  if (!rule || !out || gmark_css_atrule_kind(rule) != GMARK_CSS_ATRULE_COUNTER_STYLE) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  const GMARK_Allocator * al = &rule->alloc;
  GMARK_CSS_Counter_Style * c = gmark_allocator_calloc(al, 1, sizeof *c);
  if (!c) {
    return GMARK_CSS_E_OOM;
  }
  holder * h = holder_new(al);
  if (!h) {
    gmark_allocator_free(al, c);
    return GMARK_CSS_E_OOM;
  }
  c->priv_ = h;
  c->rule = rule;
  bool oom = false;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  GMARK_CSS_String nm;
  if (gmark_css_atrule_name_at(rule, 0, &nm, NULL)) {
    c->name = copy_string(h, &nm, &oom);
  }
  c->system = GMARK_CSS_COUNTER_SYMBOLIC;
  c->fixed_first = 1;
  c->range_auto = true;
  c->negative_prefix.text.data = "-";
  c->negative_prefix.text.length = 1;
  c->negative_prefix.string = true;
  c->suffix.text.data = ". ";
  c->suffix.text.length = 2;
  c->suffix.string = true;
  c->pad_symbol.text.data = "";
  c->fallback.data = "decimal";
  c->fallback.length = 7;
  c->speak_as.data = "auto";
  c->speak_as.length = 4;
  GMARK_CSS_Tree * t = NULL;
  const size_t max = rule->max_children;
  /* system */
  if ((st = css_atrule_tokens(rule, "system", &t)) == GMARK_CSS_OK && t) {
    size_t i = 0;
    const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
    static const char * const names[] = {"cyclic", "numeric", "alphabetic", "symbolic", "fixed", "additive", "extends"};
    for (int k = 0; a && k < 7; k++) {
      if (is_ident(a, names[k])) {
        c->system = (GMARK_CSS_Counter_System)k;
      }
    }
    const GMARK_CSS_Component_Value * b = next_sig(t->values, t->value_count, &i);
    if (c->system == GMARK_CSS_COUNTER_FIXED) {
      (void)read_int(al, b, INT64_MIN, &c->fixed_first, &oom);
    }
    else if (c->system == GMARK_CSS_COUNTER_EXTENDS && b) {
      c->extends_name = copy_string(h, &b->value, &oom);
      lower_predefined(&c->extends_name);
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  /* symbols */
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "symbols", &t)) == GMARK_CSS_OK && t) {
    GMARK_CSS_Counter_Symbol * arr = css_arena_alloc(&h->arena, (t->value_count + 1) * sizeof *arr);
    size_t n = 0, i = 0;
    const GMARK_CSS_Component_Value * v;
    if (!arr) {
      oom = true;
    }
    while (arr && (v = next_sig(t->values, t->value_count, &i)) != NULL) {
      if (n >= max) {
        st = GMARK_CSS_E_LIMIT_DESCRIPTORS;
        break;
      }
      arr[n++] = symbol_of(h, v, &oom, al);
    }
    c->symbols = arr;
    c->symbol_count = n;
  }
  gmark_css_tree_free(t);
  t = NULL;
  /* additive-symbols */
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "additive-symbols", &t)) == GMARK_CSS_OK && t) {
    const size_t g = groups_of(t);
    if (g > max) {
      st = GMARK_CSS_E_LIMIT_DESCRIPTORS;
    }
    else {
      GMARK_CSS_Counter_Tuple * arr = css_arena_alloc(&h->arena, g * sizeof *arr);
      if (!arr) {
        oom = true;
      }
      size_t n = 0;
      for (size_t k = 0; arr && k < g; k++) {
        size_t from, to;
        group_span(t, k, &from, &to);
        size_t i = from;
        const GMARK_CSS_Component_Value * w = next_sig(t->values, to, &i);
        const GMARK_CSS_Component_Value * s = next_sig(t->values, to, &i);
        int64_t weight = 0;
        if (w && s && !is_integer_value(w)) {
          const GMARK_CSS_Component_Value * swap = w;
          w = s;
          s = swap;
        }
        if (read_int(al, w, 0, &weight, &oom) && s) {
          arr[n].weight = weight;
          arr[n].symbol = symbol_of(h, s, &oom, al);
          n++;
        }
      }
      c->additive = arr;
      c->additive_count = n;
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  /* negative, prefix, suffix, pad */
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "negative", &t)) == GMARK_CSS_OK && t) {
    size_t i = 0;
    const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
    const GMARK_CSS_Component_Value * b = next_sig(t->values, t->value_count, &i);
    c->has_negative = true;
    if (a) {
      c->negative_prefix = symbol_of(h, a, &oom, al);
    }
    if (b) {
      c->negative_suffix = symbol_of(h, b, &oom, al);
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  for (int pass = 0; pass < 2 && st == GMARK_CSS_OK; pass++) {
    if ((st = css_atrule_tokens(rule, pass ? "suffix" : "prefix", &t)) == GMARK_CSS_OK && t) {
      size_t i = 0;
      const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
      if (a) {
        if (pass) {
          c->has_suffix = true;
          c->suffix = symbol_of(h, a, &oom, al);
        }
        else {
          c->has_prefix = true;
          c->prefix = symbol_of(h, a, &oom, al);
        }
      }
    }
    gmark_css_tree_free(t);
    t = NULL;
  }
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "pad", &t)) == GMARK_CSS_OK && t) {
    size_t i = 0;
    const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
    const GMARK_CSS_Component_Value * b = next_sig(t->values, t->value_count, &i);
    int64_t len = 0;
    if (a && b && !is_integer_value(a)) {
      const GMARK_CSS_Component_Value * swap = a;
      a = b;
      b = swap;
    }
    if (read_int(al, a, 0, &len, &oom) && b) {
      c->has_pad = true;
      c->pad_length = len > 0xFFFFFFFF ? 0xFFFFFFFFu : (uint32_t)len;
      c->pad_symbol = symbol_of(h, b, &oom, al);
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  /* range */
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "range", &t)) == GMARK_CSS_OK && t) {
    c->has_range = true;
    const size_t g = groups_of(t);
    if (g > max) {
      st = GMARK_CSS_E_LIMIT_DESCRIPTORS;
    }
    else {
      GMARK_CSS_Counter_Range * arr = css_arena_alloc(&h->arena, g * sizeof *arr);
      if (!arr) {
        oom = true;
      }
      size_t n = 0;
      for (size_t k = 0; arr && k < g; k++) {
        size_t from, to;
        group_span(t, k, &from, &to);
        size_t i = from;
        const GMARK_CSS_Component_Value * a = next_sig(t->values, to, &i);
        const GMARK_CSS_Component_Value * b = next_sig(t->values, to, &i);
        if (a && !b && is_ident(a, "auto")) {
          continue;
        }
        if (a && b) {
          memset(&arr[n], 0, sizeof arr[n]);
          arr[n].lower_infinite = is_ident(a, "infinite");
          arr[n].upper_infinite = is_ident(b, "infinite");
          const bool lower = arr[n].lower_infinite || read_int(al, a, INT64_MIN, &arr[n].lower, &oom);
          const bool upper = arr[n].upper_infinite || read_int(al, b, INT64_MIN, &arr[n].upper, &oom);
          /* "If the lower bound of any range is higher than the upper bound, the entire descriptor is invalid": a calculation shows it only here */
          if (!lower || !upper || (!arr[n].lower_infinite && !arr[n].upper_infinite && arr[n].lower > arr[n].upper)) {
            n = 0;
            c->has_range = false;
            break;
          }
          n++;
        }
      }
      if (n) {
        c->range_auto = false;
      }
      c->ranges = arr;
      c->range_count = n;
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "fallback", &t)) == GMARK_CSS_OK && t) {
    size_t i = 0;
    const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
    if (a) {
      c->fallback = copy_string(h, &a->value, &oom);
      lower_predefined(&c->fallback);
      c->has_fallback = true;
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  {
    GMARK_CSS_Atrule_Descriptor d;
    if (gmark_css_atrule_descriptor_find(rule, "speak-as", 8, &d)) {
      c->has_speak_as = true;
      c->speak_as = copy_string(h, &d.text, &oom);
    }
  }
  /* validity of the counts for the system */
  switch (c->system) {
  case GMARK_CSS_COUNTER_CYCLIC:
  case GMARK_CSS_COUNTER_SYMBOLIC:
  case GMARK_CSS_COUNTER_FIXED:
    c->valid = c->symbol_count >= 1;
    break;
  case GMARK_CSS_COUNTER_ALPHABETIC:
  case GMARK_CSS_COUNTER_NUMERIC:
    c->valid = c->symbol_count >= 2;
    break;
  case GMARK_CSS_COUNTER_ADDITIVE:
    c->valid = c->additive_count >= 1;
    for (size_t i = 1; c->valid && i < c->additive_count; i++) {
      if (c->additive[i].weight >= c->additive[i - 1].weight) {
        c->valid = false;
      }
    }
    break;
  case GMARK_CSS_COUNTER_EXTENDS:
    c->valid = c->extends_name.data != NULL;
    break;
  case GMARK_CSS_COUNTER_ALGORITHMIC:   /* only a predefined style: no rule writes it */
    c->valid = false;
    break;
  }
  if (gmark_css_atrule_defines_nothing(rule)) {
    c->valid = false;
  }
  c->resolved_system = c->system;
  if (st == GMARK_CSS_OK && oom) {
    st = GMARK_CSS_E_OOM;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_counter_style_free(c);
    return st;
  }
  *out = c;
  return GMARK_CSS_OK;
}
