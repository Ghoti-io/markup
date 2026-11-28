#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* A limit is its own status, with no tree, and says where it was reached. */
static void limits(void) {
  const char * css = "a { b { c {\n d { } } } }";
  GMARK_CSS_Parse_Options opts = gmark_css_parse_options_default();
  opts.max_depth = 3;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result result;

  GMARK_CSS_Status status = gmark_css_parse_stylesheet(css, strlen(css), &opts, &tree, &result);
  printf("%s at %zu:%zu, tree %s\n", gmark_css_status_string(status), result.failure.line,
      result.failure.column, tree ? "made" : "not made");
  gmark_css_result_free(&result);

  opts.max_depth = 4;
  status = gmark_css_parse_stylesheet(css, strlen(css), &opts, &tree, &result);
  printf("%s with depth 4\n", gmark_css_status_string(status));
  gmark_css_tree_free(tree);
  gmark_css_result_free(&result);
}
