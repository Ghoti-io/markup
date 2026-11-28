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
 * @file
 *
 * This library's side of the CSSOM differential (tools/oracle/css_cssom_diff.py): the sequences of operations of tools/oracle/css_cssom_gen.py, run on a document of its own.
 *
 *   css-cssom-ours      documents on standard input, one JSON answer a line on standard output
 *
 * Input: a line `D` starts a document, then one tab-separated line for each operation (a field escapes backslash, line feed and tab as \\, \n, \t):
 *   S css | C | U n | I path index text | D path index | A path text | X path select | F path select      (the rule operations of css_ruleops_ours.cpp)
 *   R text                       replaceSync(text) on the current sheet
 *   T path text                  rule.selectorText = text            K path text   rule.keyText = text
 *   N path text                  rule.name = text                    E path attr text   rule[attr] = text
 *   P path prop value prio       rule.style.setProperty()            Q path prop   rule.style.removeProperty(), answering the old value
 *   Y path text                  rule.style.cssText = text           Z path text   rule.cssText = text (which does nothing)
 *   M target text                media.mediaText = text              MA target text  appendMedium         MD target text  deleteMedium   (target: a rule's path, "" the sheet)
 *   W path map name values       rule[map].set(name, values), values a comma list of integers
 *   V path attr                  String(rule[attr])                  VS path prop  style.getPropertyValue   VL path  style.length   VP path prop  style.getPropertyPriority
 *   D2                           a second document on the same registry (an iframe of the page, 640 by 400; the first is 1280 by 800); an op whose first argument is @2 runs in it
 *                                (S @2 css, MM @2 text, AD @2 list, ...). The sheets of both are numbered together, in the order they were made; the current sheet is a document's own.
 *   DIS 0|1                      sheet.disabled = ...                AD list   document.adoptedStyleSheets = [the sheets at these creation indexes]
 *   RA text                      sheet.replace(text), awaited: the two synchronous halves of it
 *   SH                           a shadow root on a new element of the document, which becomes the document's current one      ADS list   shadowRoot.adoptedStyleSheets = [...]
 *   MM text                      matchMedia(text): "media|matches"
 *   H css body                   a document: <style>css</style> and the body markup inside an element with display: none (so that a resolved value is the computed one); its sheet is the
 *                                current one. GC selector property  getComputedStyle(document.querySelector(selector)).getPropertyValue(property)
 * Output: {"r": [one answer for each operation], "t": [{"r": [cssText of each rule], "m": mediaText, "d": disabled} for each sheet made]}. An answer is "ok", the name of an exception, a
 * string, or null (`\x01null` inside). What a JavaScript caller gets for a member the object does not have (a TypeError on a call, `undefined` on a read, nothing on a write) is given
 * here as the language gives it.
 */

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

const char * const kNull = "\x01null";

std::string unesc(const std::string & s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '\\' && i + 1 < s.size()) {
      i++;
      out += s[i] == 'n' ? '\n' : s[i] == 't' ? '\t' : s[i];
    }
    else {
      out += s[i];
    }
  }
  return out;
}

std::vector<std::string> split(const std::string & line) {
  std::vector<std::string> f;
  size_t at = 0;
  for (;;) {
    const size_t tab = line.find('\t', at);
    f.push_back(unesc(line.substr(at, tab == std::string::npos ? std::string::npos : tab - at)));
    if (tab == std::string::npos) {
      break;
    }
    at = tab + 1;
  }
  return f;
}

std::string json(const std::string & s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    switch (c) {
    case '"': out += "\\\""; break;
    case '\\': out += "\\\\"; break;
    case '\n': out += "\\n"; break;
    case '\t': out += "\\t"; break;
    case '\r': out += "\\r"; break;
    default:
      if (c < 0x20) {
        char b[8];
        snprintf(b, sizeof b, "\\u%04x", c);
        out += b;
      }
      else {
        out += static_cast<char>(c);
      }
    }
  }
  return out + "\"";
}

