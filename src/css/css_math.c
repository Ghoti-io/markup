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
 * Reading a math function from component values into a calculation tree
 * (Values 4, 10.10, "parse a calculation"), resolving a tree in an environment,
 * and the public entry points.
 *
 * The syntax is read with an explicit stack of frames, one for each open
 * function and parenthesis, and the operands of every frame live on one
 * shared stack, so nesting costs a frame and not a C call and the depth is a
 * limit (GMARK_CSS_E_LIMIT_DEPTH). Each node is simplified by css_math_simplify.c
 * the moment its operands exist, which is the draft's "eager simplification".
 */

#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/math/basic.h>

#include <float.h>
#include <stdint.h>
#include <string.h>

#include "css_exact.h"
#include "css_math_internal.h"
#include "css_shorthand_internal.h"

#define DEFAULT_MAX_DEPTH ((size_t)256)
#define DEFAULT_MAX_NODES ((size_t)65536)
#define LIMIT_MAX_DEPTH ((size_t)65536)
#define LIMIT_MAX_NODES ((size_t)1 << 24)

#define PI_VALUE 3.14159265358979323846264338327950288
#define E_VALUE 2.71828182845904523536028747135266250

GMARK_CSS_Math_Options gmark_css_math_options_default(void) {
  GMARK_CSS_Math_Options o;
  memset(&o, 0, sizeof o);
  o.max_depth = DEFAULT_MAX_DEPTH;
  o.max_nodes = DEFAULT_MAX_NODES;
  return o;
}

/* ---- names ----------------------------------------------------------------- */

typedef struct {
  const char * name;
  GMARK_CSS_Math_Op op;
} fn_name;

/// op GMARK_CSS_MATH_OP_COUNT stands for calc() itself (a group).
static const fn_name FUNCTIONS[] = {
  {"calc", GMARK_CSS_MATH_OP_COUNT}, {"min", GMARK_CSS_MATH_MIN}, {"max", GMARK_CSS_MATH_MAX},
  {"clamp", GMARK_CSS_MATH_CLAMP}, {"round", GMARK_CSS_MATH_ROUND}, {"mod", GMARK_CSS_MATH_MOD},
  {"rem", GMARK_CSS_MATH_REM}, {"sin", GMARK_CSS_MATH_SIN}, {"cos", GMARK_CSS_MATH_COS},
  {"tan", GMARK_CSS_MATH_TAN}, {"asin", GMARK_CSS_MATH_ASIN}, {"acos", GMARK_CSS_MATH_ACOS},
  {"atan", GMARK_CSS_MATH_ATAN}, {"atan2", GMARK_CSS_MATH_ATAN2}, {"pow", GMARK_CSS_MATH_POW},
  {"sqrt", GMARK_CSS_MATH_SQRT}, {"hypot", GMARK_CSS_MATH_HYPOT}, {"log", GMARK_CSS_MATH_LOG},
  {"exp", GMARK_CSS_MATH_EXP}, {"abs", GMARK_CSS_MATH_ABS}, {"sign", GMARK_CSS_MATH_SIGN}, {"progress", GMARK_CSS_MATH_PROGRESS}, {"random", GMARK_CSS_MATH_RANDOM},
};

/// Numeric functions that are not math functions but may stand in a calculation as a number (Values 5, 6.1): the tree-counting
/// functions, which take no arguments and cannot be resolved until an element is known. (The served draft dropped media-progress()
/// and container-progress() "in favor of using relevant units in progress()".)
static const char * const UNRESOLVED_NUMBER_FUNCTIONS[] = {
  "sibling-index", "sibling-count",
};

/// Whether a function has no arguments at all (white space aside): `sibling-index()` is the whole grammar of the tree-counting functions.
static bool no_arguments(const GMARK_CSS_Component_Value * fn) {
  for (size_t i = 0; i < fn->child_count; i++) {
    const GMARK_CSS_Component_Value * c = &fn->children[i];
    if (!(c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_WHITESPACE)) {
      return false;
    }
  }
  return true;
}

static char fold1(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static bool name_is(const GMARK_CSS_String * s, const char * lower) {
  const size_t n = strlen(lower);
  if (s->length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    if (fold1(s->data[i]) != lower[i]) {
      return false;
    }
  }
  return true;
}

static const fn_name * find_function(const GMARK_CSS_String * name) {
  for (size_t i = 0; i < sizeof FUNCTIONS / sizeof FUNCTIONS[0]; i++) {
    if (name_is(name, FUNCTIONS[i].name)) {
      return &FUNCTIONS[i];
    }
  }
  return NULL;
}

bool gmark_css_math_is_function(const char * name, size_t length) {
  if (!name) {
    return false;
  }
  GMARK_CSS_String s = {name, length};
  return find_function(&s) != NULL;
}


static bool is_unresolved_number_function(const GMARK_CSS_String * name) {
  for (size_t i = 0; i < sizeof UNRESOLVED_NUMBER_FUNCTIONS / sizeof UNRESOLVED_NUMBER_FUNCTIONS[0]; i++) {
    if (name_is(name, UNRESOLVED_NUMBER_FUNCTIONS[i])) {
      return true;
    }
  }
  return false;
}

bool css_math_accepts_function(const char * name, size_t length) {
  if (!name) {
    return false;
  }
  GMARK_CSS_String s = {name, length};
  return find_function(&s) != NULL || is_unresolved_number_function(&s);
}

static bool strategy_of(const GMARK_CSS_String * s, GMARK_CSS_Math_Round * out) {
  static const struct { const char * n; GMARK_CSS_Math_Round r; } T[] = {
    {"nearest", GMARK_CSS_MATH_ROUND_NEAREST}, {"up", GMARK_CSS_MATH_ROUND_UP}, {"down", GMARK_CSS_MATH_ROUND_DOWN},
    {"to-zero", GMARK_CSS_MATH_ROUND_TO_ZERO}, {"line-width", GMARK_CSS_MATH_ROUND_LINE_WIDTH},
  };
  for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
    if (name_is(s, T[i].n)) {
      *out = T[i].r;
      return true;
    }
  }
  return false;
}

const char * gmark_css_math_op_name(GMARK_CSS_Math_Op op) {
  static const char * const names[] = {
    "number", "dimension", "percent", "sum", "product", "negate", "invert", "min", "max", "clamp", "round", "mod", "rem",
    "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "pow", "sqrt", "hypot", "log", "exp", "abs", "sign", "progress", "random", "symbol",
    "unresolved",
  };
  if ((unsigned)op >= (unsigned)GMARK_CSS_MATH_OP_COUNT) {
    return "unknown";
  }
  return names[op];
}

/* ---- the frames ------------------------------------------------------------------ */

typedef struct {
  const GMARK_CSS_Component_Value * items;
  size_t n, i;
  GMARK_CSS_Math_Op op;       ///< The function; OP_COUNT for calc() and parentheses.
  GMARK_CSS_Span span;
  size_t base;                ///< Start of this frame's region of the operand stack: the arguments.
  size_t terms_base;          ///< The terms of the argument being read.
  size_t factors_base;        ///< The factors of the term being read.
  size_t nargs;
  bool expect_value;
  bool neg_pending;           ///< The term being read follows a `-`.
  bool inv_pending;           ///< The factor about to be read follows a `/`.
  bool none_arg;              ///< The argument being read is the keyword none (clamp()).
  bool strategy_pending;      ///< round(): a strategy was read; a comma must follow.
  bool strategy_written;      ///< round(): the strategy was written.
  bool no_clamp;              ///< progress(): `no-clamp` was written.
  GMARK_CSS_Math_Round round;
  bool any_value;             ///< A value was read in the argument being read.
  const char * key;           ///< random(): the key, as written (in the arena), or NULL.
  size_t key_len;
} pframe;

typedef struct {
  pframe * v;
  size_t n, cap;
} fstack;

static bool is_ws(const GMARK_CSS_Component_Value * c) {
  return c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_WHITESPACE;
}

static bool is_delim(const GMARK_CSS_Component_Value * c, uint32_t ch) {
  return c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_DELIM && c->delim == ch;
}

static bool push_operand(mbuilder * mb, const mnode * node) {
  if (!node) {
    return false;
  }
  if (mb->nstk == mb->capstk) {
    size_t cap = mb->capstk ? mb->capstk * 2 : 64;
    const mnode ** p = gmark_allocator_realloc(&mb->alloc, mb->stk, cap * sizeof *p);
    if (!p) {
      mb_fail(mb, GMARK_CSS_E_OOM);
      return false;
    }
    mb->stk = p;
    mb->capstk = cap;
  }
  mb->stk[mb->nstk++] = node;
  return true;
}

/// Collapse the factors of the current term into one node and make it a term of the current argument.
static bool finish_term(mbuilder * mb, pframe * F) {
  const size_t nf = mb->nstk - F->factors_base;
  const mnode * term = mk_product(mb, mb->stk + F->factors_base, nf);
  mb->nstk = F->factors_base;
  if (!term) {
    return false;
  }
  if (F->neg_pending) {
    term = mk_negate(mb, term);
    F->neg_pending = false;
    if (!term) {
      return false;
    }
  }
  if (!push_operand(mb, term)) {
    return false;
  }
  F->factors_base = mb->nstk;
  return true;
}

