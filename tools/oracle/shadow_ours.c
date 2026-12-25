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

/*
 * This library's side of the shadow tree differential (tools/oracle/shadow_diff.py). Standard input holds documents, each a line with its length in bytes
 * and then that many bytes; for each, the lines containers/cssprop/shadow_driver.mjs writes of the same document in a browser, then a line `===`: the tree
 * with its shadow roots and template contents, each slot's assigned and flattened nodes, the flat tree, and computed values of the elements with an id.
 * A closed shadow root is shown on a custom element (named x-something) alone, as the browser side can reach it.
 */
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_LISTED 4096

static void die(const char * what) {
  fprintf(stderr, "shadow-ours: %s\n", what);
  exit(2);
}

typedef struct {
  GMARK_Tree_Flat * flat;
  const GMARK_Tree_Node * elements[MAX_LISTED];
  const GMARK_Tree_Node * slots[MAX_LISTED];
  size_t element_count, slot_count;
} Dump;

static bool is_html(const GMARK_Tree_Node * n, const char * name) {
  const char * ns = gmark_tree_element_namespace(n);
  return gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT && ns && strcmp(ns, GMARK_TREE_NS_HTML) == 0 && strcmp(gmark_tree_element_local_name(n), name) == 0;
}

static bool wanted(const GMARK_Tree_Node * n) {
  const GMARK_Tree_Kind k = gmark_tree_node_kind(n);
  return k == GMARK_TREE_KIND_ELEMENT || k == GMARK_TREE_KIND_TEXT;
}

static const char * attribute(const GMARK_Tree_Node * n, const char * name) {
  GMARK_Tree_Attribute a;
  return gmark_tree_element_get_attribute(n, NULL, name, &a) ? a.value : NULL;
}

/* one line a node: a line break or a tab in the text is written as a space, on both sides */
static void one_line(const char * s, size_t length) {
  for (size_t i = 0; i < length; i++) {
    putchar(s[i] == '\n' || s[i] == '\r' || s[i] == '\t' ? ' ' : s[i]);
  }
}

static void label(const GMARK_Tree_Node * n) {
  if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_TEXT) {
    size_t length = 0;
    const char * data = gmark_tree_node_data(n, &length);
    putchar('"');
    one_line(data, length);
    putchar('"');
    return;
  }
  const char * id = attribute(n, "id");
  const char * name = id && *id ? id : gmark_tree_element_local_name(n);
  putchar('#');
  one_line(name, strlen(name));
}

static GMARK_Tree_Node * visible_root(const GMARK_Tree_Node * e) {
  GMARK_Tree_Node * r = gmark_tree_element_shadow_root(e);
  GMARK_Tree_Shadow_Options o;
  if (r && gmark_tree_shadow_root_options(r, &o) && o.mode == GMARK_TREE_SHADOW_CLOSED && strncmp(gmark_tree_element_local_name(e), "x-", 2) != 0) {
    return NULL;
  }
  return r;
}

static int by_text(const void * a, const void * b) {
  return strcmp(*(char * const *)a, *(char * const *)b);
}

static void pad(int depth) {
  for (int i = 0; i < depth; i++) {
    putchar('.');
  }
}

