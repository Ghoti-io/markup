#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* A file is replaced atomically: a write that fails leaves the previous one as it was. The limits are statuses of their own. */
static void serialize_file(void) {
  const char * path = "doc-example-out.html";
  const char * text = "<!DOCTYPE html><title>t</title><div><div><div>deep</div></div></div>";
  GMARK_Tree_Document * doc = NULL;
  if (gmark_html_parse(text, strlen(text), NULL, &doc, NULL) != GMARK_HTML_OK) {
    return;
  }
  const GMARK_Tree_Node * root = gmark_tree_document_root(doc);

  GMARK_HTML_Serialize_Result result;
  GMARK_HTML_Status status = gmark_html_serialize_file(root, GMARK_HTML_SERIALIZE_CHILDREN, path, NULL, &result);
  printf("%s: %zu bytes\n", gmark_html_status_string(status), result.bytes_written);

  GMARK_HTML_Serialize_Options opts = gmark_html_serialize_options_default();
  opts.max_depth = 4;                        /* html, body and two more; 0 is the default, 1024, never "none" */
  status = gmark_html_serialize_file(root, GMARK_HTML_SERIALIZE_CHILDREN, path, &opts, &result);
  printf("%s\n", gmark_html_status_string(status));

  FILE * in = fopen(path, "rb");             /* the first file is still there */
  if (in) {
    char line[200];
    printf("%s\n", fgets(line, sizeof(line), in) ? line : "");
    fclose(in);
  }
  remove(path);
  gmark_tree_document_free(doc);
}
