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
 * Status names, default options and error handling for the XML parser.
 */

#include <ghoti.io/markup/macros.h>

#include <string.h>

#include "xml_internal.h"

const char * gmark_xml_status_string(GMARK_XML_Status status) {
  switch (status) {
    case GMARK_XML_OK:
      return "ok";
    case GMARK_XML_E_INVALID:
      return "invalid argument";
    case GMARK_XML_E_OOM:
      return "out of memory";
    case GMARK_XML_E_SYNTAX:
      return "not well-formed";
    case GMARK_XML_E_UNEXPECTED_EOF:
      return "unexpected end of input";
    case GMARK_XML_E_UTF8:
      return "invalid UTF-8";
    case GMARK_XML_E_CHARACTER:
      return "character not allowed in XML";
    case GMARK_XML_E_MISMATCHED_TAG:
      return "end tag does not match its start tag";
    case GMARK_XML_E_DUPLICATE_ATTRIBUTE:
      return "duplicate attribute";
    case GMARK_XML_E_ENTITY:
      return "undefined entity";
    case GMARK_XML_E_NAMESPACE:
      return "namespace error";
    case GMARK_XML_E_DOCTYPE:
      return "malformed document type declaration";
    case GMARK_XML_E_UNSUPPORTED_ENCODING:
      return "unsupported encoding";
    case GMARK_XML_E_UNSUPPORTED_VERSION:
      return "unsupported XML version";
    case GMARK_XML_E_LIMIT_INPUT:
      return "input too long";
    case GMARK_XML_E_LIMIT_DEPTH:
      return "nesting too deep";
    case GMARK_XML_E_LIMIT_ATTRIBUTES:
      return "too many attributes";
    case GMARK_XML_E_LIMIT_VALUE:
      return "attribute value too long";
    case GMARK_XML_E_LIMIT_NAME:
      return "name too long";
    case GMARK_XML_E_LIMIT_NODES:
      return "too many nodes";
    case GMARK_XML_E_LIMIT_NAMESPACES:
      return "too many namespace declarations in scope";
    case GMARK_XML_E_INVALID_SEQUENCE:
      return "invalid byte sequence for the document's encoding";
    case GMARK_XML_E_ENCODING_MISMATCH:
      return "declared encoding does not match the document";
    case GMARK_XML_E_INCOMPLETE:
      return "more input is needed";
    case GMARK_XML_E_STATE:
      return "wrong state for this call";
    case GMARK_XML_E_WRITE:
      return "output refused";
    case GMARK_XML_E_UNREPRESENTABLE:
      return "no XML spelling for this";
    case GMARK_XML_E_NAME:
      return "not an XML name";
    case GMARK_XML_E_LIMIT_OUTPUT:
      return "output too long";
    case GMARK_XML_E_XHTML:
      return "not the same tree for an HTML parser";
    case GMARK_XML_E_UNSUPPORTED_MODE:
      return "requested XML mode is not implemented";
    case GMARK_XML_E_LIMIT_EXTERNAL_SOURCE:
      return "external source too large";
    case GMARK_XML_E_LIMIT_EXTERNAL_TOTAL:
      return "external input too large in total";
    case GMARK_XML_E_LIMIT_EXPANSION:
      return "entity expansion too large";
    case GMARK_XML_E_LIMIT_ENTITY_DEPTH:
      return "entity nesting too deep";
    case GMARK_XML_E_LIMIT_REFERENCES:
      return "too many XML references";
    case GMARK_XML_E_LIMIT_DECLARATIONS:
      return "too many DTD declarations";
    case GMARK_XML_E_LIMIT_WORK:
      return "XML parser work limit exceeded";
    case GMARK_XML_E_RESOLVER:
      return "external resource resolver failed";
    case GMARK_XML_E_CANCELLED:
      return "external resource read cancelled";
    case GMARK_XML_E_UNAVAILABLE_RESOURCE:
      return "external entity resource unavailable";
    case GMARK_XML_E_LIMIT_AMPLIFICATION:
      return "entity amplification too large";
  }
  return "unknown status";
}

