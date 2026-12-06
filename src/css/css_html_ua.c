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
  r->diagnostics = gmark_css_sheet_diagnostic_total(sheet);
  r->rules = gmark_css_sheet_record_count(sheet);
  r->status = GMARK_CSS_OK;
  *out = sheet;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_register_html_ua_sheet(GMARK_CSSOM_Document * document, GMARK_CSS_HTML_UA_Kind kind, GMARK_CSS_Sheet ** out, GMARK_CSSOM_Outcome * outcome) {
  if (!document || (kind != GMARK_CSS_HTML_UA_STANDARD && kind != GMARK_CSS_HTML_UA_QUIRKS && kind != GMARK_CSS_HTML_UA_ISO_8859_8)) {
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
