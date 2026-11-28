#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static void show(const char * label, GMARK_CSS_Status status, char * text, GMARK_CSSOM_Document * document) {
  printf("%s: %s\n", label, status == GMARK_CSS_OK ? text : gmark_css_status_string(status));
  if (status == GMARK_CSS_OK) {
    gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), text);
  }
}

/* An editor's panel: change a selector, a counter style and a media list, read an @page block, and replace a constructed sheet. */
static void cssom_setters(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);

  const char * text = "a, b { color: red } @media screen { c {} } @counter-style n { system: cyclic; symbols: a b } @page { size: a3; margin: 1em 2em }";
  GMARK_CSSOM_Sheet * sheet = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &sheet);
  const GMARK_CSSOM_Rule_List * rules = NULL;
  gmark_cssom_sheet_rules(sheet, &rules);

  /* style.selectorText = "d > e": the rule is replaced as a whole, and keeps its identity; text that is not a selector is ignored */
  GMARK_CSSOM_Rule * a = gmark_cssom_rule_list_at(rules, 0);
  GMARK_CSSOM_Outcome outcome;
  GMARK_CSS_Status status;
  gmark_cssom_rule_set_selector_text(a, "d > e", 5, &outcome);
  printf("selectorText: changed %d\n", outcome.kind == GMARK_CSSOM_CHANGED);
  gmark_cssom_rule_set_selector_text(a, "d >", 3, &outcome);
  printf("selectorText: ignored %d\n", outcome.kind == GMARK_CSSOM_IGNORED_INVALID_SELECTOR);
  char * css = NULL;
  size_t length = 0;
  status = gmark_cssom_rule_css_text(a, &css, &length);
  show("cssText", status, css, document);

  /* media.mediaText, appendMedium(), deleteMedium(): a text always parses, a medium that is not valid is `not all`, a text that is not one query does nothing, a medium that is not there is a NotFoundError */
  GMARK_CSSOM_Rule * media = gmark_cssom_rule_list_at(rules, 1);
  GMARK_CSSOM_Media_List * list = NULL;
  gmark_cssom_rule_media(media, &list);
  gmark_cssom_media_set_text(list, "print, (bogus: 1) and", 21, NULL);
  gmark_cssom_media_append(list, "tv", 2, NULL);
  status = gmark_cssom_media_delete(list, "handheld", 8, NULL);
  printf("deleteMedium: %s\n", gmark_cssom_exception_name(status));
  status = gmark_cssom_media_text(list, &css, &length);
  show("mediaText", status, css, document);

  /* a counter style's descriptors are attributes; a value that is not valid for one (the empty string too) does nothing */
  GMARK_CSSOM_Rule * counter = gmark_cssom_rule_list_at(rules, 2);
  gmark_cssom_rule_set_attribute(counter, "symbols", 7, "x y z", 5, NULL);
  gmark_cssom_rule_set_attribute(counter, "system", 6, "bogus (", 7, &outcome);
  printf("system: ignored %d\n", outcome.kind == GMARK_CSSOM_IGNORED_INVALID_VALUE);
  status = gmark_cssom_rule_css_text(counter, &css, &length);
  show("counter style", status, css, document);

  /* the block of an @page rule: margins are properties, size is a descriptor; what a page does not take is refused */
  GMARK_CSSOM_Rule * page = gmark_cssom_rule_list_at(rules, 3);
  GMARK_CSSOM_Decl * block = NULL;
  gmark_cssom_rule_style(page, &block);
  size_t count = 0;
  gmark_cssom_decl_length(block, &count);
  gmark_cssom_decl_set_property(block, "transform", 9, "none", 4, "", 0, &outcome);
  printf("page block: %zu declarations, transform ignored %d\n", count, outcome.kind == GMARK_CSSOM_IGNORED_INVALID_VALUE);
  gmark_cssom_decl_set_property(block, "size", 4, "landscape", 9, "", 0, NULL);
  status = gmark_cssom_rule_css_text(page, &css, &length);
  show("page", status, css, document);

  /* new CSSStyleSheet() and replaceSync(): the @import is dropped, and every old rule is detached, the nested ones too */
  GMARK_CSSOM_Sheet * constructed = NULL;
  gmark_cssom_sheet_new_constructed(document, NULL, &constructed);
  gmark_cssom_sheet_replace_sync(constructed, "x { y { } }", 11, NULL);
  const GMARK_CSSOM_Rule_List * crules = NULL;
  gmark_cssom_sheet_rules(constructed, &crules);
  GMARK_CSSOM_Rule * old = gmark_cssom_rule_list_at(crules, 0);
  gmark_cssom_sheet_replace_sync(constructed, "@import 'a.css'; z { }", 22, NULL);
  GMARK_CSSOM_Sheet * parent = gmark_cssom_rule_parent_sheet(old);
  printf("old rule: parentStyleSheet is %s; sheet rules: %zu\n", parent ? "set" : "null", gmark_cssom_rule_list_length(crules));
  status = gmark_cssom_sheet_replace_sync(sheet, "a {}", 4, NULL);
  printf("replaceSync on a parsed sheet: %s\n", gmark_cssom_exception_name(status));

  gmark_cssom_rule_release(old);
  gmark_cssom_sheet_release(constructed);
  gmark_cssom_decl_release(block);
  gmark_cssom_rule_release(page);
  gmark_cssom_rule_release(counter);
  gmark_cssom_media_release(list);
  gmark_cssom_rule_release(media);
  gmark_cssom_rule_release(a);
  gmark_cssom_sheet_release(sheet);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
}