/// Collapse the terms of the current argument and make it an argument of the frame.
static bool finish_argument(mbuilder * mb, pframe * F) {
  if (F->none_arg) {
    F->none_arg = false;
    /* a NULL operand stands for none: push through a node-free path */
    if (mb->nstk == mb->capstk) {
      const size_t cap = mb->capstk ? mb->capstk * 2 : 64;
      const mnode ** p = gmark_allocator_realloc(&mb->alloc, mb->stk, cap * sizeof *p);
      if (!p) {
        mb_fail(mb, GMARK_CSS_E_OOM);
        return false;
      }
      mb->stk = p;
      mb->capstk = cap;
    }
    mb->stk[mb->nstk++] = NULL;
    F->nargs++;
    F->terms_base = F->factors_base = mb->nstk;
    F->any_value = false;
    return true;
  }
  if (!finish_term(mb, F)) {
    return false;
  }
  const size_t nt = mb->nstk - F->terms_base;
  const mnode * expr = mk_sum(mb, mb->stk + F->terms_base, nt);
  mb->nstk = F->terms_base;
  if (!expr || !push_operand(mb, expr)) {
    return false;
  }
  F->nargs++;
  F->terms_base = F->factors_base = mb->nstk;
  F->any_value = false;
  return true;
}

static bool read_random_key(mbuilder * mb, pframe * F);

static bool open_frame(fstack * fs, mbuilder * mb, const GMARK_CSS_Component_Value * cv, GMARK_CSS_Math_Op op) {
  if (fs->n >= mb->max_depth) {
    mb_fail(mb, GMARK_CSS_E_LIMIT_DEPTH);
    mb->where = cv->span;
    return false;
  }
  if (fs->n == fs->cap) {
    const size_t cap = fs->cap ? fs->cap * 2 : 16;
    pframe * p = gmark_allocator_realloc(&mb->alloc, fs->v, cap * sizeof *p);
    if (!p) {
      mb_fail(mb, GMARK_CSS_E_OOM);
      return false;
    }
    fs->v = p;
    fs->cap = cap;
  }
  pframe * F = &fs->v[fs->n++];
  memset(F, 0, sizeof *F);
  F->items = cv->children;
  F->n = cv->child_count;
  F->op = op;
  F->span = cv->span;
  F->base = F->terms_base = F->factors_base = mb->nstk;
  F->expect_value = true;
  F->round = GMARK_CSS_MATH_ROUND_NEAREST;
  if (op == GMARK_CSS_MATH_RANDOM) {
    return read_random_key(mb, F);
  }
  return true;
}

/* Whether an identifier is a <random-ua-ident>: Values 5, 9.2, "It is a <custom-ident> that must start with the prefix ua-, or else it is invalid." */
static bool is_ua_ident(const GMARK_CSS_Component_Value * c) {
  return c->value.length >= 3 && c->value.data[0] == 'u' && c->value.data[1] == 'a' && c->value.data[2] == '-';
}

/* The key text of one identifier or keyword, written as the serializer writes a component value. */
static GMARK_CSS_Status key_part_text(mbuilder * mb, const GMARK_CSS_Component_Value * c, char ** buf, size_t * len) {
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &mb->alloc;
  return gmark_css_serialize_values_buffer(c, 1, &so, buf, len);
}

/* Read the <random-key> of a random() whose frame `F` was just opened: Values 5, 9.2, "<random-key> = auto | <random-cache-key> | fixed <number [0,1]>",
   "<random-cache-key> = <dashed-ident> || element-scoped || [ property-scoped | property-index-scoped | <random-ua-ident> ]". The key is written in that order
   (the browsers write `element-scoped ua-width-1` whatever order it came in), and when the calculation is read for a property (the context names it) it is simplified at
   parse time, 9.4.1: "If the <random-key> is auto (or omitted), it's turned into element-scoped property-index-scoped", and "If the <random-key> contains
   property-scoped or property-index-scoped, that keyword is replaced by a <random-ua-ident>: either ua-PROPERTY with PROPERTY being the property the value was parsed
   as, or ua-PROPERTY-INDEX with PROPERTY as the previous and INDEX being the 1-indexed integer index of this random function among all random functions being used in
   the declaration." */
static bool read_random_key(mbuilder * mb, pframe * F) {
  const GMARK_CSS_Math_Context * ctx = mb->ctx;
  const bool simplify = ctx && ctx->random_property && ctx->random_property_length && ctx->random_index;
  /* every random() takes the next index, whatever its key */
  uint32_t index = 0;
  if (simplify) {
    if (*ctx->random_index < UINT32_MAX) {
      (*ctx->random_index)++;
    }
    index = *ctx->random_index;
  }
  /* a random key comes before the first comma and is not a calculation */
  size_t comma = 0;
  while (comma < F->n && !(F->items[comma].kind == GMARK_CSS_VALUE_TOKEN && F->items[comma].type == GMARK_CSS_TOKEN_COMMA)) {
    comma++;
  }
  bool key = comma < F->n;
  size_t parts = 0, dashed = 0, element = 0, property = 0, fixed = 0, autos = 0, numbers = 0, fixed_at = 0, number_at = 0;
  const GMARK_CSS_Component_Value * dashed_cv = NULL;
  const GMARK_CSS_Component_Value * third_cv = NULL; /* property-scoped, property-index-scoped or a <random-ua-ident> */
  bool third_index = false;                          /* property-index-scoped */
  bool third_property = false;                       /* property-scoped */
  double fixed_value = 0.0;
  char * fixed_canon = NULL;
  size_t fixed_canon_len = 0;
  GMARK_CSS_Serialize_Options fixed_so = gmark_css_serialize_options_default();
  fixed_so.allocator = &mb->alloc;
  for (size_t i = 0; key && i < comma; i++) {
    const GMARK_CSS_Component_Value * c = &F->items[i];
    if (is_ws(c)) {
      continue;
    }
    parts++;
    if (c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_IDENT) {
      if (name_is(&c->value, "fixed")) {
        fixed++;
        fixed_at = parts;
      }
      else if (name_is(&c->value, "auto")) {
        autos++;
      }
      else if (name_is(&c->value, "element-scoped")) {
        element++;
      }
      else if (name_is(&c->value, "property-scoped") || name_is(&c->value, "property-index-scoped")) {
        property++;
        third_cv = c;
        third_property = name_is(&c->value, "property-scoped");
        third_index = !third_property;
      }
      else if (c->value.length >= 2 && c->value.data[0] == '-' && c->value.data[1] == '-') {
        dashed++;
        dashed_cv = c;
      }
      else if (is_ua_ident(c)) {
        property++;
        third_cv = c;
        third_property = third_index = false;
      }
      else {
        key = false;
      }
    }
    else if (c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_NUMBER) {
      numbers++;
      number_at = parts;
      fixed_value = c->number;
    }
    else if (c->kind == GMARK_CSS_VALUE_FUNCTION && fixed == 1 && parts == 2 && gmark_css_math_is_function(c->value.data, c->value.length)) {
      /* Values 5, 9.2: `fixed <number [0,1]>`, and Values 4 lets a math function stand where a <number> is allowed (`fixed calc(0.5)`) */
      bool oom = false;
      if (css_random_key_number(c, &mb->alloc, &fixed_value, &oom, &fixed_canon, &fixed_canon_len)) {
        numbers++;
        number_at = parts;
      }
      else if (oom) {
        mb_fail(mb, GMARK_CSS_E_OOM);
        return false;
      }
      else {
        key = false;
      }
    }
    else {
      key = false;
    }
  }
  if (key) {
    if (fixed) {
      key = fixed == 1 && numbers == 1 && parts == 2 && fixed_at == 1 && number_at == 2 && fixed_value >= 0.0 && fixed_value <= 1.0;
    }
    else if (autos) {
      key = autos == 1 && parts == 1;
    }
    else {
      key = numbers == 0 && dashed <= 1 && element <= 1 && property <= 1;
    }
  }
  if (fixed_canon && !(key && parts > 0)) {
    gmark_css_serialize_buffer_free(&fixed_so, fixed_canon);
    fixed_canon = NULL;
  }
  /* the pieces of the key, in the order of the grammar: the name, element-scoped, the third; a key that is omitted or auto is element-scoped property-index-scoped */
  const bool have_key = key && parts > 0;
  const bool defaulted = simplify && (!have_key || (autos && !fixed));
  if (!have_key && !defaulted) {
    return true; /* the first argument is no key, and nothing is simplified: the arguments start at the first item */
  }
  if (defaulted) {
    element = 1;
    third_index = true;
    third_property = false;
    third_cv = NULL;
    dashed_cv = NULL;
  }
  char * pieces[3] = {NULL, NULL, NULL};
  size_t plen[3] = {0, 0, 0};
  const GMARK_Allocator * al = &mb->alloc;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  size_t total = 0;
  size_t npieces = 0;
  if (fixed_canon) {
    /* `fixed calc(2 / 4)` is written `fixed calc(0.5)`: the calculation as a specified value is serialized (Values 4, 10.13) */
    pieces[0] = (char *)gmark_allocator_malloc(al, 6 + fixed_canon_len + 1);
    if (!pieces[0]) {
      st = GMARK_CSS_E_OOM;
    }
    else {
      memcpy(pieces[0], "fixed ", 6);
      memcpy(pieces[0] + 6, fixed_canon, fixed_canon_len);
      plen[0] = 6 + fixed_canon_len;
      npieces = 1;
    }
    gmark_css_serialize_buffer_free(&fixed_so, fixed_canon);
    fixed_canon = NULL;
  }
  else if (fixed) {
    /* `fixed 0.5`: the tokens as the serializer writes them */
    GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
    so.allocator = al;
    st = gmark_css_serialize_values_buffer(F->items, comma, &so, &pieces[0], &plen[0]);
    npieces = 1;
  }
  else if (autos && !defaulted) {
    /* `auto` is written as it is when nothing is simplified (a calculation read without the property it is a value of) */
    pieces[0] = (char *)gmark_allocator_malloc(al, sizeof "auto");
    if (!pieces[0]) {
      st = GMARK_CSS_E_OOM;
    }
    else {
      memcpy(pieces[0], "auto", sizeof "auto");
      plen[0] = sizeof "auto" - 1;
      npieces = 1;
    }
  }
  else {
    if (dashed_cv && st == GMARK_CSS_OK) {
      st = key_part_text(mb, dashed_cv, &pieces[npieces], &plen[npieces]);
      npieces++;
    }
    if (element && st == GMARK_CSS_OK) {
      pieces[npieces] = (char *)gmark_allocator_malloc(al, sizeof "element-scoped");
      if (!pieces[npieces]) {
        st = GMARK_CSS_E_OOM;
      }
      else {
        memcpy(pieces[npieces], "element-scoped", sizeof "element-scoped");
        plen[npieces] = sizeof "element-scoped" - 1;
        npieces++;
      }
    }
    if ((third_cv || third_index || third_property) && st == GMARK_CSS_OK) {
      if (simplify && (third_index || third_property)) {
        /* ua-PROPERTY or ua-PROPERTY-INDEX, the property being the one the value is parsed as */
        const size_t pl = ctx->random_property_length;
        char * name = (char *)gmark_allocator_malloc(al, pl + 32);
        if (!name) {
          st = GMARK_CSS_E_OOM;
        }
        else {
          size_t n = 0;
          memcpy(name, "ua-", 3);
          n = 3;
          for (size_t k = 0; k < pl; k++) {
            const char ch = ctx->random_property[k];
            name[n++] = (ch >= 'A' && ch <= 'Z') ? (char)(ch + ('a' - 'A')) : ch;
          }
          if (third_index) {
            name[n++] = '-';
            char digits[16];
            size_t d = 0;
            for (uint32_t v = index; v; v /= 10) {
              digits[d++] = (char)('0' + v % 10);
            }
            while (d) {
              name[n++] = digits[--d];
            }
          }
          GMARK_CSS_Component_Value synth;
          memset(&synth, 0, sizeof synth);
          synth.kind = GMARK_CSS_VALUE_TOKEN;
          synth.type = GMARK_CSS_TOKEN_IDENT;
          synth.value.data = name;
          synth.value.length = n;
          st = key_part_text(mb, &synth, &pieces[npieces], &plen[npieces]);
          gmark_allocator_free(al, name);
          npieces++;
        }
      }
      else if (third_cv && (third_property || third_index)) {
        /* nothing to simplify with: the keyword, in lower case */
        const char * kw = third_index ? "property-index-scoped" : "property-scoped";
        const size_t kl = strlen(kw);
        pieces[npieces] = (char *)gmark_allocator_malloc(al, kl + 1);
        if (!pieces[npieces]) {
          st = GMARK_CSS_E_OOM;
        }
        else {
          memcpy(pieces[npieces], kw, kl + 1);
          plen[npieces] = kl;
          npieces++;
        }
      }
      else if (third_cv) {
        st = key_part_text(mb, third_cv, &pieces[npieces], &plen[npieces]);
        npieces++;
      }
      else {
        /* only reached when defaulted without a property: cannot happen (defaulted needs simplify) */
        st = GMARK_CSS_E_INTERNAL;
      }
    }
  }
  char * joined = NULL;
  if (st == GMARK_CSS_OK) {
    size_t begin[3] = {0, 0, 0}, end[3] = {0, 0, 0};
    for (size_t k = 0; k < npieces; k++) {
      size_t b = 0, e = plen[k];
      while (b < e && pieces[k][b] == ' ') {
        b++;
      }
      while (e > b && pieces[k][e - 1] == ' ') {
        e--;
      }
      begin[k] = b;
      end[k] = e;
      total += (e - b) + (k ? 1 : 0);
    }
    joined = css_arena_alloc(mb->arena, total + 1);
    if (!joined) {
      st = GMARK_CSS_E_OOM;
    }
    else {
      size_t at = 0;
      for (size_t k = 0; k < npieces; k++) {
        if (k) {
          joined[at++] = ' ';
        }
        memcpy(joined + at, pieces[k] + begin[k], end[k] - begin[k]);
        at += end[k] - begin[k];
      }
      joined[at] = '\0';
    }
  }
  for (size_t k = 0; k < 3; k++) {
    if (pieces[k]) {
      /* the serializer's buffers and the ones made here are both the scratch allocator's */
      gmark_allocator_free(al, pieces[k]);
    }
  }
  if (st != GMARK_CSS_OK) {
    mb_fail(mb, st);
    return false;
  }
  F->key = joined;
  F->key_len = total;
  if (have_key) {
    F->i = comma + 1;
  }
  return true;
}

