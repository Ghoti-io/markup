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
 * libFuzzer harness for the computed-value layer (src/css/css_compute*.c, css_shorthand*.c, css_block.c, css_grid_text.c, css_logical.c).
 *
 * The input is four option bytes, then text:
 *
 *   o0  bits 0-1 the mode: 0 a shorthand of the pin, by index (o1, o2), with the text as its value; 1 a block of declarations
 *       (`name: value` separated by `;`) written as cssText and read back; 2 a parent block and a child block (the text, the two
 *       separated by a line `---`) computed; 3 a block computed on its own, as a root;
 *       bit 2 the child is `!important` (a block never decides, but the flag must not matter), bit 3 the environment is the
 *       default (otherwise a small viewport and a different `medium`);
 *   o3  the allocation to fail (0 for none), counted over the one call.
 *
 * The properties:
 *
 *   a status is OK, E_UNSUPPORTED (a callback or a property that has no computed value, the result naming it), E_INVALID (a `revert`
 *   or a value still pending, which the cascade must resolve) or a limit, never E_INTERNAL; **an allocation that fails is E_OOM**, with
 *   nothing returned and nothing leaked or freed that the allocator did not make;
 *   a shorthand's expansion is OK or E_UNSUPPORTED and, when OK, the block written as cssText and read into a new block holds
 *   the same longhands (the same texts, one by one) and writes the same cssText again (the fixed point);
 *   a style computed twice from the same inputs dumps the same text and hashes the same;
 *   **a computed value is a fixed point**: the longhands of a style, written as declarations of the same element with the same parent, compute to the
 *   same style (a computed value is absolute, or kept as it is; computing it again changes nothing).
 *
 * Seeds: tests/fuzz/corpus/css-compute, made by tools/css/make-fuzz-compute-seeds.py.
 * Build with: make fuzz-css-compute      Run: make fuzz-run-css-compute
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "fuzz_pending_text.h"
#include <ghoti.io/markup/css.h>

#include "../tree_test_support.h"

namespace css_cfuzz {

/// How many inputs reached the fixed-point comparison (a computed style, written as declarations, computed again, compared). A replay that compares none checks nothing.
inline size_t g_fixed_compared = 0;

[[noreturn]] void fail(const char * what, const std::string & detail, const std::string & input) {
  std::fprintf(stderr, "%s: %s\n", "fuzz_css_compute", what);
  for (unsigned char c : detail) {
    if ((c >= 0x20 && c < 0x7f) || c == '\n') {
      std::fputc(c, stderr);
    }
    else {
      std::fprintf(stderr, "\\x%02x", c);
    }
  }
  std::fprintf(stderr, "\ninput (%zu bytes): ", input.size());
  for (unsigned char c : input) {
    if (c >= 0x20 && c < 0x7f && c != '\\') {
      std::fputc(c, stderr);
    }
    else {
      std::fprintf(stderr, "\\x%02x", c);
    }
  }
  std::fputc('\n', stderr);
  std::fflush(stderr);
  std::abort();
}

bool allowed_status(GMARK_CSS_Status s) {
  switch (s) {
  case GMARK_CSS_OK:
  case GMARK_CSS_E_OOM:
  case GMARK_CSS_E_UNSUPPORTED:
  case GMARK_CSS_E_INVALID:
  case GMARK_CSS_E_LIMIT_WORK:
  case GMARK_CSS_E_LIMIT_OUTPUT:
  case GMARK_CSS_E_LIMIT_DEPTH:
  case GMARK_CSS_E_LIMIT_MATH_NODES:
  case GMARK_CSS_E_LIMIT_COLOR_NESTING:
  case GMARK_CSS_E_LIMIT_STOPS:
  case GMARK_CSS_E_LIMIT_FUNCTION_NODES:
  case GMARK_CSS_E_LIMIT_TOKENS:
  case GMARK_CSS_E_LIMIT_INPUT:
  case GMARK_CSS_E_LIMIT_DECLARATIONS:
  case GMARK_CSS_E_LIMIT_LIST:
  case GMARK_CSS_E_LIMIT_ELEMENTS:
    return true;
  default:
    return false;
  }
}

const GMARK_CSS_Registry * registry() {
  static GMARK_CSS_Registry * r = [] {
    GMARK_CSS_Registry * made = nullptr;
    if (gmark_css_registry_new(nullptr, &made) != GMARK_CSS_OK || gmark_css_registry_prepare(made) != GMARK_CSS_OK) {
      fail("the registry could not be made", "", "");
    }
    return made;
  }();
  return r;
}

/// A block built from `name: value` declarations separated by `;` or line feeds, with the allocator given. The count of declarations that were
/// valid is in `*added`. A status other than OK, a rejected declaration or an unsupported shorthand is returned and the block is the declarations before it.
/// `newline_ends`: a newline ends a declaration as a semicolon does (the generated input is written that way). The cssText of a block is read with semicolons only: it may
/// hold a newline inside a value (a `\` delimiter is written with one after it, so that it is not read as an escape), and a split there read it back as another block.
/// The name an identifier spells (CSS Syntax, "consume an escaped code point"): `\9 b` is a tab and `b`, `\>` is `>`. The cssText of a block writes a custom name as an identifier, so reading it
/// back is reading the name as one.
std::string unescape_identifier(const std::string & s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] != '\\' || i + 1 >= s.size()) {
      out += s[i];
      continue;
    }
    i++;
    size_t hex = 0;
    unsigned long cp = 0;
    while (hex < 6 && i < s.size() && std::isxdigit(static_cast<unsigned char>(s[i]))) {
      cp = cp * 16 + static_cast<unsigned long>(std::isdigit(static_cast<unsigned char>(s[i])) ? s[i] - '0' : (std::tolower(s[i]) - 'a' + 10));
      i++;
      hex++;
    }
    if (hex == 0) {
      out += s[i];
      continue;
    }
    if (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '\f')) {
      i++;
    }
    i--;
    if (cp == 0 || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) {
      cp = 0xfffd;
    }
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    }
    else if (cp < 0x800) {
      out += static_cast<char>(0xc0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3f));
    }
    else if (cp < 0x10000) {
      out += static_cast<char>(0xe0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
      out += static_cast<char>(0x80 | (cp & 0x3f));
    }
    else {
      out += static_cast<char>(0xf0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3f));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
      out += static_cast<char>(0x80 | (cp & 0x3f));
    }
  }
  return out;
}

