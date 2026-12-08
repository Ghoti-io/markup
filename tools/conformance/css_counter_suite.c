/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.
 *
 * Ghoti.io Markup is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Markup is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file
 *
 * Scores counter text against the vectors tools/css/extract-wpt-counter-text.py reads from the pinned web-platform-tests. Usage: css_counter_suite <vectors.tsv> <exceptions>.
 *
 * With one argument, `--answer`, the program reads `id <TAB> value <TAB> style <TAB> sheet <TAB> writing-mode <TAB> direction <TAB> text-orientation` lines on standard input (the numbers
 * of GMARK_CSS_Flow) and writes `id <TAB> representation`, escaped as the vectors are: tools/css/check-counter-answers.py compares them with the browsers'.
 *
 * An exception is a line `page <TAB> value <TAB> style <TAB> reason` for a vector the library answers otherwise; a line that no failing vector uses is an error. The exit status is 0
 * when every failure is excepted and every exception used. COUNTER_SUITE_PRINT=1 prints each answer that is not the expected one with what the library said.
 */

#include <ghoti.io/markup/css.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FIELDS 16

static GMARK_CSS_Registry * registry;

static void fail(const char * what) {
  fprintf(stderr, "css-counter-text: %s\n", what);
  exit(2);
}

/// Undo the extractor's escapes in place.
static void unescape(char * s) {
  char * out = s;
  while (*s) {
    if (*s == '\\' && s[1]) {
      s++;
      *out++ = *s == 't' ? '\t' : *s == 'n' ? '\n' : *s;
      s++;
    }
    else {
      *out++ = *s++;
    }
  }
  *out = '\0';
}

/// Append the marker (or the representation) of a value in a style of a sheet.
static void render(const char * style, const char * sheet, int64_t value, int marker, const GMARK_CSS_Counter_Options * generate, GMARK_CSS_Counter_Text * out) {
  GMARK_CSS_Parse_Options po;
  memset(&po, 0, sizeof po);
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result result;
  memset(&result, 0, sizeof result);
  if (gmark_css_parse_stylesheet(sheet, strlen(sheet), &po, &tree, &result) != GMARK_CSS_OK) {
    fail("a sheet does not parse");
  }
  gmark_css_result_free(&result);
  GMARK_CSS_Atrule_Set_Options options = gmark_css_atrule_set_options_default();
  GMARK_CSS_Atrule_Set * set = NULL;
  if (gmark_css_atrule_set_new(registry, &options, &set) != GMARK_CSS_OK || gmark_css_atrule_set_add_tree(set, tree) != GMARK_CSS_OK
      || gmark_css_atrule_set_freeze(set) != GMARK_CSS_OK) {
    fail("a set of rules cannot be made");
  }
  const GMARK_CSS_Counter_Style * found = NULL;
  GMARK_CSS_Counter_Style * owned = NULL;
  if (strncmp(style, "symbols(", 8) == 0) {
    GMARK_CSS_Property_Value pv;
    static const char property[] = "list-style-type";
    if (gmark_css_parse_property_text(registry, property, sizeof property - 1, style, strlen(style), NULL, &pv) != GMARK_CSS_OK) {
      fail("a symbols() value cannot be read");
    }
    /* an invalid value is a declaration that is dropped: decimal */
    if (pv.outcome == GMARK_CSS_PROP_RESULT_VALID && gmark_css_counter_style_from_symbols(gmark_css_value_set_root(pv.set), NULL, &owned) != GMARK_CSS_OK) {
      fail("a valid symbols() value makes no style");
    }
    gmark_css_property_value_free(&pv);
    found = owned;
  }
  else {
    found = gmark_css_atrule_set_counter_style(set, style, strlen(style));
  }
  if ((marker && gmark_css_counter_style_append_prefix(found, out) != GMARK_CSS_OK) || gmark_css_counter_style_generate(found, value, generate, out) != GMARK_CSS_OK
      || (marker && gmark_css_counter_style_append_suffix(found, out) != GMARK_CSS_OK)) {
    fail("no counter text");
  }
  gmark_css_counter_style_free(owned);
  gmark_css_atrule_set_free(set);
  gmark_css_tree_free(tree);
}

typedef struct {
  char * line;
  char * page;
  char * value;
  char * style;
  int used;
} exception;

static char * read_all(const char * path) {
  FILE * f = fopen(path, "rb");
  if (!f) {
    fail("a file cannot be opened");
  }
  size_t length = 0, capacity = 1 << 16;
  char * data = malloc(capacity);
  size_t got;
  while (data && (got = fread(data + length, 1, capacity - length - 1, f)) > 0) {
    length += got;
    if (capacity - length < 2) {
      capacity *= 2;
      data = realloc(data, capacity);
    }
  }
  if (!data || ferror(f)) {
    fail("a file cannot be read");
  }
  fclose(f);
  data[length] = '\0';
  return data;
}

static size_t split(char * line, char ** fields) {
  size_t n = 0;
  while (line && n < MAX_FIELDS) {
    fields[n++] = line;
    char * tab = strchr(line, '\t');
    if (tab) {
      *tab++ = '\0';
    }
    line = tab;
  }
  return n;
}

static void print_escaped(const char * s, size_t length) {
  for (size_t i = 0; i < length; i++) {
    if (s[i] == '\\' || s[i] == '\t' || s[i] == '\n') {
      putchar('\\');
      putchar(s[i] == '\t' ? 't' : s[i] == '\n' ? 'n' : '\\');
    }
    else {
      putchar(s[i]);
    }
  }
}

