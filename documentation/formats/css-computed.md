@page format_css_computed Computed values, shorthands and logical properties

# Computed values, shorthands and logical properties

The registry (\ref format_css_registry "css-registry.md") says what a property's value is; this layer says what it *comes to* on an
element. It **computes** the value of every property of one element from the declarations that won the cascade, the style of the element it
inherits from and the environment; it **maps** logical properties to the physical ones they share a value with; and it **expands** a shorthand
into its longhands and writes a block's longhands back as the shortest shorthands, as CSSOM does. It sits on the property layer; the
cascade and selector matching are not here, they hand this layer their results; `var()` and the other substitution functions are read here (\ref format_css_variables "css-variables.md"). Back to \ref markup_format_references
"Formats".

Include `<ghoti.io/markup/css.h>` (`css/css_computed.h`, `css/css_element.h`, `css/css_logical.h`, `css/css_shorthand.h`).

## Quick start

A style is computed from a **declaration block** (the winners of the cascade, in ascending priority) and the style of the parent. Lengths become
pixels against the font size, a property nobody declares is inherited or initial, and a logical property is the physical one the element's
writing mode says.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

typedef struct {
  const char * name;
  const char * value;
} declaration;

static GMARK_CSS_Declaration_Block * block_of(const GMARK_CSS_Registry * registry, const declaration * list, size_t count) {
  GMARK_CSS_Declaration_Block * block = NULL;
  gmark_css_block_new(registry, NULL, &block);
  for (size_t i = 0; i < count; i++) {
    gmark_css_block_add_text(block, list[i].name, strlen(list[i].name), list[i].value, strlen(list[i].value), false, NULL, NULL, NULL);
  }
  return block;
}

static void show(const GMARK_CSS_Registry * registry, const GMARK_CSS_Computed_Style * style, const char * name) {
  const GMARK_CSS_Value * value = gmark_css_computed_root(style, gmark_css_registry_find_property(registry, name, strlen(name)));
  char * text = NULL;
  size_t length = 0;
  gmark_css_serialize_value_buffer(value, NULL, &text, &length);
  printf("%s: %s\n", name, text);
  gmark_css_serialize_buffer_free(NULL, text);
}

/* A style is computed from the declarations that won the cascade and the style of the parent: lengths become pixels against the font size,
   a property nobody declares is inherited or initial, a logical property is the physical one the writing mode says. */
static void computed_quick_start(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Compute_Context * context = NULL;
  gmark_css_compute_context_new(registry, NULL, NULL, &context, NULL);

  const declaration parent_css[] = {{"font-size", "20px"}, {"color", "red"}};
  const declaration child_css[] = {{"width", "2em"}, {"margin-inline-start", "5px"}, {"border-style", "none"}, {"border-width", "3px"}};
  GMARK_CSS_Declaration_Block * parent_block = block_of(registry, parent_css, 2);
  GMARK_CSS_Declaration_Block * child_block = block_of(registry, child_css, 4);

  GMARK_CSS_Computed_Style * parent = NULL;
  GMARK_CSS_Computed_Style * child = NULL;
  gmark_css_compute_style(context, parent_block, NULL, NULL, false, &parent, NULL);
  gmark_css_compute_style(context, child_block, parent, NULL, false, &child, NULL);

  show(registry, child, "width");
  show(registry, child, "color");
  show(registry, child, "margin-left");
  show(registry, child, "border-top-width");

  gmark_css_computed_free(child);
  gmark_css_computed_free(parent);
  gmark_css_block_free(child_block);
  gmark_css_block_free(parent_block);
  gmark_css_compute_context_free(context);
  gmark_css_registry_free(registry);
}
```

prints

```
width: 40px
color: rgb(255, 0, 0)
margin-left: 5px
border-top-width: 3px
```

`width: 2em` is 40px because the parent's `font-size` is 20px; `color` was not declared and is inherited; `margin-inline-start` of a horizontal
left-to-right element is `margin-left`; a border width keeps its length in the computed value whatever `border-style` is (`medium` is 3px), and is 0 only as the resolved value of a border that is not drawn (Backgrounds 3: the used width is 0 under `none` and `hidden`). A `column-rule-width` or `row-rule-width` keeps its length too, in the computed value and in the resolved one (CSS Multicol 2 removed the zero it had), and the widths inside `repeat()` are converted and snapped as the others are.

## The tree and the environment

The library never owns or walks a tree except through a table of callbacks (`GMARK_CSS_Element_Interface`, css_element.h): `parent`, a separate
`inheritance_parent`, names, classes, attributes, siblings and document order. A callback the table lacks and a computation needs is
`GMARK_CSS_E_UNSUPPORTED` naming it (`gmark_css_element_callback_name()`); it is never worked around. Inheritance is its own callback because
it does not always follow the tree: an SVG `<use>` clone inherits from the `<use>`, and the elements of a shadow tree through the flat tree.

**The flat tree downward.** `flat_child` (optional) gives an element's children in the flat tree one at a time: the first when `previous` is NULL, then the one after `previous`, NULL at the
end, elements only. They are **exactly** the elements whose inheritance parent is that element, so a shadow host's are its shadow root's children, a slot's the nodes assigned to it or else
its fallback, and an element that no slot takes is nobody's child. A table without it has no flat walk: the library does not make one from `first_child` and the shadow callbacks, and
nothing else asks for it. `gmark_css_element_walk_flat_tree()` visits a subtree by it, going back up by the inheritance parent; it allocates nothing, asks a constant number of questions
of each element, and ends a cyclic or absurdly deep or wide answer with `GMARK_CSS_E_LIMIT_ELEMENTS` (`max_depth`, 100,000) or `GMARK_CSS_E_LIMIT_WORK` (`max_elements`, 2^26), and a
child that does not inherit from the element with `GMARK_CSS_E_INVALID`. The Markup adapter, whose documents have no shadow trees, gives the element children.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

typedef struct node {
  const char * name;
  const struct node * parent;
  const struct node * inherits_from;
  const char * font_size;
  GMARK_CSS_Declaration_Block * block;
} node;

static GMARK_CSS_Element_Handle tree_parent(void * user, GMARK_CSS_Element_Handle element) {
  (void)user;
  return ((const node *)element)->parent;
}

static GMARK_CSS_Element_Handle inheritance_parent(void * user, GMARK_CSS_Element_Handle element) {
  (void)user;
  return ((const node *)element)->inherits_from;
}

static GMARK_CSS_Status declarations_of(void * user, GMARK_CSS_Element_Handle element, const GMARK_CSS_Declaration_Block ** block) {
  (void)user;
  *block = ((const node *)element)->block;
  return GMARK_CSS_OK;
}

/* The tree and the inheritance are two things: a clone made for an SVG <use> sits in the shadow tree and inherits from the <use>, not from the
   element it was cloned from. The caller says both. */
static void computed_element(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Compute_Context * context = NULL;
  gmark_css_compute_context_new(registry, NULL, NULL, &context, NULL);

  node root = {"svg", NULL, NULL, "10px", NULL};
  node source = {"symbol", &root, &root, "40px", NULL};
  node use = {"use", &root, &root, "20px", NULL};
  node clone = {"symbol clone", &source, &use, NULL, NULL};
  node * all[] = {&root, &source, &use, &clone};
  for (size_t i = 0; i < 4; i++) {
    gmark_css_block_new(registry, NULL, &all[i]->block);
    if (all[i]->font_size) {
      gmark_css_block_add_text(all[i]->block, "font-size", 9, all[i]->font_size, strlen(all[i]->font_size), false, NULL, NULL, NULL);
    }
    gmark_css_block_add_text(all[i]->block, "width", 5, "2em", 3, false, NULL, NULL, NULL);
  }

  GMARK_CSS_Element_Interface iface;
  memset(&iface, 0, sizeof iface);
  iface.size = sizeof iface;
  iface.parent = tree_parent;
  iface.inheritance_parent = inheritance_parent;
  GMARK_CSS_Declaration_Source source_of = {NULL, declarations_of};

  for (size_t i = 0; i < 4; i++) {
    GMARK_CSS_Computed_Style * style = NULL;
    gmark_css_compute_element(context, &iface, &source_of, all[i], false, &style, NULL);
    char * text = NULL;
    size_t length = 0;
    gmark_css_serialize_value_buffer(gmark_css_computed_root(style, gmark_css_registry_find_property(registry, "width", 5)), NULL, &text, &length);
    printf("%s: width %s\n", all[i]->name, text);
    gmark_css_serialize_buffer_free(NULL, text);
    gmark_css_computed_free(style);
  }
  for (size_t i = 0; i < 4; i++) {
    gmark_css_block_free(all[i]->block);
  }
  gmark_css_compute_context_free(context);
  gmark_css_registry_free(registry);
}
```

