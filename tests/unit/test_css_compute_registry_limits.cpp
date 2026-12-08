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
 * A compute context over a registry whose grammar limits are too small for the pin: it is refused with the limit's own status, naming the
 * longhand, and never with GMARK_CSS_E_INTERNAL; a context that is made can judge every longhand.
 */

#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include "../css_compute_test_support.h"

namespace {

struct Made {
  GMARK_CSS_Registry * registry = nullptr;
  GMARK_CSS_Compute_Context * context = nullptr;
  GMARK_CSS_Compute_Result result;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;

  explicit Made(const GMARK_CSS_Grammar_Options & limits) {
    std::memset(&result, 0, sizeof result);
    GMARK_CSS_Registry_Options options;
    std::memset(&options, 0, sizeof options);
    options.grammar = &limits;
    EXPECT_EQ(gmark_css_registry_new(&options, &registry), GMARK_CSS_OK);
    status = gmark_css_compute_context_new(registry, nullptr, nullptr, &context, &result);
  }
  ~Made() {
    gmark_css_compute_context_free(context);
    gmark_css_registry_free(registry);
  }
  Made(const Made &) = delete;
  Made & operator=(const Made &) = delete;
};

GMARK_CSS_Grammar_Options zeroed() {
  GMARK_CSS_Grammar_Options g;
  std::memset(&g, 0, sizeof g);
  return g;
}

/// How many longhands of the registry have no grammar because of its limits.
size_t unfitting_longhands(const GMARK_CSS_Registry * registry) {
  size_t n = 0;
  for (size_t i = 1; i <= gmark_css_registry_property_count(registry); i++) {
    GMARK_CSS_Property_Info info;
    EXPECT_TRUE(gmark_css_registry_property_info(registry, (GMARK_CSS_Property_Id)i, &info));
    if (info.flags & (GMARK_CSS_PROP_SHORTHAND | GMARK_CSS_PROP_ALIAS)) {
      continue;
    }
    GMARK_CSS_Grammar_State state = GMARK_CSS_GRAMMAR_NOT_COMPILED;
    EXPECT_EQ(gmark_css_registry_property_state(registry, (GMARK_CSS_Property_Id)i, &state, nullptr), GMARK_CSS_OK);
    n += state == GMARK_CSS_GRAMMAR_FAILED;
  }
  return n;
}

void expect_refusal_or_complete(const Made & m, GMARK_CSS_Status limit, const std::string & what) {
  if (m.status == GMARK_CSS_OK) {
    ASSERT_NE(m.context, nullptr) << what;
    EXPECT_EQ(unfitting_longhands(m.registry), 0u) << what;
    return;
  }
  ASSERT_EQ(m.status, limit) << what << ": " << (m.result.detail ? m.result.detail : "");
  EXPECT_EQ(m.context, nullptr) << what;
  EXPECT_EQ(m.result.status, limit) << what;
  const GMARK_CSS_Property_Id id = m.result.property;
  ASSERT_NE(id, GMARK_CSS_PROPERTY_NONE) << what;
  GMARK_CSS_Grammar_State state = GMARK_CSS_GRAMMAR_NOT_COMPILED;
  GMARK_CSS_Grammar_Result grammar;
  ASSERT_EQ(gmark_css_registry_property_state(m.registry, id, &state, &grammar), GMARK_CSS_OK);
  EXPECT_EQ(state, GMARK_CSS_GRAMMAR_FAILED) << what;
  EXPECT_EQ(grammar.status, limit) << what;
  GMARK_CSS_Property_Info info;
  ASSERT_TRUE(gmark_css_registry_property_info(m.registry, id, &info));
  EXPECT_STREQ(m.result.name, info.name) << what;
  ASSERT_NE(m.result.detail, nullptr) << what;
  EXPECT_NE(std::string(m.result.detail).find("limits of the registry"), std::string::npos) << what;
}

TEST(CssComputeRegistryLimits, ANodeLimitIsReportedAsTheLimit) {
  size_t refused = 0, made = 0;
  for (size_t nodes : {1u, 2u, 8u, 16u, 32u, 64u, 128u, 300u, 450u, 598u, 599u, 600u, 601u, 700u, 4096u}) {
    GMARK_CSS_Grammar_Options g = zeroed();
    g.max_definition_nodes = nodes;
    Made m(g);
    expect_refusal_or_complete(m, GMARK_CSS_E_LIMIT_DEFINITION_NODES, "nodes " + std::to_string(nodes));
    (m.status == GMARK_CSS_OK ? made : refused)++;
  }
  EXPECT_GT(refused, 0u);
  EXPECT_GT(made, 0u);
}

TEST(CssComputeRegistryLimits, ADepthLimitIsReportedAsTheLimit) {
  size_t refused = 0;
  for (size_t depth = 1; depth <= 12; depth++) {
    GMARK_CSS_Grammar_Options g = zeroed();
    g.max_definition_depth = depth;
    Made m(g);
    expect_refusal_or_complete(m, GMARK_CSS_E_LIMIT_DEFINITION_DEPTH, "depth " + std::to_string(depth));
    refused += m.status != GMARK_CSS_OK;
  }
  EXPECT_GT(refused, 0u);
}

TEST(CssComputeRegistryLimits, ATextLimitIsReportedAsTheLimit) {
  size_t refused = 0;
  for (size_t bytes : {1u, 8u, 32u, 128u, 512u}) {
    GMARK_CSS_Grammar_Options g = zeroed();
    g.max_definition_bytes = bytes;
    Made m(g);
    expect_refusal_or_complete(m, GMARK_CSS_E_LIMIT_DEFINITION, "bytes " + std::to_string(bytes));
    refused += m.status != GMARK_CSS_OK;
  }
  EXPECT_GT(refused, 0u);
}

} // namespace

