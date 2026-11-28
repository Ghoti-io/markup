# Fuzzing

The libFuzzer harnesses:

| Target | Harness | Build | Run |
| --- | --- | --- | --- |
| Tree | `fuzz_tree.cpp` | `make fuzz-tree` | `make fuzz-run-tree` |
| XML parsers | `fuzz_xml.cpp` | `make fuzz-xml` | `make fuzz-run-xml` |
| XML writer | `fuzz_xml_writer.cpp` | `make fuzz-xml-writer` | `make fuzz-run-xml-writer` |
| HTML tokenizer | `fuzz_html_tokenizer.cpp` | `make fuzz-html-tokenizer` | `make fuzz-run-html-tokenizer` |
| HTML tree builder | `fuzz_html_tree.cpp` | `make fuzz-html-tree` | `make fuzz-run-html-tree` |
| HTML public API | `fuzz_html.cpp` | `make fuzz-html` | `make fuzz-run-html` |
| HTML serializer | `fuzz_html_serialize.cpp` | `make fuzz-html-serialize` | `make fuzz-run-html-serialize` |
| Encoding Standard | `fuzz_encoding.cpp` | `make fuzz-encoding` | `make fuzz-run-encoding` |
| CSS Syntax | `fuzz_css_syntax.cpp` | `make fuzz-css-syntax` | `make fuzz-run-css-syntax` |
| CSS bytes | `fuzz_css_bytes.cpp` | `make fuzz-css-bytes` | `make fuzz-run-css-bytes` |
| CSS grammar | `fuzz_css_grammar.cpp` | `make fuzz-css-grammar` | `make fuzz-run-css-grammar` |
| CSS values | `fuzz_css_values.cpp` | `make fuzz-css-values` | `make fuzz-run-css-values` |
| CSS registry | `fuzz_css_registry.cpp` | `make fuzz-css-registry` | `make fuzz-run-css-registry` |
| CSS computed values | `fuzz_css_compute.cpp` | `make fuzz-css-compute` | `make fuzz-run-css-compute` |
| CSS cascade | `fuzz_css_cascade.cpp` | `make fuzz-css-cascade` | `make fuzz-run-css-cascade` |
| CSS custom properties | `fuzz_css_custom.cpp` | `make fuzz-css-custom` | `make fuzz-run-css-custom` |
| CSS computed style | `fuzz_css_style.cpp` | `make fuzz-css-style` | `make fuzz-run-css-style` |
| CSS transitions | `fuzz_css_transition.cpp` | `make fuzz-css-transition` | `make fuzz-run-css-transition` |
| CSS selector parser | `fuzz_css_selector.cpp` | `make fuzz-css-selector` | `make fuzz-run-css-selector` |
| CSS selector matching | `fuzz_css_match.cpp` | `make fuzz-css-match` | `make fuzz-run-css-match` |
| CSS style sheets | `fuzz_css_sheet.cpp` | `make fuzz-css-sheet` | `make fuzz-run-css-sheet` |
| CSS conditions | `fuzz_css_condition.cpp` | `make fuzz-css-condition` | `make fuzz-run-css-condition` |
| CSS container queries | `fuzz_css_container.cpp` | `make fuzz-css-container` | `make fuzz-run-css-container` |
| CSS at-rules | `fuzz_css_atrule.cpp` | `make fuzz-css-atrule` | `make fuzz-run-css-atrule` |
| CSSOM declarations | `fuzz_cssom_decl.cpp` | `make fuzz-cssom-decl` | `make fuzz-run-cssom-decl` |
| CSSOM sheets | `fuzz_cssom_sheet.cpp` | `make fuzz-cssom-sheet` | `make fuzz-run-cssom-sheet` |
| CSSOM documents | `fuzz_cssom_document.cpp` | `make fuzz-cssom-document` | `make fuzz-run-cssom-document` |
| CSSOM tree scopes | `fuzz_cssom_scope.cpp` | `make fuzz-cssom-scope` | `make fuzz-run-cssom-scope` |
| HTML sanitizer | `fuzz_html_sanitize.cpp` | `make fuzz-html-sanitize` | `make fuzz-run-html-sanitize` |

