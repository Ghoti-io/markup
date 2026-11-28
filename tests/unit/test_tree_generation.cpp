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
 * The generation of a Markup document (tree_document.h, gmark_tree_document_generation()): every change of the document advances it and nothing that only reads does, so that a
 * consumer which derives something from the tree can skip its walk when the value is the one it saw. Each mutator of the tree, of an attribute, of a node's data, of a
 * template's content, of a doctype's internal subset and of the document mode is asked in turn; each read, a failed change and a node's recorded location are asked not to advance it.
 */

#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>

namespace {

struct Fixture {
  GMARK_Tree_Document * doc = nullptr;
  Fixture() {
    EXPECT_EQ(gmark_tree_document_new(nullptr, &doc), GMARK_TREE_OK);
  }
  Fixture(const Fixture &) = delete;
  Fixture & operator=(const Fixture &) = delete;
  ~Fixture() {
    gmark_tree_document_free(doc);
  }
  uint64_t gen() const {
    return gmark_tree_document_generation(doc);
  }
  GMARK_Tree_Node * element(const char * name) {
    GMARK_Tree_Node * e = nullptr;
    EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, name, &e), GMARK_TREE_OK);
    return e;
  }
  GMARK_Tree_Node * text(const char * data) {
    GMARK_Tree_Node * t = nullptr;
    EXPECT_EQ(gmark_tree_create_text(doc, data, std::strlen(data), &t), GMARK_TREE_OK);
    return t;
  }
};

TEST(MarkupGeneration, ANullDocumentIsZeroAndANewOneStartsWhereItIs) {
  EXPECT_EQ(gmark_tree_document_generation(nullptr), 0u);
  Fixture f;
  const uint64_t g = f.gen();
  EXPECT_EQ(f.gen(), g) << "reading it changes nothing";
}

TEST(MarkupGeneration, MakingNodesDoesNotChangeTheTreeButLinkingThemDoes) {
  Fixture f;
  const uint64_t g0 = f.gen();
  GMARK_Tree_Node * html = f.element("html");
  GMARK_Tree_Node * t = f.text("x");
  EXPECT_EQ(f.gen(), g0) << "a detached node is not part of the tree";
  ASSERT_EQ(gmark_tree_append_child(gmark_tree_document_root(f.doc), html), GMARK_TREE_OK);
  const uint64_t g1 = f.gen();
  EXPECT_GT(g1, g0);
  ASSERT_EQ(gmark_tree_append_child(html, t), GMARK_TREE_OK);
  const uint64_t g2 = f.gen();
  EXPECT_GT(g2, g1);
  GMARK_Tree_Node * u = f.text("y");
  ASSERT_EQ(gmark_tree_insert_before(html, u, t), GMARK_TREE_OK);
  const uint64_t g3 = f.gen();
  EXPECT_GT(g3, g2);
  GMARK_Tree_Node * w = f.text("z");
  ASSERT_EQ(gmark_tree_replace(u, w), GMARK_TREE_OK);
  const uint64_t g4 = f.gen();
  EXPECT_GT(g4, g3);
  ASSERT_EQ(gmark_tree_remove(w), GMARK_TREE_OK);
  const uint64_t g5 = f.gen();
  EXPECT_GT(g5, g4);
  EXPECT_EQ(gmark_tree_remove(w), GMARK_TREE_OK) << "already detached";
  EXPECT_EQ(f.gen(), g5) << "removing a node that is out of the tree is no change";
  ASSERT_EQ(gmark_tree_node_free(w), GMARK_TREE_OK);
  EXPECT_EQ(f.gen(), g5) << "freeing a node that is out of the tree is no change";
}

TEST(MarkupGeneration, AFragmentsChildrenMovingInAreAChange) {
  Fixture f;
  GMARK_Tree_Node * html = f.element("html");
  ASSERT_EQ(gmark_tree_append_child(gmark_tree_document_root(f.doc), html), GMARK_TREE_OK);
  GMARK_Tree_Node * frag = nullptr;
  ASSERT_EQ(gmark_tree_create_fragment(f.doc, &frag), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(frag, f.text("a")), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(frag, f.text("b")), GMARK_TREE_OK);
  const uint64_t before = f.gen();
  ASSERT_EQ(gmark_tree_append_child(html, frag), GMARK_TREE_OK);
  EXPECT_GT(f.gen(), before);
}

TEST(MarkupGeneration, ARefusedChangeChangesNothing) {
  Fixture f;
  GMARK_Tree_Node * html = f.element("html");
  GMARK_Tree_Node * body = f.element("body");
  ASSERT_EQ(gmark_tree_append_child(gmark_tree_document_root(f.doc), html), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(html, body), GMARK_TREE_OK);
  const uint64_t before = f.gen();
  EXPECT_NE(gmark_tree_append_child(body, html), GMARK_TREE_OK) << "an ancestor into its descendant";
  EXPECT_NE(gmark_tree_append_child(body, gmark_tree_document_root(f.doc)), GMARK_TREE_OK);
  EXPECT_NE(gmark_tree_node_free(body), GMARK_TREE_OK) << "a node in the tree is not freed";
  EXPECT_NE(gmark_tree_element_set_attribute(body, nullptr, nullptr, "", "v", 1), GMARK_TREE_OK);
  EXPECT_EQ(f.gen(), before);
}

