/**
 * @file
 *
 * This library's answer to the questions tools/oracle/containers/xml/driver.c
 * puts to libxml2 and expat, in the same framed, hex-encoded protocol, so that
 * tools/oracle/xml_diff.py compares two event lists and not two texts.
 *
 * Read `<len>\n` then that many bytes, repeated; `-1\n` ends the stream. Per
 * document:
 *
 *     BEGIN
 *     OURS ACCEPT | REFUSE <status> <offset> <line> <column> | DECLINE <status> ...
 *     [DUMP ... ENDDUMP]                 only on ACCEPT
 *     END
 *
 * **REFUSE and DECLINE are different statements.** REFUSE is a well-formedness
 * verdict: the document is not XML. DECLINE is a statement about the parser: an
 * encoding or version it does not read, a limit, an allocation. A DECLINE says
 * nothing about the document, and the comparison keeps the two apart.
 *
 * The dump lines are the ones the reference driver prints (see its header). A
 * namespace declaration, which this library keeps as an attribute in the xmlns
 * namespace, is printed as an `N` line, because that is what the references do.
 *
 * Copyright 2026 by Corey Pennycuff
 */

#include <ghoti.io/markup/xml.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put_hex(const char * bytes, size_t len) {
  if (!bytes) {
    fputs("-", stdout);
    return;
  }
  if (!len) {
    fputs(".", stdout);
    return;
  }
  for (size_t i = 0; i < len; i++) {
    printf("%02x", (unsigned char) bytes[i]);
  }
}

static void put_str(const char * s) {
  put_hex(s, s ? strlen(s) : 0);
}

#define NAME(x) case x: return #x

static const char * name_of(GMARK_XML_Status s) {
  switch (s) {
    NAME(GMARK_XML_OK);
    NAME(GMARK_XML_E_INVALID);
    NAME(GMARK_XML_E_OOM);
    NAME(GMARK_XML_E_SYNTAX);
    NAME(GMARK_XML_E_UNEXPECTED_EOF);
    NAME(GMARK_XML_E_UTF8);
    NAME(GMARK_XML_E_CHARACTER);
    NAME(GMARK_XML_E_MISMATCHED_TAG);
    NAME(GMARK_XML_E_DUPLICATE_ATTRIBUTE);
    NAME(GMARK_XML_E_ENTITY);
    NAME(GMARK_XML_E_NAMESPACE);
    NAME(GMARK_XML_E_DOCTYPE);
    NAME(GMARK_XML_E_UNSUPPORTED_ENCODING);
    NAME(GMARK_XML_E_UNSUPPORTED_VERSION);
    NAME(GMARK_XML_E_LIMIT_INPUT);
    NAME(GMARK_XML_E_LIMIT_DEPTH);
    NAME(GMARK_XML_E_LIMIT_ATTRIBUTES);
    NAME(GMARK_XML_E_LIMIT_VALUE);
    NAME(GMARK_XML_E_LIMIT_NAME);
    NAME(GMARK_XML_E_LIMIT_NODES);
    NAME(GMARK_XML_E_LIMIT_NAMESPACES);
    NAME(GMARK_XML_E_INVALID_SEQUENCE);
    NAME(GMARK_XML_E_ENCODING_MISMATCH);
    default: return "GMARK_XML_E_OTHER";
  }
}

static int is_verdict(GMARK_XML_Status s) {
  switch (s) {
    case GMARK_XML_E_SYNTAX:
    case GMARK_XML_E_UNEXPECTED_EOF:
    case GMARK_XML_E_UTF8:
    case GMARK_XML_E_CHARACTER:
    case GMARK_XML_E_MISMATCHED_TAG:
    case GMARK_XML_E_DUPLICATE_ATTRIBUTE:
    case GMARK_XML_E_ENTITY:
    case GMARK_XML_E_NAMESPACE:
    case GMARK_XML_E_DOCTYPE:
    case GMARK_XML_E_INVALID_SEQUENCE:
    case GMARK_XML_E_ENCODING_MISMATCH:
      return 1;
    default:
      return 0;
  }
}

static void put_data(const char * tag, GMARK_Tree_Node * n) {
  size_t len = 0;
  const char * d = gmark_tree_node_data(n, &len);
  printf("%s ", tag);
  put_hex(d ? d : "", len);
  printf("\n");
}