/// The first of `set` at or after `from`; with `skip_escaped`, one that a backslash escapes (`\:` in the name of an identifier) is not one.
size_t find_unescaped(const std::string & s, const char * set, size_t from, bool skip_escaped) {
  for (size_t i = from; i < s.size(); i++) {
    if (skip_escaped && s[i] == '\\') {
      i++;
      continue;
    }
    if (std::strchr(set, s[i]) && s[i] != '\0') {
      return i;
    }
  }
  return std::string::npos;
}

GMARK_CSS_Status build(const std::string & text, FaultAllocator * fa, GMARK_CSS_Declaration_Block ** out, const std::string & input, bool newline_ends = true, bool decode_names = false) {
  GMARK_CSS_Declaration_Options o = gmark_css_declaration_options_default();
  o.allocator = fa ? &fa->alloc : nullptr;
  GMARK_CSS_Status st = gmark_css_block_new(registry(), &o, out);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Property_Options po;
  std::memset(&po, 0, sizeof po);
  po.allocator = o.allocator;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = find_unescaped(text, newline_ends ? ";\n" : ";", pos, decode_names);
    if (end == std::string::npos) {
      end = text.size();
    }
    const std::string decl = text.substr(pos, end - pos);
    pos = end + 1;
    const size_t colon = find_unescaped(decl, ":", 0, decode_names);
    if (colon == std::string::npos || (colon > 64 && !decode_names)) {   /* the cap keeps generated input small; a name cssText wrote with escapes is longer than the name it spells */
      continue;
    }
    std::string name = decl.substr(0, colon), value = decl.substr(colon + 1);
    while (!name.empty() && name.front() == ' ') {
      name.erase(name.begin());
    }
    while (!value.empty() && value.front() == ' ') {
      value.erase(value.begin());
    }
    if (name.empty()) {
      continue;
    }
    if (decode_names) {
      name = unescape_identifier(name);
    }
    GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
    GMARK_CSS_Shorthand_Result sr{};
    st = gmark_css_block_add_text(*out, name.data(), name.size(), value.data(), value.size(), false, &po, &outcome, &sr);
    if (st == GMARK_CSS_E_UNSUPPORTED && sr.name[0] == '\0' && !sr.detail) {
      // an unsupported value of a longhand (a grammar the pin lacks): nothing was added
    }
    if (st != GMARK_CSS_OK) {
      if (!allowed_status(st)) {
        fail("a status a declaration must not return", gmark_css_status_string(st), input);
      }
      return st;
    }
  }
  return GMARK_CSS_OK;
}

