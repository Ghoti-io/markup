@page format_css_cssom The CSS Object Model

# CSS Object Model

The CSSOM here is the **data model and the algorithms** of the CSS Object Model specification as a native, reference counted, mutable object graph, for a program with no script engine: a browser engine's binding layer, an editor, an inspector. It is not a JavaScript engine, Web IDL, wrapper objects, events or promises; those are a binding's, and the API is shaped for one (object identity is stable, every object has a user-data slot with a finalizer, the specification's exceptions are status codes, and nothing a call returns is a pointer that a later mutation can invalidate).

This page describes what is built: the document and its objects, their lifetime, the style sheet and the rule objects and what a parse makes of a text, the declaration object (`CSSStyleDeclaration`) of a rule, of an element's `style` attribute and free-standing, the IDL attribute names, `getComputedStyle()` and the resolved values, `CSS.escape()`, and the statuses of the web platform's exceptions. The declaration block underneath is in \ref format_css_computed "css-computed.md"; the immutable sheets and indexes that the style computation reads are in \ref format_css_sheets "css-sheets.md".

Back to \ref markup_format_references "Formats". Include `<ghoti.io/markup/css.h>` (`css/css_cssom.h`, `css/css_cssom_computed.h`, `css/css_cssom_core.h`, `css/css_cssom_decl.h`, `css/css_cssom_rule.h`, `css/css_cssom_sheet.h`, `css/css_cssom_util.h`).

## The document and its objects

A `GMARK_CSSOM_Document` is the unit of ownership. It holds the registry (not owned: it outlives the document), the limits, the counters (the **generation**, which every mutation of any object the document owns that changed something increments, and the ids) and the caller's tree version. Objects are created by the document, reference counted with a plain, non-atomic count (`retain` and `release`), and valid for as long as anyone holds them, **including after the document handle has been released**: the document's core (allocator, registry pointer, limits and counters) is alive until the last of them is freed.

The live objects are **single-writer and not thread-safe**; the contract is the DOM's. All calls on the objects of one document are serialized by the caller, no object has a lock, and two documents on one registry are independent. What crosses threads is immutable: a typed value (`gmark_cssom_decl_value_set()` returns one retained with an atomic count), a snapshot, an index.

```text
GMARK_CSSOM_Config config = gmark_cssom_config_default();
config.registry = registry;
GMARK_CSSOM_Document * document = NULL;
gmark_cssom_document_new(&config, &document);
```

The limits are fields of the config; a field left at 0 selects its default, and 0 never means unlimited. Each limit is its own status and an exact answer: the call fails whole and changes nothing (`GMARK_CSS_E_LIMIT_CSSOM` for live objects, live bytes, element-owned declarations and the spent generation counter; `GMARK_CSS_E_LIMIT_DECLARATIONS`, `_LIMIT_INPUT`, `_LIMIT_OUTPUT` and `_LIMIT_WORK` for a declaration block, its text and one call's work). The counters `first_generation` and `first_id` start the generation and the ids; a test sets the first near 2^64 to reach the spent counter.

### Lifetime and keep-alive

Every object has an **internal** count (owning edges) and an **external** count (the callers' `retain` and `release`). The first external reference of a child adds one external hold on its parent, and so up the chain to the sheet, released when the child's count returns to zero: a held rule keeps its sheet alive. The parent pointer is weak, so there is no strong cycle, and a detached subtree keeps no hold on its former parent. An object is freed when both counts are zero. Freeing never recurses on the C stack: a chain of a million objects is freed by one release.

`gmark_cssom_object_set_user(object, pointer, finalizer)` stores the binding's wrapper. Replacing the pair runs the old finalizer first, clearing it runs it, and the finalizer also runs once when the object is freed, called with the pointer and the object's kind. **A finalizer must not call any `gmark_cssom_*` function on the dying object**, nor on the parents of a rule that dies with them (a graph that dies together is freed parent first). It may release and `set_user` other objects and free its own memory, and a mutation attempted from it, or from a notification callback, is refused with `GMARK_CSS_E_REENTRANT`. `retain`, `release`, `set_user` and every finalizer run on the document's writer thread; a binding whose collector finalizes elsewhere queues the release to the writer.

## Mutations, outcomes and the exceptions

A mutator returns `GMARK_CSS_OK` or a failure's status and fills a `GMARK_CSSOM_Outcome`. Where the specification **ignores** an operation (a value that does not parse, a property that is not supported, a priority that is not `important`) the call returns `GMARK_CSS_OK` and the outcome says which ignore it was, so that an editor can show it and a binding can discard it. Where the specification **throws**, the status is the exception's:

| Status | DOMException |
|---|---|
| `GMARK_CSS_E_SYNTAX` | `SyntaxError` |
| `GMARK_CSS_E_HIERARCHY` | `HierarchyRequestError` |
| `GMARK_CSS_E_INDEX_SIZE` | `IndexSizeError` |
| `GMARK_CSS_E_INVALID_STATE` | `InvalidStateError` |
| `GMARK_CSS_E_NOT_ALLOWED` | `NotAllowedError` |
| `GMARK_CSS_E_NO_MODIFICATION` | `NoModificationAllowedError` |
| `GMARK_CSS_E_NOT_FOUND` | `NotFoundError` |
| `GMARK_CSS_E_SECURITY` | `SecurityError` |
| `GMARK_CSS_E_INVALID_ACCESS` | `InvalidAccessError` |

`gmark_cssom_exception_name(status)` returns the name for those nine and NULL for every other status, which is all a binding needs to throw. `GMARK_CSS_E_INVALID` is a misuse of the API (a NULL or unusable argument) and is never a content error; `GMARK_CSS_E_REENTRANT` (a mutation from inside a callback) and `GMARK_CSS_E_LIMIT_CSSOM` have no exception name. Every mutator has the **strong guarantee**: on any failure, `GMARK_CSS_E_OOM` included, the object, its versions and the document's counters are as they were. A mutation that leaves the affected declaration byte-identical is `UNCHANGED`: no version, no generation and no notification.

## Declarations

`GMARK_CSSOM_Decl` is the object of every owner of declarations: free-standing (`gmark_cssom_decl_new()`, for editors and tests), an element's `style` attribute, a rule's, or a computed style's (read-only). It is built on the declaration block of \ref format_css_computed "css-computed.md", which gains `gmark_css_block_set()`, `_remove()` and `_find()` over an open-addressing index (amortized O(1); a block's `gmark_css_block_probes()` counts the entries looked at), and every operation is CSSOM's algorithm with its steps in the order the specification gives them.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static const char * outcome_name(GMARK_CSSOM_Outcome_Kind kind) {
  switch (kind) {
  case GMARK_CSSOM_CHANGED: return "changed";
  case GMARK_CSSOM_UNCHANGED: return "unchanged";
  case GMARK_CSSOM_IGNORED_UNKNOWN_PROPERTY: return "ignored: unknown property";
  case GMARK_CSSOM_IGNORED_INVALID_VALUE: return "ignored: invalid value";
  case GMARK_CSSOM_IGNORED_BAD_PRIORITY: return "ignored: bad priority";
  default: return "ignored";
  }
}

/* A declaration block is an object: setProperty reports what became of each call, and the block serializes as CSSOM does. */
static void cssom_declaration(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);
  GMARK_CSSOM_Decl * style = NULL;
  gmark_cssom_decl_new(document, &style);

  const char * calls[][3] = {{"margin-top", "5px", ""}, {"margin", "1px 2px", ""}, {"margin", "1px 2px", ""}, {"color", "nonsense", ""},
      {"color", "red", "IMPORTANT"}, {"width", "1px", "later"}, {"bogus", "1", ""}};
  for (size_t i = 0; i < sizeof calls / sizeof calls[0]; i++) {
    GMARK_CSSOM_Outcome outcome;
    gmark_cssom_decl_set_property(style, calls[i][0], strlen(calls[i][0]), calls[i][1], strlen(calls[i][1]), calls[i][2], strlen(calls[i][2]), &outcome);
    printf("%s: %s -> %s\n", calls[i][0], calls[i][1], outcome_name(outcome.kind));
  }
  char * text = NULL;
  size_t length = 0;
  gmark_cssom_decl_css_text(style, &text, &length);
  printf("cssText: %s\n", text);
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), text);

  gmark_cssom_decl_remove_property(style, "margin", 6, &text, &length, NULL);
  printf("removed margin: %s\n", text);
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), text);
  size_t count = 0;
  gmark_cssom_decl_length(style, &count);
  printf("length: %zu\n", count);

  gmark_cssom_decl_release(style);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
}
```

prints

```
margin-top: 5px -> changed
margin: 1px 2px -> changed
margin: 1px 2px -> unchanged
color: nonsense -> ignored: invalid value
color: red -> changed
width: 1px -> ignored: bad priority
bogus: 1 -> ignored: unknown property
cssText: margin: 1px 2px; color: red !important;
removed margin: 1px 2px
length: 1
```

A property name that is not a custom property is ASCII lowercased and an alias is its property. `getPropertyValue` of a longhand is its last declaration in its shortest specified form, of a shorthand its longhands written as one value (the empty string when one is missing, when the importance differs or when they are not a value of the shorthand's grammar), of a shorthand all of whose longhands are pending values of one declaration (`margin: var(--x)`) the value as it was written, of a custom property its trimmed token text (the name is case-sensitive). `setProperty` follows the served steps in order: a read-only declaration is `GMARK_CSS_E_NO_MODIFICATION`; a property that is not supported returns with nothing changed **before the value is looked at** (so `setProperty('bogus', '')` removes nothing and reports `IGNORED_UNKNOWN_PROPERTY`); an empty value is `removeProperty`; a priority that is neither empty nor an ASCII case-insensitive `important` is ignored; an invalid value, and a value that contains `!important`, is ignored. A shorthand expands: a longhand already in the block is replaced **in place**, a new one is appended in the shorthand's order. The `cssText` setter replaces the whole list; a declaration that does not parse is dropped, nested rules are dropped, of two declarations of one property the later replaces the earlier, and an important declaration is not replaced by a later one that is not. A system font (`font: caption`) is a shorthand like one that holds `var()`: its longhands are pending until a style is computed (css-computed.md, "System fonts"). A shorthand the library cannot split into longhands (a registered one whose hook says so), and a property the registry has but the library cannot judge (the pin has none now, and a caller's registration must have a grammar, so the case is kept for a registry that holds one), is reported by a `setProperty` as `GMARK_CSS_E_UNSUPPORTED` naming the property, and **kept as written** by a parse (a `cssText` set, an element's `style` attribute), with a count (`unjudgeable_preserved`): the cascade drops such a declaration for computing, but a declaration block keeps it, so editing another property of an element does not take it out of the `style` attribute. It is an opaque item of the block: in its place in the order, reported by `length` and `item()`, its value read back as it was written, its importance kept, written back verbatim, removed by `removeProperty` like any declaration, and replaced only by a parse of the same property. An opaque shorthand is atomic, since its longhands are not known: a later declaration of one of its longhands that the block holds before it is placed after it (an in-place replacement would be overridden by the shorthand), a declaration of the whole shorthand replaces it, and removing one longhand does not change it. **`all` is written as its longhands**, every property that is neither a shorthand, an alias, a custom property, `direction` nor `unicode-bidi` (CSS Cascade 5, "all"; about six hundred of them, and every property the caller registered, which the registry adds to them when it is frozen; a registry of more than about 3,400 registered properties holds more than the library reads for one shorthand, and a declaration of `all` is then refused with `GMARK_CSS_E_LIMIT_DECLARATIONS` instead of leaving some out): `setProperty('all', 'revert')` and `all: revert` in a `cssText` set every one, in place of the declarations that were there; a property declared after it overrides it; `removeProperty('all')` removes every one of them and returns the keyword; `getPropertyValue('all')` is the keyword when every one of them is still the keyword of one `all` declaration and the empty string otherwise; `cssText` writes `all: revert` when that holds and the longhands one by one when it does not (a shorthand is also not written when a property of its logical property group with another mapping logic stands between its longhands in the block: CSSOM, "serialize into a shorthand form", so `margin-top`, `margin-inline-start`, `margin-bottom`, ... stay longhands, where Chromium writes the shorthand anyway; and `font` takes a `font-stretch` that is a calculation of a percentage a keyword names), as both browsers do (in the order and with the properties of the registry, which are not the browsers'). The change event of a mutation lists the longhands that changed, and `all_changed` is set when the list holds every longhand of `all`.

**A value kept as written** (a custom property's, or one holding `var()`) may have been ended by the end of the input. The text given back closes the strings, blocks, functions and `url(` it left open, and writes a backslash that nothing followed as U+FFFD (nothing, inside a string), so `cssText` reads back as the same block. Firefox 162 writes the closers; Chromium 159 does not, and reads its own `cssText` back differently. For a custom property this departs from CSS Variables ("Specified values of custom properties must be serialized exactly as specified by the author"), which leaves a block that loses the declarations after it; the working group means to close what is open (csswg-drafts issue 7329). The specified value, the computed value and `cssText` all give the closed text.

**A parsed list and `setProperty` are two algorithms.** `setProperty()` (and the other editors) replace a declaration **in its place**, as CSSOM's "set a CSS declaration" says. A list of declarations that is parsed (a `cssText` assignment, a `style` attribute, a rule's block) is read declaration by declaration, and **the later declaration of a property removes the earlier one and is appended**: `color:red;margin:1px;color:blue` is `margin: 1px; color: blue;`, and a shorthand that follows a longhand it sets goes after everything before it. CSSOM leaves this open; Chromium 156 and Firefox 158 give the same answer (the recorded cases are in `tools/oracle/css_cssom_gen.py`), so it is theirs. An important declaration is not replaced by one that is not, and keeps its place (Firefox 158's; Chromium moves it, which the differential lists as `browsers-differ`). The block of a rule that holds descriptors as well as properties (`@page { size: a4; margin: 1px }`) is read the same way for its properties, and a `cssText` assignment to it keeps the order of the text it was given when descriptors are in it (a limit: the rule keeps the text as given).

`gmark_cssom_decl_value_set()` returns the typed value of a declaration retained: it survives any later mutation and is valid on any thread. It is the typed access this layer gives in place of Typed OM.

### The IDL attribute names

`style.backgroundColor`, `style['background-color']`, `cssFloat`, the `webkit`-prefixed forms and the alias of every legacy property are a generated table (`tools/css/cssom_idl_names.tsv`, the "CSS property to IDL attribute" algorithm run over the registry's properties and checked against the names the pinned data lists). `gmark_cssom_idl_property()` maps an attribute name to its property; `gmark_cssom_decl_idl_get()` and `_idl_set()` are `getPropertyValue` and `setProperty(..., "")` through it. An attribute that is not in the table is not a CSS property, and a binding treats it as an ordinary property of the script object.

## An element's `style` attribute

`gmark_cssom_inline_style(document, element, binding, &decl)` returns the declaration of an element: the same object while anyone holds it. The attribute is its only storage of text, reached through the caller's `GMARK_CSSOM_Attribute_Binding` (a get and a set function, and optionally the attribute's version). A mutation **writes the attribute back** with the block's serialization (an empty block sets the empty string; the attribute is never removed), and a read is **validated by content**: the declaration remembers the exact string it last parsed or wrote and each call that reads or edits it validates once, by one integer when the binding has an `attribute_version`, by nothing when the caller's tree version (`tree_version` in the config, or `gmark_cssom_document_tree_changed()`) has not moved, else by comparing the attribute and parsing it again if it differs. A write updates the remembered string, so a declaration never parses its own write. The attribute holds a number with six significant digits (what `cssText` shows), and the declaration keeps the number it was given, as a browser does: the style of the element (`getComputedStyle()`, a transition's timing function) is computed from the declaration's text with every digit when that differs from the attribute's, so `cubic-bezier(0, 1.8333333333333333, 1, 1.8333333333333333)` is that curve and not the curve of `1.83333`; an attribute changed behind the declaration's back is read again and is what the style is computed from. The costs are counters (`gmark_cssom_document_counters()`: `inline_reads`, `inline_compares`, `inline_reparses`, `inline_writes`), so a loop of `item(i)` over n declarations compares at most once.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* The caller's element is anything; its style attribute is reached through two functions. */
typedef struct {
  char style[128];
} element;

static GMARK_CSS_Status get_attribute(void * user, const void * e, const char ** value, size_t * length, bool * present) {
  const element * el = (const element *)e;
  (void)user;
  *value = el->style;
  *length = strlen(el->style);
  *present = el->style[0] != '\0';
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status set_attribute(void * user, const void * e, const char * value, size_t length) {
  element * el = (element *)e;
  (void)user;
  memcpy(el->style, value, length);
  el->style[length] = '\0';
  return GMARK_CSS_OK;
}

/* An element's style object has no copy of the attribute that can disagree with it: a write goes to the attribute, and a change made behind its back is read on the next call. */
static void cssom_inline_style(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);

  element div;
  strcpy(div.style, "color: red; margin: 1px");
  GMARK_CSSOM_Attribute_Binding binding;
  memset(&binding, 0, sizeof binding);
  binding.size = sizeof binding;
  binding.get_attribute = get_attribute;
  binding.set_attribute = set_attribute;
  GMARK_CSSOM_Decl * style = NULL;
  gmark_cssom_inline_style(document, &div, &binding, &style);

  GMARK_CSSOM_Outcome outcome;
  gmark_cssom_decl_set_property(style, "color", 5, "blue", 4, "", 0, &outcome);
  printf("attribute: %s (written: %s)\n", div.style, outcome.attribute_written ? "yes" : "no");
  gmark_cssom_decl_set_property(style, "color", 5, "blue", 4, "", 0, &outcome);
  printf("again: written: %s\n", outcome.attribute_written ? "yes" : "no");

  strcpy(div.style, "width: 5px");   /* setAttribute('style', ...) through the caller's own API */
  char * value = NULL;
  size_t length = 0;
  gmark_cssom_decl_get_property_value(style, "width", 5, &value, &length);
  printf("width: %s\n", value);
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), value);
  gmark_cssom_decl_get_property_value(style, "color", 5, &value, &length);
  printf("color: \"%s\"\n", value);
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), value);

  gmark_cssom_decl_release(style);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
}
```

prints

```
attribute: color: blue; margin: 1px; (written: yes)
again: written: no
width: 5px
color: ""
```

The outcome's `attribute_written` is a separate fact from whether anything changed: as served, the `cssText` setter always updates the attribute, `setProperty` only if something was updated, and `removeProperty` only if something was removed. `gmark_cssom_document_element_released()` is the caller's notice that a handle is about to be freed or reused: the declaration, if still held, keeps what it held and never calls the binding again, and a new handle at the same address gets a declaration of its own. Quirks mode (`quirks` in the config) lets an element-owned declaration read a unitless number as a length where the properties allow it, and nothing else.

## Style sheets and rules

A `GMARK_CSSOM_Sheet` (`CSSStyleSheet`) is a live, reference counted object: the list of its rules (`cssRules`), the attributes CSSOM gives a sheet (`type`, `href`, `title`, `disabled`, `ownerNode`, a base URL that the library only hands back and never parses), the origin-clean and alternate flags, and a version that moves with every change to the sheet or to anything in it. It is a different thing from the immutable `GMARK_CSS_Sheet` of \ref format_css_sheets "css-sheets.md": the live sheet is for editing and for binding, the compiled one is what the cascade reads. `gmark_cssom_sheet_new_parsed()` is CSS Syntax's "parse a stylesheet" and CSSOM's "create a CSS style sheet": every rule that is valid where it is becomes a rule object, built top-down without recursion.

A rule is one object, `GMARK_CSSOM_Rule`, with a **kind** (the at-rule kinds of the at-rule model, `UNKNOWN` included, and the style rule and the nested-declarations rule: 32 in all), the legacy `type` number CSSOM lists for the rules it lists (0 for every newer one), and the CSSOM interface name it stands for (`CSSLayerBlockRule` and `CSSLayerStatementRule` are one kind, told apart by `has_block`; so are the two interfaces of `@apply` and the two of `@contents`). The kinds table is data (`tools/css/cssom-supplement.tsv`, checked against the ledger of at-rules by `make check-cssom`). A kind no browser exposes (`@when`, `@else`, `@custom-media`, the preserved ones) is a generic rule: in `cssRules`, inactive.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* Parse a sheet, walk its rules, edit the declarations of one of them, and give back the memory of a sheet most of whose rules are gone. */
static void cssom_sheet(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);

  const char * text = "a { color: red }\n@media print { b { width: 1px } }\nbogus >{ }\n";
  GMARK_CSSOM_Sheet * sheet = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &sheet);

  const GMARK_CSSOM_Rule_List * rules = NULL;
  gmark_cssom_sheet_rules(sheet, &rules);
  printf("rules: %zu, dropped: %zu\n", gmark_cssom_rule_list_length(rules), gmark_cssom_sheet_diagnostic_total(sheet));
  for (GMARK_CSSOM_Rule * rule = gmark_cssom_rule_list_first(rules); rule;) {
    GMARK_CSSOM_Source_Info where;
    gmark_cssom_rule_source(rule, &where);
    printf("%s (type %u) at line %zu\n", gmark_cssom_rule_interface_name(rule), gmark_cssom_rule_type(rule), where.span.line);
    GMARK_CSSOM_Rule * next = gmark_cssom_rule_list_next(rules, rule);
    gmark_cssom_rule_release(rule);
    rule = next;
  }

  /* cssRules[1].cssRules[0].style.setProperty('width', '2px'): the rule inside the @media rule, and the sheet, are changed */
  GMARK_CSSOM_Rule * media = gmark_cssom_rule_list_at(rules, 1);
  GMARK_CSSOM_Rule * inner = gmark_cssom_rule_list_at(gmark_cssom_rule_css_rules(media), 0);
  GMARK_CSSOM_Decl * style = NULL;
  gmark_cssom_rule_style(inner, &style);
  GMARK_CSSOM_Outcome outcome;
  gmark_cssom_decl_set_property(style, "width", 5, "2px", 3, "", 0, &outcome);
  char * css = NULL;
  size_t length = 0;
  gmark_cssom_decl_css_text(style, &css, &length);
  GMARK_CSSOM_Sheet * owner = gmark_cssom_rule_parent_sheet(inner);
  printf("style: %s (sheet version %llu, owner is the sheet: %s)\n", css, (unsigned long long)gmark_cssom_sheet_version(sheet), owner == sheet ? "yes" : "no");
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), css);
  gmark_cssom_sheet_release(owner);

  /* a held rule keeps its sheet: let go of the sheet and the document handle, and read through the rule */
  gmark_cssom_decl_release(style);
  gmark_cssom_rule_release(media);
  gmark_cssom_sheet_release(sheet);
  gmark_cssom_document_release(document);
  GMARK_CSSOM_Sheet * still = gmark_cssom_rule_parent_sheet(inner);
  const GMARK_CSSOM_Rule_List * again = NULL;
  gmark_cssom_sheet_rules(still, &again);
  printf("after the release: %zu rules\n", gmark_cssom_rule_list_length(again));
  gmark_cssom_sheet_release(still);
  gmark_cssom_rule_release(inner);
  gmark_css_registry_free(registry);
}
```

The program above prints

```
rules: 2, dropped: 1
CSSStyleRule (type 1) at line 1
CSSMediaRule (type 4) at line 2
style: width: 2px; (sheet version 1, owner is the sheet: yes)
after the release: 2 rules
```

**What is not a rule.** `@charset` (the decoder has read the bytes by it), an at-rule the library does not know, a rule that is invalid where it is, and everything inside it: an `@import` or `@namespace` after the rules they must precede (an invalid rule is no rule, so it does not end the place of the imports, and neither does a `@layer` statement), a style rule whose selector list is not valid (for a nested rule, as a relative selector list; a namespace prefix is valid only if an `@namespace` before it declared it), a keyframe whose selector is not `from`, `to` or a percentage, and an at-rule whose own grammar refuses its prelude, its block or its place. Each is a diagnostic with a kind, a span and the sentence of the standard that decides it (`gmark_cssom_sheet_diagnostic()`), and the parse still succeeds. The declarations on both sides of a dropped nested rule are one run, not two, as in both browsers; Syntax 3 parts them at an "invalid rule error" and at any at-rule (w3c/csswg-drafts issue 11271 is open).

**Nesting.** A style rule's `style` holds the declarations before its first nested rule; the declarations after a nested rule are a nested-declarations rule in its place. A grouping rule inside a style rule holds nested-declarations rules for its declarations; the same grouping rule at the top level holds none (declarations are not valid there). A run of declarations none of which is valid (an unknown property, a value that does not parse) is no rule, as both browsers have it. `@keyframes` holds keyframe rules, and `@page` its margin rules.

**Identity and lifetime.** The same rule is returned every time it is asked for (`cssRules[0] === cssRules[0]`), for as long as it lives. Every call that returns an object returns it **retained**, so nothing a caller holds can be invalidated by a later mutation; a list (`CSSRuleList`) is a view of its owner and allocates nothing. A rule's pointer to its parent is weak and `parentStyleSheet` is derived by following the parents, so removing a rule is one pointer and every rule under it reads no sheet at once; a removed rule is still a valid object. A held rule keeps its parents, and so its sheet, alive. The list of rules is an order-statistics treap whose nodes are the rules and whose shape depends only on the sequence of calls: `length` is O(1), `item(i)`, `index_of` and a removal are O(log n), a walk is O(1) a step, and nothing recurses.

**The declarations of a rule** (`gmark_cssom_rule_style()`) are the declaration object of the previous section, built the first time they are asked for: a parse that holds a million style rules builds none. Mutating them is a mutation of the rule and of its sheet (the rule's version, the sheet's version, the document's generation, one notification naming the rule and the sheet); if the rule has been removed from its sheet it changes the rule and nothing else, and no notification is sent. Only a style rule and a nested-declarations rule answer `style` so far: the other kinds that have a declaration block hold typed descriptors, and asking one for a `CSSStyleDeclaration` is `GMARK_CSS_E_UNSUPPORTED`, not a guess.

**Positions.** A parsed rule has the span of its text (byte offsets, and the line and the column of the first byte, the column in UTF-16 code units) and the id of the source buffer it was read from, and says whether the position can be trusted (`PARSED`, `INSERTED`, `MODIFIED`). `gmark_cssom_rule_source_text()` and `gmark_cssom_sheet_source_text()` return a copy of the bytes.

**One syntax tree per parse, and compaction.** Each parse is one reference counted syntax tree (`gmark_css_tree_retain()`; a tree is immutable, so sharing it is safe) and one copy of its text, held by every rule of that parse. The tree lives while any rule of it is attached or held, so deleting most of a very large sheet frees nothing until the last rule of that parse goes; the bytes of the trees count against the document's live-bytes limit (`tree_bytes` of the counters). `gmark_cssom_sheet_compact()` copies what remains into one new tree and releases the old ones, in time proportional to what remains; no id, identity or version changes, and the spans of the compacted rules become `MODIFIED`.

**Limits.** `max_rules` (rules in a sheet, at every depth, counting every rule the parse makes), `max_rule_nesting` (default 64, at most 4,096), `max_input_bytes`, `max_work`, `max_live_objects` and `max_live_bytes` are fields of the config; each is its own status and an exact answer: the parse fails whole and leaves nothing. A nest a hundred thousand deep is a status (the parser's depth limit) and not a crash, and a sheet of a million rules is held and freed without a call that recurses. `gmark_cssom_sheet_rules()` of a sheet whose origin-clean flag is unset is `GMARK_CSS_E_SECURITY`. `gmark_cssom_sheet_dump()` and `gmark_cssom_rule_dump()` write a sheet or a rule with everything under it in a canonical, versioned text (`cssom-sheet 1`, `cssom-rule 1`) that reads and builds nothing, with a SHA-256 of each.

## Inserting and deleting rules, and writing them

`gmark_cssom_sheet_insert_rule()` is `CSSStyleSheet.insertRule()`, `gmark_cssom_sheet_delete_rule()` is `deleteRule()`, and `gmark_cssom_rule_insert_rule()` and `_delete_rule()` are the same two for the rules inside a style rule, a grouping rule (`@media`, `@supports`, `@container`, `@starting-style`, `@scope`, a `@layer` with a block) and `@page`. The legacy `addRule()` and `removeRule()` are `gmark_cssom_sheet_add_rule()` and `_remove_rule()`; `rules` is `gmark_cssom_sheet_rules()`. A rule inserted is a rule object at once, with everything inside it, and `rule_out` returns it retained; a rule deleted is detached, with everything inside it (`parentStyleSheet` and `parentRule` read null at once, the object stays valid and readable, its id is unchanged), and a change to a detached rule changes the rule and nothing else.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

struct Out {
  char data[512];
  size_t used;
};

static GMARK_Tree_Status collect(void * user, const char * bytes, size_t n) {
  struct Out * o = (struct Out *)user;
  memcpy(o->data + o->used, bytes, n);
  o->used += n;
  return GMARK_TREE_OK;
}

/* An editor's round trip: parse a sheet, insert and delete rules, read the exceptions, write the sheet back. */
static void cssom_insert(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);

  const char * text = "@namespace s url(urn:s);\na { color: red }\n";
  GMARK_CSSOM_Sheet * sheet = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &sheet);

  /* sheet.insertRule("@media print { s|b { width: 1px } }", 2): the rule, and the rule inside it, are objects at once */
  const char * media = "@media print { s|b { width: 1px } }";
  GMARK_CSSOM_Rule * made = NULL;
  GMARK_CSS_Status status = gmark_cssom_sheet_insert_rule(sheet, media, strlen(media), 2, &made, NULL);
  printf("insert media: %s\n", gmark_css_status_string(status));

  /* the exceptions have names a binding throws: an @import after a style rule, a prefix nobody declared, text that is not a rule, an index past the end */
  const char * bad[] = {"@import url(a.css);", "t|c { }", "a { } b { }", "d { }"};
  const size_t where[] = {2, 2, 0, 9};
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
    status = gmark_cssom_sheet_insert_rule(sheet, bad[i], strlen(bad[i]), where[i], NULL, NULL);
    printf("%s -> %s\n", bad[i], gmark_cssom_exception_name(status));
  }

  /* into a style rule: a block of declarations becomes a nested-declarations rule, a relative selector gets its & */
  GMARK_CSSOM_Rule * a = NULL;
  const GMARK_CSSOM_Rule_List * rules = NULL;
  gmark_cssom_sheet_rules(sheet, &rules);
  a = gmark_cssom_rule_list_at(rules, 1);
  gmark_cssom_rule_insert_rule(a, "> c { }", 7, 0, NULL, NULL);
  gmark_cssom_rule_insert_rule(a, "width: 2px", 10, 1, NULL, NULL);

  /* deleteRule detaches the rule: it stays readable, and no sheet holds it */
  GMARK_CSSOM_Outcome outcome;
  gmark_cssom_sheet_delete_rule(sheet, 2, &outcome);
  char * css = NULL;
  size_t length = 0;
  gmark_cssom_rule_css_text(made, &css, &length);
  GMARK_CSSOM_Sheet * parent = gmark_cssom_rule_parent_sheet(made);
  printf("deleted: %s (parentStyleSheet is %s)\n", css, parent ? "set" : "null");
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), css);

  /* the whole sheet, as text */
  struct Out out;
  memset(&out, 0, sizeof out);
  GMARK_Tree_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = collect;
  gmark_cssom_sheet_serialize(sheet, &sink);
  printf("%.*s", (int)out.used, out.data);

  gmark_cssom_rule_release(a);
  gmark_cssom_rule_release(made);
  gmark_cssom_sheet_release(sheet);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
}
```

