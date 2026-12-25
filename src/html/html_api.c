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
 * The public HTML parsers: a whole buffer, a fragment, an incremental parser and (in html_file_io.c) a
 * file, over the tree builder of html_tree_internal.h.
 *
 * Every entry point is made of the same pieces, which is how "chunking never changes the answer" holds
 * for the public layer as it does for the builder: gmark_html_parse() is a parser fed once, and the
 * fragment form is the same parser made by the other constructor. What this layer adds to the builder:
 *
 * - **Encodings.** The bytes of a document are not UTF-8 until this layer has made them so. It holds back
 *   the first 1024 bytes (or the whole input, if it is shorter) and runs the standard's encoding sniffing
 *   algorithm over them (html_sniff.c): a byte order mark, the caller's certain label, the `<meta>`
 *   prescan, the caller's guess. UTF-8, the encoding nearly every document has, is then read by the
 *   tokenizer itself, byte for byte, as it has always been; every other encoding goes through the Encoding
 *   module's decoder in its replacement mode, which tells the tokenizer where in the original bytes each
 *   code point began (gmark_decoder_decode_mapped(), gmark_html_tokenizer_feed_mapped()), so that errors and
 *   locations are offsets of the bytes the caller gave. A test forces UTF-8 through that second route too
 *   and compares (html_parser_force_transcode()).
 * - **Change the encoding.** While the encoding is tentative the layer keeps the bytes it was given, until
 *   the tree builder has left the head, so that a `<meta>` which declares another encoding (the builder
 *   fails with GMARK_HTML_TREE_E_ENCODING) restarts the parse from the first byte in the declared one: a
 *   new builder and decoder, every kept byte again. The restart is invisible except in `reparsed`: it
 *   produces what a parse that began in that encoding produces. A whole-buffer parse keeps nothing, it has
 *   the caller's buffer.
 * - **The input limit**, checked here on everything fed, so a cut input and a whole one are refused by
 *   the same rule whatever the first window holds back, and counted in the bytes the caller gave.
 * - **Failure** that is sticky and a status of this API's own (a tree builder's reprocess failure,
 *   which is a defect, is E_INTERNAL), and a result that is built for success and for failure alike.
 * - The fragment context, taken by value with NUL-terminated strings and given to the builder with
 *   lengths. A fragment is characters: none of the above applies to it.
 */

#include <ghoti.io/markup/macros.h>

#include <limits.h>
#include <stdint.h>
#include <string.h>

#include "html_api_internal.h"
#include "html_sniff_internal.h"

/// The default of `max_reparse_bytes`.
#define GMARK_HTML_DEFAULT_MAX_REPARSE_BYTES ((size_t)4 * 1024 * 1024)

/// What the layer is doing with the input.
typedef enum { PH_SNIFF = 0, PH_RUN } Phase;

/// The internal verdict of one pass of bytes through the pipeline: an API status, or that the tree builder changed the encoding.
enum { ST_RESTART = -1 };

/// The incremental parser: the tree builder, a sticky failure, the first bytes of the input, and what is needed to read them in the
/// encoding that is decided.
struct GMARK_HTML_Parser {
  GMARK_Allocator allocator; ///< The caller's, copied; the parser and the builder are made with it.
  GMARK_HTML_Tree * tree;    ///< The tree builder (a fragment builder for a fragment parser). NULL until the encoding is decided.
  GMARK_HTML_Status status;  ///< The sticky failure; OK if none.
  bool fragment;             ///< Made by gmark_html_parser_new_fragment().
  bool finished;             ///< The builder has finished successfully.
  bool taken;                ///< ... and its document has been handed out.
  size_t max_input;          ///< The input limit.
  size_t fed;                ///< Bytes accepted from the caller.
  GMARK_HTML_TreeOptions topts; ///< What the builder is made with (the allocator is this parser's), but for the encoding.

  /* The caller's options, resolved. */
  GMARK_Encoding transport;  ///< `transport_encoding`: the encoding, or NONE (none given, or none recognised).
  bool transport_certain;    ///< `transport_encoding_certainty` is certain.
  bool transport_ignored;    ///< Given and recognised as nothing.
  GMARK_Encoding fallback;   ///< `default_encoding`: the encoding, or NONE.
  bool fallback_ignored;     ///< `default_encoding` was given and names no encoding.
  bool ignore_meta;          ///< `ignore_meta`: no declaration is read, and no restart happens.
  GMARK_Tree_Encoding_Source fragment_source; ///< A fragment's: CALLER if a recognised label was given, else DEFAULT.

  /* Reading. */
  Phase phase;               ///< Collecting the first bytes, or running.
  unsigned char win[GMARK_HTML_PRESCAN_BYTES]; ///< The first bytes, until there are `need` of them or the input ends.
  size_t win_len;            ///< Bytes of `win` in use.
  size_t need;               ///< Bytes the decision reads: 1024 for the prescan; 3 (the longest byte order mark) when nothing is prescanned.
  const unsigned char * whole; ///< The caller's whole input, when it was given in one piece and stays valid (gmark_html_parse()): nothing is copied.
  unsigned char * keep;      ///< Every byte fed before the one being processed, while a restart is possible (not the first window, which `win` has).
  size_t keep_len;           ///< Bytes of `keep` in use.
  size_t keep_cap;           ///< Bytes of `keep` allocated.
  size_t max_reparse;        ///< `max_reparse_bytes`, resolved (at least the prescan's window).
  bool reparse_abandoned;    ///< The bytes for a restart were let go.
  bool keep_active;          ///< A restart is possible: the encoding is tentative and the builder is still in the head.

