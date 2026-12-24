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
 * The leaves of a `@supports` condition (CSS Conditional 3 and 5): a declaration, `selector()`, `font-tech()`, `font-format()`, `at-rule()`, `named-feature()` and `env()`.
 * A declaration is supported when the registry knows the property and the value is valid for it by the parser the cascade uses, with quirks off.
 */

#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_property.h>

#include <string.h>

#include "css_condition_internal.h"

/// The at-rules this library implements (the ledger's applies or typed column), lower case. `@charset` is not among them: Syntax 3, 3.2 makes it an encoding
/// declaration the decoder reads, not a rule that is parsed (it is not in the CSSOM), and both browsers answer false.
static const char * const implemented_at_rules[] = {"media", "supports", "container", "when", "else", "starting-style", "custom-media", "import", "namespace", "layer",
    "scope", "property", "font-face", "font-feature-values", "font-palette-values", "color-profile", "counter-style", "page", "keyframes", "-webkit-keyframes",
    "view-transition", "position-try",
    /* the margin rules of @page */
    "top-left-corner", "top-left", "top-center", "top-right", "top-right-corner", "bottom-left-corner", "bottom-left", "bottom-center", "bottom-right", "bottom-right-corner",
    "left-top", "left-middle", "left-bottom", "right-top", "right-middle", "right-bottom",
    /* the footnote area of @page (css-gcpm-3) */
    "footnote"};

static bool at_rule_implemented(const char * name, size_t length) {
  for (size_t i = 0; i < sizeof implemented_at_rules / sizeof implemented_at_rules[0]; i++) {
    if (strlen(implemented_at_rules[i]) == length && memcmp(implemented_at_rules[i], name, length) == 0) {
      return true;
    }
  }
  return false;
}

/// Whether a selector list holds a forgiving list that is empty, skipped an empty entry (`:is(a,)`) or kept an entry it could not read: `selector()` is not supported then, whatever the list would do
/// in a style rule (the web-platform-tests: `selector(:is(:foo))` and `selector(:is())` are false).
static bool has_forgiven(const GMARK_CSS_Selector_List * root, const GMARK_Allocator * a, bool * oom) {
  size_t cap = 16, sp = 0;
  const GMARK_CSS_Selector_List ** stack = gmark_allocator_malloc(a, cap * sizeof *stack);
  if (!stack) {
    *oom = true;
    return false;
  }
  bool found = false;
  stack[sp++] = root;
  while (sp && !found) {
    const GMARK_CSS_Selector_List * l = stack[--sp];
    if (l->mode == GMARK_CSS_SELECTOR_FORGIVING_LIST && (l->count == 0 || l->had_empty_entry)) {
      found = true;
      break;
    }
    for (size_t i = 0; i < l->count && !found; i++) {
      const GMARK_CSS_Complex * cx = &l->complex[i];
      if (cx->raw.data) {
        found = true;
        break;
      }
      for (size_t j = 0; j < cx->compound_count && !found; j++) {
        for (size_t k = 0; k < cx->compounds[j].simple_count; k++) {
          const GMARK_CSS_Simple * sm = &cx->compounds[j].simples[k];
          if (!sm->list) {
            continue;
          }
          if (sp == cap) {
            const GMARK_CSS_Selector_List ** ns = gmark_allocator_realloc(a, stack, cap * 2 * sizeof *stack);
            if (!ns) {
              *oom = true;
              found = true;
              break;
            }
            stack = ns;
            cap *= 2;
          }
          stack[sp++] = sm->list;
        }
      }
    }
  }
  gmark_allocator_free(a, stack);
  return found;
}

static GMARK_CSS_Tristate tri_of(bool b) {
  return b ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE;
}