prints

```
svg: width 20px
symbol: width 80px
use: width 40px
symbol clone: width 40px
```

`gmark_css_compute_element()` follows the chain of inheritance parents from the root down, iteratively and in work linear in the depth, and
returns the style of the element asked for.

Both functions are told the mode of the element's document with their `quirks` argument (`false` for standards and limited-quirks mode). The mode is
not part of the context, so one context computes for documents of either. A value computed from a style alone, such as the value of a `style()`
container query, is in the mode the style was computed in.

What a style depends on that no document says is the `GMARK_CSS_Environment`: the viewport sizes (small, large and dynamic), what `medium` is, the
device pixel ratio, the color scheme, the language, the base URL, and optional callbacks for what only a font engine, a layout engine or a color
engine knows (font metrics, the `normal` line height, the constants of a math font, container query lengths, colors that need conversion).
Nothing reads the process, the clock or the network. A computation that needs a callback the environment lacks and the specification gives no substitute for (a container query length,
`sibling-index()` without an element interface) fails with `GMARK_CSS_E_UNSUPPORTED` naming what was needed and returns **no** style, never part of one. Font metrics have substitutes (below).
Another exception is a color only the caller can resolve (a system color, `device-cmyk()`, a color in a custom space): it
stays as written, flagged `GMARK_CSS_VFLAG_COLOR_UNRESOLVED`, unless the environment has a color callback to resolve it. `color-mix()`, relative colors, `alpha()` and
`contrast-color()` are computed here (\ref format_css_color_computation "css-color-computation.md").

**Font metrics that are not known.** `ex`, `ch`, `cap`, `ic`, `lh` and their root forms never fail for want of a font. When `font_metric` is NULL, or returns false, what CSS Values 4 says to
assume is used:

| unit | assumed |
|---|---|
| `ex`, `rex` | 0.5em ("a value of 0.5em must be assumed") |
| `ch`, `rch` | 0.5em; 1em when the glyphs are upright (`writing-mode` `vertical-rl` or `vertical-lr` with `text-orientation: upright`), which the query's `writing_mode` and `text_orientation` say |
| `ic`, `ric` | 1em |
| `cap`, `rcap` | the font's ascent, asked of the same callback as `GMARK_CSS_METRIC_ASCENT`; 0.8em when it has none |
| `lh`, `rlh` of `line-height: normal` | `normal_line_height`; 1.2 times the font size when it is NULL or returns false |

The 0.8em ascent and the 1.2 line are the library's figures: the specification states none. A callback that answers with what is not a finite, non-negative length is a failure
(`GMARK_CSS_E_UNSUPPORTED` naming the callback), not an assumption.

**What the query says of the font.** `GMARK_CSS_Font_Query` carries the computed values a face is chosen and measured by. `style` is the keyword of `font-style` (`normal`, `italic`, `oblique`,
`left` or `right`) and `has_oblique_angle` says whether `oblique` has an angle: a bare `oblique` is neither `italic` nor `oblique 0deg`, and the angle it stands for is the caller's to apply. `writing_mode` and `text_orientation` say how a
glyph stands: in `vertical-rl` and `vertical-lr`, `upright` sets both "0" (`ch`) and U+6C34 (`ic`) upright, `mixed` sets U+6C34 upright and "0" rotated, `sideways` rotates both, and in the
sideways writing modes everything is rotated whatever `text-orientation` says. The advance of an upright glyph is its vertical one. `size_adjust` is the computed `font-size-adjust`, NULL for its
initial value: the property changes the size the font is used at and not `font-size`, so `size_px` does not have it and the callback applies it to the metric, and to the height of a normal line.
`oblique_only` says that `font-synthesis-style` is `oblique-only`: text that asks for `italic` is then not set in an oblique face, so a metric is not read from one.

**What a style rests on.** Every value made from an assumption says so, so that a caller that must not lay out from a guess can refuse it by name:

    uint32_t mask = gmark_css_computed_assumed(style, width);   /* 0: nothing was assumed */
    for (uint32_t bit = 1; mask; bit <<= 1) {
      if (mask & bit) {
        refuse(gmark_css_assumed_metric_name(bit));             /* "ex", "rlh", ... */
        mask &= ~bit;
      }
    }

There is a bit for each unit as it was written (`GMARK_CSS_ASSUMED_EX` to `GMARK_CSS_ASSUMED_RLH`), the root forms apart from the others. A root metric is asked with no element, and the mark is
on the style that used the unit. `gmark_css_computed_custom_assumed()` is the same for a custom property and `gmark_css_computed_assumed_any()` is the union over the whole style.

The mark goes with the value: through inheritance, `em`, `rem`, percentages of a font size, `line-height` numbers, `calc()` and `currentcolor`; into a font metric asked of a font that a marked
value described; through registered and unregistered custom properties, `var()`, `inherit()`, `if(style())` and custom functions; and into the values of animations and transitions that were made
from marked ones (a keyframe that replaces a marked underlying value does not carry it). It errs toward marking: a value that read a marked value is marked even where any metric would have
given the same number. A custom property that a marked value left with no value at all makes every name with no value in that style and below answer with the bits.

No computed style marks whether a rule applies. A `@container` condition answered with an assumed metric is marked in the container dependency report instead (`GMARK_CSS_Container_Read::assumed`,
@ref format_css_conditions "css-conditions.md"), for a caller that turns the report on. `@media`, `matchMedia()` and `if(media())` assume in the same way, and only the callbacks of the media
environment (`font_metric`, `normal_line_height`) know that they were asked; a caller that must refuse there answers them or records what it declines. Also not marked: the text a
script reads from an animation's keyframes or gives them (`getKeyframes()`, `setKeyframes()`, `commitStyles()`), and the container sizes that the caller itself supplies.

The marks are no part of `gmark_css_computed_dump()` or `gmark_css_computed_hash()`. The version of a document's computed style (`gmark_cssom_document_computed_style_version()`) moves when they
change, even where the value does not; a style with no mark has the versions it would have without them.

**The `font-size` keywords.** CSS Fonts 4 gives a table of scaling factors for the absolute-size keywords (`3/5`, `3/4`, `8/9`, `1`, `6/5`, `3/2`, `2`, `3`) as "user agent guidelines",
says the user agent "may fine-tune these values", and asks it to avoid sizes under 9 pixels. Browsers fine-tune: Chromium 156 and Firefox 158 give the same sizes at every default font
size from 9 to 16 pixels, which are not the factors, and the factors outside that range. The library gives those:

| `default_font_size` | `xx-small` | `x-small` | `small` | `medium` | `large` | `x-large` | `xx-large` | `xxx-large` |
|---|---|---|---|---|---|---|---|---|
| 16 | 9 | 10 | 13 | 16 | 18 | 24 | 32 | 48 |
| 13 | 9 | 10 | 12 | 13 | 16 | 20 | 26 | 39 |
| 13, quirks mode | 9 | 9 | 10 | 13 | 16 | 20 | 26 | 40 |

and so on for each whole number from 9 to 16 (`<font size>` is these keywords). Quirks mode has a table of its own, equal to the standards one at 16; the mode is that of the style
computation (`GMARK_CSS_Style_Options::quirks`, or the `quirks` argument of `gmark_css_compute_style()` and `gmark_css_compute_element()`). At a size that is not a whole number from 9 to 16 the factors apply, as in both browsers above 16; below 9 they apply too (Firefox does
this, and Chromium keeps `xx-small` and `x-small` at 6 pixels or more). `larger` and `smaller` are `6/5` and `5/6` of the parent's size.

**`font-size: math`.** MathML Core gives the computed value: the inherited size times a factor between the inherited `math-depth` (A) and the element's computed one (B), 0.71 for each
level, except that where the inherited font has an OpenType MATH table the first one or two levels next to 0 and 1 take the table's `scriptPercentScaleDown` and
`scriptScriptPercentScaleDown` (from A <= 0 to B >= 2, the second for the first two levels; from 1, their ratio for the first level; to 1, the first). The constants come from the environment's
`math_constants` callback (`GMARK_CSS_Math_Constants`), asked of the inherited font and only in those cases. A table that has a constant null or not at all gives 0.71 and 0.5041, which is the
same as a font without a table; so without the callback (or when it declines) the size is that of a font without one, and it is marked `GMARK_CSS_ASSUMED_MATH` (named `math`) where a table
could have changed it. Going up (B < A) divides by the factor. `math-depth` is computed first: `auto-add` adds one where the inherited `math-style` is `compact`, `add()` adds its integer, and a
calculation in either is rounded to its integer; `math-depth` and `math-style` are font-affecting properties (CSS Values 4), so an `em` in them is the parent's. The levels are 32-bit integers, so a
size that the factor carries out of the range of a double is the largest double, or 0.