  /* The decision, and what follows from it. */
  bool decided;              ///< The encoding is decided (the first bytes have been looked at).
  GMARK_Encoding enc;        ///< The encoding in use.
  GMARK_Tree_Encoding_Source source; ///< How it was decided.
  GMARK_HTML_Encoding_Certainty confidence; ///< How sure.
  size_t bom_length;         ///< Bytes of the byte order mark, or 0.
  bool reparsed;             ///< A restart has happened.
  bool force_transcode;      ///< Tests: read UTF-8 through the decoder too.
  bool use_decoder;          ///< The bytes go through `decoder` (and carry a source map) instead of straight to the tokenizer.
  GMARK_Decoder * decoder;   ///< The decoder of `enc`, when `use_decoder`.
  size_t * flagged;          ///< Scratch: a chunk's source map with the replacement flag in it, the form the tokenizer takes.
  size_t stream_pos;         ///< Bytes of the input the present builder has been given.
  GMARK_HTML_TreeStatus sink_status; ///< What the builder said inside the decoder's sink, if it said no.
};

/* ---- encoding labels ---------------------------------------------------- */

/// The Encoding standard's labels of UTF-8, trimmed and matched ASCII case-insensitively (declared in html_api_internal.h).
bool html_label_is_utf8(const char * label) {
  if (!label) {
    return false;
  }
  return gmark_encoding_for_label(label, strlen(label)) == GMARK_ENCODING_UTF_8;
}

/* ---- statuses ----------------------------------------------------------- */

/// The tree builder's status as the public one.
GMARK_HTML_Status html_status_from_tree(GMARK_HTML_TreeStatus status) {
  switch (status) {
    case GMARK_HTML_TREE_OK:
      return GMARK_HTML_OK;
    case GMARK_HTML_TREE_E_OOM:
      return GMARK_HTML_E_OOM;
    case GMARK_HTML_TREE_E_STATE:
      return GMARK_HTML_E_STATE;
    case GMARK_HTML_TREE_E_LIMIT_DEPTH:
      return GMARK_HTML_E_LIMIT_DEPTH;
    case GMARK_HTML_TREE_E_LIMIT_NODES:
      return GMARK_HTML_E_LIMIT_NODES;
    case GMARK_HTML_TREE_E_LIMIT_INPUT:
      return GMARK_HTML_E_LIMIT_INPUT;
    case GMARK_HTML_TREE_E_LIMIT_NAME:
      return GMARK_HTML_E_LIMIT_NAME;
    case GMARK_HTML_TREE_E_LIMIT_VALUE:
      return GMARK_HTML_E_LIMIT_VALUE;
    case GMARK_HTML_TREE_E_LIMIT_COMMENT:
      return GMARK_HTML_E_LIMIT_COMMENT;
    case GMARK_HTML_TREE_E_LIMIT_TEXT:
      return GMARK_HTML_E_LIMIT_TEXT;
    case GMARK_HTML_TREE_E_LIMIT_ATTRIBUTES:
      return GMARK_HTML_E_LIMIT_ATTRIBUTES;
    case GMARK_HTML_TREE_E_INVALID:     /* every argument was checked here, so the builder's own is a defect */
    case GMARK_HTML_TREE_E_REPROCESS:
    case GMARK_HTML_TREE_E_ENCODING:    /* handled where it can happen; anywhere else it is a defect */
      return GMARK_HTML_E_INTERNAL;
  }
  return GMARK_HTML_E_INTERNAL;
}

/* Record a failure (the first one stands) and return it. */
static GMARK_HTML_Status parser_fail(GMARK_HTML_Parser * p, GMARK_HTML_Status status) {
  if (p->status == GMARK_HTML_OK) {
    p->status = status;
  }
  return p->status;
}

static GMARK_HTML_Status parser_fail_tree(GMARK_HTML_Parser * p, GMARK_HTML_TreeStatus status) {
  return parser_fail(p, html_status_from_tree(status));
}

/* ---- the decision (the standard's encoding sniffing algorithm) --------------- */

/// The answer of the algorithm.
typedef struct {
  GMARK_Encoding encoding;                  ///< The encoding picked.
  GMARK_Tree_Encoding_Source source;      ///< How.
  GMARK_HTML_Encoding_Certainty confidence; ///< How sure.
  size_t bom_length;                        ///< Bytes of the byte order mark, or 0.
} Decision;

/// "Determining the character encoding" (13.2.3.2) over the first `n` bytes (at most 1024) of a document. `transport` is NONE for no label; `fallback` is
/// NONE for UTF-8. Never looks at more than the standard says, and is the same function for the parser and for gmark_html_sniff_encoding().
static void decide_encoding(GMARK_Encoding transport, bool transport_certain, GMARK_Encoding fallback, bool ignore_meta,
    const unsigned char * d, size_t n, Decision * out) {
  size_t bom = 0;
  /* "If the result of BOM sniffing is an encoding, return that encoding with confidence certain." */
  const GMARK_Encoding from_bom = html_bom_sniff(d, n, &bom);
  if (from_bom != GMARK_ENCODING_NONE) {
    out->encoding = from_bom;
    out->source = GMARK_TREE_ENCODING_BOM;
    out->confidence = GMARK_HTML_CERTAIN;
    out->bom_length = bom;
    return;
  }
  out->bom_length = 0;
  /* "If the transport layer specifies a character encoding, and it is supported, return that encoding with the confidence certain." */
  if (transport != GMARK_ENCODING_NONE && transport_certain) {
    out->encoding = transport;
    out->source = GMARK_TREE_ENCODING_CALLER;
    out->confidence = GMARK_HTML_CERTAIN;
    return;
  }
  /* "Optionally, prescan the byte stream to determine its encoding ... If it returns a character encoding, then return the same encoding, with
     confidence tentative." */
  if (!ignore_meta) {
    const GMARK_Encoding declared = html_prescan(d, n < GMARK_HTML_PRESCAN_BYTES ? n : GMARK_HTML_PRESCAN_BYTES);
    if (declared != GMARK_ENCODING_NONE) {
      out->encoding = declared;
      out->source = GMARK_TREE_ENCODING_DECLARATION;
      out->confidence = GMARK_HTML_TENTATIVE;
      return;
    }
  }
  /* A tentative label from the caller is the caller's guess ("information on the likely encoding"); then "an implementation-defined or
     user-specified default character encoding, with the confidence tentative". */
  out->confidence = GMARK_HTML_TENTATIVE;
  if (transport != GMARK_ENCODING_NONE) {
    out->encoding = transport;
    out->source = GMARK_TREE_ENCODING_CALLER_DEFAULT;
  }
  else if (fallback != GMARK_ENCODING_NONE) {
    out->encoding = fallback;
    out->source = GMARK_TREE_ENCODING_CALLER_DEFAULT;
  }
  else {
    out->encoding = GMARK_ENCODING_UTF_8;
    out->source = GMARK_TREE_ENCODING_DEFAULT;
  }
}

