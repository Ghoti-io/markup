/* SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.  An out-of-tree consumer: it includes one public header
 * family through the installed include path and links through pkg-config (tools/consumer/run.sh). */
#include <ghoti.io/markup/xml.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const char * text = "<?xml version=\"1.0\"?><a xmlns:p=\"urn:p\"><p:b k=\"v\">t&amp;u</p:b><![CDATA[<c>]]><!--n--></a>";
  GMARK_Tree_Document * doc = NULL;
  GMARK_XML_Error err;
  if (gmark_xml_parse(text, strlen(text), NULL, &doc, &err) != GMARK_XML_OK) {
    fprintf(stderr, "parse: %s\n", err.message);
    return 1;
  }
  char * out = NULL;
  size_t len = 0;
  GMARK_XML_Write_Result wr;
  if (gmark_xml_write_buffer(doc, NULL, &out, &len, &wr) != GMARK_XML_OK) {
    fprintf(stderr, "write: %s\n", wr.message);
    gmark_tree_document_free(doc);
    return 1;
  }
  printf("%zu nodes, %zu bytes written: %.*s\n", gmark_tree_document_node_count(doc), len, (int)len, out);
  gmark_xml_write_buffer_free(doc, NULL, out);
  gmark_tree_document_free(doc);
  return 0;
}
