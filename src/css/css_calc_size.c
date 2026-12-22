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
 * The combination of two computed sizes where one of them is a `calc-size()`, or a size keyword meets a length-percentage under `interpolate-size: allow-keywords` (CSS Sizing 4, 7.3
 * "Interpolating calc-size()" and 7.4 "the interpolate-size property").
 *
 * Each side is made a `calc-size()`: a `<length-percentage>` is `calc-size(any, value)` and a size keyword (or `fit-content()`) is `calc-size(keyword, size)`; then each is "prepared for
 * interpolation": a basis that is itself a `calc-size()` is replaced by that one's basis with its calculation substituted for `size`; a basis that is a length is `any` with the length
 * substituted; a basis with a percentage is `100%` with the basis "de-percentified" (each percentage `N%` is `(size * N/100)`) and substituted. Two prepared bases that are the same, or of
 * which one is `any`, combine: the result's basis is the one that is not `any`, and its calculation is the combination of the two calculations, which the computed layer simplifies when the
 * text is read back. Any other pair, or a substitution past the length limit, is discrete. The texts are the values' own serializations, rewritten token by token, so that no number is
 * rounded on the way.
 */

#include <string.h>

#include "css_anim_internal.h"
#include "css_shorthand_internal.h"

/// "If this substitution would produce a value larger than an UA-defined limit, return failure": the bytes of a prepared calculation.
#define CALC_SIZE_TEXT_LIMIT 65536u
/// The nesting of blocks and functions a calculation is rewritten through.
#define CALC_SIZE_DEPTH 256u

typedef enum { SIDE_OTHER = 0, SIDE_CALC_SIZE, SIDE_LP, SIDE_KEYWORD } side_kind;

/// A growing text.
typedef struct {
  const GMARK_Allocator * al;
  char * s;
  size_t n, cap;
  bool failed; ///< Out of memory.
  bool over;   ///< Past CALC_SIZE_TEXT_LIMIT.
} buf;

static void put(buf * b, const char * s, size_t n) {
  if (b->failed || b->over) {
    return;
  }
  if (b->n + n + 1 > CALC_SIZE_TEXT_LIMIT) {
    b->over = true;
    return;
  }
  if (b->n + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 64;
    while (cap < b->n + n + 1) {
      cap *= 2;
    }
    char * grown = gmark_allocator_realloc(b->al, b->s, cap);
    if (!grown) {
      b->failed = true;
      return;
    }
    b->s = grown;
    b->cap = cap;
  }
  memcpy(b->s + b->n, s, n);
  b->n += n;
  b->s[b->n] = '\0';
}

static void puts_(buf * b, const char * s) {
  put(b, s, strlen(s));
}

static void buf_free(buf * b) {
  gmark_allocator_free(b->al, b->s);
  b->s = NULL;
  b->n = b->cap = 0;
}

static bool name_is(const GMARK_CSS_String * s, const char * name) {
  const size_t n = strlen(name);
  if (s->length != n || !s->data) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    char c = s->data[i];
    if (c >= 'A' && c <= 'Z') {
      c = (char)(c + 32);
    }
    if (c != name[i]) {
      return false;
    }
  }
  return true;
}

static bool is_length_unit(GMARK_CSS_Unit u) {
  return gmark_css_unit_type(u) == GMARK_CSS_UNIT_TYPE_LENGTH;
}

/// A `<length-percentage>`: a length, a percentage, a length zero or a calculation of them (one with `size` in it is the inside of a calc-size(), and is not one).
static bool is_lp(const GMARK_CSS_Value * v) {
  if (v->math) {
    return !(v->flags & GMARK_CSS_VFLAG_MATH_BARE);
  }
  return v->kind == GMARK_CSS_VAL_PERCENTAGE || (v->kind == GMARK_CSS_VAL_DIMENSION && is_length_unit(v->unit)) ||
         (v->kind == GMARK_CSS_VAL_ZERO && (v->flags & GMARK_CSS_VFLAG_ZERO_LENGTH));
}

static bool has_percentage(const GMARK_CSS_Value * v) {
  return v->math ? (v->flags & GMARK_CSS_VFLAG_MATH_PERCENT) != 0 : v->kind == GMARK_CSS_VAL_PERCENTAGE;
}