std::string css_text(const GMARK_CSS_Declaration_Block * b, GMARK_CSS_Status * st, const std::string & input) {
  char * out = nullptr;
  size_t n = 0;
  *st = gmark_css_block_serialize_buffer(b, &out, &n);
  if (*st != GMARK_CSS_OK) {
    if (!allowed_status(*st)) {
      fail("a status cssText must not return", gmark_css_status_string(*st), input);
    }
    return "";
  }
  std::string s(out, n);
  gmark_css_serialize_buffer_free(nullptr, out);
  return s;
}

/// The effective items of a block as `name=value` lines: the longhands, one by one, the last declaration of a property alone (cssText leaves the
/// ones it shadows out, and so does a computation). The lines are in the order of the names: a shorthand is written where its first longhand was, and
/// longhands of different properties do not care where in a block they are (the logical properties that share a slot are the cascade's, and a block of
/// them is checked by the computation).
std::string items_of(const GMARK_CSS_Declaration_Block * b, const std::string & input) {
  std::vector<std::string> lines, names, keys;
  const size_t n = gmark_css_block_count(b);
  // a longhand left pending by a shorthand that holds var() or attr() whose other longhands were declared again holds the text of the shorthand, which is
  // not a value of it: cssText leaves it out (the text is no declaration of this longhand), so it is not compared. The ones of a shorthand that is whole
  // (every one of its longhands still pending from it) are.
  std::map<size_t, size_t> pending_of;
  std::map<unsigned long, size_t> last_of;
  for (size_t i = 0; i < n; i++) {
    GMARK_CSS_Declaration_Item it;
    if (gmark_css_block_item(b, i, &it) && !it.custom_name.length) {
      last_of[(unsigned long)it.property] = i;
    }
  }
  for (size_t i = 0; i < n; i++) {
    GMARK_CSS_Declaration_Item it;
    if (gmark_css_block_item(b, i, &it) && !it.custom_name.length && last_of[(unsigned long)it.property] == i && it.outcome == GMARK_CSS_PROP_RESULT_PENDING &&
        it.shorthand) {
      pending_of[it.declaration]++;
    }
  }
  for (size_t i = 0; i < n; i++) {
    GMARK_CSS_Declaration_Item it;
    if (!gmark_css_block_item(b, i, &it)) {
      fail("an item of a block is missing", "", input);
    }
    GMARK_CSS_Property_Info info;
    if (it.outcome == GMARK_CSS_PROP_RESULT_PENDING && it.shorthand) {
      GMARK_CSS_Property_Info sh;
      if (!gmark_css_registry_property_info(registry(), it.shorthand, &sh) || pending_of[it.declaration] != sh.longhand_count) {
        continue;
      }
      // a legacy shorthand is never written, not even for its longhand that waits for a substitution (Cascade 5): the text is `break-after: ;`, which declares nothing
      if (gmark_css_shorthand_kind(registry(), it.shorthand) == GMARK_CSS_SHORTHAND_PAGE_BREAK) {
        continue;
      }
    }
    std::string name, key;
    if (it.custom_name.length) {
      name.assign(it.custom_name.data, it.custom_name.length);
    }
    else if (gmark_css_registry_property_info(registry(), it.property, &info)) {
      name.assign(info.name, info.name_length);
    }
    if (key.empty()) {
      key = "name:" + name;
    }
    std::string line = name + "=";
    if (it.outcome == GMARK_CSS_PROP_RESULT_WIDE) {
      line += gmark_css_wide_keyword_name(it.wide);
    }
    else if (!it.custom_name.length && it.outcome == GMARK_CSS_PROP_RESULT_VALID) {
      // the value as CSSOM writes it (canonical): `inline flow-root` and `inline-block` are one value
      char * buf = nullptr;
      size_t len = 0;
      if (gmark_css_block_get_property_value(b, it.property, &buf, &len, nullptr) == GMARK_CSS_OK) {
        line.append(buf, len);
        gmark_css_serialize_buffer_free(nullptr, buf);
      }
    }
    else if (it.set && gmark_css_value_set_root(it.set)) {
      char * buf = nullptr;
      size_t len = 0;
      if (gmark_css_serialize_value_buffer(gmark_css_value_set_root(it.set), nullptr, &buf, &len) == GMARK_CSS_OK) {
        line.append(buf, len);
        gmark_css_serialize_buffer_free(nullptr, buf);
      }
    }
    if (it.outcome == GMARK_CSS_PROP_RESULT_PENDING) {
      // a pending value keeps the text as it was declared; cssText starts it at its first token
      const size_t eq = line.find('=');
      size_t at = eq + 1;
      while (at < line.size() && (line[at] == ' ' || line[at] == '\t' || line[at] == '\n' || line[at] == '\r' || line[at] == '\f')) {
        at++;
      }
      line.erase(eq + 1, at - eq - 1);
    }
    line += it.outcome == GMARK_CSS_PROP_RESULT_PENDING ? "(pending)" : "";
    line += it.important ? "!" : "";
    for (size_t k = 0; k < names.size(); k++) {
      if (names[k] == name) {
        names.erase(names.begin() + (long)k);
        lines.erase(lines.begin() + (long)k);
        keys.erase(keys.begin() + (long)k);
        break;
      }
    }
    names.push_back(name);
    lines.push_back(line);
    keys.push_back(key);
  }
  std::vector<size_t> order(lines.size());
  for (size_t i = 0; i < order.size(); i++) {
    order[i] = i;
  }
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t c) { return keys[a] < keys[c]; });
  std::string out;
  for (const size_t i : order) {
    out += lines[i] + "\n";
  }
  return out;
}

