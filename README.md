# Ghoti.io Markup

The document model, in C: CSS with its object model and Typed OM, HTML, XML,
the tree HTML and XML both build, the Web Animations model, and the Encoding
Standard that decodes and encodes their bytes. The parsers and engines have
stated limits, and what a call allocates for the caller goes through the
allocator it was given.

## Modules

- **CSS** (`<ghoti.io/markup/css.h>`). CSS Syntax Level 3 from bytes or text;
  the values and units of Values 4 and 5 with the Value Definition Syntax; the
  property registry generated from the W3C's `webref` data; selectors and their
  matching; style sheets with layers, `@scope`, nesting and the conditional
  rules; the cascade, computed values and the style of an element; custom
  properties, `@property`, custom functions and mixins; transitions and
  animations; the CSS Object Model and the Typed OM. Each draft is pinned.
- **HTML** (`<ghoti.io/markup/html.h>`). The WHATWG HTML Standard's parsing -
  encoding sniffing, tokenization, tree construction, fragments, incremental
  input - its serializer, and a sanitizer.
- **XML** (`<ghoti.io/markup/xml.h>`). XML 1.0 (Fifth Edition) and 1.1 with
  Namespaces, a tree parser and an event parser, DTDs (off by default; read
  through a resolver the caller allows), validation and a writer.
- **Tree** (`<ghoti.io/markup/tree.h>`). The document model HTML and XML share:
  nodes, attributes and namespaces, the DOM Standard's validity checks,
  escaping, and selector queries.
- **Animation** (`<ghoti.io/markup/animation.h>`). Web Animations as a model
  with an explicit clock: timing, the Animation state machine, keyframe effects,
  scroll and view timelines, and the CSS animations and transitions of an
  element.
- **Encoding** (`<ghoti.io/markup/encoding.h>`). The WHATWG Encoding Standard:
  every encoding it names, decoding and encoding, streaming, the error modes.

`documentation/formats/formats.md` lists, per module, the specification and
version implemented and the page that says where the module stops.

## Example

```c
#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const char * text = "<!DOCTYPE html><title>Hi</title><p class=a>one<p>two</b>";
  GMARK_Tree_Document * doc = NULL;
  GMARK_HTML_Result result;

  if (gmark_html_parse(text, strlen(text), NULL, &doc, &result) != GMARK_HTML_OK) {
    fprintf(stderr, "not parsed: %s\n", result.message);
    gmark_html_result_free(&result);
    return 1;
  }
  printf("%zu parse errors, read as %s\n",
      gmark_html_result_error_count(&result), result.encoding);

  /* The title is the text of the first element of that name. */
  const GMARK_Tree_Node * root = gmark_tree_document_root(doc);
  for (const GMARK_Tree_Node * n = gmark_tree_node_next_in_order(root, root, false); n;
       n = gmark_tree_node_next_in_order(root, n, false)) {
    if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT
        && gmark_tree_element_is(n, GMARK_TREE_NS_HTML, "title")) {
      char * title = NULL;
      if (gmark_tree_node_text_content(n, NULL, &title, NULL) == GMARK_TREE_OK) {
        printf("title: %s\n", title);
        gmark_tree_string_free(NULL, title);
      }
      break;
    }
  }

  gmark_html_result_free(&result);   /* the result and the document are separate */
  gmark_tree_document_free(doc);
  return 0;
}
```

The same program is `tests/doc-snippets/html/quick-start.c`, which the tests
compile and run, so the example cannot drift from the library.

## Compile and link

Once the library is installed, pkg-config carries the include path, the
library and its dependencies:

```bash
cc -o show show.c $(pkg-config --cflags --libs ghoti.io-markup-0)
```

The module name ends in the major version, `-0` for this release, so two
majors can be installed side by side.

## Building the library

The library is C17; its tests are C++20 and use GoogleTest. Its dependencies
are found through pkg-config and in no other way, and a dependency pkg-config
cannot find is a hard error naming the fix:

