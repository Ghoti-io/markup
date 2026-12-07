#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static void cc_add(GMARK_CSS_Candidates * set, GMARK_CSS_Origin origin, const char * name, const char * value, unsigned order) {
  GMARK_CSS_Cascade_Entry keys;
  memset(&keys, 0, sizeof keys);
  keys.origin = origin;
  keys.sheet = order;
  gmark_css_candidates_add_text(set, &keys, name, strlen(name), value, strlen(value), NULL, NULL, NULL);
}

static void cc_show(const GMARK_CSS_Registry * registry, const GMARK_CSS_Computed_Style * style, const char * name) {
  const GMARK_CSS_Value * value = gmark_css_computed_root(style, gmark_css_registry_find_property(registry, name, strlen(name)));
  char * text = NULL;
  size_t length = 0;
  gmark_css_serialize_value_buffer(value, NULL, &text, &length);
  printf("%s: %s\n", name, text);
  gmark_css_serialize_buffer_free(NULL, text);
}

/* The cascade's winners are a declaration block, which the computed-value layer takes as it is. The logical and physical margins of the element share a
   slot, so the later declaration wins whichever name it is written with, and the author's `revert` gives the user's color back. */
static void cascade_computed(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Compute_Context * context = NULL;
  gmark_css_compute_context_new(registry, NULL, NULL, &context, NULL);

  GMARK_CSS_Candidates * set = NULL;
  gmark_css_candidates_new(registry, NULL, NULL, &set);
  cc_add(set, GMARK_CSS_ORIGIN_AUTHOR, "direction", "rtl", 0);
  cc_add(set, GMARK_CSS_ORIGIN_AUTHOR, "margin-right", "20px", 1);
  cc_add(set, GMARK_CSS_ORIGIN_AUTHOR, "margin-inline-start", "10px", 2);
  cc_add(set, GMARK_CSS_ORIGIN_AUTHOR, "margin-left", "5px", 3);
  cc_add(set, GMARK_CSS_ORIGIN_USER, "color", "green", 4);
  cc_add(set, GMARK_CSS_ORIGIN_AUTHOR, "color", "revert", 5);

  GMARK_CSS_Cascaded * cascaded = NULL;
  gmark_css_cascade(set, NULL, &cascaded, NULL);
  GMARK_CSS_Declaration_Block * block = NULL;
  gmark_css_cascaded_to_block(cascaded, NULL, &block);
  GMARK_CSS_Computed_Style * style = NULL;
  gmark_css_compute_style(context, block, NULL, NULL, false, &style, NULL);
  cc_show(registry, style, "color");
  cc_show(registry, style, "margin-left");
  cc_show(registry, style, "margin-right");

  gmark_css_computed_free(style);
  gmark_css_block_free(block);
  gmark_css_cascaded_free(cascaded);
  gmark_css_candidates_free(set);
  gmark_css_compute_context_free(context);
  gmark_css_registry_free(registry);
}
