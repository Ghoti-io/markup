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
 * CSSFontFeatureValuesMap (CSS Fonts 4, 12.2): the seven value maps of a `@font-feature-values` rule. A map is not an object here: it is a view of the rule, read from the rule's typed
 * model every time (so two "retrieved maps" are the same data by construction, and a map of another rule is not affected), and an edit rewrites the rule as a whole with the
 * machinery of the attribute setters. The blocks of one type are written back as one block holding only the last-defined value of each name, which is how the specification
 * says the rule serializes (13.2); the place of a name that is set again is the place it had.
 */

#include <string.h>

#include "css_internal.h"
#include "cssom_typed.h"

static const char * const type_names[GMARK_CSS_FEATURE_TYPE_COUNT] = {"stylistic", "historical-forms", "styleset", "character-variant", "swash", "ornaments", "annotation"};
static const char * const idl_names[GMARK_CSS_FEATURE_TYPE_COUNT] = {"stylistic", "historicalForms", "styleset", "characterVariant", "swash", "ornaments", "annotation"};

/// The most values a name of the type may have ("multi-valued feature value definitions"): one, except two for `character-variant` and no limit for `styleset`.
static size_t most_values(GMARK_CSS_Feature_Type type) {
  return type == GMARK_CSS_FEATURE_STYLESET ? (size_t)-1 : type == GMARK_CSS_FEATURE_CHARACTER_VARIANT ? 2 : 1;
}

bool gmark_cssom_feature_map_type(const char * name, size_t length, GMARK_CSS_Feature_Type * type) {
  if (!name) {
    return false;
  }
  for (int t = 0; t < GMARK_CSS_FEATURE_TYPE_COUNT; t++) {
    if (strlen(idl_names[t]) == length && memcmp(idl_names[t], name, length) == 0) {
      if (type) {
        *type = (GMARK_CSS_Feature_Type)t;
      }
      return true;
    }
  }
  return false;
}

/// One entry of a map as the rule reads now: a name and its integers, with the storage they point into.
typedef struct {
  const char * name;
  size_t name_length;
  const uint32_t * values;
  size_t value_count;
} entry;

typedef struct {
  GMARK_CSS_Atrule * atrule;
  GMARK_CSS_Feature_Values * model;
  entry * entries[GMARK_CSS_FEATURE_TYPE_COUNT];   /* deduplicated: a later name replaces the earlier in its place */
  size_t counts[GMARK_CSS_FEATURE_TYPE_COUNT];
  css_core * core;
} map_view;

static void view_release(map_view * v) {
  for (int t = 0; t < GMARK_CSS_FEATURE_TYPE_COUNT; t++) {
    gmark_allocator_free(&v->core->alloc, v->entries[t]);
    v->entries[t] = NULL;
  }
  gmark_css_feature_values_free(v->model);
  gmark_css_atrule_free(v->atrule);
  v->model = NULL;
  v->atrule = NULL;
}

static GMARK_CSS_Status view_of(css_rule * rule, map_view * v) {
  memset(v, 0, sizeof *v);
  v->core = rule->obj.core;
  GMARK_CSS_Status st = css_rule_typed(v->core, rule, false, &v->atrule);
  if (st == GMARK_CSS_OK && (!v->atrule || gmark_css_feature_values_from_atrule(v->atrule, &v->model) != GMARK_CSS_OK)) {
    st = GMARK_CSS_E_OOM;
  }
  for (int t = 0; st == GMARK_CSS_OK && t < GMARK_CSS_FEATURE_TYPE_COUNT; t++) {
    const size_t n = v->model->value_count[t];
    if (!n) {
      continue;
    }
    entry * list = gmark_allocator_calloc(&v->core->alloc, n, sizeof *list);
    if (!list) {
      st = GMARK_CSS_E_OOM;
      break;
    }
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
      const GMARK_CSS_Feature_Value * f = &v->model->values[t][i];
      size_t at = m;
      for (size_t j = 0; j < m; j++) {
        if (list[j].name_length == f->name.length && memcmp(list[j].name, f->name.data, f->name.length) == 0) {
          at = j;
          break;
        }
      }
      list[at].name = f->name.data;
      list[at].name_length = f->name.length;
      list[at].values = f->values;
      list[at].value_count = f->value_count;
      if (at == m) {
        m++;
      }
    }
    v->entries[t] = list;
    v->counts[t] = m;
  }
  if (st != GMARK_CSS_OK) {
    view_release(v);
  }
  return st;
}

