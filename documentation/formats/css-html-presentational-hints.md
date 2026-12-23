@page format_css_html_hints HTML presentational hints

# HTML presentational hints

`<table width=300 bgcolor=silver>`, `<font size=5>`, `<img width=100 height=50>`, `<ol start=5>`: the HTML Standard's Rendering section says which attributes of HTML elements are
**presentational hints**, what they set and how their text is read. The library applies them as an **opt-in**: without it no attribute of an HTML element changes a computed value.
Back to \ref markup_format_references "Formats". Include `<ghoti.io/markup/css.h>` (`css/css_html_hints.h`).

## Quick start

```c
#include <ghoti.io/markup/css.h>

/* A CSSOM document over a Markup page (css/css_cssom.h, css/css_markup.h) ... */

gmark_cssom_document_register_html_ua_sheet(document, GMARK_CSS_HTML_UA_STANDARD, NULL, NULL);   /* usually wanted too */
gmark_cssom_document_register_html_presentational_hints(document, NULL, NULL);

/* getComputedStyle() of <table width=300> now says "300px". */

gmark_cssom_document_unregister_html_presentational_hints(document, NULL);   /* the opt-out */
```

The two opt-ins are independent: the hints need no user-agent sheet, and the sheet applies no hint.

## The cascade

The hints are the author presentational hint origin of CSS Cascade 5: above the user and user-agent origins, below every author declaration (`* { width: auto }` beats `width=300`), never
important, in no layer and with no specificity. `revert` removes them with the author origin; `revert-layer` rolls back to them.

## When styles change

The attributes are read as a style is computed. A document with a tree-version hook (`gmark_cssom_markup_tree_version`) or told with `gmark_cssom_document_tree_changed()` sees an
attribute change as it sees one that a selector reads: that includes the attributes read from another element (`cellpadding` and `border` of a table by its cells, `link` of `body` by
every element).

## What the caller says

