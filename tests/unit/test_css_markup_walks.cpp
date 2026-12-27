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

/*
 * The questions of the Markup element interface that an element's ancestors answer (`:lang()`, `:dir()`, `contenteditable`, a disabled `fieldset`, the form of a control, its default
 * button and radio group): the answers against a reading of the HTML Standard written here by walking up, over deep and random trees and after every kind of change of them, and the
 * nodes visited to give them, which grow with the number of elements and not with their number times their depth.
 */

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <ghoti.io/markup/css/css_markup.h>
#include <ghoti.io/markup/tree.h>

#include "../../src/css/css_markup_internal.h"

namespace {

typedef GMARK_Tree_Node Node;

bool has(const Node * n, const char * name) {
  return gmark_tree_element_get_attribute(n, nullptr, name, nullptr);
}

std::string val(const Node * n, const char * name) {
  GMARK_Tree_Attribute a;
  return gmark_tree_element_get_attribute(n, nullptr, name, &a) ? std::string(a.value, a.value_length) : std::string();
}

bool is_el(const Node * n) {
  return n && gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT;
}

bool is(const Node * n, const char * local) {
  return std::strcmp(gmark_tree_element_local_name(n), local) == 0;
}

const Node * up(const Node * n) {
  const Node * p = gmark_tree_node_parent(n);
  return is_el(p) ? p : nullptr;
}

/* ---- the reference: every question answered by walking up (and, for a form, reading all it owns) ------------------ */

const Node * ref_form(const Node * n) {
  for (const Node * p = up(n); p; p = up(p)) {
    if (is(p, "form")) {
      return p;
    }
  }
  return nullptr;
}

bool ref_disabled(const Node * n) {
  if (has(n, "disabled")) {
    return true;
  }
  if (is(n, "option") && up(n) && is(up(n), "optgroup") && has(up(n), "disabled")) {
    return true;
  }
  if (is(n, "optgroup")) {
    return false;
  }
  for (const Node * c = n, * p = up(n); p; c = p, p = up(p)) {
    if (is(p, "fieldset") && has(p, "disabled")) {
      const Node * legend = nullptr;
      for (const Node * k = gmark_tree_node_first_child(p); k && !legend; k = gmark_tree_node_next_sibling(k)) {
        legend = is_el(k) && is(k, "legend") ? k : nullptr;
      }
      if (c != legend) {
        return true;
      }
    }
  }
  return false;
}

bool ref_editable(const Node * n) {
  for (const Node * p = n; p; p = up(p)) {
    if (has(p, "contenteditable")) {
      const std::string v = val(p, "contenteditable");
      if (v.empty() || v == "true") {
        return true;
      }
      if (v == "false") {
        return false;
      }
    }
  }
  return false;
}

std::string ref_lang(const Node * n) {
  for (const Node * p = n; p; p = up(p)) {
    if (has(p, "lang")) {
      return val(p, "lang");
    }
  }
  return "-";
}

bool ref_rtl(const Node * n) {
  for (const Node * p = n; p; p = up(p)) {
    const std::string d = val(p, "dir");
    if (d == "ltr") {
      return false;
    }
    if (d == "rtl") {
      return true;
    }
    if (d == "auto" || is(p, "bdi")) {
      /* the first strong character below: an element with a `dir` of its own is skipped. The texts here are ASCII letters, Hebrew, or digits. */
      std::vector<const Node *> stack;
      for (const Node * c = gmark_tree_node_last_child(p); c; c = gmark_tree_node_previous_sibling(c)) {
        stack.push_back(c);
      }
      while (!stack.empty()) {
        const Node * c = stack.back();
        stack.pop_back();
        if (is_el(c)) {
          const std::string cd = val(c, "dir");
          if (cd == "ltr" || cd == "rtl" || cd == "auto" || is(c, "bdi")) {
            continue;
          }
          for (const Node * k = gmark_tree_node_last_child(c); k; k = gmark_tree_node_previous_sibling(k)) {
            stack.push_back(k);
          }
          continue;
        }
        size_t len = 0;
        const char * s = gmark_tree_node_data(c, &len);
        for (size_t i = 0; s && i < len; i++) {
          const unsigned char ch = static_cast<unsigned char>(s[i]);
          if (ch == 0xD7) {
            return true;
          }
          if ((ch | 32) >= 'a' && (ch | 32) <= 'z') {
            return false;
          }
        }
      }
      return false;
    }
  }
  return false;
}

/* The nodes a form owns, or, for NULL, those no form owns. */
std::vector<const Node *> owned(const Node * root, const Node * form) {
  std::vector<const Node *> out;
  const Node * top = form ? form : root;
  for (const Node * n = gmark_tree_node_next_in_order(top, top, false); n; n = gmark_tree_node_next_in_order(top, n, false)) {
    if (is_el(n) && ref_form(n) == form) {
      out.push_back(n);
    }
  }
  return out;
}

bool ref_default(const Node * root, const Node * n) {
  const Node * form = ref_form(n);
  if (!form) {
    return false;
  }
  for (const Node * k : owned(root, form)) {
    if (is(k, "button")) {
      return k == n;
    }
  }
  return false;
}

bool ref_indeterminate(const Node * root, const Node * n) {
  if (has(n, "checked")) {
    return false;
  }
  const std::string name = val(n, "name");
  if (name.empty()) {
    return true;
  }
  for (const Node * k : owned(root, ref_form(n))) {
    if (is(k, "input") && val(k, "type") == "radio" && has(k, "checked") && val(k, "name") == name) {
      return false;
    }
  }
  return true;
}

/* ---- the trees ------------------------------------------------------------------------------------------------- */

struct Doc {
  GMARK_Tree_Document * d = nullptr;
  Node * body = nullptr;
  std::vector<Node *> elements;
  uint32_t seed = 1;