/// A block written, read back, and written again: the same longhands and the same cssText.
void check_block(const std::string & text, size_t fault, const std::string & input) {
  FaultAllocator fa;
  GMARK_CSS_Declaration_Block * b = nullptr;
  fa.arm(fault);
  GMARK_CSS_Status st = build(text, &fa, &b, input);
  std::string css;
  GMARK_CSS_Status ws = GMARK_CSS_OK;
  if (st == GMARK_CSS_OK) {
    css = css_text(b, &ws, input);
  }
  fa.disarm();
  if (fa.failed && st != GMARK_CSS_E_OOM && ws != GMARK_CSS_E_OOM) {
    fail("an allocation failed and nothing said so", std::string(gmark_css_status_string(st)) + " " + gmark_css_status_string(ws), input);
  }
  const std::string first_items = b ? items_of(b, input) : "";
  gmark_css_block_free(b);
  if (!fa.live.empty()) {
    fail("a block leaked", std::to_string(fa.live.size()) + " blocks", input);
  }
  if (fa.bad_frees) {
    fail("a block freed what it did not make", "", input);
  }
  if (st != GMARK_CSS_OK || ws != GMARK_CSS_OK || fa.failed) {
    return;
  }
  // the fixed point: the cssText is read into a block that holds the same longhands and writes the same text
  GMARK_CSS_Declaration_Block * b2 = nullptr;
  const GMARK_CSS_Status st2 = build(css, nullptr, &b2, input, false, true);
  if (st2 != GMARK_CSS_OK) {
    gmark_css_block_free(b2);
    if (st2 == GMARK_CSS_E_LIMIT_DECLARATIONS || st2 == GMARK_CSS_E_LIMIT_WORK) {
      return;
    }
    fail("the cssText of a block is not read back", css + "\n" + gmark_css_status_string(st2), input);
  }
  GMARK_CSS_Status ws2 = GMARK_CSS_OK;
  const std::string css2 = css_text(b2, &ws2, input);
  const std::string second_items = items_of(b2, input);
  gmark_css_block_free(b2);
  if (css2 != cssfuzz::without_pending(css)) {
    fail("the cssText of a block is not written again as the same text", css + "\n  ->\n" + css2, input);
  }
  if (second_items != first_items) {
    fail("the cssText of a block is read back as other longhands", css + "\n" + first_items + "  ->\n" + second_items, input);
  }
}

