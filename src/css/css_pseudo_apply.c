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
 * Which properties apply to ::first-line, ::first-letter and ::marker. A declaration of a property that does not apply to the pseudo-element a rule styles takes no part in the
 * cascade of the pseudo-element, so its computed value is the inherited or the initial one, as if nothing had been declared. The rule is the specifications' and is the same for
 * every consumer of the rule index (the computed style and the cascaded view alike).
 *
 * ::first-line (CSS Pseudo-Elements 4, "Styling the ::first-line Pseudo-element"): "The following CSS properties apply to a ::first-line pseudo-element": all font properties,
 * color and opacity, all background properties, the typesetting properties that apply to inline elements (every property of CSS Text), all text decoration properties, ruby-position
 * and the inline layout properties that apply to inline elements; "User agents may apply other properties as well except for the following excluded properties: writing-mode,
 * direction, text-orientation". The text lets a user agent apply others, so a property it does not list is denied only where Chromium and Firefox both leave it unapplied
 * (tools/conformance/css_pseudo_answers.jsonl, recorded by tools/oracle/css_pseudo_record.py): display, the positioning and box properties, margin, padding and border, transforms,
 * transitions and animations, the layout of the flex, grid, multi-column and table models, lists, and the rest of the list below. Where both browsers leave a typesetting
 * property of CSS Text or an emphasis property unapplied (white-space, text-wrap, word-break, hyphens, tab-size, line-break, overflow-wrap, text-emphasis, ruby-align), so does this
 * library, on ::first-line and ::first-letter, although the text lists them: web-platform-tests asks it of word-break (first-line-allowed-properties.html, first-letter-allowed-properties.html). A
 * property one of the browsers applies or does not know (hyphenate-character, text-autospace, text-justify, text-spacing-trim, text-emphasis-skip) stays as the text has it, and so does a
 * property of a marker, except text-autospace and ruby-align, which neither browser applies to one. A shorthand and `all` set only the longhands that apply (css_cascade.c), as in both browsers.
 *
 * ::first-letter ("Styling the First-Letter Pseudo-elements"): the same families, "margin and padding properties" and "border properties and box-shadow"; float is applied by both
 * browsers. The positioning, size, transform, transition, animation and layout-model properties are denied.
 *
 * ::marker (CSS Lists 3, "Properties Applying to ::marker"): "only the following CSS properties actually apply to a marker box: the text-combine-upright, unicode-bidi, and
 * direction properties, the content property, all animation and transition properties", and "Inheritable properties that apply to text can be set on the ::marker pseudo-element".
 * "UAs may either treat such properties as not applying, or enforce their value or inheritance from the originating element", so a property that is not inherited and is not in the
 * list is denied, and so are the inherited properties that do not apply to text (the list, table and block-level text properties) that the browsers leave unapplied.
 * CSS Inline 3 extends the list, as the Note of that section expects ("future specifications will extend this list of properties"): 'initial-letter', 'initial-letter-align' and
 * 'initial-letter-wrap' have "Applies to: certain inline-level boxes and ::first-letter and inside ::marker boxes", and its "Applicability" section says that the property "applies
 * not just to the CSS-defined ::first-letter pseudo-element, but also to list-style-position/inside-positioned ::marker pseudo-elements". Lists 3 leaves the choice to the user agent
 * ("UAs may either treat such properties as not applying"), Inline 3 says that these apply, so Inline 3 decides; and only to a marker whose originating element has
 * `list-style-position: inside` (an outside marker is not an inline-level box at the start of a line). Neither browser applies them to a marker (initial-letter is Chromium's alone, and
 * not on a marker), which tools/conformance/CSS_PSEUDO_SERVED records.
 *
 * ::placeholder (CSS Pseudo-Elements 4, "Placeholder Pseudo-element"): "All properties that apply to the ::first-line pseudo-element also apply to the ::placeholder pseudo-element,
 * except those defined in CSS-INLINE-3", which are denied here whatever the browsers do (Chromium applies some); the rest follows ::first-line, the browsers being the judge of what a
 * user agent that "may apply other properties" does not.
 *
 * The properties whose own "Applies to" line names pseudo-elements are the ones the pinned data says outright (tools/css/check-pseudo-applies-to.py reads them from the pinned property
 * data and drafts and requires a line of tools/conformance/CSS_PSEUDO_APPLIES_TO for each, with the test that shows it): `content` (tree-abiding pseudo-elements, so not ::first-line
 * and ::first-letter), `string-set` and `flow-into` (no pseudo-element), `copy-into` (not ::first-line or ::first-letter), `link-parameters` and custom properties (every one),
 * `user-select` ("optionally" ::before and ::after, which the browsers do not apply to the rest) and the three of Inline 3 above.
 *
 * tools/css/check-pseudo-apply.py holds this table to the record of the two browsers and to the sentences above.
 */

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "css_registry_internal.h"
#include "css_selector_internal.h"

