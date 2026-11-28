#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* A Markup document's <style> elements are the owner sheets of the scope: one sync makes the list say what the elements say, and an unchanged tree costs no walk. */
static void cssom_markup(void) {
  const char * html = "<!DOCTYPE html><html><head><style>p { color: red }</style><style type=\"text/plain\">q { }</style></head><body><style>div { width: 1px }</style></body></html>";
  GMARK_Tree_Document * markup = NULL;
  GMARK_HTML_Result result;
  memset(&result, 0, sizeof result);
  gmark_html_parse(html, strlen(html), NULL, &markup, &result);
  gmark_html_result_free(&result);

  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  config.tree_version = gmark_cssom_markup_tree_version;   /* the Markup document's generation: an edit of an element's style attribute is seen */
  config.tree_version_user = markup;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);
  GMARK_CSSOM_Scope * scope = gmark_cssom_document_scope(document);

  GMARK_CSSOM_Markup_Binding * binding = NULL;
  gmark_cssom_markup_binding_new(document, scope, markup, NULL, &binding);
  gmark_cssom_markup_sync(binding, NULL);
  printf("sheets: %zu (the style with type text/plain has none)\n", gmark_cssom_scope_sheet_count(scope));

  GMARK_CSSOM_Markup_Counters before, after;
  gmark_cssom_markup_binding_counters(binding, &before);
  gmark_cssom_markup_sync(binding, NULL);
  gmark_cssom_markup_binding_counters(binding, &after);
  printf("sync of an unchanged tree: walks %llu\n", (unsigned long long)(after.walks - before.walks));

  /* a change of an element's text is a new sheet; the other is kept */
  GMARK_Tree_Node * root = gmark_tree_document_root(markup);
  GMARK_Tree_Node * node = gmark_tree_node_next_in_order(root, root, false);
  while (node && !gmark_tree_element_is(node, GMARK_TREE_NS_HTML, "style")) {
    node = gmark_tree_node_next_in_order(root, node, false);
  }
  GMARK_CSSOM_Sheet * old_sheet = gmark_cssom_markup_sheet_of(binding, node);
  GMARK_Tree_Node * old_text = gmark_tree_node_first_child(node);
  gmark_tree_node_set_data(old_text, "p { color: blue }", 17);
  GMARK_CSSOM_Outcome outcome;
  gmark_cssom_markup_sync(binding, &outcome);
  GMARK_CSSOM_Sheet * new_sheet = gmark_cssom_markup_sheet_of(binding, node);
  printf("after the text change: %s sheet, the old sheet has %s owner, outcome %s\n", new_sheet != old_sheet ? "a new" : "the same", gmark_cssom_sheet_owner_node(old_sheet) ? "an" : "no",
      outcome.kind == GMARK_CSSOM_CHANGED ? "changed" : "unchanged");

  gmark_cssom_sheet_release(new_sheet);
  gmark_cssom_sheet_release(old_sheet);
  gmark_cssom_markup_binding_free(binding);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
  gmark_tree_document_free(markup);
}