std::string name(GMARK_CSS_Status st) {
  if (st == GMARK_CSS_OK) {
    return "ok";
  }
  const char * n = gmark_cssom_exception_name(st);
  return n ? n : std::string("status ") + gmark_css_status_string(st);
}

std::string css_text(GMARK_CSSOM_Rule * r) {
  char * out = nullptr;
  size_t n = 0;
  if (gmark_cssom_rule_css_text(r, &out, &n) != GMARK_CSS_OK) {
    return "<error>";
  }
  std::string s(out, n);
  gmark_cssom_buffer_free(nullptr, out);
  return s;
}

struct Target {
  GMARK_CSSOM_Sheet * sheet = nullptr;
  GMARK_CSSOM_Rule * rule = nullptr;
  bool ok = false;
};

/// The object at a path of the current sheet: "" is the sheet; "0.1" the second rule of the first. A rule with no `cssRules` makes the path a TypeError, as in script.
Target find(GMARK_CSSOM_Sheet * sheet, const std::string & path) {
  Target t;
  if (!sheet) {
    return t;
  }
  if (path.empty()) {
    t.sheet = sheet;
    t.ok = true;
    return t;
  }
  const GMARK_CSSOM_Rule_List * list = nullptr;
  if (gmark_cssom_sheet_rules(sheet, &list) != GMARK_CSS_OK) {
    return t;
  }
  size_t at = 0;
  GMARK_CSSOM_Rule * cur = nullptr;
  while (at <= path.size()) {
    const size_t dot = path.find('.', at);
    const size_t index = std::strtoul(path.substr(at, dot == std::string::npos ? std::string::npos : dot - at).c_str(), nullptr, 10);
    if (!list) {
      gmark_cssom_rule_release(cur);
      return t;
    }
    GMARK_CSSOM_Rule * next = gmark_cssom_rule_list_at(list, index);
    gmark_cssom_rule_release(cur);
    cur = next;
    if (!cur) {
      return t;
    }
    list = gmark_cssom_rule_css_rules(cur);
    if (dot == std::string::npos) {
      break;
    }
    at = dot + 1;
  }
  t.rule = cur;
  t.ok = cur != nullptr;
  return t;
}


std::string take(GMARK_CSSOM_Document * doc, char * buf, size_t n) {
  std::string s(buf ? buf : "", n);
  gmark_cssom_buffer_free(gmark_cssom_document_allocator(doc), buf);
  return s;
}

/// A style handle of the rule, or NULL when the rule has none (a TypeError in script).
GMARK_CSSOM_Decl * style_of(GMARK_CSSOM_Rule * rule) {
  // the library gives every typed rule a declaration view of its descriptors; the interfaces of the browsers have `style` on these kinds only
  switch (gmark_cssom_rule_kind(rule)) {
  case GMARK_CSSOM_RULE_STYLE:
  case GMARK_CSSOM_RULE_PAGE:
  case GMARK_CSSOM_RULE_PAGE_MARGIN:
  case GMARK_CSSOM_RULE_FONT_FACE:
  case GMARK_CSSOM_RULE_KEYFRAME:
  case GMARK_CSSOM_RULE_NESTED_DECLARATIONS:
  case GMARK_CSSOM_RULE_POSITION_TRY:
    break;
  default:
    return nullptr;
  }
  GMARK_CSSOM_Decl * d = nullptr;
  return gmark_cssom_rule_style(rule, &d) == GMARK_CSS_OK ? d : nullptr;
}

GMARK_CSSOM_Media_List * media_of(const Target & t) {
  GMARK_CSSOM_Media_List * m = nullptr;
  const GMARK_CSS_Status st = t.rule ? gmark_cssom_rule_media(t.rule, &m) : gmark_cssom_sheet_media(t.sheet, &m);
  return st == GMARK_CSS_OK ? m : nullptr;
}

