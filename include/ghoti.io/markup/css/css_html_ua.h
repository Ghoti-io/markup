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

#ifndef GHOTI_IO_GMARK_CSS_CSS_HTML_UA_H
#define GHOTI_IO_GMARK_CSS_CSS_HTML_UA_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_cssom_core.h>
#include <ghoti.io/markup/css/css_registry.h>
#include <ghoti.io/markup/css/css_sheet.h>
#include <ghoti.io/markup/macros.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file css_html_ua.h
 * @brief The user-agent style sheet of the HTML Standard's Rendering section, as an opt-in sheet.
 *
 * The HTML Standard's Rendering section gives, for the HTML elements, the CSS a user agent is "expected" to apply: `display: none` for `head` and `script`, `display: block` for `div`, the
 * margins of `p` and the headings, the list markers, the table display types, the default form control styles and more. The library ships it as **opt-in**: a document gets none of
 * it until the caller registers it, so a caller with its own user-agent sheet (the SVG sheet of a vector renderer, a test's) is not surprised by a second one. The text is not
 * written by hand: tools/css/gen-html-ua-sheet.py reads the Rendering section of the Standard at a pinned commit of whatwg/html (gmark_css_html_ua_commit()) and writes it into
 * the library, and a gate refuses a copy that is not what the pinned source gives.
 *
 * ## One copy for the computed style and for layout
 *
 * gmark_cssom_document_register_html_ua_sheet() registers the sheet as a user-agent-origin sheet of a CSSOM document (css_cssom_document.h), so the cascade, `getComputedStyle()` and a
 * layout that reads the document's computed styles see the same rules, from one compiled copy per document. The registered sheet loses to every user and author declaration, as a
 * user-agent sheet does (CSS Cascade 5, 6.1: "Normal user agent declarations" are the last of the origins), and `revert` on an author declaration rolls back to it.
 *
 * ## The kinds
 *
 * The Standard does not call a block of CSS "the user-agent sheet": a sentence before each says when its rules are expected to apply. The sentence decides the kind (the extractor's
 * documentation lists them), and each kind is a sheet of its own, in the order of the Standard, with the `@namespace` rule the Standard's blocks begin with (so a type selector matches
 * the HTML elements only):
 *
 * | Kind | Rules | Registered as |
 * |---|---|---|
 * | GMARK_CSS_HTML_UA_STANDARD | those with no condition | user-agent origin, always |
 * | GMARK_CSS_HTML_UA_QUIRKS | "In quirks mode, ..." | user-agent origin, for a document in quirks mode |
 * | GMARK_CSS_HTML_UA_ISO_8859_8 | "When the document's character encoding is ISO-8859-8" | user-agent origin, for such a document |
 * | GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS | "... as presentational hints" | **not registrable**: the hint origin of the cascade (css_cascade.h, `presentational_hint`) is not the user agent's |
 * | GMARK_CSS_HTML_UA_WIDGET_STATE | "... when being rendered as a drop-down box / with native, primitive or base appearance" | **not registrable**: conditioned on a state of the control that no selector says |
 *
 * The caller decides what the conditions are (the document's mode, its encoding): the library has no document-mode state to read here, and a second source of the same fact would be one
 * that can disagree. A kind that cannot be registered is still available as text (gmark_css_html_ua_sheet_text()) and as a compiled sheet (gmark_css_html_ua_sheet_new()), for a caller
 * that maps the attributes through its own presentational-hint table (css_presentation.h) or applies the widget rules when its control is in that state.
 *
 * ## What the library does not parse, and the report
 *
 * The Standard's CSS is written for engines that implement the newest modules. Every rule is given to this library's parser and compile, and nothing is dropped before: a construct the
 * library does not support is dropped by the compile, as it is from any sheet, and is **counted and kept** in the sheet's diagnostics (gmark_css_sheet_diagnostic()) and in the
 * @ref GMARK_CSS_HTML_UA_Report. The unsupported constructs of the pinned text are listed in the library's documentation (documentation/formats/html-ua-sheet.md) and a test
 * keeps the list equal to what the sheet gives.
 */

/** @brief Which of the Standard's sheets. See the table above. */
typedef enum {
  GMARK_CSS_HTML_UA_STANDARD = 0,           ///< The rules with no condition.
  GMARK_CSS_HTML_UA_QUIRKS,                 ///< The rules for a document in quirks mode.
  GMARK_CSS_HTML_UA_ISO_8859_8,             ///< The rules for a document whose character encoding is ISO-8859-8.
  GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS,   ///< The rules that apply as presentational hints (not a user-agent sheet).
  GMARK_CSS_HTML_UA_WIDGET_STATE,           ///< The rules for a form control in a rendering state (not a user-agent sheet).
  GMARK_CSS_HTML_UA_KIND_COUNT              ///< Not a kind: the number of them.
} GMARK_CSS_HTML_UA_Kind;

/** @brief What reading a sheet found: plain data, filled whatever happens. */
typedef struct {
  GMARK_CSS_Status status;     ///< What the call returned.
  size_t parse_errors;         ///< The parse errors of CSS Syntax in the text (0 for the pinned text: it is well-formed).
  size_t diagnostics;          ///< The rules and declarations the compile dropped: gmark_css_sheet_diagnostic_total() of the sheet.
  size_t rules;                ///< The records of the compiled sheet (gmark_css_sheet_record_count()).
} GMARK_CSS_HTML_UA_Report;

/**
 * @brief The text of one of the Standard's sheets, as the Standard wrote it (UTF-8, `\n` line ends, ends with a line end).
 *
 * @param kind Which.
 * @param length NULL, or receives the length in bytes (0 when `kind` is not one).
 * @return The text, static and terminated; NULL when `kind` is not a kind.
 */
GMARK_API const char * gmark_css_html_ua_sheet_text(GMARK_CSS_HTML_UA_Kind kind, size_t * length);

/** @brief How many blocks of the Standard's CSS the sheet was made from; 0 when `kind` is not a kind. */
GMARK_API size_t gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_Kind kind);

