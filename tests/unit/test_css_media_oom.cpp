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
 * Out of memory in media queries and the conditions object: an allocation failed at each place in turn is GMARK_CSS_E_OOM with no result, nothing leaked and nothing freed
 * that the allocator did not make; the first call that succeeds returns what a call that was never failed does.
 */

#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../tree_test_support.h"

namespace {

GMARK_Tree_Status collect(void * user, const char * bytes, size_t len) {
  static_cast<std::string *>(user)->append(bytes, len);
  return GMARK_TREE_OK;
}

const char * const kQueries =
    "not screen and (min-width: calc(100px + 5em)) and (aspect-ratio: calc(16) / 9), (400px <= width <= 700px) or (foo: bar) or foo(bar) or (--x), "
    "only print and (resolution: 2x), ((color) and (not (hover))), (a b c), unknown";

}  // namespace

TEST(CssMediaOom, ParsingFailsCleanlyAtEveryAllocationAndThenAnswersAsIfNeverFailed) {
  GMARK_CSS_Media_List * clean = nullptr;
  ASSERT_EQ(gmark_css_media_list_parse(kQueries, std::strlen(kQueries), nullptr, &clean, nullptr), GMARK_CSS_OK);
  std::string want;
  GMARK_Tree_Sink sink{collect, &want};
  ASSERT_EQ(gmark_css_media_list_serialize(clean, &sink), GMARK_CSS_OK);
  gmark_css_media_list_free(clean);
  bool answered = false;
  for (size_t n = 1; n < 5000 && !answered; n++) {
    FaultAllocator fa;
    GMARK_CSS_Media_Options o = gmark_css_media_options_default();
    o.allocator = &fa.alloc;
    GMARK_CSS_Media_List * l = nullptr;
    GMARK_CSS_Media_Result r;
    fa.arm(n);
    const GMARK_CSS_Status st = gmark_css_media_list_parse(kQueries, std::strlen(kQueries), &o, &l, &r);
    const bool failed = fa.failed;
    fa.disarm();
    if (st == GMARK_CSS_OK) {
      EXPECT_FALSE(failed) << "at " << n << ": an allocation failed and the call did not say so";
      std::string got;
      GMARK_Tree_Sink s2{collect, &got};
      EXPECT_EQ(gmark_css_media_list_serialize(l, &s2), GMARK_CSS_OK);
      EXPECT_EQ(got, want) << "at " << n;
      answered = true;
    } else {
      EXPECT_EQ(st, GMARK_CSS_E_OOM) << "at " << n;
      EXPECT_EQ(l, nullptr);
    }
    gmark_css_media_list_free(l);
    gmark_css_media_result_free(&r);
    EXPECT_TRUE(fa.live.empty()) << "at " << n << ": " << fa.live.size() << " blocks leaked";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
  EXPECT_TRUE(answered);
}

TEST(CssMediaOom, SerializingToABufferFailsCleanly) {
  GMARK_CSS_Media_List * l = nullptr;
  ASSERT_EQ(gmark_css_media_list_parse(kQueries, std::strlen(kQueries), nullptr, &l, nullptr), GMARK_CSS_OK);
  bool answered = false;
  for (size_t n = 1; n < 500 && !answered; n++) {
    FaultAllocator fa;
    char * out = nullptr;
    size_t len = 0;
    fa.arm(n);
    const GMARK_CSS_Status st = gmark_css_media_list_serialize_buffer(l, &fa.alloc, &out, &len);
    fa.disarm();
    if (st == GMARK_CSS_OK) {
      EXPECT_GT(len, 0u);
      answered = true;
    } else {
      EXPECT_EQ(st, GMARK_CSS_E_OOM) << "at " << n;
      EXPECT_EQ(out, nullptr);
    }
    gmark_css_media_buffer_free(&fa.alloc, out);
    EXPECT_TRUE(fa.live.empty()) << "at " << n;
    EXPECT_EQ(fa.bad_frees, 0u);
  }
  EXPECT_TRUE(answered);
  gmark_css_media_list_free(l);
}

TEST(CssMediaOom, DefinitionsTheConditionsObjectAndAnEvaluationFailCleanly) {
  bool answered = false;
  for (size_t n = 1; n < 5000 && !answered; n++) {
    FaultAllocator fa;
    GMARK_CSS_Condition_Defs * defs = nullptr;
    GMARK_CSS_Conditions * c = nullptr;
    bool ok = true, failed_status = false;
    fa.arm(n);
    GMARK_CSS_Status st = gmark_css_condition_defs_new(&fa.alloc, &defs);
    const char * texts[] = {"--a (color)", "--b (--a), (hover)", "--c (--d)", "--d (--c)", "--e false"};
    for (size_t i = 0; st == GMARK_CSS_OK && i < 5; i++) {
      bool added = false;
      st = gmark_css_condition_defs_add_custom_media_text(defs, texts[i], std::strlen(texts[i]), nullptr, &added);
    }
    if (st == GMARK_CSS_OK) {
      GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
      co.allocator = &fa.alloc;
      co.defs = defs;
      st = gmark_css_conditions_new(nullptr, &co, &c);
    }
    bool m = false;
    if (st == GMARK_CSS_OK) {
      GMARK_CSS_Condition_Call call;
      gmark_css_condition_call_init(&call);
      const char * q = "(--b) and (width > calc(1px)), (--c)";
      st = gmark_css_conditions_matches_media(c, q, std::strlen(q), &call, &m);
      gmark_css_condition_call_free(&call);
    }
    const bool failed = fa.failed;
    fa.disarm();
    if (st == GMARK_CSS_OK) {
      EXPECT_FALSE(failed) << "at " << n << ": an allocation failed and the call did not say so";
      EXPECT_TRUE(m);
      answered = true;
    } else {
      failed_status = st == GMARK_CSS_E_OOM;
      EXPECT_TRUE(failed_status) << "at " << n << ": " << gmark_css_status_string(st);
      (void)ok;
    }
    gmark_css_conditions_free(c);
    gmark_css_condition_defs_free(defs);
    EXPECT_TRUE(fa.live.empty()) << "at " << n << ": " << fa.live.size() << " blocks leaked";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
  EXPECT_TRUE(answered);
}

static bool env_c(void *, const GMARK_CSS_String * name, const uint32_t *, size_t count, GMARK_CSS_String * out) {
  if (count == 0 && name->length == 1 && name->data[0] == 'c') {
    *out = {"300px", 5};
    return true;
  }
  return false;
}

TEST(CssMediaOom, AnEnvInAFeatureFailsCleanlyAtEveryAllocation) {
  bool answered = false;
  for (size_t n = 1; n < 5000 && !answered; n++) {
    FaultAllocator fa;
    GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(nullptr);
    env.env_variable = env_c;
    GMARK_CSS_Conditions * c = nullptr;
    GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
    co.allocator = &fa.alloc;
    co.media = &env;
    fa.arm(n);
    GMARK_CSS_Status st = gmark_css_conditions_new(nullptr, &co, &c);
    bool m = false;
    if (st == GMARK_CSS_OK) {
      const char * q = "(min-width: env(a, env(b, 10px))) and (max-width: calc(env(c) * 5)) and (env(c) < width < calc(env(env(nope, c), 1px) * 5))";
      st = gmark_css_conditions_matches_media(c, q, std::strlen(q), nullptr, &m);
    }
    const bool failed = fa.failed;
    fa.disarm();
    if (st == GMARK_CSS_OK) {
      EXPECT_FALSE(failed) << "at " << n << ": an allocation failed and the call did not say so";
      EXPECT_TRUE(m);
      answered = true;
    } else {
      EXPECT_EQ(st, GMARK_CSS_E_OOM) << "at " << n << ": " << gmark_css_status_string(st);
    }
    gmark_css_conditions_free(c);
    EXPECT_TRUE(fa.live.empty()) << "at " << n << ": " << fa.live.size() << " blocks leaked";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
  EXPECT_TRUE(answered);
}

TEST(CssMediaOom, SupportsParsingAndEvaluationFailCleanly) {
  const char * q = "(display: grid) and ((foo: bar) or selector(:is(a, b)) or font-tech(variations)) and at-rule(@media) and env(x)";
  bool answered = false;
  for (size_t n = 1; n < 5000 && !answered; n++) {
    FaultAllocator fa;
    GMARK_CSS_Registry * reg = nullptr;
    GMARK_CSS_Conditions * c = nullptr;
    GMARK_CSS_Supports_Condition * s = nullptr;
    GMARK_CSS_Status st = gmark_css_registry_new(nullptr, &reg);
    ASSERT_EQ(st, GMARK_CSS_OK);
    GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
    co.allocator = &fa.alloc;
    ASSERT_EQ(gmark_css_conditions_new(reg, &co, &c), GMARK_CSS_OK);
    GMARK_CSS_Media_Options o = gmark_css_media_options_default();
    o.allocator = &fa.alloc;
    GMARK_CSS_Media_Result r;
    fa.arm(n);
    st = gmark_css_supports_parse(q, std::strlen(q), false, &o, &s, &r);
    GMARK_CSS_Tristate t = GMARK_CSS_TRI_UNKNOWN;
    if (st == GMARK_CSS_OK) {
      st = gmark_css_conditions_evaluate_supports(c, s, nullptr, &t);
    }
    const bool failed = fa.failed;
    fa.disarm();
    if (st == GMARK_CSS_OK) {
      EXPECT_FALSE(failed) << "at " << n;
      answered = true;
    } else {
      EXPECT_EQ(st, GMARK_CSS_E_OOM) << "at " << n;
    }
    gmark_css_media_list_free(s);
    gmark_css_media_result_free(&r);
    gmark_css_conditions_free(c);
    gmark_css_registry_free(reg);
    /* the registry has its own allocator: only what this allocator made must be gone */
    EXPECT_TRUE(fa.live.empty()) << "at " << n << ": " << fa.live.size() << " blocks leaked";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
  EXPECT_TRUE(answered);
}