GMARK_XML_Status xml_validate_dtd_options(
    const GMARK_XML_Parse_Options * options, GMARK_XML_Error * err) {
  const GMARK_XML_DTD_Mode mode = options ? options->dtd_mode : GMARK_XML_DTD_OFF;
  const GMARK_XML_DTD_External_Policy policy = options
      ? options->dtd_external_policy : GMARK_XML_DTD_EXTERNAL_DENY;
  const GMARK_XML_External_Access access = options
      ? options->external_access : GMARK_XML_EXTERNAL_ACCESS_DENY;
  GMARK_XML_Status status = GMARK_XML_OK;
  const char * message = NULL;

  if (mode != GMARK_XML_DTD_OFF && mode != GMARK_XML_DTD_PROCESS
      && mode != GMARK_XML_DTD_VALIDATE) {
    status = GMARK_XML_E_INVALID;
    message = "invalid DTD mode";
  }
  else if (policy != GMARK_XML_DTD_EXTERNAL_DENY
      && policy != GMARK_XML_DTD_EXTERNAL_SKIP) {
    status = GMARK_XML_E_INVALID;
    message = "invalid external entity policy";
  }
  else if (access != GMARK_XML_EXTERNAL_ACCESS_DENY
      && access != GMARK_XML_EXTERNAL_ACCESS_ALLOW) {
    status = GMARK_XML_E_INVALID;
    message = "invalid external access policy";
  }
  else if (access == GMARK_XML_EXTERNAL_ACCESS_ALLOW
      && mode == GMARK_XML_DTD_OFF) {
    status = GMARK_XML_E_INVALID;
    message = "external access requires DTD processing mode";
  }
  else if (policy == GMARK_XML_DTD_EXTERNAL_SKIP
      && mode != GMARK_XML_DTD_PROCESS) {
    status = GMARK_XML_E_INVALID;
    message = "external entity skip policy requires DTD processing mode";
  }
  if (err && status != GMARK_XML_OK) {
    memset(err, 0, sizeof(*err));
    err->code = status;
    err->message = message;
    err->line = 1;
    err->column = 1;
  }
  return status;
}

GMARK_XML_Parse_Options gmark_xml_parse_options_default(void) {
  GMARK_XML_Parse_Options opts;
  memset(&opts, 0, sizeof(opts));
  opts.max_input_bytes = XML_DEFAULT_MAX_INPUT;
  opts.max_depth = XML_DEFAULT_MAX_DEPTH;
  opts.max_attributes = XML_DEFAULT_MAX_ATTRIBUTES;
  opts.max_attribute_bytes = XML_DEFAULT_MAX_ATTRIBUTE_BYTES;
  opts.max_name_bytes = XML_DEFAULT_MAX_NAME_BYTES;
  opts.max_nodes = XML_DEFAULT_MAX_NODES;
  opts.max_namespaces = XML_DEFAULT_MAX_NAMESPACES;
  opts.max_external_source_bytes = XML_DEFAULT_MAX_EXTERNAL_SOURCE_BYTES;
  opts.max_external_bytes = XML_DEFAULT_MAX_EXTERNAL_BYTES;
  opts.max_expanded_bytes = XML_DEFAULT_MAX_EXPANDED_BYTES;
  opts.max_amplification = XML_DEFAULT_MAX_AMPLIFICATION;
  opts.amplification_threshold = XML_DEFAULT_AMPLIFICATION_THRESHOLD;
  opts.max_entity_depth = XML_DEFAULT_MAX_ENTITY_DEPTH;
  opts.max_references = XML_DEFAULT_MAX_REFERENCES;
  opts.max_declarations = XML_DEFAULT_MAX_DECLARATIONS;
  opts.max_total_work = XML_DEFAULT_MAX_TOTAL_WORK;
  opts.max_validation_work = XML_DEFAULT_MAX_VALIDATION_WORK;
  opts.max_validation_memory = XML_DEFAULT_MAX_VALIDATION_MEMORY;
  opts.max_validation_diagnostics = XML_DEFAULT_MAX_VALIDATION_DIAGNOSTICS;
  opts.max_pull_queue_bytes = XML_DEFAULT_MAX_PULL_QUEUE_BYTES;
  opts.max_pull_queue_events = XML_DEFAULT_MAX_PULL_QUEUE_EVENTS;
  return opts;
}

void gmark_xml_error_free(GMARK_XML_Error * err) {
  if (err) {
    memset(err, 0, sizeof(*err));
  }
}