  Doc() {
    GMARK_Tree_Options o = gmark_tree_options_default();
    o.max_depth = 0;
    EXPECT_EQ(gmark_tree_document_new(&o, &d), GMARK_TREE_OK);
    body = make("body");
    EXPECT_EQ(gmark_tree_append_child(gmark_tree_document_root(d), body), GMARK_TREE_OK);
  }
  ~Doc() {
    gmark_tree_document_free(d);
  }
  uint32_t next(uint32_t n) {
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) % n;
  }
  Node * make(const char * local) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_element(d, GMARK_TREE_NS_HTML, nullptr, local, &n), GMARK_TREE_OK);
    return n;
  }
  void set(Node * n, const char * name, const char * value) {
    EXPECT_EQ(gmark_tree_element_set_attribute(n, nullptr, nullptr, name, value, std::strlen(value)), GMARK_TREE_OK);
  }
  void text(Node * parent, const char * s) {
    Node * t = nullptr;
    EXPECT_EQ(gmark_tree_create_text(d, s, std::strlen(s), &t), GMARK_TREE_OK);
    EXPECT_EQ(gmark_tree_append_child(parent, t), GMARK_TREE_OK);
  }
  void decorate(Node * n) {
    static const char * const attrs[][2] = {{"lang", "fr"}, {"lang", "he"}, {"dir", "rtl"}, {"dir", "ltr"}, {"dir", "auto"}, {"contenteditable", ""}, {"contenteditable", "false"},
        {"disabled", ""}, {"checked", ""}, {"name", "a"}, {"name", "b"}};
    for (int k = 0; k < 2; k++) {
      if (next(3) == 0) {
        const char * const * a = attrs[next(sizeof attrs / sizeof *attrs)];
        set(n, a[0], a[1]);
      }
    }
  }
  /* `count` elements, each under one made shortly before it, so that the tree is deep and branches. */
  void grow(size_t count, const std::vector<const char *> & names) {
    for (size_t i = 0; i < count; i++) {
      Node * parent = elements.empty() ? body : elements[elements.size() - 1 - next(elements.size() < 4 ? elements.size() : 4)];
      Node * n = make(names[next(static_cast<uint32_t>(names.size()))]);
      decorate(n);
      if (is(n, "input")) {
        set(n, "type", "radio");
      }
      EXPECT_EQ(gmark_tree_append_child(parent, n), GMARK_TREE_OK);
      if (next(5) == 0) {
        static const char * const texts[] = {"12", "ab", "\xD7\x90", " "};
        text(n, texts[next(4)]);
      }
      elements.push_back(n);
    }
  }
};