GMARK_HTML_Status gmark_html_sniff_encoding(const void * data, size_t len, const GMARK_HTML_Parse_Options * opts,
    GMARK_HTML_Sniff_Result * result) {
  if (!result) {
    return GMARK_HTML_E_INVALID;
  }
  memset(result, 0, sizeof(*result));
  const GMARK_HTML_Parse_Options o = opts ? *opts : gmark_html_parse_options_default();
  if ((!data && len != 0) || (unsigned)o.transport_encoding_certainty > (unsigned)GMARK_HTML_TENTATIVE) {
    result->status = GMARK_HTML_E_INVALID;
    return GMARK_HTML_E_INVALID;
  }
  const GMARK_Encoding transport = html_label_encoding(o.transport_encoding);
  const GMARK_Encoding fallback = html_label_encoding(o.default_encoding);
  Decision dec;
  decide_encoding(transport, o.transport_encoding_certainty == GMARK_HTML_CERTAIN, fallback, o.ignore_meta, data,
      len < GMARK_HTML_PRESCAN_BYTES ? len : GMARK_HTML_PRESCAN_BYTES, &dec);
  result->status = GMARK_HTML_OK;
  result->encoding = dec.encoding;
  result->encoding_name = gmark_encoding_name(dec.encoding);
  result->source = dec.source;
  result->confidence = dec.confidence;
  result->bom_length = dec.bom_length;
  result->transport_encoding_ignored = o.transport_encoding && transport == GMARK_ENCODING_NONE;
  result->default_encoding_ignored = o.default_encoding && fallback == GMARK_ENCODING_NONE;
  return GMARK_HTML_OK;
}

/* ---- making a parser ---------------------------------------------------- */

/* The context taken by value, as the builder takes it. `attrs` is the caller's scratch for the
   attribute list (freed by the caller). */
static GMARK_HTML_Status check_context(const GMARK_HTML_Fragment_Context * c) {
  if (!c || !c->local_name || c->local_name[0] == '\0' || (unsigned)c->ns > (unsigned)GMARK_HTML_NS_MATHML
      || (unsigned)c->quirks > (unsigned)GMARK_TREE_MODE_QUIRKS
      || (c->attribute_count > 0 && !c->attributes)) {
    return GMARK_HTML_E_INVALID;
  }
  for (size_t i = 0; i < c->attribute_count; i++) {
    if (!c->attributes[i].name || c->attributes[i].name[0] == '\0' || !c->attributes[i].value) {
      return GMARK_HTML_E_INVALID;
    }
  }
  return GMARK_HTML_OK;
}

