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
 * Helpers shared by the tests of computed values, shorthands, logical properties and the element interface: a registry made once, a declaration
 * block built from text, a context and a style that free themselves, and the computed value of a property as a string.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CSS_COMPUTE_TEST_SUPPORT_H
#define GHOTI_IO_GMARK_TESTS_CSS_COMPUTE_TEST_SUPPORT_H

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <ghoti.io/markup/css.h>

#include "css_registry_test_support.h"

namespace cmp {

using reg::find;

inline const GMARK_CSS_Registry * R() {
  return reg::shared();
}

/// A declaration block built from `name: value; name: value !important`, freed with it. A declaration that does not parse is recorded in `rejected`.
struct Block {
  GMARK_CSS_Declaration_Block * b = nullptr;
  std::vector<std::string> rejected;
  explicit Block(const GMARK_CSS_Registry * r, const std::string & text = "", const GMARK_CSS_Declaration_Options * o = nullptr) {
    EXPECT_EQ(gmark_css_block_new(r, o, &b), GMARK_CSS_OK);
    size_t pos = 0;
    while (pos < text.size()) {
      size_t semi = text.find(';', pos);
      if (semi == std::string::npos) {
        semi = text.size();
      }
      std::string decl = text.substr(pos, semi - pos);
      pos = semi + 1;
      const size_t colon = decl.find(':');
      if (colon == std::string::npos) {
        continue;
      }
      std::string name = decl.substr(0, colon);
      std::string value = decl.substr(colon + 1);
      auto trim = [](std::string & s) {
        while (!s.empty() && s.front() == ' ') s.erase(s.begin());
        while (!s.empty() && s.back() == ' ') s.pop_back();
      };
      trim(name);
      trim(value);
      bool important = false;
      const size_t bang = value.find("!important");
      if (bang != std::string::npos) {
        important = true;
        value.erase(bang);
        trim(value);
      }
      GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
      const GMARK_CSS_Status st = gmark_css_block_add_text(b, name.data(), name.size(), value.data(), value.size(), important, nullptr, &outcome, nullptr);
      if (st != GMARK_CSS_OK || (outcome != GMARK_CSS_PROP_RESULT_VALID && outcome != GMARK_CSS_PROP_RESULT_WIDE && outcome != GMARK_CSS_PROP_RESULT_PENDING)) {
        rejected.push_back(name + ": " + value + " (" + gmark_css_status_string(st) + ")");
      }
    }
  }
  Block(const Block &) = delete;
  Block & operator=(const Block &) = delete;
  ~Block() {
    gmark_css_block_free(b);
  }
  std::string css() const {
    char * out = nullptr;
    size_t n = 0;
    if (gmark_css_block_serialize_buffer(b, &out, &n) != GMARK_CSS_OK) {
      return "<error>";
    }
    std::string s(out, n);
    gmark_css_serialize_buffer_free(nullptr, out);
    return s;
  }
};

/// A compute context that frees itself.
struct Context {
  GMARK_CSS_Compute_Context * c = nullptr;
  GMARK_CSS_Compute_Result result{};
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  explicit Context(const GMARK_CSS_Registry * r, const GMARK_CSS_Environment * env = nullptr, const GMARK_CSS_Compute_Options * o = nullptr) {
    status = gmark_css_compute_context_new(r, env, o, &c, &result);
  }
  Context(const Context &) = delete;
  Context & operator=(const Context &) = delete;
  ~Context() {
    gmark_css_compute_context_free(c);
  }
};

/// A style that frees itself.
struct Style {
  GMARK_CSS_Computed_Style * s = nullptr;
  GMARK_CSS_Compute_Result result{};
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  Style() = default;
  Style(const Style &) = delete;
  Style & operator=(const Style &) = delete;
  ~Style() {
    gmark_css_computed_free(s);
  }
  void compute(const Context & ctx, const Block * block, const Style * parent = nullptr, GMARK_CSS_Element_Handle element = nullptr) {
    gmark_css_computed_free(s);
    s = nullptr;
    status = gmark_css_compute_style(ctx.c, block ? block->b : nullptr, parent ? parent->s : nullptr, element, false, &s, &result);
  }
  std::string value(const std::string & name) const {
    if (!s) {
      return "<no style>";
    }
    const GMARK_CSS_Registry * r = R();
    const GMARK_CSS_Property_Id id = find(r, name);
    const GMARK_CSS_Value_Set * set = nullptr;
    const GMARK_CSS_Status st = gmark_css_computed_value(s, id, &set);
    if (st == GMARK_CSS_E_UNSUPPORTED) {
      return "<unsupported>";
    }
    if (st != GMARK_CSS_OK) {
      return std::string("<") + gmark_css_status_string(st) + ">";
    }
    const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
    if (!root) {
      return "";
    }
    char * out = nullptr;
    size_t n = 0;
    if (gmark_css_serialize_value_buffer(root, nullptr, &out, &n) != GMARK_CSS_OK) {
      return "<serialize error>";
    }
    std::string text(out, n);
    gmark_css_serialize_buffer_free(nullptr, out);
    return text;
  }
  std::string dump() const {
    std::string out;
    GMARK_Tree_Sink sink;
    sink.user = &out;
    sink.write = [](void * u, const char * b, size_t n) -> GMARK_Tree_Status {
      static_cast<std::string *>(u)->append(b, n);
      return GMARK_TREE_OK;
    };
    gmark_css_computed_dump(s, &sink);
    return out;
  }
};

/// The computed value of one property of an element declared `decls`, with an optional parent's declarations: the whole matrix in one call.
inline std::string computed(const std::string & parent_decls, const std::string & decls, const std::string & property,
    const GMARK_CSS_Environment * env = nullptr) {
  Context ctx(R(), env);
  if (ctx.status != GMARK_CSS_OK) {
    return std::string("<context: ") + gmark_css_status_string(ctx.status) + ">";
  }
  Block pb(R(), parent_decls), cb(R(), decls);
  Style parent, child;
  parent.compute(ctx, &pb);
  if (parent.status != GMARK_CSS_OK) {
    return std::string("<parent: ") + gmark_css_status_string(parent.status) + " " + parent.result.name + ">";
  }
  child.compute(ctx, &cb, &parent);
  if (child.status != GMARK_CSS_OK) {
    return std::string("<child: ") + gmark_css_status_string(child.status) + " " + child.result.name + ">";
  }
  return child.value(property);
}

/// The same for a root element (no parent).
inline std::string root_computed(const std::string & decls, const std::string & property, const GMARK_CSS_Environment * env = nullptr) {
  Context ctx(R(), env);
  if (ctx.status != GMARK_CSS_OK) {
    return std::string("<context: ") + gmark_css_status_string(ctx.status) + ">";
  }
  Block cb(R(), decls);
  Style child;
  child.compute(ctx, &cb);
  if (child.status != GMARK_CSS_OK) {
    return std::string("<") + gmark_css_status_string(child.status) + " " + child.result.name + ">";
  }
  return child.value(property);
}

/// The computed value and the used value of `color` of the last of a chain of elements, each the child of the one before (the first is a root), declared `chain[i]`: "<computed> | <used>".
inline std::string color_of_chain(const std::vector<std::string> & chain, const GMARK_CSS_Environment * env = nullptr) {
  Context ctx(R(), env);
  if (ctx.status != GMARK_CSS_OK) {
    return std::string("<context: ") + gmark_css_status_string(ctx.status) + ">";
  }
  std::vector<std::unique_ptr<Block>> blocks;
  std::vector<std::unique_ptr<Style>> styles;
  for (size_t i = 0; i < chain.size(); i++) {
    blocks.push_back(std::make_unique<Block>(R(), chain[i]));
    styles.push_back(std::make_unique<Style>());
    styles[i]->compute(ctx, blocks[i].get(), i ? styles[i - 1].get() : nullptr);
    if (styles[i]->status != GMARK_CSS_OK) {
      return std::string("<") + gmark_css_status_string(styles[i]->status) + " " + styles[i]->result.name + ">";
    }
  }
  const GMARK_CSS_Value_Set * used = nullptr;
  if (gmark_css_computed_used_color(styles.back()->s, &used) != GMARK_CSS_OK) {
    return "<no used color>";
  }
  char * out = nullptr;
  size_t n = 0;
  if (gmark_css_serialize_value_buffer(gmark_css_value_set_root(used), nullptr, &out, &n) != GMARK_CSS_OK) {
    return "<serialize error>";
  }
  const std::string text(out, n);
  gmark_css_serialize_buffer_free(nullptr, out);
  return styles.back()->value("color") + " | " + text;
}

} // namespace cmp

#endif // GHOTI_IO_GMARK_TESTS_CSS_COMPUTE_TEST_SUPPORT_H
