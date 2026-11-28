#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* Compile a property's grammar, match a declaration's value against it, and read the typed result. */
static void grammar_quick_start(void) {
  const char * grammar = "[ <length> | <percentage> | auto ]{1,4}";
  GMARK_CSS_Compiled * compiled = NULL;
  GMARK_CSS_Grammar_Result built;
  if (gmark_css_compile(grammar, strlen(grammar), NULL, NULL, NULL, &compiled, &built) != GMARK_CSS_OK) {
    printf("not compiled: %s %s\n", built.message, built.name);
    return;
  }
  const char * css = "10PX auto 5%";
  GMARK_CSS_Tree * tree = NULL;
  gmark_css_parse_component_values(css, strlen(css), NULL, &tree, NULL);

  bool matched = false;
  GMARK_CSS_Value_Set * set = NULL;
  gmark_css_match(compiled, tree->values, tree->value_count, NULL, &matched, &set, NULL);
  const GMARK_CSS_Value * list = gmark_css_value_set_root(set);
  printf("matched: %s, a %s of %zu\n", matched ? "yes" : "no", gmark_css_val_kind_name(list->kind), list->child_count);
  for (size_t i = 0; i < list->child_count; i++) {
    const GMARK_CSS_Value * v = &list->children[i];
    printf("  %s", gmark_css_val_kind_name(v->kind));
    if (v->kind == GMARK_CSS_VAL_DIMENSION) {
      printf(" %g %s", v->number, gmark_css_unit_name(v->unit));
    }
    printf("\n");
  }
  char * text = NULL;
  size_t length = 0;
  gmark_css_serialize_value_buffer(list, NULL, &text, &length);
  printf("written: %s\n", text);
  gmark_css_serialize_buffer_free(NULL, text);

  gmark_css_value_set_free(set);
  gmark_css_tree_free(tree);
  gmark_css_compiled_free(compiled);
}