struct Adapter {
  GMARK_CSS_Markup_Adapter * a = nullptr;
  const GMARK_CSS_Element_Interface * i = nullptr;
  explicit Adapter(const Doc & doc, const GMARK_Allocator * alloc = nullptr) {
    GMARK_CSS_Markup_Options o = {};
    o.allocator = alloc;
    EXPECT_EQ(gmark_css_markup_adapter_new(doc.d, &o, &a), GMARK_CSS_OK);
    i = gmark_css_markup_interface(a);
  }
  ~Adapter() {
    gmark_css_markup_adapter_free(a);
  }
  uint64_t state(const Node * n) {
    return i->state(i->user, gmark_css_markup_handle(n));
  }
  std::string lang(const Node * n) {
    GMARK_CSS_String s = {nullptr, 0};
    return i->lang(i->user, gmark_css_markup_handle(n), &s) ? std::string(s.data, s.length) : std::string("-");
  }
  bool rtl(const Node * n) {
    return i->direction(i->user, gmark_css_markup_handle(n)) == GMARK_CSS_DIRECTION_RTL;
  }
};

void check(Adapter & ad, const Doc & doc, const Node * n, const char * what) {
  const Node * root = gmark_tree_document_root(doc.d);
  SCOPED_TRACE(std::string(what) + " <" + gmark_tree_element_local_name(n) + ">");
  const uint64_t st = ad.state(n);
  EXPECT_EQ(ad.lang(n), ref_lang(n));
  EXPECT_EQ(ad.rtl(n), ref_rtl(n));
  if (is(n, "button") || is(n, "input") || is(n, "fieldset")) {
    EXPECT_EQ((st & GMARK_CSS_STATE_DISABLED) != 0, ref_disabled(n));
  }
  if (!is(n, "input")) {
    EXPECT_EQ((st & GMARK_CSS_STATE_READ_WRITE) != 0, ref_editable(n));
  }
  if (is(n, "button")) {
    EXPECT_EQ((st & GMARK_CSS_STATE_DEFAULT) != 0, ref_default(root, n));
  }
  if (is(n, "input") && val(n, "type") == "radio") {
    EXPECT_EQ((st & GMARK_CSS_STATE_INDETERMINATE) != 0, ref_indeterminate(root, n));
  }
}

const std::vector<const char *> kNames = {"div", "span", "form", "fieldset", "legend", "button", "input", "bdi"};

TEST(CssMarkupWalks, AnswersAreThoseOfAWalkToTheRootAndFollowEveryChange) {
  for (uint32_t seed = 1; seed <= 6; seed++) {
    Doc doc;
    doc.seed = seed;
    doc.grow(220, kNames);
    Adapter ad(doc);
    for (int round = 0; round < 40; round++) {
      for (int k = 0; k < 40; k++) {
        check(ad, doc, doc.elements[doc.next(static_cast<uint32_t>(doc.elements.size()))], "asked");
      }
      Node * x = doc.elements[doc.next(static_cast<uint32_t>(doc.elements.size()))];
      switch (doc.next(5)) {
        case 0: doc.decorate(x); break;
        case 1:
          (void)gmark_tree_element_remove_attribute(x, nullptr, "dir");
          (void)gmark_tree_element_remove_attribute(x, nullptr, "lang");
          (void)gmark_tree_element_remove_attribute(x, nullptr, "disabled");
          break;
        case 2: { /* move a subtree to another element (refused when it is below itself) */
          Node * to = doc.elements[doc.next(static_cast<uint32_t>(doc.elements.size()))];
          (void)gmark_tree_append_child(to, x);
          break;
        }
        case 3: doc.text(x, "\xD7\x90"); break;
        default: doc.grow(3, kNames); break;
      }
      /* every element of the changed tree that is still in the document */
      for (size_t k = round % 7; k < doc.elements.size(); k += 7) {
        check(ad, doc, doc.elements[k], "after a change");
      }
      ASSERT_FALSE(HasFailure()) << "seed " << seed << " round " << round;
    }
  }
}