/* Make a parser. `context` is NULL for a document. `errors_wanted` false keeps no parse errors. */
static GMARK_HTML_Status parser_make(const GMARK_HTML_Parse_Options * opts,
    const GMARK_HTML_Fragment_Context * context, bool errors_wanted, GMARK_HTML_Parser ** out) {
  *out = NULL;
  if (context) {
    const GMARK_HTML_Status checked = check_context(context);
    if (checked != GMARK_HTML_OK) {
      return checked;
    }
  }
  const GMARK_HTML_Parse_Options o = opts ? *opts : gmark_html_parse_options_default();
  if ((unsigned)o.transport_encoding_certainty > (unsigned)GMARK_HTML_TENTATIVE) {
    return GMARK_HTML_E_INVALID;
  }
  const GMARK_Allocator * allocator = o.allocator ? o.allocator : gmark_allocator_default();
  GMARK_HTML_Parser * p = gmark_allocator_calloc(allocator, 1, sizeof(*p));
  if (!p) {
    return GMARK_HTML_E_OOM;
  }
  p->allocator = *allocator;
  p->fragment = context != NULL;
  p->max_input = o.max_input_bytes ? o.max_input_bytes : GMARK_HTML_TOKENIZER_DEFAULT_MAX_INPUT;
  p->transport = html_label_encoding(o.transport_encoding);
  p->transport_ignored = o.transport_encoding && p->transport == GMARK_ENCODING_NONE;
  p->transport_certain = o.transport_encoding_certainty == GMARK_HTML_CERTAIN;
  p->fallback = html_label_encoding(o.default_encoding);
  p->fallback_ignored = o.default_encoding && p->fallback == GMARK_ENCODING_NONE;
  p->ignore_meta = o.ignore_meta;
  p->max_reparse = o.max_reparse_bytes == 0 ? GMARK_HTML_DEFAULT_MAX_REPARSE_BYTES
      : (o.max_reparse_bytes < GMARK_HTML_PRESCAN_BYTES ? GMARK_HTML_PRESCAN_BYTES : o.max_reparse_bytes);
  p->fragment_source = p->transport != GMARK_ENCODING_NONE ? GMARK_TREE_ENCODING_CALLER : GMARK_TREE_ENCODING_DEFAULT;
  p->phase = context ? PH_RUN : PH_SNIFF;
  /* The decision reads the whole window only when the prescan can answer; a byte order mark and a certain label need the first three bytes
     (or the whole input, if it is shorter), so a caller that knows the encoding is not made to wait for 1024. */
  p->need = (p->ignore_meta || (p->transport != GMARK_ENCODING_NONE && p->transport_certain)) ? 3 : GMARK_HTML_PRESCAN_BYTES;

  GMARK_HTML_TreeOptions * to = &p->topts;
  memset(to, 0, sizeof(*to));
  to->allocator = &p->allocator;
  to->max_open_elements = o.max_open_elements;
  to->max_nodes = o.max_nodes;
  to->max_input_bytes = o.max_input_bytes;
  to->max_name_bytes = o.max_name_bytes;
  to->max_value_bytes = o.max_attribute_bytes;
  to->max_comment_bytes = o.max_comment_bytes;
  to->max_text_bytes = o.max_text_bytes;
  to->max_attributes = o.max_attributes;
  to->max_errors = o.max_errors;
  to->count_errors_only = o.count_errors_only || !errors_wanted;
  to->scripting = o.scripting;
  to->declarative_shadow_roots = o.declarative_shadow_roots;

  if (!context) {
    *out = p;
    return GMARK_HTML_OK;
  }

  GMARK_HTML_Attribute * attrs = NULL;
  if (context->attribute_count > 0) {
    if (context->attribute_count > SIZE_MAX / sizeof(*attrs)) {
      gmark_allocator_free(&p->allocator, p);
      return GMARK_HTML_E_OOM;
    }
    attrs = gmark_allocator_malloc(&p->allocator, context->attribute_count * sizeof(*attrs));
    if (!attrs) {
      gmark_allocator_free(&p->allocator, p);
      return GMARK_HTML_E_OOM;
    }
    for (size_t i = 0; i < context->attribute_count; i++) {
      attrs[i].name = context->attributes[i].name;
      attrs[i].name_length = strlen(context->attributes[i].name);
      attrs[i].value = context->attributes[i].value;
      attrs[i].value_length = strlen(context->attributes[i].value);
    }
  }
  GMARK_HTML_FragmentContext fc;
  memset(&fc, 0, sizeof(fc));
  fc.ns = context->ns;
  fc.local_name = context->local_name;
  fc.local_name_length = strlen(context->local_name);
  fc.attributes = attrs;
  fc.attribute_count = context->attribute_count;
  fc.form_ancestor = context->form_ancestor;
  fc.quirks = context->quirks;
  fc.scripting = o.scripting;
  GMARK_HTML_TreeStatus ts = GMARK_HTML_TREE_OK;
  p->tree = gmark_html_tree_new_fragment(to, &fc, &ts);
  gmark_allocator_free(&p->allocator, attrs);
  if (!p->tree) {
    const GMARK_HTML_Status s = html_status_from_tree(ts);
    gmark_allocator_free(&p->allocator, p);
    return s;
  }
  *out = p;
  return GMARK_HTML_OK;
}

GMARK_HTML_Status gmark_html_parser_new(
    const GMARK_HTML_Parse_Options * opts, GMARK_HTML_Parser ** out) {
  if (!out) {
    return GMARK_HTML_E_INVALID;
  }
  return parser_make(opts, NULL, true, out);
}

GMARK_HTML_Status gmark_html_parser_new_fragment(const GMARK_HTML_Fragment_Context * context,
    const GMARK_HTML_Parse_Options * opts, GMARK_HTML_Parser ** out) {
  if (!out) {
    return GMARK_HTML_E_INVALID;
  }
  if (!context) {
    *out = NULL;
    return GMARK_HTML_E_INVALID;
  }
  return parser_make(opts, context, true, out);
}

/// Tests: read UTF-8 through the decoder and the source map too (declared in html_api_internal.h).
GMARK_HTML_Status html_parser_force_transcode(GMARK_HTML_Parser * p) {
  if (!p) {
    return GMARK_HTML_E_INVALID;
  }
  if (p->fed != 0 || p->decided || p->status != GMARK_HTML_OK) {
    return GMARK_HTML_E_STATE; /* (it is a choice of how the first byte is read) */
  }
  p->force_transcode = true;
  return GMARK_HTML_OK;
}

/// Tests: the bytes the parser is keeping for a restart (declared in html_api_internal.h).
size_t html_parser_kept_bytes(const GMARK_HTML_Parser * p) {
  return p ? p->win_len * (p->phase == PH_SNIFF ? 1 : 0) + p->keep_len : 0;
}

/* Drop the builder and the decoder (a restart makes new ones; the parser's free ends with it). */
static void pipeline_free(GMARK_HTML_Parser * p) {
  gmark_html_tree_free(p->tree);
  p->tree = NULL;
  gmark_decoder_free(p->decoder);
  p->decoder = NULL;
  gmark_allocator_free(&p->allocator, p->flagged);
  p->flagged = NULL;
}

void gmark_html_parser_free(GMARK_HTML_Parser * p) {
  if (!p) {
    return;
  }
  const GMARK_Allocator allocator = p->allocator;
  pipeline_free(p);
  gmark_allocator_free(&allocator, p->keep);
  gmark_allocator_free(&allocator, p);
}

/* ---- the pipeline: bytes to the builder ------------------------------------ */

