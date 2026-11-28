/* SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.  An out-of-tree consumer: it includes one public header
 * family through the installed include path and links through pkg-config (tools/consumer/run.sh). */
#include <ghoti.io/markup/encoding.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const GMARK_Encoding e = gmark_encoding_for_label(" Latin1 ", 8);
  if (e == GMARK_ENCODING_NONE) {
    return 1;
  }
  printf("%s\n", gmark_encoding_name(e));
  char * out = NULL;
  size_t len = 0;
  const unsigned char in[] = {'a', 0xE9, 'b'};
  GMARK_Decoder_Result r;
  if (gmark_encoding_decode_buffer(e, NULL, in, sizeof(in), &out, &len, &r) != GMARK_ENCODING_OK) {
    return 1;
  }
  printf("%zu bytes of UTF-8: %s\n", len, out);
  int ok = len == 4 && memcmp(out, "a\xc3\xa9" "b", 4) == 0;
  gmark_encoding_buffer_free(out);
  return ok ? 0 : 1;
}
