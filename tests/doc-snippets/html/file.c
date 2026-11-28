#include <ghoti.io/markup/html.h>
#include <stdio.h>

/* Parse a file. A path that cannot be read is an ordinary failure with a message. */
static void file(void) {
  const char * path = "doc-example.html";
  FILE * out = fopen(path, "wb");          /* something to read */
  if (!out) {
    return;
  }
  fputs("<!DOCTYPE html><title>t</title><p>hello\n", out);
  fclose(out);

  GMARK_Tree_Document * doc = NULL;
  GMARK_HTML_Result result;
  GMARK_HTML_Parse_Options opts = gmark_html_parse_options_default();
  opts.max_input_bytes = 1 << 20;         /* refuse a file over a megabyte while it is read */

  GMARK_HTML_Status status = gmark_html_parse_file(path, &opts, &doc, &result);
  if (status == GMARK_HTML_OK) {
    printf("read %zu bytes\n", result.input_bytes);
    gmark_tree_document_free(doc);
  }
  else {
    printf("%s: %s\n", gmark_html_status_string(status), result.message);
  }
  gmark_html_result_free(&result);

  remove(path);
  status = gmark_html_parse_file(path, NULL, &doc, &result);   /* gone now */
  printf("%s: %s\n", gmark_html_status_string(status), result.message);
  gmark_html_result_free(&result);
}