/// Start reading in the encoding in `enc`: a builder (tentative or not as `confidence` says) and, unless the tokenizer reads the bytes itself, a decoder.
static GMARK_HTML_Status pipeline_start(GMARK_HTML_Parser * p) {
  GMARK_HTML_TreeOptions to = p->topts;
  to.encoding = (int)p->enc;
  to.encoding_tentative = p->confidence == GMARK_HTML_TENTATIVE && !p->ignore_meta;
  p->use_decoder = p->enc != GMARK_ENCODING_UTF_8 || p->force_transcode;
  if (p->use_decoder) {
    to.max_input_bytes = SIZE_MAX; /* the tokenizer counts what the decoder wrote; the input limit is on the bytes given, and is this layer's */
  }
  p->stream_pos = 0;
  p->tree = gmark_html_tree_new(&to);
  if (!p->tree) {
    return parser_fail(p, GMARK_HTML_E_OOM);
  }
  if (p->use_decoder) {
    GMARK_Decoder_Options dopts = gmark_decoder_options_default();
    dopts.allocator = &p->allocator;
    dopts.bom_sniffing = true; /* "decode": a byte order mark chooses the encoding over the one asked for (and the sniff has found the same one) */
    dopts.track_offsets = true;
    dopts.max_output_bytes = SIZE_MAX;
    const GMARK_Encoding_Status ds = gmark_decoder_new(p->enc, &dopts, &p->decoder);
    if (ds != GMARK_ENCODING_OK) {
      return parser_fail(p, ds == GMARK_ENCODING_E_OOM ? GMARK_HTML_E_OOM : GMARK_HTML_E_INTERNAL);
    }
    p->flagged = gmark_allocator_malloc(&p->allocator, GMARK_ENCODING_MAX_CHUNK * sizeof(size_t));
    if (!p->flagged) {
      return parser_fail(p, GMARK_HTML_E_OOM);
    }
  }
  return GMARK_HTML_OK;
}

/// The decoder's sink: the builder gets the chunk with its source map.
static bool sink_write(void * user, const char * bytes, size_t len, const GMARK_Encoding_Source_Map * map) {
  GMARK_HTML_Parser * p = user;
  if (len > GMARK_ENCODING_MAX_CHUNK) { /* (the decoder never gives more: the scratch is sized by its constant) */
    p->sink_status = GMARK_HTML_TREE_E_INVALID;
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    if (map->offsets[i] > GMARK_HTML_SOURCE_START_MASK) { /* (a 32-bit build, an input of hundreds of megabytes) */
      p->sink_status = GMARK_HTML_TREE_E_LIMIT_INPUT;
      return false;
    }
    p->flagged[i] = map->offsets[i] | ((size_t)map->widths[i] << GMARK_HTML_SOURCE_WIDTH_SHIFT)
        | (map->replaced[i] ? GMARK_HTML_SOURCE_REPLACED : (size_t)0);
  }
  const GMARK_HTML_TreeStatus ts = gmark_html_tree_feed_mapped(p->tree, bytes, len, p->flagged);
  if (ts != GMARK_HTML_TREE_OK) {
    p->sink_status = ts;
    return false;
  }
  return true;
}

/// A builder status after a pass: OK, the restart, or a failure of the parser.
static int tree_verdict(GMARK_HTML_Parser * p, GMARK_HTML_TreeStatus ts) {
  if (ts == GMARK_HTML_TREE_OK) {
    return GMARK_HTML_OK;
  }
  if (ts == GMARK_HTML_TREE_E_ENCODING) {
    return ST_RESTART;
  }
  return (int)parser_fail_tree(p, ts);
}

/// Give the present builder `n` bytes (and the end of the input if `final`). ST_RESTART when it asks to change the encoding.
static int process(GMARK_HTML_Parser * p, const unsigned char * bytes, size_t n, bool final) {
  if (p->use_decoder) {
    if (n > 0 || final) {
      const GMARK_Encoding_Mapped_Sink sink = {sink_write, p};
      p->sink_status = GMARK_HTML_TREE_OK;
      const GMARK_Encoding_Status ds = gmark_decoder_decode_mapped(p->decoder, bytes, n, final, &sink, NULL);
      if (ds == GMARK_ENCODING_E_WRITE) {
        return tree_verdict(p, p->sink_status);
      }
      if (ds != GMARK_ENCODING_OK) {
        return (int)parser_fail(p, ds == GMARK_ENCODING_E_OOM ? GMARK_HTML_E_OOM : GMARK_HTML_E_INTERNAL);
      }
    }
    p->stream_pos += n;
    if (final) {
      return tree_verdict(p, gmark_html_tree_finish_mapped(p->tree, p->fed));
    }
    return GMARK_HTML_OK;
  }
  /* The tokenizer reads UTF-8 itself. A byte order mark is skipped, but counted in every offset and in the limit. */
  if (p->stream_pos == 0 && p->bom_length > 0 && n >= p->bom_length) {
    const GMARK_HTML_TreeStatus ts = gmark_html_tree_skip_input(p->tree, p->bom_length);
    if (ts != GMARK_HTML_TREE_OK) {
      return tree_verdict(p, ts);
    }
    bytes += p->bom_length;
    n -= p->bom_length;
    p->stream_pos = p->bom_length;
  }
  if (n > 0) {
    const GMARK_HTML_TreeStatus ts = gmark_html_tree_feed(p->tree, bytes, n);
    if (ts != GMARK_HTML_TREE_OK) {
      return tree_verdict(p, ts);
    }
  }
  p->stream_pos += n;
  if (final) {
    return tree_verdict(p, gmark_html_tree_finish(p->tree));
  }
  return GMARK_HTML_OK;
}

