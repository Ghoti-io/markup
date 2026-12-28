# Ghoti.io Markup

Read, query, change and write HTML and XML from C, and work out what CSS says
about them. Markup parses HTML the way browsers do, builds a tree you can search
with CSS selectors, and computes the style of each element. It can also clean
up HTML that came from a stranger.

It does not draw anything or run scripts. For drawing pages, see
[Ghoti.io Layout](https://github.com/Ghoti-io/layout).

It is written in C17, works from C++, and is part of the
[Ghoti.io suite](https://github.com/Ghoti-io/suite). For JSON, CSV, YAML, TOML
and INI, see [Ghoti.io Text](https://github.com/Ghoti-io/text).

**Contents:** [A first look](#a-first-look) · [Get it](#get-it) · [What's in the box](#whats-in-the-box) · [More examples](#more-examples) · [Good to know](#good-to-know) · [Learn more](#learn-more) · [Platforms](#platforms-and-status) · [Working on Markup](#working-on-markup)

## A first look

This program, `links.c`, prints where every link in a page goes:

```c
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const char * page = "<!DOCTYPE html><title>Links</title>"
                      "<p>See <a href='/docs'>the docs</a>"
                      "<p>or <a href='https://example.com/'>the site</a>.";

  GMARK_Tree_Document * doc = NULL;
  GMARK_HTML_Status status =
      gmark_html_parse(page, strlen(page), NULL, &doc, NULL);
  if (status != GMARK_HTML_OK) {
    fprintf(stderr, "not parsed: %s\n", gmark_html_status_string(status));
    return 1;
  }

  // Selectors are given with their length: "a[href]" is 7 bytes.
  GMARK_Tree_Node ** links = NULL;
  size_t count = 0;
  if (gmark_tree_query_selector_all(gmark_tree_document_root(doc), "a[href]", 7,
          NULL, &links, &count, NULL) == GMARK_TREE_OK) {
    for (size_t i = 0; i < count; i++) {
      GMARK_Tree_Attribute href;
      if (gmark_tree_element_get_attribute(links[i], NULL, "href", &href)) {
        printf("%.*s\n", (int)href.value_length, href.value);
      }
    }
    gmark_tree_query_free(NULL, links);
  }

  gmark_tree_document_free(doc);
  return 0;
}
```

It prints:

```
/docs
https://example.com/
```

## Get it

Markup comes with the Ghoti.io suite. Follow the
[suite's instructions](https://github.com/Ghoti-io/suite) to build and install
the libraries, then compile your program with:

```bash
cc -o links links.c $(pkg-config --cflags --libs ghoti.io-markup-0)
```

The suite's "Use a library in your program" section covers the setup this
command needs.

## What's in the box

| Part | Header | What it does |
| --- | --- | --- |
| HTML | [`html.h`](include/ghoti.io/markup/html.h) | Reads whole pages, fragments (like `innerHTML`) and input that arrives in pieces. Writes HTML, and cleans untrusted HTML. |
| XML | [`xml.h`](include/ghoti.io/markup/xml.h) | Reads XML 1.0 and 1.1 with namespaces, as a tree or as a stream of events. Writes XML and XHTML. DTDs are an option. |
| Tree | [`tree.h`](include/ghoti.io/markup/tree.h) | The document that HTML and XML both produce: walk it, search it, change it, or build one yourself. |
| CSS | [`css.h`](include/ghoti.io/markup/css.h) | Reads style sheets, matches selectors, runs the cascade, and computes styles. Includes the CSS Object Model that scripts use. |
| Animation | [`animation.h`](include/ghoti.io/markup/animation.h) | Web Animations, CSS animations and transitions. You supply the clock. |
| Encoding | [`encoding.h`](include/ghoti.io/markup/encoding.h) | Converts text between UTF-8 and the encodings used on the web, such as Shift_JIS and windows-1252. |

Or include [`markup.h`](include/ghoti.io/markup/markup.h) for all of them.

### Common tasks

| I want to... | Start with |
| --- | --- |
| Read an HTML file | `gmark_html_parse_file()` |
| Read HTML that arrives in pieces | `gmark_html_parser_new()` |
| Make untrusted HTML safe to put in a page | `gmark_html_sanitize_buffer()` |
| Turn a tree back into HTML | `gmark_html_serialize_buffer()` |
| Read an XML file into a tree | `gmark_xml_parse_file()` |
| Read XML without building a tree | `gmark_xml_stream_new()` (it calls you) or `gmark_xml_reader_new()` (you call it) |
| Save a tree as XML | `gmark_xml_write_file()` |
| Find elements with a CSS selector | `gmark_tree_query_selector()`, `gmark_tree_query_selector_all()` |
| Read the text inside an element | `gmark_tree_node_text_content()` |
| Look up an element's computed style | `gmark_cssom_computed_style()` |
| Decode text in an old encoding | `gmark_encoding_for_label()`, then `gmark_encoding_decode_buffer()` |

## More examples

### Clean up untrusted HTML

```c
#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const char * comment = "<p onclick='steal()'>Hello <b>there</b>"
                         "<script>steal()</script>"
                         "<a href='javascript:steal()'>click me</a>";

  char * safe = NULL;
  size_t length = 0;
  GMARK_HTML_Status status = gmark_html_sanitize_buffer(
      comment, strlen(comment), NULL, &safe, &length, NULL);
  if (status != GMARK_HTML_OK) {
    fprintf(stderr, "not cleaned: %s\n", gmark_html_status_string(status));
    return 1;
  }

  printf("%.*s\n", (int)length, safe);
  gmark_html_sanitize_buffer_free(safe);
  return 0;
}
```

It prints:

```html
<p>Hello <b>there</b><a>click me</a></p>
```

The result is meant for one place only: the body of an HTML page. It is not
meant for use inside an attribute, a script or a style sheet. The
[HTML guide](documentation/formats/html.md) lists what is kept.

### Read an XML file

Given this `books.xml`:

```xml
<library>
  <book id="b1"><title>Dune</title></book>
  <book id="b2"><title>Emma</title></book>
</library>
```

```c
#include <ghoti.io/markup/tree.h>
#include <ghoti.io/markup/xml.h>
#include <stdio.h>

static bool print_title(void * user, const GMARK_Tree_Node * title) {
  (void)user;
  char * text = NULL;
  if (gmark_tree_node_text_content(title, NULL, &text, NULL)
      == GMARK_TREE_OK) {
    printf("%s\n", text);
    gmark_tree_string_free(NULL, text);
  }
  return true;  // Keep going.
}

int main(void) {
  GMARK_Tree_Document * doc = NULL;
  GMARK_XML_Error err = {0};
  if (gmark_xml_parse_file("books.xml", NULL, &doc, &err) != GMARK_XML_OK) {
    fprintf(stderr, "books.xml:%zu:%zu: %s\n", err.line, err.column,
        err.message);
    return 1;
  }

  gmark_tree_query_selector_each(gmark_tree_document_root(doc), "book > title",
      12, NULL, print_title, NULL, NULL);

  gmark_tree_document_free(doc);
  return 0;
}
```

It prints `Dune` and `Emma`.

Each guide under [Learn more](#learn-more) has further programs, and
[`examples/`](examples/README.md) has a longer one for XML with a DTD.

## Good to know

- **HTML never has a syntax error.** Like a browser, the parser makes a tree out
  of anything. The mistakes it noticed are listed in the `GMARK_HTML_Result`, if
  you pass one. XML is the opposite: one mistake and there is no tree.
- **Start a result at zero, and free it.** Set a `GMARK_HTML_Result` to
  zero before its first use and call `gmark_html_result_free()` before using it
  again. It is separate from the document, which you free on its own.
- **The document owns its nodes.** Nodes and attribute values are valid until you
  change or free the document. Strings you are handed to keep, such as text
  content, have their own free function.
- **Parsing does not make HTML safe.** Only the sanitizer does that, and changing
  its result means cleaning it again.
- **Everything has a limit.** `NULL` options, or a zero in a field, mean the
  defaults: 64 MiB of input, and 512 open elements for HTML or 256 levels for XML.
  Going over is an error, never a cut-off document.
- **Nothing is fetched.** The library does not load linked style sheets, images
  or scripts. XML ignores DTDs unless you turn them on, and reads external
  ones only through a function you supply.
- **Threads.** Use a document from one thread at a time. Separate documents can
  be used in parallel. A compiled style sheet and a CSS property registry can be shared.

## Learn more

| Part | Guide |
| --- | --- |
| HTML | [HTML](documentation/formats/html.md) |
| XML | [XML](documentation/formats/xml.md) |
| Tree | [Tree](documentation/formats/tree.md) |
| CSS | [Syntax](documentation/formats/css.md), [selectors](documentation/formats/css-selectors.md), [style sheets](documentation/formats/css-sheets.md), [the cascade](documentation/formats/css-cascade.md), [computed style](documentation/formats/css-style.md), [the object model](documentation/formats/css-cssom.md) |
| Animation | [Web Animations](documentation/formats/web-animations.md) |
| Encoding | [Encoding](documentation/formats/encoding.md) |

[Formats](documentation/formats/formats.md) lists every guide, the standard and
version each part follows, and where each stops. For the full reference, run
`make docs` and open `docs/html/index.html`.

## Platforms and status

Markup has not had its first release, so its API can still change.

| Platform | State |
| --- | --- |
| Linux | The main platform, tested with every change |
| Windows | Built with MinGW and tested under Wine, less often than Linux |
| macOS | Has build support, but it has not been tried |

## Working on Markup

Markup needs [CUtil](https://github.com/Ghoti-io/cutil) (memory, files and
threads), [Unicode](https://github.com/Ghoti-io/unicode) (letter case and
character properties), [Security](https://github.com/Ghoti-io/security)
(SHA-256 fingerprints), [Math](https://github.com/Ghoti-io/math) (numbers
that come out the same on every machine) and
[URL](https://github.com/Ghoti-io/url) (addresses and URL patterns, for the
`:link-to()` selector). The suite installs them for you. The
tests also need [Text](https://github.com/Ghoti-io/text) and
[GoogleTest](https://github.com/google/googletest), and the fuzzers need Clang.

From the directory that holds `suite/` and `libs/`, after a local install:

```bash
export PKG_CONFIG_PATH="$PWD/.local/share/pkgconfig"
make -C libs/markup test PREFIX="$PWD/.local"
```

Some tests read published test files that are not in the repository. If one is
missing, the test fails and names the `tools/*/fetch.sh` script that downloads it.

| Command | What it does |
| --- | --- |
| `make test` | Runs the tests |
| `make test-asan` | Runs them with memory and undefined-behavior checks |
| `make test-tsan` | Runs them with a data-race checker (needs a CUtil built the same way) |
| `make conformance-all` | Runs the HTML, XML and CSS syntax parsers against published test suites |
| `make check-html-oracle` | Compares the HTML parser with html5lib and parse5 (needs containers) |
| `make check-css-style-oracle` | Compares computed styles with Chromium and Firefox (needs containers) |
| `make fuzz` | Builds and runs the fuzzers |
| `make help` | Lists everything else |

A few of the CSS checks take hours. The Makefile says which.

## License

LGPL-3.0-only. See [COPYING.LESSER](COPYING.LESSER) for the license, and
[COPYING](COPYING) for the GPL text it is written as additional permissions
on top of.

Contributions are not being accepted at this time; see
[CONTRIBUTING.md](CONTRIBUTING.md) for what is useful instead.

The predefined counter styles include data from the W3C's [Ready-made Counter Styles](https://www.w3.org/TR/predefined-counter-styles/), under the
W3C Software and Document License, so the generated files that hold it are `LGPL-3.0-only AND W3C-20150513`. Its copyright line, notice and the changes made
are in [NOTICE](NOTICE); keep that file with any copy of the library.
