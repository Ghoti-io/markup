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
 * Transform functions (CSS Transforms 1 and 2).
 *
 * Reference: CSS Transforms Module Level 1 (retrieved 2026-10-22) and Level 2, Editor's Draft of 30 November 2025.
 *
 * The grammars are the drafts' own (Value Definition Syntax), retrieved 2026-10-22; where the
 * served draft differs from an older text the served one is followed and the difference is noted
 * beside the entry.
 * **Implicitly omitted commas are written out.** Values 4, 2.2 omits a comma from the match when the terms around it are omitted
 * (`translate(1px)` for `translate( <length-percentage> , <length-percentage>? )`). The engine keeps a literal comma that separates a
 * possibly empty term as a token, so the grammars here say it with a group (`translate( <length-percentage> [ , <length-percentage> ]? )`),
 * which matches the same inputs.
 *
 * They are matched by the Value Definition Syntax engine; nothing here is code.
 */

#include "css_function_internal.h"

static const css_fn_type TYPES[] = {
  /* Transforms 1, 3 */
  {"transform-list", GMARK_CSS_REF_TYPE,
      "<transform-function>+"},
  /* Transforms 1 and 2: every 2D and 3D function and perspective() */
  {"transform-function", GMARK_CSS_REF_TYPE,
      "<matrix()> | <translate()> | <translateX()> | <translateY()> | <translateZ()> | <translate3d()> | <scale()> | <scaleX()> | <scaleY()> | <scaleZ()> | <scale3d()> | <rotate()> | <rotateX()> | <rotateY()> | <rotateZ()> | <rotate3d()> | <skew()> | <skewX()> | <skewY()> | <matrix3d()> | <perspective()>"},
  {"matrix()", GMARK_CSS_REF_TYPE,
      "matrix( <number>#{6} )"},
  {"translate()", GMARK_CSS_REF_TYPE,
      "translate( <length-percentage> [ , <length-percentage> ]? )"},
  {"translateX()", GMARK_CSS_REF_TYPE,
      "translateX( <length-percentage> )"},
  {"translateY()", GMARK_CSS_REF_TYPE,
      "translateY( <length-percentage> )"},
  {"translateZ()", GMARK_CSS_REF_TYPE,
      "translateZ( <length> )"},
  {"translate3d()", GMARK_CSS_REF_TYPE,
      "translate3d( <length-percentage> , <length-percentage> , <length> )"},
  /* Transforms 2 (percentages are the newer text) */
  {"scale()", GMARK_CSS_REF_TYPE,
      "scale( [ <number> | <percentage> ]#{1,2} )"},
  {"scaleX()", GMARK_CSS_REF_TYPE,
      "scaleX( [ <number> | <percentage> ] )"},
  {"scaleY()", GMARK_CSS_REF_TYPE,
      "scaleY( [ <number> | <percentage> ] )"},
  {"scaleZ()", GMARK_CSS_REF_TYPE,
      "scaleZ( [ <number> | <percentage> ] )"},
  {"scale3d()", GMARK_CSS_REF_TYPE,
      "scale3d( [ <number> | <percentage> ]#{3} )"},
  {"rotate()", GMARK_CSS_REF_TYPE,
      "rotate( [ <angle> | <zero> ] )"},
  {"rotateX()", GMARK_CSS_REF_TYPE,
      "rotateX( [ <angle> | <zero> ] )"},
  {"rotateY()", GMARK_CSS_REF_TYPE,
      "rotateY( [ <angle> | <zero> ] )"},
  {"rotateZ()", GMARK_CSS_REF_TYPE,
      "rotateZ( [ <angle> | <zero> ] )"},
  {"rotate3d()", GMARK_CSS_REF_TYPE,
      "rotate3d( <number> , <number> , <number> , [ <angle> | <zero> ] )"},
  {"skew()", GMARK_CSS_REF_TYPE,
      "skew( [ <angle> | <zero> ] [ , [ <angle> | <zero> ] ]? )"},
  {"skewX()", GMARK_CSS_REF_TYPE,
      "skewX( [ <angle> | <zero> ] )"},
  {"skewY()", GMARK_CSS_REF_TYPE,
      "skewY( [ <angle> | <zero> ] )"},
  {"matrix3d()", GMARK_CSS_REF_TYPE,
      "matrix3d( <number>#{16} )"},
  {"perspective()", GMARK_CSS_REF_TYPE,
      "perspective( [ <length [0,∞]> | none ] )"},
};

const css_fn_type * css_transform_types(size_t * count) {
  *count = sizeof TYPES / sizeof TYPES[0];
  return TYPES;
}

/* ---- the typed view -------------------------------------------------------------------- */

#include <string.h>

