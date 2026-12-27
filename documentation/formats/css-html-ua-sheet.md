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

One more kind is not the Standard's: `GMARK_CSS_HTML_UA_CSS_MODULES`, below.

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
  the caller's ("implementation-defined (and probably locale-specific)"). `gmark_cssom_document_html_default_summary_style_with_parents()` gives it with the parents of a caller's
  layout (the box it inherits from, and the `::first-line` style of the `details` when it is on that line), as `gmark_cssom_document_computed_style_with_parents()` does for an element.
* **The pseudo-elements of the content slot.** `::details-content` is an element-backed pseudo-element (CSS Pseudo-Elements 4), so any pseudo-element but `::part()` and `::slotted()` may
  follow it, and so may every pseudo-class but the structural ones, `:has()`, `:scope` and the `:host` ones. Since it "represents a real element", the content slot, a pseudo-class
  after it matches as on that slot: its states are the element interface's `backing_state` callback for the `details` and GMARK_CSS_BACKED_DETAILS_CONTENT (never the `details`' own
  state: `details:hover::details-content` and `details::details-content:hover` differ while the pointer is on the summary), `:lang()` and `:dir()` are the `details`' (the slot is a
  child of its shadow root), `:heading` and `:state()` never match. A table without `backing_state` makes such a selector GMARK_CSS_E_UNSUPPORTED. The Markup adapter derives what the
  markup says (`:defined`, `:read-only`, `:has-slotted` when the `details` has a child the slot takes) and takes the rest from its `backing_state` option. Chromium 156 answers the
  same for the slot (it has no `:has-slotted`); Firefox 158 matches `:not(:defined)` on it and none of the others probed. `::details-content::before`,
  `::after`, `::marker`, `::first-line` and the rest have computed styles that inherit from the slot's, with versions, after-change styles and transitions of their own; a `::before` or
  `::after` of it is generated only while its `content` is neither `none` nor `normal`. As CSSOM says, getComputedStyle() takes one pseudo-element, so it answers a chain with an empty
  declaration. A highlight of the content inherits through the slot's: `p::selection` in a `details` from `details::details-content::selection`, and that from `details::selection`.
  Both browsers accept the same selectors. Chromium 156 shows the same inheritance. Firefox 158 has no highlight inheritance.
* **The shadow tree's rules** are available as text (`GMARK_CSS_HTML_UA_DETAILS_SHADOW`), as the Standard writes them, with no `@namespace`; registering the kind is GMARK_CSS_E_INVALID.

A layout builds the boxes of a `details` in the order of the shadow tree: the first `summary` child (or the default summary), then the `::details-content` box with every other child,
text included, in tree order.

Not covered:

* **gmark_css_compute_element()** computes from a caller's declaration source and element interface alone; it knows no pseudo-element and so no content slot.

## What is left out

The Standard makes the borders of a table with `rules` or `frame`, and of its cells, black. Chromium 159 and Firefox 162 both draw them in the color of the text, so the generator leaves that
one rule out of the standard sheet, and refuses a source in which it is not there exactly once.

The Standard gives `sub` and `sup` a `line-height` of `normal`. In both browsers they have the line height of the text around them, so the rule here is `sub, sup { font-size: smaller; }`.
The generator refuses a source in which the rule reads otherwise.

## Rules the Standard states in prose

Some user-agent rules of the section are sentences, not CSS:

