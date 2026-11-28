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
 * What the color tests share: a color read from text and written back.
 */

#ifndef GHOTI_IO_GMARK_TESTS_CSS_COLOR_TEST_SUPPORT_H
#define GHOTI_IO_GMARK_TESTS_CSS_COLOR_TEST_SUPPORT_H

#include <string>

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/css/css_color.h>

#include "css_test_support.h"

namespace gc {

struct Color {
  css_test::Parsed parsed;
  GMARK_CSS_Color * color = nullptr;
  bool valid = false;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  GMARK_CSS_Color_Result result{};

  Color() = default;
  Color(const Color &) = delete;
  Color & operator=(const Color &) = delete;
  ~Color() {
    gmark_css_color_free(color);
  }
};

inline void read(Color & c, const std::string & text, const GMARK_CSS_Color_Options * o = nullptr) {
  css_test::parse_into(c.parsed, gmark_css_parse_component_values, text);
  c.status = GMARK_CSS_E_INVALID;
  if (c.parsed.status != GMARK_CSS_OK) {
    return;
  }
  /* one component value (white space around it is not part of the color) */
  const GMARK_CSS_Component_Value * first = nullptr;
  size_t count = 0;
  for (size_t i = 0; i < c.parsed.tree->value_count; i++) {
    const GMARK_CSS_Component_Value & v = c.parsed.tree->values[i];
    if (v.kind == GMARK_CSS_VALUE_TOKEN && v.type == GMARK_CSS_TOKEN_WHITESPACE) {
      continue;
    }
    if (!first) {
      first = &v;
    }
    count++;
  }
  if (count != 1) {
    c.status = GMARK_CSS_OK;
    c.valid = false;
    return;
  }
  c.status = gmark_css_color_parse(first, o, &c.valid, &c.color, &c.result);
}

inline std::string serialize(const GMARK_CSS_Color * color) {
  char * buf = nullptr;
  size_t len = 0;
  const GMARK_CSS_Status st = gmark_css_color_serialize_buffer(color, nullptr, &buf, &len);
  if (st != GMARK_CSS_OK) {
    return std::string("status:") + gmark_css_status_string(st);
  }
  std::string s(buf, len);
  gmark_css_serialize_buffer_free(nullptr, buf);
  return s;
}

/// The declared value of the color in `text`, "invalid" if it is not a color, "status:..." for a limit.
inline std::string color(const std::string & text) {
  Color c;
  read(c, text);
  if (c.status != GMARK_CSS_OK) {
    return std::string("status:") + gmark_css_status_string(c.status);
  }
  return c.valid ? serialize(c.color) : "invalid";
}

} // namespace gc

#endif // GHOTI_IO_GMARK_TESTS_CSS_COLOR_TEST_SUPPORT_H
