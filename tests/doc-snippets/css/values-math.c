#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* Math functions: read as a typed tree, simplified as the draft says, and written as a specified value is. */
static void values_math(void) {
  const char * inputs[] = {"calc(1px + 2px)", "calc(20px + 2em)", "calc(10% - 5px)", "min(20px, 10%, 3em)",
      "calc(2 * 3deg)", "calc(1px * 2px)", "calc(infinity * 1px)", "mod(-7px, 3px)", "round(up, 7px, 2px)"};
  for (size_t i = 0; i < sizeof inputs / sizeof inputs[0]; i++) {
    GMARK_CSS_Tree * tree = NULL;
    if (gmark_css_parse_component_values(inputs[i], strlen(inputs[i]), NULL, &tree, NULL) != GMARK_CSS_OK) {
      continue;
    }
    GMARK_CSS_Math * math = NULL;
    bool valid = false;
    if (gmark_css_math_parse(&tree->values[0], NULL, NULL, &valid, &math, NULL) == GMARK_CSS_OK && valid) {
      char * text = NULL;
      size_t length = 0;
      if (gmark_css_math_serialize_buffer(math, NULL, &text, &length) == GMARK_CSS_OK) {
        printf("%s -> %s\n", inputs[i], text);
        gmark_css_serialize_buffer_free(NULL, text);
      }
    }
    else {
      printf("%s -> not a valid calculation\n", inputs[i]);
    }
    gmark_css_math_free(math);
    gmark_css_tree_free(tree);
  }
}
