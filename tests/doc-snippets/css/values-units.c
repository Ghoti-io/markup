#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* Units: looked up by name in any case, converted when their ratio is fixed, left alone when it is not. */
static void values_units(void) {
  const char * names[] = {"IN", "mm", "Q", "turn", "Khz", "em", "vmax", "parsec"};
  for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
    const GMARK_CSS_Unit unit = gmark_css_unit_lookup(names[i], strlen(names[i]));
    if (unit == GMARK_CSS_UNIT_NONE) {
      printf("%s: not a unit\n", names[i]);
      continue;
    }
    double canonical = 0;
    if (gmark_css_unit_to_canonical(unit, 1.0, &canonical)) {
      printf("1%s is %g%s\n", gmark_css_unit_name(unit), canonical, gmark_css_unit_name(gmark_css_unit_canonical(unit)));
    }
    else {
      printf("1%s is relative: the environment decides\n", gmark_css_unit_name(unit));
    }
  }
}
