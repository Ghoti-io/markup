@page format_css_atrules CSS at-rules: the typed model, the typed views and the set

Headers: `css_atrule.h`, `css_font_rules.h`, `css_counter_style.h`, `css_keyframes.h`, `css_page.h`, `css_atrule_set.h`.

The generic parser (`css_core.h`) returns every at-rule as a rule with a name, a prelude and a block. This layer reads the at-rules the pinned drafts list into a typed, immutable,
reference counted `GMARK_CSS_Atrule`, and builds from them the structures a renderer asks for. Nothing here lays out a page or loads a font. A counter style is also turned into the text of a counter value ("Counter text" below).

## The model

`gmark_css_atrule_parse(registry, rule, options, &out, &result)` reads one rule. The result has a `kind` (`gmark_css_atrule_kind_name()` names it), the decoded names of the
prelude, the **descriptors** (or, for a keyframe, a page or `@position-try`, the **declarations**), and the nested rules (keyframe blocks, margin rules, feature blocks). Every
descriptor goes through the registry's grammar for it and is kept as a typed value and as its canonical text.

- An invalid or unknown descriptor is dropped with a diagnostic (`gmark_css_atrule_diagnostic()`); the rule stands. What the registry's grammar cannot say is checked after it: the weights of `additive-symbols` must strictly descend, a `range` must not run backwards, `fallback` is never `none`, the `font-family` of an `@font-face` is a name and not a generic family, a feature tag of `font-feature-settings` is four ASCII characters, `override-colors` takes no `currentcolor`. A page descriptor may be `!important`; an `@page` block takes only margin rules and `@footnote`, the footnote area of CSS Generated Content for Paged Media 3 (a rule of the same kind, `GMARK_CSS_ATRULE_PAGE_MARGIN`, that takes every property and no `page-margin-safety`), and an `@font-feature-values` block only feature blocks. Each diagnostic names the sentence of the draft that decides it.
- A rule is ignored as a whole (`result.valid` false, nothing returned) only where the served text says so: `@keyframes` named by a CSS-wide keyword or `none`, `@font-palette-values`
  without `font-family`, a `@counter-style` named `none`, `decimal`, `disc`, `circle`, `square`, `disclosure-open` or `disclosure-closed`, an `@property` that would not register (a prelude that is not `<custom-property-name>#` or, for the statement, `<custom-property-name> <css-type>? [: <declaration-value>? ]?`, an `initial-value` that is of the syntax and needs the element: every descriptor is optional, and a descriptor that is invalid is ignored), `@page` with an invalid selector, a rule in a place that does not allow it (`options.parent`: an `@font-face` in a style rule, a margin rule outside `@page`).
- A rule that is valid and defines nothing says so (`gmark_css_atrule_defines_nothing()`): an `@font-face` without `font-family` or `src` is not considered, a `@counter-style`
  with too few symbols for its system defines nothing.
- `gmark_css_atrule_serialize()` writes the rule as CSSOM's "serialize a CSS rule" does. The text parses back to a rule that serializes to the same bytes.
- The preludes that are not valid make the rule invalid (`result.valid` false): an `@import` or `@namespace` with a block, or without a URL (an `@namespace` is a prefix and a URL and nothing else), an `@layer` statement that is not a comma separated list of layer names (names are identifiers joined by `.` with no white space around the dots) and an `@layer` block with more than one. `@import` and `@namespace` are written with their URL as CSSOM writes it, `url("...")`, whatever the author wrote (`url(a.css)`, `"a.css"`), the words after it in the order they were found and the media query list as `mediaText` writes it; an `@layer` statement is written with a semicolon.
- `@mixin`, `@apply` and `@contents` (CSS Functions and Mixins 1) are kinds of their own (applied when a sheet is compiled: see the manual of the custom properties, "Mixins"): the preludes are read (`@mixin` takes a name of two dashes with optional parameters, no name twice and a default that is a value of its type, and a block; `@apply` a dashed identifier or a dashed function of declaration values, which may not hold a top-level `!`; `@contents` none), and the places are checked: a `@mixin` where a `@keyframes` is valid, an `@apply` in the body of a style rule or of a mixin, an `@contents` anywhere in a mixin body, an `@layer` nowhere in one (`GMARK_CSS_Atrule_Options::in_mixin`, `GMARK_CSS_Parent::in_mixin`). A mixin body is read as a style rule's is, so its selectors are relative ones. `@private` is valid only in a style rule or a nested group rule of one and stays a preserved kind (it has no interface in the CSSOM); it defines private custom properties (see the manual of the custom properties).
- `gmark_css_atrule_validity_init()` fills a `GMARK_CSS_Validity`: a parse given it drops an at-rule that is invalid where it stands, as Syntax says an invalid rule is dropped, and keeps the same tree as a parse without it when every at-rule is valid.

