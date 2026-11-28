#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* A stylesheet's bytes: the encoding is found as CSS Syntax 3.2 says, and every position is in the bytes. */
static void bytes(void) {
  /* "@charset "windows-1251"; .привет { color: red }", in windows-1251 */
  const char css[] = "@charset \"windows-1251\"; .\xef\xf0\xe8\xe2\xe5\xf2 { color: red }";
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result result;

  if (gmark_css_parse_stylesheet_bytes(css, sizeof css - 1, NULL, NULL, &tree, &result) != GMARK_CSS_OK) {
    gmark_css_result_free(&result);
    return;
  }
  const GMARK_CSS_Rule * rule = &tree->rules[1];
  const GMARK_CSS_Component_Value * name = &rule->prelude[1];
  printf("read as %s (%s)\n", gmark_encoding_name(result.encoding), gmark_css_encoding_source_name(result.encoding_source));
  printf("%s is %zu bytes of text and %zu of the stylesheet\n", name->value.data, name->value.length,
      name->span.end - name->span.offset);
  printf("the rule is bytes %zu to %zu of %zu\n", rule->span.offset, rule->span.end, result.input_bytes);
  gmark_css_tree_free(tree);
  gmark_css_result_free(&result);
}
