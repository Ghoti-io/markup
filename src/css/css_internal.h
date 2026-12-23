/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.
 *
 * Ghoti.io Markup is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Markup is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file
 *
 * What the files of the CSS module share: the arena the tree lives in, the
 * token, the parse context, and the tokenizer's interface to the parser.
 *
 * css_core.c holds the statuses, names, options, the result and the error
 * list; css_tokenizer.c CSS Syntax section 4 (with the input stream's
 * preprocessing, 3.3); css_parser.c section 5 (every entry point, nesting);
 * css_anb.c section 6; css_serialize.c section 9 with CSSOM's idioms.
 *
 * Reference: CSS Syntax Module Level 3, Editor's Draft of 20 October 2026,
 * https://drafts.csswg.org/css-syntax/ (retrieved 2026-10-21).
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_INTERNAL_H

#include <ghoti.io/cutil/atomic.h>
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/macros.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The internal names below are not static, and not exported either: the
   library is built with -fvisibility=hidden and only GMARK_API names are
   public, the convention html_* and markup_* follow. */

/* ---- the arena ------------------------------------------------------- */

/// One block of an arena.
typedef struct css_arena_chunk {
  struct css_arena_chunk * next; ///< The block before it.
  size_t used;                   ///< Bytes handed out.
  size_t cap;                    ///< Bytes after the header, which is
                                 ///< padded to 16.
} css_arena_chunk;

/// Memory that is handed out and never given back one piece at a time:
/// everything a tree holds is in one, and freeing the tree frees it.
typedef struct {
  GMARK_Allocator alloc;  ///< What the blocks come from.
  css_arena_chunk * head; ///< The newest block.
  size_t total;           ///< Bytes of blocks, for the tests.
  size_t first;           ///< The size of the first block; 0 for the default. A parse of a few bytes asks for a small one: the rules an editor inserts are each their own tree.
} css_arena;

/// Initialize an arena that allocates through `alloc`.
void css_arena_init(css_arena * arena, const GMARK_Allocator * alloc);

/// `size` bytes aligned to 16, or NULL when the allocator refused.
void * css_arena_alloc(css_arena * arena, size_t size);

/// A copy of `len` bytes, NUL-terminated, or NULL when the allocator refused.
char * css_arena_strdup(css_arena * arena, const char * s, size_t len);

/// Free every block.
void css_arena_free(css_arena * arena);

/* ---- growable byte buffer --------------------------------------------- */

/// Scratch bytes: a string being built.
typedef struct {
  char * data; ///< The bytes.
  size_t len;  ///< In use.
  size_t cap;  ///< Allocated.
} css_buf;

/* ---- tokens ------------------------------------------------------------ */

/// A token, as the tokenizer produced it. Its strings are in the arena.
typedef struct {
  uint8_t type;            ///< GMARK_CSS_Token_Type.
  uint8_t flags;           ///< GMARK_CSS_FLAG_* bits.
  uint32_t delim;          ///< A delim's code point; a unicode-range's start.
  uint32_t range_end;      ///< A unicode-range's end.
  double number;           ///< A numeric token's value.
  size_t start;            ///< First byte.
  size_t end;              ///< One past the last.
  size_t line;             ///< Line of `start`.
  size_t column;           ///< Column of `start`.
  GMARK_CSS_String value;  ///< The value, or a delim's UTF-8.
  GMARK_CSS_String unit;   ///< A dimension's unit.
  GMARK_CSS_String repr;   ///< A numeric token's number as written.
} css_tok;

/// A growable array of tokens.
typedef struct {
  css_tok * data; ///< The tokens.
  size_t len;     ///< In use.
  size_t cap;     ///< Allocated.
} css_tokvec;

/// One parse error as raised, before the list is sorted and cut.
typedef struct {
  GMARK_CSS_Error_Code code; ///< Which.
  size_t offset;             ///< Where.
  size_t line;               ///< Line.
  size_t column;             ///< Column.
  size_t seq;                ///< The order it was raised in, for a stable sort.
} css_err;

