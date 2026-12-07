#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static void say_initial(const GMARK_CSS_Registry * registry, const GMARK_CSS_Computed_Style * style, const char * name) {
  bool initial = false;
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(registry, name, strlen(name));
  const GMARK_CSS_Status status = gmark_css_computed_is_initial_status(style, id, &initial);
  if (status != GMARK_CSS_OK) {
    printf("%s: %s\n", name, gmark_css_status_string(status));
    return;
  }
  printf("%s: %s\n", name, initial ? "initial" : "not initial");
}

/* The computed value of a property is initial when it is the value `initial` would have computed to on this element: an `em` or `medium`
   is compared after it is computed against the element's own font, and a calculation after it is folded. */
static void computed_initial(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Compute_Context * context = NULL;
  gmark_css_compute_context_new(registry, NULL, NULL, &context, NULL);

  const char * css[][2] = {{"font-size", "10px"}, {"border-top-style", "solid"}, {"border-top-width", "0.3em"}, {"margin-top", "calc(1px - 1px)"}, {"width", "50%"}};
  GMARK_CSS_Declaration_Block * block = NULL;
  gmark_css_block_new(registry, NULL, &block);
  for (size_t i = 0; i < 5; i++) {
    gmark_css_block_add_text(block, css[i][0], strlen(css[i][0]), css[i][1], strlen(css[i][1]), false, NULL, NULL, NULL);
  }
  GMARK_CSS_Computed_Style * style = NULL;
  gmark_css_compute_style(context, block, NULL, NULL, false, &style, NULL);

  say_initial(registry, style, "margin-top");
  say_initial(registry, style, "width");
  say_initial(registry, style, "border-top-width");
  say_initial(registry, style, "font-size");
  say_initial(registry, style, "margin");

  gmark_css_computed_free(style);
  gmark_css_block_free(block);
  gmark_css_compute_context_free(context);
  gmark_css_registry_free(registry);
}
