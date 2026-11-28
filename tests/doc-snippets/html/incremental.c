#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* Feed a document as it arrives. The tree is the same however the bytes are cut. */
static void incremental(void) {
  const char * pieces[] = {"<!DOCTYPE html><ti", "tle>Caf\xc3", "\xa9</title><p>a&am", "p;b"};
  GMARK_HTML_Parser * parser = NULL;
  GMARK_Tree_Document * doc = NULL;
  GMARK_HTML_Result result;

  if (gmark_html_parser_new(NULL, &parser) != GMARK_HTML_OK) {
    return;
  }
  for (size_t i = 0; i < sizeof(pieces) / sizeof(pieces[0]); i++) {
    GMARK_HTML_Status status = gmark_html_parser_feed(parser, pieces[i], strlen(pieces[i]));
    if (status != GMARK_HTML_OK) {
      printf("stopped: %s\n", gmark_html_status_string(status));
      break;                              /* every later call says the same */
    }
  }
  if (gmark_html_parser_finish(parser, &doc, &result) == GMARK_HTML_OK) {
    printf("%zu nodes, %zu bytes\n", result.node_count, result.input_bytes);
    gmark_tree_document_free(doc);
  }
  gmark_html_result_free(&result);
  gmark_html_parser_free(parser);        /* after the document, or before: it makes no difference */
}
