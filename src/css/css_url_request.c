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
 * What the modifiers of a `url()` ask of the request (css-values-5 #request-url-modifiers): the one reading of `cross-origin()`,
 * `integrity()` and `referrer-policy()`, for the grammar, the font at-rules and a value.
 */

#include <ghoti.io/markup/macros.h>

#include <string.h>

#include "css_internal.h"
#include "css_value_internal.h"

css_url_modifier css_url_modifier_read(const GMARK_CSS_Component_Value * fn, GMARK_CSS_Url_Request * request) {
  static const char * const policies[] = {"no-referrer", "no-referrer-when-downgrade", "same-origin", "origin", "strict-origin",
    "origin-when-cross-origin", "strict-origin-when-cross-origin", "unsafe-url"};
  if (fn->kind != GMARK_CSS_VALUE_FUNCTION) {
    return CSS_URL_MODIFIER_OTHER;
  }
  const bool cross = css_ascii_ieq(&fn->value, "cross-origin");
  const bool integrity = css_ascii_ieq(&fn->value, "integrity");
  const GMARK_CSS_Component_Value * arg = NULL;
  if (!cross && !integrity && !css_ascii_ieq(&fn->value, "referrer-policy")) {
    return CSS_URL_MODIFIER_OTHER;
  }
  for (size_t i = 0; i < fn->child_count; i++) {
    const GMARK_CSS_Component_Value * c = &fn->children[i];
    if (c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_WHITESPACE) {
      continue;
    }
    if (arg) {
      return CSS_URL_MODIFIER_INVALID;
    }
    arg = c;
  }
  /* The working group resolved that a url() has each of them once (w3c/csswg-drafts#12151); the grammar of the text does not say so yet. */
  if (integrity ? request->has_integrity : cross ? request->cross_origin != GMARK_CSS_CROSS_ORIGIN_UNSET : request->referrer_policy != NULL) {
    return CSS_URL_MODIFIER_INVALID;
  }
  if (!arg || arg->kind != GMARK_CSS_VALUE_TOKEN || arg->type != (integrity ? GMARK_CSS_TOKEN_STRING : GMARK_CSS_TOKEN_IDENT)) {
    return CSS_URL_MODIFIER_INVALID;
  }
  if (integrity) {
    request->has_integrity = true;
    request->integrity = arg->value;
    return CSS_URL_MODIFIER_REQUEST;
  }
  if (cross) {
    if (css_ascii_ieq(&arg->value, "anonymous")) {
      request->cross_origin = GMARK_CSS_CROSS_ORIGIN_ANONYMOUS;
      return CSS_URL_MODIFIER_REQUEST;
    }
    if (css_ascii_ieq(&arg->value, "use-credentials")) {
      request->cross_origin = GMARK_CSS_CROSS_ORIGIN_USE_CREDENTIALS;
      return CSS_URL_MODIFIER_REQUEST;
    }
    return CSS_URL_MODIFIER_INVALID;
  }
  for (size_t i = 0; i < sizeof policies / sizeof policies[0]; i++) {
    if (css_ascii_ieq(&arg->value, policies[i])) {
      request->referrer_policy = policies[i];
      return CSS_URL_MODIFIER_REQUEST;
    }
  }
  return CSS_URL_MODIFIER_INVALID;
}

GMARK_CSS_Status gmark_css_url_request_from_value(const GMARK_CSS_Value * url, GMARK_CSS_Url_Request ** out) {
  GMARK_CSS_Url_Request * result = NULL;
  if (!out) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  if (!url || url->kind != GMARK_CSS_VAL_URL) {
    return GMARK_CSS_E_INVALID;
  }
  for (size_t i = 0; i < url->child_count; i++) {
    /* A modifier is kept as its serialization. */
    const GMARK_CSS_String * text = &url->children[i].text;
    GMARK_CSS_Url_Request one;
    GMARK_CSS_Tree * tree = NULL;
    GMARK_CSS_Status st;
    if (!text->length) {
      continue;
    }
    if ((st = gmark_css_parse_component_value(text->data, text->length, NULL, &tree, NULL)) != GMARK_CSS_OK) {
      gmark_css_url_request_free(result);
      return st;
    }
    memset(&one, 0, sizeof one);
    if (tree && tree->value_count == 1 && css_url_modifier_read(&tree->values[0], &one) == CSS_URL_MODIFIER_REQUEST) {
      /* One block: the struct and the string behind it. */
      const GMARK_CSS_String keep = one.has_integrity ? one.integrity : result ? result->integrity : (GMARK_CSS_String){NULL, 0};
      GMARK_CSS_Url_Request * grown = gmark_allocator_malloc(NULL, sizeof *grown + keep.length + 1);
      if (!grown) {
        gmark_css_tree_free(tree);
        gmark_css_url_request_free(result);
        return GMARK_CSS_E_OOM;
      }
      if (result) {
        *grown = *result;
      }
      else {
        memset(grown, 0, sizeof *grown);
      }
      if (one.cross_origin) {
        grown->cross_origin = one.cross_origin;
      }
      if (one.referrer_policy) {
        grown->referrer_policy = one.referrer_policy;
      }
      grown->has_integrity |= one.has_integrity;
      if (grown->has_integrity) {
        char * bytes = (char *)(grown + 1);
        if (keep.length) {
          memcpy(bytes, keep.data, keep.length);
        }
        bytes[keep.length] = '\0';
        grown->integrity.data = bytes;
        grown->integrity.length = keep.length;
      }
      gmark_css_url_request_free(result);
      result = grown;
    }
    gmark_css_tree_free(tree);
  }
  *out = result;
  return GMARK_CSS_OK;
}

void gmark_css_url_request_free(GMARK_CSS_Url_Request * request) {
  gmark_allocator_free(NULL, request);
}