/// A shorthand of the pin by index with a value: expansion is OK or UNSUPPORTED, and what it makes holds the fixed point.
void check_shorthand(uint8_t o1, uint8_t o2, const std::string & value, size_t fault, const std::string & input) {
  const GMARK_CSS_Registry * r = registry();
  const size_t n = gmark_css_registry_property_count(r);
  // the shorthands in the order of their names, so that a seed names one the same way on every pin (tools/css/make-fuzz-compute-seeds.py)
  std::vector<std::pair<std::string, GMARK_CSS_Property_Id>> shorthands;
  for (size_t id = 1; id <= n; id++) {
    GMARK_CSS_Property_Info info;
    if (gmark_css_registry_property_info(r, (GMARK_CSS_Property_Id)id, &info) && (info.flags & GMARK_CSS_PROP_SHORTHAND) && !(info.flags & GMARK_CSS_PROP_ALIAS)) {
      shorthands.emplace_back(std::string(info.name, info.name_length), (GMARK_CSS_Property_Id)id);
    }
  }
  std::sort(shorthands.begin(), shorthands.end());
  GMARK_CSS_Property_Info info;
  if (shorthands.empty() || !gmark_css_registry_property_info(r, shorthands[((size_t)o1 << 8 | o2) % shorthands.size()].second, &info)) {
    return;
  }
  check_block(std::string(info.name, info.name_length) + ": " + value, fault, input);
}

/// The longhands of a style written as declarations: `name: text` for every property with a value.
std::string declarations_of(const GMARK_CSS_Computed_Style * s) {
  std::string out;
  const GMARK_CSS_Registry * r = registry();
  const size_t n = gmark_css_registry_property_count(r);
  for (size_t id = 1; id <= n; id++) {
    GMARK_CSS_Property_Info info;
    if (!gmark_css_registry_property_info(r, (GMARK_CSS_Property_Id)id, &info) || (info.flags & (GMARK_CSS_PROP_SHORTHAND | GMARK_CSS_PROP_ALIAS))) {
      continue;
    }
    const GMARK_CSS_Value * root = gmark_css_computed_root(s, (GMARK_CSS_Property_Id)id);
    if (!root) {
      continue;
    }
    char * buf = nullptr;
    size_t len = 0;
    if (gmark_css_serialize_value_buffer(root, nullptr, &buf, &len) != GMARK_CSS_OK) {
      continue;
    }
    out.append(info.name, info.name_length);
    out += ": ";
    out.append(buf, len);
    out += ";\n";
    gmark_css_serialize_buffer_free(nullptr, buf);
  }
  return out;
}

/// The used size of every computed calc-size() (and of the bases nested in it), with an environment that knows some anchors and not others, and with none.
void check_calc_sizes(const GMARK_CSS_Computed_Style * s, const std::string & input) {
  GMARK_CSS_Math_Env env;
  std::memset(&env, 0, sizeof env);
  env.has_percent_basis = (input.size() & 1) != 0;
  env.percent_basis = static_cast<double>(input.size());
  env.anchor = [](void *, const GMARK_CSS_Anchor_Function * f, double * px) {
    *px = static_cast<double>(f->name.length);
    return f->name.length % 2 == 0;
  };
  const size_t n = gmark_css_registry_property_count(registry());
  for (size_t id = 1; id <= n; id++) {
    const GMARK_CSS_Value * value = gmark_css_computed_root(s, (GMARK_CSS_Property_Id)id);
    const GMARK_CSS_Value * basis = nullptr;
    while (value && gmark_css_calc_size_parts(value, &basis, nullptr)) {
      for (const GMARK_CSS_Math_Env * e : {static_cast<const GMARK_CSS_Math_Env *>(nullptr), static_cast<const GMARK_CSS_Math_Env *>(&env)}) {
        double px = 0;
        bool resolved = false;
        const GMARK_CSS_Status st = gmark_css_calc_size_resolve(value, 100, e, nullptr, &px, &resolved);
        if (st != GMARK_CSS_OK) {
          fail("a computed calc-size() has no used size", gmark_css_status_string(st), input);
        }
      }
      value = basis;
    }
  }
}

/// A dump without the lines that the declarations of declarations_of() cannot carry: the custom properties (it writes the properties of the registry) and the hash that covers them.
std::string without_customs_and_hash(const std::string & dump) {
  std::string out;
  size_t at = 0;
  while (at < dump.size()) {
    size_t end = dump.find('\n', at);
    end = end == std::string::npos ? dump.size() : end + 1;
    const std::string line = dump.substr(at, end - at);
    /* `(static-display V)` is made from what was declared and not from the computed values: declaring the computed, blockified, display again gives another */
    if (line.compare(0, 2, "--") != 0 && line.compare(0, 5, "hash ") != 0 && line.compare(0, 16, "(static-display ") != 0) {
      out += line;
    }
    at = end;
  }
  return out;
}

