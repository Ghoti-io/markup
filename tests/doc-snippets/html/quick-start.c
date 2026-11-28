#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* Parse a document, say how it was read, and print its title. */
static void quick_start(void) {
  const char * text = "<!DOCTYPE html><title>Hi</title><p class=a>one<p>two</b>";
  GMARK_Tree_Document * doc = NULL;
  GMARK_HTML_Result result;

  if (gmark_html_parse(text, strlen(text), NULL, &doc, &result) != GMARK_HTML_OK) {
    fprintf(stderr, "not parsed: %s\n", result.message);
    gmark_html_result_free(&result);
    return;
  }

  const char * mode = result.mode == GMARK_TREE_MODE_NO_QUIRKS ? "no-quirks"
      : result.mode == GMARK_TREE_MODE_LIMITED_QUIRKS ? "limited-quirks" : "quirks";
  printf("%s mode, %zu parse errors, read as %s\n", mode,
      gmark_html_result_error_count(&result), result.encoding);

  /* The title is the text of the first element of that name. */
  const GMARK_Tree_Node * root = gmark_tree_document_root(doc);
  for (const GMARK_Tree_Node * n = gmark_tree_node_next_in_order(root, root, false); n;
       n = gmark_tree_node_next_in_order(root, n, false)) {
    if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT
        && gmark_tree_element_is(n, GMARK_TREE_NS_HTML, "title")) {
      char * title = NULL;
      if (gmark_tree_node_text_content(n, NULL, &title, NULL) == GMARK_TREE_OK) {
        printf("title: %s\n", title);
        gmark_tree_string_free(NULL, title);
      }
      break;
    }
  }

  gmark_html_result_free(&result);   /* the result and the document are separate */
  gmark_tree_document_free(doc);
}
