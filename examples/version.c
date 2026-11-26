/**
 * @file
 *
 * Print the version of the Ghoti.io Markup library this program was built with.
 *
 * Copyright 2026 by Corey Pennycuff
 */

#include <ghoti.io/markup/markup.h>
#include <stdio.h>

int main(void) {
  printf("Ghoti.io Markup %s\n", gmark_version_string());
  return 0;
}