The program above prints

```
insert media: success
@import url(a.css); -> HierarchyRequestError
t|c { } -> SyntaxError
a { } b { } -> SyntaxError
d { } -> IndexSizeError
deleted: @media print {
  s|b { width: 1px; }
} (parentStyleSheet is null)
@namespace s url("urn:s");
a {
  color: red;
  & > c { }
  width: 2px;
}
```

**Every failure is a status, and an exact one.** The eight DOMException names of the web platform are eight statuses (`GMARK_CSS_E_SYNTAX`, `_HIERARCHY`, `_INDEX_SIZE`, `_INVALID_STATE`, `_NOT_ALLOWED`, `_NO_MODIFICATION`, `_NOT_FOUND`, `_SECURITY`) and `gmark_cssom_exception_name()` gives the name a binding throws; `GMARK_CSS_E_INVALID` is a misuse of the API and never a content error. A call that fails changes nothing: the sheet, its versions, its ids, the document's counters and its observers' view are as they were, an allocation failure and every limit included.

**The order of checks is part of the contract**, and the first error wins. `CSSStyleSheet.insertRule()`: a call from inside an observer is `GMARK_CSS_E_REENTRANT`; then `SecurityError` (the sheet is not origin-clean), `NotAllowedError` (the disallow-modification flag), `SyntaxError` for a text that is not exactly one valid rule (this is "parse a rule", and it comes **before** the index: a bad index with unparseable text is a SyntaxError, which is what the draft says, though both Chromium 156 and Firefox 158 look at the index first), `SyntaxError` for an `@import` into a constructed sheet, `IndexSizeError`, `HierarchyRequestError` for a rule that CSS does not allow at that place, and `InvalidStateError` for an `@namespace` into a list that holds anything but `@import` and `@namespace` rules. `deleteRule()`: `SecurityError`, `NotAllowedError`, `IndexSizeError`, `InvalidStateError` (an `@namespace` rule, when the list holds anything else). A rule's `insertRule()` looks at the index **first**, before the text; then the text is parsed as one rule; if it is not one and the rule is inside a style rule (the **nested flag**: the style rule itself, or a grouping rule inside one, at any depth), the text is read as a list of declarations and a non-empty result becomes a nested-declarations rule (`color:red` into a style rule), an empty one being a SyntaxError; then `HierarchyRequestError`. Outside a style rule a bare declaration block is a SyntaxError (the pinned web-platform-tests page and both browsers; the prose of the draft says only "with the nested flag set"). An at-rule that is valid at the top of a sheet and not where it is inserted (`@import` or `@namespace` in a group, `@font-face` in a style rule) is a HierarchyRequestError, as both browsers answer; an at-rule that is valid nowhere (`@top-left` in a group, an unknown one, `@charset`) is a SyntaxError.

