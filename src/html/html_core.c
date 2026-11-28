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
 * The statuses, the default options, the result and the error list of the public HTML API.
 */

#include <ghoti.io/markup/macros.h>

#include <stdint.h>
#include <string.h>

#include "html_api_internal.h"

/* The public error codes are the internal ones. A code added to either side must be added to the
   other, and these say so at compile time (the names are held equal by a test). */
_Static_assert((int)GMARK_HTML_ERR_COUNT == 53, "codes 0 to 52 are the tokenizer's list (53 of them; number 41 is raised by the tree builder)");
_Static_assert((int)GMARK_HTML_ERROR_INVALID_UTF_8_IN_INPUT_STREAM == (int)GMARK_HTML_ERR_INVALID_UTF8,
    "the last tokenizer code");
_Static_assert(GMARK_HTML_TREE_ERROR_BASE == 64, "the tree builder's codes begin at 64");
_Static_assert((int)GMARK_HTML_TREE_ERR_COUNT == 16, "the tree builder has sixteen codes");
_Static_assert((int)GMARK_HTML_ERROR_XMLNS_ATTRIBUTE_MISMATCH
        == GMARK_HTML_TREE_ERROR_BASE + (int)GMARK_HTML_TREE_ERR_XMLNS_MISMATCH,
    "the last tree builder code");
_Static_assert((int)GMARK_HTML_ERROR_UNEXPECTED_NULL_CHARACTER_IN_CONTENT
        == GMARK_HTML_TREE_ERROR_BASE + (int)GMARK_HTML_TREE_ERR_UNEXPECTED_NULL_CHARACTER,
    "the tree builder's null character code");

const char * gmark_html_status_string(GMARK_HTML_Status status) {
  switch (status) {
    case GMARK_HTML_OK:
      return "ok";
    case GMARK_HTML_E_INVALID:
      return "invalid argument";
    case GMARK_HTML_E_OOM:
      return "out of memory";
    case GMARK_HTML_E_STATE:
      return "wrong state for this call";
    case GMARK_HTML_E_UNSUPPORTED_ENCODING:
      return "unsupported encoding";
    case GMARK_HTML_E_INTERNAL:
      return "internal error";
    case GMARK_HTML_E_LIMIT_INPUT:
      return "input too long";
    case GMARK_HTML_E_LIMIT_DEPTH:
      return "too many elements open at once";
    case GMARK_HTML_E_LIMIT_NODES:
      return "too many nodes";
    case GMARK_HTML_E_LIMIT_NAME:
      return "name too long";
    case GMARK_HTML_E_LIMIT_VALUE:
      return "attribute value too long";
    case GMARK_HTML_E_LIMIT_COMMENT:
      return "comment too long";
    case GMARK_HTML_E_LIMIT_TEXT:
      return "run of text too long";
    case GMARK_HTML_E_LIMIT_ATTRIBUTES:
      return "too many attributes on a tag";
    case GMARK_HTML_E_WRITE:
      return "output refused";
    case GMARK_HTML_E_LIMIT_OUTPUT:
      return "output too long";
    case GMARK_HTML_E_OPTIONS:
      return "unusable combination of options";
    case GMARK_HTML_E_UNREPRESENTABLE:
      return "a character the output encoding cannot write here";
    case GMARK_HTML_E_LIMIT_SANITIZE_WORK:
      return "sanitizer work limit exceeded";
  }
  return "unknown status";
}

GMARK_HTML_Parse_Options gmark_html_parse_options_default(void) {
  GMARK_HTML_Parse_Options opts;
  memset(&opts, 0, sizeof(opts));
  opts.max_input_bytes = GMARK_HTML_TOKENIZER_DEFAULT_MAX_INPUT;
  opts.max_open_elements = GMARK_HTML_TREE_DEFAULT_MAX_OPEN_ELEMENTS;
  opts.max_nodes = GMARK_HTML_TREE_DEFAULT_MAX_NODES;
  opts.max_name_bytes = GMARK_HTML_TOKENIZER_DEFAULT_MAX_NAME;
  opts.max_attribute_bytes = GMARK_HTML_TOKENIZER_DEFAULT_MAX_VALUE;
  opts.max_comment_bytes = GMARK_HTML_TOKENIZER_DEFAULT_MAX_COMMENT;
  opts.max_text_bytes = GMARK_HTML_TOKENIZER_DEFAULT_MAX_TEXT;
  opts.max_attributes = GMARK_HTML_TOKENIZER_DEFAULT_MAX_ATTRIBUTES;
  opts.max_errors = GMARK_HTML_TOKENIZER_DEFAULT_MAX_ERRORS;
  return opts;
}