/// The two arguments of a computed `calc-size()` (the function holds one list of the basis and the calculation), or false.
static bool calc_size_args(const GMARK_CSS_Value * v, const GMARK_CSS_Value ** basis, const GMARK_CSS_Value ** calculation) {
  if (!v || v->kind != GMARK_CSS_VAL_FUNCTION || !name_is(&v->text, "calc-size") || v->child_count != 1) {
    return false;
  }
  const GMARK_CSS_Value * l = &v->children[0];
  if (l->kind != GMARK_CSS_VAL_LIST || l->child_count != 2) {
    return false;
  }
  *basis = &l->children[0];
  *calculation = &l->children[1];
  return true;
}

/// A `<size-keyword>` of a sizing property: any keyword but `none` (which is no size: "calc-size(none, size)" is invalid), and the sizing functions `fit-content()` and `stretch()`.
static bool is_size_keyword(const GMARK_CSS_Value * v) {
  if (v->kind == GMARK_CSS_VAL_KEYWORD) {
    return !name_is(&v->text, "none") && !name_is(&v->text, "any");
  }
  return v->kind == GMARK_CSS_VAL_FUNCTION && !v->math && (name_is(&v->text, "fit-content") || name_is(&v->text, "stretch"));
}

static side_kind classify(const GMARK_CSS_Value * v) {
  const GMARK_CSS_Value *b, *c;
  if (calc_size_args(v, &b, &c)) {
    return SIDE_CALC_SIZE;
  }
  if (is_lp(v)) {
    return SIDE_LP;
  }
  return is_size_keyword(v) ? SIDE_KEYWORD : SIDE_OTHER;
}

/// A value's serialization appended to `b`.
static void put_value(buf * b, const GMARK_CSS_Value * v) {
  GMARK_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = b->al;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  char * t = NULL;
  size_t n = 0;
  if (gmark_css_serialize_value_buffer(v, &so, &t, &n) != GMARK_CSS_OK) {
    b->failed = true;
    return;
  }
  put(b, t, n);
  gmark_css_serialize_buffer_free(&so, t);
}

/// What a rewrite replaces: every `size` keyword with `(insert)`, and (`percent`) every percentage `N%` with `(size * N/100)`.
typedef struct {
  const char * insert;
  size_t insert_length;
  bool percent;
} rewrite;

/// `text` rewritten (css_calc_size.c's file comment): the edits are found on the component values of the text, so a `size` inside another name or a `%` inside a string is left alone.
static void put_rewritten(buf * out, const char * text, size_t length, const rewrite * rw) {
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = out->al;
  GMARK_CSS_Tree * tree = NULL;
  if (gmark_css_parse_component_values(text, length, &po, &tree, NULL) != GMARK_CSS_OK || !tree) {
    gmark_css_tree_free(tree);
    out->failed = true;
    return;
  }
  /* an explicit stack of the lists of component values being walked, in document order, so that the edits come out sorted */
  struct {
    const GMARK_CSS_Component_Value * v;
    size_t n, i;
  } stack[CALC_SIZE_DEPTH];
  size_t depth = 0, at = 0;
  stack[depth].v = tree->values;
  stack[depth].n = tree->value_count;
  stack[depth].i = 0;
  depth = 1;
  while (depth && !out->failed && !out->over) {
    if (stack[depth - 1].i == stack[depth - 1].n) {
      depth--;
      continue;
    }
    const GMARK_CSS_Component_Value * cv = &stack[depth - 1].v[stack[depth - 1].i++];
    if (cv->child_count) {
      if (depth == CALC_SIZE_DEPTH) {
        out->over = true; /* deeper than a calculation the math parser takes (css_math.h): no value */
        break;
      }
      stack[depth].v = cv->children;
      stack[depth].n = cv->child_count;
      stack[depth].i = 0;
      depth++;
      continue;
    }
    const bool is_size = cv->kind == GMARK_CSS_VALUE_TOKEN && cv->type == GMARK_CSS_TOKEN_IDENT && name_is(&cv->value, "size");
    const bool is_pct = rw->percent && cv->kind == GMARK_CSS_VALUE_TOKEN && cv->type == GMARK_CSS_TOKEN_PERCENTAGE;
    if (!is_size && !is_pct) {
      continue;
    }
    put(out, text + at, cv->span.offset - at);
    if (is_size) {
      put(out, "(", 1);
      put(out, rw->insert, rw->insert_length);
      put(out, ")", 1);
    }
    else {
      char num[64];
      const size_t k = css_exact_number(cv->number / 100.0, num);
      put(out, "(size * ", 8);
      put(out, num, k);
      put(out, ")", 1);
    }
    at = cv->span.end;
  }
  if (!out->failed && !out->over) {
    put(out, text + at, length - at);
  }
  gmark_css_tree_free(tree);
}

