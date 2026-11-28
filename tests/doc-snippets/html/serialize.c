#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* Parse a fragment and write it back. The output is the standard's serialization: every attribute double quoted,
   `&`, `<`, `>` and the no-break space escaped, no end tag for a void element, and nothing left out. */
static void serialize_fragment(void) {
  const char * text = "<p class=a title='x\"y'>one &amp; two<br><b>three</p>";
  GMARK_HTML_Fragment_Context context;
  memset(&context, 0, sizeof(context));
  context.local_name = "div";

  GMARK_Tree_Document * doc = NULL;
  GMARK_Tree_Node * fragment = NULL;
  if (gmark_html_parse_fragment(&context, text, strlen(text), NULL, &doc, &fragment, NULL) != GMARK_HTML_OK) {
    return;
  }

  char * out = NULL;
  size_t length = 0;
  GMARK_HTML_Serialize_Result result;
  if (gmark_html_serialize_buffer(fragment, GMARK_HTML_SERIALIZE_CHILDREN, NULL, &out, &length, &result)
      == GMARK_HTML_OK) {
    printf("%s\n%zu bytes, %zu nodes\n", out, result.bytes_written, result.nodes_visited);
    gmark_html_serialize_buffer_free(doc, NULL, out);
  }

  /* One element, itself: `outerHTML`. */
  const GMARK_Tree_Node * p = gmark_tree_node_first_child(fragment);
  if (gmark_html_serialize_buffer(p, GMARK_HTML_SERIALIZE_OUTER, NULL, &out, &length, NULL) == GMARK_HTML_OK) {
    printf("%s\n", out);
    gmark_html_serialize_buffer_free(doc, NULL, out);
  }
  gmark_tree_document_free(doc);
}
