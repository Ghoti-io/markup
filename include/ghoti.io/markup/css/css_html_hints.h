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

#ifndef GHOTI_IO_GMARK_CSS_CSS_HTML_HINTS_H
#define GHOTI_IO_GMARK_CSS_CSS_HTML_HINTS_H

#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_cssom_core.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_sheet.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file css_html_hints.h
 * @brief The presentational hints of the HTML Standard's Rendering section, as an opt-in of a CSSOM document, and the attribute parsing rules they use.
 *
 * `<table width=300 bgcolor=silver>`, `<font size=5>`, `<img width=100 height=50>`, `<ol start=5>`: the HTML Standard's Rendering section says which attributes of HTML elements are
 * **presentational hints**, which CSS properties they set and how their text is read. The library ships them as **opt-in**: without a call of
 * gmark_cssom_document_register_html_presentational_hints() no attribute of an HTML element changes any computed value.
 *
 * ## Where the hints are in the cascade
 *
 * "Some rules are intended for the author-level zero-specificity presentational hints part of the CSS cascade." The hints are the cascade's author presentational hint origin
 * (CSS Cascade 5, "Precedence of Non-CSS Presentational Hints"; css_cascade.h, GMARK_CSS_Cascade_Entry::presentational_hint): above the user and user-agent origins and below every
 * author declaration, with no specificity and in no layer, so that a rule as weak as `* { width: auto }` beats `width=300`. A hint is never `!important`. `revert` takes the hints
 * out with the author origin; `revert-layer` rolls back **to** them. `getComputedStyle()` shows them.
 *
 * ## What applies them
 *
 * The attributes of **HTML-namespace** elements only (the hints say nothing of SVG or of an element in no namespace; SVG's presentation attributes are css_presentation.h's).
 * They are read from the element interface when a style is computed, so a change of an attribute is seen when the document learns of the change (its `tree_version` hook, or
 * gmark_cssom_document_tree_changed()), as for any selector. Some hints read more than the element: `cellpadding` is the table's and applies to its cells, the border rules of a
 * table's cells depend on the table's `border`, the margins of `body` may come from the frame that holds the document, and `link`, `vlink` and `alink` of `body` set the
 * `LinkText`, `VisitedText` and `ActiveText` system colors of the whole document.
 *
 * The rules that are CSS in the Standard (`pre[wrap]`, `ol[type=a s]`, the `align`, `valign`, `rules` and `frame` of tables, ...) are the Standard's text, from the same pinned copy
 * as the user-agent sheet (css_html_ua.h, GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS); the rest, which the Standard states in prose, are in code.
 *
 * ## What is layout's
 *
 * Two things the section calls hints have no CSS value to carry them: "align descendants" (`<center>`, `<div align>`, `align` of table rows and cells) and the `align=middle` of an
 * image, which "aligns the vertical middle of the element with the parent element's baseline". The computed value of `text-align` is set as the Standard says; the rest is reported
 * by gmark_css_html_alignment(), for a layout.
 *
 * The documentation page `documentation/formats/css-html-presentational-hints.md` lists every hint of the pinned section and what became of it.
 */

/**
 * @struct GMARK_CSS_HTML_Hint_Options
 * @brief What the hints cannot read from the element interface. Zero it, set `size`, and set what applies.
 */
typedef struct {
  size_t size;                       ///< `sizeof` this struct as the caller's header has it. Required.
  /** The `marginwidth` attribute of the **container frame element** (the `frame` or `iframe` that holds this document), or NULL for none: it is the last source of the left and right
   *  margins of `body` ("the body element's container frame element's marginwidth attribute"). */
  const char * frame_marginwidth;
  size_t frame_marginwidth_length;   ///< Its length in bytes.
  /** The same for `marginheight`: the top and bottom margins. */
  const char * frame_marginheight;
  size_t frame_marginheight_length;  ///< Its length in bytes.
  /** The dimension attribute source of an `img` element: the element whose `width` and `height` the image has ("initially set to the element itself", and a `source` element of its
   *  `picture` once the image selection chose one that has them). Return NULL for the element itself. The handle returned is read through the element interface. NULL: every image
   *  is its own source. */
  GMARK_CSS_Element_Handle (*dimension_source)(void * user, GMARK_CSS_Element_Handle img);
  void * user;                       ///< Passed to `dimension_source`.
} GMARK_CSS_HTML_Hint_Options;

