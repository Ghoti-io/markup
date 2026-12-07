@page format_css_html_ua_sheet The HTML user-agent style sheet

# The HTML user-agent style sheet

The library ships the style sheet that the HTML Standard's Rendering section gives for HTML elements (`display: none` for `head` and `script`, `display: block` for `div`, the
margins of `p` and of the headings, the markers of lists, the table display types, the default styles of form controls and more) as an **opt-in user-agent sheet**: a document gets
none of it until the caller registers it. Back to \ref markup_format_references "Formats". Include `<ghoti.io/markup/css.h>` (`css/css_html_ua.h`).

The sheet is **data read from the Standard**, not text written by hand. `tools/css/gen-html-ua-sheet.py` extracts the CSS of the Rendering section from a pinned commit of
`whatwg/html` and writes it into `src/css/css_html_ua_table.c`; `make check-css-html-ua` fails unless the committed table is what the script writes from the pinned source, and shows
the script refuse a source that is not the pinned bytes, a section whose blocks are not the ones the classification was written for, and a table that was edited.

## Quick start

```c
#include <ghoti.io/markup/css.h>

/* A CSSOM document over a Markup page (css/css_cssom.h, css/css_markup.h) ... */

GMARK_CSS_Sheet * ua = NULL;
gmark_cssom_document_register_html_ua_sheet(document, GMARK_CSS_HTML_UA_STANDARD, &ua, NULL);

/* getComputedStyle() now says "none" for head, "block" for div, "16px" for the margin-top of p, ... */

gmark_cssom_document_unregister_sheet(document, ua, NULL);   /* the opt-out */
gmark_css_sheet_free(ua);                                   /* the caller's own reference */
```

The sheet reaches the elements of shadow trees too, as user-agent and user sheets do. The sheet is registered as a user-agent-origin sheet of the CSSOM document (`gmark_cssom_document_register_sheet()`), so the cascade, `getComputedStyle()` and any layout that reads
the document's computed styles see the same rules from one compiled copy. It loses to every user and author declaration (CSS Cascade 5, 6.1: "Normal user agent declarations" are the
last of the origins) except where it says `!important`, as `input[type=hidden i] { display: none !important; }` does. `revert` on an author declaration rolls back to it.

The text is available without a document: `gmark_css_html_ua_sheet_text()` (the CSS), `gmark_css_html_ua_sheet_new()` (parsed and compiled, with a report of what the parse and the
compile found), `gmark_css_html_ua_commit()` and `gmark_css_html_ua_source_sha256()` (the pin).

## The kinds