/// The restart of "change the encoding": the parse begins again, in the encoding the `<meta>` declared, with certainty.
static GMARK_HTML_Status restart(GMARK_HTML_Parser * p) {
  p->enc = (GMARK_Encoding)gmark_html_tree_declared_encoding(p->tree);
  p->source = GMARK_TREE_ENCODING_DECLARATION;
  p->confidence = GMARK_HTML_CERTAIN;
  p->bom_length = 0;
  p->reparsed = true;
  pipeline_free(p);
  return pipeline_start(p);
}

/// Process `cur` (and the end of the input if `final`); on a restart, again from the first byte: the kept bytes `prev` and then `cur`.
static GMARK_HTML_Status run_bytes(GMARK_HTML_Parser * p, const unsigned char * prev, size_t prev_len,
    const unsigned char * cur, size_t cur_len, bool final) {
  int st = process(p, cur, cur_len, final);
  if (st == ST_RESTART) {
    const GMARK_HTML_Status r = restart(p);
    if (r != GMARK_HTML_OK) {
      return r;
    }
    if (p->whole) { /* the caller's buffer is every byte there is */
      st = process(p, p->whole, p->fed, final);
      return st == ST_RESTART ? parser_fail(p, GMARK_HTML_E_INTERNAL) : (GMARK_HTML_Status)st;
    }
    if (prev_len > 0) {
      st = process(p, prev, prev_len, false);
      if (st != GMARK_HTML_OK) { /* a certain encoding does not ask to change */
        return st == ST_RESTART ? parser_fail(p, GMARK_HTML_E_INTERNAL) : (GMARK_HTML_Status)st;
      }
    }
    st = process(p, cur, cur_len, final);
    if (st == ST_RESTART) {
      return parser_fail(p, GMARK_HTML_E_INTERNAL);
    }
  }
  return (GMARK_HTML_Status)st;
}

static bool keep_append(GMARK_HTML_Parser * p, const unsigned char * d, size_t n) {
  if (n == 0) {
    return true;
  }
  if (n > SIZE_MAX - p->keep_len) {
    return false;
  }
  if (p->keep_len + n > p->keep_cap) {
    size_t cap = p->keep_cap ? p->keep_cap : 4096;
    while (cap < p->keep_len + n) {
      if (cap > SIZE_MAX / 2) {
        cap = p->keep_len + n;
        break;
      }
      cap *= 2;
    }
    unsigned char * grown = gmark_allocator_realloc(&p->allocator, p->keep, cap);
    if (!grown) {
      return false;
    }
    p->keep = grown;
    p->keep_cap = cap;
  }
  memcpy(p->keep + p->keep_len, d, n);
  p->keep_len += n;
  return true;
}

/// After a pass over `cur`: keep it for a restart, or let go of everything kept if no restart can come any more.
static GMARK_HTML_Status keep_after(GMARK_HTML_Parser * p, const unsigned char * cur, size_t cur_len) {
  if (!p->keep_active) {
    return GMARK_HTML_OK;
  }
  if (gmark_html_tree_head_left(p->tree) || !gmark_html_tree_encoding_tentative(p->tree)) {
    p->keep_active = false;
    gmark_allocator_free(&p->allocator, p->keep);
    p->keep = NULL;
    p->keep_len = 0;
    p->keep_cap = 0;
    return GMARK_HTML_OK;
  }
  if (!keep_append(p, cur, cur_len)) {
    return parser_fail(p, GMARK_HTML_E_OOM);
  }
  return GMARK_HTML_OK;
}

/// Let go of the bytes kept for a restart: from here a `<meta>` is an ordinary element.
static void reparse_abandon(GMARK_HTML_Parser * p) {
  p->keep_active = false;
  p->reparse_abandoned = true;
  gmark_allocator_free(&p->allocator, p->keep);
  p->keep = NULL;
  p->keep_len = 0;
  p->keep_cap = 0;
  gmark_html_tree_stop_reparse(p->tree);
}

/// The first bytes of the input are all here (a full window, or the input has ended): decide the encoding and start reading.
static GMARK_HTML_Status decide_and_start(GMARK_HTML_Parser * p, const unsigned char * window, size_t window_len) {
  Decision d;
  decide_encoding(p->transport, p->transport_certain, p->fallback, p->ignore_meta, window, window_len, &d);
  p->enc = d.encoding;
  p->source = d.source;
  p->confidence = d.confidence;
  p->bom_length = d.bom_length;
  p->decided = true;
  p->phase = PH_RUN;
  p->keep_active = !p->whole && d.confidence == GMARK_HTML_TENTATIVE && !p->ignore_meta;
  return pipeline_start(p);
}

/* ---- feeding ------------------------------------------------------------ */

