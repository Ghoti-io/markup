#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* Limits keep untrusted input in bounds. Hitting one is a failure with a status of its own. */
static void limits(void) {
  const char * text = "<div><div><div><div><div>deep";
  GMARK_HTML_Parse_Options opts = gmark_html_parse_options_default();
  GMARK_Tree_Document * doc = NULL;
  GMARK_HTML_Result result;

  opts.max_open_elements = 4;            /* html, body and two more */
  GMARK_HTML_Status status = gmark_html_parse(text, strlen(text), &opts, &doc, &result);
  if (status == GMARK_HTML_E_LIMIT_DEPTH) {
    printf("refused: %s\n", result.message);   /* and there is no document to free */
  }
  gmark_html_result_free(&result);

  opts.max_open_elements = 0;            /* 0 is the default, 512; it is never "no limit" */
  status = gmark_html_parse(text, strlen(text), &opts, &doc, &result);
  if (status == GMARK_HTML_OK) {
    printf("accepted under the default limit\n");
    gmark_tree_document_free(doc);
  }
  gmark_html_result_free(&result);
}
