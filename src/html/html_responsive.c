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
 * @file html_responsive.c
 * @brief Whether a document opts in to being sized by what is in it (CSS Sizing 4, "Responsively-sized iframes"; the HTML
 * Standard's `responsive-embedded-sizing` metadata name; CSP 3's ancestor source lists).
 */

#include <string.h>

#include <ghoti.io/markup/html.h>

/* A part of a URL or of a source expression: not terminated. */
typedef struct Part {
  const char * at;
  size_t length;
} Part;

/* An origin, or a host source: its scheme, host and port. An absent part has a zero length. */
typedef struct Origin {
  Part scheme, host, port;
} Origin;

static bool is_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
}

static char lower(char c) {
  return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool same(Part a, Part b) {
  if (a.length != b.length) {
    return false;
  }
  for (size_t i = 0; i < a.length; i++) {
    if (lower(a.at[i]) != lower(b.at[i])) {
      return false;
    }
  }
  return true;
}

static bool is(Part a, const char * word) {
  const Part w = {word, strlen(word)};
  return same(a, w);
}

/* `host[:port]`: the port is what follows the last colon that is not inside an address's brackets. */
static void split_authority(Part authority, Origin * out) {
  size_t end = authority.length;
  out->host = authority;
  out->port.at = authority.at + end;
  out->port.length = 0;
  while (end && authority.at[end - 1] != ':' && authority.at[end - 1] != ']') {
    end--;
  }
  if (end && authority.at[end - 1] == ':') {
    out->host.length = end - 1;
    out->port.at = authority.at + end;
    out->port.length = authority.length - end;
  }
}

/* The ASCII serialization of a tuple origin; false for an opaque one ("null"), which has no URL. */
static bool parse_origin(const char * text, Origin * out) {
  const char * colon = text ? strstr(text, "://") : NULL;
  Part authority;
  if (!colon || colon == text) {
    return false;
  }
  out->scheme.at = text;
  out->scheme.length = (size_t)(colon - text);
  authority.at = colon + 3;
  authority.length = strlen(authority.at);
  split_authority(authority, out);
  return out->host.length != 0;
}

/* The default port of a scheme (URL Standard, "special scheme"); NULL for none. */
static const char * default_port(Part scheme) {
  return is(scheme, "http") || is(scheme, "ws") ? "80" : is(scheme, "https") || is(scheme, "wss") ? "443" : is(scheme, "ftp") ? "21" : NULL;
}

/* CSP 3, "scheme-part matching": an insecure scheme in the list matches its secure one. */
static bool scheme_matches(Part expression, Part url) {
  return same(expression, url) || (is(expression, "http") && is(url, "https")) || (is(expression, "ws") && (is(url, "wss") || is(url, "http") || is(url, "https"))) ||
      (is(expression, "wss") && is(url, "https"));
}

/* A URL's port as a number's digits: the scheme's default where the serialization has none. */
static Part effective_port(const Origin * url) {
  const char * port = url->port.length ? NULL : default_port(url->scheme);
  Part out = url->port;
  if (port) {
    out.at = port;
    out.length = strlen(port);
  }
  return out;
}

static bool host_matches(Part expression, Part host) {
  if (is(expression, "*")) {
    return true;
  }
  if (expression.length > 2 && expression.at[0] == '*' && expression.at[1] == '.') {
    const Part suffix = {expression.at + 1, expression.length - 1};
    const Part end = {host.at + (host.length > suffix.length ? host.length - suffix.length : 0), suffix.length};
    return host.length > suffix.length && same(suffix, end);
  }
  return same(expression, host);
}

/* CSP 3, "Does url match expression in origin?", for a URL that is an origin's serialization (its path is "/"). */
static bool source_matches(Part expression, const Origin * url, const Origin * self) {
  Origin source;
  Part authority = expression;
  size_t i;
  if (is(expression, "*")) {
    return is(url->scheme, "http") || is(url->scheme, "https") || (self && same(url->scheme, self->scheme));
  }
  if (is(expression, "'self'")) {
    if (!self || !same(self->host, url->host)) {
      return false;
    }
    if (same(self->scheme, url->scheme)) {
      return same(effective_port(self), effective_port(url));
    }
    /* The secure upgrade, on default ports. */
    return scheme_matches(self->scheme, url->scheme) && !self->port.length && !url->port.length;
  }
  if (expression.length && expression.at[0] == '\'') {
    return false; /* 'none', and keywords an ancestor source list has not */
  }
  if (expression.length && expression.at[expression.length - 1] == ':') { /* scheme-source */
    const Part scheme = {expression.at, expression.length - 1};
    return scheme_matches(scheme, url->scheme);
  }
  memset(&source, 0, sizeof source);
  for (i = 0; i + 3 <= expression.length; i++) {
    if (memcmp(expression.at + i, "://", 3) == 0) {
      source.scheme.at = expression.at;
      source.scheme.length = i;
      authority.at += i + 3;
      authority.length -= i + 3;
      break;
    }
  }
  for (i = 0; i < authority.length; i++) {
    if (authority.at[i] == '/') {
      if (i + 1 != authority.length) {
        return false; /* a path other than "/" */
      }
      authority.length = i;
      break;
    }
  }
  split_authority(authority, &source);
  if (source.scheme.length ? !scheme_matches(source.scheme, url->scheme) : !self || !scheme_matches(self->scheme, url->scheme)) {
    return false;
  }
  if (!source.host.length || !host_matches(source.host, url->host)) {
    return false;
  }
  if (!source.port.length) {
    return !url->port.length || (default_port(url->scheme) && is(url->port, default_port(url->scheme)));
  }
  return is(source.port, "*") || same(source.port, effective_port(url)) || (is(source.port, "80") && is(effective_port(url), "443"));
}

/* Whether one `meta` element's content opts in for an embedder of origin `container`. */
static bool content_allows(const char * content, size_t length, const Origin * container, const Origin * self) {
  static const char prefix[] = "allow-origins=";
  size_t at = sizeof prefix - 1;
  if (length < at || memcmp(content, prefix, at) != 0) {
    return false;
  }
  while (at < length) {
    Part token;
    while (at < length && is_space(content[at])) {
      at++;
    }
    token.at = content + at;
    while (at < length && !is_space(content[at])) {
      at++;
    }
    token.length = (size_t)(content + at - token.at);
    if (token.length && source_matches(token, container, self)) {
      return true;
    }
  }
  return false;
}

bool gmark_html_responsive_embedded_sizing(const GMARK_Tree_Document * document, const char * container_origin, const char * document_origin) {
  Origin container, self;
  GMARK_Tree_Node * root;
  bool has_self;
  if (!document || !parse_origin(container_origin, &container)) {
    return false;
  }
  has_self = parse_origin(document_origin, &self);
  root = gmark_tree_document_root(document);
  /* In tree order, up to the `body`: what the parser meets before it opens it, and it puts a `meta` met after the head in the head. */
  for (GMARK_Tree_Node * n = root; n; n = gmark_tree_node_next_in_order(root, n, false)) {
    GMARK_Tree_Attribute name, content;
    if (gmark_tree_element_is(n, GMARK_TREE_NS_HTML, "body")) {
      break;
    }
    if (gmark_tree_element_is(n, GMARK_TREE_NS_HTML, "meta") && gmark_tree_element_get_attribute(n, NULL, "name", &name)) {
      const Part value = {name.value, name.value_length};
      if (is(value, "responsive-embedded-sizing") && gmark_tree_element_get_attribute(n, NULL, "content", &content) &&
          content_allows(content.value, content.value_length, &container, has_self ? &self : NULL)) {
        return true;
      }
    }
  }
  return false;
}