bool css_random_key_number(const GMARK_CSS_Component_Value * c, const GMARK_Allocator * allocator, double * out, bool * oom, char ** canon, size_t * canon_length) {
  if (c->kind == GMARK_CSS_VALUE_TOKEN) {
    if (c->type != GMARK_CSS_TOKEN_NUMBER) {
      return false;
    }
    *out = c->number;
    return true;
  }
  if (c->kind != GMARK_CSS_VALUE_FUNCTION || !gmark_css_math_is_function(c->value.data, c->value.length)) {
    return false;
  }
  GMARK_CSS_Math_Options mo = gmark_css_math_options_default();
  mo.allocator = allocator;
  bool valid = false;
  GMARK_CSS_Math * m = NULL;
  const GMARK_CSS_Status st = gmark_css_math_parse(c, NULL, &mo, &valid, &m, NULL);
  if (st == GMARK_CSS_E_OOM) {
    *oom = true;
    return false;
  }
  bool ok = false;
  if (st == GMARK_CSS_OK && valid && m) {
    GMARK_CSS_Unit unit = GMARK_CSS_UNIT_NONE;
    bool percent = false;
    double v = 0.0;
    if (gmark_css_math_numeric(m, &v, &unit, &percent) && unit == GMARK_CSS_UNIT_NONE && !percent && v == v) {
      *out = v;
      ok = true;
      if (canon) {
        GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
        so.allocator = allocator;
        if (gmark_css_math_serialize_buffer(m, &so, canon, canon_length) != GMARK_CSS_OK) {
          *oom = true;
          ok = false;
        }
      }
    }
  }
  gmark_css_math_free(m);
  return ok;
}

static const GMARK_CSS_Math_Keyword * find_keyword(const GMARK_CSS_Math_Context * ctx, const GMARK_CSS_String * name) {
  if (!ctx) {
    return NULL;
  }
  for (size_t i = 0; i < ctx->keyword_count; i++) {
    if (name_is(name, ctx->keywords[i].name)) {
      return &ctx->keywords[i];
    }
  }
  return NULL;
}

static double make_inf(void) {
  volatile double z = 0.0;
  return 1.0 / z;
}

static double make_nan(void) {
  volatile double z = 0.0;
  return z / z;
}

/// Serialize one component value (an unresolved function) to text in the arena.
static const mnode * unresolved_leaf(mbuilder * mb, const GMARK_CSS_Component_Value * cv) {
  /* the tree-counting functions take no arguments (no_arguments()): their text is the name in lower case and `()`, whatever white space
     the source had inside the parentheses */
  if (cv->kind == GMARK_CSS_VALUE_FUNCTION && no_arguments(cv) && cv->value.length < 32) {
    char text[40];
    for (size_t i = 0; i < cv->value.length; i++) {
      text[i] = fold1(cv->value.data[i]);
    }
    text[cv->value.length] = '(';
    text[cv->value.length + 1] = ')';
    GMARK_CSS_Math_Type zero;
    memset(&zero, 0, sizeof zero);
    return mk_unresolved(mb, text, cv->value.length + 2, &zero);
  }
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &mb->alloc;
  char * buf = NULL;
  size_t len = 0;
  const GMARK_CSS_Status st = gmark_css_serialize_values_buffer(cv, 1, &so, &buf, &len);
  if (st != GMARK_CSS_OK) {
    mb_fail(mb, st);
    return NULL;
  }
  GMARK_CSS_Math_Type zero;
  memset(&zero, 0, sizeof zero);
  const mnode * n = mk_unresolved(mb, buf, len, &zero);
  gmark_css_serialize_buffer_free(&so, buf);
  return n;
}

/* ---- anchor() and anchor-size() in a calculation --------------------------------------------------------------------- */

/// Anchor Positioning 1: "anchor() = anchor( <anchor-name>? && <anchor-side>, <length-percentage>? )" and "anchor-size() = anchor-size( [ <anchor-name> ||
/// <anchor-size> ]? , <length-percentage>? )"; both "resolve to a <length>" and are valid wherever a <length> is, so in a calculation each is a leaf of the type
/// length whose value is not known until the anchor is. Its text is written in the canonical form: the name, then the side or size, then the fallback as a
/// <length-percentage> is serialized (`0` as `0px`, a calculation as one).
static const char * const ANCHOR_SIDES[] = {"inside", "outside", "top", "left", "right", "bottom", "start", "end", "self-start", "self-end", "center"};
static const char * const ANCHOR_SIZES[] = {"width", "height", "block", "inline", "self-block", "self-inline"};
#define ANCHOR_NEST_BUDGET 64

