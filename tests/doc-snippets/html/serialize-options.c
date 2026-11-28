#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

/* The options are a superset of the standard's, off unless asked for. Here the tags HTML lets a document leave out are
   left out, and an attribute is quoted only where the syntax needs it. */
static void serialize_options(void) {
  const char * text = "<!DOCTYPE html><html><head><title>Hello</title></head><body>"
                      "<ul><li class=a>one<li>two</ul><p title=\"a b\">Welcome</p></body></html>";
  GMARK_Tree_Document * doc = NULL;
  if (gmark_html_parse(text, strlen(text), NULL, &doc, NULL) != GMARK_HTML_OK) {
    return;
  }

  GMARK_HTML_Serialize_Options opts = gmark_html_serialize_options_default();
  opts.omit_optional_tags = true;
  opts.quote_attr_values = GMARK_HTML_QUOTE_WHEN_NEEDED;

  char * out = NULL;
  size_t length = 0;
  GMARK_HTML_Serialize_Result result;
  if (gmark_html_serialize_buffer(gmark_tree_document_root(doc), GMARK_HTML_SERIALIZE_CHILDREN, &opts, &out,
          &length, &result) == GMARK_HTML_OK) {
    printf("%s\n%zu start tags and %zu end tags left out\n", out, result.omitted_start_tags,
        result.omitted_end_tags);
    gmark_html_serialize_buffer_free(doc, &opts, out);
  }

  /* A combination that means nothing is refused before anything is written. */
  opts.space_before_trailing_solidus = true;
  GMARK_HTML_Status status = gmark_html_serialize_buffer(gmark_tree_document_root(doc),
      GMARK_HTML_SERIALIZE_CHILDREN, &opts, &out, &length, NULL);
  printf("%s\n", gmark_html_status_string(status));
  gmark_tree_document_free(doc);
}