/* ---- failing ------------------------------------------------------------ */

GMARK_XML_Status xml_fail_at(xml_ctx * p, GMARK_XML_Status code,
    const char * message, const GMARK_Tree_Location * where) {
  /* The first failure wins: an error path that unwinds through callers must
     not replace the position of the thing that actually went wrong. */
  if (p->err.code == GMARK_XML_OK) {
    p->err.code = code;
    p->err.message = message;
    p->err.byte_offset = where->offset;
    p->err.line = where->line;
    p->err.column = where->column;
    p->err.source_id = where->source_id;
    p->err.reference_source_id = where->reference_source_id;
    p->err.raw_byte_offset = where->raw_offset;
    p->err.has_raw_byte_offset = where->has_raw_offset;
    const size_t retained = p->source_count > 32 ? 32 : p->source_count;
    const size_t first = p->source_count - retained;
    p->err.reference_trail_count = (uint8_t)retained;
    p->err.reference_trail_truncated = first != 0;
    for (size_t i = 0; i < retained; i++) {
      p->err.reference_trail[i] = p->sources[first + i].source_id;
    }
  }
  return p->err.code;
}

GMARK_Tree_Location xml_here(const xml_ctx * p) {
  GMARK_Tree_Location here;
  memset(&here, 0, sizeof(here));
  here.offset = p->base + p->pos;
  here.line = p->line;
  here.column = p->column;
  if (p->source_count != 0) {
    const xml_source_frame * source = &p->sources[p->source_count - 1];
    here.source_id = source->source_id;
    here.reference_source_id = source->reference_source_id;
  }
  else {
    here.source_id = 1;
  }
  return here;
}

GMARK_XML_Status xml_fail(
    xml_ctx * p, GMARK_XML_Status code, const char * message) {
  const GMARK_Tree_Location here = xml_here(p);
  return xml_fail_at(p, code, message, &here);
}

GMARK_XML_Status xml_unexpected(xml_ctx * p, const char * message) {
  uint32_t cp = 0;
  size_t bytes = 0;
  switch (xml_decode(p, p->pos, &cp, &bytes)) {
    case XML_CHAR_EOF:
      return xml_fail(p, GMARK_XML_E_UNEXPECTED_EOF, "unexpected end of input");
    case XML_CHAR_BAD_UTF8:
    {
      GMARK_Tree_Location where = xml_here(p);
      /* UTF-8 decoding preserves byte positions, including the BOM base. */
      where.raw_offset = where.offset;
      where.has_raw_offset = true;
      return xml_fail_at(p, GMARK_XML_E_UTF8, "invalid UTF-8", &where);
    }
    case XML_CHAR_FORBIDDEN:
    case XML_CHAR_RESTRICTED:
      return xml_fail(p, GMARK_XML_E_CHARACTER, "character not allowed in XML");
    case XML_CHAR_OK:
      break;
  }
  return xml_fail(p, GMARK_XML_E_SYNTAX, message);
}

GMARK_XML_Status xml_from_markup(xml_ctx * p, GMARK_Tree_Status status) {
  switch (status) {
    case GMARK_TREE_OK:
      return GMARK_XML_OK;
    case GMARK_TREE_E_OOM:
      return xml_fail(p, GMARK_XML_E_OOM, "out of memory");
    case GMARK_TREE_E_LIMIT:
      return xml_fail(p, GMARK_XML_E_LIMIT_NODES, "too many nodes");
    default:
      /* Not reachable: the parser checks everything the tree checks before it
         asks. If one ever is, it is a defect here, and the honest report is
         that the input could not be turned into a tree. */
      return xml_fail(p, GMARK_XML_E_INVALID, "the tree refused a node");
  }
}

GMARK_XML_Status xml_charge(xml_ctx * p, size_t * counter, size_t limit,
    size_t amount, GMARK_XML_Status code, const char * message) {
  if (*counter > limit || amount > SIZE_MAX - *counter
      || amount > limit - *counter) {
    return xml_fail(p, code, message);
  }
  *counter += amount;
  return GMARK_XML_OK;
}