/// A growable array of size_t.
typedef struct {
  size_t * data; ///< The values.
  size_t len;    ///< In use.
  size_t cap;    ///< Allocated.
} css_sizevec;

/* ---- where decoded text came from ------------------------------------ */

/// A run of code points of the decoded text that came from consecutive
/// stretches of the bytes: `count` code points, each `dlen` bytes of the
/// decoded text and `width` bytes of the source, the first at decoded offset
/// `dec` and source offset `src`.
typedef struct {
  size_t dec;     ///< Decoded offset of the first code point.
  size_t src;     ///< Source offset of the first code point.
  uint32_t count; ///< Code points in the run.
  uint8_t dlen;   ///< Bytes of each in the decoded text, 1 to 4.
  uint8_t width;  ///< Bytes of each in the source, 0 to 15 (0: a U+FFFD that the Encoding module writes for an ISO-2022-JP escape it has given up on, before the byte that follows).
} css_srcrun;

/**
 * The map from offsets in decoded text (what the tokenizer reads) back to
 * offsets in the bytes the caller gave, which is where every span and error
 * of a byte parse is reported.
 *
 * Text that came through a decoder has `runs`: a run is as long as the code
 * points stay in step (decoded and source lengths both uniform and the source
 * contiguous), so all-ASCII input in any ASCII-compatible encoding is one run,
 * and the map holds one entry for each change of the pattern. UTF-8 read in
 * place has no runs: its text is the bytes after a byte order mark, and an
 * offset is moved by `shift`.
 */
typedef struct css_srcmap {
  css_srcrun * runs;     ///< Sorted by `dec`; NULL for a shift.
  size_t nruns;          ///< In use.
  size_t cap;            ///< Allocated.
  size_t dec_total;      ///< Bytes of decoded text.
  size_t src_total;      ///< Bytes of source.
  size_t shift;          ///< Source offset of decoded offset 0, for a map with no runs.
  size_t * blocks;       ///< For each 4096 bytes of decoded text, the last run that starts at or
                         ///< before its first byte: a lookup bisects only the runs between this
                         ///< block's entry and the next one's, so it costs a constant however
                         ///< long the text is. NULL until the decoding has ended.
  size_t nblocks;        ///< Entries of `blocks`.
} css_srcmap;

/// Bytes of decoded text per entry of css_srcmap::blocks.
#define CSS_SRCMAP_BLOCK 4096u

/// The source offset where the code point that starts at decoded offset
/// `dec` was read. At or past the end: the length of the source.
size_t css_srcmap_start(const css_srcmap * map, size_t dec, size_t * work);

/// The source offset just after the code point that ends at decoded offset
/// `dec` (so after its last byte, and before any shift sequence that follows,
/// where another code point follows). At or past the end of the text: the length of
/// the source, so that the last span of a document reaches the end of the bytes and
/// takes with it a shift sequence that no code point owns (ISO-2022-JP's return to
/// ASCII at the end, say); testCssBytes holds it.
size_t css_srcmap_end(const css_srcmap * map, size_t dec, size_t * work);

/// Where the encoding of a byte parse came from, for the result.
typedef struct {
  GMARK_Encoding encoding;                   ///< Used.
  GMARK_CSS_Encoding_Source source;          ///< Why.
  size_t bom_length;                         ///< Bytes of byte order mark skipped.
} css_enc_info;

/// What a parse of decoded text is told about the bytes it came from.
typedef struct {
  const css_srcmap * map; ///< Decoded offsets to source offsets; not NULL.
  size_t source_length;   ///< The bytes' length (the input limit has been applied to it).
  css_enc_info encoding;  ///< For the result.
} css_srcinfo;

