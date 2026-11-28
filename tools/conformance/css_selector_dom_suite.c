// SPDX-License-Identifier: LGPL-3.0-only
//
// Copyright (C) 2026 Corey Pennycuff
//
// This file is part of Ghoti.io Markup.
//
// Ghoti.io Markup is free software: you can redistribute it and/or modify it
// under the terms of the GNU Lesser General Public License version 3 as
// published by the Free Software Foundation.
//
// Ghoti.io Markup is distributed in the hope that it will be useful, but
// WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
// or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
// License for more details.
//
// You should have received a copy of the GNU Lesser General Public License

// The runner of the selector queries gate (tools/conformance/css_selector_dom_suite.py).
//
// It builds the contexts the DOM tests of web-platform-tests' dom/nodes run their selectors in -- the fixture `ParentNode-querySelector-All-content.html` parsed by this library's HTML
// parser, the special elements that `ParentNode-querySelector-All.js` adds with script (setupSpecialElements), the in-document element `#root` with a cloned copy of itself added
// to the body, a detached clone and a fragment holding a clone -- and answers requests on standard input, one a line, the fields separated by TAB and written with \\ for a backslash,
// \n for a line feed and \t for a tab:
//
//   Q TAB <context> TAB <selector>      querySelectorAll() on the context (document, element, detached or fragment), and querySelector(), which must be the first of the others
//   M TAB <id> TAB <selector>           matches() on the first element of the document that has the id
//
// The answers: `OK TAB <ids>` (the `id` attributes of the elements, in the order returned, separated by a space; an element with none is `?`), `SYNTAX`, `TRUE`, `FALSE`, `NOELEM`,
// `INCONSISTENT` (the first match is not the first of all), or `ERR TAB <status>`.
//
// The page loads the fixture with the fragment `#target`, so `:target` matches the element with that id; nothing else is dynamic.
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>
#include <ghoti.io/markup/tree/tree_query.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static GMARK_Tree_Document * g_doc;      // the document tests, with no copy of the root in the body
static GMARK_Tree_Document * g_doc2;     // the in-document element tests: the copy is in the body
static GMARK_Tree_Node * g_element;      // #root of g_doc2
static GMARK_Tree_Node * g_detached;
static GMARK_Tree_Node * g_fragment;

static char * unescape(const char * s, size_t n, size_t * out_len) {
  char * r = malloc(n + 1);
  size_t k = 0;
  for (size_t i = 0; i < n; i++) {
    if (s[i] == '\\' && i + 1 < n) {
      i++;
      r[k++] = s[i] == 'n' ? '\n' : s[i] == 't' ? '\t' : s[i];
    }
    else {
      r[k++] = s[i];
    }
  }
  r[k] = '\0';
  *out_len = k;
  return r;
}

static void escape_out(const char * s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (s[i] == '\\') {
      fputs("\\\\", stdout);
    }
    else if (s[i] == '\n') {
      fputs("\\n", stdout);
    }
    else if (s[i] == '\t') {
      fputs("\\t", stdout);
    }
    else {
      fputc(s[i], stdout);
    }
  }
}

static const GMARK_Tree_Node * find_id(const GMARK_Tree_Node * root, const char * id) {
  for (const GMARK_Tree_Node * n = root; n; n = gmark_tree_node_next_in_order(root, n, false)) {
    GMARK_Tree_Attribute a;
    if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT && gmark_tree_element_get_attribute(n, NULL, "id", &a) && strcmp(a.value, id) == 0) {
      return n;
    }
  }
  return NULL;
}

static GMARK_Tree_Node * must_create(GMARK_Tree_Document * doc, const char * ns, const char * local, const char * id) {
  GMARK_Tree_Node * n = NULL;
  if (gmark_tree_create_element(doc, ns, NULL, local, &n) != GMARK_TREE_OK) {
    fprintf(stderr, "css_selector_dom_suite: cannot create an element\n");
    exit(2);
  }
  if (id) {
    gmark_tree_element_set_attribute(n, NULL, NULL, "id", id, strlen(id));
  }
  return n;
}

#define HTML_NS "http://www.w3.org/1999/xhtml"

