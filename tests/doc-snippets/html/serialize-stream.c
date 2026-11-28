#include <ghoti.io/markup/html.h>
#include <stdio.h>
#include <string.h>

static GMARK_Tree_Status to_stdout(void * user, const char * bytes, size_t length) {
  (void)user;
  return fwrite(bytes, 1, length, stdout) == length ? GMARK_TREE_OK : GMARK_TREE_E_WRITE;
}

/* Write HTML that is not a markup tree: the token stream the tree walk is made of. The serializer holds back at most one
   tag, so `</li>` can be left out when `<li>` follows. */
static void serialize_stream(void) {
  GMARK_HTML_Serialize_Options opts = gmark_html_serialize_options_default();
  opts.omit_optional_tags = true;
  GMARK_Tree_Sink sink = {to_stdout, NULL};
  GMARK_HTML_Serializer * ser = NULL;
  if (gmark_html_serializer_new(&opts, &sink, &ser) != GMARK_HTML_OK) {
    return;
  }

  GMARK_Tree_Attribute id;
  memset(&id, 0, sizeof(id));
  id.local = "id";
  id.value = "list";
  id.value_length = 4;

  gmark_html_serializer_start_tag(ser, NULL, "ul", &id, 1);
  for (int i = 1; i <= 3; i++) {
    char item[32];
    snprintf(item, sizeof(item), "item <%d>", i);
    gmark_html_serializer_start_tag(ser, NULL, "li", NULL, 0);
    gmark_html_serializer_characters(ser, item, strlen(item));
    gmark_html_serializer_end_tag(ser, NULL, "li");
  }
  gmark_html_serializer_end_tag(ser, NULL, "ul");

  GMARK_HTML_Serialize_Result result;
  gmark_html_serializer_finish(ser, &result);
  printf("\n%zu bytes, %zu end tags left out\n", result.bytes_written, result.omitted_end_tags);
  gmark_html_serializer_free(ser);
}