/// Everything a parse holds while it runs.
typedef struct {
  GMARK_Allocator alloc;         ///< The caller's, or the default.

  /* Limits, with the defaults applied. */
  size_t max_input;              ///< Bytes.
  size_t max_tokens;             ///< Tokens.
  size_t max_depth;              ///< Nesting of blocks and functions.
  size_t max_rules;              ///< Rules made.
  size_t max_declarations;       ///< Declarations made.
  size_t max_total_errors;       ///< Parse errors raised.
  size_t max_errors;             ///< Parse errors kept.
  bool keep_errors;              ///< False with count_errors_only or no result.
  bool wtf8;                     ///< Read surrogates in WTF-8 as code points.
  GMARK_CSS_Validity validity;   ///< "Valid in the current context".

  const unsigned char * in;      ///< The input.
  size_t in_len;                 ///< Its length.

  GMARK_CSS_Status status;       ///< OK until something fails.
  GMARK_CSS_Span failure;        ///< Where a limit was reached.
  bool failure_positioned;       ///< `failure` is a place (a limit); an OOM or an internal failure has none.

  css_arena arena;               ///< Where the tree goes.

  /* Parse errors. */
  css_err * errs;                ///< Raised, when kept.
  size_t nerr;                   ///< In `errs`.
  size_t errcap;                 ///< Allocated.
  size_t err_total;              ///< Raised in all.
  bool errors_on;                ///< False while a re-tokenization runs.
  size_t utf8_err_high;          ///< One past the last byte an invalid-utf-8 error covered.

  /* The token stream of the input. */
  css_tokvec toks;               ///< Every token.
  size_t * match;                ///< For an opening token, the index of its
                                 ///< closing token, or toks.len when the end
                                 ///< of the input closes it.
  css_tok eof;                   ///< The end-of-file token, at the end.
  size_t end_line;               ///< Line of the end of the input.
  size_t end_column;             ///< Column of the end of the input.

  css_buf sbuf;                  ///< Scratch for a token's string.
  css_buf ubuf;                  ///< Scratch for a dimension's unit.
  css_buf nbuf;                  ///< Scratch for a number's spelling.

  bool comma_seen;               ///< A comma-separated list consumed a comma.
  const css_srcmap * map;        ///< NULL, or where the text came from (a byte parse).

  size_t rule_count;             ///< Rules made.
  size_t declaration_count;      ///< Declarations made.
  size_t work;                   ///< Units of work, for the quadratic suite:
                                 ///< code points read and looked at, tokens
                                 ///< visited, values copied.
} css_ctx;

/// Mark the parse failed with `status` (the first failure wins).
void css_fail(css_ctx * ctx, GMARK_CSS_Status status);

/// Mark the parse failed for a limit reached at a place.
void css_fail_at(css_ctx * ctx, GMARK_CSS_Status status, size_t offset,
    size_t line, size_t column);

/// Raise a parse error (counted; kept when errors are kept; may fail the
/// parse for `max_total_errors`).
void css_error(css_ctx * ctx, GMARK_CSS_Error_Code code, size_t offset,
    size_t line, size_t column);

/// Append to a byte buffer; false (and the context failed) on OOM.
bool css_buf_put(css_ctx * ctx, css_buf * buf, const char * s, size_t n);

/// Append a code point as UTF-8; anything that is not a scalar value (a
/// surrogate, above U+10FFFF) is appended as U+FFFD.
bool css_buf_put_cp(css_ctx * ctx, css_buf * buf, uint32_t cp);

/// Free a byte buffer.
void css_buf_free(css_ctx * ctx, css_buf * buf);

/// Append to a size_t vector.
bool css_sizevec_push(css_ctx * ctx, css_sizevec * vec, size_t value);

/**
 * Tokenize bytes `begin` to `end` of the input, starting at `line` and
 * `column`, appending to `out`. With `main` the tokens are the input's own:
 * `max_tokens` and `max_depth` are enforced and `ctx->match` is computed
 * (for `out` == &ctx->toks), and the end position is recorded. Without it
 * (a unicode-range value read again) no limit applies and no parse error is
 * raised. `eof` receives the end-of-file token of the range.
 *
 * @return false when the parse failed (OOM or a limit).
 */
bool css_tokenize(css_ctx * ctx, size_t begin, size_t end, size_t line,
    size_t column, bool unicode_ranges, bool main, css_tokvec * out,
    css_tok * eof);