#include "css_pseudo_apply.h"

enum {
  FL = 1u,  /* ::first-line */
  LT = 2u,  /* ::first-letter */
  MK = 4u,  /* ::marker */
  PH = 8u   /* ::placeholder */
};

typedef struct {
  const char * name;
  bool prefix;       /* the name is the start of the property's */
  unsigned kinds;    /* the pseudo-elements it is denied for */
} deny_row;

/* The rows are the properties both browsers leave unapplied (css_pseudo_answers.jsonl), grouped by what they are. */
static const deny_row DENY[] = {
  /* the box: display, positioning, size, margin, padding, border, outline, overflow */
  {"display", false, FL | LT | MK | PH},
  {"position", false, FL | LT | MK | PH},
  {"top", false, FL | LT | MK | PH},
  {"right", false, FL | LT | MK | PH},
  {"bottom", false, FL | LT | MK | PH},
  {"left", false, FL | LT | MK | PH},
  {"inset", true, FL | LT | MK | PH},
  {"clear", false, FL | LT | MK | PH},
  {"z-index", false, FL | LT | MK | PH},
  {"width", false, FL | LT | MK | PH},
  {"height", false, FL | LT | MK | PH},
  {"min-", true, FL | LT | MK | PH},
  {"max-", true, FL | LT | MK | PH},
  {"box-sizing", false, FL | LT | MK | PH},
  {"aspect-ratio", false, FL | LT | MK | PH},
  {"float", false, FL | MK | PH},
  {"margin", true, FL | MK | PH},
  {"padding", true, FL | MK | PH},
  {"border", true, FL | MK | PH},
  {"border-collapse", false, LT},
  {"outline", true, FL | LT | MK | PH},
  {"overflow", true, FL | LT | MK | PH},
  {"text-overflow", false, FL | LT | MK | PH},
  {"box-shadow", false, MK},
  /* transforms, transitions, animations (a marker takes the last two) */
  {"transform", true, FL | LT | MK | PH},
  {"translate", false, FL | LT | MK | PH},
  {"rotate", false, FL | LT | MK | PH},
  {"scale", false, FL | LT | MK | PH},
  {"perspective", true, FL | LT | MK | PH},
  {"transition", true, FL | LT | PH},
  {"animation", true, FL | LT | PH},
  /* the layout models: flex, grid, alignment, multi-column, table, list */
  {"flex", true, FL | LT | MK | PH},
  {"-webkit-box-", true, FL | LT | MK | PH},
  {"order", false, FL | LT | MK | PH},
  {"align-", true, FL | LT | MK | PH},
  {"justify-", true, FL | LT | MK | PH},
  {"place-", true, FL | LT | MK | PH},
  {"gap", false, FL | LT | MK | PH},
  {"row-gap", false, FL | LT | MK | PH},
  {"column", true, FL | LT | MK | PH},
  {"grid", true, FL | LT | MK | PH},
  {"table-layout", false, FL | LT | MK | PH},
  {"caption-side", false, FL | LT | MK | PH},
  {"empty-cells", false, FL | LT | MK | PH},
  {"border-spacing", false, FL | MK | PH},
  {"list-style", true, FL | LT | MK | PH},
  {"counter-", true, FL | LT | MK | PH},
  /* what a pseudo-element's text does not take */
  {"text-align", true, FL | LT | MK},
  {"text-indent", false, FL | LT | MK | PH},
  {"white-space-collapse", false, FL | LT},
  {"text-wrap-mode", false, FL | LT},
  {"text-wrap-style", false, FL | LT},
  {"tab-size", false, FL | LT},
  {"hyphens", false, FL | LT},
  {"line-break", false, FL | LT},
  {"overflow-wrap", false, FL | LT},
  {"word-break", false, FL | LT},
  {"text-autospace", false, MK},
  {"text-emphasis-style", false, FL | LT},
  {"text-emphasis-color", false, FL | LT},
  {"text-emphasis-position", false, FL | LT},
  {"ruby-align", false, FL | LT | MK},
  {"cursor", false, FL | LT | PH},
  {"quotes", false, FL | LT | PH},
  {"content", false, FL | LT},   /* css-content: "tree-abiding pseudo-elements", and ::placeholder is one; Chromium applies it, Firefox does not, the draft decides */
  {"pointer-events", false, FL | LT | MK | PH},
  {"user-select", false, FL | LT | MK | PH},
  {"filter", false, FL | LT | MK | PH},
  {"clip-path", false, FL | LT | MK | PH},
  {"mask", true, FL | LT | MK | PH},
  {"mix-blend-mode", false, FL | LT | MK | PH},
  {"isolation", false, FL | LT | MK | PH},
  {"will-change", false, FL | LT | MK | PH},
  {"contain", true, FL | LT | MK | PH},
  {"resize", false, FL | LT | MK | PH},
  {"object-fit", false, FL | LT | MK | PH},
  {"scroll", true, FL | LT | MK | PH},
  {"appearance", false, FL | LT | MK | PH},
  {"accent-color", false, FL | LT | MK | PH},
  /* Copy Into (CSS GCPM 4): "all elements and pseudo-elements, but not ::first-line or ::first-letter" */
  {"copy-into", false, FL | LT},
  /* CSS Inline 3's properties: "All properties that apply to the ::first-line pseudo-element also apply to the ::placeholder pseudo-element, except those defined in CSS-INLINE-3" (CSS Pseudo-Elements 4) */
  {"line-height", false, PH},
  {"vertical-align", false, PH},
  {"baseline-shift", false, PH},
  {"baseline-source", false, PH},
  {"alignment-baseline", false, PH},
  {"dominant-baseline", false, PH},
  {"line-fit-edge", false, PH},
  {"text-box", true, PH},
  {"inline-sizing", false, PH},
  {"initial-letter", true, FL | PH},
  /* the writing modes: "the following excluded properties: writing-mode, direction, text-orientation", and the two the browsers leave out */
  {"writing-mode", false, FL | LT | MK | PH},
  {"direction", false, FL | LT | PH},
  {"text-orientation", false, FL | LT | PH},
  {"unicode-bidi", false, FL | LT | PH},
  {"text-combine-upright", false, FL | LT | PH},
  {"ruby-position", false, LT | MK},
  /* inherited, and not text: a marker leaves these to the list item */
  {"text-underline-position", false, MK},
  {"text-justify", false, MK},
  {"visibility", false, MK},
  {"opacity", false, MK},
  {"vertical-align", false, MK},
  {"line-fit-edge", false, MK},
  {"inline-sizing", false, MK},
  {"text-box-edge", false, MK},
  {"text-decoration", true, MK},
  {"background", true, MK},
};

