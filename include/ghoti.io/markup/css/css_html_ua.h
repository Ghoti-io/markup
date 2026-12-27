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
#include <ghoti.io/markup/css/css_computed.h>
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
 * | GMARK_CSS_HTML_UA_DETAILS_SHADOW | the `:host` rules of the shadow tree of `details`, as written (no `@namespace`) | **not registrable**: they are the sheet of that tree, not of a document |
 * | GMARK_CSS_HTML_UA_CSS_MODULES | not the Standard's: the rules that the CSS modules state for a user agent's sheet | user-agent origin, beside the standard sheet |
 *
 * ## The rules of the CSS modules
 *
 * Several CSS modules state user-agent rules of their own that the Rendering section does not repeat: the `::marker` rule of CSS Lists 3 and the global view transition style sheet of CSS View Transitions 2 and the `::backdrop` and `overlay` rules of CSS Positioned Layout 4 among them. They are one more sheet,
 * GMARK_CSS_HTML_UA_CSS_MODULES, written from the pinned drafts by the same generator, with namespaces of its own (it styles HTML, SVG and MathML elements, and `::marker` of any element; MathML Core's whole user-agent sheet is in it, and the color and the cursor of a MathML link). It
 * is separate so that the standard sheet stays what the Standard says; a caller that renders HTML registers both, and one that renders SVG alone may register this one. Neither
 * sheet has a rule the other contradicts, so the order of the two registrations does not matter. The documentation (documentation/formats/css-html-ua-sheet.md) lists every
 * place of the drafts that speaks of a user-agent sheet and what became of it.
 *
 * `rt` and `rtc` have `text-indent: 0`, so that the indent of what holds a ruby does not move its annotations. One rule departs from CSS Ruby 1's Appendix A.1, as browsers
 * do: neither `rt` nor `rtc` has `text-justify: ruby`, which takes away the justification opportunities at spaces.
 *
 * ## Rules the Standard states in prose
 *
 * The section says some user-agent rules in sentences. With the standard sheet in the user-agent origin, a `th` whose parent's `text-align` is initial is centred, and (a rule of the sheet's
 * text) an `input` in the Text state with `dir=auto` has `unicode-bidi: plaintext`. With the quirks sheet there too, the margin collapsing quirks hold, which ask the element interface for
 * `substantial_siblings` and `child_content`. The first and the last are declarations the cascade makes for the element when the rule index holds a sheet the library compiled
 * (gmark_css_html_ua_sheet_new()); gmark_css_html_ua_sheet_text() does not have them.
 *
 * ## `details` and `summary`
 *
 * The shadow tree of `details` (HTML, "The details and summary elements") is not in a caller's tree. Its effects reach a consumer three ways. The standard sheet styles `details`, its first
 * `summary` (a list item with a disclosure marker) and, from the Standard's prose, the `::details-content` pseudo-element: `display: block`, and `content-visibility: hidden` while there is no
 * `open` attribute. A child of an HTML `details` other than that first `summary` inherits from `::details-content` (gmark_cssom_document_computed_style() and `getComputedStyle()` do it,
 * whether or not the sheet is registered), and the pseudo-element is a query container of those children (css_container.h). A `details` with no `summary` child shows a default summary: gmark_cssom_document_html_default_summary_style() gives its style, and gmark_cssom_document_html_default_summary_style_with_parents() gives it with the parents of a caller's layout.
 *
 * The caller decides what the conditions are (the document's mode, its encoding): the library has no document-mode state to read here, and a second source of the same fact would be one
 * that can disagree. A kind that cannot be registered is still available as text (gmark_css_html_ua_sheet_text()) and as a compiled sheet (gmark_css_html_ua_sheet_new()); the
 * presentational hints have an opt-in of their own (css_html_hints.h), and a caller applies the widget rules when its control is in that state.
 *
 * ## What the library does not parse, and the report
 *
 * The Standard's CSS is written for engines that implement the newest modules. Every rule is given to this library's parser and compile, and nothing is dropped before: a construct the
 * library does not support is dropped by the compile, as it is from any sheet, and is **counted and kept** in the sheet's diagnostics (gmark_css_sheet_diagnostic()) and in the
 * @ref GMARK_CSS_HTML_UA_Report. The unsupported constructs of the pinned text are listed in the library's documentation (documentation/formats/css-html-ua-sheet.md) and a test
 * keeps the list equal to what the sheet gives.
 */

/** @brief Which of the Standard's sheets. See the table above. */
typedef enum {
  GMARK_CSS_HTML_UA_STANDARD = 0,           ///< The rules with no condition.
  GMARK_CSS_HTML_UA_QUIRKS,                 ///< The rules for a document in quirks mode.
  GMARK_CSS_HTML_UA_ISO_8859_8,             ///< The rules for a document whose character encoding is ISO-8859-8.
  GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS,   ///< The rules that apply as presentational hints (not a user-agent sheet).
  GMARK_CSS_HTML_UA_WIDGET_STATE,           ///< The rules for a form control in a rendering state (not a user-agent sheet).
  GMARK_CSS_HTML_UA_DETAILS_SHADOW,         ///< The `:host` rules of the shadow tree of `details` (not a sheet of a document: they have no `@namespace`).
  GMARK_CSS_HTML_UA_CSS_MODULES,            ///< The user-agent rules that the CSS modules state (not the HTML Standard's).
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
 * @param kind GMARK_CSS_HTML_UA_STANDARD, GMARK_CSS_HTML_UA_QUIRKS, GMARK_CSS_HTML_UA_ISO_8859_8 or GMARK_CSS_HTML_UA_CSS_MODULES: the kinds that are user-agent rules.
 * @param out NULL, or receives the compiled sheet (an owner reference for the caller, which frees it with gmark_css_sheet_free(); the document holds its own) to unregister it by or to
 *   read its diagnostics. Written only on success.
 * @param outcome NULL, or the outcome of the registration (gmark_cssom_document_register_sheet()).
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL `document`, a `kind` that is none or is not a user-agent kind); the statuses of gmark_css_html_ua_sheet_new() and of
 *   gmark_cssom_document_register_sheet().
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_register_html_ua_sheet(GMARK_CSSOM_Document * document, GMARK_CSS_HTML_UA_Kind kind, GMARK_CSS_Sheet ** out, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief The computed style of the *default summary* of a `details` element: the `summary` its shadow tree shows when it has no `summary` child (HTML, "The details and summary elements").
 *
 * The default summary is no element of the caller's tree, so a consumer that lays out a `details` with no HTML `summary` child asks here for the style of the box it makes for it, and puts a text
 * of its own in it (the Standard leaves the text to the implementation). The cascade is that of a `summary` with no attributes in the shadow tree: the declarations of the Standard's
 * rules for a bare `summary`, then the shadow tree's `:host summary` rules (`list-style-type: disclosure-open` when the `details` has an `open` attribute). It inherits from the `details`, and
 * no sheet of the document reaches it. The user-agent sheet need not be registered: these rules belong to the shadow tree. The `::marker` of it inherits from it.
 *
 * A `details` that has a `summary` child shows the first of them instead, and the caller does not ask; the function does not look. That child comes first, and the other children are the
 * contents of the `::details-content` pseudo-element, whose style gmark_cssom_document_computed_style() gives.
 *
 * @param document The document. Not NULL; it needs an element interface with `local_name`, `namespace_uri` and `attribute`.
 * @param details An HTML `details` element. Not NULL.
 * @param pseudo NULL or empty for the default summary, or `"::marker"`.
 * @param pseudo_length Its length.
 * @param out Receives a style the caller releases with gmark_css_computed_free(); NULL (with GMARK_CSS_OK) when the `details` has no computed style (it is not rendered) or `pseudo` is another
 *   pseudo-element or not one. Written only on success.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, an element that is not an HTML `details`); GMARK_CSS_E_UNSUPPORTED (no element interface, a callback it lacks); the statuses of
 *   gmark_cssom_document_computed_style().
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_html_default_summary_style(GMARK_CSSOM_Document * document, const void * details, const char * pseudo, size_t pseudo_length,
    GMARK_CSS_Computed_Style ** out);

/**
 * @brief gmark_cssom_document_html_default_summary_style() with the parents of the caller's layout: the default summary of a `details` as gmark_cssom_document_computed_style_with_parents()
 * gives an element's style.
 *
 * The default summary inherits from the `details` (through the shadow tree's first slot, which has `display: contents`), and its `::marker` from it. A consumer whose layout puts the
 * summary somewhere that style is not what it inherits from passes the style it does inherit from: `parent` stands for the `details` when the summary is asked for and for the summary
 * when its `::marker` is. The default summary is the first box in the `details`, so it is on the first formatted line of the `details` when one applies: `first_line_parent` is then the
 * style of that line (`Ln` of gmark_cssom_document_computed_style_with_parents()), whose inherited properties but `writing-mode`, `direction` and `text-orientation` it takes, as
 * a child on the line takes them. The cascade is the default summary's own, whatever the parents: the Standard's rules for a bare `summary` and the shadow tree's.
 *
 * The result is not cached and has no version of its own, as for gmark_cssom_document_computed_style_with_parents(): it is a function of the state that
 * gmark_cssom_document_computed_style_document_version() counts, the `details`, the pseudo-element and the values of the given styles.
 *
 * @param document As for gmark_cssom_document_html_default_summary_style(). @param details The same. @param pseudo The same. @param pseudo_length The same.
 * @param parent A style made by the document's compute context, or NULL for the `details` (the summary's own, for `::marker`). Not kept; the caller still owns it.
 * @param first_line_parent The same, or NULL where no `::first-line` applies.
 * @param out As for gmark_cssom_document_html_default_summary_style(). With both parents NULL the call is that function.
 * @return As gmark_cssom_document_html_default_summary_style(). GMARK_CSS_E_INVALID also: a style of another compute context, which a style read before the document's `@property` or
 *   `@function` rules changed is (read it again).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_html_default_summary_style_with_parents(GMARK_CSSOM_Document * document, const void * details, const char * pseudo, size_t pseudo_length,
    const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * first_line_parent, GMARK_CSS_Computed_Style ** out);

#ifdef __cplusplus
}
#endif

#endif /* GHOTI_IO_GMARK_CSS_CSS_HTML_UA_H */