const char * css_math_anchor_word(const GMARK_CSS_Anchor_Function * a) {
  if (a->side >= GMARK_CSS_ANCHOR_SIDE_INSIDE) {
    return ANCHOR_SIDES[a->side - GMARK_CSS_ANCHOR_SIDE_INSIDE];
  }
  return a->size != GMARK_CSS_ANCHOR_SIZE_OMITTED ? ANCHOR_SIZES[a->size - GMARK_CSS_ANCHOR_SIZE_WIDTH] : NULL;
}

static bool anchor_word(const GMARK_CSS_String * s, const char * const * list, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (name_is(s, list[i])) {
      return true;
    }
  }
  return false;
}

typedef struct {
  char * d;
  size_t n, cap;
} atext;

static bool atext_put(mbuilder * mb, atext * t, const char * s, size_t n) {
  if (t->n + n + 1 > t->cap) {
    size_t cap = t->cap ? t->cap : 64;
    while (cap < t->n + n + 1) {
      cap *= 2;
    }
    char * p = gmark_allocator_realloc(&mb->alloc, t->d, cap);
    if (!p) {
      mb_fail(mb, GMARK_CSS_E_OOM);
      return false;
    }
    t->d = p;
    t->cap = cap;
  }
  memcpy(t->d + t->n, s, n);
  t->n += n;
  t->d[t->n] = '\0';
  return true;
}

/// A value of the position slot of an anchor function (a <percentage>, or a <length-percentage> for the fallback) written as the specified value is: the token
/// as it serializes, `0` as `0px`, a calculation (whose nesting is bounded) as the math layer serializes it. Returns whether it was a value of the kind. `node`, when not NULL, receives the
/// value as a node of the builder's tree (the fallback, which the function stands for when it cannot be resolved); a percentage written in it is a percentage written in the calculation.
static const mnode * anchor_leaf(mbuilder * mb, const GMARK_CSS_Math_Context * ctx, const GMARK_CSS_Component_Value * fn);

static bool anchor_operand(mbuilder * mb, const GMARK_CSS_Math_Context * ctx, const GMARK_CSS_Component_Value * v, bool percentage_only, atext * out, const mnode ** node) {
  if (node && !percentage_only && v->kind == GMARK_CSS_VALUE_FUNCTION && ctx &&
      ((name_is(&v->value, "anchor") && (ctx->anchor_functions & GMARK_CSS_MATH_ANCHOR)) || (name_is(&v->value, "anchor-size") && (ctx->anchor_functions & GMARK_CSS_MATH_ANCHOR_SIZE)))) {
    /* The fallback is an anchor function itself: "anchor() ... resolves to a <length>", so it is a leaf of the type length as any anchor function is, and the function stands for it when it cannot be
       resolved; if the fallback cannot be either, the outer function is invalid at computed-value time with it (the page `anchor-invalid-fallback`: "Invalid anchor*() within fallback"). The C recursion
       is bounded by the budget every level of nesting takes one from. */
    if (mb->anchor_depth + 1 >= ANCHOR_NEST_BUDGET || mb->anchor_depth + 1 >= mb->max_depth) {
      mb->status = GMARK_CSS_E_LIMIT_DEPTH;
      mb->where = v->span;
      return false;
    }
    mb->anchor_depth++;
    const mnode * leaf = anchor_leaf(mb, ctx, v);
    mb->anchor_depth--;
    if (!leaf) {
      return false;
    }
    *node = leaf;
    return atext_put(mb, out, leaf->text.data, leaf->text.length);
  }
  if (v->kind == GMARK_CSS_VALUE_TOKEN) {
    if (v->type == GMARK_CSS_TOKEN_PERCENTAGE || (!percentage_only && v->type == GMARK_CSS_TOKEN_DIMENSION) ||
        (!percentage_only && v->type == GMARK_CSS_TOKEN_NUMBER && v->number == 0)) {
      if (v->type == GMARK_CSS_TOKEN_NUMBER) {
        if (node && !(*node = mk_dimension(mb, 0.0, GMARK_CSS_UNIT_PX))) {
          return false;
        }
        return atext_put(mb, out, "0px", 3);
      }
      if (v->type == GMARK_CSS_TOKEN_DIMENSION) {
        const GMARK_CSS_Unit u = gmark_css_unit_lookup(v->unit.data, v->unit.length);
        if (gmark_css_unit_type(u) != GMARK_CSS_UNIT_TYPE_LENGTH) {
          mb_invalid(mb);
          return false;
        }
        if (node && !(*node = mk_dimension(mb, v->number, u))) {
          return false;
        }
      }
      else if (node) {
        if (!(*node = mk_percent(mb, v->number))) {
          return false;
        }
        mb->saw_percent = true;
      }
      GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
      so.allocator = &mb->alloc;
      so.numbers = GMARK_CSS_NUMBERS_CSSOM;
      char * buf = NULL;
      size_t len = 0;
      const GMARK_CSS_Status st = gmark_css_serialize_values_buffer(v, 1, &so, &buf, &len);
      if (st != GMARK_CSS_OK) {
        mb_fail(mb, st);
        return false;
      }
      const bool ok = atext_put(mb, out, buf, len);
      gmark_css_serialize_buffer_free(&so, buf);
      return ok;
    }
    mb_invalid(mb);
    return false;
  }
  if (v->kind == GMARK_CSS_VALUE_FUNCTION && find_function(&v->value)) {
    /* the argument is a <length-percentage> of the anchor function's own grammar: the keywords of the calculation around it (`size` in calc-size()) are not usable in it, as in Chromium */
    GMARK_CSS_Math_Context inner;
    memset(&inner, 0, sizeof inner);
    if (ctx) {
      inner = *ctx;
      inner.keywords = NULL;
      inner.keyword_count = 0;
    }
    GMARK_CSS_Math_Options mo = gmark_css_math_options_default();
    mo.allocator = &mb->alloc;
    /* the nesting of a calculation inside an anchor function inside a calculation is a C call, so it has a budget of its own that each level takes one from */
    const size_t budget = mb->max_depth > ANCHOR_NEST_BUDGET ? ANCHOR_NEST_BUDGET : mb->max_depth;
    if (budget <= 2) {
      mb->status = GMARK_CSS_E_LIMIT_DEPTH;
      mb->where = v->span;
      return false;
    }
    mo.max_depth = budget - 1;
    bool valid = false;
    GMARK_CSS_Math * m = NULL;
    GMARK_CSS_Math_Result r;
    /* the fallback is built in the arena of the tree it is a part of, so that the function can stand for it later (the nodes are the arena's: nothing is freed) */
    const GMARK_CSS_Status st = node ? css_math_build(mb->arena, &mb->alloc, v, &inner, mo.max_depth, mb->max_nodes > mb->nodes ? mb->max_nodes - mb->nodes : 1, &m, &valid, &r)
                                     : gmark_css_math_parse(v, &inner, &mo, &valid, &m, &r);
    if (st != GMARK_CSS_OK) {
      mb->status = st;
      mb->where = r.where;
      return false;
    }
    if (!valid) {
      mb_invalid(mb);
      return false;
    }
    const GMARK_CSS_Math_Category cat = m->category;
    bool ok = percentage_only ? cat == GMARK_CSS_MATH_CAT_PERCENTAGE : (cat == GMARK_CSS_MATH_CAT_LENGTH || cat == GMARK_CSS_MATH_CAT_PERCENTAGE);
    if (ok && node) {
      *node = m->root;
      mb->saw_percent = mb->saw_percent || m->has_percent;
    }
    if (ok) {
      char * buf = NULL;
      size_t len = 0;
      const GMARK_CSS_Status ss = gmark_css_math_serialize_buffer(m, NULL, &buf, &len);
      if (ss != GMARK_CSS_OK) {
        mb_fail(mb, ss);
        ok = false;
      }
      else {
        ok = atext_put(mb, out, buf, len);
        gmark_css_serialize_buffer_free(NULL, buf);
      }
    }
    else {
      mb_invalid(mb);
    }
    if (!node) {
      gmark_css_math_free(m);
    }
    return ok;
  }
  mb_invalid(mb);
  return false;
}