/// A side made a calc-size() and prepared for interpolation: its basis (a keyword, a sizing function, `100%` or `any`) and its calculation.
typedef struct {
  buf basis;
  buf calc;
} prepared;

/// The calculation of a computed calc-size() as text: the inside of the calc() (css_value.h, GMARK_CSS_VFLAG_MATH_BARE), or the length or percentage that one without `size` computes to.
static void put_calculation(buf * b, const GMARK_CSS_Value * calculation) {
  put_value(b, calculation);
}

/// `p->calc` with `size` replaced by `insert` (and its percentages first, with `percent`).
static void substitute(prepared * p, const char * insert, size_t insert_length, bool percent) {
  buf next = {p->calc.al, NULL, 0, 0, false, false};
  const rewrite rw = {insert, insert_length, false};
  if (percent) {
    /* "the original basis is de-percentified, then substituted": the basis's percentages become `size` terms first */
    buf dep = {p->calc.al, NULL, 0, 0, false, false};
    const rewrite rp = {NULL, 0, true};
    put_rewritten(&dep, insert, insert_length, &rp);
    if (!dep.failed && !dep.over) {
      const rewrite rd = {dep.s ? dep.s : "", dep.n, false};
      put_rewritten(&next, p->calc.s ? p->calc.s : "", p->calc.n, &rd);
    }
    next.failed = next.failed || dep.failed;
    next.over = next.over || dep.over;
    buf_free(&dep);
  }
  else {
    put_rewritten(&next, p->calc.s ? p->calc.s : "", p->calc.n, &rw);
  }
  next.failed = next.failed || p->calc.failed;
  next.over = next.over || p->calc.over;
  buf_free(&p->calc);
  p->calc = next;
}

/// Sizing 4, "prepare for interpolation" a side (after the non-calc-size() sides were made one): false when it failed (the substitution went past the limit), with `failed` set for no memory.
static bool prepare(const GMARK_CSS_Value * v, side_kind kind, prepared * p) {
  if (kind == SIDE_LP) {
    puts_(&p->basis, "any");
    put_value(&p->calc, v);
    return !p->basis.failed && !p->calc.failed;
  }
  if (kind == SIDE_KEYWORD) {
    put_value(&p->basis, v);
    puts_(&p->calc, "size");
    return !p->basis.failed && !p->calc.failed;
  }
  const GMARK_CSS_Value *basis = NULL, *calculation = NULL;
  (void)calc_size_args(v, &basis, &calculation);
  put_calculation(&p->calc, calculation);
  for (;;) {
    const GMARK_CSS_Value *inner_basis = NULL, *inner_calc = NULL;
    if (calc_size_args(basis, &inner_basis, &inner_calc)) {
      /* "The calc-size basis of the outer function is replaced with that of the inner function, and the inner function's calc-size calculation is substituted into the outer function's" */
      buf inner = {p->calc.al, NULL, 0, 0, false, false};
      put_value(&inner, inner_calc);
      if (inner.failed || inner.over) {
        p->calc.failed = p->calc.failed || inner.failed;
        p->calc.over = p->calc.over || inner.over;
        buf_free(&inner);
        return false;
      }
      substitute(p, inner.s, inner.n, false);
      buf_free(&inner);
      basis = inner_basis;
      continue;
    }
    if (basis->kind == GMARK_CSS_VAL_KEYWORD && name_is(&basis->text, "any")) {
      puts_(&p->basis, "any");
    }
    else if (basis->math || is_lp(basis)) {
      /* (a calculation in the basis is a <length-percentage>, flagged bare like the calculation beside it: it has no `size`) */
      buf t = {p->calc.al, NULL, 0, 0, false, false};
      put_value(&t, basis);
      const bool pct = has_percentage(basis);
      if (!t.failed) {
        /* a length: "Replace the basis with any"; with a percentage: "Replace the basis with 100%", the basis de-percentified */
        substitute(p, t.s ? t.s : "", t.n, pct);
      }
      p->calc.failed = p->calc.failed || t.failed;
      buf_free(&t);
      puts_(&p->basis, pct ? "100%" : "any");
    }
    else {
      put_value(&p->basis, basis);
    }
    break;
  }
  return !p->basis.failed && !p->calc.failed && !p->calc.over;
}