GMARK_HTML_Status gmark_html_parser_feed(GMARK_HTML_Parser * p, const void * data, size_t len) {
  if (!p) {
    return GMARK_HTML_E_INVALID;
  }
  /* A failed parser says its failure to every call, whatever the call's arguments. */
  if (p->status != GMARK_HTML_OK) {
    return p->status;
  }
  if (!data && len != 0) {
    return GMARK_HTML_E_INVALID;
  }
  if (p->finished || p->taken) {
    return GMARK_HTML_E_STATE;
  }
  if (len == 0) {
    return GMARK_HTML_OK;
  }
  if (p->fed > p->max_input || len > p->max_input - p->fed) {
    return parser_fail(p, GMARK_HTML_E_LIMIT_INPUT);
  }
  p->fed += len;
  if (p->fragment) {
    const GMARK_HTML_TreeStatus ts = gmark_html_tree_feed(p->tree, data, len);
    return ts == GMARK_HTML_TREE_OK ? GMARK_HTML_OK : parser_fail_tree(p, ts);
  }
  const unsigned char * d = data;
  if (p->phase == PH_SNIFF) {
    if (p->whole) {
      /* The caller's buffer is all of it, here for the whole call: the window is its start, and nothing is copied. */
      if (p->fed < p->need) {
        return GMARK_HTML_OK; /* the end of the input decides */
      }
      GMARK_HTML_Status st = decide_and_start(p, p->whole, p->need);
      if (st != GMARK_HTML_OK) {
        return st;
      }
      return run_bytes(p, NULL, 0, p->whole, p->fed, false);
    }
    const size_t room = p->need - p->win_len;
    const size_t take = len < room ? len : room;
    memcpy(p->win + p->win_len, d, take);
    p->win_len += take;
    if (p->win_len < p->need) {
      return GMARK_HTML_OK;
    }
    d += take;
    len -= take;
    GMARK_HTML_Status st = decide_and_start(p, p->win, p->win_len);
    if (st != GMARK_HTML_OK) {
      return st;
    }
    st = run_bytes(p, NULL, 0, p->win, p->win_len, false);
    if (st != GMARK_HTML_OK) {
      return st;
    }
    st = keep_after(p, p->win, p->win_len);
    if (st != GMARK_HTML_OK || len == 0) {
      return st;
    }
  }
  if (p->keep_active && len > p->max_reparse - p->keep_len) {
    /* The input has gone on past what may be kept for a restart. The bytes up to the limit are processed as the keeping parser processes them (so a
       `<meta>` that ends within them restarts however the input was cut), and then the rest is processed with the bytes let go. */
    const size_t room = p->max_reparse - p->keep_len;
    if (room > 0) {
      GMARK_HTML_Status st = run_bytes(p, p->keep, p->keep_len, d, room, false);
      if (st != GMARK_HTML_OK) {
        return st;
      }
      st = keep_after(p, d, room);
      if (st != GMARK_HTML_OK) {
        return st;
      }
      d += room;
      len -= room;
    }
    if (p->keep_active) {
      reparse_abandon(p);
    }
    return run_bytes(p, NULL, 0, d, len, false);
  }
  const GMARK_HTML_Status st = run_bytes(p, p->keep, p->keep_len, d, len, false);
  if (st != GMARK_HTML_OK) {
    return st;
  }
  return keep_after(p, d, len);
}

/* ---- finishing ---------------------------------------------------------- */

/* Run the end of the input through the builder, once. */
static GMARK_HTML_Status parser_complete(GMARK_HTML_Parser * p) {
  if (p->status != GMARK_HTML_OK) {
    return p->status;
  }
  if (p->finished) {
    return GMARK_HTML_OK;
  }
  if (p->fragment) {
    const GMARK_HTML_TreeStatus ts = gmark_html_tree_finish(p->tree);
    if (ts != GMARK_HTML_TREE_OK) {
      return parser_fail_tree(p, ts);
    }
    p->finished = true;
    return GMARK_HTML_OK;
  }
  GMARK_HTML_Status st;
  if (p->phase == PH_SNIFF) {
    /* The input ended before there were `need` bytes to look at: what there is, is the window, and all of the document. */
    const unsigned char * all = p->whole ? p->whole : p->win;
    const size_t n = p->whole ? p->fed : p->win_len;
    st = decide_and_start(p, all, n);
    if (st != GMARK_HTML_OK) {
      return st;
    }
    st = run_bytes(p, NULL, 0, all, n, true);
  }
  else {
    st = run_bytes(p, p->keep, p->keep_len, NULL, 0, true);
  }
  if (st != GMARK_HTML_OK) {
    return st;
  }
  p->finished = true;
  return GMARK_HTML_OK;
}

/* Fill the result for the parser's present state. */
static void parser_report(GMARK_HTML_Parser * p, GMARK_HTML_Status status, GMARK_Tree_Document * doc,
    GMARK_HTML_Result * result) {
  if (!result) {
    return;
  }
  html_result_clear(result);
  result->status = status;
  result->message = gmark_html_status_string(status);
  if (p->fragment) {
    result->encoding = "UTF-8";
    result->encoding_source = p->fragment_source;
    result->encoding_confidence = GMARK_HTML_IRRELEVANT;
  }
  else {
    Decision d;
    if (p->decided) {
      d.encoding = p->enc;
      d.source = p->source;
      d.confidence = p->confidence;
      d.bom_length = p->bom_length;
    }
    else {
      /* A failure before the encoding was decided: what the bytes so far say. */
      decide_encoding(p->transport, p->transport_certain, p->fallback, p->ignore_meta, p->whole ? p->whole : p->win,
          p->whole ? (p->fed < p->need ? p->fed : p->need) : p->win_len, &d);
    }
    result->encoding = gmark_encoding_name(d.encoding);
    result->encoding_source = d.source;
    result->encoding_confidence = d.confidence;
    result->bom_length = d.bom_length;
    result->reparsed = p->reparsed;
    result->reparse_abandoned = p->reparse_abandoned;
    /* A declaration the builder met and agreed with, or a restart, made it certain: the builder knows. */
    if (p->decided && p->tree && p->confidence == GMARK_HTML_TENTATIVE && !p->ignore_meta
        && !gmark_html_tree_encoding_tentative(p->tree)) {
      result->encoding_confidence = GMARK_HTML_CERTAIN;
    }
  }
  result->transport_encoding_ignored = p->transport_ignored;
  result->default_encoding_ignored = p->fallback_ignored;
  result->input_bytes = p->fed;
  if (doc) {
    result->mode = gmark_tree_document_mode(doc);
    result->node_count = gmark_tree_document_node_count(doc);
  }
  /* The error list is best effort after a failure: the status stands if it cannot be built. */
  html_result_set_errors(result, &p->allocator, p->tree);
}

