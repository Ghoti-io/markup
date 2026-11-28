#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* The cascade reads a snapshot: the compiled form of a live sheet as it is now, the same object until something in the sheet changes. */
static void cssom_snapshot(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);

  const char * text = "@import url(base.css); a { color: red } @media print { b { width: 1px } }";
  GMARK_CSSOM_Sheet * sheet = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &sheet);
  GMARK_CSS_Sheet * first = NULL;
  gmark_cssom_sheet_snapshot(sheet, &first);
  printf("records: %zu, imports: %zu\n", gmark_css_sheet_record_count(first), gmark_css_sheet_import_count(first));

  /* the caller fetched base.css: the import rule holds the sheet it loaded, and the importer changed */
  const char * base = "c { margin: 0 }";
  GMARK_CSSOM_Sheet * child = NULL;
  gmark_cssom_sheet_new_parsed(document, base, strlen(base), NULL, &child);
  const GMARK_CSSOM_Rule_List * rules = NULL;
  gmark_cssom_sheet_rules(sheet, &rules);
  GMARK_CSSOM_Rule * import = gmark_cssom_rule_list_at(rules, 0);
  gmark_cssom_import_rule_complete(import, child, NULL);

  GMARK_CSS_Sheet * second = NULL;
  GMARK_CSS_Sheet * again = NULL;
  gmark_cssom_sheet_snapshot(sheet, &second);
  gmark_cssom_sheet_snapshot(sheet, &again);
  printf("after the import: records %zu, imports %zu, imported records %zu\n", gmark_css_sheet_record_count(second), gmark_css_sheet_import_count(second),
      gmark_css_sheet_record_count(gmark_css_sheet_import(second, 0)));
  printf("asked again: %s object\n", again == second ? "the same" : "another");

  /* a change inside the imported sheet is a change of the sheet that imports it; a snapshot handed out is never altered */
  gmark_cssom_sheet_insert_rule(child, "d { top: 0 }", 12, 0, NULL, NULL);
  GMARK_CSS_Sheet * third = NULL;
  gmark_cssom_sheet_snapshot(sheet, &third);
  printf("after a change in the import: %s object, imported records %zu; the second still has %zu\n", third == second ? "the same" : "a new",
      gmark_css_sheet_record_count(gmark_css_sheet_import(third, 0)), gmark_css_sheet_record_count(gmark_css_sheet_import(second, 0)));

  gmark_css_sheet_free(first);
  gmark_css_sheet_free(second);
  gmark_css_sheet_free(again);
  gmark_css_sheet_free(third);
  gmark_cssom_rule_release(import);
  gmark_cssom_sheet_release(child);
  gmark_cssom_sheet_release(sheet);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
}