static const mnode * anchor_leaf_shown(mbuilder * mb, const GMARK_CSS_Math_Context * ctx, const GMARK_CSS_Component_Value * fn) {
  const bool is_size = name_is(&fn->value, "anchor-size");
  const GMARK_CSS_Component_Value * name = NULL;
  const GMARK_CSS_Component_Value * word = NULL;       /* the side or the size */
  const GMARK_CSS_Component_Value * position = NULL;   /* a percentage side, or a calculation of one */
  const GMARK_CSS_Component_Value * fallback = NULL;
  bool comma = false;
  size_t before = 0;
  for (size_t i = 0; i < fn->child_count; i++) {
    const GMARK_CSS_Component_Value * c = &fn->children[i];
    mb->work++;
    if (c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_WHITESPACE) {
      continue;
    }
    if (c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_COMMA) {
      if (comma) {
        mb_invalid(mb);
        return NULL;
      }
      comma = true;
      continue;
    }
    if (comma) {
      if (fallback) {
        mb_invalid(mb);
        return NULL;
      }
      fallback = c;
      continue;
    }
    before++;
    if (c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_IDENT && c->value.length > 2 && c->value.data[0] == '-' && c->value.data[1] == '-') {
      if (name) {
        mb_invalid(mb);
        return NULL;
      }
      name = c;
    }
    else if (c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_IDENT &&
             (is_size ? anchor_word(&c->value, ANCHOR_SIZES, sizeof ANCHOR_SIZES / sizeof *ANCHOR_SIZES)
                      : anchor_word(&c->value, ANCHOR_SIDES, sizeof ANCHOR_SIDES / sizeof *ANCHOR_SIDES))) {
      if (word || position) {
        mb_invalid(mb);
        return NULL;
      }
      word = c;
    }
    else if (!is_size && ((c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_PERCENTAGE) || (c->kind == GMARK_CSS_VALUE_FUNCTION && find_function(&c->value)))) {
      if (word || position) {
        mb_invalid(mb);
        return NULL;
      }
      position = c;
    }
    else if (is_size && !comma && before == 1 && !name && !word) {
      /* `anchor-size(10px)`: with no comma, a lone <length-percentage> is the fallback (the engine's grammar takes it so) */
      fallback = c;
      before = 0;
    }
    else {
      mb_invalid(mb);
      return NULL;
    }
  }
  if ((!is_size && !word && !position) || (comma && !fallback)) {
    mb_invalid(mb);
    return NULL;
  }
  GMARK_CSS_Anchor_Function parts;
  memset(&parts, 0, sizeof parts);
  parts.is_size = is_size;
  parts.side_percentage = 0;
  atext w = {NULL, 0, 0}, f = {NULL, 0, 0};
  const mnode * fallback_node = NULL;
  bool ok = true;
  if (word) {
    ok = atext_put(mb, &w, word->value.data, word->value.length);
    for (size_t i = 0; ok && i < w.n; i++) {
      w.d[i] = fold1(w.d[i]);
    }
    const char * const * list = is_size ? ANCHOR_SIZES : ANCHOR_SIDES;
    const size_t n = is_size ? sizeof ANCHOR_SIZES / sizeof *ANCHOR_SIZES : sizeof ANCHOR_SIDES / sizeof *ANCHOR_SIDES;
    for (size_t i = 0; i < n; i++) {
      if (name_is(&word->value, list[i])) {
        if (is_size) {
          parts.size = (GMARK_CSS_Anchor_Size)(GMARK_CSS_ANCHOR_SIZE_WIDTH + i);
        }
        else {
          parts.side = (GMARK_CSS_Anchor_Side)(GMARK_CSS_ANCHOR_SIDE_INSIDE + i);
        }
      }
    }
  }
  if (ok && position) {
    /* a percentage of the side is not a percentage of the property: it does not make the calculation one that needs a percentage basis */
    const bool saw = mb->saw_percent;
    const mnode * side = NULL;
    ok = anchor_operand(mb, ctx, position, true, &w, &side);
    mb->saw_percent = saw;
    parts.side = GMARK_CSS_ANCHOR_SIDE_PERCENTAGE;
    parts.side_calculation = side;
    parts.side_percentage = side && side->op == GMARK_CSS_MATH_PERCENT ? side->value : gmath_nan("");
  }
  if (ok && fallback) {
    ok = anchor_operand(mb, ctx, fallback, false, &f, &fallback_node);
  }
  const mnode * leaf = NULL;
  if (ok) {
    leaf = mk_anchor(mb, &parts, name ? name->value.data : NULL, name ? name->value.length : 0, w.d, w.n, fallback ? f.d : NULL, f.n, fallback_node);
  }
  gmark_allocator_free(&mb->alloc, w.d);
  gmark_allocator_free(&mb->alloc, f.d);
  return leaf;
}

/* The text of the leaf is what is shown, also in an exact scope, which writes the function from its parts (put_leaf_text(), css_math_serialize.c). */
static const mnode * anchor_leaf(mbuilder * mb, const GMARK_CSS_Math_Context * ctx, const GMARK_CSS_Component_Value * fn) {
  const unsigned depth = css_exact_numbers_suspend();
  const mnode * leaf = anchor_leaf_shown(mb, ctx, fn);
  css_exact_numbers_resume(depth);
  return leaf;
}

/// A value in an expression: a leaf, or the start of a nested frame (reported by *opened).
static bool read_value(fstack * fs, mbuilder * mb, const GMARK_CSS_Math_Context * ctx, const GMARK_CSS_Component_Value * cv,
    bool * opened, bool * has_symbols) {
  *opened = false;
  pframe * F = &fs->v[fs->n - 1];
  const mnode * leaf = NULL;
  mb->work++;
  if (cv->kind == GMARK_CSS_VALUE_TOKEN) {
    switch (cv->type) {
    case GMARK_CSS_TOKEN_NUMBER:
      leaf = mk_number(mb, cv->number);
      break;
    case GMARK_CSS_TOKEN_PERCENTAGE:
      leaf = mk_percent(mb, cv->number);
      mb->saw_percent = true;
      break;
    case GMARK_CSS_TOKEN_DIMENSION: {
      const GMARK_CSS_Unit u = gmark_css_unit_lookup(cv->unit.data, cv->unit.length);
      /* the units of CSS Speech 1 (dB, st) are not Values units: no sentence of Values makes them part of a calculation */
      if (u == GMARK_CSS_UNIT_NONE || gmark_css_unit_type(u) == GMARK_CSS_UNIT_TYPE_DECIBEL || gmark_css_unit_type(u) == GMARK_CSS_UNIT_TYPE_SEMITONES) {
        mb_invalid(mb);
        return false;
      }
      leaf = mk_dimension(mb, cv->number, u);
      break;
    }
    case GMARK_CSS_TOKEN_IDENT: {
      const GMARK_CSS_String * s = &cv->value;
      if (F->op == GMARK_CSS_MATH_CLAMP && !F->any_value && name_is(s, "none")) {
        F->none_arg = true;
        F->any_value = true;
        F->expect_value = false;
        return true;
      }
      if (F->op == GMARK_CSS_MATH_ROUND && F->nargs == 0 && !F->any_value && !F->strategy_written) {
        GMARK_CSS_Math_Round r;
        if (strategy_of(s, &r)) {
          F->round = r;
          F->strategy_pending = true;
          F->any_value = true;
          F->expect_value = false;
          return true;
        }
      }
      if (F->op == GMARK_CSS_MATH_PROGRESS && F->nargs == 0 && !F->any_value && !F->no_clamp && name_is(s, "no-clamp")) {
        F->no_clamp = true;
        return true;
      }
      if (name_is(s, "e")) {
        leaf = mk_number(mb, E_VALUE);
      }
      else if (name_is(s, "pi")) {
        leaf = mk_number(mb, PI_VALUE);
      }
      else if (name_is(s, "infinity")) {
        leaf = mk_number(mb, make_inf());
      }
      else if (name_is(s, "-infinity")) {
        leaf = mk_number(mb, -make_inf());
      }
      else if (name_is(s, "nan")) {
        leaf = mk_number(mb, make_nan());
      }
      else {
        const GMARK_CSS_Math_Keyword * k = find_keyword(ctx, s);
        if (!k) {
          mb_invalid(mb);
          return false;
        }
        leaf = mk_symbol(mb, k->name, strlen(k->name), &k->type);
        *has_symbols = true;
      }
      break;
    }
    default:
      mb_invalid(mb);
      return false;
    }
  }
  else if (cv->kind == GMARK_CSS_VALUE_BLOCK) {
    if (cv->type != GMARK_CSS_TOKEN_OPEN_PAREN) {
      mb_invalid(mb);
      return false;
    }
    if (!open_frame(fs, mb, cv, GMARK_CSS_MATH_OP_COUNT)) {
      return false;
    }
    *opened = true;
    return true;
  }
  else {
    const fn_name * fn = find_function(&cv->value);
    if (fn) {
      if (!open_frame(fs, mb, cv, fn->op)) {
        return false;
      }
      *opened = true;
      return true;
    }
    if (is_unresolved_number_function(&cv->value) && no_arguments(cv)) {
      leaf = unresolved_leaf(mb, cv);
      *has_symbols = true;
    }
    else if (ctx && ((name_is(&cv->value, "anchor") && (ctx->anchor_functions & GMARK_CSS_MATH_ANCHOR)) ||
                     (name_is(&cv->value, "anchor-size") && (ctx->anchor_functions & GMARK_CSS_MATH_ANCHOR_SIZE)))) {
      leaf = anchor_leaf(mb, ctx, cv);
      *has_symbols = true;
    }
    else {
      mb_invalid(mb);
      return false;
    }
  }
  if (!leaf) {
    return false;
  }
  if (F->inv_pending) {
    leaf = mk_invert(mb, leaf);
    F->inv_pending = false;
    if (!leaf) {
      return false;
    }
  }
  if (!push_operand(mb, leaf)) {
    return false;
  }
  F->any_value = true;
  F->expect_value = false;
  return true;
}

/// Deliver a finished frame's node to its parent as a factor.
static bool deliver(mbuilder * mb, pframe * P, const mnode * node) {
  if (!node) {
    return false;
  }
  if (P->inv_pending) {
    node = mk_invert(mb, node);
    P->inv_pending = false;
    if (!node) {
      return false;
    }
  }
  if (!push_operand(mb, node)) {
    return false;
  }
  P->any_value = true;
  P->expect_value = false;
  return true;
}

