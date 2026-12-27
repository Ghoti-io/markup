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
 * The opt-in user-agent sheet of the HTML Standard's Rendering section (css_html_ua.h): the text is the generated table's, this file parses and compiles it and registers it.
 */

#include <ghoti.io/markup/css/css_html_ua.h>

#include "css_html_ua_internal.h"
#include "css_compute_internal.h"
#include "css_sheet_internal.h"
#include "cssom_internal.h"

#include <string.h>

static bool kind_valid(GMARK_CSS_HTML_UA_Kind kind) {
  return (int)kind >= 0 && kind < GMARK_CSS_HTML_UA_KIND_COUNT;
}

const char * gmark_css_html_ua_sheet_text(GMARK_CSS_HTML_UA_Kind kind, size_t * length) {
  if (!kind_valid(kind)) {
    if (length) {
      *length = 0;
    }
    return NULL;
  }
  if (length) {
    *length = gmark_css_tbl_html_ua[kind].length;
  }
  return gmark_css_tbl_html_ua[kind].text;
}

size_t gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_Kind kind) {
  return kind_valid(kind) ? gmark_css_tbl_html_ua[kind].blocks : 0;
}

const char * gmark_css_html_ua_commit(void) {
  return gmark_css_tbl_html_ua_commit;
}

const char * gmark_css_html_ua_source_sha256(void) {
  return gmark_css_tbl_html_ua_sha256;
}

GMARK_CSS_Status gmark_css_html_ua_sheet_new(const GMARK_CSS_Registry * registry, GMARK_CSS_HTML_UA_Kind kind, const GMARK_Allocator * allocator, GMARK_CSS_Sheet ** out,
    GMARK_CSS_HTML_UA_Report * report) {
  GMARK_CSS_HTML_UA_Report local;
  GMARK_CSS_HTML_UA_Report * r = report ? report : &local;
  memset(r, 0, sizeof *r);
  if (!registry || !out || !kind_valid(kind)) {
    r->status = GMARK_CSS_E_INVALID;
    return r->status;
  }
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = allocator;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result parsed;
  memset(&parsed, 0, sizeof parsed);
  GMARK_CSS_Status st = gmark_css_parse_stylesheet(gmark_css_tbl_html_ua[kind].text, gmark_css_tbl_html_ua[kind].length, &po, &tree, &parsed);
  if (st != GMARK_CSS_OK) {
    gmark_css_result_free(&parsed);
    r->status = st;
    return st;
  }
  r->parse_errors = gmark_css_result_error_count(&parsed) + gmark_css_result_errors_dropped(&parsed);
  gmark_css_result_free(&parsed);
  GMARK_CSS_Sheet * sheet = NULL;
  GMARK_CSS_Sheet_Options so = gmark_css_sheet_options_default();
  so.allocator = allocator;
  st = gmark_css_sheet_compile(tree, registry, &so, &sheet, NULL);
  gmark_css_tree_free(tree);
  if (st != GMARK_CSS_OK) {
    r->status = st;
    return st;
  }
  sheet->html_ua = (uint8_t)((unsigned)kind + 1u);
  r->diagnostics = gmark_css_sheet_diagnostic_total(sheet);
  r->rules = gmark_css_sheet_record_count(sheet);
  r->status = GMARK_CSS_OK;
  *out = sheet;
  return GMARK_CSS_OK;
}

/* ---- the rules the Standard states in prose --------------------------------------------------------------- */

/// Whether the element is an HTML element, `*name` its local name then.
static GMARK_CSS_Status html_name(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, GMARK_CSS_String * name, bool * html, const char ** callback) {
  static const char ns[] = "http://www.w3.org/1999/xhtml";
  *html = false;
  GMARK_CSS_String uri = {NULL, 0};
  bool found = false;
  GMARK_CSS_Status st = gmark_css_element_get_namespace_uri(iface, element, &uri, &found, NULL);
  if (st != GMARK_CSS_OK) {
    *callback = "namespace_uri";
    return st;
  }
  if (!found || uri.length != sizeof ns - 1 || memcmp(uri.data, ns, uri.length) != 0) {
    return GMARK_CSS_OK;
  }
  st = gmark_css_element_get_local_name(iface, element, name, html, NULL);
  if (st != GMARK_CSS_OK) {
    *callback = "local_name";
  }
  return st;
}

static bool is(const GMARK_CSS_String * s, const char * name) {
  return s->length == strlen(name) && memcmp(s->data, name, s->length) == 0;
}

/// "a rule in their user agent style sheet that matches th elements that have a parent node whose computed value for the 'text-align' property is its initial value": the longhand that holds
/// what `text-align` says of every line but the last, which is what both browsers ask.
static GMARK_CSS_Status th_center(const GMARK_CSS_Registry * registry, const GMARK_CSS_Computed_Style * parent, css_html_ua_emit emit, void * user) {
  const GMARK_CSS_Property_Id all = gmark_css_registry_find_property(registry, "text-align-all", 14);
  const GMARK_CSS_Value * v = all && parent ? gmark_css_computed_root(parent, all) : NULL;
  if (!v || v->kind != GMARK_CSS_VAL_KEYWORD || v->text.length != 5 || memcmp(v->text.data, "start", 5) != 0) {
    return GMARK_CSS_OK;
  }
  return emit(user, "text-align", "center", 0, 1);
}