static bool starts(const char * name, size_t n, const char * p) {
  const size_t pl = strlen(p);
  return n >= pl && memcmp(name, p, pl) == 0;
}

/* a name a prefix row reaches that applies all the same */
static bool exempt(const char * name, size_t n) {
  if (n == 24 && memcmp(name, "text-decoration-skip-ink", 24) == 0) {
    /* inherited and about text, so "Inheritable properties that apply to text can be set on the ::marker pseudo-element" (CSS Lists 3): Chromium applies it, Firefox leaves it; the served
       text decides. The "text-decoration" row of ::marker is for the properties that are not inherited. */
    return true;
  }
  return n == 13 && memcmp(name, "overflow-wrap", 13) == 0;   /* a typesetting property of CSS Text, which the "overflow" row reaches by its prefix; it has a row of its own */
}

/* what a marker box applies whether or not it is inherited: the list of CSS Lists 3, and the properties whose own "Applies to" names every pseudo-element (Lists 3 expects that "future
   specifications will extend this list"): link-parameters ("all elements and pseudo-elements", CSS Link Parameters 1) and copy-into ("all elements and pseudo-elements, but not ::first-line or
   ::first-letter", CSS GCPM 4) */
static bool marker_listed(const char * name, size_t n) {
  return (n == 15 && memcmp(name, "link-parameters", 15) == 0) || (n == 9 && memcmp(name, "copy-into", 9) == 0) || starts(name, n, "animation") || starts(name, n, "transition") || (n == 7 && memcmp(name, "content", 7) == 0) || (n == 12 && memcmp(name, "unicode-bidi", 12) == 0) ||
         (n == 20 && memcmp(name, "text-combine-upright", 20) == 0) || (n == 9 && memcmp(name, "direction", 9) == 0);
}