static bool basis_is_any(const prepared * p) {
  return p->basis.n == 3 && memcmp(p->basis.s, "any", 3) == 0;
}

GMARK_CSS_Status css_interp_calc_size(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, bool sizing_property, bool allow_keywords,
    char ** text, size_t * length, bool * discrete, bool * handled) {
  *handled = false;
  if (discrete) {
    *discrete = false;
  }
  if (!a || !b) {
    return GMARK_CSS_OK;
  }
  if (!alloc) {
    alloc = gmark_allocator_default();
  }
  const side_kind ka = classify(a), kb = classify(b);
  const bool any_calc_size = ka == SIDE_CALC_SIZE || kb == SIDE_CALC_SIZE;
  /* "Some calc-size() values can also be interpolated with a <length-percentage> or an <size-keyword>"; interpolate-size: allow-keywords: "Sizing values can also be combined if one of them is
     an <size-keyword> and the other is a <length-percentage>" (numeric-only: "A <size-keyword> can only be combined with a compatible <calc-size()>"). */
  if (any_calc_size ? (ka == SIDE_OTHER || kb == SIDE_OTHER) : !(sizing_property && allow_keywords && ((ka == SIDE_KEYWORD && kb == SIDE_LP) || (ka == SIDE_LP && kb == SIDE_KEYWORD)))) {
    return GMARK_CSS_OK;
  }
  *handled = true;
  prepared pa = {{alloc, NULL, 0, 0, false, false}, {alloc, NULL, 0, 0, false, false}};
  prepared pb = pa;
  const bool oka = prepare(a, ka, &pa), okb = prepare(b, kb, &pb);
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (pa.basis.failed || pa.calc.failed || pb.basis.failed || pb.calc.failed) {
    st = GMARK_CSS_E_OOM;
  }
  /* "If either function returned failure ... The values cannot be interpolated"; "If they are identical ... that basis value"; "If either is any ... the non-any basis"; otherwise not */
  const bool combine = st == GMARK_CSS_OK && oka && okb &&
                       (basis_is_any(&pa) || basis_is_any(&pb) || (pa.basis.n == pb.basis.n && memcmp(pa.basis.s, pb.basis.s, pa.basis.n) == 0));
  buf out = {alloc, NULL, 0, 0, false, false};
  if (st == GMARK_CSS_OK && !combine) {
    if (discrete) {
      *discrete = true;
    }
    put_value(&out, op == CSS_BLEND_LERP && p < 0.5 ? a : b);
  }
  else if (st == GMARK_CSS_OK && op == CSS_BLEND_LERP && (p == 0.0 || p == 1.0)) {
    put_value(&out, p == 0.0 ? a : b); /* the value itself at either end */
  }
  else if (st == GMARK_CSS_OK) {
    const prepared * keep = basis_is_any(&pa) ? &pb : &pa;
    puts_(&out, "calc-size(");
    put(&out, keep->basis.s, keep->basis.n);
    puts_(&out, ", (");
    put(&out, pa.calc.s, pa.calc.n);
    if (op == CSS_BLEND_LERP) {
      /* "the result's calc-size calculation is the interpolation of the two calculations"; addition and accumulation are their sum */
      char w[64];
      puts_(&out, ") * ");
      put(&out, w, css_exact_number(1.0 - p, w));
      puts_(&out, " + (");
      put(&out, pb.calc.s, pb.calc.n);
      puts_(&out, ") * ");
      put(&out, w, css_exact_number(p, w));
    }
    else {
      puts_(&out, ") + (");
      put(&out, pb.calc.s, pb.calc.n);
      puts_(&out, ")");
    }
    puts_(&out, ")");
    if (out.over) {
      /* the combination is past the limit too: the values cannot be interpolated */
      out.over = false;
      buf_free(&out);
      if (discrete) {
        *discrete = true;
      }
      put_value(&out, op == CSS_BLEND_LERP && p < 0.5 ? a : b);
    }
  }
  if (st == GMARK_CSS_OK && (out.failed || out.over)) {
    st = GMARK_CSS_E_OOM;
  }
  buf_free(&pa.basis);
  buf_free(&pa.calc);
  buf_free(&pb.basis);
  buf_free(&pb.calc);
  if (st != GMARK_CSS_OK) {
    buf_free(&out);
    return st;
  }
  /* the text is released with gmark_css_serialize_buffer_free(), which frees with the allocator: a buffer of this allocator is one */
  *text = out.s;
  *length = out.n;
  if (!*text) {
    *text = gmark_allocator_malloc(alloc, 1);
    if (!*text) {
      return GMARK_CSS_E_OOM;
    }
    (*text)[0] = '\0';
  }
  return GMARK_CSS_OK;
}