/// Whether `name: value` is supported. *status is set on a failure. A custom property is supported with any value that is a `<declaration-value>` (the empty one
/// included): the registry's pending grammar says so, with no top-level `;` or `!`, no unmatched `)` `]` `}`, no bad string or bad url, and every `var()` valid.
static bool decl_supported(const GMARK_CSS_Conditions * c, const char * name, size_t nl, const char * value, size_t vl, GMARK_CSS_Status * status, const char ** detail) {
  if (!c->registry) {
    *status = GMARK_CSS_E_UNSUPPORTED;
    *detail = "registry";
    return false;
  }
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &c->alloc;
  po.quirks = false; /* quirks never apply to @supports */
  GMARK_CSS_Property_Value pv;
  GMARK_CSS_Status st = gmark_css_parse_property_text(c->registry, name, nl, value, vl, &po, &pv);
  if (st == GMARK_CSS_E_UNSUPPORTED) {
    gmark_css_property_value_free(&pv);
    return false; /* a property with no usable grammar is not supported */
  }
  if (st != GMARK_CSS_OK) {
    *status = st;
    gmark_css_property_value_free(&pv);
    return false;
  }
  bool ok = pv.outcome == GMARK_CSS_PROP_RESULT_VALID || pv.outcome == GMARK_CSS_PROP_RESULT_PENDING || pv.outcome == GMARK_CSS_PROP_RESULT_WIDE;
  const bool custom = nl >= 2 && name[0] == '-' && name[1] == '-';
  if (ok && !custom && c->policy.property_supported) {
    ok = c->policy.property_supported(c->policy.user, pv.property ? pv.property : pv.named);
  }
  gmark_css_property_value_free(&pv);
  return ok;
}

GMARK_CSS_Tristate css_supports_eval_leaf(const GMARK_CSS_Conditions * c, const mq_node * n, GMARK_CSS_Status * status, const char ** detail) {
  switch ((mq_node_kind)n->kind) {
  case MQN_DECL: {
    bool ok = decl_supported(c, n->text, n->text_length, n->value ? n->value : "", n->value_length, status, detail);
    return tri_of(ok);
  }
  case MQN_SELECTOR: {
    if (!n->sel) {
      return GMARK_CSS_TRI_FALSE; /* not a selector: false, not unknown */
    }
    bool oom = false;
    bool forgiven = has_forgiven(n->sel, &c->alloc, &oom);
    if (oom) {
      *status = GMARK_CSS_E_OOM;
      return GMARK_CSS_TRI_UNKNOWN;
    }
    if (forgiven) {
      return GMARK_CSS_TRI_FALSE;
    }
    if (n->sel->unmatchable) {
      return GMARK_CSS_TRI_FALSE; /* a selector this library parses and can never match (`:nth-col()`) is not one it supports */
    }
    if (!c->iface) {
      return GMARK_CSS_TRI_TRUE;
    }
    GMARK_CSS_Status st = gmark_css_selector_check_interface(c->iface, n->sel, NULL);
    return tri_of(st == GMARK_CSS_OK);
  }
  case MQN_FONT_TECH:
    return tri_of((c->policy.font_tech & n->bits) != 0);
  case MQN_FONT_FORMAT:
    return tri_of(n->bits != 0 && (c->policy.font_format & n->bits) != 0);
  case MQN_AT_RULE: {
    bool ok = at_rule_implemented(n->text, n->text_length);
    if (ok && c->policy.at_rule_supported) {
      GMARK_CSS_String s = {n->text, n->text_length};
      ok = c->policy.at_rule_supported(c->policy.user, &s);
    }
    return tri_of(ok);
  }
  case MQN_NAMED: {
    GMARK_CSS_String s = {n->text, n->text_length};
    return tri_of(c->policy.named_feature && c->policy.named_feature(c->policy.user, &s));
  }
  case MQN_ENV: {
    GMARK_CSS_String s = {n->text, n->text_length};
    return tri_of(c->policy.env_variable && c->policy.env_variable(c->policy.user, &s));
  }
  default:
    return GMARK_CSS_TRI_UNKNOWN;
  }
}

GMARK_CSS_Status gmark_css_conditions_supports(const GMARK_CSS_Conditions * c, const char * property, const char * value, bool * result) {
  if (!c || !property || !value || !result) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status status = GMARK_CSS_OK;
  const char * detail = NULL;
  bool ok = decl_supported(c, property, strlen(property), value, strlen(value), &status, &detail);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  *result = ok;
  return GMARK_CSS_OK;
}

