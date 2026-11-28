#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* The validity of an @property rule is the answer of the code that registers it. */
static void atrule_property(void) {
  GMARK_CSS_Registry * registry = NULL;
  if (gmark_css_registry_new(NULL, &registry) != GMARK_CSS_OK) {
    return;
  }
  const char * rules[] = {"@property --gap { syntax: \"<length>\"; inherits: false; initial-value: 4px }", "@property --gap { syntax: \"<length>\"; inherits: false; initial-value: 4em }",
                          "@property --any { }", "@property gap <length>: 4px;"};
  for (size_t i = 0; i < sizeof rules / sizeof *rules; i++) {
    GMARK_CSS_Tree * tree = NULL;
    if (gmark_css_parse_stylesheet(rules[i], strlen(rules[i]), NULL, &tree, NULL) != GMARK_CSS_OK) {
      continue;
    }
    GMARK_CSS_Atrule_Options options = gmark_css_atrule_options_default();
    GMARK_CSS_Atrule * rule = NULL;
    GMARK_CSS_Atrule_Result result;
    if (gmark_css_atrule_parse(registry, &tree->rules[0], &options, &rule, &result) == GMARK_CSS_OK) {
      printf("rule %zu: %s\n", i + 1, result.valid ? "valid" : "invalid");
    }
    gmark_css_atrule_free(rule);
    gmark_css_tree_free(tree);
  }
  gmark_css_registry_free(registry);
}