/** @brief The commit of whatwg/html the sheets were read from (40 hexadecimal digits). Static. */
GMARK_API const char * gmark_css_html_ua_commit(void);

/** @brief The SHA-256 of the pinned source file the sheets were read from (64 hexadecimal digits). Static. */
GMARK_API const char * gmark_css_html_ua_source_sha256(void);

/**
 * @brief Parse and compile one of the Standard's sheets against a registry.
 *
 * Nothing registers it: the result is a compiled sheet the caller owns, for any use of one (a rule index of its own, an inspection). A document gets it through
 * gmark_cssom_document_register_html_ua_sheet().
 *
 * @param registry The property registry the declarations resolve through. Not NULL; it must outlive the sheet.
 * @param kind Which.
 * @param allocator Every allocation of the parse and of the compile goes through it (the struct is copied; its `ctx` must outlive the sheet), or NULL: the default allocator for the parse and the registry's for the sheet.
 * @param out Receives the sheet (one owner; free it with gmark_css_sheet_free()). Not NULL; written only on success.
 * @param report NULL, or filled.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (NULL `registry` or `out`, a `kind` that is none); GMARK_CSS_E_OOM; the limits of the parse and compile.
 */
GMARK_API GMARK_CSS_Status gmark_css_html_ua_sheet_new(const GMARK_CSS_Registry * registry, GMARK_CSS_HTML_UA_Kind kind, const GMARK_Allocator * allocator, GMARK_CSS_Sheet ** out,
    GMARK_CSS_HTML_UA_Report * report);

/**
 * @brief Register one of the Standard's sheets as a user-agent-origin sheet of a document: the opt-in.
 *
 * The sheet is compiled with the document's registry and allocator and registered with gmark_cssom_document_register_sheet() (so the document's index takes it in order of registration, before the user
 * and author sheets, and one `SHEET_ADDED` event with no sheet object is delivered). Registering GMARK_CSS_HTML_UA_STANDARD first and GMARK_CSS_HTML_UA_QUIRKS after it puts the quirks
 * rules later in the user-agent origin, as the Standard says ("also expected to apply"). Take the sheet out again with gmark_cssom_document_unregister_sheet().
 *
 * @param document The document. Not NULL.
 * @param kind GMARK_CSS_HTML_UA_STANDARD, GMARK_CSS_HTML_UA_QUIRKS or GMARK_CSS_HTML_UA_ISO_8859_8: the kinds that are user-agent rules.
 * @param out NULL, or receives the compiled sheet (an owner reference for the caller, which frees it with gmark_css_sheet_free(); the document holds its own) to unregister it by or to
 *   read its diagnostics. Written only on success.
 * @param outcome NULL, or the outcome of the registration (gmark_cssom_document_register_sheet()).
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL `document`, a `kind` that is none or is not a user-agent kind); the statuses of gmark_css_html_ua_sheet_new() and of
 *   gmark_cssom_document_register_sheet().
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_register_html_ua_sheet(GMARK_CSSOM_Document * document, GMARK_CSS_HTML_UA_Kind kind, GMARK_CSS_Sheet ** out, GMARK_CSSOM_Outcome * outcome);

#ifdef __cplusplus
}
#endif

#endif /* GHOTI_IO_GMARK_CSS_CSS_HTML_UA_H */