`gmark_css_atrule_ledger_row()` is the table of which kinds parse, validate, serialize, apply and are typed.

- `@font-face src` is a forgiving list (Fonts 4, 4.3.1): each comma separated component is judged alone, the valid ones are kept, and the descriptor is dropped only when none is valid.
- A keyframe selector is `from`, `to`, a `<percentage [0,100]>` or a `<timeline-range-name>` with one, and a percentage may be a math function that is one (`calc(10% + 5%)`, `min(20%, 50%)`: Values 4 clamps its value to 0 to 100, so one that comes to 150% is 100%, and one of another type, `calc(10px)`, is not a selector). A calculation that comes to a percentage has that offset and is a frame of the normalized list (the serialization keeps it as written); a selector that names a range has none there, and its range and percentage are in `blocks` for the sampler to place on a timeline. A calculation that needs the element it is applied to (`sibling-index()`) is valid and is read by no animation, since a rule is shared by every element that names it and the pinned text does not say when such a selector is resolved. `gmark_css_keyframe_selector_parse()` reads one selector from text (what a script's string `offset` is). An empty string is not a keyframes name.

## Typed views

Each `_from_atrule()` reads the canonical text of the descriptors and returns an owned struct of plain C types.

- `GMARK_CSS_Font_Face`: the family (decoded, with a `family_key` folded by Unicode full case folding), `src` entries (`url` or `local`, `format` with a bit, `tech` bits), style with
  the oblique range, closed weight and width ranges, `unicode-range` merged, sorted and non-overlapping (`U+4??` is `U+400-4FF`; `U+0-10FFFF` when absent), feature and variation
  settings, `font-display`, the metric overrides, `size-adjust`, and a `present` bit set that tells `auto` from absent. `gmark_css_font_face_defined()` says whether the rule has both
  `font-family` and `src`.
- `GMARK_CSS_Feature_Values`: the families and, for each of the seven feature types, name to integers. `GMARK_CSS_Palette_Values`: the dashed name, families, base palette, and the
  override colors as text in their declared space. `GMARK_CSS_Color_Profile`: name, source, rendering intent, components.
- `GMARK_CSS_Counter_Style`: system (with the fixed first value), symbols, additive tuples, negative, prefix, suffix, range, pad, fallback, speak-as, and whether the counts are valid for the system.
- `GMARK_CSS_Keyframes`: the name, the number of blocks, and the **normalized** frames: offsets strictly ascending, blocks of one offset merged in document order, the later declaration
  of a property winning. `!important` declarations and the `animation-*` properties are not in a keyframe.
- `css_page.h`: page selectors with their specificity `(f, g, h)` and `gmark_css_page_matches()`, a pure function of the page name, first, blank and side.

## The set

`GMARK_CSS_Atrule_Set` collects the at-rules of a document's trees in order, and finds them.

1. `gmark_css_atrule_set_new()`, then `gmark_css_atrule_set_add_tree()` for each sheet in document order. A conditional group (`@media`, `@supports`, `@when`, `@else`) holds when
   the set's `conditions` say so; a group that is false contributes nothing, and declares no layer; of a conditional rule chain (an `@media`, `@supports`, `@container` or `@when` and the `@else` rules right after it) only the first that holds is read, an `@container` not counting as one that holds, since it constrains no name. `@container`,
   `@scope` and `@starting-style` constrain no name-defining rule (css-conditional-5): what they hold is collected whatever their conditions. Without `conditions`, a group that holds a rule the set collects is
   `GMARK_CSS_E_UNSUPPORTED`, never a guess. `@layer` statements and blocks order the rules; the walk uses no recursion.
2. `gmark_css_atrule_set_freeze()` assigns the layer ranks, types every rule, resolves the counter style chains and merges the feature values.
3. The finds. Everything they return belongs to the set. The last rule of a name in the highest layer wins: keyframes, counter styles, `@position-try`, palettes (by name and family),
   color profiles; `gmark_css_atrule_set_view_transition()` gives the last `@view-transition`. Its `types` descriptor is `none | <view-transition-type>+`, where a type is "any <custom-ident> other than none, and not starting with the string "-ua-"" (compared as written, so `-UA-x` is a type), and a value of another form is dropped with the declaration. `gmark_css_atrule_set_font_faces()` gives the defined faces of a family key in cascade
   order. `gmark_css_atrule_set_feature_values()` gives the merge of every `@font-feature-values` rule for a family (a later name replaces an earlier one, per type; names sorted).
   `gmark_css_atrule_set_page_collect()` gives the `@page` rules that match a page in the order of the page cascade: origin, then layer rank, then specificity, then place.

**The page cascade** (css-page-3, "Cascading in the page context": declarations cascade as those of style rules do). `gmark_css_atrule_set_page_candidates()` adds the property declarations of
the `@page` rules that match a page, or of their margin rules of one name, to a candidate set (css_cascade.h) with the origin, importance, layer, specificity and place of each, so that
`gmark_css_cascade()` applies the same rules it applies to elements: `!important`, the reversal of origins and layers it brings, shorthands and the CSS-wide keywords included. Make the candidate
set with `gmark_css_atrule_set_layers()`. The descriptors that are not properties (`size`, `page-orientation`, `marks`, `bleed`, `page-margin-safety`) are cascaded by the same keys with
`gmark_css_atrule_set_page_descriptor()`. A margin at-rule has one descriptor, `page-margin-safety`,
which that function gives by the name of the margin box.

**What a page and a margin box take.** The properties of CSS 2.1 that Paged Media 3 lists (Appendix A), and of the later ones, whose
behavior there it leaves undefined, those of `tools/css/atrule_properties.tsv`: each logical pair of a listed property, what Chromium, the one browser
that makes margin boxes, applies in them, and every longhand that a listed shorthand sets or resets. The last goes further than Chromium, which takes `font` and drops
`font-variant-numeric`, `font-feature-settings` and the others after it. Any other declaration is dropped with a diagnostic.

**Base URLs.** `gmark_css_atrule_set_set_base_url()` names the base URL of the trees added after it, and `GMARK_CSS_Atrule_Entry::base_url` gives it back: what a `url()` in the rule is relative to.

A counter style's `extends` chain is followed to a base (a cycle makes each style on it extend `decimal`: `extends_cycle`, `resolved_system` numeric), and a descriptor the style does not write
holds the extended style's value. `fallback_style` is the style `fallback` names, `decimal` for an unknown name, never NULL; a loop of fallbacks is not an error, so whoever follows them watches for one
(`fallback_cycle` marks the styles that are on a loop). Both walks are linear in the number of styles however long the chains.

**Predefined counter styles.** The 61 names CSS Counter Styles 3 defines itself (the "Simple" and "Complex Predefined Counter Styles", the legacy aliases among them) and the 134 more of
Ready-made Counter Styles, which its section "Additional Ready-made Counter Styles" says a user agent must include, are constant data, generated from the pinned draft and the pinned document (`tools/css/RMCS_COMMIT`) by `tools/css/gen-counter-styles.py` (`make check-css-counter-styles`): `gmark_css_counter_style_predefined()` gives the user agent's
definition, and a lookup in a set gives it where no rule of the author's has the name. A name the draft defines itself is ASCII lowercased where a value uses it (`list-style-type: LOWER-ROMAN` is `lower-roman`); any other, the ready-made ones too, keeps its case. `decimal`, `disc`, `circle`, `square`, `disclosure-open` and `disclosure-closed` cannot be defined by a
rule. The styles the draft makes by an algorithm have the system `GMARK_CSS_COUNTER_ALGORITHMIC` and `algorithm` says which: the nine longhand East Asian styles (Japanese, Korean and
Chinese, with the character tables read from the draft by the same generator) and `ethiopic-numeric`; `nko-ordinal` adds a dot, and the disclosure glyphs follow the writing mode. Choices where the draft leaves one, or browsers differ:

- A predefined style that names another (`lower-latin` extends `lower-alpha`, `cjk-earthly-branch` falls back to `cjk-decimal`) means the style the document's rules give that name ("the
  predefined ones always lose in the cascade"), not one a shadow tree defines. Firefox does the same in a document; Chromium keeps the user agent's.
- An author's style that extends a predefined one resolves the `fallback` it takes from it in its own tree scope, as Chromium does; the `fallback` taken from an author's style of a tree above
  keeps the meaning it had in that tree.
- The draft calls `japanese-informal` and the others "legacy value aliases". Here they are names of the same definition that are kept as written (neither Chromium nor Firefox knows the names
  they alias), so a rule for `japanese` does not replace `japanese-informal`.
- The longhand East Asian styles have the extended range the draft offers, -9999999999999999 to 9999999999999999.
- Where the draft and Ready-made Counter Styles both define a name, the draft's rule is the style.
- Ready-made Counter Styles writes each style twice, in its style sheet and in the template it shows. Where the two give another prefix or suffix (`urdu`: the style sheet's escape eats the
  space after U+06D4), the template is the style.

Names are scoped to the set's `context` (one set for the document and one for each shadow tree). Container names are not.

**Tree scopes.** `@font-face`, `@font-feature-values`, `@keyframes`, `@counter-style`, `@color-profile` and `@font-palette-values` define global tree-scoped names (CSS Shadow Module 1,
"Tree-Scoped Names and References"): a reference finds the name in the tree scope of the declaration that holds it and, if that tree has none, in the tree of the host, and so on up. Make a set for
each tree scope with the `context` of that scope, and link each set to the one above it with `gmark_css_atrule_set_set_parent()` (from the outside in: the counter styles of a frozen set are
resolved against its parent at that call). The finds that take a reference of a nested tree scope are `gmark_css_atrule_set_font_faces_in()`, `_feature_values_in()`, `_palette_values_in()`,
`_color_profile_in()`, `_counter_style_in()` and `gmark_css_atrule_set_keyframes_in()`: each searches the set and then its parents, stops at the first tree that has the name (a family that a shadow
tree defines is not completed by the faces or the feature values of the document's family of the same name), and says the context of the set it was found in. The `extends` and `fallback` names of
a counter style are references of the tree the rule is in and are resolved the same way. The tree scope whose names a computed value refers to is
`gmark_css_computed_declaration_context(style, property)`: the context of the declaration that gave the value (`font-family`, `list-style-type`, `font-palette`, a `color()`'s profile), which an inherited
value keeps, so that an element of a shadow tree that inherits `font-family` from the document's `body` finds the document's `@font-face` and one that an outer tree's `::part()` rule styles finds
the outer tree's. A `@position-try` name is such a name as well: CSS Shadow Module 1 says that a name other constructs refer to "must be defined as a tree-scoped name", and css-anchor-position-1 says the rules "cascade (overriding each other) the same as @keyframes rules do" (the pinned web-platform-tests `position-try-tree-scoped.html` agrees: a shadow tree's `position-try-fallbacks` finds its own tree's rule, then the ones above, never a tree below). `gmark_css_atrule_set_position_try_in()` says the context it was found in. A `@view-transition` rule is the document's: css-view-transitions-2 resolves "the last `@view-transition` rule in |document|", so a set that is made for a shadow tree collects none, and the document's set gives the last in cascade order.

## Counter text

`gmark_css_counter_style_generate(style, value, options, out)` is the draft's "generate a counter representation" for any style: one a lookup returned, a predefined one, one of
`gmark_css_counter_style_from_symbols()` (a `symbols()` value) or NULL for `decimal`. It appends to a `GMARK_CSS_Counter_Text` and writes neither prefix nor suffix, which
`gmark_css_counter_style_append_prefix()` and `_append_suffix()` append: a `::marker` string is the three, `counter()` the representation alone. The contract of each call is in
`css_counter_style.h`.

- **Range and fallback.** A value outside the range, or one the system cannot represent, is generated with the `fallback` style, and so on down the chain; a loop ends in `decimal`. The
  prefix and suffix stay those of the style that was asked for.
- **Images.** A symbol that is an image is not a byte of the text: `images` lists each with the byte offset it stands at. It counts as one character for `pad` and for the length limit.
- **Length.** A symbolic or additive representation, and one `pad` lengthens, that would be longer than `max_codepoints` (by default 150; 60 is the least the draft allows a limit to be)
  is generated with the fallback style. Every other representation may be as long as the larger of that and 4096 code points. No loop runs as often as a value or an author's number says
  before the limit has been applied to it.
- **Disclosure.** `disclosure-closed` points to the inline end and `disclosure-open` to the block end of `options->flow`; in the sideways modes the character is chosen to point that way
  after the line is turned. Chromium's `counter()` text ignores the writing mode; Firefox does not turn the character back in a sideways line.
- **`calc()`.** A descriptor that is an integer may be a math function; it is resolved when the style is typed, with font-relative lengths taken at the initial font size. A `range` with
  a bound that does not resolve, or whose bounds are backwards once they do, is ignored.
- **`extends`.** A rule with `system: extends` that writes `symbols` or `additive-symbols` defines nothing.

The answers are checked against the draft's own rules, the Web Platform Tests of `css-counter-styles` and the recorded text of two browsers (`make conformance-css-counter-text`); every
test case that is not agreed with, and every difference from a browser, is listed with its reason.

## Limits

`max_descriptors` and `max_children` bound a rule, `max_list` the lists it unfolds; the set has `max_rules` and `max_rule_depth`. A limit is a status with no partial result.

An example: a `@counter-style` rule whose descriptors the draft refuses (a backwards `range`, `fallback: none`) is kept without them.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* An at-rule is typed data: what the grammar and the rules of the draft refuse is dropped with a diagnostic, and the rest is kept. */
static void atrule_counter_style(void) {
  GMARK_CSS_Registry * registry = NULL;
  if (gmark_css_registry_new(NULL, &registry) != GMARK_CSS_OK) {
    return;
  }
  const char * css = "@counter-style roman { system: additive; additive-symbols: 10 X, 5 V, 1 I; range: 10 1; fallback: none; suffix: \". \" }";
  GMARK_CSS_Tree * tree = NULL;
  if (gmark_css_parse_stylesheet(css, strlen(css), NULL, &tree, NULL) == GMARK_CSS_OK) {
    GMARK_CSS_Atrule_Options options = gmark_css_atrule_options_default();
    GMARK_CSS_Atrule * rule = NULL;
    GMARK_CSS_Atrule_Result result;
    if (gmark_css_atrule_parse(registry, &tree->rules[0], &options, &rule, &result) == GMARK_CSS_OK && result.valid) {
      printf("%zu descriptors kept, %zu diagnostics\n", gmark_css_atrule_descriptor_count(rule), result.diagnostic_total);
      char * text = NULL;
      size_t length = 0;
      if (gmark_css_atrule_serialize_buffer(rule, NULL, &text, &length) == GMARK_CSS_OK) {
        printf("%s\n", text);
        gmark_css_atrule_buffer_free(NULL, text);
      }
    }
    gmark_css_atrule_free(rule);
    gmark_css_tree_free(tree);
  }
  gmark_css_registry_free(registry);
}
```

prints

```
3 descriptors kept, 2 diagnostics
@counter-style roman { system: additive; additive-symbols: 10 X, 5 V, 1 I; suffix: ". "; }
```

The validity of an `@property` rule is the answer of the code that registers it. Every descriptor is optional ("While the <custom-property-name> is required, all of the descriptors
are optional"), the prelude may list names, and `@property --gap <length>: 4px;` is the same rule in the statement form: the model keeps the descriptors that are in effect
(`syntax` and `inherits` are always there, with `*` and `true` for what the rule omits or has ignored; an `initial-value` that is ignored is not), the statement's `syntax` and
`initial-value` are there as if it had written them, and the rule is written in the block form
(`@property --gap { syntax: "<length>"; inherits: true; initial-value: 4px; }`).

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* The validity of an @property rule is the answer of the code that registers it. */
static void atrule_property(void) {
  GMARK_CSS_Registry * registry = NULL;
  if (gmark_css_registry_new(NULL, &registry) != GMARK_CSS_OK) {
    return;
  }
  const char * rules[] = {"@property --gap { syntax: \"<length>\"; inherits: false; initial-value: 4px }", "@property --gap { syntax: \"<length>\"; inherits: false; initial-value: 4em }",
                          "@property --any { }", "@property gap <length>: 4px;"};
  for (size_t i = 0; i < sizeof rules / sizeof *rules; i++) {
    GMARK_CSS_Tree * tree = NULL;
    if (gmark_css_parse_stylesheet(rules[i], strlen(rules[i]), NULL, &tree, NULL) != GMARK_CSS_OK) {
      continue;
    }
    GMARK_CSS_Atrule_Options options = gmark_css_atrule_options_default();
    GMARK_CSS_Atrule * rule = NULL;
    GMARK_CSS_Atrule_Result result;
    if (gmark_css_atrule_parse(registry, &tree->rules[0], &options, &rule, &result) == GMARK_CSS_OK) {
      printf("rule %zu: %s\n", i + 1, result.valid ? "valid" : "invalid");
    }
    gmark_css_atrule_free(rule);
    gmark_css_tree_free(tree);
  }
  gmark_css_registry_free(registry);
}
```

prints

```
rule 1: valid
rule 2: invalid
rule 3: valid
rule 4: invalid
```