**The order of a sheet's top** is CSS Cascade 5 and CSS Namespaces 3: an `@import` precedes every other rule except `@layer` statements; an `@namespace` follows the imports and precedes every other rule; a rule other than those precedes neither. The checks are counts kept in the rule list (the number of rules of each class in every subtree), so an insertion and a deletion are O(log n) however many imports a sheet has. An inserted `@namespace` rule declares its prefix for the selectors inserted after it, and a deleted one stops declaring it; a style rule keeps the namespaces it was made in, so `x|a` is written `x|a` after the rule has left its sheet.

**Relative selectors** (`> a`, `&`, an implied `&`) are valid only inside a style rule, or directly in an `@scope`; a selector with a namespace prefix is valid only if the sheet declared it. A nested selector is written with its `&` (`& > c`).

**Keyframes.** `gmark_cssom_keyframes_append_rule()` appends a keyframe, whatever keys the rule has; text that is not one valid keyframe is **ignored** (the call succeeds, the outcome says `IGNORED_INVALID_SELECTOR`). `_find_rule()` and `_delete_rule()` match the **last** keyframe whose selector list is the one given (white space does not matter, `from` and `to` are `0%` and `100%`, the number and the order of the values must match); no match is nothing.

**`cssText`** (`gmark_cssom_rule_css_text()`, or `gmark_cssom_rule_serialize()` to a sink) is CSSOM's "serialize a CSS rule", one function per kind over the serializers of the layers below. A style rule is its selector list, ` {`, its declarations, and the rules inside it, each after a newline and two spaces, then a newline and `}`; with nothing inside it is `a { }`, and with declarations only `a { color: red; }`. A grouping rule is `@media print {`, the rules inside, a newline and `}`. A rule inside a rule is **not** indented again, which is what the draft says and both browsers write. `@import` and `@namespace` write their URL as `url("...")`. The other rules are the typed model's serialization (\ref format_css_atrules "css-atrules.md"). Writing is iterative: a nest of any depth, or a rule with a hundred thousand rules inside it, is written with no recursion in the C stack. A rule with no rules inside it keeps its text for as long as its version stays (an unchanged leaf is O(1) to reach and O(length) to copy); a rule with rules inside it keeps nothing, and neither does the serialization of a sheet or through a sink. The kept texts count in `live_bytes`, are bounded by `max_cached_text_bytes` (default 64 MiB; past it the entries added first are dropped, and a text too long to keep is not an error), and are dropped when the rule's version moves.

`gmark_cssom_sheet_serialize()` writes the `cssText` of every rule, each followed by a line feed. Parsing the text gives a sheet that writes the same bytes, for every sheet the parse can make except where the syntax layer owns the answer (a rule closed by the end of the input, a custom property value holding `{` or `(`).

**Where this library and the browsers differ**, and which of them it follows. The sheet's text follows the served draft: the parse before the index (above); a media query list is written in its canonical form (the pinned `serialize-media-rule.html` says so) where a `@supports` condition keeps the author's spacing, as both browsers do; `@keyframes` is written one rule to a line, indented two spaces, where Chromium writes `@keyframes k { ` and Firefox does not indent. A style rule directly in an `@scope` that begins with a combinator is written as the browsers write it (`> a`); the prelude of an `@scope` inside a style rule is written without the `&` it is read with. `insertRule` into a detached rule works (Firefox 158 throws). An `@page` takes margin rules with `insertRule`; a style rule into it is a HierarchyRequestError (Chromium answers SyntaxError, Firefox accepts it).

## The attributes of a rule, media lists and constructed sheets

**A rule whose syntax is immutable is replaced as a whole.** `gmark_cssom_rule_set_selector_text()` (`selectorText` of a style rule and of `@page`), `_set_key_text()` (`keyText`) and `_set_attribute()` (the writable attributes: a `@counter-style`'s name and descriptors, a `@keyframes` name, the family list of `@font-feature-values`) write the candidate text of the rule's own part, read it again in the place the rule stands in (a nested rule's selector is relative, a prefix must have been declared), and swap the rule's syntax for the result only if it is a rule of the same kind that holds what was set. The rule's identity, its place, the rules inside it and its ids do not change; its source becomes `MODIFIED`; the version of the rule and of its sheet moves once and one `RULE_REPLACED` event is sent. The cost is the size of that one rule, and a call that fails (an allocation included) changes nothing, ids included. A selector that does not parse is **ignored** (CSSOM: "do nothing"; the outcome says `IGNORED_INVALID_SELECTOR`). A key list that does not parse is a `SyntaxError` (`GMARK_CSS_E_SYNTAX`; CSS Animations 1 says so, the pinned web-platform-tests page and both browsers throw). A value a descriptor refuses is ignored (`IGNORED_INVALID_VALUE`), the empty string is not a value of a descriptor and does nothing, and a readonly attribute is ignored as WebIDL says (`IGNORED_NOT_ALLOWED_HERE`): `conditionText` is readonly (CSS Conditional 3, and the pinned page asserts assigning to it does nothing). `gmark_cssom_rule_get_attribute()` reads the rest of the attributes CSSOM names by their IDL name (`href`, `layerName`, `supportsText`, `namespaceURI`, `prefix`, `start`, `end`, `containerName`, `containerQuery`, `syntax`, `inherits`, `initialValue`, `navigation`, `types`, `fontFamily`, `basePalette`, `overrideColors`, the descriptors of `@counter-style`, `name`); `*is_null` is true where the IDL says nullable and the attribute is absent. The three descriptors of `@color-profile` (`src`, `renderingIntent`, `components`) are readonly attributes like the rest.

**`CSSFontFeatureValuesMap`.** The seven value maps of an `@font-feature-values` rule (`annotation`, `ornaments`, `stylistic`, `swash`, `characterVariant`, `styleset`, `historicalForms`) are views of the rule, not objects: `gmark_cssom_feature_map_size()` / `_at()` / `_get()` read the entries of one map from the rule's typed model every time (so two retrievals are the same data and a map of another rule is untouched), and `_set()` / `_delete()` / `_clear()` rewrite the rule as a whole with the machinery above: the rule keeps its identity, its version and its sheet's move once, one `RULE_REPLACED` is sent, a write that says what the map says is `UNCHANGED`. The blocks of one type are written back as one block holding the last-defined value of each name (CSS Fonts 4, 13.2), a name that is set again keeps its place, and the feature blocks survive a `fontFamily` assignment. `set()` of a sequence longer than the block takes (one value, two for `character-variant`, any number for `styleset`) or of an empty one is `GMARK_CSS_E_INVALID_ACCESS` ("throws an InvalidAccessError exception"); a name an identifier cannot carry (the empty name) is ignored (`IGNORED_INVALID_VALUE`).

**The rules of CSS Functions and Mixins 1: `@mixin`, `@apply` and `@contents`.** `@mixin --name(<parameters>) { <body> }` is a `CSSMixinRule`, a grouping rule whose body is read as a style rule's is ("The body of a mixin is parsed as a nested declarations rule; it accepts properties, conditional group rules, and nested style rules, just like an ordinary style rule would"): the declarations of it are `CSSNestedDeclarations` rules in its `cssRules`, a selector in it is a relative one, and an `@layer` anywhere in it, at any depth, is invalid and dropped ("@layer is not valid within a mixin body"). A `@mixin` is valid where a `@keyframes` is (the top of a sheet and a group rule, never in a style rule or another mixin), its name is a function token or an identifier that begins with two dashes (the parentheses are optional), a parameter is a `--name`, an optional type and an optional default that must be a value of the type, and no name is twice. `@apply --name(<arguments>);` and `@apply --name(<arguments>) { <contents> }` are `CSSApplyStatementRule` and `CSSApplyBlockRule`, valid only in the body of a style rule, of a mixin or of a group rule inside one; `@contents;` and `@contents { <fallback> }` are `CSSContentsStatementRule` and `CSSContentsBlockRule`, valid only inside a mixin body. The block forms are grouping rules, the statement forms have no `cssRules`; `insertRule()` reads an `@apply`, an `@contents` and (in a mixin) an `@layer` in the place it is inserted at, so `insertRule('@apply --m;')` at the top of a sheet is a `SyntaxError`. `cssText` is the draft's own serialization, in which the rules inside a mixin, an `@apply` block or an `@contents` block are joined by a single space and not set on lines of their own (`@mixin --m(--a <length>: 1px) { color: red; & b { color: blue; } }`; the draft writes no space before the brace of a mixin, the other three algorithms have one, and it is written). `gmark_cssom_rule_get_attribute()` has `name` of a mixin and of an `@apply` (serialized as an identifier) and `contents` of a mixin (`true` when a `@contents` is anywhere inside it); `gmark_cssom_mixin_get_parameters()` and `gmark_cssom_apply_get_arguments()` are `getParameters()` and `getArguments()`. A mixin is applied when the document's sheets are compiled for the cascade (@ref format_css_variables, "Mixins"); the rule objects keep the `@apply` as written. **There is no `@result` rule**: the grammar, the IDL and the CSSOM section of the pinned draft have none, its section on defining mixins and its examples write the body as a style rule's, and the one section that still writes `@result` begins "Issue: TODO rewrite to use the new @private concepts", so a `@result` in a mixin body is an unknown at-rule and is dropped; most of the pinned web-platform-tests pages of the mixins are written with it (an earlier draft), and neither Chromium 156 nor Firefox 158 implements any of this, so there is no browser to ask.

**`@function`** is a `CSSFunctionRule` (`name`, `returnType`, `gmark_cssom_function_get_parameters()`), a grouping rule whose body holds declarations and conditional group rules. "Consecutive segments of declarations appear as if wrapped in CSSFunctionDeclarations rules", at any depth of conditional groups inside the body, so a rule's text keeps its body and reads back as the same rule. The `style` of a `CSSFunctionDeclarations` is a `CSSFunctionDescriptors` block: `result` and the local variables (custom properties) in the order they were declared, a repeated one keeping its last value; every other declaration is not a descriptor of the rule and `!important` invalidates a declaration ("!important invalidates declarations in function bodies"). `insertRule()` on a function accepts a conditional group rule or declaration text (a `CSSFunctionDeclarations` rule) and refuses anything else with `HierarchyRequestError`.

**`@private`** (CSS Functions and Mixins 1, "Private Custom Properties") is valid as a child of a style rule or of a conditional group rule of one and has no interface in the pinned IDL, so it is a rule of a style rule's `cssRules` that has no interface of its own (`gmark_cssom_rule_interface_name()` is `CSSRule`, `cssRules` is not a member). What is inside it is what makes it a rule, so its text keeps the contents as the syntax serializes them (`@private { --x:1; @property --a <length>: 2px; @media print {--y:3;} }`), a rule of a sheet that has been changed is read again from its text, and what is inside is not a rule of the sheet. `@property` is valid directly inside it and nowhere else in a style rule. Its custom properties are **private properties** of the style rule: see the manual of the custom properties for what they are in the cascade, and for what the computed style does not show of them.

**`style` of a keyframe, a page or margin rule, `@font-face`, `@position-try`, `@view-transition`, `@counter-style`, `@font-palette-values` and `@color-profile`** is a block that is a view of the rule: the declarations that are properties are in a declaration block (so `margin: auto` is four declarations, written as the shorthand), the descriptors that are not properties (`src`, `size`, `symbols`) follow them. Every edit is made on a copy and kept only if the rule reads again, from the text the copy writes, with what was set: `animation-name` in a keyframe, a `src` that is not a source list, a `!important` descriptor, and a property a page does not take are refused with nothing changed. An `@page` takes the descriptors of the pin and the page properties of Paged Media 3, Appendix A ("CSS 2.1 Properties that apply within the page context": margin, border, padding, background, color, font, text, width, height and the rest of the list), and a custom property; `gmark_cssom_decl_has_attribute()` says which IDL attributes such a block has (a page has `marginTop` and `size` and no `cssFloat`). The rule keeps the order of the text it was last written from; the block lists properties before descriptors.

**Media lists.** `gmark_cssom_sheet_media()` and `gmark_cssom_rule_media()` (an `@import` or an `@media`) return the list, the same object every time, which is a view of its owner and keeps it reachable. `mediaText` is the owner's media query list serialized; setting it **always parses** (a query that is not valid is `not all`, Media Queries 4, 3.2; the empty text is the empty list, which matches everything); `appendMedium()` and `deleteMedium()` parse their argument as CSSOM 4.1 does ("return null if more than one media query is returned"; the empty text returns none): a text that is not exactly one query does nothing, a query that is not valid is not null but `not all` ("a media query that ends up being 'ignored' will turn into 'not all'") and is appended, or deleted, as such; `appendMedium()` does not add a medium whose serialization is already there, and `deleteMedium()` of one that is not there is a `NotFoundError`. The media of an `@import` are the queries after its URL, `layer()` and `supports()`. **An `@import` rule and the sheet it holds have one list** (CSS Object Model: `CSSImportRule.media` returns the `media` of the associated style sheet): `gmark_cssom_sheet_media()` of an imported sheet and `gmark_cssom_rule_media()` of the rule return the same object, and a change through either changes the rule and what the cascade takes from the import. The media a sheet was made with are set aside while a rule holds the sheet (a list obtained before then reads and changes the rule's meanwhile), and a sheet that `gmark_cssom_import_rule_complete()` takes away from its rule has its own again. While a rule holds the sheet, a sheet that is not origin-clean does not refuse a change of the list, which is part of the importing sheet's rule. **The text is written as it was read**, as Chromium and Firefox write it: a `<general-enclosed>` keeps its white space, comments and escapes, and one that the end of the input closed stays unclosed (`screen and (` reads back as `screen and (`). The rule stores the closed text, `screen and ()`, because an unclosed parenthesis in a prelude would take the `{` after it, and keeps the text as read beside it; the text as read ends with the next change of the list or of the rule. `appendMedium()` and `deleteMedium()` compare a medium with the items as they were read, so `screen and (` and `screen and ()` are two media; `matchMedia(text).media` is the text as read. A rule read from a style sheet's text (a parse, `insertRule()`, `replaceSync()`) keeps the text of its `<general-enclosed>` as it was written in the same way, in `@media`, `@import` and `@container` (`conditionText` of `@media screen and ( a )` is `screen and ( a )`, of `@container  foo ( a:  b )` is `foo ( a:  b )`): the at-rule model keeps the queries that differ (`gmark_css_atrule_prelude_read()`) when it is given the text the rule's spans index (`GMARK_CSS_Atrule_Options::source`), and the rule keeps them beside its text from the moment it is made, so a compaction of the sheet does not lose them. A feature the library knows is written from its parts (`(min-width:  1px)` is `(min-width: 1px)`), and an `@supports` condition is not this.

**Constructed sheets.** `gmark_cssom_sheet_new_constructed()` is `new CSSStyleSheet()`: empty, `constructed`, no owner node. `gmark_cssom_sheet_replace_sync()` is `replaceSync()`: the text is read as a style sheet, its `@import` rules are dropped (a diagnostic each), and the rest become the sheet's rules while **every old rule is detached, the nested ones too** (`parentStyleSheet` reads null at once). It is `NotAllowedError` on a sheet that is not constructed. `replace()` is its two synchronous steps, `_replace_begin()` (sets disallow-modification: `insertRule` and `deleteRule` are `NotAllowedError` until it ends) and `_replace_complete()`; the promise is the caller's. A replace reads the text into a sheet of its own first, so a failure changes nothing.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static void show(const char * label, GMARK_CSS_Status status, char * text, GMARK_CSSOM_Document * document) {
  printf("%s: %s\n", label, status == GMARK_CSS_OK ? text : gmark_css_status_string(status));
  if (status == GMARK_CSS_OK) {
    gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), text);
  }
}