static void tree(Dump * d, const GMARK_Tree_Node * n, int depth, bool styled, bool shadowed) {
  pad(depth);
  if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_TEXT) {
    label(n);
    putchar('\n');
    return;
  }
  char * attrs[64];
  size_t count = gmark_tree_element_attribute_count(n);
  if (count > 64) {
    die("too many attributes");
  }
  for (size_t i = 0; i < count; i++) {
    GMARK_Tree_Attribute a;
    if (gmark_tree_element_attribute_at(n, i, &a) != GMARK_TREE_OK) {
      die("an attribute");
    }
    const size_t size = strlen(a.local) + a.value_length + 2;
    attrs[i] = malloc(size);
    if (!attrs[i]) {
      die("out of memory");
    }
    snprintf(attrs[i], size, "%s=%s", a.local, a.value);
  }
  qsort(attrs, count, sizeof *attrs, by_text);
  printf("<%s", gmark_tree_element_local_name(n));
  for (size_t i = 0; i < count; i++) {
    putchar(' ');
    one_line(attrs[i], strlen(attrs[i]));
    free(attrs[i]);
  }
  puts(">");
  if (styled && attribute(n, "id") && d->element_count < MAX_LISTED) {
    d->elements[d->element_count++] = n;
  }
  if (shadowed && is_html(n, "slot") && d->slot_count < MAX_LISTED) {
    d->slots[d->slot_count++] = n;
  }
  if (is_html(n, "style")) {
    return;
  }
  GMARK_Tree_Node * root = visible_root(n);
  if (root && !styled) {
    /* in a template's content nothing is upgraded, so the browser side reaches no closed root */
    GMARK_Tree_Shadow_Options inert;
    if (gmark_tree_shadow_root_options(root, &inert) && inert.mode == GMARK_TREE_SHADOW_CLOSED) {
      root = NULL;
    }
  }
  if (root) {
    GMARK_Tree_Shadow_Options o;
    gmark_tree_shadow_root_options(root, &o);
    pad(depth + 1);
    printf("#shadow %s delegates=%d clonable=%d serializable=%d\n", o.mode == GMARK_TREE_SHADOW_OPEN ? "open" : "closed", o.delegates_focus, o.clonable, o.serializable);
    for (const GMARK_Tree_Node * c = gmark_tree_node_first_child(root); c; c = gmark_tree_node_next_sibling(c)) {
      if (wanted(c)) {
        tree(d, c, depth + 2, styled, true);
      }
    }
  }
  const GMARK_Tree_Node * content = gmark_tree_element_template_content(n);
  if (is_html(n, "template")) {
    pad(depth + 1);
    puts("#content");
    for (const GMARK_Tree_Node * c = content ? gmark_tree_node_first_child(content) : NULL; c; c = gmark_tree_node_next_sibling(c)) {
      if (wanted(c)) {
        tree(d, c, depth + 2, false, false);
      }
    }
  }
  for (const GMARK_Tree_Node * c = gmark_tree_node_first_child(n); c; c = gmark_tree_node_next_sibling(c)) {
    if (wanted(c)) {
      tree(d, c, depth + 1, styled, shadowed);
    }
  }
}

/* DOM's "find flattened slottables", over the library's assigned nodes. */
static void flattened(Dump * d, const GMARK_Tree_Node * slot, bool * first) {
  const GMARK_Tree_Node * a = gmark_tree_flat_first_assigned(d->flat, slot);
  const bool fallback = !a;
  for (const GMARK_Tree_Node * n = fallback ? gmark_tree_node_first_child(slot) : a; n;
       n = fallback ? gmark_tree_node_next_sibling(n) : gmark_tree_flat_next_assigned(d->flat, n)) {
    if (!wanted(n)) {
      continue;
    }
    if (is_html(n, "slot") && gmark_tree_node_containing_shadow_root(n)) {
      flattened(d, n, first);
      continue;
    }
    if (!*first) {
      putchar(',');
    }
    *first = false;
    label(n);
  }
}

static void flat(Dump * d, const GMARK_Tree_Node * n, int depth) {
  pad(depth);
  label(n);
  putchar('\n');
  if (gmark_tree_node_kind(n) != GMARK_TREE_KIND_ELEMENT || is_html(n, "style")) {
    return;
  }
  /* a closed root the browser side cannot reach: it lists the host's own children, and so does this */
  const bool unseen = gmark_tree_element_shadow_root(n) && !visible_root(n);
  for (const GMARK_Tree_Node * c = unseen ? gmark_tree_node_first_child(n) : gmark_tree_flat_first_child(d->flat, n); c;
       c = unseen ? gmark_tree_node_next_sibling(c) : gmark_tree_flat_next_sibling(d->flat, c)) {
    if (wanted(c)) {
      if (!unseen && gmark_tree_flat_parent(d->flat, c) != n) {
        printf("!! the flat parent of a child is not the element it was reached from\n");
      }
      flat(d, c, depth + 1);
    }
  }
}

static void computed(Dump * d, GMARK_CSSOM_Document * doc) {
  static const char * const names[] = {"z-index", "tab-size", "--v", "display"};
  for (size_t i = 0; i < d->element_count; i++) {
    const GMARK_Tree_Node * e = d->elements[i];
    GMARK_CSSOM_Decl * decl = NULL;
    label(e);
    if (gmark_cssom_computed_style(doc, gmark_css_markup_handle(e), NULL, 0, &decl) != GMARK_CSS_OK) {
      die("no computed style");
    }
    for (size_t p = 0; p < (is_html(e, "slot") ? 4u : 3u); p++) {
      char * value = NULL;
      size_t length = 0;
      if (gmark_cssom_decl_get_property_value(decl, names[p], strlen(names[p]), &value, &length) != GMARK_CSS_OK) {
        die("no value");
      }
      const char * v = value ? value : "";
      while (*v == ' ') {
        v++;
      }
      printf(" %s=%s", names[p], v);
      gmark_cssom_buffer_free(NULL, value);
    }
    putchar('\n');
    gmark_cssom_decl_release(decl);
  }
}

