#include <ghoti.io/markup/css.h>
#include <stdio.h>
#include <string.h>

/* A stylesheet that arrives in pieces: the answer does not depend on where they were cut. */
static void stream(void) {
  const char * pieces[] = {"a { col", "or: re", "d } b", " { margin: 0 }"};
  GMARK_CSS_Stream * s = NULL;
  size_t total = 0;

  if (gmark_css_stream_new(GMARK_CSS_TREE_STYLESHEET, NULL, &s) != GMARK_CSS_OK) {
    return;
  }
  for (size_t i = 0; i < sizeof pieces / sizeof pieces[0]; i++) {
    total += strlen(pieces[i]);
    gmark_css_stream_feed(s, pieces[i], strlen(pieces[i]));
  }
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result result;
  if (gmark_css_stream_finish(s, &tree, &result) == GMARK_CSS_OK) {
    printf("%zu rules from %zu bytes; the second is bytes %zu to %zu\n", tree->rule_count, total,
        tree->rules[1].span.offset, tree->rules[1].span.end);
    gmark_css_tree_free(tree);
  }
  gmark_css_result_free(&result);
  gmark_css_stream_free(s);

  /* The input limit is met as the input arrives. */
  GMARK_CSS_Parse_Options opts = gmark_css_parse_options_default();
  opts.max_input_bytes = 10;
  gmark_css_stream_new(GMARK_CSS_TREE_STYLESHEET, &opts, &s);
  printf("%s\n", gmark_css_status_string(gmark_css_stream_feed(s, pieces[0], strlen(pieces[0]))));
  printf("%s\n", gmark_css_status_string(gmark_css_stream_feed(s, pieces[1], strlen(pieces[1]))));
  gmark_css_stream_free(s);
}
