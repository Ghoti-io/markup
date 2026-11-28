# Examples

Each file here is a runnable program. `make examples` builds every one into
`build/<platform>/<config>/apps/examples/`; on Linux, run one with
`LD_LIBRARY_PATH=build/linux/release/apps`.

## version.c

Prints the version of the library it is linked with.

## xml/xml_dtd_contract.c

Demonstrates the XML 1.0 DTD-off default, the failure contract for an
undeclared entity in that mode, and XML 1.1 DTD processing with a narrowly
allowlisted in-memory resolver. The resolver source is closed once and the
document is freed by its owner. The complete reader contract is the XML format
page, `documentation/formats/xml.md`.

The CSS, HTML and Encoding examples of the manual are under
`tests/doc-snippets/`, where the tests compile and run each one and compare its
output with the manual's.