/* A node freed and another made where it was leaves the generation as it was: what was found about the first is not said of the second. */
TEST(CssMarkupWalks, ANodeMadeWhereOneWasFreedStartsFresh) {
  Doc doc;
  Adapter ad(doc);
  for (int k = 0; k < 64; k++) {
    Node * a = doc.make("div");
    doc.set(a, "lang", "fr");
    doc.set(a, "dir", "rtl");
    doc.set(a, "class", "x y");
    EXPECT_EQ(ad.lang(a), "fr");
    EXPECT_TRUE(ad.rtl(a));
    EXPECT_EQ(ad.i->class_count(ad.i->user, gmark_css_markup_handle(a)), 2u);
    ASSERT_EQ(gmark_tree_node_free(a), GMARK_TREE_OK);
    Node * b = doc.make("div");
    EXPECT_EQ(ad.lang(b), "-");
    EXPECT_FALSE(ad.rtl(b));
    EXPECT_EQ(ad.i->class_count(ad.i->user, gmark_css_markup_handle(b)), 0u);
    ASSERT_EQ(gmark_tree_node_free(b), GMARK_TREE_OK);
  }
}

/* A submit button of a form inside a form is the inner one's (the form owner is the nearest ancestor). */
TEST(CssMarkupWalks, AFormOwnsNoneOfWhatAFormInItOwns) {
  Doc doc;
  Node * outer = doc.make("form");
  Node * inner = doc.make("form");
  Node * first = doc.make("button");
  Node * second = doc.make("button");
  Node * radio = doc.make("input");
  Node * checked = doc.make("input");
  for (Node * r : {radio, checked}) {
    doc.set(r, "type", "radio");
    doc.set(r, "name", "n");
  }
  doc.set(checked, "checked", "");
  ASSERT_EQ(gmark_tree_append_child(doc.body, outer), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(outer, inner), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(inner, first), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(inner, checked), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(outer, second), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(outer, radio), GMARK_TREE_OK);
  Adapter ad(doc);
  EXPECT_TRUE(ad.state(second) & GMARK_CSS_STATE_DEFAULT);
  EXPECT_TRUE(ad.state(first) & GMARK_CSS_STATE_DEFAULT);
  EXPECT_TRUE(ad.state(radio) & GMARK_CSS_STATE_INDETERMINATE) << "the checked radio is the inner form's";
  EXPECT_FALSE(ad.state(checked) & GMARK_CSS_STATE_INDETERMINATE);
}

/* Every question of every element of a chain, and of a wide tree of forms and radio groups, visits a number of nodes in proportion to the elements. */
uint64_t steps_for_chain(size_t depth, const std::vector<const char *> & names) {
  Doc doc;
  Node * parent = doc.body;
  for (size_t i = 0; i < depth; i++) {
    Node * n = doc.make(names[i % names.size()]);
    if (is(n, "input")) {
      doc.set(n, "type", "radio");
      doc.set(n, "name", std::to_string(i % 50).c_str());
    }
    if (is(n, "fieldset")) {
      doc.set(n, "disabled", "");
    }
    EXPECT_EQ(gmark_tree_append_child(parent, n), GMARK_TREE_OK);
    doc.elements.push_back(n);
    parent = n;
  }
  Adapter ad(doc);
  for (const Node * n : doc.elements) {
    (void)ad.state(n);
    (void)ad.lang(n);
    (void)ad.rtl(n);
  }
  return css_markup_walk_steps(ad.a);
}

TEST(CssMarkupWalks, TheWorkGrowsWithTheElementsAndNotWithTheirDepth) {
  const std::vector<std::vector<const char *>> shapes = {{"div"}, {"fieldset", "input", "button"}, {"form", "div", "button", "input"}, {"form", "input"}, {"legend", "fieldset", "select"}};
  for (const auto & names : shapes) {
    const uint64_t a = steps_for_chain(1000, names);
    const uint64_t b = steps_for_chain(4000, names);
    SCOPED_TRACE(names[0]);
    EXPECT_GT(a, 0u);
    EXPECT_LE(a, 16u * 1000);
    EXPECT_LE(b, 16u * 4000);
  }
}