**Not done: a second default size for `monospace`.** Both browsers keep a user preference of its own for the generic family `monospace` (13px in Chromium 156 and 12px in Firefox 158 on
the system they were read on) and scale a size that was inherited or given by a keyword when the family is that generic alone, so `pre` and `code` are smaller than the text around them. No
CSS specification says so and the two do not agree on the number; the environment has one `default_font_size`, and `font-size` does not depend on `font-family` here.

`currentcolor` computes to itself in every property, `color` included (Color 4: "The currentcolor keyword computes to itself"; the computed value of `color: currentcolor` is the keyword, and inherits as the
keyword). Its used value in `color` is "the resolved inherited value", and in any other property the used value of `color` of the same element: `gmark_css_computed_used_color()` gives that color, never
the keyword (the computed value of the style when it is a color, else the parent's used color, the initial `color` at the root, and for a highlight pseudo-element that inherited the keyword the
originating element's). A `currentcolor` inside a mix or a relative color stays the keyword in the computed value of every property but `color`, where it is the inherited color (Color 5, 10.1 and
10.2: the computed value is the function with its arguments computed individually). The *resolved* value that `getComputedStyle()` asks for is the used value (CSSOM, "Resolved Values"), in which
`currentcolor` is the element's color; a caller that resolves a value puts the element's color in its place in the text and then asks
`gmark_css_color_compute_text()` for the text the color computes to (`color(srgb 0 0.5 0.5)` for `color-mix(in srgb, rgb(0 255 0), blue)`).
The text has the numbers a page is shown; a caller that reads the color from it asks for every digit with `GMARK_CSS_NUMBERS_EXACT` in the options.

**Colors in a filter.** Filter Effects 1 says "The values in a <filter-function> are computed as specified, with these exceptions: Omitted values are included and compute to their
defaults. drop-shadow() starts with the computed value of <color> followed by the computed value of the <length> values." and that to serialize one is to "serialize as per their individual
grammars, in the order the grammars are written in". The computed `drop-shadow()` is therefore the color first, wherever the author wrote it (`drop-shadow(1px 2px red)` is
`drop-shadow(red 1px 2px 0px)`), a missing color `currentcolor` (which "computes to itself", Color 4: `drop-shadow(1px 2px)` is `drop-shadow(currentcolor 1px 2px 0px)`) and a missing blur
radius `0px`. The color itself is the computed color of every property of this layer: the declared form, a named color as its lower-case keyword (`red`), a hex color, `rgb()`, `hsl()` and
`hwb()` as `rgb()` or `rgba()`, a mix or a `light-dark()` computed, `currentcolor` kept. Color 4 says the computed value of a named color "is the corresponding sRGB color", and this layer
keeps the keyword for every property (`color`, `fill`, `text-shadow` and the rest), so that a caller reading the style reads the author's color and the CSSOM layer's *resolved* value, which
is the used value ("The resolved value of a <color> is its used value"), is the one that writes `rgb(255, 0, 0)` for `red` and the element's color for `currentcolor`; it is what Chromium and
Firefox answer for `getComputedStyle()` (`drop-shadow(rgb(255, 0, 0) 1px 2px 0px)`), case by case. A caller that wants the used color from a style puts the element's color in place of
`currentcolor` and converts the text, as above.

**System colors.** A system color (`Canvas`, `AccentColor`, ...) or a deprecated one is the caller's: `resolve_color` of the environment is asked, and where there is none, or it returns false, the color stays as written and is flagged `GMARK_CSS_VFLAG_COLOR_UNRESOLVED`, so a caller that resolves them in the scheme and the forced-colors mode it knows (a renderer with its own table) reads the keyword, the initial `color` (`canvastext`) included. With `system_color_palette` set in the environment the color is instead the one of a default light palette, written as `rgb()` in every place a color is computed (a system color alone, in a mix or a relative color, the initial `color`): Color 4 says the computed value of a system color is its color, and Chromium 156 and Firefox 158 both answer `rgb()`. The palette is the twelve values the two answer alike (`Canvas` 255 255 255, `CanvasText` 0 0 0, `LinkText`, `VisitedText`, `Field`, `FieldText`, `ButtonText`, `Mark`, `MarkText`, `HighlightText`, `SelectedItemText`, `AccentColorText`) and Firefox's for the seven they answer differently (`ButtonBorder`, `ButtonFace`, `ActiveText`, `GrayText`, `Highlight`, `SelectedItem`, `AccentColor`); a deprecated system color is the color of the modern one Color 4 names. The scheme is not read: a caller with a dark scheme gives `resolve_color`. In forced colors mode with a theme of the environment (`GMARK_CSS_FORCED_COLORS_LIGHT` or `_DARK`) the emulation palette of Color Adjust 1 answers instead of both, in the theme's own scheme.


## System fonts

`font: caption | icon | menu | message-box | small-caption | status-bar` (CSS Fonts 4, `<system-font-family-name>`) sets `font` "as a whole", with values only the platform has. The library
has no font source, so the caller supplies them.

**In a declaration** the shorthand expands, as one that holds `var()` does, to every longhand of `font` and every property it resets, each pending: `getPropertyValue("font")` is the keyword
(lower case), each longhand and `font-variant` the empty string, and `cssText` is `font: menu;`. Once a longhand of `font-variant` is set again, `font-variant` is written from it (`tabular-nums`), the others being their initial values. Setting a longhand afterwards leaves the others pending; `font` is then the empty string and
`cssText` writes the pending longhands with no value (`font-style: ;`), as Chromium 156 and Firefox 158 do. The keyword is a system font only as the whole value of `font`: in `font-family`,
and in `font: large menu`, it is a family name.

**When a style is computed**, `GMARK_CSS_Environment::system_font` is asked for the keyword and fills a `GMARK_CSS_System_Font_Description`: family, size, weight, width, line height, style
and style. A field left zero, and every sub-property no field names (`font-kerning`, `font-size-adjust`, all of `font-variant`), is its initial value, which is what the draft
asks of a property the platform has no preference for. The values then compute, inherit, are what `em` is of, interpolate and transition as any other values of those properties do. A
`var()` that yields a system font keyword in `font` is one too. An answer out of range fails the computation with `GMARK_CSS_E_INVALID` naming `system_font`.

**With no callback**, or one that returns false, every longhand takes its initial value: the family is `default_font_family`, the size `default_font_size`, and the rest `normal`. The draft
permits it ("the user agent should either intelligently substitute [...], or substitute a user agent default font"), and a read never fails for want of a platform. The browsers give a
platform's answer (headless on Linux, Chromium 156 gives 16px Arial and Firefox 158 14px sans-serif for all six), so no value is common to them.

**When the platform's answer changes**, a caller that computes styles itself computes them again; a caller of the CSSOM layer calls `gmark_cssom_document_environment_changed()`, which drops
the styles the document kept.

## Shorthand longhands that a text cannot say

