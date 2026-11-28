#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* CSS.supports(): a declaration is supported when the registry's grammar accepts its value, and an unknown thing is false. */
static void conditions_supports(void) {
  GMARK_CSS_Registry * registry = NULL;
  GMARK_CSS_Conditions * conditions = NULL;
  GMARK_CSS_Conditions_Options options = gmark_css_conditions_options_default();
  if (gmark_css_registry_new(NULL, &registry) != GMARK_CSS_OK || gmark_css_conditions_new(registry, &options, &conditions) != GMARK_CSS_OK) {
    return;
  }
  const char * conditions_text[] = {"(display: grid)", "(display: bogus)", "not (display: bogus)", "(--x: a;b)", "selector(:is(a, b))", "(foo: red})"};
  for (size_t i = 0; i < sizeof conditions_text / sizeof *conditions_text; i++) {
    bool supported = false;
    if (gmark_css_conditions_supports_text(conditions, conditions_text[i], strlen(conditions_text[i]), &supported) == GMARK_CSS_OK) {
      printf("%s: %s\n", conditions_text[i], supported ? "supported" : "not supported");
    }
  }
  gmark_css_conditions_free(conditions);
  gmark_css_registry_free(registry);
}
