#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static GMARK_CSS_Status on_change(void * user, GMARK_CSSOM_Media_Query_List * list, bool matches) {
  (void)user;
  (void)list;
  printf("change: matches %s\n", matches ? "yes" : "no");
  return GMARK_CSS_OK;
}

/* The document as the cascade sees it: a tree scope with an owner sheet and an adopted sheet, the frozen index built from them, and the environment changing. */
static void cssom_document(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Media_Environment narrow_env = gmark_css_media_environment_default(NULL);
  narrow_env.viewport.width = 800;
  GMARK_CSS_Conditions_Options options = gmark_css_conditions_options_default();
  options.media = &narrow_env;
  GMARK_CSS_Conditions * narrow = NULL;
  gmark_css_conditions_new(registry, &options, &narrow);

  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  config.conditions = narrow;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);
  GMARK_CSSOM_Scope * scope = gmark_cssom_document_scope(document);

  /* document.styleSheets: the owner sheet is listed where its owner node is in the caller's tree */
  const char * text = "a { color: red } @media (min-width: 1000px) { b { width: 1px } }";
  GMARK_CSSOM_Sheet * owner = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &owner);
  gmark_cssom_scope_insert_sheet(scope, owner, 0, NULL);
  const GMARK_CSS_Rule_Index * first = NULL;
  const GMARK_CSS_Rule_Index * again = NULL;
  gmark_cssom_document_index(document, &first);
  gmark_cssom_document_index(document, &again);
  printf("index: %zu records, asked again: %s object\n", gmark_css_rule_index_record_count(first), again == first ? "the same" : "another");

  /* document.adoptedStyleSheets: a constructed sheet of this document, ordered after the owner sheets */
  GMARK_CSSOM_Sheet * adopted = NULL;
  gmark_cssom_sheet_new_constructed(document, NULL, &adopted);
  gmark_cssom_sheet_replace_sync(adopted, "c { margin: 0 }", 15, NULL);
  gmark_cssom_scope_adopted_insert(scope, adopted, 0, NULL);
  GMARK_CSS_Rule_Index * held = NULL;
  gmark_cssom_document_index_retained(document, &held);
  printf("after adopting: %zu records in %zu sheets (the old index is not the new one: %s)\n", gmark_css_rule_index_record_count(held), gmark_css_rule_index_sheet_count(held),
      held != first ? "yes" : "no");

  /* matchMedia, and the environment changing: the listener runs after the change, and the @media rule joins the index; no sheet is compiled again */
  GMARK_CSSOM_Media_Query_List * wide_query = NULL;
  gmark_cssom_match_media(document, "(min-width: 1000px)", 19, &wide_query);
  gmark_cssom_media_query_list_add_listener(wide_query, on_change, NULL);
  GMARK_CSS_Sheet * before = NULL;
  gmark_cssom_sheet_snapshot(owner, &before);
  GMARK_CSS_Media_Environment wide_env = gmark_css_media_environment_default(NULL);
  wide_env.viewport.width = 1200;
  options.media = &wide_env;
  GMARK_CSS_Conditions * wide = NULL;
  gmark_css_conditions_new(registry, &options, &wide);
  gmark_cssom_document_set_conditions(document, wide, NULL);
  const GMARK_CSS_Rule_Index * after_index = NULL;
  gmark_cssom_document_index(document, &after_index);
  GMARK_CSS_Sheet * after = NULL;
  gmark_cssom_sheet_snapshot(owner, &after);
  printf("after the resize: %zu records, the sheet is %s object\n", gmark_css_rule_index_record_count(after_index), after == before ? "the same" : "another");

  gmark_css_sheet_free(before);
  gmark_css_sheet_free(after);
  gmark_css_rule_index_free(held);
  gmark_cssom_media_query_list_release(wide_query);
  gmark_cssom_sheet_release(adopted);
  gmark_cssom_sheet_release(owner);
  gmark_cssom_document_release(document);
  gmark_css_conditions_free(wide);
  gmark_css_conditions_free(narrow);
  gmark_css_registry_free(registry);
}
