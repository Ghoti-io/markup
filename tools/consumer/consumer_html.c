/* SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.  An out-of-tree consumer: it includes one public header
 * family through the installed include path and links through pkg-config (tools/consumer/run.sh). */
#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const char * text = "<!DOCTYPE html><title>Hi</title><p class=a>one<p>two</b>";
  GMARK_Tree_Document * doc = NULL;
  GMARK_HTML_Result result;
  if (gmark_html_parse(text, strlen(text), NULL, &doc, &result) != GMARK_HTML_OK) {
    fprintf(stderr, "parse: %s\n", result.message);
    gmark_html_result_free(&result);
    return 1;
  }
  printf("%zu parse errors, read as %s\n", gmark_html_result_error_count(&result), result.encoding);
  char * out = NULL;
  size_t len = 0;
  const GMARK_Tree_Node * root = gmark_tree_document_root(doc);
  if (gmark_html_serialize_buffer(root, GMARK_HTML_SERIALIZE_CHILDREN, NULL, &out, &len, NULL) != GMARK_HTML_OK) {
    gmark_html_result_free(&result);
    gmark_tree_document_free(doc);
    return 1;
  }
  printf("%.*s\n", (int)len, out);
  gmark_html_serialize_buffer_free(doc, NULL, out);
  gmark_html_result_free(&result);
  gmark_tree_document_free(doc);
  return 0;
}
