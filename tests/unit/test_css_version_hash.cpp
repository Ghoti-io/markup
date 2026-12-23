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
 * What the version of a computed style is compared by (css_style_version_hash()): it is the same for two styles if and only if gmark_css_computed_hash(), which writes the whole value out, is, for a
 * value of every property, and it costs what a style does not share with one hashed before.
 */

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../../src/css/css_digest.h"
#include "../css_compute_test_support.h"

extern "C" GMARK_CSS_Status css_style_version_hash(const GMARK_CSS_Computed_Style * style, unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH], size_t * customs, size_t * values);

using namespace cmp;

namespace {

std::string bytes(const unsigned char * h) {
  return std::string(reinterpret_cast<const char *>(h), GMARK_CSS_COMPUTED_HASH_LENGTH);
}

std::string whole(const Style & s) {
  unsigned char h[GMARK_CSS_COMPUTED_HASH_LENGTH] = {0};
  EXPECT_EQ(gmark_css_computed_hash(s.s, h), GMARK_CSS_OK);
  return bytes(h);
}

std::string quick(const Style & s, size_t * customs = nullptr, size_t * values = nullptr) {
  unsigned char h[GMARK_CSS_COMPUTED_HASH_LENGTH] = {0};
  EXPECT_EQ(css_style_version_hash(s.s, h, customs, values), GMARK_CSS_OK);
  return bytes(h);
}

/// Every style seen, by both hashes: neither may tell apart what the other does not.
struct Both {
  std::map<std::string, std::pair<std::string, std::string>> by_whole, by_quick;   ///< The other hash, and the declarations it was seen with.
  void see(const Style & s, const std::string & what) {
    const std::string w = whole(s), q = quick(s);
    const auto a = by_whole.emplace(w, std::make_pair(q, what)).first;
    EXPECT_EQ(a->second.first, q) << "one value and two hashes: {" << what << "} and {" << a->second.second << "}";
    const auto b = by_quick.emplace(q, std::make_pair(w, what)).first;
    EXPECT_EQ(b->second.first, w) << "two values and one hash: {" << what << "} and {" << b->second.second << "}";
  }
};

TEST(CssVersionHash, IsTheSameWhereTheWholeValueIsForAValueOfEveryProperty) {
  Context ctx(R());
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  Block pb(R(), "font-size: 20px; color: rgb(1, 2, 3)");
  Style parent, plain;
  parent.compute(ctx, &pb);
  plain.compute(ctx, nullptr, &parent);
  const std::string none = whole(plain);
  Both seen;
  seen.see(plain, "");
  size_t moved = 0;
  for (GMARK_CSS_Property_Id id = 1; id <= gmark_css_registry_generated_property_count(); id++) {
    GMARK_CSS_Property_Info info;
    ASSERT_TRUE(gmark_css_registry_property_info(R(), id, &info));
    const std::string name(info.name, info.name_length);
    for (const char * value : {"3px", "7", "red", "none", "auto", "both", "center", "hidden", "bold", "all", "blue", "normal", "a", "\"q\"", "10%", "1s", "inherit"}) {
      Block one(R(), name + ": " + value);
      if (!one.rejected.empty()) {
        continue;
      }
      Style s;
      s.compute(ctx, &one, &parent);
      if (s.status == GMARK_CSS_E_UNSUPPORTED) {
        continue;   /* a value of a property that is not computed (`voice-pitch: 10%`) */
      }
      ASSERT_EQ(s.status, GMARK_CSS_OK) << name << ": " << value;
      seen.see(s, name + ": " + value);
      if (whole(s) != none) {
        moved++;
        break;
      }
    }
  }
  EXPECT_GT(moved, 400u) << "properties given a value that is not the one they have";
}

TEST(CssVersionHash, TellsApartWhatIsNotTheValueOfOneProperty) {
  Context ctx(R());
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  Style parent;   /* the root is blockified as it is */
  parent.compute(ctx, nullptr);
  Both seen;
  for (const char * decls : {
           "margin-left: 1px; margin-top: 2px", "margin-left: 2px; margin-top: 1px",   /* two values that changed places */
           "top: 3px", "left: 3px", "top: 3px; left: 3px",
           "width: 1.00000001px", "width: 1.00000002px", "width: 1px",                 /* a digit the dump does not show */
           "display: flow-root", "display: flow-root; -webkit-box-orient: vertical; continue: collapse",
           "display: -webkit-box; -webkit-box-orient: vertical; continue: collapse", "display: -webkit-box",
           "display: block; float: left", "display: inline; float: left", "display: inline-block; float: left", "display: block", "position: absolute",
           "--a: 1", "--a: 2", "--b: 1", "--a: 1; --b: 1", "--a: 1; width: 1px",
           "color: red", "border-top-color: red; color: red", "border-top-color: red",
       }) {
    Block b(R(), decls);
    Style s;
    s.compute(ctx, &b, &parent);
    ASSERT_EQ(s.status, GMARK_CSS_OK) << decls;
    seen.see(s, decls);
  }
  EXPECT_GE(seen.by_whole.size(), 20u);
}

/// A registry with properties of the caller's in the order given: names whose values are all `2px`.
void with_properties(reg::Owned & o, const std::vector<std::string> & names) {
  GMARK_CSS_Registry_Builder * b = nullptr;
  ASSERT_EQ(gmark_css_registry_builder_new(nullptr, &b), GMARK_CSS_OK);
  for (const std::string & name : names) {
    GMARK_CSS_Property_Def d;
    std::memset(&d, 0, sizeof d);
    d.name = name.c_str();
    d.grammar = "<length>";
    d.initial = "2px";
    d.computed = GMARK_CSS_COMPUTED_ABSOLUTE_LENGTHS;
    d.override = name == "top";
    ASSERT_EQ(gmark_css_registry_register_property(b, &d, nullptr), GMARK_CSS_OK) << name;
  }
  ASSERT_EQ(gmark_css_registry_freeze(b, &o.r, nullptr), GMARK_CSS_OK);
}

/* The context of a document may be changed for one of another registry: the names are of the value, and the order they were registered in is not. */
TEST(CssVersionHash, IsOfTheNamesAndNotOfTheOrderOrTheContext) {
  Both seen;
  std::vector<std::string> quicks;
  const std::vector<std::vector<std::string>> sets = {{}, {"x-one", "x-two"}, {"x-two", "x-one"}, {"x-one", "x-three"}, {"x-one"}, {"top"}, {"x-one", "top"}, {"top", "x-one"}};
  for (const std::vector<std::string> & names : sets) {
    reg::Owned o;
    ASSERT_NO_FATAL_FAILURE(with_properties(o, names));
    for (int again = 0; again < 2; again++) {
      Context ctx(o.r);
      ASSERT_EQ(ctx.status, GMARK_CSS_OK);
      Style s;
      s.compute(ctx, nullptr);
      ASSERT_EQ(s.status, GMARK_CSS_OK);
      std::string what;
      for (const std::string & n : names) {
        what += n + " ";
      }
      seen.see(s, what);
      quicks.push_back(quick(s));
    }
  }
  for (size_t i = 0; i < quicks.size(); i += 2) {
    EXPECT_EQ(quicks[i], quicks[i + 1]) << i << ": another context of the registry";
  }
  EXPECT_EQ(seen.by_quick.size(), 6u);
}

TEST(CssVersionHash, DigestsAValueOnceForTheStylesThatShareIt) {
  Context ctx(R());
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  Style first, second, third;
  first.compute(ctx, nullptr);
  size_t values = 0;
  const std::string h = quick(first, nullptr, &values);
  EXPECT_GT(values, 100u);
  values = 0;
  EXPECT_EQ(quick(first, nullptr, &values), h);
  EXPECT_EQ(values, 0u) << "the digests are kept";
  second.compute(ctx, nullptr, &first);
  (void)quick(second, nullptr, &values);
  EXPECT_LE(values, 40u) << "what a style shares with its parent and with the initial values is not digested again";
  Block b(R(), "width: 5px");
  third.compute(ctx, &b, &second);
  values = 0;
  EXPECT_NE(quick(third, nullptr, &values), h);
  EXPECT_GE(values, 1u);
  EXPECT_LE(values, 40u);
}

TEST(CssVersionHash, AnEntryPushedIsASequenceOfOneAppended) {
  ASSERT_EQ(css_digest_ready(), GMARK_CSS_OK);
  css_digest pushed, appended;
  std::memset(&pushed, 0, sizeof pushed);
  std::memset(&appended, 0, sizeof appended);
  for (int i = 0; i < 300; i++) {
    unsigned char hash[32];
    for (int k = 0; k < 32; k++) {
      hash[k] = i < 3 ? (i == 0 ? 0xFF : i == 1 ? 0 : (k % 4 == 0 ? 0x7F : 0xFF)) : (unsigned char)(i * 31 + k * 97 + i * k);
    }
    css_digest one;
    css_digest_entry(hash, &one);
    for (int k = 0; k < CSS_DIGEST_LANES; k++) {
      ASSERT_LT(one.lane[k], 2147483647u);
    }
    css_digest_push(&pushed, one.lane);
    css_digest_append(&appended, &one);
    ASSERT_EQ(pushed.n, appended.n);
    ASSERT_EQ(std::memcmp(pushed.lane, appended.lane, sizeof pushed.lane), 0) << i;
  }
}

} // namespace