static const struct { const char * lower; const char * name; GMARK_CSS_Transform_Op op; bool angle_args; } OPS[] = {
  {"matrix", "matrix", GMARK_CSS_TRANSFORM_MATRIX, false}, {"translate", "translate", GMARK_CSS_TRANSFORM_TRANSLATE, false},
  {"translatex", "translateX", GMARK_CSS_TRANSFORM_TRANSLATE_X, false}, {"translatey", "translateY", GMARK_CSS_TRANSFORM_TRANSLATE_Y, false},
  {"translatez", "translateZ", GMARK_CSS_TRANSFORM_TRANSLATE_Z, false}, {"translate3d", "translate3d", GMARK_CSS_TRANSFORM_TRANSLATE_3D, false},
  {"scale", "scale", GMARK_CSS_TRANSFORM_SCALE, false}, {"scalex", "scaleX", GMARK_CSS_TRANSFORM_SCALE_X, false},
  {"scaley", "scaleY", GMARK_CSS_TRANSFORM_SCALE_Y, false}, {"scalez", "scaleZ", GMARK_CSS_TRANSFORM_SCALE_Z, false},
  {"scale3d", "scale3d", GMARK_CSS_TRANSFORM_SCALE_3D, false}, {"rotate", "rotate", GMARK_CSS_TRANSFORM_ROTATE, true},
  {"rotatex", "rotateX", GMARK_CSS_TRANSFORM_ROTATE_X, true}, {"rotatey", "rotateY", GMARK_CSS_TRANSFORM_ROTATE_Y, true},
  {"rotatez", "rotateZ", GMARK_CSS_TRANSFORM_ROTATE_Z, true}, {"rotate3d", "rotate3d", GMARK_CSS_TRANSFORM_ROTATE_3D, true},
  {"skew", "skew", GMARK_CSS_TRANSFORM_SKEW, true}, {"skewx", "skewX", GMARK_CSS_TRANSFORM_SKEW_X, true},
  {"skewy", "skewY", GMARK_CSS_TRANSFORM_SKEW_Y, true}, {"matrix3d", "matrix3d", GMARK_CSS_TRANSFORM_MATRIX_3D, false},
  {"perspective", "perspective", GMARK_CSS_TRANSFORM_PERSPECTIVE, false},
};

const char * gmark_css_transform_op_name(GMARK_CSS_Transform_Op op) {
  for (size_t i = 0; i < sizeof OPS / sizeof OPS[0]; i++) {
    if (OPS[i].op == op) {
      return OPS[i].name;
    }
  }
  return NULL;
}

GMARK_CSS_Status gmark_css_transform_function_from_value(const GMARK_CSS_Value * value, const GMARK_Allocator * allocator, bool * valid,
    GMARK_CSS_Transform_Function * out) {
  if (!value || !valid || !out) {
    return GMARK_CSS_E_INVALID;
  }
  *valid = false;
  memset(out, 0, sizeof *out);
  if (value->kind != GMARK_CSS_VAL_FUNCTION || value->math) {
    return GMARK_CSS_OK;
  }
  size_t k = 0;
  for (; k < sizeof OPS / sizeof OPS[0]; k++) {
    if (css_fn_name_is(&value->text, OPS[k].lower)) {
      break;
    }
  }
  if (k == sizeof OPS / sizeof OPS[0]) {
    return GMARK_CSS_OK;
  }
  const GMARK_Allocator * a = allocator ? allocator : gmark_allocator_default();
  css_leafvec lv;
  if (!css_fn_leaves(a, value, &lv)) {
    return GMARK_CSS_E_OOM;
  }
  out->op = OPS[k].op;
  bool ok = true;
  for (size_t i = 0; i < lv.n && ok; i++) {
    const GMARK_CSS_Value * v = lv.v[i];
    if (!v) {
      continue;
    }
    if (out->arg_count >= 16) {
      ok = false;
      break;
    }
    GMARK_CSS_Transform_Arg * arg = &out->args[out->arg_count++];
    double x = 0.0;
    GMARK_CSS_Unit unit = GMARK_CSS_UNIT_NONE;
    const int kind = css_fn_leaf_number(v, &x, &unit);
    arg->source = v;
    arg->value = x;
    if (v->kind == GMARK_CSS_VAL_KEYWORD && css_fn_name_is(&v->text, "none")) {
      arg->kind = GMARK_CSS_TARG_NONE;
      arg->value = 0.0;
    }
    else if (kind == 0) {
      /* the unitless zero of an angle slot (`rotate(0)`) is the angle 0 */
      arg->kind = (OPS[k].angle_args && v->kind == GMARK_CSS_VAL_ZERO) ? GMARK_CSS_TARG_ANGLE : GMARK_CSS_TARG_NUMBER;
    }
    else if (kind == 1) {
      arg->kind = GMARK_CSS_TARG_PERCENT;
    }
    else if (kind == 2) {
      /* a length: in the unit it was written in, or the unit the leaf of a calculation has (a relative unit stays relative) */
      arg->kind = GMARK_CSS_TARG_LENGTH;
      arg->unit = unit != GMARK_CSS_UNIT_NONE ? unit : (v->kind == GMARK_CSS_VAL_ZERO ? GMARK_CSS_UNIT_PX : GMARK_CSS_UNIT_PX);
    }
    else if (kind == 3) {
      arg->kind = GMARK_CSS_TARG_ANGLE;
    }
    else if (v->kind == GMARK_CSS_VAL_FUNCTION && v->math) {
      /* a calculation that is not one value (it needs an environment): the caller resolves `source` */
      arg->kind = GMARK_CSS_TARG_MATH;
      arg->value = 0.0;
    }
    else {
      ok = false; /* not a thing a transform function takes */
    }
  }
  css_fn_leaves_free(a, &lv);
  if (!ok) {
    memset(out, 0, sizeof *out);
    return GMARK_CSS_OK;
  }
  *valid = true;
  return GMARK_CSS_OK;
}
