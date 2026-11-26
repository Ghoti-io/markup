# Ghoti.io Markup

**This library is a stub.** It builds, installs and reports its version, and
that is all. It parses no document and styles nothing.

It is intended to hold the document model of the Ghoti.io libraries:

- CSS
- HTML
- XML
- the markup tree that HTML and XML share
- animation
- character encoding, as documents need it to be decoded and encoded

None of these is implemented here. The code that does this work today is part of
[Ghoti.io Text](https://github.com/Ghoti-io/text) and is to move here later.
Until it does, use that library. The names and the interface it will have here
are not decided, so nothing should be written against them.

## What there is

```c
#include <ghoti.io/markup/markup.h>
#include <stdio.h>

int main(void) {
  printf("Ghoti.io Markup %s\n", gmark_version_string());
  return 0;
}
```

- `gmark_version_string()` and `gmark_version_number()`, with the
  `GMARK_VERSION_*` macros.
- `GMARK_Result`, the result codes, and `gmark_result_string()`. No function
  returns one yet.
- `GMARK_Allocator`, which is cutil's allocator, and
  `gmark_allocator_default()`.

## Building

The library is C17; its tests are C++20 and use GoogleTest. It depends on
[Ghoti.io CUtil](https://github.com/Ghoti-io/cutil), which is found through
pkg-config and in no other way.

```bash
make PREFIX=/path/to/prefix
make test PREFIX=/path/to/prefix
make install PREFIX=/path/to/prefix
```

`PREFIX` is where the dependencies are looked up and where `install` puts the
library. If cutil is installed under a different prefix, add its
`share/pkgconfig` to `PKG_CONFIG_PATH`, and pass
`EXTRA_LDFLAGS=-Wl,-rpath,<that prefix>/lib/ghoti.io` so that the built
programs find it at run time. `make help` lists the other targets.

There is no fuzz harness, because there is no parser to give one to. `make fuzz`
says so and does nothing else.

## Status

A stub, at version 0.0.0. Linux is the platform it has been built on; the macOS
and Windows branches of the Makefile have not been run.

## License

LGPL-3.0-only. See [COPYING.LESSER](COPYING.LESSER) and [COPYING](COPYING).
