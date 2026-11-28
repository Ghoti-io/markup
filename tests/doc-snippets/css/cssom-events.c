#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static const char * kind_name(GMARK_CSSOM_Event_Kind kind) {
  switch (kind) {
  case GMARK_CSSOM_EVENT_RULE_INSERTED: return "rule inserted";
  case GMARK_CSSOM_EVENT_RULE_REMOVED: return "rule removed";
  case GMARK_CSSOM_EVENT_RULE_REPLACED: return "rule replaced";
  case GMARK_CSSOM_EVENT_DECLARATIONS_CHANGED: return "declarations changed";
  default: return "other";
  }
}

/* What an invalidation set needs, read from the event: where the rule is, its selectors before and after, and which properties changed. */
static GMARK_CSS_Status observe(void * user, const GMARK_CSSOM_Event * event) {
  const GMARK_Allocator * allocator = (const GMARK_Allocator *)user;
  printf("%s", kind_name(event->kind));
  if (event->has_path) {
    printf(" at");
    for (size_t i = 0; i < event->path_length; i++) {
      printf(" %zu", event->path[i]);
    }
  }
  char * text = NULL;
  size_t length = 0;
  if (event->selectors_before && gmark_css_selector_serialize_buffer(event->selectors_before, allocator, &text, &length) == GMARK_CSS_OK) {
    printf(", was %s", text);
    gmark_css_selector_buffer_free(allocator, text);
  }
  if (event->selectors && gmark_css_selector_serialize_buffer(event->selectors, allocator, &text, &length) == GMARK_CSS_OK) {
    printf(", selectors %s (class %s, attribute %s)", text, (event->selector_dependencies.kinds & GMARK_CSS_DEP_CLASS) ? "yes" : "no",
        (event->selector_dependencies.kinds & GMARK_CSS_DEP_ATTR) ? "yes" : "no");
    gmark_css_selector_buffer_free(allocator, text);
  }
  if (event->property_count) {
    printf(", %zu properties", event->property_count);
  }
  printf(", detached %s\n", event->detached_since ? "yes" : "no");
  return GMARK_CSS_OK;
}

/* Observers: one event for each mutation that changed something, after the state is consistent; a batch defers them to its end. */
static void cssom_events(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = registry;
  GMARK_CSSOM_Document * document = NULL;
  gmark_cssom_document_new(&config, &document);
  const GMARK_Allocator * allocator = gmark_cssom_document_allocator(document);

  const char * text = "a { color: red } @media screen { b { width: 1px } }";
  GMARK_CSSOM_Sheet * sheet = NULL;
  gmark_cssom_sheet_new_parsed(document, text, strlen(text), NULL, &sheet);
  GMARK_CSSOM_Observer_Handle handle = 0;
  gmark_cssom_document_observe(document, observe, (void *)allocator, &handle);

  gmark_cssom_sheet_insert_rule(sheet, "ul > li.on[title] { margin: 0 }", 31, 0, NULL, NULL);
  const GMARK_CSSOM_Rule_List * rules = NULL;
  gmark_cssom_sheet_rules(sheet, &rules);
  GMARK_CSSOM_Rule * first = gmark_cssom_rule_list_at(rules, 0);
  gmark_cssom_rule_set_selector_text(first, "p, q", 4, NULL);

  /* a batch: nothing is delivered until the outermost one ends, in the order the mutations were made */
  gmark_cssom_document_begin_batch(document);
  gmark_cssom_sheet_delete_rule(sheet, 0, NULL);
  GMARK_CSSOM_Decl * style = NULL;
  GMARK_CSSOM_Rule * second = gmark_cssom_rule_list_at(rules, 0);
  gmark_cssom_rule_style(second, &style);
  gmark_cssom_decl_set_property(style, "color", 5, "blue", 4, "", 0, NULL);
  printf("in the batch: nothing yet\n");
  gmark_cssom_document_end_batch(document, NULL);

  gmark_cssom_decl_release(style);
  gmark_cssom_rule_release(second);
  gmark_cssom_rule_release(first);
  gmark_cssom_document_unobserve(document, handle);
  gmark_cssom_sheet_release(sheet);
  gmark_cssom_document_release(document);
  gmark_css_registry_free(registry);
}