| Rule | With the sheet | How |
|---|---|---|
| A `th` whose parent's `text-align` is its initial value has `text-align: center`. | standard | A user-agent declaration the cascade makes for the element. "Initial" is asked of `text-align-all`, as both browsers do: what the last line does is not asked. |
| In quirks mode, the margin collapsing quirks: an element with default margins that begins a `body`, `td` or `th` has `margin-block-start: 0`, and four related cases. | quirks | The same. The element interface answers `substantial_siblings` and `child_content`; a table that cannot is GMARK_CSS_E_UNSUPPORTED naming the callback, for the elements the rules are of. |
| In quirks mode, a `table` with no color of its own has the used `color` of the document's body element, whatever is between the two, and the initial value when there is no body element (Quirks Mode Standard, "The tables inherit color from body quirk"). | quirks | The same, as `color` on the `table`: `color: inherit` on it takes the parent's. A caller of gmark_css_style_compute() gives the body's style as `body_style`; the CSSOM computed style finds it, and needs `first_child` and `next_sibling` for it. |
| An `input` in the Text state with `dir=auto` has `unicode-bidi: plaintext`. | standard | A rule of the sheet's text, written by the generator: its selector excludes every `type` keyword of another state, so a missing or unknown `type` is the Text state. |

The first three hold when the library's sheet of that kind is in the user-agent origin of the rule index, and go when it is unregistered. A sheet compiled by gmark_css_html_ua_sheet_new() or
gmark_cssom_document_register_html_ua_sheet() carries them; the same text compiled by the caller does not. They are not rules of the sheet: gmark_css_html_ua_sheet_text() does not
have them. The generator refuses a source in which one of the sentences has changed.

The browsers differ: Firefox gives the computed margins of the quirks as the Standard says and Chromium collapses them in layout only; neither applies the `input` rule.

