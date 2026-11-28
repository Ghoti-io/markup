#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* A caller registers a property the specifications lack, and redefines one they have, which is refused unless it says so. */
static void registry_caller(void) {
  GMARK_CSS_Registry_Builder * builder = NULL;
  gmark_css_registry_builder_new(NULL, &builder);

  GMARK_CSS_Property_Def weight;
  memset(&weight, 0, sizeof weight);
  weight.name = "vector-weight";
  weight.grammar = "<number [0,\xe2\x88\x9e]> | auto";
  weight.initial = "1";
  weight.inherited = true;
  GMARK_CSS_Registry_Result result;
  printf("vector-weight: %s\n", gmark_css_status_string(gmark_css_registry_register_property(builder, &weight, &result)));

  GMARK_CSS_Property_Def rule;
  memset(&rule, 0, sizeof rule);
  rule.name = "fill-rule";
  rule.grammar = "nonzero | evenodd | auto";
  rule.initial = "nonzero";
  printf("fill-rule: %s\n", gmark_css_status_string(gmark_css_registry_register_property(builder, &rule, &result)));
  rule.override = true;
  printf("fill-rule, overriding: %s\n", gmark_css_status_string(gmark_css_registry_register_property(builder, &rule, &result)));

  weight.name = "vector-bad";
  weight.initial = "heavy";
  printf("a bad initial value: %s\n", gmark_css_status_string(gmark_css_registry_register_property(builder, &weight, &result)));

  GMARK_CSS_Registry * registry = NULL;
  gmark_css_registry_freeze(builder, &registry, NULL);
  const char * tests[][2] = {{"vector-weight", "2.5"}, {"vector-weight", "-1"}, {"fill-rule", "auto"}};
  for (size_t i = 0; i < 3; i++) {
    GMARK_CSS_Property_Value value;
    gmark_css_parse_property_text(registry, tests[i][0], strlen(tests[i][0]), tests[i][1], strlen(tests[i][1]), NULL, &value);
    printf("%s: %s -> %s\n", tests[i][0], tests[i][1], value.outcome == GMARK_CSS_PROP_RESULT_VALID ? "valid" : "invalid");
    gmark_css_property_value_free(&value);
  }
  GMARK_CSS_Property_Id by = 0, was = 0;
  for (size_t i = 0; gmark_css_registry_override_at(registry, i, &by, &was); i++) {
    GMARK_CSS_Property_Info info;
    gmark_css_registry_property_info(registry, by, &info);
    printf("override of %s\n", info.name);
  }
  gmark_css_registry_free(registry);
}