/**
 * The line and column of byte `offset` of the input (clamped to its end),
 * counted exactly as the tokenizer counts them: one counter, so a failure's
 * position agrees with every token's. An offset inside a sequence is placed
 * at the end of that sequence's code point.
 */
void css_position_of(css_ctx * ctx, size_t offset, size_t * line, size_t * column);

/// Free a token vector's array (its strings are in the arena).
void css_tokvec_free(css_ctx * ctx, css_tokvec * vec);

/**
 * Copy bytes `begin` to `end` of the input with the input stream's
 * preprocessing applied (CR, CR LF and FF as LF; U+0000, surrogates and
 * ill-formed UTF-8 as U+FFFD): a custom property's original text.
 */
bool css_filtered_text(css_ctx * ctx, size_t begin, size_t end,
    GMARK_CSS_String * out);

/**
 * The number a numeric token's spelling stands for: the math library's
 * correctly rounded decimal-to-double, which reads the spelling's `len` bytes
 * (no terminator is needed, and a spelling of any length is rounded exactly).
 *
 * `*flags` receives the conversion's GMATH_DECIMAL_* bits (inexact, overflow
 * to infinity, underflow below the smallest normal), which the tokenizer puts
 * on the token as GMARK_CSS_FLAG_NUMBER_*.
 *
 * It cannot run out of memory. A spelling the math library does not read whole
 * is not a token's: the context is then failed with GMARK_CSS_E_INTERNAL and
 * false is returned, with *out untouched and *flags 0 (it is written on every path).
 */
bool css_number_value(css_ctx * ctx, const char * repr, size_t len, double * out, unsigned * flags);

/** The number of the `<number>` of a `fixed <number [0,1]>` random key (Values 5, 9.2): a number token, or a math function whose result is a number (Values 4: where a
 *  `<number>` is allowed a math function is). False when the component value is neither, or the function does not resolve to a plain number; `*oom` is set when the
 *  allocator failed (the allocator is the context's, `NULL` for the default). For a function, `canon` (when not `NULL`) receives its simplified text (`calc(2 / 4)`
 *  is `calc(0.5)`), which the caller releases with gmark_css_serialize_buffer_free(). */
bool css_random_key_number(const GMARK_CSS_Component_Value * c, const GMARK_Allocator * allocator, double * out, bool * oom, char ** canon, size_t * canon_length);

/// What css_url_modifier_read() found.
typedef enum {
  CSS_URL_MODIFIER_OTHER = 0, ///< Not one of the three request modifiers.
  CSS_URL_MODIFIER_REQUEST,   ///< One of them, read.
  CSS_URL_MODIFIER_INVALID    ///< One of them by its name, with an argument its grammar does not take, or a second one of the name.
} css_url_modifier;

/// Read one `<url-modifier>` into `request`, which holds what those before it in the same `url()` said and keeps what this one does not name. The `integrity` string points into `fn`.
css_url_modifier css_url_modifier_read(const GMARK_CSS_Component_Value * fn, GMARK_CSS_Url_Request * request);

/// ASCII case-insensitive equality of a string with a lower-case literal.
bool css_ascii_ieq(const GMARK_CSS_String * s, const char * lower);

/// The keyword that a legacy value of `writing-mode` or `text-orientation` computes to (`tb` of `writing-mode` is `vertical-rl`, `sideways-right` of `text-orientation` is `sideways`), or NULL when
/// `word` is not one of the property's legacy values (ASCII case-insensitive). The one table that the computed value (css_compute_algo.c) and the flow of the cascade (css_cascade.c) share.
const char * css_flow_legacy_keyword(const char * property, const GMARK_CSS_String * word);
/** Whether an identifier could be taken for a keyword of the font-family value definition or for a CSS-wide keyword (Fonts 4, 2.1.1), so that an unquoted family name
 *  cannot hold it. */
bool css_is_reserved_family_word(const GMARK_CSS_String * w);

/// The specified value of a font-palette that is a palette-mix(), normalized (css_shape_compute.c). On success `*out` is the new text (the allocator's) when the
/// value changes, NULL when it stays as it is.
bool css_palette_mix_canonical(const GMARK_Allocator * a, const char * text, size_t length, char ** out, size_t * out_length);