The Standard does not call a block of CSS "the user-agent sheet". A sentence before each block says when the rules in it are expected to apply, and the sentence decides the kind. Each
kind is a sheet of its own: one `@namespace "http://www.w3.org/1999/xhtml";` rule (the Standard's blocks each begin with it, and a sheet can have it only once, first) and then the bodies of
the kind's blocks, in the order of the Standard.

| Kind | Blocks | The sentence | Registrable |
|---|---|---|---|
| `GMARK_CSS_HTML_UA_STANDARD` | 19 | none, or "In HTML documents", "The following CSS rules are expected to apply" | yes: always |
| `GMARK_CSS_HTML_UA_QUIRKS` | 5 | "In quirks mode, the following rules are also expected to apply" | yes: for a document in quirks mode |
| `GMARK_CSS_HTML_UA_ISO_8859_8` | 1 | "When the document's character encoding is ISO-8859-8, the following rules are additionally expected to apply, following those above" | yes: for such a document |
| `GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS` | 6 | "... expected to apply, as presentational hints" | no |
| `GMARK_CSS_HTML_UA_WIDGET_STATE` | 6 | "... when they are being rendered as a drop-down box / as a list box / with native, primitive or base appearance" | no |
| `GMARK_CSS_HTML_UA_DETAILS_SHADOW` | 1 | "The third child element is either a `link` or `style` element with the following styles for the default summary" | no |

* **Register what applies.** The library has no document-mode or encoding state to read, and a second source of a fact the caller already has is one that can disagree: the caller
  registers `GMARK_CSS_HTML_UA_QUIRKS` for a document in quirks mode (after the standard sheet, so its rules come later in the user-agent origin, as "also expected to apply" says),
  and `GMARK_CSS_HTML_UA_ISO_8859_8` for one whose encoding is ISO-8859-8.
* **Presentational hints are not user-agent rules.** `pre[wrap] { white-space: pre-wrap }`, `ol[type=a s]` and the `align`, `valign`, `border` and `rules` attributes of tables are an
  author-level origin of their own between the user's and the author's (CSS Cascade 5, 6.5; `presentational_hint` in `css/css_cascade.h`). Registering them as user-agent rules would
  put them below the user's styles, which the Standard does not say. `gmark_cssom_document_register_html_ua_sheet()` refuses the kind with GMARK_CSS_E_INVALID; these rules and the
  hints the section states in prose are applied by their own opt-in, \ref format_css_html_hints "HTML presentational hints". The kind is also available as text and as a compiled sheet.
* **The widget-state rules are conditioned on a state no selector says**: a `select` rendered as a drop-down box with base appearance is a state of the control, not of the element's
  attributes. The kind is not registrable for the same reason, and is available as text and as a compiled sheet for a caller that knows the state.

## `details` and `summary`

The Standard renders a `details` through a shadow tree of the element: a first slot that takes the first `summary` child (and holds a default summary when there is none), and a second slot,
matched by `::details-content`, that takes every other child. A caller's tree has no such shadow tree (a Markup tree has none), so the library does the parts of it that the cascade shows:

* **The rules of the content slot** are part of the standard sheet, written from the Standard's prose: `details::details-content { display: block; }` and
  `details:not([open])::details-content { content-visibility: hidden; }`. They are user-agent declarations, so an author's `::details-content` rule beats them, as in both browsers.
* **Inheritance.** In the CSSOM computed style (css_cssom_computed.h), a child of an HTML `details` that the first slot does not take inherits from the `::details-content` of the
  `details`, whether or not the sheet is registered, and is blockified by it. The first `summary` child inherits from the `details`. A resolved value that asks whether a box is generated
  and the transition tracker see a `display: none` of the slot. A caller who models the shadow tree itself (an inheritance parent that is not the tree parent, an assigned slot, or a
  shadow tree on the `details`) is left to it. The element interface needs `local_name` and `namespace_uri`, and `previous_sibling` to tell the first `summary`.
* **Container queries.** The `::details-content` of a `details` is a query container of its contents, as it is in both browsers: `container-type` and `container-name` on it establish one, and
  `style()` queries see its values. The `details`, its first `summary`, its other pseudo-elements and `::details-content` itself query the `details` and above. The interface and the
  dependency report name it as the pair of the `details` and `GMARK_CSS_CONTAINER_DETAILS_CONTENT` (css_container.h). The document's container interface answers its computed style; its box
  is the caller's, as every container's is.
* **The default summary** has no node, so its style is asked for: `gmark_cssom_document_html_default_summary_style()` gives the style (or that of its `::marker`) that the rules for
  `summary` and for `:host summary` make over the style of the `details`. No sheet of the document reaches it, as no document selector reaches into a user-agent shadow tree. Its text is
  the caller's ("implementation-defined (and probably locale-specific)").
* **The shadow tree's rules** are available as text (`GMARK_CSS_HTML_UA_DETAILS_SHADOW`), as the Standard writes them, with no `@namespace`; registering the kind is GMARK_CSS_E_INVALID.

A layout builds the boxes of a `details` in the order of the shadow tree: the first `summary` child (or the default summary), then the `::details-content` box with every other child,
text included, in tree order.

Not covered:

* **gmark_css_compute_element()** computes from a caller's declaration source and element interface alone; it knows no pseudo-element and so no content slot.

## Rules the Standard states in prose

Some user-agent rules of the section are sentences, not CSS:

| Rule | With the sheet | How |
|---|---|---|
| A `th` whose parent's `text-align` is its initial value has `text-align: center`. | standard | A user-agent declaration the cascade makes for the element. "Initial" is asked of `text-align-all`, as both browsers do: what the last line does is not asked. |
| In quirks mode, the margin collapsing quirks: an element with default margins that begins a `body`, `td` or `th` has `margin-block-start: 0`, and four related cases. | quirks | The same. The element interface answers `substantial_siblings` and `child_content`; a table that cannot is GMARK_CSS_E_UNSUPPORTED naming the callback, for the elements the rules are of. |
| An `input` in the Text state with `dir=auto` has `unicode-bidi: plaintext`. | standard | A rule of the sheet's text, written by the generator: its selector excludes every `type` keyword of another state, so a missing or unknown `type` is the Text state. |

The first two hold when the library's sheet of that kind is in the user-agent origin of the rule index, and go when it is unregistered. A sheet compiled by gmark_css_html_ua_sheet_new() or
gmark_cssom_document_register_html_ua_sheet() carries them; the same text compiled by the caller does not. They are not rules of the sheet: gmark_css_html_ua_sheet_text() does not
have them. The generator refuses a source in which one of the sentences has changed.

The browsers differ: Firefox gives the computed margins of the quirks as the Standard says and Chromium collapses them in layout only; neither applies the `input` rule.

`tools/css/html_prose_inventory.tsv` claims every other paragraph of the section that says what is "expected" and is not about an attribute, each exactly once, as implemented, layout (the
consumer's boxes, used values and drawing), not-applicable or context; `make check-css-html-hints` fails on a paragraph no row claims.

## What the library does not take

Every rule is given to the parser and to the compile, and nothing is dropped before: a construct the library does not support is dropped by the compile, as it is from any sheet, and
is counted and kept in the sheet's diagnostics (`gmark_css_sheet_diagnostic()`) and in the `GMARK_CSS_HTML_UA_Report` of `gmark_css_html_ua_sheet_new()`. For the pinned commit:

* **No parse error in any kind.** The Standard's CSS is well-formed.
* **One property is unknown**: `display-outside`, written twice in the standard sheet (`br { display-outside: newline; }` and `wbr { display-outside: break-opportunity; }`). No CSS
  specification of the pinned data has a property of that name; the Standard's own comment says "this also has bidi implications". The compile drops the two declarations as it drops any
  unknown property (CSS Syntax 5.5.6), and keeps them as `GMARK_CSS_SHEET_DIAG_UNKNOWN_PROPERTY` diagnostics. The effect is that `br` and `wbr` have no rule of their own: a layout that
  breaks a line at `br` and offers a break opportunity at `wbr` has to do it by the element name.
* **Everything else is taken**: `:dir()`, `:heading` and `:heading()`, `:is()`, `:any-link`, `:autofill`, `:popover-open`, `:modal`, `::picker()`, `::checkmark`,
  `::file-selector-button`, `::backdrop`, `@media (scripting)`, `attr()` with a type, `calc-size()`, `anchor-size()`, `position-area`, `color-mix()`, the `*|*` selector and
  attribute selectors with the `i` and `s` flags all compile. A test (`tests/unit/test_css_html_ua.cpp`) keeps the list of diagnostics equal to what the sheets give, so a new
  pin or a change of the registry that rejects another construct fails it and has to be written down.

What a construct compiles to is not the same as what an engine does with it: `@media (scripting)` is a condition of the sheet, evaluated against the document's conditions object, so
`noscript` is `display: none !important` only when the conditions say scripting is enabled.

## Raising the pin

The pin is `tools/css/HTML_COMMIT` (a commit of `whatwg/html`) and `tools/css/HTML_SHA256` (the SHA-256 of the file `source` at it). `tools/css/fetch.sh` downloads the one file, checks the
commit and the hash, and keeps nothing that does not match; nothing is fetched at test time. Raising it is a deliberate edit of the two files, in one commit with the classification
(`EXPECTED` in `tools/css/gen-html-ua-sheet.py`, which is the number of blocks the sentences were read for), the regenerated table and the diagnostics the test expects.