static void dump(GMARK_Tree_Document * doc) {
  printf("DUMP\n");
  GMARK_Tree_Standalone sa = GMARK_TREE_STANDALONE_UNSPECIFIED;
  const char * version = gmark_tree_document_xml_version(doc, &sa);
  if (version) {
    printf("X ");
    put_str(version);
    printf(" %d\n", sa == GMARK_TREE_STANDALONE_UNSPECIFIED ? -1 : sa == GMARK_TREE_STANDALONE_YES ? 1 : 0);
  }
  GMARK_Tree_Node * root = gmark_tree_document_root(doc);
  GMARK_Tree_Node * n = gmark_tree_node_first_child(root);
  while (n) {
    switch (gmark_tree_node_kind(n)) {
      case GMARK_TREE_KIND_DOCTYPE:
        printf("D ");
        put_str(gmark_tree_doctype_name(n));
        printf(" ");
        put_str(gmark_tree_doctype_public_id(n));
        printf(" ");
        put_str(gmark_tree_doctype_system_id(n));
        printf("\n");
        break;
      case GMARK_TREE_KIND_ELEMENT: {
        printf("S ");
        put_str(gmark_tree_element_namespace(n));
        printf(" ");
        put_str(gmark_tree_element_local_name(n));
        printf(" ");
        put_str(gmark_tree_element_prefix(n));
        printf("\n");
        const size_t count = gmark_tree_element_attribute_count(n);
        for (size_t i = 0; i < count; i++) {
          GMARK_Tree_Attribute a;
          gmark_tree_element_attribute_at(n, i, &a);
          if (a.ns && strcmp(a.ns, GMARK_TREE_NS_XMLNS) == 0) {
            /* xmlns="u" is prefix NULL and local xmlns; xmlns:p="u" is prefix
               xmlns and local p. */
            printf("N ");
            if (a.prefix) {
              put_str(a.local);
            }
            else {
              put_str(NULL);
            }
            printf(" ");
            put_hex(a.value, a.value_length);
            printf("\n");
          }
          else {
            printf("A ");
            put_str(a.ns);
            printf(" ");
            put_str(a.local);
            printf(" ");
            put_str(a.prefix);
            printf(" ");
            put_hex(a.value, a.value_length);
            printf("\n");
          }
        }
        break;
      }
      case GMARK_TREE_KIND_TEXT:
        put_data("T", n);
        break;
      case GMARK_TREE_KIND_CDATA:
        put_data("C", n);
        break;
      case GMARK_TREE_KIND_COMMENT:
        put_data("M", n);
        break;
      case GMARK_TREE_KIND_PROCESSING_INSTRUCTION: {
        size_t len = 0;
        const char * d = gmark_tree_node_data(n, &len);
        printf("P ");
        put_str(gmark_tree_pi_target(n));
        printf(" ");
        put_hex(d ? d : "", len);
        printf("\n");
        break;
      }
      default:
        printf("R ");
        put_str("?");
        printf("\n");
        break;
    }
    GMARK_Tree_Node * c = gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT
        ? gmark_tree_node_first_child(n) : NULL;
    if (c) {
      n = c;
      continue;
    }
    for (;;) {
      if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT
          && !gmark_tree_node_first_child(n)) {
        printf("E\n");
      }
      GMARK_Tree_Node * next = gmark_tree_node_next_sibling(n);
      if (next) {
        n = next;
        break;
      }
      n = gmark_tree_node_parent(n);
      if (!n || n == root) {
        n = NULL;
        break;
      }
      printf("E\n");
    }
  }
  printf("ENDDUMP\n");
}

int main(void) {
  char header[64];
  while (fgets(header, sizeof(header), stdin)) {
    long len = strtol(header, NULL, 10);
    if (len < 0) {
      break;
    }
    char * data = malloc((size_t) len + 1);
    if (!data) {
      return 3;
    }
    if (len && fread(data, 1, (size_t) len, stdin) != (size_t) len) {
      free(data);
      return 3;
    }
    data[len] = '\0';
    printf("BEGIN\n");
    GMARK_Tree_Document * doc = NULL;
    GMARK_XML_Error err;
    memset(&err, 0, sizeof(err));
    GMARK_XML_Status st = gmark_xml_parse(data, (size_t) len, NULL, &doc, &err);
    if (st == GMARK_XML_OK) {
      printf("OURS ACCEPT\n");
      dump(doc);
      gmark_tree_document_free(doc);
    }
    else {
      printf("OURS %s %s %zu %zu %zu\n", is_verdict(st) ? "REFUSE" : "DECLINE",
          name_of(st), err.byte_offset, err.line, err.column);
    }
    gmark_xml_error_free(&err);
    printf("END\n");
    free(data);
  }
  return 0;
}