/// Whether a dynamic-range-limit-mix() of the text, or one inside it, has written percentages that sum to 0% (css_shape_compute.c). False on out of memory.
bool css_mix_sums_to_zero(const GMARK_Allocator * a, const char * text, size_t length, bool * zero);

/// Trim the text of a custom property's value: the white space and the comments before its first token and after its last are not part of it ("the original text" is
/// that of the tokens, and a comment is no token), those between are. Strings are stepped over. `*s` and `*n` are narrowed.
void css_trim_value_text(const char ** s, size_t * n);
/// The text of a custom property's value, as the value is to be written: the parse of a declaration trims it, and a computed value is not a declaration's (a substituted value keeps the blank
/// that substitution left at an end of it), so a caller that parsed the text of a computed value puts the whole text back.
GMARK_CSS_Status css_property_value_keep_text(GMARK_CSS_Property_Value * out, const char * text, size_t length);
/// Whether a compiled sheet, or a sheet it imports, has an `@apply` that looked for a mixin (css_sheet.h): what it compiled to depends on the `@mixin` rules the compile was given.
bool css_sheet_uses_mixins(const GMARK_CSS_Sheet * sheet);
/// The text a value is kept as (a custom property's value, or a value that has a substitution function in it and is read when the function is replaced): false for a value with none.
bool css_property_value_text(const GMARK_CSS_Property_Value * value, const char ** text, size_t * length);

/// Whether a name is one the parser could have read as a custom property: `--` and then the code points of an identifier or escapes, as it was written (css_registry.c).
bool css_custom_name_ok(const char * name, size_t length);

/// "Serialize an identifier" with the text read as UTF-8 or WTF-8 (css_serialize.c; css_cssom_util.h).
GMARK_CSS_Status css_serialize_identifier_text(const char * text, size_t length, bool wtf8, const GMARK_Tree_Sink * sink);

/// Keep the members of every `||` of a compiled grammar in the order they were written: the grammar of a property whose order is its value (css_grammar_link.c;
/// it is declared here and not in css_grammar_internal.h, whose RANGE_CLASS_NONE a Windows header defines too).
struct GMARK_CSS_Compiled;
void css_compiled_keep_source_order(struct GMARK_CSS_Compiled * c);

/// The result's private part: the kept parse errors.
struct GMARK_CSS_Result_Internal {
  GMARK_Allocator allocator; ///< The one the block was made with.
  size_t count;              ///< Errors kept.
  size_t dropped;            ///< Errors raised and not kept.
  GMARK_CSS_Error errors[];  ///< `count` of them.
};

/// The tree's private part: its memory.
struct GMARK_CSS_Tree_Internal {
  css_arena arena; ///< Every node, string and array of the tree.
  GCU_Atomic_Int refs; ///< Owners: 1 when made; gmark_css_tree_retain() adds one, gmark_css_tree_free() releases one.
};

/// Fill a result from a finished context (status, counts, errors). Returns
/// the status (GMARK_CSS_E_OOM if the error list could not be allocated). With
/// `ctx->map` the positions of the errors and of a failure are moved into the
/// source bytes.
GMARK_CSS_Status css_finish_result(css_ctx * ctx, GMARK_CSS_Result * result,
    size_t input_bytes);

/**
 * Parse text that was decoded from bytes. `text` is UTF-8 of `length` bytes,
 * `kind` names the entry point, and `info` says where the text came from: the
 * tree's spans and the result's positions are moved into the bytes, and the
 * result reports the encoding. The input limit is the caller's to apply to the
 * source (`info->source_length`); it is not applied to `length`. `work` (if
 * not NULL) receives the units of work (css_ctx::work).
 */
GMARK_CSS_Status css_parse_decoded(GMARK_CSS_Tree_Kind kind, const char * text,
    size_t length, const GMARK_CSS_Parse_Options * options, const css_srcinfo * info,
    GMARK_CSS_Tree ** out, GMARK_CSS_Result * result, size_t * work);