struct World {
  GMARK_CSSOM_Document * doc = nullptr;
  GMARK_CSS_Conditions * conditions = nullptr;
  std::vector<GMARK_CSSOM_Sheet *> sheets;
  World * shared = nullptr;   ///< The second document of a document that has one: its sheets are numbered in the first one's list, in the order they were made.
  std::vector<GMARK_CSSOM_Sheet *> & list() {
    return shared ? shared->sheets : sheets;
  }
  GMARK_CSSOM_Sheet * current = nullptr;
  GMARK_CSSOM_Scope * shadow = nullptr;   ///< The current shadow root (SH).
  /* a Markup document, for the ops H and GC */
  GMARK_Tree_Document * markup = nullptr;
  GMARK_CSS_Markup_Adapter * adapter = nullptr;
  GMARK_CSS_Selector_Match_Options match_options{};
  GMARK_CSSOM_Markup_Binding * binding = nullptr;
};

bool open_world(World & w, GMARK_CSS_Registry * registry, const std::string * html = nullptr, double width = 1280, double height = 800) {
  GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(nullptr);
  env.viewport.width = width;
  env.viewport.height = height;
  env.device.width = 1280;
  env.device.height = 800;
  GMARK_CSS_Conditions_Options o = gmark_css_conditions_options_default();
  o.media = &env;
  if (gmark_css_conditions_new(registry, &o, &w.conditions) != GMARK_CSS_OK) {
    return false;
  }
  GMARK_CSSOM_Config c = gmark_cssom_config_default();
  c.registry = registry;
  c.conditions = w.conditions;
  if (html) {
    GMARK_HTML_Result hr;
    std::memset(&hr, 0, sizeof hr);
    if (gmark_html_parse(html->data(), html->size(), nullptr, &w.markup, &hr) != GMARK_HTML_OK || gmark_css_markup_adapter_new(w.markup, nullptr, &w.adapter) != GMARK_CSS_OK) {
      return false;
    }
    gmark_html_result_free(&hr);
    w.match_options = gmark_css_markup_match_options(w.adapter);
    c.element_interface = gmark_css_markup_interface(w.adapter);
    c.match_options = &w.match_options;
    c.tree_version = &gmark_cssom_markup_tree_version;
    c.tree_version_user = w.markup;
  }
  if (gmark_cssom_document_new(&c, &w.doc) != GMARK_CSS_OK) {
    return false;
  }
  if (html) {
    GMARK_CSSOM_Markup_Options mo = gmark_cssom_markup_options_default();
    if (gmark_cssom_markup_binding_new(w.doc, gmark_cssom_document_scope(w.doc), w.markup, &mo, &w.binding) != GMARK_CSS_OK || gmark_cssom_markup_sync(w.binding, nullptr) != GMARK_CSS_OK) {
      return false;
    }
    for (size_t i = 0; i < gmark_cssom_scope_sheet_count(gmark_cssom_document_scope(w.doc)); i++) {
      w.sheets.push_back(gmark_cssom_scope_sheet_at(gmark_cssom_document_scope(w.doc), i));
    }
    w.current = w.sheets.empty() ? nullptr : w.sheets[0];
  }
  return true;
}

void close_world(World & w) {
  const bool second = w.shared != nullptr;
  for (GMARK_CSSOM_Sheet * s : w.sheets) {
    gmark_cssom_sheet_release(s);
  }
  (void)second;
  gmark_cssom_markup_binding_free(w.binding);
  gmark_cssom_scope_release(w.shadow);
  w.shadow = nullptr;
  gmark_cssom_document_release(w.doc);
  gmark_css_conditions_free(w.conditions);
  gmark_css_markup_adapter_free(w.adapter);
  gmark_tree_document_free(w.markup);
  w = World();
}