/**
 * @brief Apply the presentational hints of the HTML Standard to the documents' HTML elements: the opt-in.
 *
 * The Standard's rules written as CSS are compiled with the document's registry and allocator, and the attributes the prose of the section maps are read from each element as its
 * style is computed. Quirks mode is the document's (the `quirks` of its match options, else of its configuration): in it a table cell with `nowrap` and a `width` in pixels wraps.
 * The `link`, `vlink` and `alink` of `body` apply when the document computes with a context it makes itself; with a caller's compute context
 * (GMARK_CSSOM_Config::compute_context) the system colors are that context's environment's, and the caller applies them there if it wants them
 * (gmark_css_html_parse_legacy_color() reads the attribute). One `SHEET_ADDED` event with no sheet object is delivered.
 *
 * @param document The document. Not NULL.
 * @param options NULL for none. Copied, strings included.
 * @param outcome NULL, or the outcome of the change.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL `document`; options whose `size` is too small for `size` itself, or a length with no string); GMARK_CSS_E_INVALID_STATE (the hints
 *   are registered already); GMARK_CSS_E_REENTRANT; GMARK_CSS_E_OOM; the limits of the compile.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_register_html_presentational_hints(GMARK_CSSOM_Document * document, const GMARK_CSS_HTML_Hint_Options * options,
    GMARK_CSSOM_Outcome * outcome);

/**
 * @brief Take the hints out again.
 * @param document The document. Not NULL.
 * @param outcome NULL, or the outcome.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (NULL `document`); GMARK_CSS_E_NOT_FOUND (they are not registered); GMARK_CSS_E_REENTRANT.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_unregister_html_presentational_hints(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief The Standard's CSS rules that apply as presentational hints, added to a rule index of the caller's (for a caller with no CSSOM document).
 *
 * The rules go into the index's author presentational hint origin of the document context. The rest of the hints, the ones the Standard states in prose, are read from the
 * attributes by gmark_css_style_compute() with GMARK_CSS_STYLE_HTML_PRESENTATIONAL_HINTS (css_style.h). Both are needed for the whole of the hints; `link`, `vlink` and `alink`
 * of `body` are applied only by a CSSOM document.
 *
 * @param index An index that is not frozen. Not NULL.
 * @param allocator For the parse and compile of the sheet, or NULL.
 * @param result NULL, or filled.
 * @return The statuses of gmark_css_html_ua_sheet_new() and gmark_css_rule_index_add_sheet().
 */
GMARK_API GMARK_CSS_Status gmark_css_rule_index_add_html_presentational_hints(GMARK_CSS_Rule_Index * index, const GMARK_Allocator * allocator, GMARK_CSS_Rule_Index_Result * result);

