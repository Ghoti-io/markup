#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* matchMedia(): a media query list is data, and the answer depends on the environment it is asked in. */
static void conditions_media(void) {
  GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(NULL);
  env.viewport.width = 600;
  GMARK_CSS_Conditions_Options options = gmark_css_conditions_options_default();
  options.media = &env;
  GMARK_CSS_Conditions * conditions = NULL;
  if (gmark_css_conditions_new(NULL, &options, &conditions) != GMARK_CSS_OK) {
    return;
  }
  const char * queries[] = {"(min-width: 40em)", "(width > 700px)", "(color: foo) or (color)", "not all"};
  for (size_t i = 0; i < sizeof queries / sizeof *queries; i++) {
    bool matches = false;
    if (gmark_css_conditions_matches_media(conditions, queries[i], strlen(queries[i]), NULL, &matches) == GMARK_CSS_OK) {
      printf("%s: %s\n", queries[i], matches ? "true" : "false");
    }
  }
  gmark_css_conditions_free(conditions);
}