std::string run_op(World & w, const std::vector<std::string> & f, GMARK_CSS_Registry * registry) {
  const std::string & op = f[0];
  if (op == "H") {
    /* the page of a computed-style document: the world is made again over it */
    close_world(w);
    const std::string html = "<!DOCTYPE html><html><head><style>" + f[1] + "</style></head><body><div style=\"display:none\">" + f[2] + "</div></body></html>";
    return open_world(w, registry, &html) ? "ok" : "error";
  }
  if (op == "GC") {
    if (!w.markup) {
      return "TypeError";
    }
    GMARK_Tree_Node ** nodes = nullptr;
    size_t n = 0;
    if (gmark_tree_query_selector_all(gmark_tree_document_root(w.markup), f[1].data(), f[1].size(), nullptr, &nodes, &n, nullptr) != GMARK_TREE_OK || n == 0) {
      gmark_tree_query_free(nullptr, nodes);
      return "TypeError";
    }
    const void * handle = gmark_css_markup_handle(nodes[0]);
    gmark_tree_query_free(nullptr, nodes);
    GMARK_CSSOM_Decl * d = nullptr;
    if (gmark_cssom_computed_style(w.doc, handle, nullptr, 0, &d) != GMARK_CSS_OK) {
      return "error";
    }
    char * v = nullptr;
    size_t len = 0;
    const std::string got = gmark_cssom_decl_get_property_value(d, f[2].data(), f[2].size(), &v, &len) == GMARK_CSS_OK ? take(w.doc, v, len) : "error";
    gmark_cssom_decl_release(d);
    return got;
  }
  GMARK_CSSOM_Outcome o;
  std::memset(&o, 0, sizeof o);
  if (op == "S" || op == "C") {
    GMARK_CSSOM_Sheet * s = nullptr;
    if (op == "S") {
      gmark_cssom_sheet_new_parsed(w.doc, f[1].data(), f[1].size(), nullptr, &s);
    }
    else {
      gmark_cssom_sheet_new_constructed(w.doc, nullptr, &s);
    }
    w.list().push_back(s);
    w.current = s;
    return "ok";
  }
  if (op == "U") {
    const size_t n = std::strtoul(f[1].c_str(), nullptr, 10);
    if (n < w.list().size()) {
      w.current = w.list()[n];
    }
    return "ok";
  }
  if (op == "R") {
    return w.current ? name(gmark_cssom_sheet_replace_sync(w.current, f[1].data(), f[1].size(), &o)) : "TypeError";
  }
  if (op == "DIS") {
    return w.current ? name(gmark_cssom_sheet_set_disabled(w.current, f[1] == "1", &o)) : "TypeError";
  }
  if (op == "RA") {
    if (!w.current) {
      return "TypeError";
    }
    const GMARK_CSS_Status begun = gmark_cssom_sheet_replace_begin(w.current);
    return begun != GMARK_CSS_OK ? name(begun) : name(gmark_cssom_sheet_replace_complete(w.current, f[1].data(), f[1].size(), &o));
  }
  if (op == "SH") {
    static char hosts[64];
    static size_t made = 0;
    GMARK_CSSOM_Scope_Options so = gmark_cssom_scope_options_default();
    so.handle = &hosts[made++ % sizeof hosts];   // a handle is a name for the tree, never read
    so.shadow = true;
    GMARK_CSSOM_Scope * scope = nullptr;
    const GMARK_CSS_Status st = gmark_cssom_scope_new(w.doc, &so, &scope);
    if (st == GMARK_CSS_OK) {
      gmark_cssom_scope_release(w.shadow);
      w.shadow = scope;
    }
    return name(st);
  }
  if (op == "AD" || op == "ADS") {
    if (op == "ADS" && !w.shadow) {
      return "TypeError";
    }
    std::vector<GMARK_CSSOM_Sheet *> list;
    size_t at = 0;
    while (at < f[1].size()) {
      const size_t comma = f[1].find(',', at);
      const size_t i = std::strtoul(f[1].substr(at, comma == std::string::npos ? std::string::npos : comma - at).c_str(), nullptr, 10);
      if (i < w.list().size()) {
        list.push_back(w.list()[i]);
      }
      if (comma == std::string::npos) {
        break;
      }
      at = comma + 1;
    }
    return name(gmark_cssom_scope_adopted_set(op == "AD" ? gmark_cssom_document_scope(w.doc) : w.shadow, list.data(), list.size(), &o));
  }
  if (op == "MM") {
    GMARK_CSSOM_Media_Query_List * l = nullptr;
    if (gmark_cssom_match_media(w.doc, f[1].data(), f[1].size(), &l) != GMARK_CSS_OK) {
      return "error";
    }
    char * m = nullptr;
    size_t n = 0;
    gmark_cssom_media_query_list_media(l, &m, &n);
    bool matches = false;
    gmark_cssom_media_query_list_matches(l, &matches);
    const std::string s = take(w.doc, m, n) + "|" + (matches ? "true" : "false");
    gmark_cssom_media_query_list_release(l);
    return s;
  }
  Target t = find(w.current, f[1]);
  if (!t.ok) {
    return "TypeError";
  }
  std::string answer = "ok";
  if (op == "I") {
    const size_t index = f[2] == "-" ? 0 : std::strtoul(f[2].c_str(), nullptr, 10);
    if (t.rule) {
      const GMARK_CSS_Status st = gmark_cssom_rule_insert_rule(t.rule, f[3].data(), f[3].size(), index, nullptr, &o);
      answer = st == GMARK_CSS_E_UNSUPPORTED ? "TypeError" : name(st);
    }
    else {
      answer = name(gmark_cssom_sheet_insert_rule(t.sheet, f[3].data(), f[3].size(), index, nullptr, &o));
    }
  }
  else if (op == "D" || op == "X") {
    const bool keyframes = t.rule && gmark_cssom_rule_kind(t.rule) == GMARK_CSSOM_RULE_KEYFRAMES;
    if (keyframes) {
      answer = name(gmark_cssom_keyframes_delete_rule(t.rule, f[2].data(), f[2].size(), &o));
    }
    else {
      const size_t index = op == "D" ? std::strtoul(f[2].c_str(), nullptr, 10) : 0;
      const GMARK_CSS_Status st = t.rule ? gmark_cssom_rule_delete_rule(t.rule, index, &o) : gmark_cssom_sheet_delete_rule(t.sheet, index, &o);
      answer = st == GMARK_CSS_E_UNSUPPORTED ? "TypeError" : name(st);
    }
  }
  else if (op == "A") {
    answer = t.rule && gmark_cssom_rule_kind(t.rule) == GMARK_CSSOM_RULE_KEYFRAMES ? name(gmark_cssom_keyframes_append_rule(t.rule, f[2].data(), f[2].size(), nullptr, &o)) : "TypeError";
  }
  else if (op == "F") {
    if (!t.rule || gmark_cssom_rule_kind(t.rule) != GMARK_CSSOM_RULE_KEYFRAMES) {
      answer = "TypeError";
    }
    else {
      GMARK_CSSOM_Rule * found = nullptr;
      gmark_cssom_keyframes_find_rule(t.rule, f[2].data(), f[2].size(), &found);
      answer = found ? css_text(found) : kNull;
      gmark_cssom_rule_release(found);
    }
  }
  else if (op == "T") {
    if (t.rule) {
      const GMARK_CSS_Status st = gmark_cssom_rule_set_selector_text(t.rule, f[2].data(), f[2].size(), &o);
      answer = st == GMARK_CSS_E_UNSUPPORTED ? "ok" : name(st);
    }
  }
  else if (op == "K") {
    if (t.rule) {
      const GMARK_CSS_Status st = gmark_cssom_rule_set_key_text(t.rule, f[2].data(), f[2].size(), &o);
      answer = st == GMARK_CSS_E_UNSUPPORTED ? "ok" : name(st);
    }
  }
  else if (op == "N" || op == "E") {
    if (t.rule) {
      const std::string attr = op == "N" ? "name" : f[2];
      const std::string & value = op == "N" ? f[2] : f[3];
      const GMARK_CSS_Status st = gmark_cssom_rule_set_attribute(t.rule, attr.data(), attr.size(), value.data(), value.size(), &o);
      answer = st == GMARK_CSS_E_UNSUPPORTED ? "ok" : name(st);
    }
  }
  else if (op == "Z") {
    answer = "ok";   /* CSSRule.cssText: "On setting, the cssText attribute must do nothing." */
  }
  else if (op == "P" || op == "Q" || op == "Y" || op == "VS" || op == "VL" || op == "VP") {
    GMARK_CSSOM_Decl * d = t.rule ? style_of(t.rule) : nullptr;
    if (!d) {
      answer = "TypeError";
    }
    else {
      if (op == "P") {
        answer = name(gmark_cssom_decl_set_property(d, f[2].data(), f[2].size(), f[3].data(), f[3].size(), f[4].data(), f[4].size(), &o));
      }
      else if (op == "Q") {
        char * old = nullptr;
        size_t n = 0;
        const GMARK_CSS_Status st = gmark_cssom_decl_remove_property(d, f[2].data(), f[2].size(), &old, &n, &o);
        answer = st == GMARK_CSS_OK ? take(w.doc, old, n) : name(st);
      }
      else if (op == "Y") {
        answer = name(gmark_cssom_decl_set_css_text(d, f[2].data(), f[2].size(), &o));
      }
      else if (op == "VS") {
        char * v = nullptr;
        size_t n = 0;
        answer = gmark_cssom_decl_get_property_value(d, f[2].data(), f[2].size(), &v, &n) == GMARK_CSS_OK ? take(w.doc, v, n) : "error";
      }
      else if (op == "VP") {
        const char * p = "";
        gmark_cssom_decl_get_property_priority(d, f[2].data(), f[2].size(), &p);
        answer = p;
      }
      else {
        size_t n = 0;
        gmark_cssom_decl_length(d, &n);
        answer = std::to_string(n);
      }
      gmark_cssom_decl_release(d);
    }
  }
  else if (op == "M" || op == "MA" || op == "MD") {
    GMARK_CSSOM_Media_List * m = media_of(t);
    if (!m) {
      answer = "TypeError";
    }
    else {
      answer = name(op == "M" ? gmark_cssom_media_set_text(m, f[2].data(), f[2].size(), &o)
                              : op == "MA" ? gmark_cssom_media_append(m, f[2].data(), f[2].size(), &o) : gmark_cssom_media_delete(m, f[2].data(), f[2].size(), &o));
      gmark_cssom_media_release(m);
    }
  }
  else if (op == "W") {
    GMARK_CSS_Feature_Type type;
    if (!t.rule || !gmark_cssom_feature_map_type(f[2].data(), f[2].size(), &type) || gmark_cssom_rule_kind(t.rule) != GMARK_CSSOM_RULE_FONT_FEATURE_VALUES) {
      answer = "TypeError";
    }
    else {
      std::vector<uint32_t> v;
      size_t at = 0;
      while (at <= f[4].size() && !f[4].empty()) {
        const size_t comma = f[4].find(',', at);
        v.push_back(static_cast<uint32_t>(std::strtoul(f[4].substr(at, comma == std::string::npos ? std::string::npos : comma - at).c_str(), nullptr, 10)));
        if (comma == std::string::npos) {
          break;
        }
        at = comma + 1;
      }
      answer = name(gmark_cssom_feature_map_set(t.rule, type, f[3].data(), f[3].size(), v.data(), v.size(), &o));
    }
  }
  else if (op == "V") {
    if (!t.rule) {
      /* a style sheet: type, href, title */
      char * out = nullptr;
      size_t n = 0;
      if (f[2] == "type") {
        answer = gmark_cssom_sheet_type(t.sheet);
      }
      else if ((f[2] == "href" && gmark_cssom_sheet_href(t.sheet, &out, &n) == GMARK_CSS_OK) || (f[2] == "title" && gmark_cssom_sheet_title(t.sheet, &out, &n) == GMARK_CSS_OK)) {
        answer = out ? take(w.doc, out, n) : kNull;
      }
      else {
        answer = "undefined";
      }
    }
    else if (f[2] == "cssText") {
      answer = css_text(t.rule);
    }
    else if (f[2] == "type") {
      answer = std::to_string(gmark_cssom_rule_type(t.rule));
    }
    else {
      char * out = nullptr;
      size_t n = 0;
      bool is_null = false;
      GMARK_CSS_Status st = GMARK_CSS_E_UNSUPPORTED;
      if (f[2] == "selectorText") {
        st = gmark_cssom_rule_selector_text(t.rule, &out, &n);
      }
      else if (f[2] == "keyText") {
        st = gmark_cssom_rule_key_text(t.rule, &out, &n);
      }
      else {
        st = gmark_cssom_rule_get_attribute(t.rule, f[2].data(), f[2].size(), &out, &n, &is_null);
      }
      answer = st != GMARK_CSS_OK ? "undefined" : is_null ? kNull : take(w.doc, out, n);
    }
  }
  else {
    answer = "?";
  }
  gmark_cssom_rule_release(t.rule);
  return answer;
}

