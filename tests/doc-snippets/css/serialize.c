#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* Write a tree back out: the text reads back as the same tree. */
static void serialize(void) {
  const char * css = "#\\31 23 > .a\\ b { width: calc( 1px+2PX ); content: '\\'q\\'' ; } /* gone */";
  GMARK_CSS_Tree * tree = NULL;

  if (gmark_css_parse_stylesheet(css, strlen(css), NULL, &tree, NULL) != GMARK_CSS_OK) {
    return;
  }
  char * text = NULL;
  size_t length = 0;
  if (gmark_css_serialize_tree_buffer(tree, NULL, &text, &length) == GMARK_CSS_OK) {
    printf("%s\n", text);
    gmark_css_serialize_buffer_free(NULL, text);
  }
  GMARK_CSS_Serialize_Options opts = gmark_css_serialize_options_default();
  opts.numbers = GMARK_CSS_NUMBERS_CSSOM;
  const GMARK_CSS_Declaration * width = &tree->rules[0].declarations[0];
  if (gmark_css_serialize_values_buffer(width->value, width->value_count, &opts, &text, &length) == GMARK_CSS_OK) {
    printf("%s\n", text);
    gmark_css_serialize_buffer_free(&opts, text);
  }
  gmark_css_tree_free(tree);
}