/// "Margin collapsing quirks": the margins of an element with default margins at the start or the end of a `body`, `td` or `th`.
static GMARK_CSS_Status margin_quirks(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_CSS_String * name, css_html_ua_emit emit, void * user,
    const char ** callback) {
  GMARK_CSS_Element_Handle parent = NULL;
  GMARK_CSS_Status st = gmark_css_element_get_parent(iface, element, &parent, NULL);
  if (st != GMARK_CSS_OK) {
    *callback = "parent";
    return st;
  }
  if (!parent) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_String pn = {NULL, 0};
  bool html = false;
  st = html_name(iface, parent, &pn, &html, callback);
  if (st != GMARK_CSS_OK || !html) {
    return st;
  }
  const bool cell = is(&pn, "td") || is(&pn, "th");
  if (!cell && !is(&pn, "body")) {
    return GMARK_CSS_OK;
  }
  const bool p = is(name, "p");   /* read before the next callback: a string a callback returns is good until the next call */
  uint32_t siblings = 0, content = 0;
  st = gmark_css_element_get_substantial_siblings(iface, element, &siblings, NULL);
  if (st != GMARK_CSS_OK) {
    *callback = "substantial_siblings";
    return st;
  }
  st = gmark_css_element_get_child_content(iface, element, &content, NULL);
  if (st != GMARK_CSS_OK) {
    *callback = "child_content";
    return st;
  }
  const bool blank = (content & (GMARK_CSS_CHILD_ELEMENT | GMARK_CSS_CHILD_TEXT_NONSPACE)) == 0;
  const bool first = !(siblings & GMARK_CSS_SUBSTANTIAL_BEFORE);
  const bool last = !(siblings & GMARK_CSS_SUBSTANTIAL_AFTER);
  /* the specificity of `body > p:first-node`: above every rule of the sheets that gives these elements a margin */
  if (first || (cell && last && blank)) {
    st = emit(user, "margin-block-start", "0", 2, 1);
  }
  if (st == GMARK_CSS_OK && ((first && blank) || (cell && last && p))) {
    st = emit(user, "margin-block-end", "0", 2, 1);
  }
  return st;
}

/// "The tables inherit color from body quirk" (Quirks Mode Standard): the used color of the body element, where the `table` has no color of its own (and the
/// initial value in a document with no body element, the last step of the algorithm).
static GMARK_CSS_Status table_color(const GMARK_CSS_Computed_Style * body, const GMARK_Allocator * allocator, css_html_ua_emit emit, void * user) {
  const GMARK_CSS_Value_Set * color = NULL;
  GMARK_CSS_Status st = gmark_css_computed_used_color(body, &color);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = allocator;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  char * text = NULL;
  size_t length = 0;
  st = gmark_css_serialize_value_buffer(gmark_css_value_set_root(color), &so, &text, &length);
  if (st == GMARK_CSS_OK) {
    st = emit(user, "color", text, 0, 1);
  }
  gmark_css_serialize_buffer_free(&so, text);
  return st;
}

GMARK_CSS_Status css_html_ua_prose_rules(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_CSS_Registry * registry,
    const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * body, const GMARK_Allocator * allocator, unsigned kinds, css_html_ua_emit emit, void * user, const char ** callback) {
  const bool standard = (kinds & (1u << GMARK_CSS_HTML_UA_STANDARD)) != 0;
  const bool quirks = (kinds & (1u << GMARK_CSS_HTML_UA_QUIRKS)) != 0;
  if ((!standard && !quirks) || !iface || !element || !gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_LOCAL_NAME) ||
      !gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    return GMARK_CSS_OK;   /* without names no selector of the sheets matches either */
  }
  GMARK_CSS_String name = {NULL, 0};
  bool html = false;
  const GMARK_CSS_Status st = html_name(iface, element, &name, &html, callback);
  if (st != GMARK_CSS_OK || !html) {
    return st;
  }
  if (standard && is(&name, "th")) {
    return th_center(registry, parent, emit, user);
  }
  if (standard && is(&name, "table")) {
    const GMARK_CSS_Status marked = emit(user, NULL, NULL, 0, 0); /* css_block_set_html_table() */
    if (marked != GMARK_CSS_OK) {
      return marked;
    }
  }
  if (quirks && is(&name, "table")) {
    return !body ? emit(user, "color", "initial", 0, 1) : table_color(body, allocator, emit, user);
  }
  for (size_t i = 0; quirks && gmark_css_tbl_html_default_margin_elements[i]; i++) {
    if (is(&name, gmark_css_tbl_html_default_margin_elements[i])) {
      return margin_quirks(iface, element, &name, emit, user, callback);
    }
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_register_html_ua_sheet(GMARK_CSSOM_Document * document, GMARK_CSS_HTML_UA_Kind kind, GMARK_CSS_Sheet ** out, GMARK_CSSOM_Outcome * outcome) {
  if (!document || (kind != GMARK_CSS_HTML_UA_STANDARD && kind != GMARK_CSS_HTML_UA_QUIRKS && kind != GMARK_CSS_HTML_UA_ISO_8859_8 && kind != GMARK_CSS_HTML_UA_CSS_MODULES)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Sheet * sheet = NULL;
  const css_core * core = css_document_core_const(document);
  GMARK_CSS_Status st = gmark_css_html_ua_sheet_new(core->registry, kind, &core->alloc, &sheet, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = gmark_cssom_document_register_sheet(document, GMARK_CSS_ORIGIN_USER_AGENT, sheet, outcome);
  if (st == GMARK_CSS_OK && out) {
    *out = sheet;   // the caller's reference: the document retained its own
  }
  else {
    gmark_css_sheet_free(sheet);
  }
  return st;
}