/// A result for a byte parse that was refused before any text existed (the
/// input is longer than the limit, memory ran out while reading): the status
/// and the byte offset of the failure, with the encoding if one was chosen.
void css_refused_result(const GMARK_CSS_Parse_Options * options, GMARK_CSS_Status status,
    size_t at, size_t line, size_t column, size_t input_bytes,
    const css_enc_info * encoding, GMARK_CSS_Result * result);

/// The decoder of byte parses: UTF-8 text and the map of where it came from,
/// built as bytes arrive in pieces of any size.
typedef struct {
  GMARK_Allocator alloc;  ///< Everything is allocated through this.
  struct GMARK_Decoder * decoder; ///< The Encoding module's.
  char * text;            ///< The decoded text.
  size_t len;             ///< Its length.
  size_t cap;             ///< Allocated.
  css_srcmap map;         ///< Where each part came from.
  GMARK_CSS_Status status; ///< OK, or OOM / INTERNAL / LIMIT_DECODED once something failed.
  size_t work;            ///< Units of work: bytes taken, decoder steps, bytes of text and map made.
  size_t src_fed;         ///< Bytes of source given so far.
  size_t max_text;        ///< Most bytes of decoded text (css_max_decoded).
  size_t max_runs;        ///< Most runs of the map (css_max_runs).
  size_t fail_at;         ///< For GMARK_CSS_E_LIMIT_DECODED: the source offset of the code point that went past.
} css_decode;

/// Begin decoding `encoding` (with byte order mark sniffing, as the Encoding
/// Standard's "decode" has it). The text and the map are bounded by the options'
/// `max_decoded_bytes` and `max_map_runs` (their defaults from `max_input_bytes`).
/// False (and `status`) on failure.
bool css_decode_begin(css_decode * d, const GMARK_CSS_Parse_Options * options, GMARK_Encoding encoding);

/// Decode `n` more bytes (and the end of the input if `final`).
bool css_decode_feed(css_decode * d, const unsigned char * bytes, size_t n, bool final);

/// Free what the decoder holds.
void css_decode_free(css_decode * d);


/// Set up a context from options.
void css_ctx_init(css_ctx * ctx, const GMARK_CSS_Parse_Options * options,
    bool keep_errors);

/// Free what a context holds, the arena included unless `keep_arena`.
void css_ctx_free(css_ctx * ctx, bool keep_arena);

/**
 * The quadratic suite's view of a parse: what gmark_css_parse_<entry>() would
 * do, with the units of work it did (see css_ctx::work) in *work. `entry` is
 * a GMARK_CSS_Tree_Kind. The tree, if any, is freed.
 */
GMARK_INTERNAL_API GMARK_CSS_Status gmark_css_parse_work(GMARK_CSS_Tree_Kind entry,
    const char * input, size_t length, const GMARK_CSS_Parse_Options * options,
    size_t * work);

/// The same for a parse of a stylesheet's bytes (gmark_css_parse_stylesheet_bytes() for
/// `kind` the stylesheet's): decoding and mapping included.
GMARK_INTERNAL_API GMARK_CSS_Status gmark_css_parse_bytes_work(GMARK_CSS_Tree_Kind kind,
    const void * bytes, size_t length, const GMARK_CSS_Bytes_Options * bytes_options,
    const GMARK_CSS_Parse_Options * options, size_t * work);

/// The same for a stream: the stylesheet in `chunk`-byte pieces (the last one
/// shorter), the work of feeding and decoding included. `bytes_options` NULL
/// reads `data` as text. `chunk` 0 is one piece.
GMARK_INTERNAL_API GMARK_CSS_Status gmark_css_stream_work(GMARK_CSS_Tree_Kind kind,
    const void * data, size_t length, size_t chunk, const GMARK_CSS_Bytes_Options * bytes_options,
    const GMARK_CSS_Parse_Options * options, size_t * work);

/// The tests' view of a stream's memory: the bytes it holds for the input (the
/// kept bytes, or the decoded text) and the bytes allocated for them.
GMARK_INTERNAL_API size_t gmark_css_stream_kept_bytes(const GMARK_CSS_Stream * stream, size_t * allocated);