static void answer(char * input) {
  char * next = input;
  while (next && *next) {
    char * line = next;
    next = strchr(line, '\n');
    if (next) {
      *next++ = '\0';
    }
    char * f[MAX_FIELDS];
    if (split(line, f) != 7) {
      fail("a question is malformed");
    }
    for (size_t i = 0; i < 7; i++) {
      unescape(f[i]);
    }
    GMARK_CSS_Counter_Options options;
    memset(&options, 0, sizeof options);
    options.flow.writing_mode = (GMARK_CSS_Writing_Mode)strtol(f[4], NULL, 10);
    options.flow.direction = (GMARK_CSS_Direction)strtol(f[5], NULL, 10);
    options.flow.text_orientation = (GMARK_CSS_Text_Orientation)strtol(f[6], NULL, 10);
    GMARK_CSS_Counter_Text got = {0};
    render(f[2], f[3], strtoll(f[1], NULL, 10), 0, &options, &got);
    printf("%s\t", f[0]);
    print_escaped(got.data, got.length);
    putchar('\n');
    gmark_css_counter_text_release(&got);
  }
}

int main(int argc, char ** argv) {
  if (argc == 2 && strcmp(argv[1], "--answer") == 0) {
    if (gmark_css_registry_new(NULL, &registry) != GMARK_CSS_OK) {
      fail("no registry");
    }
    char * input = read_all("/dev/stdin");
    answer(input);
    free(input);
    gmark_css_registry_free(registry);
    return 0;
  }
  if (argc != 3) {
    fail("usage: css_counter_suite <vectors.tsv> <exceptions>");
  }
  if (gmark_css_registry_new(NULL, &registry) != GMARK_CSS_OK) {
    fail("no registry");
  }
  const int print = getenv("COUNTER_SUITE_PRINT") != NULL;
  char * vectors = read_all(argv[1]);
  char * listed = read_all(argv[2]);
  static exception exceptions[4096];
  size_t exception_count = 0;
  for (char * line = strtok(listed, "\n"); line; line = strtok(NULL, "\n")) {
    if (line[0] == '#') {
      continue;
    }
    char * fields[MAX_FIELDS];
    if (split(line, fields) != 4 || !fields[3][0] || exception_count == sizeof exceptions / sizeof exceptions[0]) {
      fail("an exception is not `page, value, style, reason`");
    }
    exceptions[exception_count].page = fields[0];
    exceptions[exception_count].value = fields[1];
    exceptions[exception_count].style = fields[2];
    exception_count++;
  }
  size_t total = 0, passed = 0, excepted = 0, wrong = 0;
  char * next = vectors;
  while (next && *next) {
    char * line = next;
    next = strchr(line, '\n');
    if (next) {
      *next++ = '\0';
    }
    char * f[MAX_FIELDS];
    const size_t n = split(line, f);
    for (size_t i = 0; i < n; i++) {
      unescape(f[i]);
    }
    if (n < 6 || (f[0][0] == 'P' && n != 10)) {
      fail("a vector is malformed");
    }
    GMARK_CSS_Counter_Text got = {0}, want = {0};
    int ok = 0;
    total++;
    if (f[0][0] == 'P') {
      render(f[3], f[4], strtoll(f[2], NULL, 10), 1, NULL, &got);
      render(f[6], f[7], strtoll(f[5], NULL, 10), 1, NULL, &want);
      if (gmark_css_counter_text_append(&got, f[8], strlen(f[8])) != GMARK_CSS_OK || gmark_css_counter_text_append(&want, f[9], strlen(f[9])) != GMARK_CSS_OK) {
        fail("out of memory");
      }
      ok = strcmp(got.data, want.data) == 0;
    }
    else {
      render(f[3], f[4], strtoll(f[2], NULL, 10), f[0][0] == 'M', NULL, &got);
      for (size_t i = 5; i < n; i++) {
        ok = ok || strcmp(got.data, f[i]) == 0;
      }
    }
    if (ok) {
      passed++;
    }
    else {
      size_t k = 0;
      while (k < exception_count && (strcmp(exceptions[k].page, f[1]) || strcmp(exceptions[k].value, f[2]) || strcmp(exceptions[k].style, f[3]))) {
        k++;
      }
      if (k < exception_count) {
        exceptions[k].used = 1;
        excepted++;
      }
      else {
        wrong++;
      }
      if (print || k == exception_count) {
        fprintf(stderr, "%s\t%s\t%s\tsaid [%s] wanted [%s]\n", f[1], f[2], f[3], got.data, f[0][0] == 'P' ? want.data : f[5]);
      }
    }
    gmark_css_counter_text_release(&got);
    gmark_css_counter_text_release(&want);
  }
  size_t stale = 0;
  for (size_t k = 0; k < exception_count; k++) {
    if (!exceptions[k].used) {
      fprintf(stderr, "STALE EXCEPTION: %s\t%s\t%s\n", exceptions[k].page, exceptions[k].value, exceptions[k].style);
      stale++;
    }
  }
  const char * floor_text = getenv("CSS_COUNTER_FLOOR");
  const size_t floor_value = floor_text ? (size_t)strtoul(floor_text, NULL, 10) : 3000;
  printf("css-counter-text: %zu of %zu vectors pass, %zu excepted, %zu wrong, %zu stale exceptions\n", passed, total, excepted, wrong, stale);
  if (total < floor_value) {
    fprintf(stderr, "only %zu vectors were read; the floor is %zu\n", total, floor_value);
    return 1;
  }
  free(vectors);
  free(listed);
  gmark_css_registry_free(registry);
  return wrong || stale ? 1 : 0;
}