/* ---- the memo of the declarations of one evaluation ----------------------------------------------------------------------------------------------------- */

static uint64_t decl_hash(const char * name, size_t nl, const char * value, size_t vl) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < nl; i++) {
    h = (h ^ (unsigned char)name[i]) * 1099511628211ull;
  }
  h = (h ^ 0xffu) * 1099511628211ull;
  for (size_t i = 0; i < vl; i++) {
    h = (h ^ (unsigned char)value[i]) * 1099511628211ull;
  }
  return h | 1u;
}

static bool decl_equal(const cq_decl_entry * e, const char * name, size_t nl, const char * value, size_t vl) {
  return e->key_len == nl + 1 + vl && memcmp(e->key, name, nl) == 0 && memcmp(e->key + nl + 1, value, vl) == 0;
}

bool css_decl_memo_get(const struct GMARK_CSS_Condition_Call_Internal * ci, const char * name, size_t nl, const char * value, size_t vl, bool * result) {
  if (!ci->decls_cap) {
    return false;
  }
  const uint64_t h = decl_hash(name, nl, value, vl);
  for (size_t j = h & (ci->decls_cap - 1);; j = (j + 1) & (ci->decls_cap - 1)) {
    const cq_decl_entry * e = &ci->decls[j];
    if (!e->key) {
      return false;
    }
    if (e->hash == h && decl_equal(e, name, nl, value, vl)) {
      *result = e->result != 0;
      return true;
    }
  }
}

GMARK_CSS_Status css_decl_memo_put(struct GMARK_CSS_Condition_Call_Internal * ci, const char * name, size_t nl, const char * value, size_t vl, bool result) {
  if ((ci->decls_used + 1) * 2 > ci->decls_cap) {
    const size_t ncap = ci->decls_cap ? ci->decls_cap * 2 : 64;
    cq_decl_entry * n = gmark_allocator_calloc(&ci->alloc, ncap, sizeof *n);
    if (!n) {
      return GMARK_CSS_E_OOM;
    }
    for (size_t i = 0; i < ci->decls_cap; i++) {
      if (ci->decls[i].key) {
        size_t j = ci->decls[i].hash & (ncap - 1);
        while (n[j].key) {
          j = (j + 1) & (ncap - 1);
        }
        n[j] = ci->decls[i];
      }
    }
    gmark_allocator_free(&ci->alloc, ci->decls);
    ci->decls = n;
    ci->decls_cap = ncap;
  }
  char * key = gmark_allocator_malloc(&ci->alloc, nl + 1 + vl + 1);
  if (!key) {
    return GMARK_CSS_E_OOM;
  }
  memcpy(key, name, nl);
  key[nl] = '\0';
  if (vl) {
    memcpy(key + nl + 1, value, vl);
  }
  key[nl + 1 + vl] = '\0';
  const uint64_t h = decl_hash(name, nl, value, vl);
  size_t j = h & (ci->decls_cap - 1);
  while (ci->decls[j].key) {
    j = (j + 1) & (ci->decls_cap - 1);
  }
  ci->decls[j] = (cq_decl_entry){h, key, nl + 1 + vl, result ? 1u : 0u};
  ci->decls_used++;
  return GMARK_CSS_OK;
}

void css_decl_memo_clear(struct GMARK_CSS_Condition_Call_Internal * ci) {
  for (size_t i = 0; i < ci->decls_cap; i++) {
    gmark_allocator_free(&ci->alloc, ci->decls[i].key);
    ci->decls[i].key = NULL;
  }
  ci->decls_used = 0;
}

void css_decl_memo_free(struct GMARK_CSS_Condition_Call_Internal * ci) {
  css_decl_memo_clear(ci);
  gmark_allocator_free(&ci->alloc, ci->decls);
  ci->decls = NULL;
  ci->decls_cap = 0;
}
