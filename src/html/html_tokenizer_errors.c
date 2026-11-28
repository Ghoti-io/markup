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
 * The spelling of the HTML parse error codes.
 *
 * WHATWG HTML, "Parse errors" (13.2.2). The names are the standard's, which is
 * what the html5lib-tests vectors compare. tests/unit/test_html_tokenizer.cpp checks
 * that the table has one entry per enumerator and that no two are alike.
 */

#include <ghoti.io/markup/macros.h>

#include "html_tokenizer_internal.h"

static const char * const error_names[GMARK_HTML_ERR_COUNT] = {
  [GMARK_HTML_ERR_ABRUPT_CLOSING_OF_EMPTY_COMMENT] =
      "abrupt-closing-of-empty-comment",
  [GMARK_HTML_ERR_ABRUPT_DOCTYPE_PUBLIC_IDENTIFIER] =
      "abrupt-doctype-public-identifier",
  [GMARK_HTML_ERR_ABRUPT_DOCTYPE_SYSTEM_IDENTIFIER] =
      "abrupt-doctype-system-identifier",
  [GMARK_HTML_ERR_ABSENCE_OF_DIGITS_IN_NUMERIC_CHARACTER_REFERENCE] =
      "absence-of-digits-in-numeric-character-reference",
  [GMARK_HTML_ERR_CDATA_IN_HTML_CONTENT] = "cdata-in-html-content",
  [GMARK_HTML_ERR_CHARACTER_REFERENCE_OUTSIDE_UNICODE_RANGE] =
      "character-reference-outside-unicode-range",
  [GMARK_HTML_ERR_CONTROL_CHARACTER_IN_INPUT_STREAM] =
      "control-character-in-input-stream",
  [GMARK_HTML_ERR_CONTROL_CHARACTER_REFERENCE] =
      "control-character-reference",
  [GMARK_HTML_ERR_DISALLOWED_PROCESSING_INSTRUCTION_TARGET] =
      "disallowed-processing-instruction-target",
  [GMARK_HTML_ERR_DUPLICATE_ATTRIBUTE] = "duplicate-attribute",
  [GMARK_HTML_ERR_END_TAG_WITH_ATTRIBUTES] = "end-tag-with-attributes",
  [GMARK_HTML_ERR_END_TAG_WITH_TRAILING_SOLIDUS] =
      "end-tag-with-trailing-solidus",
  [GMARK_HTML_ERR_EOF_BEFORE_TAG_NAME] = "eof-before-tag-name",
  [GMARK_HTML_ERR_EOF_IN_CDATA] = "eof-in-cdata",
  [GMARK_HTML_ERR_EOF_IN_COMMENT] = "eof-in-comment",
  [GMARK_HTML_ERR_EOF_IN_DOCTYPE] = "eof-in-doctype",
  [GMARK_HTML_ERR_EOF_IN_PROCESSING_INSTRUCTION] =
      "eof-in-processing-instruction",
  [GMARK_HTML_ERR_EOF_IN_SCRIPT_HTML_COMMENT_LIKE_TEXT] =
      "eof-in-script-html-comment-like-text",
  [GMARK_HTML_ERR_EOF_IN_TAG] = "eof-in-tag",
  [GMARK_HTML_ERR_INCORRECTLY_CLOSED_COMMENT] = "incorrectly-closed-comment",
  [GMARK_HTML_ERR_INCORRECTLY_OPENED_COMMENT] = "incorrectly-opened-comment",
  [GMARK_HTML_ERR_INVALID_CHARACTER_SEQUENCE_AFTER_DOCTYPE_NAME] =
      "invalid-character-sequence-after-doctype-name",
  [GMARK_HTML_ERR_INVALID_FIRST_CHARACTER_OF_PROCESSING_INSTRUCTION_TARGET] =
      "invalid-first-character-of-processing-instruction-target",
  [GMARK_HTML_ERR_INVALID_FIRST_CHARACTER_OF_TAG_NAME] =
      "invalid-first-character-of-tag-name",
  [GMARK_HTML_ERR_INVALID_PROCESSING_INSTRUCTION_TARGET] =
      "invalid-processing-instruction-target",
  [GMARK_HTML_ERR_MISSING_ATTRIBUTE_VALUE] = "missing-attribute-value",
  [GMARK_HTML_ERR_MISSING_DOCTYPE_NAME] = "missing-doctype-name",
  [GMARK_HTML_ERR_MISSING_DOCTYPE_PUBLIC_IDENTIFIER] =
      "missing-doctype-public-identifier",
  [GMARK_HTML_ERR_MISSING_DOCTYPE_SYSTEM_IDENTIFIER] =
      "missing-doctype-system-identifier",
  [GMARK_HTML_ERR_MISSING_END_TAG_NAME] = "missing-end-tag-name",
  [GMARK_HTML_ERR_MISSING_QUOTE_BEFORE_DOCTYPE_PUBLIC_IDENTIFIER] =
      "missing-quote-before-doctype-public-identifier",
  [GMARK_HTML_ERR_MISSING_QUOTE_BEFORE_DOCTYPE_SYSTEM_IDENTIFIER] =
      "missing-quote-before-doctype-system-identifier",
  [GMARK_HTML_ERR_MISSING_SEMICOLON_AFTER_CHARACTER_REFERENCE] =
      "missing-semicolon-after-character-reference",
  [GMARK_HTML_ERR_MISSING_WHITESPACE_AFTER_DOCTYPE_PUBLIC_KEYWORD] =
      "missing-whitespace-after-doctype-public-keyword",
  [GMARK_HTML_ERR_MISSING_WHITESPACE_AFTER_DOCTYPE_SYSTEM_KEYWORD] =
      "missing-whitespace-after-doctype-system-keyword",
  [GMARK_HTML_ERR_MISSING_WHITESPACE_BEFORE_DOCTYPE_NAME] =
      "missing-whitespace-before-doctype-name",
  [GMARK_HTML_ERR_MISSING_WHITESPACE_BETWEEN_ATTRIBUTES] =
      "missing-whitespace-between-attributes",
  [GMARK_HTML_ERR_MISSING_WHITESPACE_BETWEEN_DOCTYPE_PUBLIC_AND_SYSTEM_IDENTIFIERS] =
      "missing-whitespace-between-doctype-public-and-system-identifiers",
  [GMARK_HTML_ERR_NESTED_COMMENT] = "nested-comment",
  [GMARK_HTML_ERR_NONCHARACTER_CHARACTER_REFERENCE] =
      "noncharacter-character-reference",
  [GMARK_HTML_ERR_NONCHARACTER_IN_INPUT_STREAM] =
      "noncharacter-in-input-stream",
  [GMARK_HTML_ERR_NON_VOID_HTML_ELEMENT_START_TAG_WITH_TRAILING_SOLIDUS] =
      "non-void-html-element-start-tag-with-trailing-solidus",
  [GMARK_HTML_ERR_NULL_CHARACTER_REFERENCE] = "null-character-reference",
  [GMARK_HTML_ERR_SURROGATE_CHARACTER_REFERENCE] =
      "surrogate-character-reference",
  [GMARK_HTML_ERR_SURROGATE_IN_INPUT_STREAM] = "surrogate-in-input-stream",
  [GMARK_HTML_ERR_UNEXPECTED_CHARACTER_AFTER_DOCTYPE_SYSTEM_IDENTIFIER] =
      "unexpected-character-after-doctype-system-identifier",
  [GMARK_HTML_ERR_UNEXPECTED_CHARACTER_IN_ATTRIBUTE_NAME] =
      "unexpected-character-in-attribute-name",
  [GMARK_HTML_ERR_UNEXPECTED_CHARACTER_IN_UNQUOTED_ATTRIBUTE_VALUE] =
      "unexpected-character-in-unquoted-attribute-value",
  [GMARK_HTML_ERR_UNEXPECTED_EQUALS_SIGN_BEFORE_ATTRIBUTE_NAME] =
      "unexpected-equals-sign-before-attribute-name",
  [GMARK_HTML_ERR_UNEXPECTED_NULL_CHARACTER] = "unexpected-null-character",
  [GMARK_HTML_ERR_UNEXPECTED_SOLIDUS_IN_TAG] = "unexpected-solidus-in-tag",
  [GMARK_HTML_ERR_UNKNOWN_NAMED_CHARACTER_REFERENCE] =
      "unknown-named-character-reference",
  [GMARK_HTML_ERR_INVALID_UTF8] = "invalid-utf-8-in-input-stream",
};

const char * gmark_html_error_code_name(GMARK_HTML_ErrorCode code) {
  if ((unsigned)code >= (unsigned)GMARK_HTML_ERR_COUNT
      || !error_names[code]) {
    return "unknown";
  }
  return error_names[code];
}