/// Finish the top frame: its function over its arguments.
static const mnode * close_frame(mbuilder * mb, pframe * F) {
  /* a frame that stops where a value is due (`1 +`, `min(1,)`, `()`), or after a strategy, is not valid */
  if (F->strategy_pending || F->expect_value) {
    mb_invalid(mb);
    return NULL;
  }
  if (!finish_argument(mb, F)) {
    return NULL;
  }
  const mnode * const * args = mb->stk + F->base;
  const mnode * r;
  if (F->op == GMARK_CSS_MATH_OP_COUNT) {
    if (F->nargs != 1 || !args[0]) {
      mb_invalid(mb);
      return NULL;
    }
    r = args[0];
  }
  else {
    const mfn_opts opts = {F->round, F->strategy_written, F->no_clamp, F->op == GMARK_CSS_MATH_RANDOM ? F->key : NULL, F->key_len};
    r = mk_fn(mb, F->op, args, F->nargs, &opts);
  }
  mb->nstk = F->base;
  return r;
}

/// Read the function `fn`. On OK, `*root` is the tree or NULL with mb->invalid set.
static bool is_anchor_function(const GMARK_CSS_Component_Value * v, unsigned allowed) {
  return v->kind == GMARK_CSS_VALUE_FUNCTION && ((name_is(&v->value, "anchor") && (allowed & GMARK_CSS_MATH_ANCHOR)) ||
                                                   (name_is(&v->value, "anchor-size") && (allowed & GMARK_CSS_MATH_ANCHOR_SIZE)));
}

static const mnode * read_calculation(mbuilder * mb, const GMARK_CSS_Component_Value * fn, const GMARK_CSS_Math_Context * ctx,
    bool * has_symbols) {
  if (ctx && is_anchor_function(fn, ctx->anchor_functions)) {
    /* an anchor function that stands alone, as the fallback of another does: "anchor() ... resolves to a <length>", a length that is not known until the anchor is */
    *has_symbols = true;
    return anchor_leaf(mb, ctx, fn);
  }
  const fn_name * top = find_function(&fn->value);
  if (fn->kind == GMARK_CSS_VALUE_FUNCTION && !top && is_unresolved_number_function(&fn->value)) {
    if (!no_arguments(fn)) {
      mb_invalid(mb);
      return NULL;
    }
    /* sibling-index() and the others stand alone as a number that is not known yet */
    *has_symbols = true;
    return unresolved_leaf(mb, fn);
  }
  if (fn->kind != GMARK_CSS_VALUE_FUNCTION || !top) {
    mb_invalid(mb);
    return NULL;
  }
  fstack fs = {NULL, 0, 0};
  const mnode * root = NULL;
  if (!open_frame(&fs, mb, fn, top->op)) {
    goto done;
  }
  for (;;) {
    pframe * F = &fs.v[fs.n - 1];
    if (mb->status != GMARK_CSS_OK) {
      goto done;
    }
    /* skip white space */
    bool ws_before = false;
    while (F->i < F->n && is_ws(&F->items[F->i])) {
      F->i++;
      ws_before = true;
      mb->work++;
    }
    if (F->i >= F->n) {
      const mnode * r = close_frame(mb, F);
      if (!r) {
        goto done;
      }
      fs.n--;
      if (fs.n == 0) {
        root = r;
        goto done;
      }
      if (!deliver(mb, &fs.v[fs.n - 1], r)) {
        goto done;
      }
      continue;
    }
    const GMARK_CSS_Component_Value * cv = &F->items[F->i++];
    if (F->expect_value) {
      bool opened;
      if (!read_value(&fs, mb, ctx, cv, &opened, has_symbols)) {
        goto done;
      }
      continue;
    }
    /* an operator or a comma */
    if (F->none_arg && !(cv->kind == GMARK_CSS_VALUE_TOKEN && cv->type == GMARK_CSS_TOKEN_COMMA)) {
      mb_invalid(mb);
      goto done;
    }
    if (cv->kind != GMARK_CSS_VALUE_TOKEN) {
      mb_invalid(mb);
      goto done;
    }
    if (cv->type == GMARK_CSS_TOKEN_COMMA) {
      if (F->op == GMARK_CSS_MATH_OP_COUNT) {
        mb_invalid(mb);
        goto done;
      }
      if (F->strategy_pending) {
        F->strategy_pending = false;
        F->strategy_written = true;
        F->any_value = false;
        F->expect_value = true;
        continue;
      }
      if (!finish_argument(mb, F)) {
        goto done;
      }
      F->expect_value = true;
      continue;
    }
    if (F->strategy_pending) {
      mb_invalid(mb);
      goto done;
    }
    if (is_delim(cv, '*') || is_delim(cv, '/')) {
      F->inv_pending = is_delim(cv, '/');
      F->expect_value = true;
      continue;
    }
    if (is_delim(cv, '+') || is_delim(cv, '-')) {
      /* white space is required on both sides of + and - */
      if (!ws_before || F->i >= F->n || !is_ws(&F->items[F->i])) {
        mb_invalid(mb);
        goto done;
      }
      if (!finish_term(mb, F)) {
        goto done;
      }
      F->neg_pending = is_delim(cv, '-');
      F->expect_value = true;
      continue;
    }
    mb_invalid(mb);
    goto done;
  }
done:
  gmark_allocator_free(&mb->alloc, fs.v);
  gmark_allocator_free(&mb->alloc, mb->stk);
  mb->stk = NULL;
  mb->nstk = mb->capstk = 0;
  return mb->status == GMARK_CSS_OK && !mb->invalid ? root : NULL;
}

/* ---- the calculation ------------------------------------------------------------- */

static void result_fill(GMARK_CSS_Math_Result * r, GMARK_CSS_Status st, const mbuilder * mb) {
  if (!r) {
    return;
  }
  memset(r, 0, sizeof *r);
  r->status = st;
  r->message = gmark_css_status_string(st);
  r->where = mb->where;
  r->nodes = mb->nodes;
  r->work = mb->work;
}

GMARK_CSS_Status css_math_build(css_arena * arena, const GMARK_Allocator * scratch, const GMARK_CSS_Component_Value * function,
    const GMARK_CSS_Math_Context * ctx, size_t max_depth, size_t max_nodes, GMARK_CSS_Math ** out, bool * valid,
    GMARK_CSS_Math_Result * result) {
  mbuilder mb;
  memset(&mb, 0, sizeof mb);
  mb.arena = arena;
  mb.alloc = *scratch;
  mb.max_depth = max_depth ? max_depth : DEFAULT_MAX_DEPTH;
  mb.max_nodes = max_nodes ? max_nodes : DEFAULT_MAX_NODES;
  mb.status = GMARK_CSS_OK;
  mb.ctx = ctx;
  bool has_symbols = false;
  *valid = false;
  *out = NULL;
  const mnode * root = read_calculation(&mb, function, ctx, &has_symbols);
  if (mb.status != GMARK_CSS_OK) {
    result_fill(result, mb.status, &mb);
    return mb.status;
  }
  if (root) {
    const GMARK_CSS_Math_Category cat = css_math_type_category(&root->type);
    if (cat != GMARK_CSS_MATH_CAT_NONE) {
      GMARK_CSS_Math * m = css_arena_alloc(arena, sizeof *m);
      if (!m) {
        mb.status = GMARK_CSS_E_OOM;
        result_fill(result, mb.status, &mb);
        return mb.status;
      }
      memset(m, 0, sizeof *m);
      m->root = root;
      m->type = root->type;
      m->category = cat;
      m->has_percent = mb.saw_percent;
      m->has_symbols = has_symbols;
      m->node_count = mb.nodes;
      *out = m;
      *valid = true;
    }
  }
  result_fill(result, GMARK_CSS_OK, &mb);
  return GMARK_CSS_OK;
}

typedef struct {
  css_arena arena;
  GMARK_Allocator alloc;
} math_owner;

GMARK_CSS_Status gmark_css_math_parse(const GMARK_CSS_Component_Value * function, const GMARK_CSS_Math_Context * context,
    const GMARK_CSS_Math_Options * options, bool * valid, GMARK_CSS_Math ** out, GMARK_CSS_Math_Result * result) {
  if (!function || !valid || !out) {
    return GMARK_CSS_E_INVALID;
  }
  *valid = false;
  *out = NULL;
  GMARK_Allocator alloc = *((options && options->allocator) ? options->allocator : gmark_allocator_default());
  size_t depth = options && options->max_depth ? options->max_depth : DEFAULT_MAX_DEPTH;
  size_t nodes = options && options->max_nodes ? options->max_nodes : DEFAULT_MAX_NODES;
  if (depth > LIMIT_MAX_DEPTH) {
    depth = LIMIT_MAX_DEPTH;
  }
  if (nodes > LIMIT_MAX_NODES) {
    nodes = LIMIT_MAX_NODES;
  }
  math_owner * ow = gmark_allocator_malloc(&alloc, sizeof *ow);
  if (!ow) {
    if (result) {
      memset(result, 0, sizeof *result);
      result->status = GMARK_CSS_E_OOM;
      result->message = gmark_css_status_string(GMARK_CSS_E_OOM);
    }
    return GMARK_CSS_E_OOM;
  }
  ow->alloc = alloc;
  css_arena_init(&ow->arena, &ow->alloc);
  GMARK_CSS_Math * m = NULL;
  bool ok = false;
  const GMARK_CSS_Status st = css_math_build(&ow->arena, &alloc, function, context, depth, nodes, &m, &ok, result);
  if (st != GMARK_CSS_OK || !ok) {
    css_arena_free(&ow->arena);
    gmark_allocator_free(&alloc, ow);
    if (st == GMARK_CSS_OK) {
      *valid = false;
      *out = NULL;
    }
    return st;
  }
  m->owner_ = ow;
  *valid = true;
  *out = m;
  return GMARK_CSS_OK;
}