/* An editor's panel: change a selector, a counter style and a media list, read an @page block, and replace a constructed sheet. */
static void cssom_setters(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);

  const char * text = "a, b { color: red } @media screen { c {} } @counter-style n { system: cyclic; symbols: a b } @page { size: a3; margin: 1em 2em }";
  GMARK_CSSOM_Sheet * sheet = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &sheet);
  const GMARK_CSSOM_Rule_List * rules = NULL;
  gmark_cssom_sheet_rules(sheet, &rules);

  /* style.selectorText = "d > e": the rule is replaced as a whole, and keeps its identity; text that is not a selector is ignored */
  GMARK_CSSOM_Rule * a = gmark_cssom_rule_list_at(rules, 0);
  GMARK_CSSOM_Outcome outcome;
  GMARK_CSS_Status status;
  gmark_cssom_rule_set_selector_text(a, "d > e", 5, &outcome);
  printf("selectorText: changed %d\n", outcome.kind == GMARK_CSSOM_CHANGED);
  gmark_cssom_rule_set_selector_text(a, "d >", 3, &outcome);
  printf("selectorText: ignored %d\n", outcome.kind == GMARK_CSSOM_IGNORED_INVALID_SELECTOR);
  char * css = NULL;
  size_t length = 0;
  status = gmark_cssom_rule_css_text(a, &css, &length);
  show("cssText", status, css, document);

  /* media.mediaText, appendMedium(), deleteMedium(): a text always parses, a medium that is not valid is `not all`, a text that is not one query does nothing, a medium that is not there is a NotFoundError */
  GMARK_CSSOM_Rule * media = gmark_cssom_rule_list_at(rules, 1);
  GMARK_CSSOM_Media_List * list = NULL;
  gmark_cssom_rule_media(media, &list);
  gmark_cssom_media_set_text(list, "print, (bogus: 1) and", 21, NULL);
  gmark_cssom_media_append(list, "tv", 2, NULL);
  status = gmark_cssom_media_delete(list, "handheld", 8, NULL);
  printf("deleteMedium: %s\n", gmark_cssom_exception_name(status));
  status = gmark_cssom_media_text(list, &css, &length);
  show("mediaText", status, css, document);

  /* a counter style's descriptors are attributes; a value that is not valid for one (the empty string too) does nothing */
  GMARK_CSSOM_Rule * counter = gmark_cssom_rule_list_at(rules, 2);
  gmark_cssom_rule_set_attribute(counter, "symbols", 7, "x y z", 5, NULL);
  gmark_cssom_rule_set_attribute(counter, "system", 6, "bogus (", 7, &outcome);
  printf("system: ignored %d\n", outcome.kind == GMARK_CSSOM_IGNORED_INVALID_VALUE);
  status = gmark_cssom_rule_css_text(counter, &css, &length);
  show("counter style", status, css, document);

  /* the block of an @page rule: margins are properties, size is a descriptor; what a page does not take is refused */
  GMARK_CSSOM_Rule * page = gmark_cssom_rule_list_at(rules, 3);
  GMARK_CSSOM_Decl * block = NULL;
  gmark_cssom_rule_style(page, &block);
  size_t count = 0;
  gmark_cssom_decl_length(block, &count);
  gmark_cssom_decl_set_property(block, "transform", 9, "none", 4, "", 0, &outcome);
  printf("page block: %zu declarations, transform ignored %d\n", count, outcome.kind == GMARK_CSSOM_IGNORED_INVALID_VALUE);
  gmark_cssom_decl_set_property(block, "size", 4, "landscape", 9, "", 0, NULL);
  status = gmark_cssom_rule_css_text(page, &css, &length);
  show("page", status, css, document);

  /* new CSSStyleSheet() and replaceSync(): the @import is dropped, and every old rule is detached, the nested ones too */
  GMARK_CSSOM_Sheet * constructed = NULL;
  gmark_cssom_sheet_new_constructed(document, NULL, &constructed);
  gmark_cssom_sheet_replace_sync(constructed, "x { y { } }", 11, NULL);
  const GMARK_CSSOM_Rule_List * crules = NULL;
  gmark_cssom_sheet_rules(constructed, &crules);
  GMARK_CSSOM_Rule * old = gmark_cssom_rule_list_at(crules, 0);
  gmark_cssom_sheet_replace_sync(constructed, "@import 'a.css'; z { }", 22, NULL);
  GMARK_CSSOM_Sheet * parent = gmark_cssom_rule_parent_sheet(old);
  printf("old rule: parentStyleSheet is %s; sheet rules: %zu\n", parent ? "set" : "null", gmark_cssom_rule_list_length(crules));
  status = gmark_cssom_sheet_replace_sync(sheet, "a {}", 4, NULL);
  printf("replaceSync on a parsed sheet: %s\n", gmark_cssom_exception_name(status));

  gmark_cssom_rule_release(old);
  gmark_cssom_sheet_release(constructed);
  gmark_cssom_decl_release(block);
  gmark_cssom_rule_release(page);
  gmark_cssom_rule_release(counter);
  gmark_cssom_media_release(list);
  gmark_cssom_rule_release(media);
  gmark_cssom_rule_release(a);
  gmark_cssom_sheet_release(sheet);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
}
```

prints

```
selectorText: changed 1
selectorText: ignored 1
cssText: d > e { color: red; }
deleteMedium: NotFoundError
mediaText: print, not all, tv
system: ignored 1
counter style: @counter-style n { system: cyclic; symbols: x y z; }
page block: 5 declarations, transform ignored 1
page: @page { margin: 1em 2em; size: landscape; }
old rule: parentStyleSheet is null; sheet rules: 1
replaceSync on a parsed sheet: NotAllowedError
```

## Snapshots and imports

The cascade reads a `GMARK_CSS_Sheet` (\ref format_css_sheets "css-sheets.md"), which is immutable, atomically counted and shareable between threads; a live sheet is for editing. `gmark_cssom_sheet_snapshot()` is the bridge: it returns a reference to the compiled form of the sheet's **current** state, and **the same object for as long as nothing in the sheet, or in the sheets it imports, changes**, so any number of readers cost one compile. A snapshot, once handed out, is never altered by a later mutation (a test holds one across 10^5 of them) and is valid on any thread for as long as its holder keeps it, the sheet and its document included. Asking changes nothing: no version, no generation, no event. A sheet that is not origin-clean or is disabled is snapshotted all the same (the first guards the script's access to the rules, the second is the document's decision about whether the sheet takes part).

**What is compiled.** The compile of \ref format_css_sheets "css-sheets.md" over an array of sources (`gmark_css_sheet_compile_rules()`: each top-level rule with the syntax tree it was read from, because a live sheet's rules come from different parses). A rule that has not been changed since it was read, **and whose own syntax is what the text the object model writes for it reads back as**, is compiled from that syntax, so its spans stay (a record says which source they index, `source_id`, which is the rule's `gmark_cssom_rule_source()`). A rule that was changed, or has a changed rule inside it, or whose declarations the object model writes differently from the text (`margin: 1px; margin-top: 2px` is one `margin` in a declaration block; a property written twice is written once) is compiled from the parse of its own `cssText`, whose bytes are not kept (`source_id` 0). Which of the two a rule is, is decided once and remembered. So **the dump of a snapshot is the dump of the compile of the sheet's serialization, after every step of every sequence of mutations** (`snapshot(live) == compile(serialize(live))`), and the cascade sees exactly the state the object model shows. The one thing a text cannot say is a longhand left pending by a shorthand that can no longer be written (`margin-right: ;`, \ref format_css_computed "css-computed.md"): the compile of a changed rule takes it from the declaration block, so the snapshot has it where the compile of the serialization would not. The counters `snapshot_compiles`, `snapshot_hits`, `snapshot_rules_reused`, `snapshot_rules_reparsed` and `snapshot_rules_checked` say what a call did.

**What it costs: the known quadratic shape.** A compile is O(the sheet): every top-level rule is walked, and the ones changed since the last are parsed from their text again. So *n* mutations and then one ask is one compile (O(n + S) for S rules), and *n* times "one mutation, one ask" is *n* compiles of S rules each, *n* x S, with only the changed rule parsed each time. The library does not hide it (`tests/unit/test_cssom_snapshot_cost.cpp` asserts both figures exactly); an incremental update of the compiled sheet, which is not built, would remove it. A change in one sheet compiles that sheet only; a rule that was not changed is not read again when another is.

**Imports are single-owner.** `gmark_cssom_import_rule_complete(rule, sheet, outcome)` gives an `@import` rule the sheet the caller loaded (the library never fetches), or takes it away with NULL; `gmark_cssom_import_rule_sheet()` and `gmark_cssom_sheet_owner_rule()` read the link both ways. The rule holds the sheet with an owning edge, so there is no strong cycle and no sheet has two owners: a sheet that an import already holds, that has an owner node, or that is constructed is refused (`GMARK_CSS_E_INVALID_STATE`), a sheet that is, or reaches through its imports, the sheet the rule is in is refused as a cycle (`GMARK_CSS_E_HIERARCHY`), and a caller that wants the same text in two places makes two sheets. The snapshot of the importer holds the **snapshot of the imported sheet**, one level down (the same object the imported sheet's own snapshot is while it is unchanged), through the compile's import callback; an import with no sheet contributes nothing and is a diagnostic. A held imported sheet keeps the import rule that owns it, and so the sheet that holds the rule. Imports nest to the sheet option `max_import_depth` (default 16, at most 64): one more is `GMARK_CSS_E_LIMIT_RULE_NESTING`.

**The composite version.** Every change of a sheet or of anything in it gives the sheet a new *stamp* from a counter of the document that only rises, and `gmark_cssom_sheet_composite_version()` is the greatest stamp among the sheet and the sheets it imports at every level. It therefore changes exactly when something in them does (a change in an imported sheet is the importer's; replacing the imported sheet by one that was last changed long ago is a change of the importer, because completing the import is), and a snapshot is kept with the stamp it was made at. The value is otherwise opaque.

An allocation failure in a snapshot is `GMARK_CSS_E_OOM` with the sheet, its cache and the document as they were; a call that finds its cache allocates nothing, and importing a sheet allocates nothing (`tests/unit/test_cssom_snapshot_oom.cpp` fails every allocation in turn).

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* The cascade reads a snapshot: the compiled form of a live sheet as it is now, the same object until something in the sheet changes. */
static void cssom_snapshot(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);

  const char * text = "@import url(base.css); a { color: red } @media print { b { width: 1px } }";
  GMARK_CSSOM_Sheet * sheet = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &sheet);
  GMARK_CSS_Sheet * first = NULL;
  gmark_cssom_sheet_snapshot(sheet, &first);
  printf("records: %zu, imports: %zu\n", gmark_css_sheet_record_count(first), gmark_css_sheet_import_count(first));

  /* the caller fetched base.css: the import rule holds the sheet it loaded, and the importer changed */
  const char * base = "c { margin: 0 }";
  GMARK_CSSOM_Sheet * child = NULL;
  gmark_cssom_sheet_new_parsed(document, base, strlen(base), NULL, &child);
  const GMARK_CSSOM_Rule_List * rules = NULL;
  gmark_cssom_sheet_rules(sheet, &rules);
  GMARK_CSSOM_Rule * import = gmark_cssom_rule_list_at(rules, 0);
  gmark_cssom_import_rule_complete(import, child, NULL);

  GMARK_CSS_Sheet * second = NULL;
  GMARK_CSS_Sheet * again = NULL;
  gmark_cssom_sheet_snapshot(sheet, &second);
  gmark_cssom_sheet_snapshot(sheet, &again);
  printf("after the import: records %zu, imports %zu, imported records %zu\n", gmark_css_sheet_record_count(second), gmark_css_sheet_import_count(second),
      gmark_css_sheet_record_count(gmark_css_sheet_import(second, 0)));
  printf("asked again: %s object\n", again == second ? "the same" : "another");

  /* a change inside the imported sheet is a change of the sheet that imports it; a snapshot handed out is never altered */
  gmark_cssom_sheet_insert_rule(child, "d { top: 0 }", 12, 0, NULL, NULL);
  GMARK_CSS_Sheet * third = NULL;
  gmark_cssom_sheet_snapshot(sheet, &third);
  printf("after a change in the import: %s object, imported records %zu; the second still has %zu\n", third == second ? "the same" : "a new",
      gmark_css_sheet_record_count(gmark_css_sheet_import(third, 0)), gmark_css_sheet_record_count(gmark_css_sheet_import(second, 0)));

  gmark_css_sheet_free(first);
  gmark_css_sheet_free(second);
  gmark_css_sheet_free(again);
  gmark_css_sheet_free(third);
  gmark_cssom_rule_release(import);
  gmark_cssom_sheet_release(child);
  gmark_cssom_sheet_release(sheet);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
}
```

prints

```
records: 2, imports: 0
after the import: records 2, imports 1, imported records 1
asked again: the same object
after a change in the import: a new object, imported records 2; the second still has 1
```

## The document, tree scopes and the index

A document is more than the owner of objects: it is what the cascade is computed for. `gmark_cssom_document_index()` returns its **frozen `GMARK_CSS_Rule_Index`**, the one the engine's style computation reads.

**The first thing to know: the index is borrowed.** `gmark_cssom_document_index()` keeps the owner and returns a pointer that is valid until the next ask that has to build a new index, or until the document is released. A caller that holds it across an ask retains it (`gmark_css_rule_index_retain()`), and a thread that computes styles while the writer goes on takes its own owner with `gmark_cssom_document_index_retained()`; the count is atomic and the index, with the snapshots it holds, goes with the last owner. Everything else in this section is single-writer, like the rest of the object model.

**What is in it.** The user-agent and user sheets the caller registered (`gmark_cssom_document_register_sheet()`: compiled sheets, as given, first and in order of registration), then the author sheets: for each **tree scope** in order of its context number, the owner sheets of its `styleSheets` list in list order, then its **adopted** sheets. A sheet takes part as its snapshot when it is not `disabled`, its `media` is true for the document's conditions, and the document made it (an adopted sheet is a constructed sheet of the scope's document, checked when it is adopted, `GMARK_CSS_E_NOT_ALLOWED` otherwise). A sheet listed more than once in an adopted list takes part once, **at its last position**: both Chromium 156 and Firefox 158 answer so, and the pinned `CSSStyleSheet-constructable-duplicate.html` asserts it. A sheet with a pending import takes part with the rules it has; the pending import contributes nothing until it is completed.

**Tree scopes.** The document makes scope 0 (`gmark_cssom_document_scope()`); `gmark_cssom_scope_new()` registers a shadow tree's with its handle, its parent scope, its **context number** (assigned in shadow-including tree order; 0 takes the next number in the order the scopes are made, which is right when a host's scope is made before its shadow trees) and, for adopted sheets, the shadow host as the implicit root of an `@scope` with no prelude. The library does not see the caller's tree, so `styleSheets` is what the caller puts there (`gmark_cssom_scope_insert_sheet()` at an index, in tree order of the owner nodes); a sheet taken out (`gmark_cssom_scope_remove_sheet()`, or its scope removed) **stays a valid, mutable object** with no owner node, leaves the cascade, and `insertRule` on it works and affects nothing. The registrations are checked by the index exactly as the rule index checks them: a shadow tree whose context is not greater than its host scope's is `GMARK_CSS_E_INVALID` from the ask. `gmark_cssom_scope_reparent()` moves a scope to another document (a shadow root adopted by a template) and **keeps both its lists**: the new document's index takes the sheets that document made, the others stay listed, take part nowhere and take part again if the scope returns.

**It is cached, and it is rebuilt once.** The index is keyed on the greatest change stamp among every sheet the scopes list and the sheets they import (the composite versions of the previous section), the document's structure version (a scope, a list or an adopted list changed), its registration version and its conditions epoch. The same pointer is returned while the key is unchanged; any change builds one new index, lazily, at the next ask, **however many changes came before it**: *n* mutations and one ask are one build and one compile of each edited sheet, O(n + S). *n* times "one mutation, one ask" is *n* builds of the whole document, n x S records, and compiles only the sheet that was edited. That is this layer's known quadratic cost, stated here and asserted by `tests/unit/test_cssom_document_cost.cpp` (`index_builds`, `snapshot_compiles`, `index_records_rebuilt`); an incremental update of the index, which is not built, would remove it, and the events already carry the delta it needs. A hit looks at the listed sheets (`index_key_sheets`) and builds nothing.

