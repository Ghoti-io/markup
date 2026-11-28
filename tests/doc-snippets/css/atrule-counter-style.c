#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* An at-rule is typed data: what the grammar and the rules of the draft refuse is dropped with a diagnostic, and the rest is kept. */
static void atrule_counter_style(void) {
  GMARK_CSS_Registry * registry = NULL;
  if (gmark_css_registry_new(NULL, &registry) != GMARK_CSS_OK) {
    return;
  }
  const char * css = "@counter-style roman { system: additive; additive-symbols: 10 X, 5 V, 1 I; range: 10 1; fallback: none; suffix: \". \" }";
  GMARK_CSS_Tree * tree = NULL;
  if (gmark_css_parse_stylesheet(css, strlen(css), NULL, &tree, NULL) == GMARK_CSS_OK) {
    GMARK_CSS_Atrule_Options options = gmark_css_atrule_options_default();
    GMARK_CSS_Atrule * rule = NULL;
    GMARK_CSS_Atrule_Result result;
    if (gmark_css_atrule_parse(registry, &tree->rules[0], &options, &rule, &result) == GMARK_CSS_OK && result.valid) {
      printf("%zu descriptors kept, %zu diagnostics\n", gmark_css_atrule_descriptor_count(rule), result.diagnostic_total);
      char * text = NULL;
      size_t length = 0;
      if (gmark_css_atrule_serialize_buffer(rule, NULL, &text, &length) == GMARK_CSS_OK) {
        printf("%s\n", text);
        gmark_css_atrule_buffer_free(NULL, text);
      }
    }
    gmark_css_atrule_free(rule);
    gmark_css_tree_free(tree);
  }
  gmark_css_registry_free(registry);
}
