#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

static void compute(const GMARK_CSS_Compute_Context * context, const char * declarations, GMARK_CSS_Computed_Style ** out) {
  GMARK_CSS_Style_Entry entry;
  memset(&entry, 0, sizeof entry);
  entry.keys.origin = GMARK_CSS_ORIGIN_AUTHOR;
  entry.text.data = declarations;
  entry.text.length = strlen(declarations);
  GMARK_CSS_Style_Options options;
  memset(&options, 0, sizeof options);
  gmark_css_style_compute(context, NULL, NULL, &entry, 1, &options, out, NULL);
}

/* getComputedStyle(element).getPropertyValue("background-position") asks a computed style for a shorthand: the text is written from the computed longhands,
   and is empty where they form no value of it. A color that needs nothing but itself has a computed text of its own. */
static void style_shorthand(void) {
  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_new(NULL, &registry);
  GMARK_CSS_Compute_Context * context = NULL;
  gmark_css_compute_context_new(registry, NULL, NULL, &context, NULL);

  GMARK_CSS_Computed_Style * style = NULL;
  compute(context, "background-position: right 11% bottom; corner: 4px 2% / 3px notch", &style);
  const char * names[2] = {"background-position", "corner"};
  for (int i = 0; i < 2; i++) {
    char * text = NULL;
    size_t length = 0;
    gmark_css_computed_shorthand_text(style, gmark_css_registry_find_property(registry, names[i], strlen(names[i])), &text, &length, NULL);
    printf("%s: %s\n", names[i], text);
    gmark_css_serialize_buffer_free(NULL, text);
  }

  const char * source = "color-mix(in srgb, red, blue)";
  GMARK_CSS_Tree * tree = NULL;
  gmark_css_parse_component_values(source, strlen(source), NULL, &tree, NULL);
  GMARK_CSS_Color_Options options = gmark_css_color_options_default();
  GMARK_CSS_Color * color = NULL;
  bool valid = false;
  gmark_css_color_parse(&tree->values[0], &options, &valid, &color, NULL);
  char computed[GMARK_CSS_COLOR_COMPUTED_TEXT_MAX + 1];
  size_t computed_length = 0;
  gmark_css_color_compute_text(color, false, NULL, computed, &computed_length);
  printf("%s is %s\n", source, computed);

  gmark_css_color_free(color);
  gmark_css_tree_free(tree);
  gmark_css_computed_free(style);
  gmark_css_compute_context_free(context);
  gmark_css_registry_free(registry);
}