// ParentNode-querySelector-All.js, setupSpecialElements()
static void setup_special(GMARK_Tree_Document * doc, GMARK_Tree_Node * parent) {
  gmark_tree_append_child(parent, must_create(doc, HTML_NS, "null", NULL));
  gmark_tree_append_child(parent, must_create(doc, HTML_NS, "undefined", NULL));
  GMARK_Tree_Node * any_ns = must_create(doc, HTML_NS, "div", "any-namespace");
  GMARK_Tree_Node * no_ns = must_create(doc, HTML_NS, "div", "no-namespace");
  const char * const namespaces[4] = {HTML_NS, HTML_NS, NULL, "http://www.example.org/ns"};
  const char * const prefixes[2] = {"any-namespace-div", "no-namespace-div"};
  GMARK_Tree_Node * holders[2] = {any_ns, no_ns};
  for (int h = 0; h < 2; h++) {
    for (int i = 0; i < 4; i++) {
      char id[64];
      snprintf(id, sizeof id, "%s%d", prefixes[h], i + 1);
      gmark_tree_append_child(holders[h], must_create(doc, namespaces[i], "div", id));
    }
    gmark_tree_append_child(parent, holders[h]);
  }
  GMARK_Tree_Node * span = (GMARK_Tree_Node *)find_id(gmark_tree_document_root(doc), "attr-presence-i1");
  if (span) {
    gmark_tree_element_set_attribute(span, "http://www.example.org/ns", NULL, "title", "", 0);
  }
}

static void annotate_clone(GMARK_Tree_Node * root) {
  for (GMARK_Tree_Node * n = root; n; n = gmark_tree_node_next_in_order(root, n, false)) {
    if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT) {
      gmark_tree_element_set_attribute(n, NULL, NULL, "data-clone", "", 0);
    }
  }
}

static GMARK_Tree_Document * parse_fixture(const char * data, size_t len) {
  GMARK_Tree_Document * doc = NULL;
  GMARK_HTML_Result r;
  memset(&r, 0, sizeof r);
  if (gmark_html_parse(data, len, NULL, &doc, &r) != GMARK_HTML_OK) {
    fprintf(stderr, "css_selector_dom_suite: the fixture does not parse\n");
    exit(2);
  }
  gmark_html_result_free(&r);
  return doc;
}

static uint64_t target_state(void * user, const GMARK_Tree_Node * e) {
  (void)user;
  // the element the URL's fragment refers to, in the document the page loaded: an element of a detached tree or a fragment is not in it
  GMARK_Tree_Attribute a;
  if (!gmark_tree_element_get_attribute(e, NULL, "id", &a) || strcmp(a.value, "target") != 0) {
    return 0u;
  }
  const GMARK_Tree_Node * top = e;
  while (gmark_tree_node_parent(top)) {
    top = gmark_tree_node_parent(top);
  }
  return gmark_tree_node_kind(top) == GMARK_TREE_KIND_DOCUMENT ? GMARK_CSS_STATE_TARGET : 0u;
}

static GMARK_Tree_Query_Options options(void) {
  GMARK_Tree_Query_Options o = gmark_tree_query_options_default();
  o.state = target_state;
  return o;
}

static void print_ids(GMARK_Tree_Node ** nodes, size_t n) {
  fputs("OK\t", stdout);
  for (size_t i = 0; i < n; i++) {
    GMARK_Tree_Attribute a;
    if (i) {
      fputc(' ', stdout);
    }
    if (gmark_tree_element_get_attribute(nodes[i], NULL, "id", &a)) {
      escape_out(a.value, a.value_length);
    }
    else {
      fputc('?', stdout);
    }
  }
  fputc('\n', stdout);
}

