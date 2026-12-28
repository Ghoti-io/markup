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
 * `MediaQueryList` and the environment change (css_cssom_document.h): `matchMedia()`, the cached `matches`, the listeners, and Media Queries 4's "evaluate media queries and report
 * changes" as gmark_cssom_document_set_conditions() runs it, the conditions object the document evaluates with, and `CSS.supports()`.
 *
 * **The environment change is evaluate, then commit, then report.** Every list with a listener is evaluated against the new conditions first (identical queries once), so a failure
 * leaves the document untouched; then the conditions are swapped, the generation advances and the event goes out; then the listeners of the lists whose answer changed are called, in
 * the order the lists were made and, for one list, in the order the listeners were added, with the mutation guard held. A list with no listener is not evaluated: its answer is
 * stamped with the conditions it was made for and found stale when asked.
 *
 * **A custom media's definition changes with the sheets, not with the conditions**, so gmark_cssom_document_report_media_changes() is the same report for the lists that name one, run when the
 * caller updates the rendering (HTML Standard, "update the rendering": "evaluate media queries and report changes").
 */

#include <string.h>

#include "css_internal.h"
#include "cssom_doc_internal.h"

typedef struct {
  GMARK_CSSOM_Media_Listener fn;
  void * user;
  bool removed;                 ///< Taken out while the list was delivering; dropped when the delivery ends.
} mql_listener;

struct GMARK_CSSOM_Media_Query_List {
  css_obj obj;
  GMARK_CSS_Media_List * list;  ///< The parsed query list (an owner held).
  char * text;                  ///< Its serialization.
  size_t text_length;
  bool has_answer;
  bool matches;
  uint64_t epoch;               ///< The conditions epoch `matches` was found for.
  bool reported;                ///< The answer the listeners were last judged against: a read of `matches` in between does not move it.
  mql_listener * listeners;
  size_t nlisteners, caplisteners;
  unsigned delivering;
  css_mql * prev, * next;       ///< The core's list of live lists, in creation order (weak).
};

/// The list an object is: `obj` is its first member (C17 6.7.2.1p15), converted through a void pointer for the reason css_rule_from_obj() gives.
static css_mql * mql_from_obj(css_obj * o) {
  void * p = o;
  return (css_mql *)p;
}

static void mql_destroy(css_obj * o) {
  css_mql * m = mql_from_obj(o);
  css_core * core = o->core;
  if (m->prev) {
    m->prev->next = m->next;
  }
  else {
    core->mql_head = m->next;
  }
  if (m->next) {
    m->next->prev = m->prev;
  }
  else {
    core->mql_tail = m->prev;
  }
  core->nmql--;
  GMARK_Allocator a = core->alloc;
  gmark_css_media_list_free(m->list);
  gmark_allocator_free(&a, m->text);
  gmark_allocator_free(&a, m->listeners);
  gmark_allocator_free(&a, m);
}

static GMARK_CSS_Media_Options media_options(css_core * core) {
  GMARK_CSS_Media_Options mo = gmark_css_media_options_default();
  mo.allocator = &core->alloc;
  mo.parse.max_input_bytes = core->config.max_input_bytes;
  return mo;
}

