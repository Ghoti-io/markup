#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>
#include <ghoti.io/markup/tree/tree_query.h>
#include <stdio.h>
#include <string.h>

/* A style sheet is compiled once and shared; an index merges the sheets of a document; for each element the index adds to the cascade the declarations of the rules that match
   it, and the cascade says which declaration wins each property. Here the element is a node of a Markup document. */
static void sheet_quick_start(void) {
  static const char html[] = "<!DOCTYPE html><div class=card><p id=a class=lead>one</p><p id=b>two</p></div>";
  static const char css[] =
      "p { color: red; margin-top: 1px }\n"
      ".card > .lead { color: green }\n"
      "@layer base { p { margin-top: 5px; margin-left: 5px } }\n"
      "#b { margin-top: 9px !important }\n";

  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);

  GMARK_Tree_Document * document = NULL;
  GMARK_HTML_Result html_result;
  memset(&html_result, 0, sizeof html_result);
  gmark_html_parse(html, strlen(html), NULL, &document, &html_result);
  gmark_html_result_free(&html_result);

  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result parsed;
  memset(&parsed, 0, sizeof parsed);
  gmark_css_parse_stylesheet(css, strlen(css), NULL, &tree, &parsed);
  GMARK_CSS_Sheet * sheet = NULL;
  gmark_css_sheet_compile(tree, registry, NULL, &sheet, NULL);
  gmark_css_tree_free(tree);
  gmark_css_result_free(&parsed);

  GMARK_CSS_Markup_Adapter * adapter = NULL;
  gmark_css_markup_adapter_new(document, NULL, &adapter);

  GMARK_CSS_Rule_Index_Options index_options = gmark_css_markup_rule_index_options(adapter);
  GMARK_CSS_Rule_Index * index = NULL;
  gmark_css_rule_index_new(registry, &index_options, &index);
  GMARK_CSS_Sheet_Registration registration;
  memset(&registration, 0, sizeof registration);
  registration.origin = GMARK_CSS_ORIGIN_AUTHOR;
  gmark_css_rule_index_add_sheet(index, sheet, &registration, NULL);
  gmark_css_rule_index_freeze(index, NULL);

  GMARK_CSS_Selector_Match_Options options = gmark_css_markup_match_options(adapter);
  GMARK_CSS_Selector_Match_Context * match = NULL;
  gmark_css_selector_match_context_new(gmark_css_markup_interface(adapter), &options, &match);

  GMARK_Tree_Node ** paragraphs = NULL;
  size_t count = 0;
  gmark_tree_query_selector_all(gmark_tree_document_root(document), "p", 1, NULL, &paragraphs, &count, NULL);
  for (size_t e = 0; e < count; e++) {
    GMARK_CSS_Candidates * set = NULL;
    gmark_css_candidates_new(registry, NULL, NULL, &set);
    gmark_css_rules_collect(index, match, gmark_css_markup_handle(paragraphs[e]), NULL, set, NULL, NULL);
    GMARK_CSS_Cascaded * cascaded = NULL;
    gmark_css_cascade(set, NULL, &cascaded, NULL);
    GMARK_Tree_Attribute id;
    gmark_tree_element_get_attribute(paragraphs[e], NULL, "id", &id);
    for (size_t i = 0; i < gmark_css_cascaded_count(cascaded); i++) {
      GMARK_CSS_Cascade_Entry winner;
      gmark_css_cascaded_at(cascaded, i, &winner, NULL);
      GMARK_CSS_Property_Info info;
      gmark_css_registry_property_info(registry, winner.property, &info);
      char * value = NULL;
      size_t length = 0;
      gmark_css_serialize_value_buffer(gmark_css_value_set_root(winner.set), NULL, &value, &length);
      printf("%.*s %s: %s\n", (int)id.value_length, id.value, info.name, value);
      gmark_css_serialize_buffer_free(NULL, value);
    }
    gmark_css_cascaded_free(cascaded);
    gmark_css_candidates_free(set);
  }
  gmark_tree_query_free(NULL, paragraphs);
  gmark_css_selector_match_context_free(match);
  gmark_css_markup_adapter_free(adapter);
  gmark_css_rule_index_free(index);
  gmark_css_sheet_free(sheet);
  gmark_tree_document_free(document);
  gmark_css_registry_free(registry);
}
