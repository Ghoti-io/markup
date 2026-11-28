#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* The validity callbacks make a parse drop the declarations that CSS says it must, and the descriptors are those of the at-rule. */
static void registry_validity(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Property_Validity validity;
  gmark_css_property_validity_init(&validity, registry, NULL);

  GMARK_CSS_Parse_Options options = gmark_css_parse_options_default();
  options.validity = gmark_css_property_validity(&validity);
  const char * css = "@font-face { font-display: swap; width: 1px } a { color: red; font-display: swap; width: -1px; nosuch: 1 }";
  GMARK_CSS_Tree * tree = NULL;
  gmark_css_parse_stylesheet(css, strlen(css), &options, &tree, NULL);
  char * text = NULL;
  size_t length = 0;
  gmark_css_serialize_tree_buffer(tree, NULL, &text, &length);
  printf("%s\n", text);
  printf("judged %zu, dropped %zu\n", validity.checked, validity.rejected);
  gmark_css_serialize_buffer_free(NULL, text);
  gmark_css_tree_free(tree);
  gmark_css_registry_free(registry);
}