/**
 * @brief Apply the presentational hints of MathML Core to the document's MathML elements: a second opt-in, beside the HTML one.
 *
 * MathML Core says of some attributes of MathML elements that "the user agent is expected to treat the attribute as a presentational hint", in the same author presentational hint origin
 * as HTML's (above the user and user-agent origins, below every author declaration, never `!important`):
 *
 * - on every MathML element: `dir` (`ltr` or `rtl`, ASCII case-insensitive) sets `direction`; `mathcolor` and `mathbackground`, a `<color>`, set `color` and `background-color`; `mathsize`,
 *   a `<length-percentage>`, sets `font-size`; `displaystyle` sets `math-style` (`true` is `normal`, `false` is `compact`); `scriptlevel` sets `math-depth` (`+U` is `add(U)`, `-U` is
 *   `add(-U)`, `U` is `U`, where U is ASCII digits);
 * - `mathvariant=normal` of `mi` sets `text-transform: none`;
 * - `width` of `mspace` and `mpadded` sets `width`, and `height` and `depth` of `mspace` set `height` (`calc(height + depth)` when both are given), each when it is a valid
 *   `<length-percentage>` and not a percentage (a calculation with a percentage in it is one).
 *
 * The values are the attributes' own text: a CSS-wide keyword or a substitution function in an attribute is no value. They are separate from the HTML hints because they belong to
 * MathML, which a document without HTML has: a caller that renders MathML registers these (and the CSS modules user-agent sheet, which holds MathML Core's user-agent sheet) without HTML's
 * legacy hints. A caller with no CSSOM document passes GMARK_CSS_STYLE_MATHML_PRESENTATIONAL_HINTS to gmark_css_style_compute() (css_style.h). One `SHEET_ADDED` event with no sheet
 * object is delivered. The documentation page `documentation/formats/css-html-presentational-hints.md` lists each sentence of the pinned MathML Core and what became of it.
 *
 * @param document The document. Not NULL.
 * @param outcome NULL, or the outcome of the change.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL `document`); GMARK_CSS_E_INVALID_STATE (registered already); GMARK_CSS_E_REENTRANT.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_register_mathml_presentational_hints(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief Take the MathML hints out again.
 * @param document The document. Not NULL.
 * @param outcome NULL, or the outcome.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (NULL `document`); GMARK_CSS_E_NOT_FOUND (they are not registered); GMARK_CSS_E_REENTRANT.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_unregister_mathml_presentational_hints(GMARK_CSSOM_Document * document, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief Say which of MathML 4's styling beyond MathML Core the document has: a third opt-in, of which nothing is in force until it is called.
 *
 * `GMARK_CSS_STYLE_MATHML_ACTION_SELECTION`: the child of `maction` that its `selection` names is shown. MathML 4 ("Bind Action to Sub-Expression"): `selection`, a positive integer, is the number of
 * the child an `maction` shows, from 1, which is the default. MathML Core does not define what the attribute does and its user-agent sheet shows the first child, as Chromium and Firefox do whatever
 * the attribute says. With this, a `selection` of 2 or more that is a child's number gives, in the author presentational hint origin, `display: none` to the first child and to the selected one the
 * `display` Core's user-agent sheet has for the element elsewhere (`block math`; `inline-table`, `table-row` and `table-cell` for `mtable`, `mtr` and `mtd`; `inline math` or `block math` for `math`).
 * The sheet hides the others already. A declaration of an author still wins. MathML 4 makes a value beyond the last child an error, and would have a renderer show an error message in place of the
 * expression. It gives no message, and here the first child is shown, as Core does; so it is with a value that is not ASCII digits (no white space is taken off it) or is zero. What changes the
 * attribute (a `toggle` that is clicked) is the caller's: gmark_cssom_document_tree_changed(), as for any attribute.
 *
 * `GMARK_CSS_STYLE_MATHML_CARRIES`: `mscarries`, the row of carries in elementary math, "sets displaystyle to false, and increments scriptlevel by 1", and its text is 0.6 of the size around it,
 * or its `scriptsizemultiplier` of it (a number, with no `-`; one on an ancestor is not read). They are `math-style: compact`, `math-depth: add(1)` and a percentage as `font-size`, in the author
 * presentational hint origin, and the `displaystyle`, `scriptlevel` and `mathsize` of the element win over them. In MathML Core it is an unknown element with no style of its own.
 *
 * It is separate from gmark_cssom_document_register_mathml_presentational_hints() and does not need it. A caller with no CSSOM document passes the same bits to gmark_css_style_compute(). One
 * `SHEET_ADDED` event with no sheet object is delivered, or `SHEET_REMOVED` where nothing was added; none where nothing changes.
 *
 * @param document The document. Not NULL.
 * @param extensions A set of the bits of GMARK_CSS_STYLE_MATHML_EXTENSIONS (css_style.h), in place of what was set before; 0 for MathML Core.
 * @param outcome NULL, or the outcome of the change.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL `document`, or a bit that is none of them); GMARK_CSS_E_REENTRANT.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_set_mathml_extensions(GMARK_CSSOM_Document * document, unsigned extensions, GMARK_CSSOM_Outcome * outcome);

/** @brief A horizontal alignment of the HTML `align` attribute. */
typedef enum {
  GMARK_CSS_HTML_ALIGN_NONE = 0,   ///< No instruction.
  GMARK_CSS_HTML_ALIGN_LEFT,       ///< Align to the line-left side.
  GMARK_CSS_HTML_ALIGN_CENTER,     ///< Align to the center.
  GMARK_CSS_HTML_ALIGN_RIGHT       ///< Align to the line-right side.
} GMARK_CSS_HTML_Align;

