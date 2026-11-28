#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* What `td.innerHTML = "<p>x</p>y"` builds, and moving it into another document. */
static void fragment(void) {
  GMARK_HTML_Fragment_Context context;
  memset(&context, 0, sizeof(context));
  context.ns = GMARK_HTML_NS_HTML;
  context.local_name = "td";

  const char * text = "<p>x</p>y";
  GMARK_Tree_Document * scratch = NULL;     /* owns the fragment */
  GMARK_Tree_Node * fragment = NULL;
  if (gmark_html_parse_fragment(&context, text, strlen(text), NULL, &scratch, &fragment, NULL)
      != GMARK_HTML_OK) {
    return;
  }
  printf("%zu children\n", gmark_tree_node_child_count(fragment));

  /* A page of your own to put it in. */
  const char * html = "<table><tr><td id=t>";
  GMARK_Tree_Document * page = NULL;
  if (gmark_html_parse(html, strlen(html), NULL, &page, NULL) == GMARK_HTML_OK) {
    const GMARK_Tree_Node * root = gmark_tree_document_root(page);
    GMARK_Tree_Node * cell = NULL;
    for (GMARK_Tree_Node * n = gmark_tree_node_next_in_order(root, root, false); n && !cell;
         n = gmark_tree_node_next_in_order(root, n, false)) {
      if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT
          && gmark_tree_element_is(n, GMARK_TREE_NS_HTML, "td")) {
        cell = n;
      }
    }
    GMARK_Tree_Node * copy = NULL;
    /* Clone the fragment into the page, then insert the copy: a fragment inserts its children. */
    if (cell && gmark_tree_clone(page, fragment, true, &copy) == GMARK_TREE_OK
        && gmark_tree_append_child(cell, copy) == GMARK_TREE_OK) {
      printf("the cell now has %zu children\n", gmark_tree_node_child_count(cell));
    }
    gmark_tree_document_free(page);
  }
  gmark_tree_document_free(scratch);       /* and the fragment is gone with it */
}