std::string dump_of(const GMARK_CSS_Computed_Style * s, const std::string & input) {
  std::string out;
  GMARK_Tree_Sink sink;
  sink.user = &out;
  sink.write = [](void * u, const char * b, size_t n) -> GMARK_Tree_Status {
    static_cast<std::string *>(u)->append(b, n);
    return GMARK_TREE_OK;
  };
  const GMARK_CSS_Status st = gmark_css_computed_dump(s, &sink);
  if (st != GMARK_CSS_OK) {
    fail("a style could not be dumped", gmark_css_status_string(st), input);
  }
  return out;
}

GMARK_CSS_Environment environment(bool plain) {
  GMARK_CSS_Environment e = gmark_css_environment_default();
  if (!plain) {
    e.large_viewport.width = e.small_viewport.width = e.dynamic_viewport.width = 375;
    e.large_viewport.height = e.small_viewport.height = e.dynamic_viewport.height = 667;
    e.default_font_size = 14;
    e.device_pixel_ratio = 2;
    e.color_scheme = GMARK_CSS_SCHEME_DARK;
  }
  return e;
}

/// A context with the default allocator for an environment, made once (it parses and computes the initial value of every property, some
/// milliseconds, and a replay of thousands of seeds would be spent on it).
GMARK_CSS_Compute_Context * shared_context(bool plain) {
  static GMARK_CSS_Compute_Context * contexts[2] = {nullptr, nullptr};
  GMARK_CSS_Compute_Context *& c = contexts[plain ? 1 : 0];
  if (!c) {
    const GMARK_CSS_Environment env = environment(plain);
    GMARK_CSS_Compute_Result r{};
    if (gmark_css_compute_context_new(registry(), &env, nullptr, &c, &r) != GMARK_CSS_OK) {
      fail("a context could not be made", r.name, "");
    }
  }
  return c;
}

/// The style of the child (and of its parent, when there is a block for it) in `ctx`.
GMARK_CSS_Status compute(GMARK_CSS_Compute_Context * ctx, const GMARK_CSS_Declaration_Block * pb, const GMARK_CSS_Declaration_Block * cb,
    GMARK_CSS_Computed_Style ** parent_out, GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * r) {
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (pb) {
    st = gmark_css_compute_style(ctx, pb, nullptr, nullptr, false, parent_out, r);
  }
  if (st == GMARK_CSS_OK) {
    st = gmark_css_compute_style(ctx, cb, *parent_out, nullptr, false, out, r);
  }
  return st;
}