`make fuzz` builds and runs every one of them. Each runs for `FUZZ_TIME` seconds
(default 60); override it for a real campaign:

    make fuzz FUZZ_TIME=3600

Requires `clang`. The library sources are recompiled with clang's coverage
instrumentation and linked into the harness rather than linking the ordinary
shared library — libFuzzer steers its mutations by the coverage it observes,
and against an uninstrumented library it sees only the harness and degrades
into random input generation. AddressSanitizer and UndefinedBehaviorSanitizer
are enabled, since a parser reading one byte past a buffer is exactly the bug
being looked for and will not usually crash on its own.

## Fuzzing the tree

`fuzz_tree.cpp` reads nothing: its input is a *program* for building and
rearranging a tree, with allocation failures as part of the program. After every
operation the tree's invariants must hold, and an operation that returns
anything but OK must have changed nothing - checked by comparing the library's
own dump of every top-level node before and after. The first two bytes pick the
limits, so one harness covers them at every value.

Its seeds are programs, written by `tools/tree/make-fuzz-seeds.py` (about four
hundred, a few hundred bytes each: trees of each shape under each set of limits, each
kind of edit, the programs whose point is a refusal, an allocation failure armed for
each of the first dozen allocations of each operation, and random programs), and
replayed with every other harness's by `make test`
(`tests/unit/test_tree_fuzz_seeds.cpp`). `make check-tree-fuzz-plants` plants
seven defects in a copy of the library (a removed node forgotten, a replaced child
forgotten, a freed node still counted, a stranger accepted as a reference, new data
stored without its length, a template's content leaked, a failed clone's half-built
copy kept) and replays the seed that shows each.

It is not a hand-written model of the tree; `tests/unit/test_tree_model.cpp` is
that. What it adds is the coverage-guided search for the sequences no one
thought to write down. A first version of it armed the injected allocation
failure and then disarmed it at the end of the same operation, so no failure
ever fired and a planted defect on a failure path went unfound. It was caught
by planting defects on purpose, which is the only way a harness's silence means
anything: planted, it finds a node count that stops adding up in seconds and a
set-data that frees before it copies in a couple of minutes.

## Fuzzing XML

Two harnesses, a reader's and a writer's, because a corpus of XML documents reaches the parsers and none of the writer's
refusals, and the writer's refusals (a comment holding `--`, a prefix with no
declaration, a character the output encoding lacks) are reachable only through the
tree API.

**`fuzz_xml.cpp`** reads. The first four bytes choose the limits - tiny on purpose, a
depth of 1, three attributes, a name of three bytes, a failing allocator - and the
rest is a document. Each input is parsed by `gmark_xml_parse()`, by the event
parser fed the whole input, one byte at a time (eager and not) and in pieces, and by
the pull reader, whole and a byte at a time, and
the properties are the ones that make those one parser:

| property | planted defect that fires it |
| --- | --- |
| the DOM parse and the events agree: the same refusal, with the same status, message and position, or the same tree down to every location | the retry of a construct split across two pieces forgets to restore the column |
| an accepted tree passes the tree's invariant checker | - |
| an accepted tree written in UTF-8, both UTF-16s, ISO-8859-1 and US-ASCII and read back is the same tree, and writing it again gives the same bytes | a UTF-16 surrogate pair decoded to the code point above the right one |
| an allocation that fails anywhere, in a parse or in a stream, is `E_OOM` or the answer the parse would have given, and nothing leaks | a parse whose attributes do not release their pool (LeakSanitizer) |
| fed a byte at a time the event parser's work is linear in its input | - |

**Two refusals are allowed to differ, and the harness says which.** The DOM parse
knows the input's length before it reads a byte, and converts a UTF-16, UTF-32 or
Latin-1 document whole before it parses any of it; the event parser meets both when
the bytes arrive. So for the input limit, and for an invalid byte sequence in a
converted document, the event parser may refuse the document for something else
first. Both have refused it, and that is all the harness asks. The W3C suite needs
the second rule for one case (`hst-lhs-009`) and the script that scores it pins that
case by id; the harness has no such list, and a disagreement of any other kind is a
failure.