/* what CSS Inline 3 says applies to a marker box inside: initial-letter, initial-letter-align and initial-letter-wrap */
static bool marker_inline_listed(const char * name, size_t n) {
  return starts(name, n, "initial-letter") && (n == 14 || (n == 20 && memcmp(name, "initial-letter-align", 20) == 0) || (n == 19 && memcmp(name, "initial-letter-wrap", 19) == 0));
}

static unsigned kind_of(unsigned pseudo) {
  switch (pseudo) {
  case GMARK_CSS_SEL_PE_FIRST_LINE:
  case GMARK_CSS_SEL_PE_FIRST_LINE_LEGACY:
    return FL;
  case GMARK_CSS_SEL_PE_FIRST_LETTER:
  case GMARK_CSS_SEL_PE_FIRST_LETTER_LEGACY:
    return LT;
  case GMARK_CSS_SEL_PE_MARKER:
    return MK;
  case GMARK_CSS_SEL_PE_PLACEHOLDER:
    return PH;
  default:
    return 0;
  }
}

/* the properties that apply to elements and to no pseudo-element at all: string-set ("all elements, but not pseudo-elements", CSS Content 3) and flow-into ("All elements, but not
   pseudo-elements such as ::first-line, ::first-letter, ::before or ::after", CSS Regions 1) */
static bool element_only(const char * name, size_t n) {
  return (n == 10 && memcmp(name, "string-set", 10) == 0) || (n == 9 && memcmp(name, "flow-into", 9) == 0);
}

bool css_pseudo_applies(unsigned pseudo, const GMARK_CSS_Property_Info * info, bool marker_inside) {
  if (pseudo && info && info->name && !(info->flags & GMARK_CSS_PROP_CUSTOM) && element_only(info->name, info->name_length)) {
    return false;
  }
  if (pseudo == GMARK_CSS_SEL_PE_NTH_FRAGMENT_FN && info && info->name && info->name_length == 7 && memcmp(info->name, "content", 7) == 0) {
    /* Overflow 5: "Styling an ::nth-fragment() pseudo-element with the content property has no effect; the computed value of content for the fragment box remains the same as the computed
       value of content for the element." */
    return false;
  }
  const unsigned kind = kind_of(pseudo);
  if (!kind || !info || !info->name || (info->flags & GMARK_CSS_PROP_CUSTOM)) {
    return true;
  }
  const char * name = info->name;
  const size_t n = info->name_length;
  if (kind == MK) {
    if (marker_listed(name, n)) {
      return true;
    }
    if (marker_inline_listed(name, n)) {
      /* the two that inherit would otherwise pass the table below, so an outside marker is told here */
      return marker_inside;
    }
    /* what is not listed and not inherited does not apply to a marker box ("Inheritable properties that apply to text" are the others) */
    if (info->inherited == GMARK_CSS_INHERIT_NO) {
      return false;
    }
  }
  for (size_t i = 0; i < sizeof DENY / sizeof DENY[0]; i++) {
    const deny_row * r = &DENY[i];
    if (!(r->kinds & kind)) {
      continue;
    }
    const size_t rl = strlen(r->name);
    if (r->prefix ? starts(name, n, r->name) : (n == rl && memcmp(name, r->name, rl) == 0)) {
      if (r->prefix && exempt(name, n)) {
        continue;
      }
      return false;
    }
  }
  return true;
}