/** @brief What the `align` attribute of an element asks of a layout, beyond the computed values. */
typedef struct {
  /** "Align descendants": `center`; `div` with `align` `center`, `middle`, `left`, `right` or `justify` (which aligns descendants to the left); the same values on `thead`, `tbody`,
   *  `tfoot`, `tr`, `td` and `th`. The descendants aligned are "those that have both their margin-inline-start and margin-inline-end properties computing to a value other than auto,
   *  that are over-constrained and that have one of those two margins with a used value forced to a greater value, and that do not themselves have an applicable align attribute"; the
   *  most deeply nested such element wins. */
  GMARK_CSS_HTML_Align descendants;
  /** `align=center` or `align=middle` on `embed`, `iframe`, `img`, `object` or an image button: the vertical middle of the element sits on the parent's baseline. No CSS value of
   *  `vertical-align` says this; the computed value of `vertical-align` is not changed by it. */
  bool middle_on_baseline;
  /** The element has an `align` attribute with a value the Standard gives a meaning to on this element: an applicable `align` attribute, which keeps it from being aligned by an
   *  ancestor. */
  bool applicable_align;
} GMARK_CSS_HTML_Alignment;

/**
 * @brief The alignment instructions of an element's `align` attribute (and of `center`).
 *
 * Pure: reads the element through the interface, and says nothing about an element that is not in the HTML namespace.
 *
 * @param iface The element interface. Not NULL; it needs `local_name`, `namespace_uri` and `attribute`.
 * @param element The element. Not NULL.
 * @param out Receives the instructions (zeroed first). Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument); GMARK_CSS_E_UNSUPPORTED (a callback is absent).
 */
GMARK_API GMARK_CSS_Status gmark_css_html_alignment(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, GMARK_CSS_HTML_Alignment * out);

/** @name The HTML Standard's rules for parsing the values of attributes (Common microsyntaxes)
 * The text is UTF-8 and need not be terminated. A number of digits beyond what the result type holds is saturated at its largest value (the Standard has no bound).
 *  @{ */

/**
 * @brief The rules for parsing integers.
 * @return false for an error; else `*out` (saturated to the range of `int32_t`). `out` may be NULL.
 */
GMARK_API bool gmark_css_html_parse_integer(const char * text, size_t length, int32_t * out);

/** @brief The rules for parsing non-negative integers (`-0` is 0; a negative number is an error). */
GMARK_API bool gmark_css_html_parse_non_negative_integer(const char * text, size_t length, int32_t * out);

/**
 * @brief The rules for parsing dimension values, or, with `nonzero`, the rules for parsing nonzero dimension values.
 * @param text The attribute's value.
 * @param length Its length.
 * @param nonzero A value of zero is an error.
 * @param value NULL, or receives the number (at least 0).
 * @param percentage NULL, or receives whether it is a percentage.
 * @return false for failure.
 */
GMARK_API bool gmark_css_html_parse_dimension(const char * text, size_t length, bool nonzero, double * value, bool * percentage);

/**
 * @brief The rules for parsing a legacy color value (`bgcolor`, `text`, `color`: `"chucknorris"` is a color).
 * @return false for failure (the empty string and `transparent`); else `rgb`, 0 to 255 each. `rgb` may be NULL.
 */
GMARK_API bool gmark_css_html_parse_legacy_color(const char * text, size_t length, uint8_t rgb[3]);

/**
 * @brief The rules for parsing a legacy font size (`<font size>`).
 * @return false when there is no presentational hint; else `*size`, 1 to 7 (`x-small` to `xxx-large`). `size` may be NULL.
 */
GMARK_API bool gmark_css_html_parse_legacy_font_size(const char * text, size_t length, int * size);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* GHOTI_IO_GMARK_CSS_CSS_HTML_HINTS_H */