namespace {

/* A match limit is heard of too: an initial value left unparsed would be a context that computes wrong styles without saying so. */
TEST(CssComputeRegistryLimits, AMatchWorkLimitIsReportedAsTheLimit) {
  size_t refused = 0, made = 0;
  cmp::Context plain(cmp::R());
  ASSERT_EQ(plain.status, GMARK_CSS_OK);
  for (size_t work = 1; work <= 4096; work += work < 128 ? 1 : 128) {
    GMARK_CSS_Match_Options match;
    std::memset(&match, 0, sizeof match);
    match.max_match_work = work;
    GMARK_CSS_Registry_Options options;
    std::memset(&options, 0, sizeof options);
    options.match = &match;
    GMARK_CSS_Registry * registry = nullptr;
    ASSERT_EQ(gmark_css_registry_new(&options, &registry), GMARK_CSS_OK);
    {
      cmp::Context context(registry);
      if (context.status == GMARK_CSS_OK) {
        made++;
        /* every initial value is there: the style of a root with no declarations is the one the default limits give */
        cmp::Style limited, unlimited;
        limited.compute(context, nullptr);
        unlimited.compute(plain, nullptr);
        ASSERT_EQ(unlimited.status, GMARK_CSS_OK);
        if (limited.status == GMARK_CSS_OK) {
          EXPECT_EQ(limited.dump(), unlimited.dump()) << "at " << work;
        }
        else {
          EXPECT_EQ(limited.status, GMARK_CSS_E_LIMIT_WORK) << "at " << work;
        }
      }
      else {
        refused++;
        EXPECT_EQ(context.status, GMARK_CSS_E_LIMIT_WORK) << work << ": " << (context.result.detail ? context.result.detail : "");
        EXPECT_EQ(context.c, nullptr);
      }
    }
    gmark_css_registry_free(registry);
  }
  EXPECT_GT(refused, 0u);
  EXPECT_GT(made, 0u);
}

} // namespace