/// The input limit of a parse with these options (the default if unset).
size_t css_max_input(const GMARK_CSS_Parse_Options * options);

/// Whether `kind` names one of the entry points (a GMARK_CSS_Tree_Kind).
bool css_kind_valid(GMARK_CSS_Tree_Kind kind);

/// The most bytes of decoded text of a byte parse: `max_decoded_bytes`, or 3 times the input limit.
size_t css_max_decoded(const GMARK_CSS_Parse_Options * options);

/// The most runs of the offset map of a byte parse: `max_map_runs`, or the input limit.
size_t css_max_runs(const GMARK_CSS_Parse_Options * options);

/// The same for the serializer: the units of work (bytes written, nodes
/// visited) of writing `tree` to `sink`.
GMARK_INTERNAL_API GMARK_CSS_Status gmark_css_serialize_work(const GMARK_CSS_Tree * tree,
    const GMARK_CSS_Serialize_Options * options, const GMARK_Tree_Sink * sink,
    size_t * work);

/// The tests' view of css_buf_put_cp(): the UTF-8 of `cp` (U+FFFD for what is
/// not a scalar value) into `out` (at least 4 bytes), and its length; 0 if
/// the buffer could not be made.
GMARK_INTERNAL_API size_t gmark_css_encode_cp(uint32_t cp, char * out);

/// CSSOM's spelling of a <number> (or an <integer>) into `out`, which must hold 330 bytes: the shortest digits
/// that round back, base ten, no exponent, rounded as css_shown_decimals() says; a NaN is "0" and an infinity the
/// largest double. An integer has every digit. Not NUL-terminated; returns the length.
GMARK_INTERNAL_API size_t css_cssom_number(double v, bool integer, char * out);

/// css_cssom_number() of a number of a color, of an easing function or of path data, which keep six significant digits
/// for smaller numbers than the others do (css_shown_decimals()).
size_t css_cssom_number_small(double v, char * out);

/// css_cssom_number() of a number the page wrote as one, which has an exponent below 1e-9 (css_shown_tiny()); not of the result of a calculation.
GMARK_INTERNAL_API size_t css_cssom_number_written(double v, char * out);

/// The decimals a number is shown with. `digits` are its `count` digits from the first that is not zero, `point` of them
/// before the decimal point (negative: that many zeros follow the point first).
int css_shown_decimals(const char * digits, size_t count, int64_t point, bool small);

/// The text a number below 1e-9 is shown with (`1.23457e-10`), into `out` (at least 16 bytes); its length, or 0 for a number
/// that is not one of those. The digits are as css_shown_decimals() has them. Not for a color, an easing or path data.
size_t css_shown_tiny(const char * digits, size_t count, int64_t point, bool negative, char * out);

/// @name The pieces of SVG path data and number lists (css_grammar_match.c)
/// @{
GMARK_INTERNAL_API bool css_svg_is_space(char c);
/// White space, then at most one comma and white space: whether a comma was there.
GMARK_INTERNAL_API bool css_svg_separator(const char ** pp, const char * end);
/// A number at *pp, which is moved past it; false when there is none or it is not finite.
GMARK_INTERNAL_API bool css_svg_number(const char ** pp, const char * end, double * out);
/// The length of the longest beginning of the data that is path data, up to its last complete command: all of it, less trailing white space, when it has no fault.
GMARK_INTERNAL_API size_t css_svg_path_prefix(const char * s, size_t n);
/// @}

/// Copy a NUL-terminated name into a fixed buffer, cut to fit and always terminated (no printf: src/css does not format through the host).
static inline void css_copy_name(char * dst, size_t cap, const char * src) {
  size_t i = 0;
  if (cap == 0) {
    return;
  }
  for (; src && src[i] && i + 1 < cap; i++) {
    dst[i] = src[i];
  }
  dst[i] = '\0';
}

/// Whether `cp` is a non-ASCII ident code point (CSS Syntax 4.2).
bool css_is_non_ascii_ident(uint32_t cp);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_INTERNAL_H