std::string state(World & w) {
  std::string out = "[";
  for (size_t i = 0; i < w.sheets.size(); i++) {
    GMARK_CSSOM_Sheet * s = w.sheets[i];
    out += i ? ",{\"r\":[" : "{\"r\":[";
    const GMARK_CSSOM_Rule_List * list = nullptr;
    bool first = true;
    if (gmark_cssom_sheet_rules(s, &list) == GMARK_CSS_OK) {
      for (GMARK_CSSOM_Rule * r = gmark_cssom_rule_list_first(list); r;) {
        out += (first ? "" : ",") + json(css_text(r));
        first = false;
        GMARK_CSSOM_Rule * next = gmark_cssom_rule_list_next(list, r);
        gmark_cssom_rule_release(r);
        r = next;
      }
    }
    GMARK_CSSOM_Media_List * m = nullptr;
    std::string mt;
    if (gmark_cssom_sheet_media(s, &m) == GMARK_CSS_OK) {
      char * b = nullptr;
      size_t n = 0;
      if (gmark_cssom_media_text(m, &b, &n) == GMARK_CSS_OK) {
        mt = take(w.doc, b, n);
      }
      gmark_cssom_media_release(m);
    }
    out += "],\"m\":" + json(mt) + ",\"d\":" + (gmark_cssom_sheet_disabled(s) ? "true" : "false") + "}";
  }
  return out + "]";
}

}  // namespace