/* The one finish: `doc_out` for a document parser, `doc_out` and `fragment_out` for a fragment. */
static GMARK_HTML_Status parser_finish(GMARK_HTML_Parser * p, bool fragment,
    GMARK_Tree_Document ** doc_out, GMARK_Tree_Node ** fragment_out, GMARK_HTML_Result * result) {
  html_result_clear(result);
  if (!p) {
    html_result_set_failure(result, GMARK_HTML_E_INVALID, NULL);
    return GMARK_HTML_E_INVALID;
  }
  if (p->status != GMARK_HTML_OK) {
    /* The sticky failure comes before any complaint about the call (the wrong kind of finish, a NULL output). */
    parser_report(p, p->status, NULL, result);
    return p->status;
  }
  if (!doc_out || (fragment && !fragment_out)) {
    html_result_set_failure(result, GMARK_HTML_E_INVALID, NULL);
    return GMARK_HTML_E_INVALID;
  }
  if (p->fragment != fragment || p->taken) {
    /* The wrong kind of finish, or a second one: not a failure of the parse, and the parser stays as it is. */
    html_result_set_failure(result, GMARK_HTML_E_STATE, NULL);
    return GMARK_HTML_E_STATE;
  }
  GMARK_HTML_Status status = parser_complete(p);
  if (status != GMARK_HTML_OK) {
    parser_report(p, status, NULL, result);
    return status;
  }
  GMARK_Tree_Document * doc = NULL;
  GMARK_Tree_Node * node = NULL;
  if (fragment) {
    node = gmark_html_tree_take_fragment(p->tree, &doc);
    if (!node || !doc) {
      status = parser_fail(p, GMARK_HTML_E_INTERNAL);
      parser_report(p, status, NULL, result);
      return status;
    }
  }
  else {
    doc = gmark_html_tree_take_document(p->tree);
    if (!doc) {
      status = parser_fail(p, GMARK_HTML_E_INTERNAL);
      parser_report(p, status, NULL, result);
      return status;
    }
    /* The encoding is recorded on the document as the XML parser records its own. */
    if (gmark_tree_document_set_encoding(doc, gmark_encoding_name(p->enc), p->source) != GMARK_TREE_OK) {
      gmark_tree_document_free(doc);
      status = parser_fail(p, GMARK_HTML_E_OOM);
      parser_report(p, status, NULL, result);
      return status;
    }
  }
  p->taken = true;
  if (result) {
    parser_report(p, GMARK_HTML_OK, doc, result);
    if (!result->internal) {
      /* The error list could not be built: a success without its report is a failure of the call. */
      gmark_tree_document_free(doc);
      p->taken = false;
      p->finished = false;
      status = parser_fail(p, GMARK_HTML_E_OOM);
      parser_report(p, status, NULL, result);
      return status;
    }
  }
  *doc_out = doc;
  if (fragment) {
    *fragment_out = node;
  }
  return GMARK_HTML_OK;
}

GMARK_HTML_Status gmark_html_parser_finish(
    GMARK_HTML_Parser * p, GMARK_Tree_Document ** out, GMARK_HTML_Result * result) {
  return parser_finish(p, false, out, NULL, result);
}

GMARK_HTML_Status gmark_html_parser_finish_fragment(GMARK_HTML_Parser * p, GMARK_Tree_Document ** doc,
    GMARK_Tree_Node ** fragment, GMARK_HTML_Result * result) {
  return parser_finish(p, true, doc, fragment, result);
}

/* ---- the whole-buffer forms --------------------------------------------- */

GMARK_HTML_Status gmark_html_parse(const void * data, size_t len, const GMARK_HTML_Parse_Options * opts,
    GMARK_Tree_Document ** out, GMARK_HTML_Result * result) {
  html_result_clear(result);
  if (!out || (!data && len != 0)) {
    html_result_set_failure(result, GMARK_HTML_E_INVALID, NULL);
    return GMARK_HTML_E_INVALID;
  }
  GMARK_HTML_Parser * p = NULL;
  const GMARK_HTML_Status made = parser_make(opts, NULL, result != NULL, &p);
  if (made != GMARK_HTML_OK) {
    html_result_set_failure(result, made, NULL);
    return made;
  }
  p->whole = data; /* valid for the whole call: a restart reads it again, and nothing is copied for one */
  GMARK_HTML_Status status = gmark_html_parser_feed(p, data, len);
  if (status == GMARK_HTML_OK) {
    status = parser_finish(p, false, out, NULL, result);
  }
  else {
    parser_report(p, status, NULL, result);
  }
  gmark_html_parser_free(p);
  return status;
}

GMARK_HTML_Status gmark_html_parse_fragment(const GMARK_HTML_Fragment_Context * context, const void * data,
    size_t len, const GMARK_HTML_Parse_Options * opts, GMARK_Tree_Document ** doc,
    GMARK_Tree_Node ** fragment, GMARK_HTML_Result * result) {
  html_result_clear(result);
  if (!context || !doc || !fragment || (!data && len != 0)) {
    html_result_set_failure(result, GMARK_HTML_E_INVALID, NULL);
    return GMARK_HTML_E_INVALID;
  }
  GMARK_HTML_Parser * p = NULL;
  const GMARK_HTML_Status made = parser_make(opts, context, result != NULL, &p);
  if (made != GMARK_HTML_OK) {
    html_result_set_failure(result, made, NULL);
    return made;
  }
  GMARK_HTML_Status status = gmark_html_parser_feed(p, data, len);
  if (status == GMARK_HTML_OK) {
    status = parser_finish(p, true, doc, fragment, result);
  }
  else {
    parser_report(p, status, NULL, result);
  }
  gmark_html_parser_free(p);
  return status;
}
