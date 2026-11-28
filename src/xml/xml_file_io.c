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
 * XML file I/O: reading a document from a file, writing one atomically.
 *
 * The same shared file layer, and the same mapping of its statuses, as
 * src/html/html_file_io.c.
 */

#include <ghoti.io/markup/macros.h>

#include <string.h>

#include "../core/file_io_internal.h"
#include "xml_internal.h"

/** Map a shared file status onto this module's codes and message. */
static GMARK_XML_Status xml_file_status(
    gmark_file_status status, const char ** message) {
  switch (status) {
  case GMARK_FILE_E_NOT_FOUND:
    *message = "No such file or directory";
    return GMARK_XML_E_INVALID;
  case GMARK_FILE_E_ACCESS:
    *message = "Permission denied opening file";
    return GMARK_XML_E_INVALID;
  case GMARK_FILE_E_OPEN:
    *message = "Failed to open file";
    return GMARK_XML_E_INVALID;
  case GMARK_FILE_E_READ:
    *message = "Failed to read file";
    return GMARK_XML_E_INVALID;
  case GMARK_FILE_E_WRITE:
    *message = "Failed to write file";
    return GMARK_XML_E_WRITE;
  case GMARK_FILE_E_OOM:
    *message = "Out of memory reading file";
    return GMARK_XML_E_OOM;
  case GMARK_FILE_E_LIMIT:
    *message = "File exceeds max_input_bytes";
    return GMARK_XML_E_LIMIT_INPUT;
  default:
    *message = "File operation failed";
    return GMARK_XML_E_INVALID;
  }
}

GMARK_XML_Status gmark_xml_parse_file(const char * path,
    const GMARK_XML_Parse_Options * opts, GMARK_Tree_Document ** out,
    GMARK_XML_Error * err) {
  if (err) {
    memset(err, 0, sizeof(*err));
  }
  if (!path || !out) {
    if (err) {
      err->code = GMARK_XML_E_INVALID;
      err->message = !path ? "Path must not be NULL" : "out must not be NULL";
      err->line = 1;
      err->column = 1;
    }
    return GMARK_XML_E_INVALID;
  }

  GMARK_XML_Parse_Options effective =
      opts ? *opts : gmark_xml_parse_options_default();
  if (!effective.base_uri) {
    effective.base_uri = path;
  }
  const GMARK_XML_Status option_status =
      xml_validate_dtd_options(&effective, err);
  if (option_status != GMARK_XML_OK) {
    return option_status;
  }
  /* The limit is applied while reading, so a file far larger than the caller
     allows is refused without being held in memory first. */
  const size_t max_bytes = effective.max_input_bytes
      ? effective.max_input_bytes : XML_DEFAULT_MAX_INPUT;

  char * data = NULL;
  size_t len = 0;
  const gmark_file_status fs =
      gmark_file_read_all(path, max_bytes, effective.allocator, &data, &len);
  if (fs != GMARK_FILE_OK) {
    const char * message = NULL;
    const GMARK_XML_Status code = xml_file_status(fs, &message);
    if (err) {
      err->code = code;
      err->message = message;
      err->line = 1;
      err->column = 1;
    }
    return code;
  }

  const GMARK_XML_Status status =
      gmark_xml_parse(data, len, &effective, out, err);
  gmark_file_free(effective.allocator, data);
  return status;
}

/* ---- writing ------------------------------------------------------------ */

typedef struct {
  const GMARK_Tree_Document * doc;
  const GMARK_XML_Write_Options * opts;
  GMARK_XML_Write_Result * result;
  GMARK_XML_Status status;
} xml_file_write_ctx;

typedef struct {
  gmark_file_write_cb write;
  void * user;
} xml_file_adapter;

/* The file layer's sink returns 0 on success; this module's returns a status. */
static GMARK_Tree_Status xml_file_sink_write(
    void * user, const char * bytes, size_t len) {
  const xml_file_adapter * adapter = user;
  return adapter->write(adapter->user, bytes, len) == 0
      ? GMARK_TREE_OK : GMARK_TREE_E_WRITE;
}

static int xml_file_emit(
    void * ctx, gmark_file_write_cb write, void * write_user) {
  xml_file_write_ctx * c = ctx;
  xml_file_adapter adapter = {write, write_user};
  const GMARK_Tree_Sink sink = {xml_file_sink_write, &adapter};
  c->status = gmark_xml_write(&sink, c->doc, c->opts, c->result);
  return c->status == GMARK_XML_OK ? 0 : 1;
}

GMARK_XML_Status gmark_xml_write_file(const char * path,
    const GMARK_Tree_Document * doc, const GMARK_XML_Write_Options * opts,
    GMARK_XML_Write_Result * result) {
  if (result) {
    memset(result, 0, sizeof(*result));
  }
  if (!path || !doc) {
    if (result) {
      result->code = GMARK_XML_E_INVALID;
      result->message = "Path and document must not be NULL";
    }
    return GMARK_XML_E_INVALID;
  }
  /* The tree is checked first, so that a refused one creates nothing and its
     refusal is not hidden behind a file error. */
  const GMARK_XML_Status checked = xml_write_check(doc, opts, result);
  if (checked != GMARK_XML_OK) {
    return checked;
  }
  xml_file_write_ctx ctx = {doc, opts, result, GMARK_XML_OK};
  const GMARK_Allocator * alloc = opts && opts->allocator
      ? opts->allocator : &doc->allocator;
  const gmark_file_status fs =
      gmark_file_write_atomic(path, alloc, xml_file_emit, &ctx);
  if (fs == GMARK_FILE_OK) {
    return GMARK_XML_OK;
  }
  /* A failure of the serializer is more specific than "write failed". */
  if (ctx.status != GMARK_XML_OK && ctx.status != GMARK_XML_E_WRITE) {
    return ctx.status;
  }
  const char * message = NULL;
  const GMARK_XML_Status code = xml_file_status(fs, &message);
  if (result) {
    result->code = code;
    result->message = message;
    result->path[0] = '\0';
  }
  return code;
}