/* ---- the public parts ------------------------------------------------------------------------------------------------------------------------------- */

bool gmark_css_calc_size_parts(const GMARK_CSS_Value * value, const GMARK_CSS_Value ** basis, const GMARK_CSS_Value ** calculation) {
  const GMARK_CSS_Value *b = NULL, *c = NULL;
  if (!calc_size_args(value, &b, &c)) {
    return false;
  }
  if (basis) {
    *basis = b;
  }
  if (calculation) {
    *calculation = c;
  }
  return true;
}

/* The caller's environment with the basis's size in it: `size` is the calculation's own keyword, and every question about the rest is the caller's. Each callback is given only where the
   caller has one, so that what an environment does not know stays unknown. */
typedef struct {
  const GMARK_CSS_Math_Env * env; ///< The caller's, or NULL.
  double size;                    ///< The used size of the basis, in px.
} sized_env;

/* `size` is the one keyword a calc-size() calculation reads with ("size" in css_grammar_match.c), so there is no other to ask the caller for. */
static bool sized_symbol(void * user, const char * name, double * value) {
  const sized_env * s = (const sized_env *)user;
  if (strcmp(name, "size") != 0) {
    return false;
  }
  *value = s->size;
  return true;
}

static bool sized_unit_size(void * user, GMARK_CSS_Unit unit, double * canonical) {
  const sized_env * s = (const sized_env *)user;
  return s->env->unit_size(s->env->user, unit, canonical);
}

static bool sized_unit_ratio(void * user, GMARK_CSS_Unit unit, double * num, double * den) {
  const sized_env * s = (const sized_env *)user;
  return s->env->unit_ratio(s->env->user, unit, num, den);
}

static bool sized_tree_count(void * user, bool index, double * value) {
  const sized_env * s = (const sized_env *)user;
  return s->env->tree_count(s->env->user, index, value);
}

static bool sized_anchor(void * user, const GMARK_CSS_Anchor_Function * function, double * px) {
  const sized_env * s = (const sized_env *)user;
  return s->env->anchor(s->env->user, function, px);
}

GMARK_CSS_Status gmark_css_calc_size_resolve(const GMARK_CSS_Value * value, double basis_size, const GMARK_CSS_Math_Env * env, const GMARK_Allocator * allocator, double * px,
    bool * resolved) {
  const GMARK_CSS_Value *basis = NULL, *calculation = NULL;
  if (!px || !resolved || !calc_size_args(value, &basis, &calculation)) {
    return GMARK_CSS_E_INVALID;
  }
  sized_env user = {env, basis_size};
  GMARK_CSS_Math_Env sized;
  memset(&sized, 0, sizeof sized);
  sized.user = &user;
  sized.symbol = sized_symbol;
  sized.unit_size = env && env->unit_size ? sized_unit_size : NULL;
  sized.unit_ratio = env && env->unit_ratio ? sized_unit_ratio : NULL;
  sized.tree_count = env && env->tree_count ? sized_tree_count : NULL;
  sized.anchor = env && env->anchor ? sized_anchor : NULL;
  /* "evaluating any percentages normally (if they are definite) or against 0px (if they are not)" */
  sized.has_percent_basis = true;
  sized.percent_basis = env && env->has_percent_basis ? env->percent_basis : 0.0;
  if (!calculation->math) {
    /* a calculation without `size` that computed to a length, a percentage or a lone anchor function */
    return gmark_css_value_resolve_length(calculation, &sized, allocator, px, resolved);
  }
  double v = 0.0;
  const GMARK_CSS_Status st = gmark_css_math_resolve(calculation->math, &sized, allocator, &v, resolved);
  if (st == GMARK_CSS_OK && *resolved) {
    *px = v; /* not clamped: a sizing property's negative used value is the layout's to floor */
  }
  return st;
}