int main(int argc, char ** argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: css_selector_dom_suite <ParentNode-querySelector-All-content.html>\n");
    return 2;
  }
  FILE * f = fopen(argv[1], "rb");
  if (!f) {
    fprintf(stderr, "css_selector_dom_suite: cannot open %s\n", argv[1]);
    return 2;
  }
  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  char * data = malloc((size_t)size + 1);
  if (fread(data, 1, (size_t)size, f) != (size_t)size) {
    return 2;
  }
  fclose(f);
  g_doc = parse_fixture(data, (size_t)size);
  g_doc2 = parse_fixture(data, (size_t)size);
  free(data);
  GMARK_Tree_Node * root = (GMARK_Tree_Node *)find_id(gmark_tree_document_root(g_doc), "root");
  g_element = (GMARK_Tree_Node *)find_id(gmark_tree_document_root(g_doc2), "root");
  if (!root || !g_element) {
    fprintf(stderr, "css_selector_dom_suite: the fixture has no #root\n");
    return 2;
  }
  setup_special(g_doc, root);
  setup_special(g_doc2, g_element);
  GMARK_Tree_Node * out_of_scope = NULL;
  gmark_tree_clone(g_doc2, g_element, true, &out_of_scope);
  annotate_clone(out_of_scope);
  GMARK_Tree_Node * body2 = (GMARK_Tree_Node *)find_id(gmark_tree_document_root(g_doc2), "body");
  gmark_tree_append_child(body2, out_of_scope);
  gmark_tree_clone(g_doc, root, true, &g_detached);
  gmark_tree_create_fragment(g_doc, &g_fragment);
  GMARK_Tree_Node * fc = NULL;
  gmark_tree_clone(g_doc, root, true, &fc);
  gmark_tree_append_child(g_fragment, fc);

  const GMARK_Tree_Query_Options o = options();
  char * line = NULL;
  size_t cap = 0;
  ssize_t got;
  while ((got = getline(&line, &cap, stdin)) >= 0) {
    size_t n = (size_t)got;
    if (n && line[n - 1] == '\n') {
      n--;
    }
    char * tab1 = memchr(line, '\t', n);
    char * tab2 = tab1 ? memchr(tab1 + 1, '\t', n - (size_t)(tab1 + 1 - line)) : NULL;
    if (!tab1 || !tab2) {
      puts("ERR\tbad request");
      continue;
    }
    size_t slen;
    char * sel = unescape(tab2 + 1, n - (size_t)(tab2 + 1 - line), &slen);
    *tab2 = '\0';
    const char * arg = tab1 + 1;
    if (line[0] == 'Q') {
      const GMARK_Tree_Node * scope = strcmp(arg, "document") == 0 ? gmark_tree_document_root(g_doc)
          : strcmp(arg, "element") == 0 ? g_element : strcmp(arg, "detached") == 0 ? g_detached : g_fragment;
      GMARK_Tree_Node ** nodes = NULL;
      size_t count = 0;
      GMARK_Tree_Node * first = NULL;
      GMARK_Tree_Status st = gmark_tree_query_selector_all(scope, sel, slen, &o, &nodes, &count, NULL);
      if (st == GMARK_TREE_E_SELECTOR) {
        puts("SYNTAX");
      }
      else if (st != GMARK_TREE_OK) {
        printf("ERR\t%s\n", gmark_tree_status_string(st));
      }
      else {
        st = gmark_tree_query_selector(scope, sel, slen, &o, &first, NULL);
        if (st != GMARK_TREE_OK || first != (count ? nodes[0] : NULL)) {
          puts("INCONSISTENT");
        }
        else {
          print_ids(nodes, count);
        }
        gmark_tree_query_free(&o, nodes);
      }
    }
    else {
      const GMARK_Tree_Node * el = find_id(gmark_tree_document_root(g_doc), arg);
      if (!el) {
        puts("NOELEM");
      }
      else {
        bool m = false;
        const GMARK_Tree_Status st = gmark_tree_matches(el, sel, slen, &o, &m, NULL);
        if (st == GMARK_TREE_E_SELECTOR) {
          puts("SYNTAX");
        }
        else if (st != GMARK_TREE_OK) {
          printf("ERR\t%s\n", gmark_tree_status_string(st));
        }
        else {
          puts(m ? "TRUE" : "FALSE");
        }
      }
    }
    free(sel);
  }
  free(line);
  gmark_tree_document_free(g_doc);
  gmark_tree_document_free(g_doc2);
  return 0;
}