TEST(MarkupGeneration, AttributesAndDataAreChanges) {
  Fixture f;
  GMARK_Tree_Node * e = f.element("div");
  GMARK_Tree_Node * t = f.text("one");
  ASSERT_EQ(gmark_tree_append_child(gmark_tree_document_root(f.doc), e), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(e, t), GMARK_TREE_OK);
  uint64_t g = f.gen();
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "class", "a", 1), GMARK_TREE_OK);
  EXPECT_GT(f.gen(), g) << "a new attribute";
  g = f.gen();
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "class", "b", 1), GMARK_TREE_OK);
  EXPECT_GT(f.gen(), g) << "a new value of an attribute";
  g = f.gen();
  EXPECT_FALSE(gmark_tree_element_remove_attribute(e, nullptr, "id"));
  EXPECT_EQ(f.gen(), g) << "removing an attribute that is not there";
  EXPECT_TRUE(gmark_tree_element_remove_attribute(e, nullptr, "class"));
  EXPECT_GT(f.gen(), g);
  g = f.gen();
  ASSERT_EQ(gmark_tree_node_set_data(t, "two", 3), GMARK_TREE_OK);
  EXPECT_GT(f.gen(), g);
}

TEST(MarkupGeneration, ReadsAndLocationsDoNotChangeIt) {
  Fixture f;
  GMARK_Tree_Node * e = f.element("div");
  ASSERT_EQ(gmark_tree_append_child(gmark_tree_document_root(f.doc), e), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "style", "color:red", 9), GMARK_TREE_OK);
  const uint64_t g = f.gen();
  GMARK_Tree_Attribute a;
  EXPECT_TRUE(gmark_tree_element_get_attribute(e, nullptr, "style", &a));
  EXPECT_EQ(gmark_tree_element_attribute_count(e), 1u);
  EXPECT_EQ(gmark_tree_node_child_count(gmark_tree_document_root(f.doc)), 1u);
  char * text = nullptr;
  size_t n = 0;
  ASSERT_EQ(gmark_tree_node_text_content(e, nullptr, &text, &n), GMARK_TREE_OK);
  gmark_tree_string_free(nullptr, text);
  GMARK_Tree_Location loc;
  std::memset(&loc, 0, sizeof loc);
  loc.line = 3;
  gmark_tree_node_set_location(e, &loc);
  EXPECT_EQ(gmark_tree_element_set_attribute_location(e, 0, &loc), GMARK_TREE_OK);
  EXPECT_EQ(f.gen(), g) << "where a node came from is not what it is";
}

TEST(MarkupGeneration, ATemplatesContentTheModeAndADoctypeAreChanges) {
  Fixture f;
  GMARK_Tree_Node * tmpl = f.element("template");
  ASSERT_EQ(gmark_tree_append_child(gmark_tree_document_root(f.doc), tmpl), GMARK_TREE_OK);
  uint64_t g = f.gen();
  GMARK_Tree_Node * content = nullptr;
  ASSERT_EQ(gmark_tree_element_ensure_template_content(tmpl, &content), GMARK_TREE_OK);
  EXPECT_GT(f.gen(), g) << "the content is made";
  g = f.gen();
  ASSERT_EQ(gmark_tree_element_ensure_template_content(tmpl, &content), GMARK_TREE_OK);
  EXPECT_EQ(f.gen(), g) << "and asking again is not a change";
  ASSERT_EQ(gmark_tree_append_child(content, f.element("style")), GMARK_TREE_OK);
  EXPECT_GT(f.gen(), g) << "a node into the content";
  g = f.gen();
  const GMARK_Tree_Mode mode = gmark_tree_document_mode(f.doc);
  gmark_tree_document_set_mode(f.doc, mode);
  EXPECT_EQ(f.gen(), g) << "the mode it has";
  gmark_tree_document_set_mode(f.doc, mode == GMARK_TREE_MODE_QUIRKS ? GMARK_TREE_MODE_NO_QUIRKS : GMARK_TREE_MODE_QUIRKS);
  EXPECT_GT(f.gen(), g) << "another mode (quirks change what a selector matches)";
  g = f.gen();
  GMARK_Tree_Node * dt = nullptr;
  ASSERT_EQ(gmark_tree_create_doctype(f.doc, "root", nullptr, nullptr, &dt), GMARK_TREE_OK);
  EXPECT_EQ(f.gen(), g);
  ASSERT_EQ(gmark_tree_doctype_insert_syntax(dt, 0, GMARK_TREE_DTD_ELEMENT, "<!ELEMENT root ANY>", 19, nullptr), GMARK_TREE_OK);
  EXPECT_GT(f.gen(), g) << "the internal subset";
  g = f.gen();
  EXPECT_NE(gmark_tree_doctype_insert_syntax(dt, 0, GMARK_TREE_DTD_ELEMENT, "<!ELEMENT", 9, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(f.gen(), g) << "a refused edit";
}

TEST(MarkupGeneration, AParsedDocumentIsAtRestAndAnEditAdvancesIt) {
  GMARK_Tree_Document * doc = nullptr;
  const char html[] = "<html><head><style>a{color:red}</style></head><body><p class=x>t</p></body></html>";
  ASSERT_EQ(gmark_html_parse(html, sizeof html - 1, nullptr, &doc, nullptr), GMARK_HTML_OK);
  const uint64_t g = gmark_tree_document_generation(doc);
  EXPECT_EQ(gmark_tree_document_generation(doc), g);
  GMARK_Tree_Node * style = gmark_tree_node_first_child(gmark_tree_node_first_child(gmark_tree_document_element(doc)));
  ASSERT_NE(style, nullptr);
  GMARK_Tree_Node * text = gmark_tree_node_first_child(style);
  ASSERT_NE(text, nullptr);
  ASSERT_EQ(gmark_tree_node_set_data(text, "b{}", 3), GMARK_TREE_OK);
  EXPECT_GT(gmark_tree_document_generation(doc), g);
  gmark_tree_document_free(doc);
}

} // namespace
