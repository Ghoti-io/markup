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

#ifndef GHOTI_IO_GMARK_CSS_CSS_HTML_HINTS_INTERNAL_H
#define GHOTI_IO_GMARK_CSS_CSS_HTML_HINTS_INTERNAL_H

#include <ghoti.io/markup/css/css_html_hints.h>
#include <ghoti.io/markup/macros.h>

/// One hint of an element: the declaration `property: value`. `literal` asks for a value of the property's own grammar, with no CSS-wide keyword and no substitution
/// function (the attribute's text is the value: `font face`). `attribute` names the attribute the hint came from, for a diagnostic.
typedef struct {
  const char * property;
  const char * value;
  size_t length;
  const char * attribute;
  bool literal;
} css_html_hint;

typedef GMARK_CSS_Status (*css_html_hint_sink)(void * user, const css_html_hint * hint);

/// The hints the Standard's prose gives for the element's attributes (the rules it writes as CSS are in the rule index), to `sink` in the order of the section.
/// `options` may be NULL. On GMARK_CSS_E_UNSUPPORTED `*callback` names the callback of the table that is absent.
GMARK_CSS_Status css_html_hints_element(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_CSS_HTML_Hint_Options * options, bool quirks,
    const GMARK_Allocator * allocator, css_html_hint_sink sink, void * user, const char ** callback);

/// The presentational hints of MathML Core for the attributes of a MathML element (css_mathml_hints.c), to `sink`: the global attributes (`dir`, `mathcolor`, `mathbackground`,
/// `mathsize`, `displaystyle`, `scriptlevel`), then the element's own (`mathvariant` of `mi`, `width`, `height` and `depth` of `mspace`, `width` of `mpadded`). Nothing for an element of
/// another namespace. `registry` checks the values that must be a `<length-percentage>`. On GMARK_CSS_E_UNSUPPORTED `*callback` names the callback of the table that is absent.
GMARK_CSS_Status css_mathml_hints_element(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_CSS_Registry * registry, const GMARK_Allocator * allocator,
    css_html_hint_sink sink, void * user, const char ** callback);

/// The hints of MathML 4 that are none of Core's, those `extensions` (of GMARK_CSS_STYLE_MATHML_EXTENSIONS) has. The `display` of a child of `maction` whose `selection` is another child than the first: `none` for the first, its own `display` for the selected one, nothing for the others. And the
/// `math-style`, `math-depth` and `font-size` of `mscarries`, which Core's hints, given after them, override.
/// On GMARK_CSS_E_UNSUPPORTED `*callback` names the callback of the table that is absent.
GMARK_CSS_Status css_mathml_extension_element(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, unsigned extensions, const GMARK_Allocator * allocator,
    css_html_hint_sink sink, void * user, const char ** callback);

/// "Rules marked 'only if border is not equivalent to zero' ... apply only if the border attribute ... is not only present but, when parsed using the rules for parsing non-negative
/// integers, is also found to have a value other than zero or to generate an error": whether the nearest `table` that is `element` or an ancestor of it has such a `border`.
GMARK_CSS_Status css_html_hints_table_has_border(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, bool * out, const char ** callback);

/// The copy of the options a CSSOM document keeps: the strings are the copy's own.
typedef struct {
  GMARK_CSS_HTML_Hint_Options options;
  char * strings;
} css_html_hint_config;

/// Read the caller's options (NULL: none; a struct of an older size has no later fields) into `out`.
GMARK_CSS_Status css_html_hint_config_set(css_html_hint_config * out, const GMARK_CSS_HTML_Hint_Options * options, const GMARK_Allocator * allocator);
void css_html_hint_config_free(css_html_hint_config * config, const GMARK_Allocator * allocator);

/// Add the compiled sheet of the Standard's hint rules to an index, in the author presentational hint origin (gmark_css_rule_index_add_html_presentational_hints() compiles one and calls this).
GMARK_CSS_Status css_rule_index_add_hint_sheet(GMARK_CSS_Rule_Index * index, GMARK_CSS_Sheet * sheet, GMARK_CSS_Rule_Index_Result * result);

/// The colors `link`, `vlink` and `alink` of a `body` element give the `LinkText`, `VisitedText` and `ActiveText` system colors of its document.
typedef struct {
  bool has[3];
  uint8_t rgb[3][3];
} css_html_link_colors;

/// The body element of the document `element` is in (HTML, "The body element"): the first `body` or `frameset` child of its root element, NULL when there is none. `*callback` names what failed.
GMARK_CSS_Status css_html_document_body(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_Allocator * allocator, GMARK_CSS_Element_Handle * body,
    const char ** callback);

/// The link colors of the document `element` is in: those of the first `body` or `frameset` child of its root element, if that is a `body`.
GMARK_CSS_Status css_html_hints_link_colors(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_Allocator * allocator, css_html_link_colors * out,
    const char ** callback);

/// The color of a system color the link colors set, as `resolve_color` gives one (0 to 255, alpha 1); `name` is compared ASCII case-insensitively. false when they say nothing of it.
bool css_html_link_color(const css_html_link_colors * colors, const char * name, size_t length, double rgba[4]);

#endif