int main() {
  GMARK_CSS_Registry * registry = nullptr;
  if (gmark_css_registry_new(nullptr, &registry) != GMARK_CSS_OK) {
    return 2;
  }
  std::string line;
  bool in_doc = false;
  World w;
  World second;   // the second document of a document that has one (the op D2): the same registry, its own conditions
  bool has_second = false;
  std::vector<std::string> answers;
  auto finish = [&]() {
    if (!in_doc) {
      return;
    }
    std::string out = "{\"r\":[";
    for (size_t i = 0; i < answers.size(); i++) {
      out += (i ? "," : "") + (answers[i] == kNull ? std::string("null") : json(answers[i]));
    }
    out += "],\"t\":" + state(w) + "}";
    puts(out.c_str());
    close_world(w);
    if (has_second) {
      close_world(second);
      has_second = false;
    }
    answers.clear();
  };
  while (std::getline(std::cin, line)) {
    if (line == "D") {
      finish();
      in_doc = true;
      if (!open_world(w, registry)) {
        return 2;
      }
      continue;
    }
    if (line.empty() || !in_doc) {
      continue;
    }
    std::vector<std::string> f = split(line);
    while (f.size() < 6) {
      f.push_back("");
    }
    if (f[0] == "D2") {
      if (!has_second) {
        /* an iframe of the page: 640 by 400 where the page is 1280 by 800, and the same screen */
        second.shared = &w;
        if (!open_world(second, registry, nullptr, 640, 400)) {
          return 2;
        }
        has_second = true;
      }
      answers.push_back("ok");
      continue;
    }
    if (f[1] == "@2") {
      f.erase(f.begin() + 1);
      f.push_back("");
      if (!has_second) {
        answers.push_back("TypeError");
        continue;
      }
      answers.push_back(run_op(second, f, registry));
      continue;
    }
    answers.push_back(run_op(w, f, registry));
  }
  finish();
  gmark_css_registry_free(registry);
  return 0;
}
