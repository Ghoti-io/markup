#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

typedef struct {
  const char * name;
  const char * value;
} declaration;

static GMARK_CSS_Declaration_Block * block_of(const GMARK_CSS_Registry * registry, const declaration * list, size_t count) {
  GMARK_CSS_Declaration_Block * block = NULL;
  gmark_css_block_new(registry, NULL, &block);
  for (size_t i = 0; i < count; i++) {
    gmark_css_block_add_text(block, list[i].name, strlen(list[i].name), list[i].value, strlen(list[i].value), false, NULL, NULL, NULL);
  }
  return block;
}

static void show(const GMARK_CSS_Registry * registry, const GMARK_CSS_Computed_Style * style, const char * name) {
  const GMARK_CSS_Value * value = gmark_css_computed_root(style, gmark_css_registry_find_property(registry, name, strlen(name)));
  char * text = NULL;
  size_t length = 0;
  gmark_css_serialize_value_buffer(value, NULL, &text, &length);
  printf("%s: %s\n", name, text);
  gmark_css_serialize_buffer_free(NULL, text);
}

/* A style is computed from the declarations that won the cascade and the style of the parent: lengths become pixels against the font size,
   a property nobody declares is inherited or initial, a logical property is the physical one the writing mode says. */
static void computed_quick_start(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Compute_Context * context = NULL;
  gmark_css_compute_context_new(registry, NULL, NULL, &context, NULL);

  const declaration parent_css[] = {{"font-size", "20px"}, {"color", "red"}};
  const declaration child_css[] = {{"width", "2em"}, {"margin-inline-start", "5px"}, {"border-style", "none"}, {"border-width", "3px"}};
  GMARK_CSS_Declaration_Block * parent_block = block_of(registry, parent_css, 2);
  GMARK_CSS_Declaration_Block * child_block = block_of(registry, child_css, 4);

  GMARK_CSS_Computed_Style * parent = NULL;
  GMARK_CSS_Computed_Style * child = NULL;
  gmark_css_compute_style(context, parent_block, NULL, NULL, false, &parent, NULL);
  gmark_css_compute_style(context, child_block, parent, NULL, false, &child, NULL);

  show(registry, child, "width");
  show(registry, child, "color");
  show(registry, child, "margin-left");
  show(registry, child, "border-top-width");

  gmark_css_computed_free(child);
  gmark_css_computed_free(parent);
  gmark_css_block_free(child_block);
  gmark_css_block_free(parent_block);
  gmark_css_compute_context_free(context);
  gmark_css_registry_free(registry);
}
