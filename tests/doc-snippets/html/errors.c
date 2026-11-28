#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* A document that is wrong in three ways still has a tree. The mistakes are in the result. */
static void errors(void) {
  const char * text = "<p>one<b>two</p>\n</i><p a=1 a=2>";
  GMARK_Tree_Document * doc = NULL;
  GMARK_HTML_Result result;
  GMARK_HTML_Parse_Options opts = gmark_html_parse_options_default();
  opts.max_errors = 4;                   /* keep the first four, count the rest */

  if (gmark_html_parse(text, strlen(text), &opts, &doc, &result) == GMARK_HTML_OK) {
    for (size_t i = 0; i < gmark_html_result_error_count(&result); i++) {
      GMARK_HTML_Error e;
      if (gmark_html_result_error_at(&result, i, &e)) {
        printf("%zu:%zu (byte %zu) %s\n", e.line, e.column, e.byte_offset, e.name);
      }
    }
    printf("and %zu more\n", gmark_html_result_errors_dropped(&result));
    gmark_tree_document_free(doc);
  }
  gmark_html_result_free(&result);
}