`tools/css/html_prose_inventory.tsv` claims every other paragraph of the section that says what is "expected" and is not about an attribute, each exactly once, as implemented, layout (the
consumer's boxes, used values and drawing), not-applicable or context; `make check-css-html-hints` fails on a paragraph no row claims.

## The rules of the CSS modules

Several CSS modules state rules for a user agent's style sheet that the Rendering section does not repeat. `GMARK_CSS_HTML_UA_CSS_MODULES` holds them, written from the pinned Editors'
Drafts (`tools/css/DRAFTS_SHA256`) by the same generator. It is registered like the standard sheet, and beside it:

```c
gmark_cssom_document_register_html_ua_sheet(document, GMARK_CSS_HTML_UA_STANDARD, NULL, NULL);
gmark_cssom_document_register_html_ua_sheet(document, GMARK_CSS_HTML_UA_CSS_MODULES, NULL, NULL);
```

It is a sheet of its own so that the standard sheet stays what the Standard says and so that a caller who renders SVG alone can take these rules without the HTML ones. With the
standard sheet neither contradicts the other, so their order does not matter. It declares the `html`, `svg` and `math` namespaces; the drafts write the rules for one language without a namespace, and the generator adds
it (the draft of CSS Transforms writes `*:not(svg), *:not(foreignObject) > svg` for the SVG elements).

| Draft | Rules | What the draft says |
|---|---|---|
| CSS Lists 3 | `::marker, ::before::marker, ::after::marker { unicode-bidi: isolate; font-variant-numeric: tabular-nums; white-space: pre; text-transform: none }` | "UAs must add" |
| CSS Pseudo-Elements 4 | `:root::spelling-error`, `:root::grammar-error`: the `text-decoration` of the same name | "recommended" |
| CSS UI 4 | `button, meter, progress, select { user-select: none }` | "The following additions are made" |
| CSS Inline 3 | `initial-letter-align` by `lang` (ideographic, hanging, alphabetic) | "UAs must include" |
| CSS Writing Modes 4 | the SVG 1.1 values of the `writing-mode` attribute | "SVG UAs must add" |
| CSS Transforms 1 | `transform-origin: 0 0` for SVG elements with no CSS layout box | "as if the user agent style sheet contained" |
| CSS View Transitions 2 | the global view transition style sheet: `:root { view-transition-name: root }` and the layout and the default cross-fade of the `::view-transition` tree | "a user-agent origin style sheet containing the following rules" |
| MathML Core, appendix "User Agent Stylesheet" | the whole sheet: `font-size: math` and `display: block math` on every MathML element and `writing-mode: horizontal-tb !important`; the `math` root's font, `direction`, `display` (`inline math`, `block math` for `display="block"`) and `math-style`; `none` for all but the first child of `maction` and `semantics`; the border and background of `merror`; `visibility: hidden` for `mphantom`; `text-transform: math-auto` for `mi`; `mtable`, `mtr` and `mtd` as tables, with `mtd`'s alignment and padding; and the `math-depth`, `math-style` and `math-shift` of the children of fractions, radicals and scripts, with `font-size: inherit` for accents | the appendix, with the files of `user-agent-stylesheet/` that it includes |
| CSS Paged Media 3 | an `@page` rule with a margin rule for each of the sixteen page-margin boxes, giving it the `text-align` and `vertical-align` of the draft's Table 2 (`@top-left-corner { text-align: right; vertical-align: middle; }` and so on) | "user agents must behave as though the values in the following table were established by rules in the UA default style sheet"; written from the table |
| CSS Ruby 1, Appendix A.1 | the ruby elements as ruby boxes (below) | informative; "a UA that supports ruby layout should provide these by default" |
| CSS Text 4, "Default UA Stylesheet" | `option { text-align: match-parent }`, `pre, code, kbd, samp, tt, listing, xmp, plaintext { text-spacing: none }`, `pre { hanging-punctuation: none }` | informative, "to help UA developers to implement a default stylesheet for HTML". Firefox 162 sets no space between scripts in preformatted text, Chromium 159 does. The appendix's rule for `textarea`, `white-space-collapse: preserve !important`, is not in the sheet: both compute what the author says, and `break-spaces` has its effect; that an author cannot collapse the white space of a `textarea` is for its layout |
| CSS Text Decoration 4, Appendix B | `:root:lang(zh), [lang|=zh] { text-emphasis-position: under right }` and `[lang|=ja], [lang|=ko] { text-emphasis-position: over right }` | informative. The property's value has no `auto` (Firefox 158 has one, Chromium 156 does not, so the text is followed); these two rules give what it would. The appendix's other rules are not in the sheet |
| CSS Tables 3 | `@media print { thead, tfoot { break-inside: avoid } }` | the rule is in its default style sheet for every medium; Chromium 159 has it while printing and `auto` on screen, Firefox 162 `auto` in both, so it is for print alone |
| CSS Positioned Layout 4 | `::backdrop { position: fixed; inset: 0 }` and `* { overlay: none !important }` | "User agents should contain", "User agents must have" |
| CSS Overflow 5 | `::scroll-marker-group { contain: size !important }` | "recommended" |
| CSS Overflow 5 | `::scroll-marker, ::column::scroll-marker { color: LinkText; text-decoration: underline; cursor: pointer }` | a scroll marker has "a default style like the HTML `<a>` element"; written out, the rules of an unvisited link. Chromium 159 computes the three |
| CSS Overflow 5 | `::scroll-button(*)`: the declarations of the Rendering section's form control rules for `button` | scroll buttons "are styled like buttons"; that they are the `button` element's rules is the draft's open issue |
| SVG 2, "User agent style sheet" | `svg:not(:root), image, marker, pattern, symbol { overflow: hidden }`, in the SVG namespace | "must be applied in all SVG user agents"; written out. Chromium 159 and Firefox 162 give an inline `svg` the value |
| CSS Generated Content for Paged Media 3 | `::footnote-call { content: counter(footnote); vertical-align: baseline; font-size: 100%; line-height: inherit; font-variant-position: super }` and `::footnote-marker { content: counter(footnote) ". "; list-style-position: inside }` | "By default, the content of this pseudo-element is the value of the footnote counter, styled as a superscripted number", with the call's rule as its example; the marker's "default style should include `list-style-position: inside`", and its examples end the number with a period and a space. The draft is not among the pinned ones, so the generator has the two rules written out |

The MathML rules are MathML Core's appendix "User Agent Stylesheet", from the pin (`tools/css/MATHML_SHA256` names `spec.html` and the fourteen style sheets of `user-agent-stylesheet/` that it includes, at one commit). The appendix is a default namespace rule and thirteen includes; the generator puts each file in the place of its include and, because this sheet has prefixes for three namespaces and so no default one, writes the namespace out: `math|` before each type or universal selector at the top level of a selector and `math|*` before a compound with neither (`semantics > :not(:first-child)` is `math|semantics > math|*:not(:first-child)`; inside `:not()` the default namespace does not apply, so nothing is added there). Every include of the page is classified: the thirteen of the appendix are the sheet, `ms-legacy.css` is the page's example of rules an author can add for the `lquote` and `rquote` attributes of legacy documents and is not here, and the includes of `examples/`, `webidl/` and `tables/` are markup, IDL and data. An include that is not pinned or not classified, a pin that nothing includes, and a rule the prefixing was not written for (a namespace already, an at-rule, a nested block) are refused, each with a control. `font-size: math` is computed (\ref format_css_computed "css-computed.md"), so the sizes of scripts and fractions follow from `math-depth`.

Chromium 156 computes what the sheet gives for every value the library's tests read but two: `mtd`'s `text-align` (it serializes `-webkit-center`, Firefox 158 `-moz-center`) and `mtd`'s `padding-top` (0.5ex of the font it had; the library assumes an ex of 0.5em without one). Firefox 158 takes the sizes, levels and styles of fractions, radicals and scripts and the `merror` and `mphantom` rules, does not take `text-transform: math-auto` or `mtd`'s padding, computes `display` `inline` for every MathML element, and gives the over-script of a `mover` without `accent` the level and size of an accent when the operator dictionary says it is one, where the page's sheet reads only the attribute.

The view transition sheet is the draft's own text, with a `view-transition-name` of `root` on the root element; the pseudo-elements it styles are those of the pinned selector table, matched as `::view-transition-group(*)` is (a name, or `*`, and the classes the captured element has). The dynamic sheet the draft makes while a transition runs is not a style sheet of the document and is not here. Chromium 156 and Firefox 158 compute `view-transition-name: root` for the root element and `none` for every other.

Where the pinned browsers differ: Chromium 156 and Firefox 158 give the `::marker`, `writing-mode` and `transform-origin` results of the sheet. Neither implements
`initial-letter-align`. Neither gives `button`, `meter` or `progress` a computed `user-select` of `none` (Firefox does for `select`); the draft says the list is incomplete, and the
sheet follows it.

**Ruby.** The Rendering section gives `ruby { display: ruby }`, `rt { display: ruby-text }` and `rp { display: none }`, which is not enough for ruby layout. This sheet adds, as CSS Ruby 1
writes them: `rb`, `rbc` and `rtc` as the ruby base, base container and annotation container; `unicode-bidi: isolate` on `ruby`, `rb`, `rt`, `rbc` and `rtc`; `white-space: nowrap` on `rb`,
`rt` and `rtc`; `font-variant-east-asian: ruby`, `text-emphasis: none` and `line-height: 1` on `rt` and `rtc`; and a font size of 50% (30% for `zh-TW` and `zh-Hanb`,
bopomofo) on `rtc` and on an `rt` that is not a child of one. The draft's last selector list ends in a comma, which would make it no rule; the sheet leaves the comma out. The three rules
the two sheets share have the same values. One thing differs when `GMARK_CSS_HTML_UA_ISO_8859_8` is registered too: its `*|* { unicode-bidi: bidi-override }` is less specific than
this sheet's rule for the five ruby elements, which therefore compute `isolate` and not `isolate-override`. The rest of the appendix (annotations laid out inline, generated parentheses) is
a sample for authors and is not in the sheet. The `display`, inlinification and isolation that follow from these values are computed whether or not a sheet is registered
(\ref format_css_computed "Computed values").

`rt` and `rtc` have `text-indent: 0`: an annotation is a line of its own, and the indent of the block that holds the ruby is not its (resolved by the CSS Working Group after the draft, [issue 14144](https://github.com/w3c/csswg-drafts/issues/14144)). One thing departs from the appendix, as both browsers do. `rt` and `rtc`
do not have `text-justify: ruby`: under it spaces are no justification opportunities (CSS Text 4), and both browsers spread a Latin annotation at its spaces.

Firefox 158 gives these values (and makes a zh-TW `rt` inside an `rtc` smaller again, which the draft does not); Chromium 156 has the font size of `rt` alone.

**The inventory.** Every line of the pinned drafts that speaks of a user-agent style sheet is claimed by one row of `tools/css/modules_ua_inventory.tsv` with a disposition, and
`make check-css-html-ua` fails on a line no row claims, a row that claims none, a rule whose code block is gone and a selector that changed. For the pinned drafts it is 105 lines in 97
rows: 14 rows are the rules above (one written from a table, whose head must name the box and the properties and whose rows must be the sixteen boxes in order; one, of CSS Tables, is one rule of an illustration, for print); 13 are informative appendices and samples (CSS Color, Forms, Lists, Text, Text Decoration, UI and others); 4 are rules the HTML sheet has
(`list-item` counters, `::details-content`, `slot`); 6 are open issues; 1 asks for rules and writes none (CSS UI, widgets with `appearance: none`); 51 state no rule (definitions,
examples, changelogs); 2 are the predefined counter styles, which the library has as data; and what is not in the sheet for another reason is:

* **CSS Text Decoration 4**, `ins, del { text-decoration-skip: none }`: the section says it is a rough draft that the working group has not vetted and has an open issue on whether `none`
  is compatible with the web; `none` turns ink skipping off, which no browser does for `ins` or `del`.
* **Link Parameters** (the `color` and `accent-color` of an SVG root from `env()`): the rule is of SVG documents, which this HTML sheet is not for, and a document has the values only when what embeds it passes them: `css_link_params.h` makes the list, and a loader of SVG adds the rule (`css-variables.md`, "Link parameters").
* **CSS Paged Media 3**, a default page margin "that includes any non-printable area": that area is the printing device's, which the library does not know. The page context and the margin boxes are cascaded by `gmark_css_atrule_set_page_candidates()` from `gmark_cssom_document_resource_rules()`, which hold this sheet's `@page` rule as a rule of the user-agent origin.
* **CSS Forms 1** (`appearance: base`): the appendix is marked non-normative.

The pinned drafts state no user-agent rule for `::placeholder`. The rules for `::file-selector-button` are in the HTML sheet, as are those for the `::backdrop` of a popover and of a
dialog; CSS Positioned Layout 4's puts the box of every `::backdrop` in place. Modules whose drafts are not pinned (Fullscreen among them) are not read.

**The top layer.** CSS Positioned Layout 4 adds one more rule when an element enters the top layer: a user-agent `!important` `overlay: auto` for that element. No selector names
those elements, so it is in no sheet: the style computation makes it for each element the `top_layer` callback of the element interface answers true for, whether or not a sheet is
registered. A transition of `overlay` holds `auto` for as long as it runs (`overlay: auto` for 0 < p < 1), after the element has stopped answering.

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

The drafts' pin is `tools/css/DRAFTS_COMMIT`; raising it means reading each new or changed line the generator refuses into `tools/css/modules_ua_inventory.tsv`.

The pin is `tools/css/HTML_COMMIT` (a commit of `whatwg/html`) and `tools/css/HTML_SHA256` (the SHA-256 of the file `source` at it). `tools/css/fetch.sh` downloads the one file, checks the
commit and the hash, and keeps nothing that does not match; nothing is fetched at test time. Raising it is a deliberate edit of the two files, in one commit with the classification
(`EXPECTED` in `tools/css/gen-html-ua-sheet.py`, which is the number of blocks the sentences were read for), the regenerated table and the diagnostics the test expects.