static GMARK_CSS_Status enter(GMARK_CSSOM_Rule * rule, GMARK_CSS_Feature_Type type, GMARK_CSSOM_Outcome * outcome, bool writing) {
  if (!rule || (unsigned)type >= (unsigned)GMARK_CSS_FEATURE_TYPE_COUNT) {
    return GMARK_CSS_E_INVALID;
  }
  if (rule->kind != GMARK_CSSOM_RULE_FONT_FEATURE_VALUES) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  if (writing) {
    css_outcome_reset(outcome, rule->obj.core);
    return css_cssom_enter(rule->obj.core);
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_feature_map_size(GMARK_CSSOM_Rule * rule, GMARK_CSS_Feature_Type type, size_t * size) {
  GMARK_CSS_Status st = enter(rule, type, NULL, false);
  if (st != GMARK_CSS_OK || !size) {
    return st != GMARK_CSS_OK ? st : GMARK_CSS_E_INVALID;
  }
  map_view v;
  st = view_of(rule, &v);
  if (st == GMARK_CSS_OK) {
    *size = v.counts[type];
    view_release(&v);
  }
  return st;
}

/// Copy an entry into one block the caller frees with gmark_cssom_buffer_free(): the integers first (aligned), then the name.
static GMARK_CSS_Status give(css_core * core, const entry * e, GMARK_CSSOM_Feature_Entry * out) {
  const size_t vbytes = e->value_count * sizeof(uint32_t);
  char * block = gmark_allocator_malloc(&core->alloc, (vbytes + e->name_length + 1) ? vbytes + e->name_length + 1 : 1);
  if (!block) {
    return GMARK_CSS_E_OOM;
  }
  if (vbytes) {
    memcpy(block, e->values, vbytes);
  }
  memcpy(block + vbytes, e->name, e->name_length);
  block[vbytes + e->name_length] = '\0';
  out->values = (const uint32_t *)(const void *)block;
  out->value_count = e->value_count;
  out->name = block + vbytes;
  out->name_length = e->name_length;
  out->block = block;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_feature_map_at(GMARK_CSSOM_Rule * rule, GMARK_CSS_Feature_Type type, size_t index, GMARK_CSSOM_Feature_Entry * out) {
  GMARK_CSS_Status st = enter(rule, type, NULL, false);
  if (st != GMARK_CSS_OK || !out) {
    return st != GMARK_CSS_OK ? st : GMARK_CSS_E_INVALID;
  }
  memset(out, 0, sizeof *out);
  map_view v;
  st = view_of(rule, &v);
  if (st == GMARK_CSS_OK) {
    st = index < v.counts[type] ? give(v.core, &v.entries[type][index], out) : GMARK_CSS_E_INDEX_SIZE;
    view_release(&v);
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_feature_map_get(GMARK_CSSOM_Rule * rule, GMARK_CSS_Feature_Type type, const char * name, size_t name_length, GMARK_CSSOM_Feature_Entry * out, bool * found) {
  GMARK_CSS_Status st = enter(rule, type, NULL, false);
  if (st != GMARK_CSS_OK || !out || !found || (!name && name_length)) {
    return st != GMARK_CSS_OK ? st : GMARK_CSS_E_INVALID;
  }
  memset(out, 0, sizeof *out);
  *found = false;
  map_view v;
  st = view_of(rule, &v);
  if (st == GMARK_CSS_OK) {
    for (size_t i = 0; st == GMARK_CSS_OK && i < v.counts[type]; i++) {
      const entry * e = &v.entries[type][i];
      if (e->name_length == name_length && (!name_length || memcmp(e->name, name, name_length) == 0)) {
        st = give(v.core, e, out);
        *found = st == GMARK_CSS_OK;
        break;
      }
    }
    view_release(&v);
  }
  return st;
}

/* ---- writing ---------------------------------------------------------------------------------------------------------------------------------- */

static GMARK_Tree_Status name_write(void * user, const char * bytes, size_t n) {
  return tb_put((tbuf *)user, bytes, n) ? GMARK_TREE_OK : GMARK_TREE_E_OOM;
}

/// The edit being made while the body is written: `type`'s `name` gets `values` (set), is dropped (`drop`), or the whole map is dropped (`clear`).
typedef struct {
  GMARK_CSS_Feature_Type type;
  const char * name;
  size_t name_length;
  const uint32_t * values;
  size_t value_count;
  bool set;
  bool drop;
  bool clear;
} edit;

static GMARK_CSS_Status write_value_list(tbuf * out, const uint32_t * values, size_t n) {
  for (size_t i = 0; i < n; i++) {
    char digits[16];
    int len = 0;
    uint32_t x = values[i];
    do {
      digits[len++] = (char)('0' + x % 10);
      x /= 10;
    } while (x);
    if (i && !tb_puts(out, " ")) {
      return GMARK_CSS_E_OOM;
    }
    while (len--) {
      if (!tb_put(out, &digits[len], 1)) {
        return GMARK_CSS_E_OOM;
      }
    }
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status write_name(tbuf * out, const char * name, size_t length) {
  GMARK_Tree_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = out;
  sink.write = name_write;
  return css_serialize_identifier_text(name, length, false, &sink);
}

static GMARK_CSS_Status write_block(tbuf * out, map_view * v, int t, const edit * e) {
  /* the entries of the type as the edit leaves them, in order */
  tbuf body;
  tb_init(&body, &v->core->alloc);
  GMARK_CSS_Status st = GMARK_CSS_OK;
  size_t written = 0;
  bool placed = false;
  const bool mine = e && (int)e->type == t;
  for (size_t i = 0; st == GMARK_CSS_OK && i < v->counts[t] && !(mine && e->clear); i++) {
    const entry * en = &v->entries[t][i];
    const bool same = mine && en->name_length == e->name_length && (!e->name_length || memcmp(en->name, e->name, e->name_length) == 0);
    if (same && e->drop) {
      continue;
    }
    st = write_name(&body, en->name, en->name_length);
    if (st == GMARK_CSS_OK && (!tb_puts(&body, ": "))) {
      st = GMARK_CSS_E_OOM;
    }
    if (st == GMARK_CSS_OK) {
      st = same && e->set ? write_value_list(&body, e->values, e->value_count) : write_value_list(&body, en->values, en->value_count);
    }
    if (st == GMARK_CSS_OK && !tb_puts(&body, "; ")) {
      st = GMARK_CSS_E_OOM;
    }
    placed = placed || same;
    written++;
  }
  if (st == GMARK_CSS_OK && mine && e->set && !placed) {
    st = write_name(&body, e->name, e->name_length);
    if (st == GMARK_CSS_OK && !tb_puts(&body, ": ")) {
      st = GMARK_CSS_E_OOM;
    }
    if (st == GMARK_CSS_OK) {
      st = write_value_list(&body, e->values, e->value_count);
    }
    if (st == GMARK_CSS_OK && !tb_puts(&body, "; ")) {
      st = GMARK_CSS_E_OOM;
    }
    written++;
  }
  if (st == GMARK_CSS_OK && written && (!tb_puts(out, "@") || !tb_puts(out, type_names[t]) || !tb_puts(out, " { ") || !tb_put(out, body.data, body.len) || !tb_puts(out, "} "))) {
    st = GMARK_CSS_E_OOM;
  }
  if (body.oom) {
    st = GMARK_CSS_E_OOM;
  }
  tb_free(&body);
  return st;
}

/// The body of the rule: its descriptors (`font-display`), then the blocks, the edit applied.
static GMARK_CSS_Status write_body(css_rule * rule, map_view * v, const edit * e, tbuf * out) {
  GMARK_CSS_Status st = GMARK_CSS_OK;
  const size_t nd = gmark_css_atrule_descriptor_count(v->atrule);
  for (size_t i = 0; i < nd && st == GMARK_CSS_OK; i++) {
    GMARK_CSS_Atrule_Descriptor d;
    gmark_css_atrule_descriptor_at(v->atrule, i, &d);
    if (!tb_put(out, d.name, d.name_length) || !tb_puts(out, ": ") || !tb_put(out, d.exact_text.data, d.exact_text.length) || !tb_puts(out, d.important ? " !important; " : "; ")) {
      st = GMARK_CSS_E_OOM;
    }
  }
  for (int t = 0; t < GMARK_CSS_FEATURE_TYPE_COUNT && st == GMARK_CSS_OK; t++) {
    st = write_block(out, v, t, e);
  }
  (void)rule;
  return st;
}

GMARK_CSS_Status css_feature_values_body(css_rule * rule, tbuf * out) {
  map_view v;
  GMARK_CSS_Status st = view_of(rule, &v);
  if (st == GMARK_CSS_OK) {
    st = write_body(rule, &v, NULL, out);
    view_release(&v);
  }
  return st;
}

/// The rule as read again holds what was set (a name an identifier cannot carry, and a value list the model reads differently, are not kept).
static GMARK_CSS_Status check_edit(css_rule * rule, const css_own * own, void * user, bool * ok) {
  const edit * e = user;
  GMARK_CSS_Atrule * a = NULL;
  GMARK_CSS_Status st = css_own_typed(rule, own, false, &a);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Feature_Values * model = NULL;
  st = a ? gmark_css_feature_values_from_atrule(a, &model) : GMARK_CSS_E_OOM;
  *ok = true;
  if (st == GMARK_CSS_OK && e->set) {
    bool found = false;
    for (size_t i = 0; i < model->value_count[e->type]; i++) {
      const GMARK_CSS_Feature_Value * f = &model->values[e->type][i];
      if (f->name.length == e->name_length && (!e->name_length || memcmp(f->name.data, e->name, e->name_length) == 0)) {
        found = f->value_count == e->value_count && (!e->value_count || memcmp(f->values, e->values, e->value_count * sizeof *f->values) == 0);
      }
    }
    *ok = found;
  }
  gmark_css_feature_values_free(model);
  gmark_css_atrule_free(a);
  return st;
}

static GMARK_CSS_Status rewrite(css_rule * rule, map_view * v, const edit * e, GMARK_CSSOM_Outcome * outcome) {
  tbuf header, body;
  tb_init(&header, &v->core->alloc);
  tb_init(&body, &v->core->alloc);
  GMARK_CSS_Status st = css_rule_header_text(rule, &header);
  if (st == GMARK_CSS_OK) {
    st = write_body(rule, v, e, &body);
  }
  bool ignored = false;
  if (st == GMARK_CSS_OK && (header.oom || body.oom)) {
    st = GMARK_CSS_E_OOM;
  }
  if (st == GMARK_CSS_OK) {
    st = css_rule_replace_own(rule, header.data, header.len, body.data, body.len, NULL, false, check_edit, (void *)e, &ignored, outcome);
  }
  tb_free(&header);
  tb_free(&body);
  if (st == GMARK_CSS_OK && ignored) {
    outcome->kind = GMARK_CSSOM_IGNORED_INVALID_VALUE;
    outcome->detail = "the rule does not read back with that name: nothing changes";
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_feature_map_set(GMARK_CSSOM_Rule * rule, GMARK_CSS_Feature_Type type, const char * name, size_t name_length, const uint32_t * values, size_t value_count,
    GMARK_CSSOM_Outcome * outcome) {
  GMARK_CSSOM_Outcome local;
  GMARK_CSSOM_Outcome * out = outcome ? outcome : &local;
  if (rule && !outcome) {
    memset(&local, 0, sizeof local);
  }
  GMARK_CSS_Status st = enter(rule, type, out, true);
  if (st != GMARK_CSS_OK || (!name && name_length) || (!values && value_count)) {
    return st != GMARK_CSS_OK ? st : GMARK_CSS_E_INVALID;
  }
  if (value_count == 0 || value_count > most_values(type)) {
    return GMARK_CSS_E_INVALID_ACCESS;
  }
  if (name_length > rule->obj.core->config.max_input_bytes) {
    return GMARK_CSS_E_LIMIT_INPUT;
  }
  map_view v;
  st = view_of(rule, &v);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  for (size_t i = 0; i < v.counts[type]; i++) {
    const entry * en = &v.entries[type][i];
    if (en->name_length == name_length && (!name_length || memcmp(en->name, name, name_length) == 0) && en->value_count == value_count &&
        memcmp(en->values, values, value_count * sizeof *values) == 0) {
      view_release(&v);
      return GMARK_CSS_OK;   /* says what the map says: not a change */
    }
  }
  const edit e = {type, name, name_length, values, value_count, true, false, false};
  st = rewrite(rule, &v, &e, out);
  view_release(&v);
  return st;
}

GMARK_CSS_Status gmark_cssom_feature_map_delete(GMARK_CSSOM_Rule * rule, GMARK_CSS_Feature_Type type, const char * name, size_t name_length, bool * deleted, GMARK_CSSOM_Outcome * outcome) {
  GMARK_CSSOM_Outcome local;
  GMARK_CSSOM_Outcome * out = outcome ? outcome : &local;
  if (rule && !outcome) {
    memset(&local, 0, sizeof local);
  }
  GMARK_CSS_Status st = enter(rule, type, out, true);
  if (deleted) {
    *deleted = false;
  }
  if (st != GMARK_CSS_OK || (!name && name_length)) {
    return st != GMARK_CSS_OK ? st : GMARK_CSS_E_INVALID;
  }
  map_view v;
  st = view_of(rule, &v);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  bool present_now = false;
  for (size_t i = 0; i < v.counts[type]; i++) {
    const entry * en = &v.entries[type][i];
    present_now = present_now || (en->name_length == name_length && (!name_length || memcmp(en->name, name, name_length) == 0));
  }
  if (present_now) {
    const edit e = {type, name, name_length, NULL, 0, false, true, false};
    st = rewrite(rule, &v, &e, out);
    if (st == GMARK_CSS_OK && deleted) {
      *deleted = out->kind == GMARK_CSSOM_CHANGED;
    }
  }
  view_release(&v);
  return st;
}

GMARK_CSS_Status gmark_cssom_feature_map_clear(GMARK_CSSOM_Rule * rule, GMARK_CSS_Feature_Type type, GMARK_CSSOM_Outcome * outcome) {
  GMARK_CSSOM_Outcome local;
  GMARK_CSSOM_Outcome * out = outcome ? outcome : &local;
  if (rule && !outcome) {
    memset(&local, 0, sizeof local);
  }
  GMARK_CSS_Status st = enter(rule, type, out, true);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  map_view v;
  st = view_of(rule, &v);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (v.counts[type]) {
    const edit e = {type, NULL, 0, NULL, 0, false, false, true};
    st = rewrite(rule, &v, &e, out);
  }
  view_release(&v);
  return st;
}