TEST(CssMarkupWalks, TheWorkOfManyRadioGroupsAndDirAutoParentsIsLinear) {
  Doc doc;
  std::vector<Node *> parents;
  for (int i = 0; i < 200; i++) { /* more `dir=auto` parents than any fixed-size cache of them, asked about in turn */
    Node * p = doc.make("div");
    doc.set(p, "dir", "auto");
    ASSERT_EQ(gmark_tree_append_child(doc.body, p), GMARK_TREE_OK);
    doc.text(p, "1234567890");
    parents.push_back(p);
  }
  for (int round = 0; round < 10; round++) {
    for (Node * p : parents) {
      Node * n = doc.make("input");
      doc.set(n, "type", "radio");
      doc.set(n, "name", std::to_string(doc.elements.size() % 300).c_str());
      ASSERT_EQ(gmark_tree_append_child(p, n), GMARK_TREE_OK);
      doc.elements.push_back(n);
    }
  }
  Adapter ad(doc);
  for (const Node * n : doc.elements) {
    EXPECT_TRUE(ad.state(n) & GMARK_CSS_STATE_INDETERMINATE);
    EXPECT_FALSE(ad.rtl(n));
  }
  EXPECT_LE(css_markup_walk_steps(ad.a), 8u * (doc.elements.size() + parents.size() * 12));
}

/* The place of each element in a preorder walk, which is what the order of two elements must say. */
void preorder(const Node * n, std::vector<const Node *> & out) {
  if (is_el(n)) {
    out.push_back(n);
  }
  for (const Node * c = gmark_tree_node_first_child(n); c; c = gmark_tree_node_next_sibling(c)) {
    preorder(c, out);
  }
}

TEST(CssMarkupWalks, TheOrderOfTwoElementsIsThatOfTheWalkAndCostsTheLogarithmOfTheDepth) {
  Doc doc;
  std::vector<Node *> made = {doc.body};
  Node * trunk = doc.body;
  for (int i = 0; i < 3000; i++) {
    Node * n = doc.make("div");
    Node * under = i % 3 ? trunk : made[doc.next(static_cast<uint32_t>(made.size()))];
    ASSERT_EQ(gmark_tree_append_child(under, n), GMARK_TREE_OK);
    trunk = i % 3 ? n : trunk;
    made.push_back(n);
  }
  Adapter ad(doc);
  for (int round = 0; round < 3; round++) {
    std::vector<const Node *> walked;
    preorder(doc.body, walked);
    std::map<const Node *, size_t> place;
    for (size_t i = 0; i < walked.size(); i++) {
      place[walked[i]] = i;
    }
    const uint64_t before = css_markup_walk_steps(ad.a);
    for (int k = 0; k < 4000; k++) {
      const Node * a = walked[doc.next(static_cast<uint32_t>(walked.size()))];
      const Node * b = k % 7 ? walked[doc.next(static_cast<uint32_t>(walked.size()))] : a;
      const int want = place[a] < place[b] ? -1 : place[a] > place[b] ? 1 : 0;
      ASSERT_EQ(ad.i->compare_order(ad.i->user, gmark_css_markup_handle(a), gmark_css_markup_handle(b)), want) << round << " " << k;
    }
    /* 2000 levels: each node's lineage and place once, then a logarithm for each question */
    EXPECT_LE(css_markup_walk_steps(ad.a) - before, 4u * walked.size() + 4000u * 80) << round;
    /* moved about: what was kept goes */
    for (int k = 0; k < 40; k++) {
      Node * x = made[1 + doc.next(static_cast<uint32_t>(made.size() - 1))];
      Node * to = made[doc.next(static_cast<uint32_t>(made.size()))];
      (void)gmark_tree_append_child(to, x); /* refused when `to` is inside `x` */
    }
  }
  /* an element of no tree has no order with one of this one */
  Node * loose = doc.make("div");
  EXPECT_EQ(ad.i->compare_order(ad.i->user, gmark_css_markup_handle(loose), gmark_css_markup_handle(doc.body)), 0);
}