GMARK_XML_Status xml_charge_work(xml_ctx * p, size_t amount) {
  const size_t limit = p->max_total_work != 0
      ? p->max_total_work : XML_DEFAULT_MAX_TOTAL_WORK;
  return xml_charge(p, &p->total_work, limit, amount,
      GMARK_XML_E_LIMIT_WORK, "XML parser work limit exceeded");
}

static size_t saturating_add(size_t a, size_t b) {
  return a > SIZE_MAX - b ? SIZE_MAX : a + b;
}

static size_t saturating_mul(size_t a, size_t b) {
  return a != 0 && b > SIZE_MAX / a ? SIZE_MAX : a * b;
}

/* The amplified size is what the expansion made (replacement bytes) and how
   often it entered something to make it (references, at a fixed cost each);
   the input is what the caller gave. Both counters already exist and are
   carried back from every nested context, so the check reads them fresh
   wherever either is charged. */
static int amplification_exceeded(const xml_ctx * p, size_t pending) {
  const size_t factor = p->max_amplification != 0
      ? p->max_amplification : XML_DEFAULT_MAX_AMPLIFICATION;
  const size_t threshold = p->amplification_threshold != 0
      ? p->amplification_threshold : XML_DEFAULT_AMPLIFICATION_THRESHOLD;
  const size_t amplified = saturating_add(saturating_add(p->expanded_bytes,
      pending), saturating_mul(p->references,
          XML_AMPLIFICATION_REFERENCE_BYTES));
  if (amplified <= threshold) return 0;
  const size_t input = saturating_add(p->input_bytes, p->external_bytes);
  return amplified > saturating_mul(input, factor);
}

GMARK_XML_Status xml_check_amplification(xml_ctx * p) {
  return amplification_exceeded(p, 0)
      ? xml_fail(p, GMARK_XML_E_LIMIT_AMPLIFICATION,
          "entity amplification limit exceeded")
      : GMARK_XML_OK;
}

GMARK_XML_Status xml_preflight_expansion(xml_ctx * p, size_t amount,
    const GMARK_Tree_Location * at) {
  const size_t limit = p->max_expanded_bytes != 0
      ? p->max_expanded_bytes : XML_DEFAULT_MAX_EXPANDED_BYTES;
  if (p->expanded_bytes > limit || amount > limit - p->expanded_bytes)
    return xml_fail_at(p, GMARK_XML_E_LIMIT_EXPANSION,
        "entity expansion byte limit exceeded", at);
  if (amplification_exceeded(p, amount))
    return xml_fail_at(p, GMARK_XML_E_LIMIT_AMPLIFICATION,
        "entity amplification limit exceeded", at);
  return GMARK_XML_OK;
}

GMARK_XML_Status xml_charge_expansion(xml_ctx * p, size_t amount) {
  const size_t limit = p->max_expanded_bytes != 0
      ? p->max_expanded_bytes : XML_DEFAULT_MAX_EXPANDED_BYTES;
  const GMARK_XML_Status status = xml_charge(p, &p->expanded_bytes, limit,
      amount, GMARK_XML_E_LIMIT_EXPANSION,
      "entity expansion byte limit exceeded");
  return status != GMARK_XML_OK ? status : xml_check_amplification(p);
}

GMARK_XML_Status xml_charge_reference(xml_ctx * p) {
  const size_t limit = p->max_references != 0
      ? p->max_references : XML_DEFAULT_MAX_REFERENCES;
  const GMARK_XML_Status status = xml_charge(p, &p->references, limit, 1,
      GMARK_XML_E_LIMIT_REFERENCES, "XML reference limit exceeded");
  return status != GMARK_XML_OK ? status : xml_check_amplification(p);
}

GMARK_XML_Write_Options gmark_xml_write_options_default(void) {
  GMARK_XML_Write_Options opts;
  memset(&opts, 0, sizeof(opts));
  opts.xml_declaration = GMARK_XML_DECLARATION_AUTO;
  opts.encoding = GMARK_XML_OUTPUT_UTF8;
  opts.max_depth = XML_WRITE_DEFAULT_MAX_DEPTH;
  opts.max_output_bytes = XML_WRITE_DEFAULT_MAX_OUTPUT;
  opts.max_dtd_work = XML_DEFAULT_MAX_VALIDATION_WORK;
  opts.byte_order_mark = GMARK_XML_BOM_AUTO;
  return opts;
}