void check_compute(const std::string & parent_text, const std::string & child_text, bool has_parent, bool plain, size_t fault, const std::string & input) {
  GMARK_CSS_Declaration_Block *pb = nullptr, *cb = nullptr;
  if (has_parent) {
    build(parent_text, nullptr, &pb, input);
  }
  build(child_text, nullptr, &cb, input);
  // with an allocation to fail the context is made on the failing allocator (and costs the milliseconds it costs); without, it is shared
  FaultAllocator fa;
  GMARK_CSS_Compute_Context * ctx = nullptr;
  GMARK_CSS_Compute_Result r{};
  if (fault) {
    const GMARK_CSS_Environment env = environment(plain);
    GMARK_CSS_Compute_Options o = gmark_css_compute_options_default();
    o.allocator = &fa.alloc;
    if (gmark_css_compute_context_new(registry(), &env, &o, &ctx, &r) != GMARK_CSS_OK) {
      fail("a context could not be made", r.name, input);
    }
  }
  else {
    ctx = shared_context(plain);
  }
  GMARK_CSS_Computed_Style *parent = nullptr, *child = nullptr;
  fa.arm(fault);
  const GMARK_CSS_Status st = compute(ctx, pb, cb, &parent, &child, &r);
  fa.disarm();
  if (!allowed_status(st)) {
    fail("a status a computation must not return", gmark_css_status_string(st) + std::string(" ") + r.name, input);
  }
  if (fa.failed && st != GMARK_CSS_E_OOM) {
    fail("an allocation failed and the computation did not say so", gmark_css_status_string(st), input);
  }
  if (st != GMARK_CSS_OK && child) {
    fail("a computation that did not succeed returned a style", gmark_css_status_string(st), input);
  }
  std::string first;
  if (st == GMARK_CSS_OK) {
    first = dump_of(child, input);
    unsigned char h1[32] = {0}, h2[32] = {0};
    if (gmark_css_computed_hash(child, h1) != GMARK_CSS_OK || gmark_css_computed_hash(child, h2) != GMARK_CSS_OK || memcmp(h1, h2, 32) != 0) {
      fail("the hash of a style is not stable", "", input);
    }
  }
  std::string again, first_for_fixed;
  bool fixed_checked = false;
  std::string repeated;
  bool repeat_checked = false;
  if (st == GMARK_CSS_OK && !fa.failed) {
    // the fixed point of a computed value: its longhands, written as declarations of the same element, compute to the same style
    check_calc_sizes(child, input);
    const std::string decls = declarations_of(child);
    GMARK_CSS_Declaration_Block * rb = nullptr;
    if (build(decls, nullptr, &rb, input) == GMARK_CSS_OK) {
      GMARK_CSS_Computed_Style * second = nullptr;
      GMARK_CSS_Compute_Result r2{};
      const GMARK_CSS_Status s2 = gmark_css_compute_style(ctx, rb, parent, nullptr, false, &second, &r2);
      if (s2 == GMARK_CSS_OK) {
        again = without_customs_and_hash(dump_of(second, input));
        fixed_checked = true;
      }
      else if (!allowed_status(s2)) {
        fail("a status a computation must not return", gmark_css_status_string(s2), input);
      }
      gmark_css_computed_free(second);
    }
    gmark_css_block_free(rb);
    // a second computation of the same inputs dumps the same
    GMARK_CSS_Computed_Style *p2 = nullptr, *c2 = nullptr;
    GMARK_CSS_Compute_Result r3{};
    if (compute(ctx, pb, cb, &p2, &c2, &r3) == GMARK_CSS_OK) {
      repeated = dump_of(c2, input);
      repeat_checked = true;
    }
    gmark_css_computed_free(c2);
    gmark_css_computed_free(p2);
  }
  gmark_css_computed_free(child);
  gmark_css_computed_free(parent);
  if (fault) {
    gmark_css_compute_context_free(ctx);
  }
  gmark_css_block_free(pb);
  gmark_css_block_free(cb);
  if (!fa.live.empty()) {
    fail("a computation leaked", std::to_string(fa.live.size()) + " blocks", input);
  }
  if (fa.bad_frees) {
    fail("a computation freed what it did not make", "", input);
  }
  if (repeat_checked && repeated != first) {
    fail("two computations of the same inputs differ", "", input);
  }
  if (fixed_checked) {
    g_fixed_compared++;
    first_for_fixed = without_customs_and_hash(first);
  }
  if (fixed_checked && again != first_for_fixed) {
    const std::string & first = first_for_fixed;
    size_t i = 0;
    while (i < first.size() && i < again.size() && first[i] == again[i]) {
      i++;
    }
    const size_t from = first.rfind('\n', i == 0 ? 0 : i - 1);
    const size_t a0 = from == std::string::npos ? 0 : from + 1;
    const size_t from2 = again.rfind('\n', i == 0 ? 0 : i - 1);
    const size_t a1 = from2 == std::string::npos ? 0 : from2 + 1;
    fail("a computed value is not a fixed point", "first:  " + first.substr(a0, 160) + "\nagain:  " + again.substr(a1, 160), input);
  }
}

int entry(const uint8_t * data, size_t size) {
  if (size < 4 || size > 4096) {
    return 0;
  }
  const uint8_t o0 = data[0], o1 = data[1], o2 = data[2], o3 = data[3];
  const std::string input(reinterpret_cast<const char *>(data), size);
  const std::string text(reinterpret_cast<const char *>(data) + 4, size - 4);
  const unsigned mode = o0 & 3;
  if (mode == 0) {
    check_shorthand(o1, o2, text, o3, input);
  }
  else if (mode == 1) {
    check_block(text, o3, input);
  }
  else {
    const size_t sep = text.find("\n---\n");
    const std::string parent = mode == 2 && sep != std::string::npos ? text.substr(0, sep) : "";
    const std::string child = mode == 2 && sep != std::string::npos ? text.substr(sep + 5) : text;
    check_compute(parent, child, mode == 2 && sep != std::string::npos, (o0 & 8) != 0, o3, input);
  }
  return 0;
}

}  // namespace css_cfuzz

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  return css_cfuzz::entry(data, size);
}