**The environment.** `gmark_cssom_document_set_conditions()` retains a new `GMARK_CSS_Conditions` object (a resize, a scheme switch) and increases the generation. The next index is built for it, and **its snapshots are the same objects**: a compiled sheet keeps its conditions as data, so an environment change recompiles nothing. Then Media Queries 4's "evaluate media queries and report changes" runs: every `MediaQueryList` that has a listener is evaluated once (lists with the same text share the evaluation), a list whose answer changed calls its listeners in the order they were added, the lists in the order they were made, after the change is complete. A listener may read and may not mutate (`GMARK_CSS_E_REENTRANT`); one added during the report is not called for it, one removed is not called; the first status a listener returns is `observer_status` of the outcome. The evaluation is done before anything changes, so a failure of it (a unit the environment cannot answer, memory) leaves the document as it was. `gmark_cssom_match_media()` is `matchMedia()` (an invalid query is `not all`, the empty text matches), `matches` is cached per conditions object, and `gmark_cssom_supports()` and `gmark_cssom_supports_text()` are `CSS.supports()` over the document's conditions. The conditions are the config's `conditions` (retained), or the registry's defaults. `gmark_cssom_document_conditions()` returns them **borrowed**, and the pointer is valid only until `set_conditions` replaces them or the document is released (the document lets go of the object it replaces); a caller that keeps it past such a call, as a binding does in a wrapper, takes `gmark_cssom_document_conditions_retained()`, a reference of its own that it gives back with `gmark_css_conditions_free()`. A listener, or an observer of the change, may release the document handle: no listener is called after it, as no observer is.

**Imports and the callback.** With `GMARK_CSSOM_Config::import` the document asks for the sheet of each `@import` of a sheet made from text, and of an `@import` inserted by `insertRule` (asked last, when nothing else can fail, with the rule not yet in the sheet). The callback is given the rule's `href`, `media`, `supports()` and `layer` as CSSOM states them and the sheet's base URL (never parsed or joined), and answers with a new sheet (the rule takes it; the callback's reference is released), or `GMARK_CSSOM_IMPORT_PENDING` (nothing contributes until `gmark_cssom_import_rule_complete()` gives the sheet, or none; `gmark_cssom_sheet_pending_imports()` is what a `replace()` promise waits on) or `GMARK_CSSOM_IMPORT_FAILED`. Imports stay single-owner: a sheet that has an owner, or that would be its own import, is **released and recorded as a diagnostic** of the sheet (`GMARK_CSSOM_PARSE_IMPORT_REFUSED`) and the import contributes nothing. While the callback runs a mutation is `GMARK_CSS_E_REENTRANT` but the callback may make sheets, and a sheet it makes is asked for its own imports; the nesting is bounded at 64. A status other than `GMARK_CSS_OK` from the callback fails the call that asked: a sheet being made is dropped, and an `insertRule` changes nothing (ids that the callback's own sheets took stay taken). A constructed sheet drops its `@import` rules and asks nobody.

An allocation failure in any of these calls is `GMARK_CSS_E_OOM` with the document, its lists, versions, ids and events as they were (`tests/unit/test_cssom_document_oom.cpp` fails every allocation in turn). The documented concurrency model, one writer thread and any number of readers on retained indexes, is run by `tests/unit/test_cssom_threads.cpp` (ten thousand mutations, eight readers, in the ThreadSanitizer arm). Several documents on one registry are independent single-writer graphs (`tests/unit/test_cssom_multidoc.cpp`).

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static GMARK_CSS_Status on_change(void * user, GMARK_CSSOM_Media_Query_List * list, bool matches) {
  (void)user;
  (void)list;
  printf("change: matches %s\n", matches ? "yes" : "no");
  return GMARK_CSS_OK;
}

/* The document as the cascade sees it: a tree scope with an owner sheet and an adopted sheet, the frozen index built from them, and the environment changing. */
static void cssom_document(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Media_Environment narrow_env = gmark_css_media_environment_default(NULL);
  narrow_env.viewport.width = 800;
  GMARK_CSS_Conditions_Options options = gmark_css_conditions_options_default();
  options.media = &narrow_env;
  GMARK_CSS_Conditions * narrow = NULL;
  gmark_css_conditions_new(registry, &options, &narrow);

  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  config.conditions = narrow;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);
  GMARK_CSSOM_Scope * scope = gmark_cssom_document_scope(document);

  /* document.styleSheets: the owner sheet is listed where its owner node is in the caller's tree */
  const char * text = "a { color: red } @media (min-width: 1000px) { b { width: 1px } }";
  GMARK_CSSOM_Sheet * owner = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &owner);
  gmark_cssom_scope_insert_sheet(scope, owner, 0, NULL);
  const GMARK_CSS_Rule_Index * first = NULL;
  const GMARK_CSS_Rule_Index * again = NULL;
  gmark_cssom_document_index(document, &first);
  gmark_cssom_document_index(document, &again);
  printf("index: %zu records, asked again: %s object\n", gmark_css_rule_index_record_count(first), again == first ? "the same" : "another");

  /* document.adoptedStyleSheets: a constructed sheet of this document, ordered after the owner sheets */
  GMARK_CSSOM_Sheet * adopted = NULL;
  gmark_cssom_sheet_new_constructed(document, NULL, &adopted);
  gmark_cssom_sheet_replace_sync(adopted, "c { margin: 0 }", 15, NULL);
  gmark_cssom_scope_adopted_insert(scope, adopted, 0, NULL);
  GMARK_CSS_Rule_Index * held = NULL;
  gmark_cssom_document_index_retained(document, &held);
  printf("after adopting: %zu records in %zu sheets (the old index is not the new one: %s)\n", gmark_css_rule_index_record_count(held), gmark_css_rule_index_sheet_count(held),
      held != first ? "yes" : "no");

  /* matchMedia, and the environment changing: the listener runs after the change, and the @media rule joins the index; no sheet is compiled again */
  GMARK_CSSOM_Media_Query_List * wide_query = NULL;
  gmark_cssom_match_media(document, "(min-width: 1000px)", 19, &wide_query);
  gmark_cssom_media_query_list_add_listener(wide_query, on_change, NULL);
  GMARK_CSS_Sheet * before = NULL;
  gmark_cssom_sheet_snapshot(owner, &before);
  GMARK_CSS_Media_Environment wide_env = gmark_css_media_environment_default(NULL);
  wide_env.viewport.width = 1200;
  options.media = &wide_env;
  GMARK_CSS_Conditions * wide = NULL;
  gmark_css_conditions_new(registry, &options, &wide);
  gmark_cssom_document_set_conditions(document, wide, NULL);
  const GMARK_CSS_Rule_Index * after_index = NULL;
  gmark_cssom_document_index(document, &after_index);
  GMARK_CSS_Sheet * after = NULL;
  gmark_cssom_sheet_snapshot(owner, &after);
  printf("after the resize: %zu records, the sheet is %s object\n", gmark_css_rule_index_record_count(after_index), after == before ? "the same" : "another");

  gmark_css_sheet_free(before);
  gmark_css_sheet_free(after);
  gmark_css_rule_index_free(held);
  gmark_cssom_media_query_list_release(wide_query);
  gmark_cssom_sheet_release(adopted);
  gmark_cssom_sheet_release(owner);
  gmark_cssom_document_release(document);
  gmark_css_conditions_free(wide);
  gmark_css_conditions_free(narrow);
  gmark_css_registry_free(registry);
}
```

prints

```
index: 1 records, asked again: the same object
after adopting: 2 records in 2 sheets (the old index is not the new one: yes)
change: matches yes
after the resize: 3 records, the sheet is the same object
```

## Observers, events and batches

`gmark_cssom_document_observe(document, fn, user, &handle)` registers an observer; `gmark_cssom_document_unobserve()` removes it by the handle (a number the document never reuses). At most `max_observers` (default 1,024) may be registered; one more is `GMARK_CSS_E_LIMIT_CSSOM`.

**One event for each mutation that changed something**, delivered after the mutation is complete and consistent and before the call returns: the state an observer reads is the state after the mutation, and `event->generation` is the generation the mutation made. A mutation that changes nothing (a byte-identical `setProperty`, a value that is ignored, a rule that no sheet holds) sends nothing. The kinds are `SHEET_ADDED`, `SHEET_REMOVED`, `SHEET_DISABLED_CHANGED`, `SHEET_MEDIA_CHANGED`, `RULE_INSERTED`, `RULE_REMOVED`, `RULE_REPLACED` (a selector, a condition or a descriptor text changed, or a whole sheet was replaced), `DECLARATIONS_CHANGED`, `INLINE_STYLE_CHANGED`, `ADOPTED_CHANGED`, `IMPORT_COMPLETED` and `CONDITIONS_CHANGED`.

**What an event holds.** Ids and pointers (`sheet`, `rule`, `declaration`, `scope`, the `element` of an inline style) that are **borrowed**: the document holds them for the delivery, even if a later event of the same batch removed them for everybody else, so that a binding can queue a record for an object's wrapper; take your own reference to keep one. The `path` of the rule, the indexes from the sheet's `cssRules` down to it, **as of that event** (a removed rule: where it was), and `detached_since`, whether the rule is out of its sheet by the time of delivery. In a batch the graph may have moved on: ids and pointers are the reliable pair.

**The affected set** is data computed from what the mutation already touched, never a walk of the sheet. A style rule's event carries its selector list (`selectors`, and `selectors_before` for a replace) with the dependency summary of each (`GMARK_CSS_DEP_*`, the state bits, the attribute names); `@media`, `@import` and `@supports` carry the condition summary of the media layer, and `@container` carries it with `environment` 0 and `container` holding the kinds of question its conditions ask of their query container (`GMARK_CSS_CONTAINER_ASKS_SIZE`, `_STYLE`, `_SCROLL_STATE`, `_ANCHORED`, `_UNKNOWN`; a name alone asks none), because a container's size is not a fact about the environment; a declaration event carries the changed properties, ascending and without repeats, a shorthand contributing its longhands, the names of the changed custom properties, and whether `all` is among them. What the library does not list it says as *anything*: a rule that holds rules, a whole sheet, a finished import and a change of the sheet list have `selector_dependencies.kinds` equal to `GMARK_CSSOM_DEP_ALL`. `summary_complete` is false when the summary could not be made (an allocation failed after the mutation was complete, which cannot be undone): treat everything as affected. The mutation itself never fails for it.

**Delivery** is synchronous and in registration order. An observer may read any object and may not mutate: every mutator, `begin_batch` and `end_batch` return `GMARK_CSS_E_REENTRANT` from inside one. It may register and remove observers; one registered during a delivery is not called for the events already made, one removed is not called again. A status other than `GMARK_CSS_OK` is `outcome->observer_status` (the first one), the mutation stays, and the other observers are called.

**Batches** are an editor's transaction: `gmark_cssom_document_begin_batch()` defers delivery to the end of the outermost `end_batch()`, in the order the mutations were made, while versions and the generation still move with each mutation. The place of an event in the queue is taken before the mutation changes anything, so a batch that is full (`max_queued_events`) or cannot grow refuses the mutation, with nothing changed. The queue is memory like the objects are: its array and the copies in its events (the path, the property ids, the selector lists) count against `max_live_bytes`, and a batch that has filled that budget refuses the next mutation in the same way (the event of the mutation that fills it is still kept; the check is before the next one). A batch with no observer queues nothing, and the queue's memory goes back when the outermost batch ends. The handle going away with a batch open drops what was queued.

```c
#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static const char * kind_name(GMARK_CSSOM_Event_Kind kind) {
  switch (kind) {
  case GMARK_CSSOM_EVENT_RULE_INSERTED: return "rule inserted";
  case GMARK_CSSOM_EVENT_RULE_REMOVED: return "rule removed";
  case GMARK_CSSOM_EVENT_RULE_REPLACED: return "rule replaced";
  case GMARK_CSSOM_EVENT_DECLARATIONS_CHANGED: return "declarations changed";
  default: return "other";
  }
}

/* What an invalidation set needs, read from the event: where the rule is, its selectors before and after, and which properties changed. */
static GMARK_CSS_Status observe(void * user, const GMARK_CSSOM_Event * event) {
  const GMARK_Allocator * allocator = (const GMARK_Allocator *)user;
  printf("%s", kind_name(event->kind));
  if (event->has_path) {
    printf(" at");
    for (size_t i = 0; i < event->path_length; i++) {
      printf(" %zu", event->path[i]);
    }
  }
  char * text = NULL;
  size_t length = 0;
  if (event->selectors_before && gmark_css_selector_serialize_buffer(event->selectors_before, allocator, &text, &length) == GMARK_CSS_OK) {
    printf(", was %s", text);
    gmark_css_selector_buffer_free(allocator, text);
  }
  if (event->selectors && gmark_css_selector_serialize_buffer(event->selectors, allocator, &text, &length) == GMARK_CSS_OK) {
    printf(", selectors %s (class %s, attribute %s)", text, (event->selector_dependencies.kinds & GMARK_CSS_DEP_CLASS) ? "yes" : "no",
        (event->selector_dependencies.kinds & GMARK_CSS_DEP_ATTR) ? "yes" : "no");
    gmark_css_selector_buffer_free(allocator, text);
  }
  if (event->property_count) {
    printf(", %zu properties", event->property_count);
  }
  printf(", detached %s\n", event->detached_since ? "yes" : "no");
  return GMARK_CSS_OK;
}

