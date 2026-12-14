# The Servo `selectors` crate, the third reader of the style sheet and selector differential
# (tools/oracle/css_sheet_diff.py): the parser and matcher Stylo, Firefox's style engine, is built
# on, asked by itself over the tree this library's HTML parser made. src/main.rs is the glue the
# crate asks of its user and says the protocol.
#
# What is pinned:
#
#   pinned     both base images, by digest (the ones containers/css is built from);
#   pinned     selectors =0.41.0, cssparser =0.38.0, precomputed-hash =0.1.1 and everything they
#              need: `=` in Cargo.toml, and every crate with its checksum in Cargo.lock (built with
#              --locked);
#   pinned     the driver's sources, by the SHA-256 of Cargo.toml, Cargo.lock and src/main.rs, which
#              is compiled into the version line and recomputed by the gate (css_sheet_diff.py): an
#              image holding an older copy answers under a name that no longer describes it.
#
# The crates are fetched here, once. A `vendor/` directory in this one (`cargo vendor --locked
# vendor`; never committed) is used instead, checked against the same Cargo.lock, so the image can
# be built with `--network none`.
#
# No network at run time: the container runs with --network none.

FROM docker.io/library/rust@sha256:4cd829461bd5c4d511c32e269da9cb8929223b666519d8004e35fc8d1d771ab7 AS rust

ENV CARGO_TERM_COLOR=never

WORKDIR /build
COPY . /build/
RUN if [ -d vendor ]; then \
      mkdir -p .cargo && printf '[source.crates-io]\nreplace-with = "vendored"\n[source.vendored]\ndirectory = "vendor"\n' > .cargo/config.toml; \
    fi \
 && cargo build --release --locked \
 && cat Cargo.toml Cargo.lock src/main.rs | sha256sum | cut -d' ' -f1 > /build/DRIVER_SHA

FROM docker.io/library/debian@sha256:7792b1f7702a86946cd518db72b6a407302c3e9bc1635634368b878189e8221c

COPY --from=rust /build/target/release/selectors-driver /usr/local/libexec/selectors-driver
COPY --from=rust /build/DRIVER_SHA /opt/selectors-oracle/DRIVER_SHA

RUN printf '#!/bin/sh\n\
case "$1" in\n\
  --version) echo "$(/usr/local/libexec/selectors-driver --version); driver $(cat /opt/selectors-oracle/DRIVER_SHA)" ;;\n\
  *) exec timeout 300 /usr/local/libexec/selectors-driver ;;\n\
esac\n' > /usr/local/bin/selectors-driver \
 && chmod +x /usr/local/bin/selectors-driver \
 && selectors-driver --version