/* ---- the error codes ---------------------------------------------------- */

const char * gmark_html_error_name(GMARK_HTML_Error_Code code) {
  /* The tree builder's name for a U+0000 it does not want is the tokenizer's name for another
     U+0000; the public names are all different, so this one is spelled out. */
  if ((int)code == (int)GMARK_HTML_ERROR_UNEXPECTED_NULL_CHARACTER_IN_CONTENT) {
    return "unexpected-null-character-in-content";
  }
  return gmark_html_tree_error_name((int)code);
}

/* ---- the result --------------------------------------------------------- */

/// Zero a result (what every parse function does first).
void html_result_clear(GMARK_HTML_Result * result) {
  if (result) {
    memset(result, 0, sizeof(*result));
    result->encoding_confidence = GMARK_HTML_UNDECIDED; /* (zero is "certain": nothing is decided yet) */
  }
}

/// Fill a result for a failure that has nothing to report but its status and message.
void html_result_set_failure(
    GMARK_HTML_Result * result, GMARK_HTML_Status status, const char * message) {
  if (result) {
    html_result_clear(result);
    result->status = status;
    result->message = message ? message : gmark_html_status_string(status);
  }
}

/// Copy the kept parse errors of a tree builder into a result; false if the allocator failed.
bool html_result_set_errors(GMARK_HTML_Result * result, const GMARK_Allocator * allocator,
    const GMARK_HTML_Tree * tree) {
  if (!result) {
    return true;
  }
  const size_t count = gmark_html_tree_error_count(tree);
  const size_t dropped = gmark_html_tree_errors_dropped(tree);
  if (count > (SIZE_MAX - sizeof(struct GMARK_HTML_Result_Internal)) / sizeof(GMARK_HTML_Error)) {
    return false;
  }
  struct GMARK_HTML_Result_Internal * internal = gmark_allocator_malloc(
      allocator, sizeof(*internal) + count * sizeof(GMARK_HTML_Error));
  if (!internal) {
    return false;
  }
  internal->allocator = *allocator;
  internal->count = count;
  internal->dropped = dropped;
  for (size_t i = 0; i < count; i++) {
    const GMARK_HTML_TreeError * e = gmark_html_tree_error_at(tree, i);
    GMARK_HTML_Error * out = &internal->errors[i];
    out->code = (GMARK_HTML_Error_Code)e->code;
    out->name = gmark_html_error_name(out->code);
    out->line = e->line;
    out->column = e->column;
    out->byte_offset = e->offset;
  }
  result->internal = internal;
  return true;
}

void gmark_html_result_free(GMARK_HTML_Result * result) {
  if (!result) {
    return;
  }
  struct GMARK_HTML_Result_Internal * internal = result->internal;
  if (internal) {
    const GMARK_Allocator allocator = internal->allocator;
    gmark_allocator_free(&allocator, internal);
  }
  html_result_clear(result);
}

size_t gmark_html_result_error_count(const GMARK_HTML_Result * result) {
  return result && result->internal ? result->internal->count : 0;
}

size_t gmark_html_result_errors_dropped(const GMARK_HTML_Result * result) {
  return result && result->internal ? result->internal->dropped : 0;
}

bool gmark_html_result_error_at(
    const GMARK_HTML_Result * result, size_t index, GMARK_HTML_Error * out) {
  if (!result || !out || !result->internal || index >= result->internal->count) {
    return false;
  }
  *out = result->internal->errors[index];
  return true;
}
