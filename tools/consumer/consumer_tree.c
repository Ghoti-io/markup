/* SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.  An out-of-tree consumer: it includes one public header
 * family through the installed include path and links through pkg-config (tools/consumer/run.sh). */
#include <ghoti.io/markup/tree.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  GMARK_Tree_Document * doc = NULL;
  if (gmark_tree_document_new(NULL, &doc) != GMARK_TREE_OK) {
    return 1;
  }
  GMARK_Tree_Node * el = NULL;
  GMARK_Tree_Node * text = NULL;
  if (gmark_tree_create_element(doc, GMARK_TREE_NS_HTML, NULL, "p", &el) != GMARK_TREE_OK
      || gmark_tree_element_set_attribute(el, NULL, NULL, "class", "a<b", 3) != GMARK_TREE_OK
      || gmark_tree_create_text(doc, "x & y", 5, &text) != GMARK_TREE_OK
      || gmark_tree_append_child(el, text) != GMARK_TREE_OK
      || gmark_tree_append_child(gmark_tree_document_root(doc), el) != GMARK_TREE_OK) {
    gmark_tree_document_free(doc);
    return 1;
  }
  gmark_tree_dump(gmark_tree_document_root(doc), stdout);
  printf("%zu nodes\n", gmark_tree_document_node_count(doc));
  gmark_tree_document_free(doc);
  return 0;
}
