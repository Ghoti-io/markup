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
 * The list of pinned specifications (gmark_css_registry_source_count(), gmark_css_registry_source_at(),
 * gmark_css_registry_find_source()).
 *
 * The expectation is read from the pinned data itself, not from a copy of it: every JSON file of ed/css in
 * third_party/css/webref, with this suite's own JSON parser, in a program that shares no code with
 * tools/css/gen-css-tables.py. The list must have one row for each file, in the byte order of the file names, whether or not the
 * file defines a property. A plant that drops one property-less specification from the generated table is seen to fail here
 * (tools/conformance/CSS_REGISTRY_PLANTS, `make check-css-registry-plants`).
 */

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/text/json.h>

#include "../css_registry_test_support.h"

using namespace reg;

namespace {

struct Pinned {
  std::string shortname, title, url;
  uint32_t level = 0;
  size_t properties = 0, atrules = 0, selectors = 0, types = 0;
};

/// The pin's own specification list: one entry for each file of third_party/css/webref/ed/css, in the byte order of the file names.
std::vector<Pinned> read_pin() {
  namespace fs = std::filesystem;
  std::vector<Pinned> out;
  const fs::path dir = "third_party/css/webref/ed/css";
  EXPECT_TRUE(fs::is_directory(dir)) << dir << " is not here; run tools/css/fetch.sh";
  if (!fs::is_directory(dir)) {
    return out;
  }
  for (const auto & entry : fs::directory_iterator(dir)) {
    if (entry.path().extension() != ".json") {
      continue;
    }
    GTEXT_JSON_Error err;
    memset(&err, 0, sizeof(err));
    GTEXT_JSON_Value * root = gtext_json_parse_file(entry.path().string().c_str(), nullptr, &err);
    EXPECT_NE(root, nullptr) << entry.path();
    if (!root) {
      continue;
    }
    auto text = [&](const GTEXT_JSON_Value * o, const char * key) {
      const GTEXT_JSON_Value * v = gtext_json_object_get(o, key, strlen(key));
      const char * s = nullptr;
      size_t n = 0;
      EXPECT_NE(v, nullptr) << key << " of " << entry.path();
      if (!v || gtext_json_get_string(v, &s, &n) != GTEXT_JSON_OK) {
        ADD_FAILURE() << key << " of " << entry.path() << " is not a string";
        return std::string();
      }
      return std::string(s, n);
    };
    auto count = [&](const char * key) {
      const GTEXT_JSON_Value * v = gtext_json_object_get(root, key, strlen(key));
      EXPECT_NE(v, nullptr) << key << " of " << entry.path();
      return v ? gtext_json_array_size(v) : size_t{0};
    };
    Pinned p;
    p.shortname = entry.path().stem().string();
    const GTEXT_JSON_Value * spec = gtext_json_object_get(root, "spec", 4);
    EXPECT_NE(spec, nullptr) << entry.path();
    if (spec) {
      p.title = text(spec, "title");
      p.url = text(spec, "url");
    }
    // the level: the number that ends the last path segment of the address, after a hyphen
    std::string url = p.url;
    while (!url.empty() && url.back() == '/') {
      url.pop_back();
    }
    const std::string segment = url.substr(url.find_last_of('/') + 1);
    const size_t dash = segment.find_last_of('-');
    if (dash != std::string::npos && dash + 1 < segment.size() &&
        std::all_of(segment.begin() + dash + 1, segment.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) {
      p.level = static_cast<uint32_t>(std::stoul(segment.substr(dash + 1)));
    }
    p.properties = count("properties");
    p.atrules = count("atrules");
    p.selectors = count("selectors");
    p.types = count("values");
    out.push_back(p);
    gtext_json_free(root);
  }
  std::sort(out.begin(), out.end(), [](const Pinned & a, const Pinned & b) { return a.shortname < b.shortname; });  // std::string compares bytes, unsigned
  return out;
}

std::string str(const char * s) {
  return s ? s : "<null>";
}

GMARK_CSS_Source_Info source(size_t i) {
  GMARK_CSS_Source_Info info;
  memset(&info, 0, sizeof info);
  EXPECT_TRUE(gmark_css_registry_source_at(i, &info)) << i;
  return info;
}

std::string name_of(const GMARK_CSS_Source_Info & s) {
  return std::string(s.shortname, s.shortname_length);
}

}  // namespace

TEST(CssRegistrySources, TheListIsTheFilesOfThePinnedDataInOrder) {
  const std::vector<Pinned> pin = read_pin();
  ASSERT_GT(pin.size(), 100u) << "the pin holds 122 files; the data was not read";
  ASSERT_EQ(gmark_css_registry_source_count(), pin.size());
  for (size_t i = 0; i < pin.size(); i++) {
    SCOPED_TRACE(pin[i].shortname);
    const GMARK_CSS_Source_Info s = source(i);
    EXPECT_EQ(name_of(s), pin[i].shortname) << "position " << i;
    EXPECT_EQ(s.shortname_length, pin[i].shortname.size());
    EXPECT_EQ(std::string(s.shortname), pin[i].shortname) << "NUL-terminated";
    EXPECT_EQ(str(s.title), pin[i].title);
    EXPECT_EQ(str(s.url), pin[i].url);
    EXPECT_EQ(s.level, pin[i].level);
    EXPECT_EQ(s.property_count, pin[i].properties);
    EXPECT_EQ(s.at_rule_count, pin[i].atrules);
    EXPECT_EQ(s.selector_count, pin[i].selectors);
    EXPECT_EQ(s.type_count, pin[i].types);
  }
}

TEST(CssRegistrySources, SpecificationsThatDefineNoPropertyAreInTheList) {
  const std::vector<Pinned> pin = read_pin();
  for (const char * name : {"css-values", "css-syntax", "css-pseudo", "css-variables", "css-easing", "css-env", "mediaqueries", "selectors"}) {
    SCOPED_TRACE(name);
    GMARK_CSS_Source_Info s;
    ASSERT_TRUE(gmark_css_registry_find_source(name, strlen(name), &s));
    EXPECT_EQ(s.property_count, 0u) << "a specification the property tables cannot show";
    const auto it = std::find_if(pin.begin(), pin.end(), [&](const Pinned & p) { return p.shortname == name; });
    ASSERT_NE(it, pin.end());
    EXPECT_EQ(it->properties, 0u) << "the pinned file says it lists none";
  }
  // the three the layout module check was missing, with what each does hold
  GMARK_CSS_Source_Info values, syntax, pseudo;
  ASSERT_TRUE(gmark_css_registry_find_source("css-values", 10, &values));
  ASSERT_TRUE(gmark_css_registry_find_source("css-syntax", 10, &syntax));
  ASSERT_TRUE(gmark_css_registry_find_source("css-pseudo", 10, &pseudo));
  EXPECT_EQ(values.level, 4u);
  EXPECT_EQ(str(values.url), "https://drafts.csswg.org/css-values-4/");
  EXPECT_GT(values.type_count, 0u);
  EXPECT_EQ(syntax.level, 3u);
  EXPECT_GT(syntax.at_rule_count, 0u);
  EXPECT_EQ(pseudo.level, 4u);
  EXPECT_GT(pseudo.selector_count, 0u);
}

TEST(CssRegistrySources, ASpecificationThatDefinesPropertiesIsInTheListAndItsPropertiesNameIt) {
  GMARK_CSS_Source_Info box;
  ASSERT_TRUE(gmark_css_registry_find_source("css-box", 7, &box));
  EXPECT_GT(box.property_count, 0u);
  EXPECT_EQ(box.level, 4u);
  bool margin_found = false;
  const GMARK_CSS_Registry * r = shared();
  ASSERT_NE(r, nullptr);
  GMARK_CSS_Property_Id id = gmark_css_registry_find_property(r, "margin-top", 10);
  GMARK_CSS_Property_Info info;
  ASSERT_TRUE(id != 0 && gmark_css_registry_property_info(r, id, &info));
  margin_found = info.source && std::string(info.source) == "css-box";
  EXPECT_TRUE(margin_found);
}

TEST(CssRegistrySources, EverySourceTheOtherTablesNameIsInTheList) {
  std::set<std::string> names;
  for (size_t i = 0; i < gmark_css_registry_source_count(); i++) {
    names.insert(name_of(source(i)));
  }
  const GMARK_CSS_Registry * r = shared();
  ASSERT_NE(r, nullptr);
  std::set<std::string> used;
  for (GMARK_CSS_Property_Id id = 1; id <= gmark_css_registry_generated_property_count(); id++) {
    GMARK_CSS_Property_Info info;
    ASSERT_TRUE(gmark_css_registry_property_info(r, id, &info));
    if (info.source) {
      used.insert(info.source);
    }
  }
  for (size_t i = 0; i < gmark_css_registry_type_count(); i++) {
    GMARK_CSS_Type_Info info;
    ASSERT_TRUE(gmark_css_registry_type_at(i, &info));
    if (info.source) {
      used.insert(info.source);
    }
  }
  for (size_t i = 0; i < gmark_css_registry_selector_count(); i++) {
    GMARK_CSS_Selector_Info info;
    ASSERT_TRUE(gmark_css_registry_selector_at(i, &info));
    if (info.source) {
      used.insert(info.source);
    }
  }
  EXPECT_GT(used.size(), 50u);
  size_t supplements = 0;
  for (const std::string & u : used) {
    // what the library adds to the pin names itself so (`(supplement)`, `css-variables-1 (supplement)`): it is not a specification of the pin
    if (u.size() >= 12 && u.compare(u.size() - 12, 12, "(supplement)") == 0) {
      supplements++;
      continue;
    }
    EXPECT_TRUE(names.count(u)) << u << " is the source of an entry and is not in the list";
  }
  EXPECT_GT(supplements, 0u) << "the supplement's entries are the ones the list does not hold";
  // and the list is longer: it holds specifications no entry names (they define a property of no one else's, or none at all)
  EXPECT_GT(names.size(), used.size());
}

TEST(CssRegistrySources, TheOrderIsStrictlyAscendingByBytesAndStable) {
  const size_t n = gmark_css_registry_source_count();
  ASSERT_GT(n, 100u);
  EXPECT_EQ(name_of(source(0)), "CSS") << "upper case sorts before lower case in the byte order";
  EXPECT_EQ(name_of(source(1)), "SVG");
  std::vector<std::string> first;
  for (size_t i = 0; i < n; i++) {
    first.push_back(name_of(source(i)));
  }
  for (size_t i = 1; i < n; i++) {
    EXPECT_LT(first[i - 1], first[i]) << "position " << i;
  }
  // a prefix comes before what it prefixes: the unnumbered level is the series' first file
  const auto at = [&](const std::string & s) { return std::find(first.begin(), first.end(), s) - first.begin(); };
  EXPECT_LT(at("css-anchor-position"), at("css-anchor-position-2"));
  // a second read gives the same rows, string for string and address for address (static data)
  for (size_t i = 0; i < n; i++) {
    const GMARK_CSS_Source_Info a = source(i), b = source(i);
    EXPECT_EQ(a.shortname, b.shortname);
    EXPECT_EQ(a.url, b.url);
    EXPECT_EQ(name_of(a), first[i]);
  }
}

TEST(CssRegistrySources, AnIndexItDoesNotHaveIsFalseAndLeavesTheInfoAlone) {
  const size_t n = gmark_css_registry_source_count();
  GMARK_CSS_Source_Info info;
  memset(&info, 0xA5, sizeof info);
  GMARK_CSS_Source_Info copy = info;
  EXPECT_FALSE(gmark_css_registry_source_at(n, &info));
  EXPECT_FALSE(gmark_css_registry_source_at(n + 1, &info));
  EXPECT_FALSE(gmark_css_registry_source_at(SIZE_MAX, &info));
  EXPECT_EQ(memcmp(&info, &copy, sizeof info), 0);
  EXPECT_FALSE(gmark_css_registry_source_at(0, nullptr));
  EXPECT_TRUE(gmark_css_registry_source_at(n - 1, &info));
  EXPECT_NE(memcmp(&info, &copy, sizeof info), 0);
}

TEST(CssRegistrySources, FindIsExactAndCaseSensitiveAndFindsEveryRow) {
  for (size_t i = 0; i < gmark_css_registry_source_count(); i++) {
    const GMARK_CSS_Source_Info s = source(i);
    GMARK_CSS_Source_Info f;
    memset(&f, 0, sizeof f);
    ASSERT_TRUE(gmark_css_registry_find_source(s.shortname, s.shortname_length, &f)) << s.shortname;
    EXPECT_EQ(f.shortname, s.shortname);
    EXPECT_TRUE(gmark_css_registry_find_source(s.shortname, s.shortname_length, nullptr));
  }
  GMARK_CSS_Source_Info untouched;
  memset(&untouched, 0x5A, sizeof untouched);
  GMARK_CSS_Source_Info copy = untouched;
  EXPECT_FALSE(gmark_css_registry_find_source("CSS-VALUES", 10, &untouched));
  EXPECT_FALSE(gmark_css_registry_find_source("css-value", 9, &untouched));
  EXPECT_FALSE(gmark_css_registry_find_source("css-values-", 11, &untouched));
  EXPECT_FALSE(gmark_css_registry_find_source("css-values-4", 12, &untouched));
  EXPECT_FALSE(gmark_css_registry_find_source("css-values", 9, &untouched)) << "the length is the name's";
  EXPECT_FALSE(gmark_css_registry_find_source("", 0, &untouched));
  EXPECT_FALSE(gmark_css_registry_find_source(nullptr, 3, &untouched));
  EXPECT_FALSE(gmark_css_registry_find_source("zzzz", 4, &untouched));
  EXPECT_FALSE(gmark_css_registry_find_source("A", 1, &untouched));
  EXPECT_EQ(memcmp(&untouched, &copy, sizeof untouched), 0);
  GMARK_CSS_Source_Info svg;
  ASSERT_TRUE(gmark_css_registry_find_source("SVG", 3, &svg));
  EXPECT_EQ(svg.level, 0u);
}

TEST(CssRegistrySources, TheLevelIsTheAddressesAndNotTheShortnames) {
  struct { const char * name; uint32_t level; } rows[] = {
    {"css-values", 4}, {"css-values-5", 5}, {"css-color", 4}, {"css-color-5", 5}, {"css-anchor-position", 1}, {"css-anchor-position-2", 2},
    {"css-viewport", 0}, {"CSS", 0}, {"SVG", 0}, {"fullscreen", 0}, {"css-nav", 1}};
  for (const auto & row : rows) {
    SCOPED_TRACE(row.name);
    GMARK_CSS_Source_Info s;
    ASSERT_TRUE(gmark_css_registry_find_source(row.name, strlen(row.name), &s));
    EXPECT_EQ(s.level, row.level) << str(s.url);
  }
}