**`fuzz_xml_writer.cpp`** writes. Its input is a program that builds a tree - elements
in the namespaces a fixed table gives them, attributes, text, CDATA, comments,
instructions, a document type, a declaration - and then the options of the write.
The properties:

| property | planted defect that fires it |
| --- | --- |
| if the writer says OK the bytes parse, and parse to the tree that was written, up to the empty and adjacent text nodes XML cannot tell apart and the namespace declarations the writer was asked to add; writing that tree again gives the same bytes | the writer stops escaping `&` |
| the sink writer and the buffer writer write the same bytes, or refuse with the same status; a refusal writes nothing to the sink, and has a documented status | - |
| **in strict mode, where the program uses only what XML can spell, the writer must say OK** | the writer refuses a comment with a hyphen in it |
| an allocator that fails is `E_OOM` or the normal answer, with nothing leaked; a sink that refuses is `E_WRITE` | - |

The strict mode is the point of the harness and the reason the others are not enough:
"a refusal is always a permitted answer" is the rule every other writer harness here
uses, and it can never find a writer that refuses what it should write. Strict mode
draws names, comments, instruction data and prefixes only from tables of what is
spellable, so a refusal there is a defect; wild mode draws from tables that include
`--`, `?>`, `]]>`, a carriage return, `xml`, an empty name and a prefix bound two ways,
and there a refusal is permitted but an acceptance is held to the round trip. For the
two one-byte encodings strict mode keeps names, comments, instruction data and CDATA to
ASCII, which is the only place those encodings have no spelling for a character.

**The seeds** (`tests/fuzz/corpus/xml/`, `.../xml-writer/`) are derived, not collected:
`tools/xml/make-fuzz-seeds.py` writes them from the W3C XML Conformance Test Suite
(a quarter of the documents of 300 bytes or fewer, and all the longer and the non-UTF-8
ones up to 4,096 bytes, libFuzzer's default input size; the four option bytes of each are one of
six sets picked by a hash of the document), one tiny document
for each way of starting a file in an encoding, and 48 programs for the writer. The
not-well-formed half of the suite is in: a corpus of accepted documents would teach
the search nothing about refusals. A file named `reproducer-*.seed` is a find, kept
because it no longer fails, and **`make test` replays every seed and every reproducer**
through both harnesses (`tests/unit/test_xml_fuzz_seeds.cpp` includes their sources and calls
their entry points), so a regression is caught without building a fuzzer.

