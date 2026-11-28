#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* Parse a sheet, walk its rules, edit the declarations of one of them, and give back the memory of a sheet most of whose rules are gone. */
static void cssom_sheet(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);

  const char * text = "a { color: red }\n@media print { b { width: 1px } }\nbogus >{ }\n";
  GMARK_CSSOM_Sheet * sheet = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &sheet);

  const GMARK_CSSOM_Rule_List * rules = NULL;
  gmark_cssom_sheet_rules(sheet, &rules);
  printf("rules: %zu, dropped: %zu\n", gmark_cssom_rule_list_length(rules), gmark_cssom_sheet_diagnostic_total(sheet));
  for (GMARK_CSSOM_Rule * rule = gmark_cssom_rule_list_first(rules); rule;) {
    GMARK_CSSOM_Source_Info where;
    gmark_cssom_rule_source(rule, &where);
    printf("%s (type %u) at line %zu\n", gmark_cssom_rule_interface_name(rule), gmark_cssom_rule_type(rule), where.span.line);
    GMARK_CSSOM_Rule * next = gmark_cssom_rule_list_next(rules, rule);
    gmark_cssom_rule_release(rule);
    rule = next;
  }

  /* cssRules[1].cssRules[0].style.setProperty('width', '2px'): the rule inside the @media rule, and the sheet, are changed */
  GMARK_CSSOM_Rule * media = gmark_cssom_rule_list_at(rules, 1);
  GMARK_CSSOM_Rule * inner = gmark_cssom_rule_list_at(gmark_cssom_rule_css_rules(media), 0);
  GMARK_CSSOM_Decl * style = NULL;
  gmark_cssom_rule_style(inner, &style);
  GMARK_CSSOM_Outcome outcome;
  gmark_cssom_decl_set_property(style, "width", 5, "2px", 3, "", 0, &outcome);
  char * css = NULL;
  size_t length = 0;
  gmark_cssom_decl_css_text(style, &css, &length);
  GMARK_CSSOM_Sheet * owner = gmark_cssom_rule_parent_sheet(inner);
  printf("style: %s (sheet version %llu, owner is the sheet: %s)\n", css, (unsigned long long)gmark_cssom_sheet_version(sheet), owner == sheet ? "yes" : "no");
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), css);
  gmark_cssom_sheet_release(owner);

  /* a held rule keeps its sheet: let go of the sheet and the document handle, and read through the rule */
  gmark_cssom_decl_release(style);
  gmark_cssom_rule_release(media);
  gmark_cssom_sheet_release(sheet);
  gmark_cssom_document_release(document);
  GMARK_CSSOM_Sheet * still = gmark_cssom_rule_parent_sheet(inner);
  const GMARK_CSSOM_Rule_List * again = NULL;
  gmark_cssom_sheet_rules(still, &again);
  printf("after the release: %zu rules\n", gmark_cssom_rule_list_length(again));
  gmark_cssom_sheet_release(still);
  gmark_cssom_rule_release(inner);
  gmark_css_registry_free(registry);
}