void gmark_css_math_free(GMARK_CSS_Math * math) {
  if (!math || !math->owner_) {
    return;
  }
  math_owner * ow = math->owner_;
  GMARK_Allocator alloc = ow->alloc;
  css_arena_free(&ow->arena);
  gmark_allocator_free(&alloc, ow);
}

bool gmark_css_math_numeric(const GMARK_CSS_Math * math, double * value, GMARK_CSS_Unit * unit, bool * percent) {
  if (!math || !math->root || !value || !css_math_is_numeric(math->root)) {
    return false;
  }
  *value = math->root->value;
  if (unit) {
    *unit = math->root->op == GMARK_CSS_MATH_DIMENSION ? math->root->unit : GMARK_CSS_UNIT_NONE;
  }
  if (percent) {
    *percent = math->root->op == GMARK_CSS_MATH_PERCENT;
  }
  return true;
}

double gmark_css_math_clamp(double value, double lo, double hi) {
  if (value != value) {
    value = 0.0;
  }
  if (value < lo) {
    value = lo;
  }
  if (value > hi) {
    value = hi;
  }
  if (value == 0.0) {
    value = 0.0;
  }
  return value;
}

/* ---- resolving ------------------------------------------------------------------- */

typedef struct {
  const mnode * n;
  size_t idx;
  size_t vbase;
} rframe;

GMARK_CSS_Status gmark_css_math_resolve(const GMARK_CSS_Math * math, const GMARK_CSS_Math_Env * env,
    const GMARK_Allocator * allocator, double * value, bool * resolved) {
  if (!math || !math->root || !value || !resolved) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_Allocator alloc = *(allocator ? allocator : gmark_allocator_default());
  rframe * fr = NULL;
  double * vs = NULL;
  double * vl = NULL; /* per value: the low half of the value, an unevaluated sum with vs (css_exact.h): a unit's or a percentage's size, a sum and a product are carried unrounded and rounded once, where something other than those takes them */
  unsigned char * vinv = NULL; /* per value: 1 for the operand of an inverted factor that a product divides by (the value is the operand's, not its reciprocal) */
  size_t nf = 0, capf = 0, nv = 0, capv = 0;
  bool ok = true;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  /* push root */
#define PUSHF(node) \
  do { \
    if (nf == capf) { \
      const size_t c_ = capf ? capf * 2 : 32; \
      rframe * p_ = gmark_allocator_realloc(&alloc, fr, c_ * sizeof *p_); \
      if (!p_) { st = GMARK_CSS_E_OOM; goto out; } \
      fr = p_; capf = c_; \
    } \
    fr[nf].n = (node); fr[nf].idx = 0; fr[nf].vbase = nv; nf++; \
  } while (0)
#define PUSHV(x) \
  do { \
    if (nv == capv) { \
      const size_t c_ = capv ? capv * 2 : 32; \
      double * p_ = gmark_allocator_realloc(&alloc, vs, c_ * sizeof *p_); \
      if (!p_) { st = GMARK_CSS_E_OOM; goto out; } \
      vs = p_; \
      unsigned char * q_ = gmark_allocator_realloc(&alloc, vinv, c_); \
      if (!q_) { st = GMARK_CSS_E_OOM; goto out; } \
      vinv = q_; \
      double * l_ = gmark_allocator_realloc(&alloc, vl, c_ * sizeof *l_); \
      if (!l_) { st = GMARK_CSS_E_OOM; goto out; } \
      vl = l_; capv = c_; \
    } \
    vinv[nv] = 0; \
    vl[nv] = 0.0; \
    vs[nv++] = (x); \
  } while (0)
/* a value that is the unevaluated sum of two doubles */
#define PUSHD(d) \
  do { \
    const css_dd d_ = (d); \
    PUSHV(d_.hi); \
    vl[nv - 1] = d_.lo; \
  } while (0)
  PUSHF(math->root);
  while (nf > 0 && ok) {
    rframe * f = &fr[nf - 1];
    const mnode * n = f->n;
    switch (n->op) {
    case GMARK_CSS_MATH_NUMBER:
      PUSHD(((css_dd){n->value, n->value_lo})); /* a number a fold made keeps its remainder (GMARK_CSS_Math_Node::value_lo) */
      nf--;
      continue;
    case GMARK_CSS_MATH_DIMENSION: {
      double v = n->value;
      const css_dd vd = {n->value, n->value_lo};
      if (!gmark_css_unit_is_absolute(n->unit)) {
        double size, num = 0.0, den = 1.0;
        if (env && env->unit_ratio && env->unit_ratio(env->user, n->unit, &num, &den)) {
          if (css_exact_ok3(v, num, den) && v != 0.0 && num != 0.0) {
            PUSHD(css_dd_div(css_dd_mul_d(vd, num), css_dd_from(den))); /* not rounded until the calculation is */
            nf--;
            continue;
          }
          v = css_exact_mul_div(v, num, den);
        }
        else if (!env || !env->unit_size || !env->unit_size(env->user, n->unit, &size)) {
          ok = false;
          break;
        }
        else {
          v *= size;
        }
      }
      else if (vd.lo != 0.0) {
        PUSHD(vd);
        nf--;
        continue;
      }
      PUSHV(v);
      nf--;
      continue;
    }
    case GMARK_CSS_MATH_PERCENT:
      if (!env || !env->has_percent_basis) {
        ok = false;
        break;
      }
      if (css_exact_ok3(n->value, env->percent_basis, 100.0) && n->value != 0.0 && env->percent_basis != 0.0) {
        /* p / 100 * basis, not rounded until the calculation is; p is the leaf's double and the remainder a fold left (`100% / 9` is not a double) */
        PUSHD(css_dd_div(css_dd_mul_d(((css_dd){n->value, n->value_lo}), env->percent_basis), css_dd_from(100.0)));
      }
      else {
        PUSHV(css_exact_mul_div(n->value, env->percent_basis, 100.0));
      }
      nf--;
      continue;
    case GMARK_CSS_MATH_SYMBOL: {
      double v;
      if (!env || !env->symbol) {
        ok = false;
        break;
      }
      /* the name is NUL-terminated in the arena, whatever its length */
      if (!env->symbol(env->user, n->text.data, &v)) {
        ok = false;
        break;
      }
      PUSHV(v);
      nf--;
      continue;
    }
    case GMARK_CSS_MATH_UNRESOLVED: {
      if (n->anchor) {
        /* the caller is asked once; when it says the function is not resolvable, the fallback (the leaf's one kid) is computed as any operand is and stands for the leaf */
        if (f->idx == 0) {
          double v;
          if (!env || !env->anchor) {
            ok = false;
          }
          else if (env->anchor(env->user, n->anchor, &v)) {
            PUSHV(v);
            nf--;
            continue;
          }
          else if (!n->kid_count) {
            ok = false;
          }
        }
        break;
      }
      /* the tree-counting functions are numbers the element tree answers (unresolved_leaf() writes their text as the lower-case name and `()`) */
      const bool index = n->text.length == 15 && memcmp(n->text.data, "sibling-index()", 15) == 0;
      const bool count = n->text.length == 15 && memcmp(n->text.data, "sibling-count()", 15) == 0;
      double v;
      if (!(index || count) || !env || !env->tree_count || !env->tree_count(env->user, index, &v)) {
        ok = false;
        break;
      }
      PUSHV(v);
      nf--;
      continue;
    }
    default:
      break;
    }
    if (!ok) {
      break;
    }
    if (f->idx < n->kid_count) {
      const mnode * k = n->kids[f->idx++];
      PUSHF(k);
      continue;
    }
    /* all operands are on the value stack from f->vbase */
    const double * a = vs + f->vbase;
    const size_t cnt = nv - f->vbase;
    double r = 0.0, rl = 0.0;
    bool inverted = false;
    switch (n->op) {
    case GMARK_CSS_MATH_SUM: {
      /* the terms are added exactly and the sum rounded once (css_exact.h): a left to right sum rounds after every term */
      bool safe = true;
      for (size_t i = 0; i < cnt && safe; i++) {
        safe = css_dd_safe(a[i]);
      }
      if (safe) {
        css_dd acc = {a[0], vl[f->vbase]};
        for (size_t i = 1; i < cnt; i++) {
          const css_dd t = {a[i], vl[f->vbase + i]};
          acc = css_dd_add(acc, t);
        }
        r = acc.hi;
        rl = acc.lo;
      }
      else {
        r = a[0];
        for (size_t i = 1; i < cnt; i++) {
          r += a[i];
        }
      }
      break;
    }
    case GMARK_CSS_MATH_PRODUCT: {
      /* the factors are multiplied and the divisors divided by exactly, and the product rounded once */
      bool safe = true;
      for (size_t i = 0; i < cnt && safe; i++) {
        safe = css_dd_safe(a[i]) && (!vinv[f->vbase + i] || a[i] != 0.0);
      }
      if (safe) {
        css_dd acc = css_dd_from(1.0);
        for (size_t i = 0; i < cnt; i++) {
          const css_dd t = {a[i], vl[f->vbase + i]};
          acc = vinv[f->vbase + i] ? css_dd_div(acc, t) : css_dd_mul(acc, t);
        }
        r = acc.hi;
        rl = acc.lo;
      }
      else {
        r = vinv[f->vbase] ? 1.0 / a[0] : a[0];
        for (size_t i = 1; i < cnt; i++) {
          if (vinv[f->vbase + i]) {
            r /= a[i];
          }
          else {
            r *= a[i];
          }
        }
      }
      break;
    }
    case GMARK_CSS_MATH_UNRESOLVED: /* an anchor function that was not resolvable: its fallback */
      r = a[0];
      rl = vl[f->vbase];
      break;
    case GMARK_CSS_MATH_NEGATE:
      r = -a[0];
      rl = -vl[f->vbase];
      break;
    case GMARK_CSS_MATH_INVERT:
      if (nf >= 2 && fr[nf - 2].n->op == GMARK_CSS_MATH_PRODUCT) {
        r = a[0];
        rl = vl[f->vbase];
        inverted = true; /* the product divides by it */
      }
      else if (css_dd_safe(a[0]) && a[0] != 0.0) {
        const css_dd q = css_dd_div(css_dd_from(1.0), (css_dd){a[0], vl[f->vbase]});
        r = q.hi;
        rl = q.lo;
      }
      else {
        r = 1.0 / a[0];
      }
      break;
    default: {
      double args[64];
      double * ap = args;
      double * heap = NULL;
      if (cnt > sizeof args / sizeof args[0]) {
        heap = gmark_allocator_malloc(&alloc, cnt * sizeof *heap);
        if (!heap) {
          st = GMARK_CSS_E_OOM;
          goto out;
        }
        ap = heap;
      }
      memcpy(ap, a, cnt * sizeof *ap); /* a function takes its operands rounded: their high halves are the values rounded to a double (css_dd_value()) */
      const bool angle_in = cnt > 0 && css_math_type_category(&n->kids[0]->type) == GMARK_CSS_MATH_CAT_ANGLE;
      if (angle_in && (n->op == GMARK_CSS_MATH_SIN || n->op == GMARK_CSS_MATH_COS || n->op == GMARK_CSS_MATH_TAN)) {
        {
          volatile double scaled = ap[0] * PI_VALUE;
          ap[0] = scaled / 180.0;
        }
      }
      if (n->op == GMARK_CSS_MATH_ROUND && n->round == GMARK_CSS_MATH_ROUND_LINE_WIDTH) {
        ok = false;
      }
      else if (!css_math_apply_ex(n->op, n->round, n->no_clamp, ap, cnt, &r)) {
        ok = false;
      }
      else if (n->op == GMARK_CSS_MATH_ASIN || n->op == GMARK_CSS_MATH_ACOS || n->op == GMARK_CSS_MATH_ATAN ||
               n->op == GMARK_CSS_MATH_ATAN2) {
        r = r * 180.0 / PI_VALUE;
      }
      gmark_allocator_free(&alloc, heap);
      break;
    }
    }
    if (!ok) {
      break;
    }
    nv = f->vbase;
    nf--;
    PUSHV(r);
    vl[nv - 1] = rl;
    vinv[nv - 1] = inverted ? 1 : 0;
  }
  if (ok && nv == 1) {
    *value = vs[0]; /* the high half of an unevaluated sum is the sum rounded to a double */
  }
  else {
    ok = false;
  }
out:
  gmark_allocator_free(&alloc, fr);
  gmark_allocator_free(&alloc, vs);
  gmark_allocator_free(&alloc, vinv);
  gmark_allocator_free(&alloc, vl);
#undef PUSHD
#undef PUSHF
#undef PUSHV
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *resolved = ok;
  return GMARK_CSS_OK;
}