- [cutil](https://github.com/Ghoti-io/cutil) - the allocator, the file module,
  the atomics and the mutex.
- [unicode](https://github.com/Ghoti-io/unicode) - case folding and character
  properties for CSS.
- [security](https://github.com/Ghoti-io/security) - SHA-256, for the
  fingerprint of an external DTD snapshot and the digests of the CSS dumps.
- [math](https://github.com/Ghoti-io/math) - CSS numbers, read and written
  without the host's locale or rounding mode, and the color, unit and
  animation arithmetic, the same bits on every target.

The tests also need [text](https://github.com/Ghoti-io/text), whose JSON and
CSV readers some of them use to read the standards' own data. The library does
not link it, and `make` and `make install` build without it.

```bash
make PREFIX=/path/to/prefix
make test PREFIX=/path/to/prefix
make install PREFIX=/path/to/prefix
```

`PREFIX` is where the dependencies are looked up and where `install` puts the
library. `make test` runs every test program and the gates that need no network
and no container (`TEST_GATES` in the Makefile names them); several of the gates
read pinned third-party data that a clone does not carry, and fail, naming the
script that fetches it, until `tools/*/fetch.sh` has run. `make help` lists the
other targets. The ones that reach outside this repository:

| Target | What it does |
| --- | --- |
| `make conformance-all` | XML, the HTML tokenizer, tree builder, encoding choice and serializer, and CSS Syntax against their pinned suites |
| `make conformance-xml` | XML against the W3C XML Conformance Test Suite |
| `make check-xml-oracle` | The XML parser against libxml2 and expat, every disagreement listed, and the gate shown to fail |
| `make conformance-html-tree` | The HTML tree builder, and the public HTML API over it, against the web-platform-tests tree-construction vectors |
| `make conformance-html-serializer` | The HTML serializer against html5lib-tests' serializer vectors and the round trip of the tree-construction vectors |
| `make check-html-oracle` | The XHTML write mode, the HTML tokenizer and the HTML tree builder against html5lib and parse5 |
| `make check-html-quadratic` | The quadratic-nesting suite: the work counters of every listed shape held to a ratio bound at n, 4n and 16n |
| `make conformance-css-syntax` | CSS Syntax against the pinned css-parsing-tests and the WPT `css/css-syntax` tables |
| `make conformance-css-values`, `-property`, `-variables`, `-mixins`, `-computed`, `-selectors`, `-selector-queries`, `-conditions`, `-atrules`, `-cssom` | The CSS layers against the pinned web-platform-tests pages, every failure listed with its reason, each gate shown to fail |
| `make check-css-oracle` | CSS Syntax against tinycss2, cssparser and csstree in pinned containers |
| `make check-css-property-oracle`, `check-css-style-oracle`, `check-css-forced-oracle` (forced colors mode, Chromium only), `check-css-sheet-oracle`, `check-css-cssom-oracle` | The CSS layers against Chromium and Firefox in a pinned container |
| `make check-encoding-oracle` | The Encoding module against the standard's own `encoding/` suite and against Node's and CPython's codecs |
| `make check-css-script-plants`, `check-html-quadratic-plants`, `check-*-fuzz-plants` | Defects planted in a copy of the library, each shown to fail the gate meant to see it |
| `make fuzz` | Build and run every fuzzer for `FUZZ_TIME` seconds |
| `make docs` | The Doxygen manual, into `./docs` |

Some of the CSS gates take hours (`conformance-css-cssom` and
`check-css-script-plants` above all); the Makefile says what each costs.

## The API

Everything is prefixed `gmark_` / `GMARK_`, and each module's functions carry
its name: `gmark_css_*`, `gmark_cssom_*`, `gmark_typed_*`, `gmark_html_*`,
`gmark_xml_*`, `gmark_tree_*`, `gmark_anim_*`, `gmark_encoding_*`. Each module
has an umbrella header, and `<ghoti.io/markup/markup.h>` includes them all.

**Allocation.** Pass a `GMARK_Allocator` (cutil's `GCU_Allocator` under this
library's name) or `NULL` for the default. What a call allocates for the caller
goes through the allocator it was given and is released by the matching
`_free`.

**Limits.** Every parser and every engine caps what it counts - nesting, sizes,
the work a document can make it do - with a default, and a limit that is met is
an error that says which, never a truncation.

**Threads.** A library object is used from one thread at a time unless its
header says otherwise. The headers that say otherwise (a parsed style sheet,
the property registry, a sheet's snapshot) say exactly what may be shared, and the
`*_threads` test programs hold them to it under ThreadSanitizer
(`make test-tsan`, which needs a cutil built with ThreadSanitizer, and
`make check-tsan-plants`, which shows the gate report a race planted in the
library).

`GMARK_Result` and `gmark_result_string()` are the suite's shared result
vocabulary; each module returns its own status type, which its header
documents.

## Documentation

The manual is `make docs`. `documentation/formats/` holds a page per module,
the authority for what a given input does; the headers document every call.

## Status

Version 0.0.0, before the suite's first release, so nothing here is a stable
interface yet. Linux is the platform it is built and tested on; the Windows
sources are compiled by a cross build (`make check-windows-cross`) and the
macOS branch of the Makefile has not been run.

## License

LGPL-3.0-only. See [COPYING.LESSER](COPYING.LESSER) and [COPYING](COPYING).
