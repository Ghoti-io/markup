#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* An `@property` rule of a style sheet is a registration too. The rules of the sheets are collected into a set, and a compute context made with the set
   computes the registered properties by them. A rule that is not valid is ignored, and the set says which and where; a registration the caller made
   with gmark_css_registry_register_custom() wins over a rule of the same name. */
static void variables_property_rule(void) {
  const char sheet[] =
      "@property --size { syntax: '<length>'; inherits: true; initial-value: 16px }\n"
      "@property --gap <length>: 4px;\n"
      "@property --broken { syntax: '<length>'; initial-value: 3em }\n";
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Tree * tree = NULL;
  gmark_css_parse_stylesheet(sheet, strlen(sheet), NULL, &tree, NULL);

  GMARK_CSS_At_Property_Set * rules = NULL;
  gmark_css_at_property_set_new(registry, NULL, &rules);
  gmark_css_at_property_collect(rules, tree, NULL);
  printf("%zu registered\n", gmark_css_at_property_count(rules));
  for (size_t i = 0; i < gmark_css_at_property_diagnostic_total(rules); i++) {
    GMARK_CSS_At_Property_Diagnostic d;
    gmark_css_at_property_diagnostic(rules, i, &d);
    printf("ignored %.*s: %s\n", (int)d.name.length, d.name.data, gmark_css_at_property_reason_name(d.reason));
  }
  GMARK_CSS_Custom_Info info;
  const char * names[] = {"--size", "--gap"};
  for (size_t k = 0; k < 2; k++) {
    if (gmark_css_at_property_find(rules, names[k], strlen(names[k]), &info)) {
      printf("%s: syntax %.*s, initial %.*s\n", names[k], (int)info.syntax_length, info.syntax, (int)info.initial_length, info.initial_value);
    }
  }

  GMARK_CSS_Compute_Options options = gmark_css_compute_options_default();
  options.property_rules = rules;
  GMARK_CSS_Compute_Context * context = NULL;
  gmark_css_compute_context_new(registry, NULL, &options, &context, NULL);
  GMARK_CSS_Declaration_Block * block = NULL;
  gmark_css_block_new(registry, NULL, &block);
  gmark_css_block_add_text(block, "width", 5, "var(--size)", 11, false, NULL, NULL, NULL);
  GMARK_CSS_Computed_Style * style = NULL;
  gmark_css_compute_style(context, block, NULL, NULL, false, &style, NULL);
  char * text = NULL;
  size_t length = 0;
  gmark_css_serialize_value_buffer(gmark_css_computed_root(style, gmark_css_registry_find_property(registry, "width", 5)), NULL, &text, &length);
  printf("width: %s\n", text);
  gmark_css_serialize_buffer_free(NULL, text);

  gmark_css_computed_free(style);
  gmark_css_block_free(block);
  gmark_css_compute_context_free(context);
  gmark_css_at_property_set_free(rules);
  gmark_css_tree_free(tree);
  gmark_css_registry_free(registry);
}
