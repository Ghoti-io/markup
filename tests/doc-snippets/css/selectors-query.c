#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>
#include <ghoti.io/markup/tree/tree_query.h>
#include <stdio.h>
#include <string.h>

static void sq_print(const char * label, GMARK_Tree_Node * const * nodes, size_t count) {
  printf("%s:", label);
  for (size_t i = 0; i < count; i++) {
    GMARK_Tree_Attribute id;
    if (gmark_tree_element_get_attribute(nodes[i], NULL, "id", &id)) {
      printf(" %.*s", (int)id.value_length, id.value);
    }
  }
  printf("\n");
}

/* The queries of the DOM on a Markup document: all the elements a selector matches in document order, whether one element matches, and the nearest inclusive ancestor that does.
   A selector that is not valid is GMARK_TREE_E_SELECTOR and the result says where. */
static void selectors_query(void) {
  static const char html[] =
      "<!DOCTYPE html><ul id=list><li id=one class=x>1</li><li id=two>2</li><li id=three class=x><b id=bold>3</b></li></ul>";
  GMARK_Tree_Document * document = NULL;
  GMARK_HTML_Result parsed;
  memset(&parsed, 0, sizeof parsed);
  gmark_html_parse(html, strlen(html), NULL, &document, &parsed);
  gmark_html_result_free(&parsed);
  const GMARK_Tree_Node * root = gmark_tree_document_root(document);

  GMARK_Tree_Node ** found = NULL;
  size_t count = 0;
  gmark_tree_query_selector_all(root, "li.x", 4, NULL, &found, &count, NULL);
  sq_print("li.x", found, count);
  gmark_tree_query_free(NULL, found);

  gmark_tree_query_selector_all(root, "ul:has(> li:nth-child(odd of .x)) > li:not(.x) + li", 51, NULL, &found, &count, NULL);
  sq_print("odd .x", found, count);
  gmark_tree_query_free(NULL, found);

  GMARK_Tree_Node * bold = NULL;
  gmark_tree_query_selector(root, "b", 1, NULL, &bold, NULL);
  GMARK_Tree_Node * nearest = NULL;
  gmark_tree_closest(bold, "li", 2, NULL, &nearest, NULL);
  GMARK_Tree_Node * list[1] = {nearest};
  sq_print("closest li", list, 1);
  bool is_x = false;
  gmark_tree_matches(nearest, ".x", 2, NULL, &is_x, NULL);
  printf("matches .x: %s\n", is_x ? "yes" : "no");

  GMARK_Tree_Query_Result result;
  memset(&result, 0, sizeof result);
  const GMARK_Tree_Status status = gmark_tree_query_selector(root, "li:", 3, NULL, &bold, &result);
  printf("li: -> %s\n", status == GMARK_TREE_E_SELECTOR ? "a syntax error" : "something else");
  gmark_tree_query_result_free(&result);
  gmark_tree_document_free(document);
}
