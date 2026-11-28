#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* The scripting flag decides how <noscript> is read. Nothing is ever executed. */
static void scripting(void) {
  const char * text = "<body><noscript><p>enable scripts</p></noscript>";
  GMARK_HTML_Parse_Options opts = gmark_html_parse_options_default();

  for (int flag = 0; flag < 2; flag++) {
    opts.scripting = flag != 0;
    GMARK_Tree_Document * doc = NULL;
    if (gmark_html_parse(text, strlen(text), &opts, &doc, NULL) != GMARK_HTML_OK) {
      continue;
    }
    const GMARK_Tree_Node * root = gmark_tree_document_root(doc);
    for (const GMARK_Tree_Node * n = gmark_tree_node_next_in_order(root, root, false); n;
         n = gmark_tree_node_next_in_order(root, n, false)) {
      if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT
          && gmark_tree_element_is(n, GMARK_TREE_NS_HTML, "noscript")) {
        const GMARK_Tree_Node * child = gmark_tree_node_first_child(n);
        if (gmark_tree_node_kind(child) == GMARK_TREE_KIND_TEXT) {
          printf("scripting %d: the noscript holds the text \"%s\"\n", flag, gmark_tree_node_data(child, NULL));
        }
        else {
          printf("scripting %d: the noscript holds a <%s> element\n", flag, gmark_tree_element_local_name(child));
        }
      }
    }
    gmark_tree_document_free(doc);
  }
}