A longhand left pending by a shorthand (`var()`, a system font) once the shorthand cannot be written (a longhand of it was set or removed since) has no text: `cssText` writes it with no
value (`margin-right: ;`). The style keeps it all the same. A style sheet rule that no mutation has touched is compiled from its own syntax; a rule edited through the object model (a style
rule, nested declarations, a mixin's body, a keyframe) is compiled with what its declaration block holds; and the style of an element with an edited `style` declaration reads that block
(`GMARK_CSS_Style_Options::style_attribute_block`). What is lost is only what goes through text a caller carries: a `cssText` read and assigned again, to a rule or a declaration, drops
those longhands, as it does in both browsers. In the keyframes of such a rule, `GMARK_CSS_Keyframe_Property::shorthand` names the shorthand a pending longhand takes its value from.

## The legacy flexible box

The Compatibility Standard names five properties of the 2009 box model and the pin lists them with no definition; `-webkit-box-direction`, which Chromium and Firefox have too, the pin does not
list at all. Each is a property of its own, not inherited, with the keywords and numbers
that Chromium 156 and Firefox 158 take, and **none is tied to the flexbox or alignment property of a similar name** (neither engine does that: `-webkit-box-orient: vertical` and
`-webkit-box-direction: reverse` do not set `flex-direction`, and `flex-direction` does not set it):

| property | values | initial | computed |
|---|---|---|---|
| `-webkit-box-align` | `start`, `end`, `center`, `baseline`, `stretch` | `stretch` | as specified |
| `-webkit-box-direction` | `normal`, `reverse` | `normal` | as specified |
| `-webkit-box-flex` | `<number [0,∞]>` | `0` | the number |
| `-webkit-box-ordinal-group` | `<integer [1,∞]>` | `1` | the integer |
| `-webkit-box-orient` | `horizontal`, `vertical`, `inline-axis`, `block-axis` | `horizontal` | `inline-axis` is `horizontal` and `block-axis` is `vertical`, whatever the writing mode |
| `-webkit-box-pack` | `start`, `end`, `center`, `justify` | `start` | as specified |

Where the engines differ: Chromium takes a negative `-webkit-box-flex` and Firefox does not (not negative here); Firefox takes a `-webkit-box-ordinal-group` of `0` and Chromium does not
(from 1 here); Firefox interpolates `-webkit-box-flex` and Chromium animates none of the five (interpolated here); every other of the six, `-webkit-box-direction` among them, is discrete in both. Firefox's
`-moz-box-*` names are not in the registry.

`display` takes `-webkit-box`, `-webkit-inline-box`, `-webkit-flex` and `-webkit-inline-flex`. The last two compute to `flex` and `inline-flex`. The first two keep their keyword;
`-webkit-inline-box` is blockified to `-webkit-box`; and their children are not blockified. A box of either that is **vertical** (`-webkit-box-orient`) and whose `continue` is `collapse`, `discard` or `-webkit-legacy`
(`-webkit-line-clamp` sets `-webkit-legacy`) computes to `flow-root`, or to `inline-block` if it is inline-level, as both engines compute it. Since that loses what the box was,
`gmark_css_computed_is_vertical_webkit_box()` says whether `display` was specified as a legacy box and the box is vertical, which is the condition under which `continue: -webkit-legacy` takes
effect (CSS Overflow 4). The other values of `continue` are CSS Overflow 5's `overflow`, `paginate` and `fragments`; `fragments` computes to `overflow` on an element with layout containment
(`contain: layout`, `content` or `strict`, or a `content-visibility` of `auto` or `hidden`). A layout clamps lines when the computed `continue` is `collapse` or `discard`, or is `-webkit-legacy` and that function is true.

## The top layer

CSS Positioned Layout 4, "Top Layer Styling", changes two computed values of an element that is *rendered in the top layer* (its computed `overlay` is `auto`: it is in the top layer, or a
transition of `overlay` still holds it there), and of a `::backdrop`:

- "If its specified display property is display/contents, it computes to display/block." An element that `contents` makes `none` (a replaced element) stays `none`, as in Chromium 156 and
  Firefox 158.
- "If its specified position property is not absolute or fixed, it computes to position: absolute." What follows from `position` follows: `float` computes to `none` and `display` is
  blockified. `gmark_css_computed_is_initial()` answers for `position` against that value.

The text names no exception, so the root element is one (Chromium keeps a top-layer root `static`; Firefox does for a fullscreen root and not for a popover one). A `::backdrop` computes so
whether or not its element is in the top layer: without that it has no box, and both browsers answer `getComputedStyle()` with these values. A `::before` or `::after` of an element of the
top layer is not in it, and no pseudo-element computes `overlay` to `auto`. The other qualities of the section (the containing block, the stacking context, the static position, an ancestor
with `display: none`) are a layout's.

## `-webkit-fill-available`

`width`, `height`, `inline-size`, `block-size` and their `min-` and `max-` forms take `-webkit-fill-available`, the name content used for `stretch` before there was one. CSS Sizing 4 as pinned
does not name it. The specified value keeps the name (`el.style.width` reads back what was written, as in Chromium 156 and Firefox 158) and the **computed value is `stretch`**, as a `calc-size()`
basis too (Chromium keeps the name inside `calc-size()`), so a layout reads one keyword.

- Chromium takes it in all twelve properties; Firefox in `width`, `height`, `inline-size` and `block-size`.
- `flex-basis` does not take it (Chromium refuses it there; Firefox takes it), nor does `column-width`.
- `-moz-available` and `fill-available` are not taken.

## `calc-size()` and `interpolate-size`

A sizing property (`width`, `height`, `inline-size`, `block-size`, their `min-` and `max-` forms, and `flex-basis`) takes `calc-size(<basis>, <calculation>)` (CSS Sizing 4, section 7).
"Before used value time, calc-size() functions are not resolved or simplified", so the computed value keeps both arguments:

- The **basis** is a size keyword, `fit-content(<length-percentage>)`, a `<length-percentage>`, `any`, or another `calc-size()`. Nesting is kept; the keyword alias `-webkit-fill-available`
  computes to `stretch`.
- The **calculation** is the simplified tree, with lengths in px and `size` as a symbol. When it has no `size` it may simplify to a plain length or percentage.

`anchor-size()` may stand in either argument (Anchor Positioning 1: it "resolves to a <length>" in the sizing properties; Chromium 156 takes it in both), and its fallback takes no
`size` (Chromium refuses it). The computed value keeps a function the computed layer cannot decide and replaces one it can by its fallback, as in any calculation (below).

`gmark_css_calc_size_parts()` returns the two parts. `gmark_css_calc_size_resolve()` finds the used size. The layout supplies the used size of the basis, which for a nested `calc-size()`
is that function's own result, and a `GMARK_CSS_Math_Env`: `has_percent_basis` says whether percentages are definite ("evaluating any percentages normally (if they are definite) or
against 0px (if they are not)"), and `anchor` answers the `anchor-size()` functions of the calculation. An anchor function that is not answered and has no fallback leaves the value
unresolved (`*resolved` false). A basis that is an `anchor-size()` or a calculation is the layout's to resolve with `gmark_css_value_resolve_length()`.

Interpolation follows 7.3:

- A `<length-percentage>` is `calc-size(any, value)` and a size keyword is `calc-size(keyword, size)`.
- Each side is then "prepared": a nested basis is replaced by its own basis, with its calculation substituted for `size`. A length basis becomes `any` with the length substituted. A percentage
  basis becomes `100%`, de-percentified (`N%` is `size * N/100`) and substituted.
- Two bases that are the same, or where one is `any`, interpolate their calculations. Any other pair is discrete. So is a substitution that would make a calculation longer than 64 KiB
  ("If this substitution would produce a value larger than an UA-defined limit, return failure").
- Composite addition and accumulation add the two calculations.

Where one side is a `calc-size()`, these rules apply whatever `interpolate-size` is. A size keyword meets a `<length-percentage>` only on the twelve sizing properties (not `flex-basis`), and
only when the element's `interpolate-size` is `allow-keywords`. "The element" means:

- for an animation, its non-animated style (a keyframe's own `interpolate-size` is ignored, since the property is not animatable);
- for a transition, its after-change style.

Both readings are what the pinned interpolate-size-which-value.html tests.

The results are the pinned calc-size-interpolation-expansion.html's except in two places:

- The text substitutes a nested basis where Chromium keeps the nesting. The two results are the same size.
- The text keeps `(1 * size)`: Values 4's simplification multiplies out only a product of numeric values.

## Motion paths and 3D

The motion path properties (CSS Motion Path 1) compute as their definitions say, with lengths in px:

- `offset-path` is `none`, a `ray()`, a `url()`, a `<basic-shape>` and/or a `<coord-box>`. A `ray()` has its angle in degrees, its default size and `at` position omitted, and a written
  position computed. `xywh()` and `rect()` become `inset()`, and the `<coord-box>` is written after the shape.
- `offset-distance` is a computed `<length-percentage>`.
- `offset-position` is `normal`, `auto` or a computed `<position>`, and `offset-anchor` is `auto` or a computed `<position>`.
- `offset-rotate` is an angle, optionally preceded by `auto` (`reverse` is `auto 180deg`).

These are what Chromium 156 and Firefox 158 answer, with two exceptions where the pinned text decides against both:

- A `path()` keeps its fill rule.
- A `url()` keeps its `<coord-box>`.

An `ellipse()` has two radii or none, each an extent or a length, as in both browsers: one radius is refused. Images 4's `<radial-size>`
reads the other way on both; the working group decided against one radius (csswg-drafts 2175) and discusses the grammar (10812).

What happens at used-value time is the layout's job:

- the default path when only a `<coord-box>` is given ("inset(0 round X), where X is the value of 'border-radius' on the element that establishes the containing block");
- `path("m 0 0")` for a `url()` that names no shape element;
- the offset starting position used as a shape's omitted `at <position>`.

`perspective` is `none` or a px length, and `perspective-origin` is a computed `<position>`. The `getComputedStyle()` of a laid-out box reports the used length pair, which this layer does
not.

`transform-style` computes to the keyword written. A computed `preserve-3d` makes a stacking context and a containing block for all descendants. Its **used** value is `flat` when a
grouping property value is present (CSS Transforms 2, "Grouping property values"), and every one of those is a computed-value matter:

- `gmark_css_computed_grouping()` returns which are present: `overflow`, `opacity`, `filter`, `clip`, `clip-path`, `isolation`, `mask-image`, `mask-border-source`, `mix-blend-mode`,
  a `view-transition-name` (CSS View Transitions 1), and paint containment from `contain` or `content-visibility`, where paint containment takes effect.
- `gmark_css_computed_used_preserve_3d()` returns whether the used value is still `preserve-3d`, the condition for making or extending a 3D rendering context.

Both take whether the element is replaced, which the style cannot know. A replaced element's `display: inline` box is atomic, so paint containment applies to it.

## Blockification, inlinification, orthogonal flows and bidi isolation

The computed `display` is the box type after CSS Display 3's automatic transformations (2.7), so a layout does not repeat them.

- **Blockification**: the root element, a floated or absolutely positioned box, and an item of a flex, grid or grid lanes container (`grid-lanes`, `inline-grid-lanes`; CSS Grid 3).
- **Inlinification**: an in-flow box directly contained by a ruby container, ruby base container, ruby annotation container, ruby base box or ruby annotation box (CSS Ruby 1, box
  fixup); by a run-in box with a `flow` inner type (CSS Display 3); or by an inline box that is itself so contained, to any depth. A `block` or `flow-root` box becomes `inline-block`,
  `list-item` becomes `inline flow-root list-item`, `flex`, `grid` and `table` their inline forms, `block ruby` becomes `ruby` and `-webkit-box` `-webkit-inline-box`. A layout-internal box
  (a table part, a ruby base, text or container) is not changed. A replaced element is no inline box, so nothing inside it is inlinified through it. An out-of-flow box is blockified instead.
- "Directly contained" is a question of boxes: a `display: contents` element passes on what its parent's box does, its `::before` and `::after` included. The anonymous boxes that Ruby 1
  makes (a ruby container around a misparented annotation, a base around bare text) hold only boxes that are already inline-level or ruby boxes, so they change no computed value. A
  `display: block ruby` element generates a block box and an inline ruby container inside it; its children are in the container, and are inlinified.
- The box above is the style given as the parent (the inheritance parent: the slot of an assigned element, the `::details-content` of a `details`), as for blockification.
- **`math`**: the inner type is for MathML boxes. On every other element, and on every pseudo-element, it computes to `flow` before any other adjustment, so `math` and
  `inline math` are `inline` and `block math` is `block`. `math` alone is `inline math`, and is how that is written. Where a computation knows no element, the inner type stays. This is what
  the web-platform-tests of CSS Display ask and Chromium 156 does; Firefox 158 does not take the value. On a MathML element MathML Core ("The display: block math and display: inline math
  value", pinned at `tools/css/MATHML_COMMIT`) decides the rest: an `mtable` with `block math` or `inline math` computes to `table` or `inline-table` (`math` alone, `inline math`, is
  `inline-table`), an `mtr` to `table-row` and an `mtd` to `table-cell`, before blockification, so a positioned `mtr` is `block` as a positioned `table-row` is; a value that is not of
  the math kind is left alone, and so is an element of another namespace named `mtable`. "The float property does not create floating of elements whose parent's computed display value is
  block math or inline math, and does not take them out-of-flow": a float under such a parent is no reason to blockify (the computed `float` is what was specified; a positioned box is
  still blockified, as Core's layout allows it). Where Chromium 156 differs the page is followed: Chromium blockifies the children of a MathML box (an `inline math` child computes to
  `block math`, and `mtable`, `mtr`, `mtd` to `table`, `table-row`, `table-cell` only by its own sheet, where the specified `display: math` of an `mtd` is `block math`), which Core does not say.
  The default `display` of MathML elements is in the sheet of the CSS modules (css-html-ua-sheet.md).
- **Bidi isolation** (CSS Ruby 1, "Bidi Reordering"): on an element whose computed `display` is a ruby container or an internal ruby box, a `unicode-bidi` of `normal` or `embed` computes to
  `isolate` and `bidi-override` to `isolate-override`. The initial value and an inherited one are treated the same way.

Firefox 158 computes these values as written here. Chromium 156 knows `ruby` and `ruby-text` only, forces no isolation, and inlinifies a list item to `inline list-item`. Both browsers
inlinify the `display` of elements inside an inline `svg`, which have no CSS boxes; here they keep theirs. Neither browser has `run-in`, nor
`grid-lanes` unless its experimental features are switched on.

- **Orthogonal and other changed flows** (CSS Writing Modes 4, 3.2): a box whose computed `writing-mode` differs from its parent box's has a `flow-root` inner type wherever the
  specified one is `flow`: `inline` computes to `inline-block`, `block` to `flow-root`, `list-item` to `block flow-root list-item`, `run-in` to `run-in flow-root`. The parent box is
  the nearest ancestor that is not `display: contents`; the root element has none. The inner type asked about is the specified one, so an `inline-block` that blockification made a
  `block` stays one, and a floated or positioned `inline` or `block` is `flow-root`. `ruby-base` and `ruby-text` have a `flow` inner type but no spelling with another, so they show it
  only when blockification has made them blocks. Replaced elements, form controls and SVG elements are not excepted. Chromium 156 and Firefox 158 compute `inline` to `inline-block`
  as here (SVG and replaced elements included) and leave `block` and the other `flow` types as they are.

- **Inter-character annotations** (CSS Ruby 1, "ruby-position"): the **computed** `writing-mode` of a ruby annotation box, an element or pseudo-element whose computed `display` is
  `ruby-text`, is `vertical-rl` when its annotation container has `ruby-position: inter-character` and the ruby container is `horizontal-tb`. No declaration changes it, what the annotation
  holds inherits it, and the annotation's logical properties are mapped by it. The annotation container is the parent box when that is a `ruby-text-container`; otherwise it is anonymous and
  has the parent box's `ruby-position`, so a `ruby-position` on the annotation itself or on a `display: contents` element between them has no part. The ruby container's writing mode is that of
  the box above a `ruby-text-container`, and of the parent box otherwise. In a vertical or sideways ruby container the value is `over` and nothing is forced. A floated or positioned
  `ruby-text` is blockified, is no annotation box and is not forced. The annotation container's own `writing-mode` is not changed, and neither is that of an element directly in it, whose text
  an anonymous annotation box wraps. That anonymous box has no computed style: a layout gives it `vertical-rl` itself. In a vertical or sideways writing mode `ruby-position` stays
  `inter-character` (its computed value), and a layout uses `over`. Chromium 156 and Firefox 158 do not take the value.

## How a value is computed

Every property of the pin has a **class** (`gmark_css_compute_class()`), taken from the sentence the pin gives for its computed value and held by a
gate (`make check-css-compute`): every property is classified, has an algorithm of its own, or is listed as unimplemented with a reason. The
properties that are inherited, and those of SVG 2's presentation attributes, may not be unimplemented; none of the pin's properties is, so a style has a computed value for every longhand
(`gmark_css_computed_is_initial_status()` answers OK for each).

A calculation of a percentage and a length stays a calculation, except that a sum which is the whole value and whose length is zero is the percentage alone (`calc(10% + 0px)` computes to
`10%`), as Chromium and Firefox have it: a table cell of that width has a percentage width. The zero stays beside a zero percentage (`calc(0% + 10px)`) and inside a function (`min(10% + 0px, 50px)`),
where the browsers differ, and in the specified value, as Values 4, 10.10 has it.

`-webkit-user-select` is the alias of `user-select` that UI 4 requires. `glyph-orientation-vertical` is
the shorthand of `text-orientation` that Writing Modes 4 makes of it: `auto` is `mixed`, `0deg` and `0` are `upright`, `90deg` and `90` are `sideways`, and every other value (`180deg`, `0.25turn`, `90rad`,
`calc(90deg)`, `45`) is invalid. A block holds `text-orientation` after a declaration of it, and reads the shorthand back as `auto`, `0deg` or `90deg`; `cssText` never writes the
old property from the new one. `page-break-before`, `page-break-after` and `page-break-inside` are the legacy shorthands of `break-before`, `break-after` and `break-inside` that Fragmentation 4 makes of
them: `always` is `page` and the other values are themselves; the shorthand is read back as `always` for `page` and as nothing for a value it does not have (`column`), and `cssText` never writes it
(Cascade 5). `voice-family` is a list of `<string>` or identifier-sequence voice names, `<generic-voice>`s (`child male 2`) and `preserve`; a sequence of identifiers computes to the string of them
joined by single spaces (`a  b` is `"a b"`), as Speech 1 says, the gender keywords, `preserve`, `default` and the CSS-wide keywords are not names unless quoted, and the initial value, which Speech 1 leaves to the
implementation, is `neutral` (no preference of gender or age). `preserve` "behaves as inherit when applied to the root element", so it computes to the initial value there. The speech properties are in the registry:
`voice-volume` computes to `silent`, or a keyword and a decibel offset that is not zero (an offset by itself is relative to the inherited level, and offsets
combine additively); a `voice-pitch` or `voice-range` that is a keyword by itself, or a frequency with `absolute`, computes, and a keyword with an offset
(a percentage, a frequency or semitones), or an offset by itself, needs the voice's frequency table and is `GMARK_CSS_E_UNSUPPORTED` naming the property.

Some of the specifications' rules are easy to misread, and this layer follows the served drafts: an absolutely positioned or fixed box has `float: none`
("A position value of absolute or fixed blockifies the box, causes float to compute to none" - CSS Positioned Layout 3); blockification sets the outer
display type to `block` and keeps the inner one, except that "an inline block box (inline flow-root) is blockified, it becomes a block box (losing its flow-root
nature)" and "a layout-internal box is blockified, its inner display type converts to flow" (CSS Display 3, 2.7), so a floated `display: inline-block` is `block`
and a floated `display: table-cell` is `block`, `inline math` is `block math`; and `inherit` takes the parent's computed value ("the property's specified and
computed values are the inherited value" - CSS Cascade 5), to which `display`, `float` and `unicode-bidi` make the adjustments the element's own box calls for, as Chromium and Firefox do
(`display: inherit` under an `inline` parent is `block` on a floated or absolutely positioned child, and `float: inherit` is `none` on an absolutely positioned one). No other property
is adjusted after `inherit`, so `border-top-style: none; border-top-width: inherit` has the parent's width, and a width of its own keeps its length as well (only the resolved value is 0 under `none`). `display: contents` is `none` on the element's own box wherever CSS Display 3, Appendix B says so ("For all MathML elements, display: contents computes to display: none."): the HTML elements `br`, `wbr`, `meter`, `progress`, `canvas`, `embed`, `object`, `audio`, `iframe`, `img`, `video`, `frame`, `frameset`, `input`, `textarea` and `select`, every MathML element, and an SVG element other than a container that is rendered, a text content child or `use`; every other HTML element, `button`, `details`, `fieldset` and `legend` included, keeps it, and so does a pseudo-element of any of them. It comes before the blockification of the root, so such a root is `none` too. Where the engines differ from the appendix or from each other the appendix is followed: Firefox computes an `area` to `none` and neither engine's own sheet lets a `frameset` take the value, Chromium computes an SVG `a` and `textPath` to `none`, and Chromium computes a MathML or SVG root to `block`. The rule
needs the element, so a computation with no tree keeps it; `color-scheme: normal` is the page's scheme (the used scheme of the root, which every style of a chain carries; for a subtree computed without its ancestors, `GMARK_CSS_Compute_Options::root_scheme`), the user agent default (light)
when the page declares none, and not the environment's preference (CSS Color Adjust 1, 2.3), so below a root that declares `dark` an element with `color-scheme: normal` takes the second argument of `light-dark()`; a `caret-color` whose second value is `auto` is the color alone; a `<ratio>` whose components are calculations that are numbers is the plain ratio (`aspect-ratio: sign(1rem - 1px) / 2` is `1 / 2`); `stroke-dasharray` is one comma separated list whichever way the dashes were written (SVG 2); a basic shape (`clip-path`, `shape-outside`, `offset-path`, `border-shape`) computes as Shapes 1, 3.2 and 3.3 say: "All <basic-shape-rect> functions compute to the equivalent inset() function" (`rect(0 1% auto 3em)` is `inset(0px 99% 0% 48px)`, `xywh()` likewise), "<position> serialization rules mean that keywords compute to percentages, and serialize in horizontal-vertical order" (`circle(at top 0% right 10%)` is `circle(at 90% 0%)`), "default values do not show up in the serialization" (a `closest-side` radius, the reference box that is the property's default, the default size of a `ray()`, the defaults of an arc of `shape()`), the angle of a `ray()` is in degrees, equal offsets of an `inset()` are one, and the lengths of every function are absolute; the data of a `path()` is left as written; a gradient is written without its defaults (Images 3 and 4: `to bottom` and the half turn, `in srgb` where every color is of the legacy syntax and `in oklab` where one is not, the size `farthest-corner`, a centered position, `from 0deg`, a shape that its lengths or a lone extent imply), with percentage positions and a stop of two positions as two stops; a filter function has its omitted arguments (Filter Effects 1, 6.2: "Omitted values are included and compute to their defaults."), percentages as numbers and amounts clamped, and `drop-shadow()` its `currentcolor` and `0px` blur; `word-spacing: normal` computes to
`0px`, and a zero `letter-spacing` to `normal`, as the pinned tests expect; and a bare `font-style: oblique` stays `oblique` ("the keyword specified, plus angle in degrees if
specified").

The mixes and the easing functions follow their drafts' serialization. `dynamic-range-limit-mix()` is written with `standard`, `constrained` and `no-limit` in that
order, the percentages normalized to sum to 100% and a limit at 0% left out (a mix that is all of one limit is that limit; CSS Color HDR 1, 3.3). `palette-mix()`
writes the percentages that were omitted (they share what the written ones leave, CSS Values 5, 6.1), leaves out the interpolation method when it is the default
`in oklab`, and leaves out the percentages when the shares are equal; percentages that are all written are kept as written. `step-start` and `step-end` are
`steps(1, start)` and `steps(1)`, a step position of `end` or `jump-end` is not written, and a count below the least the position allows (1, or 2 for `jump-none`)
is that least (CSS Easing 2, 2.3.1). `linear()` turns a control point with two input progress values into two points and puts the positions in ascending order
(2.1.1); a position that was not written is not filled in. `text-justify: distribute` is `inter-character`, `container-type` takes `anchored`, and the keywords
`auto` and `match-element` of `view-transition-name` are written in lower case.

**`anchor()` and `anchor-size()`** (Anchor Positioning 1, "Resolution of anchor()" and "Resolution of anchor-size()"). "An anchor() function is a resolvable anchor function only if all the following conditions are true: It's applied to an absolutely positioned box. If its `<anchor-side>` specifies a physical keyword, it's specified in an inset property applicable to that axis. There is a target anchor element for the box it's used on, and the `<anchor-name>` value specified in the function. If any of these conditions are false, the anchor() function computes to its specified fallback value. If no fallback value is specified, it makes the declaration referencing it invalid at computed-value time." (for `anchor-size()` the first and the last). The computed layer decides the conditions that are facts of the computed style of the box: the box is absolutely positioned when its `position` is `absolute` or `fixed`; a physical side (`top`, `bottom`, `left`, `right`) is in the property of its axis (`left` and `right` of the horizontal one, a logical inset property by the box's `writing-mode`); and a function with no `<anchor-name>` is for the default anchor element, which `position-anchor` gives (`none` is none, and `normal` "behaves as none" when `position-area` is `none`; both are computed ahead of every property an anchor function is valid in, `tools/css/compute_order.tsv`). A function that cannot be resolved is its fallback, computed as any other length (`2em` is `20px` at 10px, and a calculation holding the function is rebuilt with the fallback in its place) or, with none, makes the declaration invalid at computed-value time (the inherited or the initial value, as `unset`). A function that may still be resolved is kept as it was written: whether an anchor of a given name exists, and whether the implicit anchor element that a host language defines (and `auto`, `match-parent` or a name as `position-anchor`) is acceptable, are facts of the tree and of the boxes that only a layout knows, and so is the resolved value of the properties they decide (`left`, `top`, the sizes and the margins), which the layout interface gives (`GMARK_CSSOM_ORIGIN_ABSENT_LAYOUT` when it does not).

**What a layout does with a function that was kept.** `GMARK_CSS_Anchor_Function` (css_math.h) is its parts: which function, the anchor name if one is written (its tree scope is the property's `gmark_css_computed_declaration_context()`, also when the name reached the property through a `var()`: CSS Shadow takes the tree of the declaration that references the name), the side or the size keyword or the percentage, and the fallback, computed. A function that is a value of its own gives them with `gmark_css_value_anchor()`; one inside a calculation is a leaf of `GMARK_CSS_Value::math` whose `anchor` field has them. To get a length, give `GMARK_CSS_Math_Env::anchor`: it is asked once for each function and answers in CSS pixels, or says the function cannot be resolved, and then the fallback is computed by the same environment (with none, the value is unresolved). `gmark_css_math_resolve()` does that for a calculation and `gmark_css_value_resolve_length()` for a value of any form.

**The static position** (CSS Positioned Layout 3) is where the box would be with `position: static` and `float: none`, which can ask for another `display` than the computed, blockified one: `gmark_css_computed_static_display()` gives it (the computed `display` where neither the float nor the position blockified the box; blockification that has another cause, as for a flex item, stays).

A unit is written in lower case in a computed value as in a specified one (Values 4, 6.2: "Units are ASCII case-insensitive and serialize as lowercase, for example 1Q serializes
as 1q"; `1Hz` is `1hz`), except `dB`, the unit of the `<decibel>` of `voice-volume`, which keeps the capital Speech 1 gives it; `st`, the unit of the `<semitones>` of `voice-pitch`,
is lower case. A keyword the grammar names is written in lower case whatever case it was written in, and a name the author chose keeps its case. A `random()` is written with its key
simplified (Values 5, 9.4.1: `element-scoped ua-width-1` for the key of the first `random()` of `width` that has none).

| Class | What it does |
|---|---|
| identity | the computed value is the specified value |
| by type | each value type computes as Values 4 says: absolute lengths to `px`, font-relative lengths against the element's computed `font-size` (`rem` against the root's), viewport lengths against the environment, angles to `deg`, times to `s`, frequencies to `Hz`, resolutions to `dppx`; percentages kept; math functions simplified and clamped to their slot; `light-dark()` resolved from the color scheme; `currentcolor` kept; relative URLs resolved against the base URL of the style sheet the declaration is in, or the environment's where the sheet has none; lists item by item |
| algorithm | the property's own: `font-size` keywords, `larger` and `smaller`, `bolder` and `lighter`, `line-height`, border and rule widths (keywords to px, snapped to device pixels), blockification of `display`, `content`, `text-decoration` and the others the specification writes as prose |
| unimplemented | `GMARK_CSS_E_UNSUPPORTED` naming the property when a declaration needs it computed |

`initial`, `inherit` and `unset` are applied here, and `all` is a declaration at its place in the block (a later declaration of a property beats
it, an earlier one does not; it spares `direction`, `unicode-bidi` and the custom properties). `revert` and `revert-layer` are results of the
cascade and are refused as inputs. A value that holds `var()`, `env()`, `attr()`, `if()` or another substitution function is **pending**, and is substituted here:
\ref format_css_variables "css-variables.md" says how.
`sibling-index()` and `sibling-count()` are answered by the element tree and are `GMARK_CSS_E_UNSUPPORTED` naming the callback. `!important` is the cascade's: the
block is in ascending priority and the importance of a declaration is not looked at, so the last declaration of a property wins whatever it says.

Properties are computed in a fixed order (`writing-mode`, `direction`, `text-orientation`, the font properties, `font-size`, `line-height`, the border
styles, `position`, `float`, `ruby-position`, `display`, then the rest), and a property reads only what is above it or the parent's style. The one that runs ahead of the order is the `writing-mode` of an inter-character annotation, which computes `position`, `float` and `display` first. A computed value is an
immutable, reference-counted `GMARK_CSS_Value_Set`: a style holds one pointer for every property of the registry, what it inherits is the very set
of the parent, so a long chain of inheritance shares what it inherits and a value outlives the style that made it while anyone retains it.

## Logical properties

The pin puts 128 properties in 20 logical groups (`margin`, `border-width`, `inset`, `size`, `overflow`, `border-radius` ...). Members of a group
share a computed value: "determined by cascading the declarations of both properties together as one" (Logical Properties 1), so of the
declarations that map to one physical slot the last in the block wins. The map is a function of the element's computed `writing-mode`,
`direction` and `text-orientation` (css_logical.h: `gmark_css_logical_map()`, `gmark_css_logical_slot()`, `gmark_css_logical_sharers()`), and the cascade
layer calls it to decide the winners before computing.

## Shorthands

A shorthand added to a declaration block is **expanded** into its longhands, and the properties it resets (`font` sets `font-kerning`). The value
is split into each longhand's own text, which that longhand parses with its own grammar, so a longhand gets exactly the typed value that writing
it would have given. How a shorthand is split is its **kind** (`gmark_css_shorthand_kind()`): `{1,4}` boxes, pairs, components in any order,
comma separated layers, one value copied to every longhand, and the shorthands with algorithms of their own: `border-radius`, `font`, `flex`,
the grid lines, `grid-template` and `grid`, `offset`, `text-align`, `font-synthesis`, and keyword shorthands such as `white-space: pre`. A
shorthand that holds `var()` sets every longhand to a pending value; a CSS-wide keyword sets every longhand to it. A caller may register a
shorthand with a **hook** that does the splitting. A shorthand of the pin that has no rule is `GMARK_CSS_E_UNSUPPORTED` naming it.

A block is written back as **CSSOM** says: when all of a shorthand's longhands are present with equal importance and none is pending, the shorthand
is written in its shortest form, leaving out the components that are their initial value, and the longhands are not written again.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* A shorthand is declared once and stored as its longhands; the block writes it back as the shortest shorthand its longhands make. */
static void shorthand_quick_start(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Declaration_Block * block = NULL;
  gmark_css_block_new(registry, NULL, &block);

  const char * declarations[][2] = {{"margin", "1px 2px"}, {"border", "red solid 2px"}, {"margin-top", "5px"}, {"flex", "2"}};
  for (size_t i = 0; i < sizeof declarations / sizeof declarations[0]; i++) {
    gmark_css_block_add_text(block, declarations[i][0], strlen(declarations[i][0]), declarations[i][1], strlen(declarations[i][1]), false, NULL, NULL, NULL);
  }
  printf("%zu longhands\n", gmark_css_block_count(block));

  char * text = NULL;
  size_t length = 0;
  gmark_css_block_serialize_buffer(block, &text, &length);
  printf("%s\n", text);
  gmark_css_serialize_buffer_free(NULL, text);

  const char * asked[] = {"margin", "margin-right", "border-top-style", "grid"};
  for (size_t i = 0; i < sizeof asked / sizeof asked[0]; i++) {
    gmark_css_block_get_property_value(block, gmark_css_registry_find_property(registry, asked[i], strlen(asked[i])), &text, &length, NULL);
    printf("%s -> \"%s\"\n", asked[i], text);
    gmark_css_serialize_buffer_free(NULL, text);
  }
  gmark_css_block_free(block);
  gmark_css_registry_free(registry);
}
```

prints

```
25 longhands
margin: 5px 2px 1px; border: 2px solid red; flex: 2 1 0%;
margin -> "5px 2px 1px"
margin-right -> "2px"
border-top-style -> "solid"
grid -> ""
```

`margin-top: 5px` came after `margin: 1px 2px`, and the four sides still make one `margin`. `border-top-style` alone has a value; `grid` has none in
this block, so its value is the empty string, as CSSOM answers.

## Is a value its initial value

`gmark_css_computed_is_initial_status()` says whether the computed value of a property of a style is the property's computed initial value, and
`gmark_css_computed_is_initial()` is the same as a `bool`, for a caller that wants to know only whether to do something (a layout that skips a
property whose value is `auto`, a serializer that leaves out what is initial). Use the status form when "not initial" and "cannot say" must be
told apart: the `bool` is false for both.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static void say_initial(const GMARK_CSS_Registry * registry, const GMARK_CSS_Computed_Style * style, const char * name) {
  bool initial = false;
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(registry, name, strlen(name));
  const GMARK_CSS_Status status = gmark_css_computed_is_initial_status(style, id, &initial);
  if (status != GMARK_CSS_OK) {
    printf("%s: %s\n", name, gmark_css_status_string(status));
    return;
  }
  printf("%s: %s\n", name, initial ? "initial" : "not initial");
}

/* The computed value of a property is initial when it is the value `initial` would have computed to on this element: an `em` or `medium`
   is compared after it is computed against the element's own font, and a calculation after it is folded. */
static void computed_initial(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Compute_Context * context = NULL;
  gmark_css_compute_context_new(registry, NULL, NULL, &context, NULL);

  const char * css[][2] = {{"font-size", "10px"}, {"border-top-style", "solid"}, {"border-top-width", "0.3em"}, {"margin-top", "calc(1px - 1px)"}, {"width", "50%"}};
  GMARK_CSS_Declaration_Block * block = NULL;
  gmark_css_block_new(registry, NULL, &block);
  for (size_t i = 0; i < 5; i++) {
    gmark_css_block_add_text(block, css[i][0], strlen(css[i][0]), css[i][1], strlen(css[i][1]), false, NULL, NULL, NULL);
  }
  GMARK_CSS_Computed_Style * style = NULL;
  gmark_css_compute_style(context, block, NULL, NULL, false, &style, NULL);

  say_initial(registry, style, "margin-top");
  say_initial(registry, style, "width");
  say_initial(registry, style, "border-top-width");
  say_initial(registry, style, "font-size");
  say_initial(registry, style, "margin");

  gmark_css_computed_free(style);
  gmark_css_block_free(block);
  gmark_css_compute_context_free(context);
  gmark_css_registry_free(registry);
}
```

prints

```
margin-top: initial
width: not initial
border-top-width: initial
font-size: not initial
margin: invalid argument
```

**What "initial" means.** The initial value is the one `property: initial` would have computed to on this element, in this style's context. A
value that depends on the context is compared after it is computed there: `medium` as a border width is 3px, the `font-size` of the environment
is `medium`, an initial value with an `em` or an `ex` in it is made against the element's own `font-size`, and the blockification of `display` (a
root, a floated or absolutely positioned box, an item of a flex or grid container) is applied, so an absolutely positioned element whose `display`
is `block` has `display` at its initial value, a child of a flex container with `display: inline` has, and a child of a block with `display:
block` has not. The initial `justify-items`, `legacy`, is the parent's value when that holds `legacy`; the initial `color` is the color of the
scheme the element uses; a member of a position group (`background-position-inline`) says the slot's initial value in its own words (`end 0%` in
a right-to-left flow is the initial position); and the `content` of a `::before` or `::after` is initial as `none`, which is what a `normal` there
computes to, as is that of a `::marker` whose originating element (or pseudo-element) is not a list item, where every value computes to `none` (CSS Lists 3: "on any other element, the
::marker pseudo-element's content property must compute to none"; Chromium 156 and Firefox 158 keep the declared value, the served text decides). A style keeps what it needs of its parent for this (a few sets, never the parent), so the answer does not depend on whether the
parent is still there.

**What "equal" means.** Two computed values are equal when they are the same computed value as the library writes it
(`gmark_css_computed_serialize()`): a calculation the computation kept is equal to another written the same, with its operands in the same order;
`1.0` and `100%` as an `opacity` are `1`; `0.3em` at a font size of 10px and `3px` are equal. What the library keeps as it was written stays
different from another way of writing the same thing: a percentage is not a length (`margin-top: 0%` is not `0px`, and nothing is known of
what a percentage resolves to), a calculation that holds a percentage is not the zero it comes to, `currentcolor` is not the color it
stands for, and a color the library keeps as a keyword (`canvastext` where the environment has no palette) is not the same color written as a
function. A value that `unset`, `inherit`, `initial` or a `var()` that resolved computed to is the value, so an element that declares nothing, one
that declares `initial`, and one whose `inherit` inherited the initial value are alike. Where an inherited property's value is the initial value
(the parent's is), the answer is true: it does not say where a value came from (`gmark_css_computed_specified()` does).

The answer for an element that declares nothing is true for every property that has an initial value, in every context: the sweep of the
test suite asks every longhand of the pin of a root, a child of a flex container, a vertical right-to-left element, an element at another font
size, in the dark scheme, and of an absolutely positioned box, and holds the list of the properties it could not exercise to its few
members (`overlay`, whose `auto` computes to `none` unless the element is in the top layer).

**What it answers for what is not a longhand.**

| The property | The answer |
|---|---|
| a longhand | the answer above |
| an alias of a longhand (`word-wrap`) | the target's, as `gmark_css_computed_value()` |
| a logical property (`margin-inline-start`) | its own: it is initial when its value is its own initial value (the physical property of its slot has the same value) |
| a shorthand, or an alias of one (`margin`, `-webkit-animation`) | `GMARK_CSS_E_INVALID`: a shorthand has no value. Ask its longhands (`gmark_css_registry_longhand()`) |
| the custom property pattern `--*` | `GMARK_CSS_E_INVALID`. A custom property is read by its name (`gmark_css_computed_custom_find()`); the guaranteed-invalid value, the initial value of one that is not registered, is its absence |
| a property the style has no value for, which the library does not compute and the pin gives no initial value | `GMARK_CSS_E_UNSUPPORTED`, as `gmark_css_computed_value()` |
| an id that is not a property of the registry, a NULL style or answer | `GMARK_CSS_E_INVALID` |
| memory | `GMARK_CSS_E_OOM`, with the answer left alone |

`overflow-x` and `overflow-y` are one pair: `visible` beside a `hidden` computes to `auto`, so the `visible` that was written is not what the
property has and is not initial. The style is not written by the call and may be asked by any number of threads.

## Zoom

`zoom` (CSS Viewport 1) computes to a number: a percentage is divided by 100, and `0` (or `0%`) is `1`, as the text says and both pinned browsers answer. The text applies zoom at used-value
time: "the used value of a CSS property ... is pre-multiplied (before any other steps in the used value stage) by the used value of 'zoom' for the element", and "The used value for zoom is
always its effective zoom". So **computed lengths are unscaled**. `gmark_css_computed_effective_zoom()` gives the element's effective zoom, "the product of its computed value of 'zoom'
and all flat tree ancestors' computed values of 'zoom'" (the inheritance parent is the flat tree parent; a pseudo-element's is its originating element, and a highlight has its originating
element's), kept a positive finite number. A layout multiplies every absolute length of the computed style by it before using it, leaves `auto` and percentages alone, and scales the natural
size of replaced elements, background images and nested frames by it. A layout that works in device pixels multiplies by `gmark_css_computed_device_pixel_ratio()` as well, the device pixel
ratio of the environment the style was computed in: the ratio at which its snapped border widths are whole.

Since the computed px are unscaled, `em`, `rem`, `lh`, `rlh`, the viewport units and an inherited length need no correction: a `zoom: 2` element whose font size is 10px has `1em` = 10px
and draws 20px, and a child that inherits a `width` of 50px computes 50px. Chromium 156 and Firefox 158 report the same unscaled values (the values of `getComputedStyle()` "that are non-auto
and non-percentage lengths must be unscaled"). The environment's lengths are unscaled too: the viewport, a query container's size (a container query reads CSS pixels "not multiplied by effective zoom") and a
font metric at the query's size. A layout that answers a used value through the CSSOM layout interface divides its lengths by the effective zoom first.

The one place zoom changes a computed value is a length **snapped as a border width** (border, outline and rule widths): Values 4 snaps it to whole device pixels, and the used width is the
computed one times the effective zoom, so the snapping is in the element's device pixels, `device_pixel_ratio` times the effective zoom. `1.5px` under an effective zoom of 3 is 4 device
pixels, `1.333333px`; under 0.5 it rounds up to one device pixel, `2px`. Both pinned browsers answer these.

The initial `medium` (3px) is snapped the same way: under an effective zoom of 1.5 an element that declares no width has `2.666667px` (4 device pixels), as it does when it declares `3px`.
A compute context computes each initial value once and shares it; the ones that depend on the effective zoom are found by a probe whose parent is zoomed, and a style whose effective zoom is
not 1 computes its own. Chromium 156 answers so; Firefox 158 takes the width keywords as device pixels (`2px` under 1.5), which the text, which makes `medium` the length 3px, does not.

`zoom` interpolates as a number.

## Limits

The depth of an element chain, the length of a list and the number of nodes of one computed value are limits (`GMARK_CSS_Compute_Options`), each with
its own status; so are a block's declarations and the bytes its text may take (`GMARK_CSS_Declaration_Options`). Nothing recurses in the library's
code, every allocation goes through the allocator the caller gave (a failure is `GMARK_CSS_E_OOM` with nothing returned and nothing left behind), a
context is immutable and may be shared by threads that each compute their own styles, and a style may be read by any number of threads.

The limits of the registry reach the context too. It holds the initial value of every longhand, so when the grammar of one does not fit the registry's grammar limits, or an initial value
cannot be parsed under its match limits, `gmark_css_compute_context_new()` returns the status of that limit (`GMARK_CSS_E_LIMIT_DEFINITION_NODES`, `GMARK_CSS_E_LIMIT_WORK` and so on) and the result
names the property it found first. With the default options every grammar fits. A shorthand that does not fit does not stop a context.

## What this layer does not do

It does not match selectors or run the cascade (the cascade layer does, and hands this one the winning declarations); it does not convert colors, lay anything out or compute used values.
