#include <ghoti.io/markup/encoding.h>
#include <stdio.h>
#include <string.h>

/* The standard's default is to replace what is not well-formed with U+FFFD. Fatal mode stops instead, and says where. */
static void fatal(void) {
  const char * bytes = "ok \xE2\x82 oops";   /* a truncated euro sign */
  char * utf8 = NULL;
  size_t length = 0;
  GMARK_Decoder_Result result;

  GMARK_Decoder_Options options = gmark_decoder_options_default();
  GMARK_Encoding_Status status = gmark_encoding_decode_buffer(GMARK_ENCODING_UTF_8, &options, bytes, strlen(bytes), &utf8, &length, &result);
  printf("replacement mode: %s, %zu replaced\n", gmark_encoding_status_string(status), result.replacements);
  gmark_encoding_buffer_free(utf8);

  options.error_mode = GMARK_DECODER_FATAL;
  status = gmark_encoding_decode_buffer(GMARK_ENCODING_UTF_8, &options, bytes, strlen(bytes), &utf8, &length, &result);
  printf("fatal mode: %s at byte %zu\n", gmark_encoding_status_string(status), result.error_offset);
}