/* Observers: one event for each mutation that changed something, after the state is consistent; a batch defers them to its end. */
static void cssom_events(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);
  const GMARK_Allocator * allocator = gmark_cssom_document_allocator(document);

  const char * text = "a { color: red } @media screen { b { width: 1px } }";
  GMARK_CSSOM_Sheet * sheet = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &sheet);
  GMARK_CSSOM_Observer_Handle handle = 0;
  gmark_cssom_document_observe(document, observe, (void *)allocator, &handle);

  gmark_cssom_sheet_insert_rule(sheet, "ul > li.on[title] { margin: 0 }", 31, 0, NULL, NULL);
  const GMARK_CSSOM_Rule_List * rules = NULL;
  gmark_cssom_sheet_rules(sheet, &rules);
  GMARK_CSSOM_Rule * first = gmark_cssom_rule_list_at(rules, 0);
  gmark_cssom_rule_set_selector_text(first, "p, q", 4, NULL);

  /* a batch: nothing is delivered until the outermost one ends, in the order the mutations were made */
  gmark_cssom_document_begin_batch(document);
  gmark_cssom_sheet_delete_rule(sheet, 0, NULL);
  GMARK_CSSOM_Decl * style = NULL;
  GMARK_CSSOM_Rule * second = gmark_cssom_rule_list_at(rules, 0);
  gmark_cssom_rule_style(second, &style);
  gmark_cssom_decl_set_property(style, "color", 5, "blue", 4, "", 0, NULL);
  printf("in the batch: nothing yet\n");
  gmark_cssom_document_end_batch(document, NULL);

  gmark_cssom_decl_release(style);
  gmark_cssom_rule_release(second);
  gmark_cssom_rule_release(first);
  gmark_cssom_document_unobserve(document, handle);
  gmark_cssom_sheet_release(sheet);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
}
```

prints

```
rule inserted at 0, selectors ul > li.on[title] (class yes, attribute yes), detached no
rule replaced at 0, was ul > li.on[title], selectors p, q (class no, attribute no), detached no
in the batch: nothing yet
rule removed at 0, selectors p, q (class no, attribute no), detached yes
declarations changed at 0, selectors a (class no, attribute no), 1 properties, detached no
```

## The Markup binding

`css_cssom_markup.h` connects a Markup document to a tree scope. `gmark_cssom_markup_sync()` makes the scope's `styleSheets` say what the document's elements say, with the HTML Standard's rules: an HTML or SVG `style` element that is connected, whose `type` is absent, empty or, whole, an ASCII case-insensitive `text/css` (`text/css; charset=utf-8` and ` text/css` are not: the browsers do not trim or parse it), has a sheet made from its child text content, with its `media`, its `title` and the element as `owner_node`; an HTML `link` with `rel` `stylesheet` and an `href` is asked of the **link callback**, which gives the text (the library never fetches), says the link is pending (`gmark_cssom_markup_link_complete()` gives it later) or says it failed.

**What a change does.** A change of a `<style>` element's text removes the sheet and makes a new one, with a new `sheet_id`: the rules the object model had added are gone and the element's text is not changed by them (`insertRule` on a `<style>` sheet changes only the sheet, and the next sync keeps it, because the text did not change). An element that moved is a new sheet and the others are kept, snapshots and all. An element that left the tree takes its sheet out of `styleSheets` and the index (`SHEET_REMOVED`), and **the sheet stays a valid, mutable object** with `owner_node` NULL: `insertRule` on it works and affects nothing. `media` and `title` are changed in place. Both browsers agree on every one of these but the last two and on text set to the value it already had; where they differ the library is on the side of Chromium (the same sheet), and Firefox makes a new one.

**A shadow tree is a tree of its own.** The binding of a scope reads one tree: with the options' `root` set to a shadow root, that shadow tree's `style` and `link` elements (a style element is **connected** for it when it is in that tree, and the document's own binding does not see it); the Markup generation it shortcuts on is the whole document's, so a change anywhere makes its next sync walk its own tree once. With `shadow_trees` set, the document's binding does this for every shadow root: it registers the shadow scope (the root is the handle), nested as the trees are, makes its binding, and takes the scope out when the host leaves the tree. A scope made by a later sync is numbered after those made before it, not in shadow-including tree order.

**`sync` is cheap when nothing changed.** The Markup document's generation counts every change of the tree. A sync that finds it unchanged since the last one returns with no walk; otherwise it walks the tree once, compares each style element's text with the text its sheet was made from (length, then bytes) and keeps what is unchanged. A caller that is told which element changed calls `gmark_cssom_markup_style_element_changed()` and pays for that element. A sync is not atomic as a whole, but every step is: one that fails stops with the document consistent and the next call goes on. The events of one sync are one batch.

```c
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* A Markup document's <style> elements are the owner sheets of the scope: one sync makes the list say what the elements say, and an unchanged tree costs no walk. */
static void cssom_markup(void) {
  const char * html = "<!DOCTYPE html><html><head><style>p { color: red }</style><style type=\"text/plain\">q { }</style></head><body><style>div { width: 1px }</style></body></html>";
  GMARK_Tree_Document * markup = NULL;
  GMARK_HTML_Result result;
  memset(&result, 0, sizeof result);
  gmark_html_parse(html, strlen(html), NULL, &markup, &result);
  gmark_html_result_free(&result);

  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  config.tree_version = gmark_cssom_markup_tree_version;   /* the Markup document's generation: an edit of an element's style attribute is seen */
  config.tree_version_user = markup;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);
  GMARK_CSSOM_Scope * scope = gmark_cssom_document_scope(document);

  GMARK_CSSOM_Markup_Binding * binding = NULL;
  gmark_cssom_markup_binding_new(document, scope, markup, NULL, &binding);
  gmark_cssom_markup_sync(binding, NULL);
  printf("sheets: %zu (the style with type text/plain has none)\n", gmark_cssom_scope_sheet_count(scope));

  GMARK_CSSOM_Markup_Counters before, after;
  gmark_cssom_markup_binding_counters(binding, &before);
  gmark_cssom_markup_sync(binding, NULL);
  gmark_cssom_markup_binding_counters(binding, &after);
  printf("sync of an unchanged tree: walks %llu\n", (unsigned long long)(after.walks - before.walks));

  /* a change of an element's text is a new sheet; the other is kept */
  GMARK_Tree_Node * root = gmark_tree_document_root(markup);
  GMARK_Tree_Node * node = gmark_tree_node_next_in_order(root, root, false);
  while (node && !gmark_tree_element_is(node, GMARK_TREE_NS_HTML, "style")) {
    node = gmark_tree_node_next_in_order(root, node, false);
  }
  GMARK_CSSOM_Sheet * old_sheet = gmark_cssom_markup_sheet_of(binding, node);
  GMARK_Tree_Node * old_text = gmark_tree_node_first_child(node);
  gmark_tree_node_set_data(old_text, "p { color: blue }", 17);
  GMARK_CSSOM_Outcome outcome;
  gmark_cssom_markup_sync(binding, &outcome);
  GMARK_CSSOM_Sheet * new_sheet = gmark_cssom_markup_sheet_of(binding, node);
  printf("after the text change: %s sheet, the old sheet has %s owner, outcome %s\n", new_sheet != old_sheet ? "a new" : "the same", gmark_cssom_sheet_owner_node(old_sheet) ? "an" : "no",
      outcome.kind == GMARK_CSSOM_CHANGED ? "changed" : "unchanged");

  gmark_cssom_sheet_release(new_sheet);
  gmark_cssom_sheet_release(old_sheet);
  gmark_cssom_markup_binding_free(binding);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
  gmark_tree_document_free(markup);
}
```

prints

```
sheets: 2 (the style with type text/plain has none)
sync of an unchanged tree: walks 0
after the text change: a new sheet, the old sheet has no owner, outcome changed
```

`gmark_cssom_markup_inline_binding()` is the attribute binding of the previous section for a Markup element, and `gmark_cssom_markup_tree_version()` the config's `tree_version` hook for a Markup document, so that a declaration notices a `setAttribute('style', ...)` made through the Markup API on its next call.

## `getComputedStyle()` and resolved values

`css_cssom_computed.h`: `gmark_cssom_computed_style(document, element, pseudo, pseudo_length, &decl)` is `getComputedStyle(element, pseudo)`. It returns a new `CSSStyleDeclaration` each call (owner `COMPUTED`) that is **read-only** (every mutator is `NoModificationAllowedError`, the `cssText` getter is the empty string, `getPropertyPriority` is always empty) and **live**: each call checks the document's generation and the caller's tree version against those it last read for, and reads again when either moved, so a read after `insertRule`, `setProperty` or a change of the tree (a class, a `style` attribute, a move) sees the new cascade. It is a pure function of the document and the tree: two reads at one state are byte-identical.

**When it is empty.** As the served text says (section 7.2, step 5), the list is empty unless the element is connected, part of the flat tree and rendered. The three facts are the bits of `element_state` in the config (absent: all true, and for a Markup document a loose element, whose top is not the document element, is not connected) and the layout interface's `is_rendered`. A `display: none` element is connected and in the tree, so it has its values. A pseudo-element argument is a string that starts with a colon and parses as one `<pseudo-element-selector>`; any other string is read as no pseudo-element (`'before'` is the element, as Firefox and the served text have it, and Chromium has it as `::before`), and `::slotted()`, `::part()`, an unknown pseudo-element, `:hover` and a string with white space at the end make the declaration empty, as both browsers answer. So does a pseudo-element of a pseudo-element (`::before::marker`): the argument is one `<pseudo-element-selector>`.

**Pseudo-elements of pseudo-elements.** `gmark_cssom_document_computed_style()`, its version, the after-change and starting styles and the transition tracker take a chain: `::before::marker` and `::after::marker` (CSS Pseudo-Elements 4), and the other chains the selector grammar admits, up to four links, none of them `::slotted()` or `::part()`. A chain's style inherits from the style of the chain without its last link (`::before::marker` from `::before`), takes the rules written for the whole chain (`p::marker` is not one for `p::before::marker`), has a version of its own, and has transitions and animations of its own, which are cancelled with the pseudo-element it is on. The style does not say the pseudo-element exists: ask whether the `::before` is generated, and a `::marker` of one that is not a list item computes `content: none`. Keyframe effects of script animations still target one pseudo-element (Web Animations takes one `<pseudo-element-selector>`). `::first-letter::prefix` and `::first-letter::suffix` of CSS Pseudo-Elements 4 are not selectors this library knows.

**Which properties a pseudo-element has.** A declaration of a property that does not apply to `::first-line`, `::first-letter`, `::marker` or `::placeholder` takes no part in that pseudo-element's cascade (the rule index leaves it out when it is asked for the pseudo-element), so its computed value is the inherited or the initial one, as if nothing had been declared. CSS Pseudo-Elements 4 lists what applies to `::first-line` (the font, color, opacity, background, typesetting, text decoration, `ruby-position` and inline layout properties; not `writing-mode`, `direction` or `text-orientation`) and to `::first-letter` (the same, with margin, padding, border and `box-shadow`); CSS Lists 3 lists what applies to a marker box (`text-combine-upright`, `unicode-bidi`, `direction`, `content`, the animation and transition properties, and the inheritable properties that apply to text). The text lets a user agent apply others; the library denies a property it does not list where Chromium and Firefox both leave it unapplied (display, the box and positioning properties, transforms, the flex, grid, multi-column, table and list properties and so on), and also where the text lists it and both leave it out: `white-space-collapse`, `text-wrap-mode`, `text-wrap-style`, `tab-size`, `hyphens`, `line-break`, `overflow-wrap`, `word-break`, `text-emphasis-style`, `text-emphasis-color`, `text-emphasis-position` and `ruby-align` on `::first-line` and `::first-letter`, `text-autospace` and `ruby-align` on `::marker`. A listed property that one of them applies stays applied (`text-justify`, `hyphenate-character`), and so do those of CSS Inline 3 (`dominant-baseline`, `text-box`). A shorthand and `all` set only the longhands that apply: `::first-line { all: initial }` leaves an inherited `cursor` as it is. The table is `src/css/css_pseudo_apply.c`, held to the recorded answers of the two browsers by `tools/css/check-pseudo-apply.py`. `text-shadow` has the four lengths of CSS Text Decoration 4's computed value (the spread is `0px`), where both browsers write three. CSS Inline 3 extends the list for a marker box: `initial-letter`, `initial-letter-align` and `initial-letter-wrap` have "Applies to: ... inside ::marker boxes", and Lists 3 leaves it to the user agent whether a property outside its list applies and expects "future specifications will extend this list", so they apply to the marker of a list item whose computed `list-style-position` is `inside` and to no other marker (the two that are inherited take the list item's value on an outside marker). The originating element's `list-style-position` is read from the style the marker inherits from, so `gmark_css_rules_collect()` takes it as `GMARK_CSS_Rules_Collect_Options::marker_inside` (default false, the initial `outside`) and the document, `gmark_css_style_compute()` and the animation sampler pass it themselves. Neither browser applies these properties to a marker. `::placeholder` has what `::first-line` has except the properties of CSS Inline 3 (CSS Pseudo-Elements 4, "All properties that apply to the ::first-line pseudo-element also apply to the ::placeholder pseudo-element, except those defined in CSS-INLINE-3"), plus `text-align` and `content`, which both and one browser apply. `::-webkit-input-placeholder` is `::placeholder` (Compatibility Standard). A property whose own "Applies to" names pseudo-elements (`content`, `string-set`, `flow-into`, `copy-into`, `link-parameters`, `user-select`, the three of Inline 3, custom properties) is held to it by `tools/css/check-pseudo-applies-to.py`, which sweeps the pinned data for every such line and requires a decision and a test for each (`tools/conformance/CSS_PSEUDO_APPLIES_TO`). Every other pseudo-element has every property.

**What it lists.** Every supported longhand in lexicographic order with the vendor-prefixed ones (names that begin with a hyphen) after the others, as both browsers list them, then the element's custom properties that are not the guaranteed-invalid value, in the byte order of their names (the served text says the order is undefined; Chromium and Firefox differ). A shorthand is written from the resolved longhands, so its value is the empty string when a longhand it needs is not supported.

**Resolved values.** CSSOM's section 9: the computed value, except where the property's category says otherwise. `tools/css/resolved_value.tsv` is the data (each row quotes the sentence of the served text that says it), `gen-cssom-tables.py` checks it against the registry and writes it. Every `<color>` in any value is its used value ("The resolved value of a `<color>` is its used value", Color 4, 15): a keyword is its sRGB color (`rgb(255, 0, 0)`, `transparent` is `rgba(0, 0, 0, 0)`), `currentcolor` is the element's color (and a `color-mix()` or relative color that held it is computed with it), and the used value of `auto` in `caret-color` and `outline-color` is the current color, which both browsers answer. A system color stays as it is unless the environment of the compute context has a `resolve_color` callback. A used value that is a fact about a laid out box (`width`, `height`, the margins, the paddings, `transform-origin`, `perspective-origin`, `grid-template-columns` and `-rows`, `line-height` unless it is `normal`, the insets of a positioned box, `transform`) is the **layout interface's**: its `used_value` gives a typed value or says "does not apply", and then, as when the box is `display: none` or `contents` or the inset is not positioned, the computed value stands. With no `used_value` callback the computed value stands in and `gmark_cssom_computed_origin()` says `ABSENT_LAYOUT` for it, `USED` for what the layout or a rule of the library made, `COMPUTED` otherwise. A `used_value` that fails refuses **that property alone**: the declaration still lists it, every other property reads, and a read of it (of its value, its typed value or its origin, or of a shorthand that holds it) fails with the callback's status, naming the callback and the property in `gmark_cssom_computed_failure()`. That is sound because a used value is not inherited and no other property's resolved value reads it. The refusal is kept as a value is, until the document, the tree or `timeline_version` moves (a layout that gives a new layout moves it); `GMARK_CSS_E_OOM` is no refusal and fails the whole read, which the next read makes again. The other callbacks stay whole-read failures: `is_rendered` is a fact about the element, and `transitions`, `animation_time` and `animation_progress` feed the computed style itself, which other properties and the descendants are computed from, so a partial style would give values the callbacks never answered for (an animation whose time is only unknown, `known` false, is the per-property case and is reported as `ABSENT_TIMELINE`). A computed or used value is written in the shortest form that says the same value, as CSSOM serializes a value: `transform-origin` has three components and a depth of zero is not written (`10px 20px`, the computed value and the layout's used one alike; a *specified* value keeps the form of its declaration), `border-spacing` with two equal lengths is one, `hyphenate-limit-chars` leaves out a third value that equals the second, and `text-emphasis-position` leaves out `right`. `background-position-x` and `-y` are the offset from the left or top edge (`right 10px` is `calc(100% - 10px)`), so that they are the parts of `background-position`, whose computed value Backgrounds 4, 2.7 gives as offsets from the top left; both browsers answer that, while the computed value of the two longhands, which is what `inherit` takes and what the typed object model reads, keeps the edge it was written from (Backgrounds 4, 2.6; csswg-drafts issue 12564 is open on what the longhands should answer). Two rules need no layout: an `auto` `animation-duration` is `0s` when `animation-timeline` is `auto`, and an `auto` minimum size is zero except for the items of a flex or grid container (and for a box whose `aspect-ratio` is not `auto`).

**Conditions and containers in a document's styles.** A compute context the document makes for itself answers `if(media())` and `if(supports())` from the conditions object the document evaluates with, as it is at the time of the question (an environment change that replaces the object is followed); `media()` takes a feature without the parentheses a media query writes around one (`media(height <= 600px)`). A query container is read from the styles the document has already computed: `gmark_cssom_document_container_interface()` fills the part of a `GMARK_CSS_Container_Interface` that a document can answer (`computed_style` and the compute context), the caller adds the box, scroll state and anchored fallback of its layout, builds the conditions object with it and gives that object to the document with `gmark_cssom_document_set_conditions()`. Without it a `@container` style query is `GMARK_CSS_E_UNSUPPORTED` naming `container.computed_style`.

**`@counter-style` rules and the predefined counter styles.** `gmark_cssom_document_counter_style(document, name, length, context, &style, &version)` answers what a counter style name denotes: the rule of the strongest origin that defines it (author, then user, then user-agent), else the predefined style (\ref format_css_atrules "css-atrules.md"). `context` is the tree scope of the *declaration* that wrote the name, `gmark_css_computed_declaration_context()` for `list-style-type` or `content`, because the name is a tree-scoped reference that inheritance and `::part()` carry across trees. A tree scope's rules are searched first, then those of the trees above it; a predefined style that names another means the document's rule for that name. The rules are those of the sheets that take part, entering `@media`, `@supports`, `@container` and `@layer`, and of the sheets they `@import`, under the import's `supports()`, media and `layer` (the `disabled` flag of an imported sheet takes nothing away). They are read when a name is asked for, and again after the sheets or the conditions change; `version` moves only when the definitions differ, and the styles returned stay valid while it does not. `gmark_cssom_document_computed_style_version()` does not see these rules. The sheets registered for the user-agent and user origins take part too (below).

**`@property` rules in a document's styles.** The `@property` rules of the sheets that take part in the document (not disabled, media true) register custom properties in the compute context the document makes for itself, so `getComputedStyle()` reads a registered property as its computed value (`calc(1px + 2px)` as `3px`, `1em` at `font-size: 10px` as `10px`, an unset non-inherited property as its initial value) and `if(style(--x: 3px))` compares computed values. The rules are read in the order the cascade puts them, as Cascade 5 orders at-rules that cascade by name: "the last one in stylesheet order wins" among rules in one layer, a later layer over an earlier one (`@layer a, b;` orders layers across sheets), an unlayered rule over any layered one, and a layer's own rules over those of its sub-layers; the blocks of a true `@media`, `@supports` and `@container`, of `@scope` and `@starting-style`, and of `@layer` are entered (Chromium and Firefox register the rules of each). A rule that is not valid by Properties and Values API 1 (a prelude that is not one, or an initial value that is of the syntax and needs the element: every descriptor is optional, a prelude may list names, and `@property --x <length>: 1px;` is a rule too, written in the block form) is not in the sheet at all (the parse drops it, as the browsers do), so the diagnostics of `gmark_cssom_document_property_rules()` report only valid rules that another replaced or that a registration of the caller's registry overrode ("A custom property registration from CSS.registerProperty() further wins over any @property rules"). The set is rebuilt with the rule index, so only a change of the sheets, of what a conditional rule holds, or of the document's structure reads the rules again; the compute context is made again only when the registrations or diagnostics differ (`property_context_rebuilds`), a document whose sheets hold no `@property`, `@layer` or group rule reads nothing, and the styles cached and the computed declarations read before the change read again. A compute context the caller supplies keeps its own registrations: `gmark_cssom_document_property_rules()` reports the document's rules with `applied` false and `property_unapplied` counts them. The sheets an `@import` loaded are read too, as under "Imported sheets" below. The sheets registered for the user-agent and user origins take part too (below). A compute context handed to a conditions object (`gmark_cssom_document_container_interface()`) stays valid, with the registrations it was made with, until the document goes; ask for the interface again after the rules change to see the new ones.

**Imported sheets.** The `@property`, `@function`, `@mixin`, `@keyframes` and `@counter-style` rules of a sheet that an `@import` rule holds take part as its style rules do: when the rule's `supports()` and media hold, in the layer the rule names (`layer`, `layer(name)`; the layer is declared even when the sheet failed to load or is pending), after the `@layer` statements that precede the imports and before the importing sheet's own rules, at any depth up to the sheet's `max_import_depth`. The `disabled` flag of an imported sheet takes nothing away, neither from the cascade nor from these rules: CSSOM does not say what it does there, and Chromium and Firefox keep applying the sheet.

**At-rules of the user-agent and user sheets.** The `@property` (those inside `@private` too), `@function`, `@mixin`, `@keyframes` and `@counter-style` rules of the sheets registered with `gmark_cssom_document_register_sheet()`, and of the sheets those imported when they were compiled, are read with the author's, under the document's conditions. For one name the author's rule wins over a user's and a user's over a user-agent's, whatever the order of registration and the layers; within an origin the layers decide (the layers of one origin are not those of another), then the order of registration and of the text. A compiled sheet keeps the syntax tree of the rules concerned for this, and the tree's bytes count against `max_compiled_bytes`. An `@apply` in a registered sheet names a mixin of the document, as a `@keyframes` name or a function call in it does: a sheet that was compiled with no mixin source is compiled again in the document, with the mixins of the registered sheets and of the author's sheets of the document's own tree scope (`gmark_cssom_document_register_sheet()`). The `@font-face`, `@font-feature-values`, `@font-palette-values`, `@color-profile` and `@page` rules of every origin are looked up with `gmark_cssom_document_resource_rules()`, below. The `@position-try` and `@view-transition` rules of every origin are looked up with it as well.

**Fonts, color profiles and pages.** `gmark_cssom_document_resource_rules()` gives a frozen at-rule set (css-atrules.md) of those kinds (and `@position-try` and `@view-transition`), from the sheets that take part, their imports and the registered sheets, in cascade order: origin, layer, place. The names are global tree-scoped names (CSS Shadow Module 1): ask with the tree scope of the declaration that refers to them (`gmark_css_computed_declaration_context()`) and use the set's `_in` functions, which search that tree and then the ones above. `@position-try` names are tree-scoped in the same way (`gmark_css_atrule_set_position_try_in()`). `@page` rules and the `@view-transition` rule are the document's (ask with context 0; `gmark_css_atrule_set_view_transition()` is the last in cascade order: origin, layer, place); a shadow tree's style no page and opt the document into no transition. Each entry has the base URL of its sheet. The version the call returns moves when the rules do; the computed style version does not see them. An edit of a rule through the CSSOM is seen by the next call, which invalidates the set returned before.

**Animations in a document's styles.** The `@keyframes` rules of the document's sheets (the sheets that take part and those they import, in the order the cascade puts them, the last in the highest layer winning by name, each tree scope's names its own) are what `getComputedStyle()` samples an element's `animation-*` from. The library reads no clock: the time of an animation is the layout's fact, like a laid out box, and it is given through `GMARK_CSSOM_Layout_Interface::animation_time` (the local time of the animation's effect, in milliseconds, for one effect of one element or pseudo-element; `*known` false when the caller has none) and keyed through `::timeline_version` (a number the caller advances whenever a time it gives could have changed, as `tree_version` is advanced for the tree; a style is kept for one version only, and without a version a document with `@keyframes` rules keeps no style across reads). An animation given a time has its keyframes' properties sampled (css_animation.h), in the animation origin of the cascade, so the value that `getComputedStyle()` reads is the value of the animation at that time, and what depends on it follows. An animation that is given none is not sampled: the computed value is the underlying one, and `gmark_cssom_computed_origin()` says `GMARK_CSSOM_ORIGIN_ABSENT_TIMELINE` for each property, custom properties included (a shorthand is as strong as its longhands, `USED` before `ABSENT_LAYOUT` or `ABSENT_TIMELINE`). A failure of `animation_time` fails the read and `gmark_cssom_computed_failure()` names it. Nothing runs: no animation starts and no event is queued.

**Transitions in a document's styles.** A transition needs the style before the change, so the library does not start one on a read. The layout interface's `transitions` (the running transitions of an element or pseudo-element, a `GMARK_CSS_Transition_Set`, and the time to take their current values at) and `transition_version` (the key of the cached styles, as `timeline_version` is) give `getComputedStyle()` the sets; each running transition has its current value declared at the transition origin, above every other, and what inherits it follows (\ref format_css_transitions "css-transitions.md"). The sets are the caller's, kept in a `GMARK_CSSOM_Transition_Tracker` or in a structure of its own: `gmark_cssom_transition_tracker_flush()` is a style change event for an element and its ancestors, which computes their *after-change styles* (`gmark_cssom_document_after_change_style()`: the style without transitions) and updates their sets against the style of the previous event. A call for an element costs its depth, so a caller with many elements (a subtree, or the whole document) gives them all to one `gmark_cssom_transition_tracker_flush_many()`, in tree order: it is the same event, each element above them is brought up to date once and each style is made from its parent's, so the cost is that of the elements. A layout that gives `transitions` and no `transition_version` keeps no style across reads. The tracker also reports the events: `gmark_cssom_transition_tracker_events()` is one animation frame of every element and pseudo-element it holds at its time (`transitionrun`, `transitionstart`, `transitionend`, `transitioncancel`, each with its element and its `pseudoElement`, in the composite order of Transitions 2 within an element: the element, `::marker`, `::before`, any other pseudo-element, `::after`, a chain after the pseudo-element it starts from; the order of the elements is the order the tracker saw them in, which is not the document's tree order, a thing the library does not see), a frame does not flush, and it is all or nothing. A flush of an element that is not being rendered (`display: none` on it or an ancestor, or a pseudo-element that is not generated) cancels its running transitions, removes its completed ones and forgets its before-change style, so that a transition does not start when it is rendered again; `gmark_cssom_transition_tracker_forget()` cancels those of an element that is no longer in the document, and its `transitioncancel` events are reported by the next frame.

**Cost.** The style of an element is computed from its inheritance parent's, and the document keeps the styles it computed in a cache for the state it computed them in (bounded by `max_cached_styles`, the entry cached first going first, so that the answer never depends on it), so n reads over a chain of depth d cost d + n computes, not d x n (`computed_computes` of the counters). What an element's ancestors decide (that it is connected, that none of them has `display: none`, the highlight pseudo-element styles it inherits from) is found once for each element of the state too, and the Markup element interface keeps the answers of `:lang()`, `:dir()`, `contenteditable`, a disabled `fieldset` and the form of a control in the same way. A document with neither a `tree_version` hook nor a notification (`gmark_cssom_document_tree_changed()` with `computed_trust_tree_changed`) cannot know the tree is unchanged and computes each read again. A declaration writes its resolved values once for a state, from the cached style; a resolved value that is not the computed one (a used `0px`, a `color-mix()` that held `currentcolor`) is that one value computed against the style, with no other property computed again. `gmark_cssom_document_element_released()` drops that element's cache entry and freezes its declarations (a reused address never answers for the old element; called from a callback of a read it takes effect when the outermost read ends, and if that needs memory it could not get, every computed declaration of the document is frozen then); `gmark_cssom_document_set_compute_context()` replaces the context the styles are made with. `gmark_cssom_document_set_viewport()` replaces only the viewport of the context the document makes, for a caller that lays the document out in pages (the viewport units of a paged document are of the page area of its first page), and keeps the registrations of its `@property` and `@function` rules; `gmark_cssom_document_root_style_at_viewport()` gives the root element's style and a context for the page rules, whose own units cannot be of an area they decide. A box the layout changed is something the document cannot see: `gmark_cssom_document_containers_changed()` says so (see below). `:visited` never matches in this library (the matcher answers as the privacy-preserving reading), so the privacy rule of `getComputedStyle()` has nothing to hide. A callback of the caller's tree or layout cannot mutate the document: the attempt is `GMARK_CSS_E_REENTRANT`.

**Container query lengths.** `cqw`, `cqh`, `cqi`, `cqb`, `cqmin` and `cqmax` in a style the document computes are answered in one of two ways, and the library has no size of its own in either. `cqi` and `cqb` are the inline and block axes **of the element whose style reads them** (for a unit in a feature value of `@container`, of the query container, where relative units are computed), as both browsers do; the query container of each is the nearest ancestor that accepts size queries on that physical axis, so an `inline-size` container whose inline axis is the other one is passed over. The axis the caller is asked about (`GMARK_CSS_Container_Axis`) is always physical: width or height.

- If the environment the document computes in has a `container_size` callback (`GMARK_CSSOM_Config::environment`, or the environment of a compute context the caller supplies), **it answers every unit and the document is not consulted**: `GMARK_CSS_OK` with `found` true and the size, or with `found` false for "no eligible query container", which is the small viewport of that axis. Any other status is a search that failed: the computation fails with it, naming `container_size`.
- Otherwise the document finds the query container of each axis (Conditional 5: the nearest ancestor that accepts container size queries on that axis; a pseudo-element's originating element is one, except for `::scroll-marker-group` and `::scroll-button()`) from the styles it computes, and asks the `content_box` callback of its conditions object (`gmark_cssom_document_container_interface()`, then `gmark_css_conditions_new()` and `gmark_cssom_document_set_conditions()`) for that container's size: the call that answers `@container (width > ...)`. A container `content_box` returns `false` for has no principal box (`display: contents`, an inline box, a table row): it accepts no size queries, so the search goes on above it, as Chromium 156 and Firefox 158 do, while an `@container` condition that selects it is unknown. No eligible container is the small viewport. Conditional 5 also says that an ancestor whose box is not an ancestor of the querying element's boxes is not eligible: the library has no box tree, so the caller answers with the optional `box_contains` callback of the container interface, and without one every flat-tree ancestor is taken to contain the element (\ref format_css_conditions "css-conditions.md"). An eligible container and **no `content_box`** (a caller with no layout) is `GMARK_CSS_E_UNSUPPORTED` naming `container.size`, and a color whose channel uses such a unit stays as written.

A style that read a container is cached like any other, so call `gmark_cssom_document_containers_changed()` after a layout changes what the callbacks answer. `gmark_cssom_document_track_container_reads()` and `gmark_cssom_document_container_reads()` say which elements read which container, through `@container`, `style()` and the units (a pseudo-element's reads are lines of its element). A `cq*` unit in the value of a size feature of an `@container` condition is a question about the query container's own container and goes to `content_box`, with or without a `container_size` of the caller's.

**The cached style as an object, and its versions.** `gmark_cssom_document_computed_style()` gives the style the cache holds for an element or one of its pseudo-elements (the style a read of `getComputedStyle()` shows, retained: release it with `gmark_css_computed_free()`), for a consumer that wants the style object and not a declaration. It answers NULL with `GMARK_CSS_OK` for an element that is not rendered and for a `pseudo` that is not a pseudo-element selector, as `gmark_cssom_document_after_change_style()` does, and has its statuses. Its cost is the cost of a read: O(1) amortised for an element in a parent-first walk of the tree (each style is computed once from its parent's, which the walk has just cached), and the depth of the element for the first read of an element nothing above it was read for (the read walks up to the first cached ancestor and computes down). The style of a highlight pseudo-element is kept with the element's and costs one cascade for each element of such a walk. **The cache is bounded** (`max_cached_styles`, default 65,536, the entry cached first going first): the answer never depends on it, the cost does. Once a style has been dropped the document also keeps those of the element read last and of its ancestors, so a walk in tree order computes each element once however large the tree is; other orders compute dropped styles again, so size the bound to the tree where the order is another. The cache is dropped whole when the document, the tree or the compute context moves.

**A style under parents the caller names.** `gmark_cssom_document_computed_style_with_parents(document, element, pseudo, pseudo_length, parent, first_line_parent, &style)` computes the style of an element or pseudo-element with the same cascade, but inheriting from styles the caller names, for the boxes whose parent is a matter of layout. CSS Pseudo-Elements 4 has the fragment of a child on a first formatted line inherit the standard inherited properties, except `writing-mode`, `direction` and `text-orientation`, from the `::first-line` pseudo-element, and everything else (custom properties and non-inherited properties included) from its non-pseudo parent: `first_line_parent` is the former and `parent` the latter (NULL: the parent the cascade gives it). The element's own declarations are then computed as usual, so `em`, `lh`, percentages, `bolder` and `larger`, `currentcolor` and `inherit` are those of the box on that line. For the fragment of a descendant on a first line, pass the first-line style of the box above it. A `::first-letter` inside an inline box takes that box's style as `parent` and, on a line a `::first-line` applies to, that box's style on the line as `first_line_parent`.

**The inherited properties of one style over another.** `gmark_css_computed_with_inherited(style, inherited, &out)` makes a style whose inherited properties, but for
`writing-mode`, `direction` and `text-orientation`, are those of `inherited`, and everything else `style`'s, custom properties included. Both are computed already and nothing is
resolved again, so a width that `style` gave in `em` stays what it was at `style`'s own font size. An atomic inline on a first formatted line is what it is for: CSS Pseudo 4
has it inherit from the `::first-line`, and both Chrome and Firefox leave its widths, padding and margins as they are off the line.

**Where several apply.** The `::first-line` pseudo-elements of a block `B` and of its ancestors are nested in the order of their elements, all of them *inside* `B` (the Standard's example is `<P><DIV::first-line><P::first-line>`): `B`'s style, then the outermost ancestor's `::first-line`, and so on, with `B`'s own innermost. So each is computed with `parent` = the style of `B`, outermost first, each the `first_line_parent` of the next; the last is the root inline box on the line. An ancestor's `::first-line` therefore wins over what `B` and the elements between declare for themselves, and `B`'s own `::first-line` wins over it. Several `::first-letter` pseudo-elements nest the same way around the text: the outermost takes the box the text is in as above, and each further one takes the one before as `parent` and no `first_line_parent`. Chromium renders the one-ancestor cases this way when the inner block has no `::first-line` rule of its own, and drops the ancestor's when it has one; Firefox applies no ancestor's. `css_cssom_computed.h` has the calls.

 The style is not cached, is not what `getComputedStyle()` shows, starts no transition (the element's running animations and transitions do apply) and has no version of its own: compute it again when `gmark_cssom_document_computed_style_document_version()` moves, with parents read after the move (a parent of a replaced compute context is `GMARK_CSS_E_INVALID`). A highlight pseudo-element is `GMARK_CSS_E_INVALID`; with both parents NULL the call is `gmark_cssom_document_computed_style()`.

**A pseudo-element in a state.** `gmark_cssom_document_computed_style_in_state(document, element, pseudo, pseudo_length, state, &style)` is the style the pseudo-element would have if it
were also in the `GMARK_CSS_STATE_*` bits `state`. `pseudo_state` is asked with the selector alone, so it cannot answer for one box of several that one selector stands for: the
`::column::scroll-marker`s of a multi-column container, one of which is `:target-current`. A layout asks for each of those with its own state. The style is made at each call and not kept.

A layout's scroll state reaches the styles through the element interface's `state` and `pseudo_state` (`:target-current`, `:target-before`, `:target-after`, and `:enabled` and `:disabled` of
`::scroll-button()`); when the answers change, `gmark_cssom_document_containers_changed()` drops the styles that read them.

**The boxes of an element with `continue: fragments`, and what is in them.** `gmark_cssom_document_computed_style_in_fragments(document, element, pseudo, pseudo_length, places, place_count, parent,
first_line_parent, &style)` is the same function with the fragment boxes the styled part lives in (CSS Overflow 5, "Fragment overflow"). A layout makes the `n`th box from the style of
`::nth-fragment(n)`: the element's own cascade, `style` attribute, hints, animations and transitions included, with the declarations of the `::nth-fragment()` rules over all of it, and inheriting
from what the *element* inherits from, since the box is the element and not something in it. `content` and `flow-into` stay the element's; `display` gives the box its outer type or `none`, and the
inner type stays the element's. What is in the box is computed with `parent` the box's style and `places` naming the box, for rules such as `.a::nth-fragment(1) :link`. `getComputedStyle(element,
"::nth-fragment(2)")` is the style of the box. `gmark_css_rule_index_fragments_alike(index, one, other)` says whether those rules are the same ones for the contents of two boxes, or, with 0 for
`other`, whether none is for the contents of the first, so that a layout makes the styles of contents once for the boxes that are alike.

**A style from declarations of the caller's.** `gmark_cssom_document_block_style(document, element, block, parent, &style)` computes the declarations of a block, and no others, for a box inside one that has the style `parent` (NULL: the element's own style). It is `gmark_css_compute_style()` in the document's compute context, with the document's answers to `cqw`, `cqh`, `cqi`, `cqb`, `cqmin` and `cqmax` as a declaration of `element` gets them; `gmark_css_compute_style()` alone has no document to ask and gives `GMARK_CSS_E_UNSUPPORTED` for them. It is what reads a length that is written in no declaration, such as a MathML attribute: parse the text for a property of the grammar wanted that is not inherited (`offset-distance` for `<length-percentage>`), add it to a block, and read that property of the result. The candidates for the query container are the ancestors of `element`, and the dependency report has the read as a line of it. Nothing of the result is cached: it stands while `gmark_cssom_document_computed_style_document_version()`, the block and the values of `parent` do.

**A style with a position option applied.** `gmark_cssom_document_position_option_style(document, element, pseudo, pseudo_length, index, containing_flow, &style)` computes what an absolutely positioned box's style would be with the `index`th entry of its `position-try-fallbacks` (`gmark_css_computed_position_option_count()` entries) applied, which a layout needs while it chooses among them (CSS Anchor Positioning 1, "Applying Position Fallback"). The entry's `@position-try` rule is looked up in the tree scope of the `position-try-fallbacks` declaration and applied in the position fallback origin; a try tactic (`flip-block`, `flip-inline` and `flip-start` in the directions of the containing block's flow, `flip-x`, `flip-y`) moves the accepted properties between sides and axes and turns what their values say about direction (`anchor()` sides and percentages, `anchor-size()` keywords, self-alignment, `position-area`, the direction in an `env()` name); a `position-area` entry is that declaration. An `!important` declaration neither moves nor is replaced, and animations and transitions still win. A name with no rule is no option (`GMARK_CSS_OK` and NULL). The result is not cached and does not replace the element's style. `GMARK_CSS_Style_Options::position_option` is the same for a caller of `gmark_css_style_compute()`.

**The option a layout settled on.** `gmark_cssom_document_set_position_option(document, element, pseudo, pseudo_length, index, containing_flow)` makes that option part of the element's computed style, as the draft has it ("they affect computed values (and can trigger transitions/etc)"): `getComputedStyle()`, `gmark_cssom_document_computed_style()`, what descendants inherit and the after-change style of the transitions all have it from then on, and `gmark_cssom_document_position_option_style()` still makes every candidate from the base style (`GMARK_CSS_POSITION_OPTION_NONE` asks it for the base style itself, and takes a record back). The draft records the *last successful position option* "at the time that ResizeObserver events are determined and delivered", so that is when to call it. Recording what is recorded already changes nothing; a change is a change of the document's styles, as `containers_changed` is.

What is recorded is the entry of `position-try-fallbacks` as it is at that moment. It is applied while the entry at that place still says the same, its rule exists and the box is absolutely positioned, to the style as it is then; no other entry is ever applied in its place. `gmark_cssom_document_position_option(..., &index, &changed)` gives the record back, and says whether a *fallback-sensitive change* has happened since it was made: in the base style (without animations and transitions) a change of `position`, of a longhand of `position-try`, of an accepted `@position-try` property, of a `@position-try` rule it names, or the loss of the box. The draft has the record removed then and the fallback styles determined again, which is the layout's to do, as is watching the containing block. The record stays when the style cache is dropped and goes when the element is released.

Two versions let a consumer find what to look at again without comparing styles. `gmark_cssom_document_computed_style_document_version()` is a number that changes exactly when the state the cache is valid for does (the document's generation, the tree's version, the epoch of `tree_changed` calls and that of `containers_changed` calls, the compute context, the animation timeline's version), and only then: reading styles, and the after-change style (which drops the cache while nothing a style is made from has moved), do not move it. A document that cannot know when its tree changes gets a new number at every call. `gmark_cssom_document_computed_style_version()` is the version of one element's or pseudo-element's style **value**, and of which assumed font metrics the value rests on (\ref format_css_computed "css-computed.md"): it changes if and only if one of them changes, so an invalidation that leaves the element's style as it was (a sibling changed, the cache was rebuilt, the style was evicted and computed again) keeps it, and a change to the element or to what it inherits moves it. Each pseudo-element has its own. The value is what `gmark_css_computed_dump()` writes (every computed value and custom property, not where it came from) with the marks of assumed metrics, and the version stands for a hash of it, kept for each element and pseudo-element a version was asked for (32 bytes, until its element handle or the document is released) and compared at the first call after anything a style is made from may have moved (a later call in the same state gives the version found, without making the style or hashing it; `computed_version_hashes` of the counters counts the comparisons), rather than a copy of the style: the cache can evict a style without the version forgetting it, which is what makes the version stable across an eviction followed by an identical recompute. Nothing is hashed anew for every element that has it: each value object keeps a digest of its text once a version has asked for one (`computed_version_values` counts them), each name and value of a custom property likewise, and the parts of the map of custom properties that styles share keep a digest too (`computed_version_digests`). A style's hash is made from those, so a call costs a few steps for each property of the registry and the hashing of what the element itself declares, not of what it inherits. Versions are never reused in a document, so a version seen once is never the version of another value later, even for a reused element handle. Version 0 means there is no style (the element is not rendered, or `pseudo` is not a pseudo-element); an element rendered again has a new version, even with the style it had before.

**What an equal version proves.** A caller keeps what it made of a style (a layout) while the version stands, so two styles with one hash would show an old picture. The author of a page chooses the styles, so the bound has to hold against choice:

- The digest of a value is a SHA-256 of its text, cut to eight numbers below 2^31 - 1, that is 248 bits: two texts with one digest cost some 2^124 steps to find.
- A style's digests, in the order of the property names, are the coefficients of a polynomial, and its hash is made from the values of that polynomial at eight points modulo 2^31 - 1. The points are drawn from the system's generator once in a process and never given out, nor is anything made from them: a version is a count. Two different sequences of n digests agree at all eight for a share of the points below (n / 2^31)^8, which is under 2^-170 for the registry's properties and under 2^-128 for 32,000 custom properties. Since that is a share of the points and not of the styles, choosing the styles does not help.
- A sum with weights that are known, or with none, would not do at this width: with hundreds of positions and a free choice for each, a generalized birthday search finds two styles with one 256-bit sum in far fewer than 2^128 steps, and only a sum of some thousands of bits would resist it.
- The digests in order through one SHA-256 would need no such argument. It is 19 KB for each style, and not much faster than writing the style out: a first layout of 100 paragraphs took 0.85 thousand million instructions with it, 0.92 with the text and 0.53 with the polynomial, and of a table of 500 cells 1.87, 2.09 and 0.93.

The digest is part of the value object and costs it 40 bytes, digested or not (a value object is 208 bytes with it, before its text). At most 2,860 are alive on that page of paragraphs and 7,975 on that table: 0.11 MB of 59 MB and 0.32 MB of 122 MB.

A layout asks every element for its `::before`, `::after`, `::first-line` and `::first-letter`, and most have none. `gmark_cssom_document_pseudo_element_declared()` says whether anything gives a pseudo-element a value of its own: a declaration of a matching rule of any origin and tree (`:host`, `::slotted()`, `::part()`, `@scope`, nested rules, the conditional rules that hold), the effect of a script animation, or a transition the layout interface gives. Where nothing does, the pseudo-element's style is what it inherits and the initial values, so a `::before` or `::after` makes no box (its `content` is `normal`) and a `::first-line` or `::first-letter` changes nothing, and the caller needs neither the style nor its version. The question walks the same rules as the style and reports the same container reads, but stops at the first rule that declares something; for these four the answer is kept until anything a style is made from may have moved (`computed_pseudo_probes` of the counters counts the walks). It does not say that a value differs: a rule that declares the initial value, or only properties that do not apply to the pseudo-element, counts.

```c
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* The layout of this page is a table of one entry: the used width of the element is 49.5px. A real consumer answers for the box it laid out. */
static GMARK_CSS_Status used_width(void * user, const void * element, const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Property_Id property, bool * applies,
    GMARK_CSS_Value_Set ** out) {
  (void)element;
  (void)pseudo;
  GMARK_CSS_Property_Value value;
  memset(&value, 0, sizeof value);
  *applies = false;
  GMARK_CSS_Property_Info info;
  GMARK_CSS_Registry * registry = (GMARK_CSS_Registry *)user;
  if (!gmark_css_registry_property_info(registry, property, &info) || strcmp(info.name, "width") != 0) {
    return GMARK_CSS_OK;   /* does not apply: the resolved value is the computed value */
  }
  if (gmark_css_parse_property_text(registry, "width", 5, "49.5px", 6, NULL, &value) != GMARK_CSS_OK || !value.set) {
    return GMARK_CSS_E_INTERNAL;
  }
  *out = value.set;   /* the document takes the set */
  *applies = true;
  return GMARK_CSS_OK;
}