/* Without the memory to keep what a walk found, the answers are the same. */
TEST(CssMarkupWalks, AFailedAllocationCostsTimeAndNotTheAnswer) {
  static size_t left;
  GMARK_Allocator alloc = *gmark_allocator_default();
  static const GMARK_Allocator * base;
  base = gmark_allocator_default();
  alloc.malloc_fn = [](void *, size_t n) -> void * { return left ? (left--, base->malloc_fn(base->ctx, n)) : nullptr; };
  alloc.calloc_fn = [](void *, size_t n, size_t m) -> void * { return left ? (left--, base->calloc_fn(base->ctx, n, m)) : nullptr; };
  alloc.realloc_fn = [](void *, void * p, size_t n) -> void * { return left ? (left--, base->realloc_fn(base->ctx, p, n)) : nullptr; };
  Doc doc;
  doc.seed = 7;
  doc.grow(300, kNames);
  /* the adapter and its first table are made or the call says so */
  GMARK_CSS_Markup_Options o = {};
  o.allocator = &alloc;
  GMARK_CSS_Markup_Adapter * none = nullptr;
  left = 1;
  EXPECT_EQ(gmark_css_markup_adapter_new(doc.d, &o, &none), GMARK_CSS_E_OOM);
  for (size_t allowed = 2; allowed <= 9; allowed++) {
    left = allowed;
    Adapter ad(doc, &alloc);
    for (const Node * n : doc.elements) {
      check(ad, doc, n, "short of memory");
    }
    ASSERT_FALSE(HasFailure()) << allowed;
  }
}

}  // namespace

/* HTML, `meta name=color-scheme`: the first element in tree order whose `content` parses as a `color-scheme` value. */
TEST(CssMarkupPageColorSchemes, TheFirstMetaThatParsesIsWhatThePageSupports) {
  const struct {
    const char * content;
    GMARK_CSS_Page_Color_Schemes want;
  } rows[] = {
      {"dark", GMARK_CSS_PAGE_SCHEMES_DARK}, {"LIGHT", GMARK_CSS_PAGE_SCHEMES_LIGHT}, {"light dark", GMARK_CSS_PAGE_SCHEMES_LIGHT_DARK},
      {" dark\tlight ", GMARK_CSS_PAGE_SCHEMES_DARK_LIGHT}, {"only dark", GMARK_CSS_PAGE_SCHEMES_DARK}, {"dark only", GMARK_CSS_PAGE_SCHEMES_DARK},
      {"sepia dark", GMARK_CSS_PAGE_SCHEMES_DARK}, {"normal", GMARK_CSS_PAGE_SCHEMES_NONE},
      /* these do not parse: the meta after them decides */
      {"", GMARK_CSS_PAGE_SCHEMES_LIGHT}, {"only", GMARK_CSS_PAGE_SCHEMES_LIGHT}, {"dark, light", GMARK_CSS_PAGE_SCHEMES_LIGHT},
      {"normal dark", GMARK_CSS_PAGE_SCHEMES_LIGHT}, {"dark only light", GMARK_CSS_PAGE_SCHEMES_LIGHT}, {"inherit", GMARK_CSS_PAGE_SCHEMES_LIGHT},
  };
  for (const auto & row : rows) {
    Doc doc;
    for (const char * content : {row.content, "light"}) {
      Node * m = doc.make("meta");
      doc.set(m, "name", "Color-Scheme");
      doc.set(m, "content", content);
      EXPECT_EQ(gmark_tree_append_child(doc.body, m), GMARK_TREE_OK);
    }
    Adapter a(doc);
    EXPECT_EQ(gmark_css_markup_page_color_schemes(a.a), row.want) << '"' << row.content << '"';
    EXPECT_EQ(gmark_css_markup_page_color_schemes_only(a.a), std::string(row.content) == "only dark" || std::string(row.content) == "dark only")
        << '"' << row.content << '"';
  }
  Doc bare;
  Adapter a(bare);
  EXPECT_EQ(gmark_css_markup_page_color_schemes(a.a), GMARK_CSS_PAGE_SCHEMES_NONE);
  EXPECT_EQ(gmark_css_markup_page_color_schemes(nullptr), GMARK_CSS_PAGE_SCHEMES_NONE);
  EXPECT_FALSE(gmark_css_markup_page_color_schemes_only(a.a));
  EXPECT_FALSE(gmark_css_markup_page_color_schemes_only(nullptr));
}