/* ---- anchor() and anchor-size() as values, and the length of a value ------------------------------------------------ */

static bool value_word(const GMARK_CSS_Value * v, const char * const * list, size_t n, size_t * index) {
  for (size_t i = 0; i < n; i++) {
    if (name_is(&v->text, list[i])) {
      *index = i;
      return true;
    }
  }
  return false;
}

/* The arguments of an anchor function that is a value of its own, as the property's grammar matched them: the values in order, in lists, with the comma as a token. */
typedef struct {
  GMARK_CSS_Anchor_Function * out;
  bool comma;
} anchor_read;

static void anchor_value_read(const GMARK_CSS_Value * v, anchor_read * r, unsigned depth) {
  if (depth > 8) {
    return;
  }
  GMARK_CSS_Anchor_Function * a = r->out;
  for (size_t i = 0; i < v->child_count; i++) {
    const GMARK_CSS_Value * c = &v->children[i];
    size_t index = 0;
    if (c->kind == GMARK_CSS_VAL_LIST) {
      anchor_value_read(c, r, depth + 1);
    }
    else if (c->kind == GMARK_CSS_VAL_TOKEN) {
      r->comma = r->comma || (c->text.length == 1 && c->text.data && c->text.data[0] == ',');
    }
    else if (r->comma) {
      a->fallback_value = c;
    }
    else if (c->kind == GMARK_CSS_VAL_DASHED_IDENT) {
      a->name = c->text;
    }
    else if (c->kind == GMARK_CSS_VAL_KEYWORD && !a->is_size && value_word(c, ANCHOR_SIDES, sizeof ANCHOR_SIDES / sizeof *ANCHOR_SIDES, &index)) {
      a->side = (GMARK_CSS_Anchor_Side)(GMARK_CSS_ANCHOR_SIDE_INSIDE + index);
    }
    else if (c->kind == GMARK_CSS_VAL_KEYWORD && a->is_size && value_word(c, ANCHOR_SIZES, sizeof ANCHOR_SIZES / sizeof *ANCHOR_SIZES, &index)) {
      a->size = (GMARK_CSS_Anchor_Size)(GMARK_CSS_ANCHOR_SIZE_WIDTH + index);
    }
    else if (!a->is_size) {
      /* before the comma, what is no name and no keyword is the percentage of the side */
      a->side = GMARK_CSS_ANCHOR_SIDE_PERCENTAGE;
      a->side_calculation = c->math ? c->math->root : NULL;
      a->side_percentage = c->kind == GMARK_CSS_VAL_PERCENTAGE && !c->math ? c->number : c->math && c->math->root->op == GMARK_CSS_MATH_PERCENT ? c->math->root->value : gmath_nan("");
    }
    else {
      a->fallback_value = c; /* `anchor-size(10px)`: with no comma a lone length is the fallback */
    }
  }
}

bool gmark_css_value_anchor(const GMARK_CSS_Value * value, GMARK_CSS_Anchor_Function * out) {
  if (!value || !out) {
    return false;
  }
  if (value->math) {
    if (!value->math->root || !value->math->root->anchor) {
      return false;
    }
    *out = *value->math->root->anchor;
    return true;
  }
  if (value->kind != GMARK_CSS_VAL_FUNCTION || !value->text.data) {
    return false;
  }
  const bool is_size = name_is(&value->text, "anchor-size");
  if (!is_size && !name_is(&value->text, "anchor")) {
    return false;
  }
  memset(out, 0, sizeof *out);
  out->is_size = is_size;
  out->name.data = "";
  anchor_read r = {out, false};
  anchor_value_read(value, &r, 0);
  return true;
}

GMARK_CSS_Status gmark_css_value_resolve_length(const GMARK_CSS_Value * value, const GMARK_CSS_Math_Env * env,
    const GMARK_Allocator * allocator, double * px, bool * resolved) {
  if (!value || !px || !resolved) {
    return GMARK_CSS_E_INVALID;
  }
  /* an anchor function that is not resolvable is its fallback, which may be another: the parser bounds how deep they nest */
  for (;;) {
    if (value->math) {
      double v = 0;
      const GMARK_CSS_Status status = gmark_css_math_resolve(value->math, env, allocator, &v, resolved);
      if (status == GMARK_CSS_OK && *resolved) {
        *px = gmark_css_math_clamp(v, value->range_lo, value->range_hi);
      }
      return status;
    }
    GMARK_CSS_Anchor_Function a;
    if (gmark_css_value_anchor(value, &a)) {
      if (env && env->anchor) {
        double v = 0;
        if (env->anchor(env->user, &a, &v)) {
          *px = v;
          *resolved = true;
          return GMARK_CSS_OK;
        }
        if (a.fallback_value) {
          value = a.fallback_value;
          continue;
        }
      }
      break;
    }
    if (value->kind == GMARK_CSS_VAL_PERCENTAGE) {
      *resolved = env && env->has_percent_basis && gmark_css_percentage_resolve(value, env->percent_basis, px);
      return GMARK_CSS_OK;
    }
    if (value->kind == GMARK_CSS_VAL_DIMENSION && gmark_css_unit_type(value->unit) == GMARK_CSS_UNIT_TYPE_LENGTH) {
      double num = 0, den = 0, size = 0, canonical = 0;
      if (gmark_css_unit_is_absolute(value->unit) && gmark_css_unit_to_canonical(value->unit, value->number, &canonical)) {
        *px = canonical;
      }
      else if (env && env->unit_ratio && env->unit_ratio(env->user, value->unit, &num, &den)) {
        *px = value->number * num / den;
      }
      else if (env && env->unit_size && env->unit_size(env->user, value->unit, &size)) {
        *px = value->number * size;
      }
      else {
        break;
      }
      *resolved = true;
      return GMARK_CSS_OK;
    }
    break;
  }
  *resolved = false;
  return GMARK_CSS_OK;
}