`GMARK_CSS_HTML_Hint_Options`: the `marginwidth` and `marginheight` of the frame that holds the document (the last source of the margins of `body`), and the *dimension attribute
source* of an `img` (a `source` element of its `picture`, once the caller's image selection chose one). Quirks mode is the document's. A table cell with `nowrap` and a width in
pixels wraps in quirks mode only.

The element interface needs `attribute`, `local_name`, `namespace_uri` and `parent`; `link`, `vlink` and `alink` also need `first_child` and `next_sibling`. A missing one is
`GMARK_CSS_E_UNSUPPORTED` naming it.

## What a layout asks

Two instructions have no CSS value: "align descendants" (`center`, `div[align]`, `align` of table sections, rows and cells) and the `align=center` or `align=middle` of an image, which
puts its vertical middle on the parent's baseline. `gmark_css_html_alignment()` reports both, and whether an element has an `align` of its own, which keeps an ancestor from aligning it.

The values a layout reads from attributes that set no property (`cols`, `rows`, the `size` of a text control, `colspan`, `span`) have no query; the Standard's parsing rules are
public: `gmark_css_html_parse_integer()`, `..._non_negative_integer()`, `..._dimension()`, `..._legacy_color()` and `..._legacy_font_size()`.

## Without a CSSOM document

`gmark_css_rule_index_add_html_presentational_hints()` puts the rules the Standard writes as CSS into a rule index; `GMARK_CSS_STYLE_HTML_PRESENTATIONAL_HINTS` in the style options
reads the attributes of the ones it states in prose. Both are needed for the whole. `link`, `vlink` and `alink` are applied by a CSSOM document only.

## The inventory

`tools/css/html_hints_inventory.tsv` claims every style rule of the section's presentational-hint blocks and every paragraph of the section that speaks of an attribute, each exactly
once (`make check-css-html-hints` reads both from the pinned source and refuses an unclaimed one). A row is `implemented`, `layout` (reported by `gmark_css_html_alignment()`),
`not-applicable` (with the reason) or `context`. Every implemented row has probes (`tests/unit/test_css_html_hints_inventory.cpp`) whose value differs without the hints.

## Choices the Standard leaves, and where browsers differ

Compared with Chromium 156 and Firefox 158; the library follows the pinned Standard.

* **`link`, `vlink`, `alink`** set the `LinkText`, `VisitedText` and `ActiveText` **system colors** of the document, as the Standard says, so any use of those keywords sees them.
  Browsers color the links and leave the keywords. Only the first `body` (or `frameset`) child of the root element speaks for the document: the Standard has not defined more than one.
  With a compute context of the caller's (`GMARK_CSSOM_Config::compute_context`) they are not applied; the system colors are that environment's.
* **The 8px margins of `body`** are part of the hint, so `revert` removes them. Browsers have them in the user-agent sheet.
* **`font face`** is a value of the `font-family` grammar only: a CSS-wide keyword or a substitution function is not taken, as in both browsers.
* **`background`**: the library has no URL parser. The text is trimmed as a URL parser trims it and written as `url()`, which the computed value resolves with the context's base URL
  and `resolve_url`; a string a URL parser would refuse is not told apart.
* **Browsers compute vendor values** for `align` of `div`, `p`, headings and cells (`-webkit-center`, `-moz-center`); the computed value here is `center`.
* **What both browsers have for tables and the Standard does not** is here too (Chromium 159, Firefox 162): the `width` of `colgroup` as that of `col`; `align` of `col` and
  `colgroup` as `text-align`, and their `valign` as `vertical-align` (cells do not inherit them); a border of 1px for a `frame` that draws a line on a table with no `border`; and `bordercolor` on the cells of a table whose
  `rules` (`rows`, `cols`, `all`) or `border` gives them borders. Chromium alone maps `height`, `bgcolor` and `background` of `col` and `colgroup`, which are not here.
* **`table bordercolor` and `frame`**: Chromium also forces a solid style; the Standard's `outset` and `inset` stay. **`hr color`** sets `color` (Chromium does not).
  **`align=bottom`** of an image is `vertical-align: bottom` (both browsers say `baseline`).

## MathML

MathML Core makes some attributes of MathML elements presentational hints too, in the same author presentational hint origin. They are a **second opt-in**,
`gmark_cssom_document_register_mathml_presentational_hints()` (and `GMARK_CSS_STYLE_MATHML_PRESENTATIONAL_HINTS` without a CSSOM document), because they belong to MathML and not to
HTML's legacy attributes: a caller that renders MathML in a document with no wish for `<font>` and `bgcolor` registers these and the CSS modules user-agent sheet (which holds MathML
Core's) alone. Registering the HTML hints applies none of them.

| Attribute | Element | Property | Read as |
|---|---|---|---|
| `dir` | any MathML element | `direction` | `ltr` or `rtl`, ASCII case-insensitive, the whole value |
| `mathcolor`, `mathbackground` | any | `color`, `background-color` | a `<color>`, the attribute's own text |
| `mathsize` | any | `font-size` | a `<length-percentage>` (no keyword) |
| `displaystyle` | any | `math-style` | `true` is `normal`, `false` is `compact`, ASCII case-insensitive |
| `scriptlevel` | any | `math-depth` | `+U` is `add(U)`, `-U` is `add(-U)`, `U` is `U`; U is ASCII digits |
| `mathvariant` | `mi` | `text-transform` | `normal`, ASCII case-insensitive, is `none`; any other value nothing |
| `width` | `mspace`, `mpadded` | `width` | a `<length>`, with no math function |
| `height`, `depth` | `mspace` | `height` | `calc(height + depth)` of two `<length>`s with no math function, or the one valid |

An attribute's text is the value: a CSS-wide keyword or `var()` in it is no value of the property, and a value the property refuses is a diagnostic of source
`GMARK_CSS_STYLE_SOURCE_MATHML_HINT`. A math function in `width`, `height` or `depth` is no value of the attribute: MathML Core has any `<length-percentage>`, and Chromium and Firefox both refuse `calc(10px)` there. Firefox 158 differs in four places, and the library follows the
text: it reads `mathcolor` as an HTML legacy color, accepts `scriptlevel` with white space around it, ignores a `mathsize` with `calc()`, and gives `text-transform: none` for any
`mathvariant` of `mi`. The `height` and `depth` of `mpadded` and its other attributes are its layout's (MathML Core's "requested" sizes), not hints.

**`maction` with `selection`** is a third opt-in, the bit `GMARK_CSS_STYLE_MATHML_ACTION_SELECTION` of `gmark_cssom_document_set_mathml_extensions()` (or of the style options, without a CSSOM document), because it is
MathML 4's and not Core's: Core gives the attribute no behavior and shows the first child, and Chromium 159 and Firefox 162 do so whatever `actiontype` and `selection` say. With it, a `selection`
of 2 or more that is a child's number is two hints: `display: none` on the first child, and on the selected child the `display` Core's sheet has for that element elsewhere. An author's `display`
wins over both. A value that is no positive integer (ASCII digits, not all zeros, no white space) or is beyond the last child is an error in MathML 4, which would have an error message in place of the
expression and gives no text for one; the library shows the first child there.

**`mscarries`** is the bit `GMARK_CSS_STYLE_MATHML_CARRIES` of the same call. MathML 4: it "sets displaystyle to false, and increments scriptlevel by 1", and the factor of the size of its text is 0.6
by default. The hints are `math-style: compact`, `math-depth: add(1)` and `font-size: 60%`, or the element's own `scriptsizemultiplier` as a percentage. They come before those of Core's attributes,
so that `displaystyle`, `scriptlevel` and `mathsize` on the element win. MathML 4 also has a `scriptsizemultiplier` that an ancestor gives win over the 0.6; it is not read, as the library has the
attribute nowhere else.

`tools/css/mathml_hints_inventory.tsv` claims each paragraph of the pinned MathML Core that speaks of a presentational hint exactly once (`make check-css-mathml-hints`), and its probes
(`tests/unit/test_css_mathml_hints.cpp`) give a value that differs without the hints.