**The harnesses were seen to fail.** `tools/xml/plant-fuzz.py` copies the repository to
a scratch directory, makes one edit to one line of the library there, and runs the
harness for the time budget; it must stop with a report, and the unedited copy must not.
There are twenty plants, seventeen for the fuzzers (one for each row above that names one, the
strict-comment one, the library fix this section reports, taken out again, and eleven added since for the
XHTML strict write and for decoding: the legacy encodings and the byte order of UTF-16) and three for the
reference differential, one of which is a *hunt*
(a valid UTF-16 document refused, which both references accept, and which the differential's
classifier must not file as a reference's quirk because a UTF-8 control agrees). Each is
found inside the default `FUZZ_TIME` of 60 seconds (`FUZZ_ARGS=-seed=1` makes the run the
same every time), and both controls are silent. A plant counts as found only if the run
started and then printed a sanitizer or libFuzzer banner or the harness's own property
line: a compile error, a kill by a memory cap or a timeout does not.

**What they found.** One defect in the library, within seconds of the first long run, on
a 46-byte input: an attribute value's limit was checked when a run of ordinary bytes ended, and
a run ends where the input that has arrived ends. A value over `max_attribute_bytes` with a
byte that is not a character further along the same run was `LIMIT_VALUE` when the document came
in pieces that ended before the bad byte, and an invalid-character refusal when it came whole -
one document, two answers, by how it was cut. The limit is met at the byte that crosses it now
(`src/xml/xml_parser.c`; `tests/unit/test_xml_stream.cpp`, seen to fail without the fix;
`corpus/xml/reproducer-attribute-limit-before-a-bad-byte.seed`). Everything else the first runs
reported was the harness's: the input limit and an invalid sequence in a converted document are
reported by the DOM parse before an earlier error the event parser reaches first (allowed, above);
an empty text node must be detached before it is freed; and a writer asked to add namespace
declarations adds attributes the source tree never had, so the round trip compares up to them.
Each was a property stated more strongly than the library promises, and each was fixed in the
property, with the reason in the harness.

## The options byte

Each harness consumes the first input byte as a selector for the options of
the call it makes, and treats the rest as the input. The options are
configurable enough that a fixed set of them would leave most of the state
machine unreachable, so the limits and the modes are chosen from that byte.

A consequence worth remembering: a corpus file is not a valid document on its
own, it is one byte of options followed by a document. The seeds in
`corpus/*/` are built that way.

## Fuzzing the HTML tokenizer

`fuzz_html_tokenizer.cpp`: five option bytes (tiny limits, the initial state, WTF-8, the
tree builder's CDATA answer, allocation-failure runs, an input limit, the last start tag) and then bytes. Each
input is tokenized whole, a byte at a time, in pieces and in random pieces, and the token
stream, the errors (code, line, column, offset) and the status must be identical; every token
must be well formed (UTF-8, lower-case names, unique attributes, flags that say what the bytes
are, one end-of-file token); stream errors are raised once per character; limits are their own
sticky status with the tokens before them a prefix of a roomy run's; an allocation that fails
anywhere is OOM or the normal answer and leaks nothing; and the work stays linear.
Seeds (`tests/fuzz/corpus/html-tokenizer`) are made from the html5lib-tests vectors by
`tools/html/make-tokenizer-fuzz-seeds.py`; `reproducer-*.seed` are finds kept because they no
longer fail and are replayed by `make test` (`tests/unit/test_html_tokenizer_fuzz_seeds.cpp`).
`make check-html-fuzz-plants` (`tools/html/plant-fuzz.py`) plants eight defects in a copy of
the tokenizer: six are found by replaying a recorded input (which shows the harness can see
them), two (a white-space flag never cleared, an upper-case tag name) must be found by the
time-boxed search from the seeds, as the unedited control must stay silent under it.

## Fuzzing the HTML tree builder

`fuzz_html_tree.cpp`: four option bytes (scripting, the size of the pieces and a tiny open-element
limit, the seed of a random cut, the cut and the allocation-failure modes) and then bytes. Each input is
parsed whole, a byte at a time, in pieces of a chosen size, in random pieces and in two at a chosen cut,
and the status, the tree (in the tree-construction dump), the document mode and every parse error (code,
line, column, offset) must be identical. The tree must pass the library's invariant checker and be a valid
HTML tree (one `html` with a `head` and then a `body` or `frameset`, `noframes` the only thing that may
follow, every element in the HTML namespace with a lower-case name, attributes in no namespace, no CDATA
section, no empty text node and no two adjacent ones, the document mode set). A parse that does not
succeed is one of the distinct failure statuses, is sticky, gives no document, and says which stage owns
a construct it does not parse yet. A tiny open-element limit or node limit is its own status, and a run
that survives one gives the roomy run's tree. An allocation that fails, the first to the four-hundredth of
a run, is OOM with no tree or the normal answer, and never a leak or a bad free. The work stays linear at a
fixed open-element limit (64).
Seeds (`tests/fuzz/corpus/html-tree`) are made from the web-platform-tests tree-construction vectors, the
hand-chosen cases and a few deep and wide inputs by `tools/html/make-tree-fuzz-seeds.py`;
`reproducer-*.seed` are finds kept because they no longer fail and are replayed by `make test`
(`tests/unit/test_html_tree_fuzz_seeds.cpp`, which replays every seed). `make check-html-fuzz-plants`
(`tools/html/plant-fuzz.py`) plants twenty-one defects in a copy of the tree builder: eight are found by replaying a
seed, thirteen must be found by the time-boxed search from the seeds, as the unedited control (`control-tree`)
must stay silent under it.

## Fuzzing the public HTML API

`fuzz_html.cpp`: five option bytes (the tree builder's four, and a fifth for the API's options: count-only, a byte
order mark in front, the error cap, a UTF-8 transport label, no result struct in the failure sweep, and the
encoding world below) and then bytes. The builder's own harness holds the builder to the properties that make a parse one
parse; this one holds the layer over it, through `gmark_html_parse()`, `gmark_html_parse_fragment()` and the incremental
parser, to the properties of a public API. The answer (status, tree, document mode, every error with its code,
name, line, column and offset, the dropped count, the encoding and its source, the input and node counts) must be
the same whole, by the parser whole, a byte at a time, in pieces, in random pieces and cut once, and must be the tree
builder's own answer for the same bytes with a leading byte order mark skipped. The result must agree with the call
(its status, a failure with no document, no nodes and no mode; a success whose document records the encoding the result gives, with the
result's source and whose mode and node count are the document's), every error's name must be its code's, the cap
must keep the first errors and kept plus dropped must be the same number whatever the cap, count-only must keep none,
a byte order mark must change nothing but the source and the offsets (and is text in a fragment), a label that names
no encoding must be ignored and said so, the input limit must be exact at the size and refuse one byte less
however the input is cut, the other tiny limits must be their own status and a run that survives one must give the
roomy run's tree, a failed parser must repeat its failure, a finished one must refuse a second finish and a feed, the
document and the result must be freeable in either order, a fragment must clone into another document equal to the
original, and an allocation that fails, the first to the last of the call, through the entry point the options
choose (the whole-buffer form, the parser whole, in pieces or a byte at a time, document or fragment, with a result
or without), must be OOM with no document or the answer the call would have given, complete, and never a leak or a
free of a block the allocator did not make.

**The encoding world** (o4's top two bits non-zero, three more option bytes): the bytes are in one of twenty encodings, announced by a
certain or tentative label, a default or nothing, with `ignore_meta` or not, a byte order mark in front or not, and a `<meta>` in
front of them, inside the first 1024 bytes or after (so that the parse restarts). The properties are those above for the bytes, and
the decision is the sniffing function's when the parse did not restart; a restart is a certain declaration of another encoding; and
**the oracle**: the Encoding module decodes the bytes with the decoder's source map, the tree builder reads that UTF-8 itself, and the
tree, the mode and the errors are the same, every offset the oracle's taken back through the map (an error at the place after a
character is at the end of that character in the bytes, which the map's widths give); and UTF-8 read through the decoder is UTF-8
read by the tokenizer. The first run of the encoding seeds with errors in the middle of a run of ISO-2022-JP and UTF-16 text found a
real defect: the place after a character was the start of the next one when the next had arrived and the end of the last when it had
not, so an error at the end of a numeric character reference had another offset when the input was cut there.
Seeds (`tests/fuzz/corpus/html`, 936) are every third seed of the tree builder's corpus with the fifth byte added, 35 of the API's
own (byte order marks whole, cut and half-formed; more errors than the cap; the empty input), and the encoding
world's (a certain label, a `<meta>` early and late, a tentative label overridden, `ignore_meta`, ill-formed bytes, the end of the input
inside a tag, errors in the middle of a run of text, byte order marks of three kinds: for each of twenty encodings), made by `tools/html/make-api-fuzz-seeds.py`. The script leaves `reproducer-*.seed` alone, so a find can be kept there once the fuzzer has made one (there are two: `reproducer-incremental-parser-options-document*.seed`).
`tests/unit/test_html_api_fuzz_seeds.cpp` replays every seed in `make test`. `make check-html-fuzz-plants`
(`tools/html/plant-fuzz.py`) plants twenty-one defects in a copy of the layer, each replayed from a seed, as the unedited
control (`control-api`) must stay silent under the search.

## Fuzzing the HTML serializer

`fuzz_html_serialize.cpp` writes the HTML parser's trees (the parser makes a tree of every shape, from any bytes) under options
chosen by the first six bytes, and holds the serializer to: the output is a model's, written again in the harness from the
standard's text (at the defaults); the token-stream serializer, fed the tokens the tree gives in pieces cut between characters, writes
the same bytes as the walk under every option; the counts (nodes visited, bytes written, tags omitted only with the option);
the output parses, and a tree that comes back equal is written as the same bytes; OUTER is the start tag, CHILDREN and the end
tag; an unusable option combination is refused with nothing written, through all three entry points; a sink that refuses the
n-th call gets exactly the chunks before it and is not asked again; the output limit and the depth limit are exact; and an
allocation failed at every point of a call (the sink, the buffer, the token stream) is `E_OOM` or the normal answer, with no leak.

Seeds: `tests/fuzz/corpus/html-serialize` (922, made by `tools/html/make-serialize-fuzz-seeds.py`: every third tree-builder seed with
one of fourteen option profiles, 38 of its own, and the output-encoding mode's: nine documents in each of twenty encodings), replayed by `make test` (`tests/unit/test_html_serialize_fuzz_seeds.cpp`), and
`reproducer-*.seed` for finds. `make check-html-fuzz-plants` plants seventeen defects in the serializer and shows the fuzzer find each
(fourteen replayed from a seed, three searched for from the seeds), with its own unedited control. **The output-encoding mode** (o2's top bits
and o4's top five name one of twenty encodings) holds the output to: it is the Encoding module's HTML-mode encoding of the UTF-8 output
where a reference is allowed; a character the encoding lacks in a name, a comment, a document type or the text of a raw text element is
`E_UNREPRESENTABLE` naming it; the count of references says whether the text could be written as it is; UTF-16 and `replacement`
write UTF-8; the encoder does not leak and is flushed at the end. **The first search found a real defect in seconds**: with
`inject_meta_charset`, the tokens held back for a `head` were counted against `max_output_bytes` at their size in the queue, which
is bigger than their output, so an output exactly at the limit was refused (`reproducer-output-limit-with-a-held-head.seed`; the
queue is now bounded by eight times the limit and kept small by varint lengths).


## A soak (2026-10-14)

Every harness of the XML, HTML, Encoding and tree modules was run for at least 40 minutes, twice (`-seed=1` and `-seed=2`, separate output
corpora, the tracked seeds read as a second corpus), in parallel on a 32-thread x86-64 build host, by **`tools/soak/soak-job.sh`** (one job: it builds
the dependencies, fetches the pinned data the harnesses read, builds the harnesses once, runs them, then reduces each corpus with
`-merge=1` and writes `results/summary.txt` through `tools/soak/summary.py`; its header says what the job directory holds):

    JOB=DIR PREFIX=DIR/prefix sh DIR/src/markup/tools/soak/soak-job.sh 2400 [harness...]

The machine-grown corpora stay untracked (this directory's `.gitignore` tracks only `*.seed`); a find that no longer fails is kept as
`reproducer-*.seed`, and `make test` replays it. **The first run found four things, none of them in the library**, and each is the
kind of thing only a long run shows: `fuzz_encoding` aborted in its first four executions because `third_party/encoding/indexes.json` was not on
the box (the script now fetches, and fails if a fetch does); `fuzz_tree` was given a corpus directory that did not exist; `fuzz_html` built
its incremental parser from fewer of the options than the whole parse it compares with (`transport_encoding`, `default_encoding` and
`ignore_meta` were missing, so the same bytes were another document to the two) - two reproducers; and `fuzz_html_serialize` held the prefix a refused write
delivers to be a prefix of the whole output, which is not true of ISO-2022-JP, whose refusal puts the encoder back in ASCII with a three-byte escape
that the whole output has only if its next character is ASCII - two reproducers. (The harness already knew this about the other check that reads the
delivered bytes.) A 3,410-byte input that libFuzzer reported as a 10-second "slow unit" is the allocation-failure sweep working as designed, one parse for
every allocation; the library parses it, whole and a byte at a time, in a few milliseconds.