static void show(GMARK_CSSOM_Decl * style, const char * property) {
  char * value = NULL;
  size_t length = 0;
  gmark_cssom_decl_get_property_value(style, property, strlen(property), &value, &length);
  GMARK_CSSOM_Origin origin = GMARK_CSSOM_ORIGIN_COMPUTED;
  bool found = false;
  gmark_cssom_computed_origin(style, property, strlen(property), &origin, &found);
  printf("%s: %s (%s)\n", property, value, origin == GMARK_CSSOM_ORIGIN_USED ? "used" : origin == GMARK_CSSOM_ORIGIN_ABSENT_LAYOUT ? "no layout" : "computed");
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(gmark_cssom_decl_document(style)), value);
}

/* getComputedStyle(): a live, read-only declaration of resolved values. A color is its used value (a keyword is its sRGB color, `currentcolor` the element's color), a size is
   the used value when the layout gives one and the computed value when it does not, and the declaration reads again when the document or the tree moved. */
static void cssom_computed(void) {
  const char * html = "<!DOCTYPE html><html><head><style>p { color: red; width: 50px; border-top-style: solid } .b { color: blue }</style></head><body><p id=\"a\">x</p></body></html>";
  GMARK_Tree_Document * markup = NULL;
  GMARK_HTML_Result result;
  memset(&result, 0, sizeof result);
  gmark_html_parse(html, strlen(html), NULL, &markup, &result);
  gmark_html_result_free(&result);
  GMARK_CSS_Markup_Adapter * adapter = NULL;
  gmark_css_markup_adapter_new(markup, NULL, &adapter);
  GMARK_CSS_Selector_Match_Options match = gmark_css_markup_match_options(adapter);

  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Layout_Interface layout;
  memset(&layout, 0, sizeof layout);
  layout.size = sizeof layout;
  layout.user = registry;
  layout.used_value = used_width;
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  config.element_interface = gmark_css_markup_interface(adapter);
  config.match_options = &match;
  config.tree_version = gmark_cssom_markup_tree_version;
  config.tree_version_user = markup;
  config.layout = &layout;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);
  GMARK_CSSOM_Markup_Binding * binding = NULL;
  gmark_cssom_markup_binding_new(document, gmark_cssom_document_scope(document), markup, NULL, &binding);
  gmark_cssom_markup_sync(binding, NULL);

  GMARK_Tree_Node * root = gmark_tree_document_root(markup);
  GMARK_Tree_Node * p = gmark_tree_node_next_in_order(root, root, false);
  while (p && !gmark_tree_element_is(p, GMARK_TREE_NS_HTML, "p")) {
    p = gmark_tree_node_next_in_order(root, p, false);
  }
  GMARK_CSSOM_Decl * style = NULL;
  gmark_cssom_computed_style(document, gmark_css_markup_handle(p), NULL, 0, &style);
  show(style, "color");
  show(style, "border-top-color");
  show(style, "width");
  show(style, "margin-top");

  /* the same object, after the tree changed */
  gmark_tree_element_set_attribute(p, NULL, NULL, "class", "b", 1);
  show(style, "color");

  char * text = NULL;
  size_t length = 0;
  gmark_cssom_decl_css_text(style, &text, &length);
  printf("cssText: \"%s\"\n", text);
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), text);
  GMARK_CSSOM_Outcome outcome;
  printf("setProperty: %s\n", gmark_cssom_exception_name(gmark_cssom_decl_set_property(style, "color", 5, "green", 5, "", 0, &outcome)));

  gmark_cssom_decl_release(style);
  gmark_cssom_markup_binding_free(binding);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
  gmark_css_markup_adapter_free(adapter);
  gmark_tree_document_free(markup);
}
```

prints

```
color: rgb(255, 0, 0) (computed)
border-top-color: rgb(255, 0, 0) (used)
width: 49.5px (used)
margin-top: 0px (computed)
color: rgb(0, 0, 255) (computed)
cssText: ""
setProperty: NoModificationAllowedError
```

## The shape a url() refers to

`offset-path: url(#p)` computes to the `url()` as written; what a layout moves a box along is the geometry of the element it names. `gmark_cssom_document_svg_shape()`
(`css/css_svg_shape.h`) takes the element whose style holds the url, the url's string and the size of the reference viewport, and answers with the element the fragment names (in the
element's own tree), whether it is a shape element, and its **equivalent path** (SVG 2, "Basic Shapes") as path data: `d` up to the first error in it for a `path`; moves, lines and
clockwise arcs made from the computed geometry properties for `rect`, `circle` and `ellipse`; and from the attributes for `line`, `polyline` and `polygon`. A url that names no shape
answers `M 0 0`, as Motion Path 1 has it ("this behaves as path("m 0 0")").

- **Cost.** The `id`s of a tree are listed at the first reference into it and kept until the tree changes (a document that is not told of changes of the tree keeps nothing and walks the
  tree for each), so a reference from each of many elements costs the tree once.
- **Coordinates.** The path is in the shape element's user space, which for `offset-path` is the `<coord-box>`'s: its top left corner is the origin and a unit is a CSS px before
  `zoom`, as for the data of `path()`. No transform applies to it, neither the element's `transform`, its ancestors', nor a `viewBox` (Chromium 156 and Firefox 158 agree).
- **Percentages** are of the viewport given, which is the coordinate box (CSS Motion Path 1: "The <coord-box> defines the viewport and user coordinate system for the shape element").
  Chromium 156 answers 0 for them and Firefox 158 resolves them against the `svg` element's viewport.
- **Shapes that are not rendered** (`display: none`, in `defs`) have a path like any other, as the text says of a shape element. Both browsers answer `path("m 0 0")` for a shape under
  `display: none`, and a path for one in `defs`.
- **Cost.** Each call walks the tree to find the id; nothing is cached. The answer holds for as long as
  `gmark_cssom_document_computed_style_document_version()` stands, for the same arguments.

## Utilities

`gmark_cssom_escape()` is `CSS.escape()`: CSSOM's "serialize an identifier" of well-formed UTF-8 (or WTF-8, where a lone surrogate is one code point). The empty text is the empty text, a NUL is U+FFFD, and the result always reads back as the text. A character from U+0080 up is written as it is only where it is a non-ASCII ident code point of CSS Syntax; otherwise it is escaped, which is what the served text says and what the browsers do not do for every such character.

## Determinism

Every operation is a function of the sequence of calls, the registry and the callbacks' answers: no clock, no locale, no hardware, no address-derived value (ids, orders, dumps), no global state and no allocation outside the supplied allocator. `gmark_cssom_decl_dump()` writes a declaration in a canonical, versioned text (`cssom-decl 1`), the same bytes on every host, and `gmark_cssom_decl_hash()` its SHA-256.