static void run(const char * text, size_t length, const GMARK_CSS_Registry * registry) {
  GMARK_HTML_Parse_Options po = gmark_html_parse_options_default();
  po.declarative_shadow_roots = true;
  GMARK_Tree_Document * tree_document = NULL;
  GMARK_HTML_Result hr;
  memset(&hr, 0, sizeof hr);
  if (gmark_html_parse(text, length, &po, &tree_document, &hr) != GMARK_HTML_OK) {
    die("the parser refused a document");
  }
  gmark_html_result_free(&hr);
  static Dump d;
  memset(&d, 0, sizeof d);
  GMARK_CSS_Markup_Adapter * css = NULL;
  GMARK_CSSOM_Document * doc = NULL;
  GMARK_CSSOM_Markup_Binding * binding = NULL;
  if (gmark_tree_flat_new(tree_document, &d.flat) != GMARK_TREE_OK || gmark_css_markup_adapter_new(tree_document, NULL, &css) != GMARK_CSS_OK) {
    die("setting up");
  }
  GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(css);
  GMARK_CSSOM_Config c = gmark_cssom_config_default();
  c.registry = registry;
  c.element_interface = gmark_css_markup_interface(css);
  c.match_options = &mo;
  c.tree_version = &gmark_cssom_markup_tree_version;
  c.tree_version_user = tree_document;
  if (gmark_cssom_document_new(&c, &doc) != GMARK_CSS_OK) {
    die("no CSSOM document");
  }
  if (gmark_cssom_document_register_html_ua_sheet(doc, GMARK_CSS_HTML_UA_STANDARD, NULL, NULL) != GMARK_CSS_OK
      || gmark_cssom_document_register_html_ua_sheet(doc, GMARK_CSS_HTML_UA_CSS_MODULES, NULL, NULL) != GMARK_CSS_OK) {
    die("no user-agent sheet");
  }
  GMARK_CSSOM_Markup_Options bo = gmark_cssom_markup_options_default();
  bo.shadow_trees = true;
  if (gmark_cssom_markup_binding_new(doc, gmark_cssom_document_scope(doc), tree_document, &bo, &binding) != GMARK_CSS_OK || gmark_cssom_markup_sync(binding, NULL) != GMARK_CSS_OK) {
    die("no binding");
  }
  const GMARK_Tree_Node * body = gmark_tree_node_first_child(gmark_tree_document_root(tree_document));
  while (body && gmark_tree_node_kind(body) != GMARK_TREE_KIND_ELEMENT) {
    body = gmark_tree_node_next_sibling(body);
  }
  for (body = body ? gmark_tree_node_first_child(body) : NULL; body && !is_html(body, "body"); body = gmark_tree_node_next_sibling(body)) {
  }
  if (!body) {
    die("no body");
  }
  tree(&d, body, 0, true, false);
  puts("--- slots");
  for (size_t i = 0; i < d.slot_count; i++) {
    label(d.slots[i]);
    printf(" assigned=");
    bool first = true;
    for (const GMARK_Tree_Node * a = gmark_tree_flat_first_assigned(d.flat, d.slots[i]); a; a = gmark_tree_flat_next_assigned(d.flat, a)) {
      if (!first) {
        putchar(',');
      }
      first = false;
      label(a);
      if (gmark_tree_flat_assigned_slot(d.flat, a) != d.slots[i]) {
        printf("!!not-its-slot");
      }
    }
    printf(" flattened=");
    first = true;
    flattened(&d, d.slots[i], &first);
    putchar('\n');
  }
  puts("--- flat");
  flat(&d, body, 0);
  puts("--- computed");
  computed(&d, doc);
  puts("===");
  gmark_cssom_markup_binding_free(binding);
  gmark_cssom_document_release(doc);
  gmark_css_markup_adapter_free(css);
  gmark_tree_flat_free(d.flat);
  gmark_tree_document_free(tree_document);
}

int main(void) {
  GMARK_CSS_Registry * registry = NULL;
  if (gmark_css_registry_new(NULL, &registry) != GMARK_CSS_OK) {
    die("no registry");
  }
  char line[64];
  while (fgets(line, sizeof line, stdin)) {
    const size_t length = strtoul(line, NULL, 10);
    char * text = malloc(length + 1);
    if (!text || fread(text, 1, length, stdin) != length) {
      die("a document cut short");
    }
    text[length] = '\0';
    run(text, length, registry);
    free(text);
    fflush(stdout);
  }
  gmark_css_registry_free(registry);
  return 0;
}
