#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* The layer that knows grammars says what is valid; the parse then recovers as the standard says. */
static bool known_property(void * user, const GMARK_CSS_Parent * parent, const GMARK_CSS_Declaration * d) {
  (void)user;
  (void)parent;
  return strcmp(d->name.data, "color") == 0;
}

static void validity(void) {
  const char * css = "a { color: red; colr: blue; color: green }";
  GMARK_CSS_Parse_Options opts = gmark_css_parse_options_default();
  opts.validity.declaration = known_property;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result result;

  if (gmark_css_parse_stylesheet(css, strlen(css), &opts, &tree, &result) == GMARK_CSS_OK) {
    const GMARK_CSS_Rule * rule = &tree->rules[0];
    printf("%zu declarations kept, %zu parse errors\n", rule->declaration_count,
        gmark_css_result_error_count(&result));
    gmark_css_tree_free(tree);
  }
  gmark_css_result_free(&result);
}