GMARK_CSS_Status gmark_cssom_match_media(GMARK_CSSOM_Document * document, const char * text, size_t length, GMARK_CSSOM_Media_Query_List ** out) {
  if (!document || !out || (!text && length)) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  if (length > core->config.max_input_bytes) {
    return GMARK_CSS_E_LIMIT_INPUT;
  }
  if (core->nmql >= core->config.max_media_query_lists) {
    return GMARK_CSS_E_LIMIT_CSSOM;
  }
  GMARK_CSS_Status st = css_core_room(core, sizeof(css_mql));
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Media_Options mo = media_options(core);
  GMARK_CSS_Media_List * list = NULL;
  st = gmark_css_media_list_parse(text, length, &mo, &list, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  char * canon = NULL;
  size_t canon_length = 0;
  st = gmark_css_media_list_serialize_as_read_buffer(list, &core->alloc, &canon, &canon_length);   /* `media` is the text as read, as the browsers write it */
  if (st != GMARK_CSS_OK) {
    gmark_css_media_list_free(list);
    return st;
  }
  GMARK_Allocator a = core->alloc;
  css_mql * m = gmark_allocator_calloc(&a, 1, sizeof *m);
  if (!m) {
    gmark_css_media_buffer_free(&core->alloc, canon);
    gmark_css_media_list_free(list);
    return GMARK_CSS_E_OOM;
  }
  css_obj_init(&m->obj, core, GMARK_CSSOM_OBJECT_MEDIA_QUERY_LIST, 0, 1, sizeof *m, mql_destroy);
  m->list = list;
  m->text = canon;
  m->text_length = canon_length;
  m->prev = core->mql_tail;
  if (core->mql_tail) {
    core->mql_tail->next = m;
  }
  else {
    core->mql_head = m;
  }
  core->mql_tail = m;
  core->nmql++;
  if (!css_obj_charge(&m->obj, canon_length + 1)) {
    css_obj_release_external(&m->obj);   /* unlinked and freed with its text */
    return GMARK_CSS_E_LIMIT_CSSOM;
  }
  *out = m;
  return GMARK_CSS_OK;
}

GMARK_CSSOM_Media_Query_List * gmark_cssom_media_query_list_retain(GMARK_CSSOM_Media_Query_List * list) {
  if (list) {
    css_obj_retain_external(&list->obj);
  }
  return list;
}

void gmark_cssom_media_query_list_release(GMARK_CSSOM_Media_Query_List * list) {
  if (list) {
    css_obj_release_external(&list->obj);
  }
}

GMARK_CSS_Status gmark_cssom_media_query_list_media(const GMARK_CSSOM_Media_Query_List * list, char ** out, size_t * length) {
  if (!list || !out) {
    return GMARK_CSS_E_INVALID;
  }
  char * copy = css_core_dup(list->obj.core, list->text, list->text_length);
  if (!copy) {
    return GMARK_CSS_E_OOM;
  }
  *out = copy;
  if (length) {
    *length = list->text_length;
  }
  return GMARK_CSS_OK;
}

/// Whether the list names a custom media, whose definitions change with the sheets.
static bool asks_custom(const css_mql * m) {
  return m->text && strstr(m->text, "(--");
}

/// Evaluate the list for `conditions` and count it.
static GMARK_CSS_Status evaluate(css_core * core, const GMARK_CSS_Conditions * conditions, const css_mql * m, bool * matches) {
  /* A list that names a custom media asks the definitions of the document's sheets, as they are now. */
  GMARK_CSS_Conditions * custom = NULL;
  GMARK_CSS_Status st = asks_custom(m) ? css_index_custom_conditions(core, conditions, &custom) : GMARK_CSS_OK;
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = gmark_css_conditions_matches_list(custom ? custom : conditions, m->list, NULL, matches);
  gmark_css_conditions_free(custom);
  if (st == GMARK_CSS_OK) {
    core->counters.mql_evaluations++;
  }
  return st;
}

/// The answer for the conditions the document has now: the cached one when it is for them.
static GMARK_CSS_Status current(css_mql * m, bool * matches) {
  css_core * core = m->obj.core;
  if (!m->has_answer || m->epoch != core->conditions_epoch || asks_custom(m)) {
    bool now = false;
    const GMARK_CSS_Status st = evaluate(core, core->conditions, m, &now);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    m->matches = now;
    m->has_answer = true;
    m->epoch = core->conditions_epoch;
  }
  *matches = m->matches;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_media_query_list_matches(GMARK_CSSOM_Media_Query_List * list, bool * matches) {
  if (!list || !matches) {
    return GMARK_CSS_E_INVALID;
  }
  return current(list, matches);
}

size_t gmark_cssom_media_query_list_listener_count(const GMARK_CSSOM_Media_Query_List * list) {
  if (!list) {
    return 0;
  }
  size_t n = 0;
  for (size_t i = 0; i < list->nlisteners; i++) {
    n += !list->listeners[i].removed;
  }
  return n;
}

GMARK_CSS_Status gmark_cssom_media_query_list_add_listener(GMARK_CSSOM_Media_Query_List * list, GMARK_CSSOM_Media_Listener fn, void * user) {
  if (!list || !fn) {
    return GMARK_CSS_E_INVALID;
  }
  for (size_t i = 0; i < list->nlisteners; i++) {
    if (!list->listeners[i].removed && list->listeners[i].fn == fn && list->listeners[i].user == user) {
      return GMARK_CSS_OK;   /* the same pair is added once */
    }
  }
  css_core * core = list->obj.core;
  bool ignored = false;
  GMARK_CSS_Status st = current(list, &ignored);   /* the answer a later change is judged against */
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const bool first = !gmark_cssom_media_query_list_listener_count(list);
  if (list->nlisteners == list->caplisteners) {
    const size_t cap = list->caplisteners ? list->caplisteners * 2 : 2;
    mql_listener * grown = gmark_allocator_realloc(&core->alloc, list->listeners, cap * sizeof *grown);
    if (!grown) {
      return GMARK_CSS_E_OOM;
    }
    list->listeners = grown;
    list->caplisteners = cap;
  }
  list->listeners[list->nlisteners].fn = fn;
  list->listeners[list->nlisteners].user = user;
  list->listeners[list->nlisteners].removed = false;
  list->nlisteners++;
  if (first) {
    list->reported = ignored;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_media_query_list_remove_listener(GMARK_CSSOM_Media_Query_List * list, GMARK_CSSOM_Media_Listener fn, void * user) {
  if (!list || !fn) {
    return GMARK_CSS_E_INVALID;
  }
  for (size_t i = 0; i < list->nlisteners; i++) {
    mql_listener * l = &list->listeners[i];
    if (l->removed || l->fn != fn || l->user != user) {
      continue;
    }
    if (list->delivering) {
      l->removed = true;
    }
    else {
      memmove(l, l + 1, (list->nlisteners - i - 1) * sizeof *l);
      list->nlisteners--;
    }
    break;
  }
  return GMARK_CSS_OK;
}

/* ---- the environment change ----------------------------------------------------------------------------------------------------------------- */

/// A memo of answers by the text of the query list: identical queries in one evaluation are evaluated once.
typedef struct {
  size_t * slots;   ///< Index + 1 into the lists, 0 for empty.
  size_t mask;
} memo;

static uint64_t text_hash(const char * s, size_t n) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < n; i++) {
    h ^= (unsigned char)s[i];
    h *= 1099511628211ull;
  }
  return h;
}

/// Call the listeners of each list whose answer changed: those it had when the report began.
static void report(css_core * core, css_mql * const * lists, const bool * changed, size_t n, GMARK_CSSOM_Outcome * outcome) {
  for (size_t i = 0; i < n; i++) {
    css_mql * m = lists[i];
    if (changed[i]) {
      const size_t count = m->nlisteners;
      m->delivering++;
      /* as for the observers, nothing is called after the document was released (by an observer of this change or by a listener); the lists are held, so nothing is freed */
      for (size_t j = 0; core->document && j < count && j < m->nlisteners; j++) {
        if (m->listeners[j].removed) {
          continue;
        }
        const mql_listener l = m->listeners[j];
        core->in_callback++;
        const GMARK_CSS_Status ls = l.fn(l.user, m, m->matches);
        core->in_callback--;
        core->counters.mql_notifications++;
        if (ls != GMARK_CSS_OK && outcome && outcome->observer_status == GMARK_CSS_OK) {
          outcome->observer_status = ls;
        }
      }
      if (--m->delivering == 0) {
        size_t w = 0;
        for (size_t j = 0; j < m->nlisteners; j++) {
          if (!m->listeners[j].removed) {
            m->listeners[w++] = m->listeners[j];
          }
        }
        m->nlisteners = w;
      }
    }
  }
}

GMARK_CSS_Status gmark_cssom_document_set_conditions(GMARK_CSSOM_Document * document, const GMARK_CSS_Conditions * conditions, GMARK_CSSOM_Outcome * outcome) {
  if (!document || !conditions) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  css_outcome_reset(outcome, core);
  GMARK_CSS_Status st = css_cssom_enter(core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (conditions == core->conditions) {
    return GMARK_CSS_OK;   /* UNCHANGED */
  }
  GMARK_Allocator a = core->alloc;
  /* the lists with a listener, in creation order, each held for the whole call */
  size_t n = 0;
  for (css_mql * m = core->mql_head; m; m = m->next) {
    n += gmark_cssom_media_query_list_listener_count(m) != 0;
  }
  css_mql ** lists = NULL;
  bool * answers = NULL;
  size_t * table = NULL;
  size_t mask = 0;
  if (n) {
    size_t slots = 4;
    while (slots < n * 2) {
      slots *= 2;
    }
    lists = gmark_allocator_malloc(&a, n * sizeof *lists);
    answers = gmark_allocator_malloc(&a, n * sizeof *answers);
    table = gmark_allocator_calloc(&a, slots, sizeof *table);
    mask = slots - 1;
    if (!lists || !answers || !table) {
      gmark_allocator_free(&a, lists);
      gmark_allocator_free(&a, answers);
      gmark_allocator_free(&a, table);
      return GMARK_CSS_E_OOM;
    }
    size_t k = 0;
    for (css_mql * m = core->mql_head; m; m = m->next) {
      if (gmark_cssom_media_query_list_listener_count(m) != 0) {
        lists[k++] = m;
      }
    }
  }
  for (size_t i = 0; i < n && st == GMARK_CSS_OK; i++) {
    css_mql * m = lists[i];
    size_t at = (size_t)text_hash(m->text, m->text_length) & mask;
    bool found = false;
    while (table[at]) {
      css_mql * seen = lists[table[at] - 1];
      if (seen->text_length == m->text_length && memcmp(seen->text, m->text, m->text_length) == 0) {
        answers[i] = answers[table[at] - 1];
        found = true;
        break;
      }
      at = (at + 1) & mask;
    }
    if (!found) {
      st = evaluate(core, conditions, m, &answers[i]);
      if (st == GMARK_CSS_OK) {
        table[at] = i + 1;
      }
    }
  }
  gmark_allocator_free(&a, table);
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&a, lists);
    gmark_allocator_free(&a, answers);
    return st;
  }
  /* commit: nothing below can fail */
  GMARK_CSS_Conditions * fresh = gmark_css_conditions_retain(conditions);
  GMARK_CSS_Conditions * old = core->conditions;
  core->conditions = fresh;
  core->config.conditions = fresh;
  core->conditions_epoch++;
  bool * changed = answers;   /* reused: whether the answer is different from the last one */
  for (size_t i = 0; i < n; i++) {
    css_mql * m = lists[i];
    const bool differs = m->reported != answers[i];
    css_obj_retain_external(&m->obj);
    m->matches = m->reported = answers[i];
    m->has_answer = true;
    m->epoch = core->conditions_epoch;
    changed[i] = differs;
  }
  gmark_css_conditions_free(old);
  css_cssom_event ev;
  memset(&ev, 0, sizeof ev);
  ev.kind = GMARK_CSSOM_EVENT_CONDITIONS_CHANGED;
  if (outcome) {
    outcome->kind = GMARK_CSSOM_CHANGED;
  }
  css_cssom_commit(core, &ev, outcome);
  report(core, lists, changed, n, outcome);
  for (size_t i = 0; i < n; i++) {
    css_obj_release_external(&lists[i]->obj);
  }
  gmark_allocator_free(&a, lists);
  gmark_allocator_free(&a, answers);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_report_media_changes(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome) {
  if (!document) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  css_outcome_reset(outcome, core);
  GMARK_CSS_Status st = css_cssom_enter(core);
  if (st != GMARK_CSS_OK || core->media_reported == core->generation) {
    return st;   /* nothing was changed since the last report */
  }
  size_t n = 0;
  for (css_mql * m = core->mql_head; m; m = m->next) {
    n += asks_custom(m) && gmark_cssom_media_query_list_listener_count(m) != 0;
  }
  if (!n) {
    core->media_reported = core->generation;
    return GMARK_CSS_OK;
  }
  GMARK_Allocator a = core->alloc;
  css_mql ** lists = gmark_allocator_malloc(&a, n * sizeof *lists);
  bool * answers = gmark_allocator_malloc(&a, n * sizeof *answers);
  GMARK_CSS_Conditions * custom = NULL;
  st = lists && answers ? css_index_custom_conditions(core, core->conditions, &custom) : GMARK_CSS_E_OOM;
  size_t k = 0;
  for (css_mql * m = core->mql_head; m && st == GMARK_CSS_OK; m = m->next) {
    if (asks_custom(m) && gmark_cssom_media_query_list_listener_count(m) != 0) {
      lists[k] = m;
      st = gmark_css_conditions_matches_list(custom ? custom : core->conditions, m->list, NULL, &answers[k]);
      core->counters.mql_evaluations += st == GMARK_CSS_OK;
      k++;
    }
  }
  gmark_css_conditions_free(custom);
  if (st == GMARK_CSS_OK) {
    /* commit: nothing below can fail */
    core->media_reported = core->generation;
    for (size_t i = 0; i < n; i++) {
      css_mql * m = lists[i];
      const bool differs = m->reported != answers[i];
      css_obj_retain_external(&m->obj);
      m->matches = m->reported = answers[i];
      m->has_answer = true;
      m->epoch = core->conditions_epoch;
      answers[i] = differs;
      if (differs && outcome) {
        outcome->kind = GMARK_CSSOM_CHANGED;
      }
    }
    report(core, lists, answers, n, outcome);
    for (size_t i = 0; i < n; i++) {
      css_obj_release_external(&lists[i]->obj);
    }
  }
  gmark_allocator_free(&a, lists);
  gmark_allocator_free(&a, answers);
  return st;
}

/* ---- the conditions and `CSS.supports()` --------------------------------------------------------------------------------------------------------- */

const GMARK_CSS_Conditions * gmark_cssom_document_conditions(const GMARK_CSSOM_Document * document) {
  return document ? css_document_core_const(document)->conditions : NULL;
}

GMARK_CSS_Conditions * gmark_cssom_document_conditions_retained(const GMARK_CSSOM_Document * document) {
  return document ? gmark_css_conditions_retain(css_document_core_const(document)->conditions) : NULL;
}

GMARK_CSS_Status gmark_cssom_supports(const GMARK_CSSOM_Document * document, const char * property, const char * value, bool * result) {
  if (!document || !property || !value || !result) {
    return GMARK_CSS_E_INVALID;
  }
  return gmark_css_conditions_supports(gmark_cssom_document_conditions(document), property, value, result);
}

GMARK_CSS_Status gmark_cssom_supports_text(const GMARK_CSSOM_Document * document, const char * text, size_t length, bool * result) {
  if (!document || (!text && length) || !result) {
    return GMARK_CSS_E_INVALID;
  }
  return gmark_css_conditions_supports_text(gmark_cssom_document_conditions(document), text, length, result);
}
