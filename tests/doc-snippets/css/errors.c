#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* CSS never fails on content: what is wrong is dropped, and each drop is a parse error. */
static void errors(void) {
  const char * css = "a { color: 'red\n; b c; } d e\n@media x { f: g }";
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result result;

  if (gmark_css_parse_stylesheet(css, strlen(css), NULL, &tree, &result) == GMARK_CSS_OK) {
    for (size_t i = 0; i < gmark_css_result_error_count(&result); i++) {
      GMARK_CSS_Error e;
      if (gmark_css_result_error_at(&result, i, &e)) {
        printf("%zu:%zu (byte %zu) %s\n", e.line, e.column, e.byte_offset, e.name);
      }
    }
    printf("%zu rules\n", tree->rule_count);
    gmark_css_tree_free(tree);
  }
  gmark_css_result_free(&result);
}
