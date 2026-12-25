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
 * Shadow trees: the DOM's attach, slot assignment and the flat tree, and declarative shadow roots in the HTML parser.
 */

#include <gtest/gtest.h>

#include <ghoti.io/markup/html.h>

#include <ghoti.io/markup/tree.h>

#include <string>

namespace {

GMARK_Tree_Document * parse(const std::string & html, bool declarative = true) {
  GMARK_HTML_Parse_Options o = gmark_html_parse_options_default();
  o.declarative_shadow_roots = declarative;
  GMARK_Tree_Document * d = nullptr;
  EXPECT_EQ(gmark_html_parse(html.data(), html.size(), &o, &d, nullptr), GMARK_HTML_OK);
  return d;
}

/// The element with the id, in any tree of the document.
GMARK_Tree_Node * by_id(const GMARK_Tree_Node * top, const std::string & id) {
  for (GMARK_Tree_Node * n = gmark_tree_node_first_child(top); n; n = gmark_tree_node_next_sibling(n)) {
    GMARK_Tree_Attribute a;
    if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT) {
      if (gmark_tree_element_get_attribute(n, nullptr, "id", &a) && id == a.value) {
        return n;
      }
      if (GMARK_Tree_Node * r = gmark_tree_element_shadow_root(n)) {
        if (GMARK_Tree_Node * f = by_id(r, id)) {
          return f;
        }
      }
    }
    if (GMARK_Tree_Node * f = by_id(n, id)) {
      return f;
    }
  }
  return nullptr;
}

std::string name_of(const GMARK_Tree_Node * n) {
  if (!n) {
    return "-";
  }
  GMARK_Tree_Attribute a;
  if (gmark_tree_node_kind(n) != GMARK_TREE_KIND_ELEMENT) {
    size_t len = 0;
    const char * t = gmark_tree_node_data(n, &len);
    return "'" + std::string(t ? t : "", len) + "'";
  }
  if (gmark_tree_element_get_attribute(n, nullptr, "id", &a)) {
    return a.value;
  }
  return gmark_tree_element_local_name(n);
}

/// The flat tree below a node, written as name(children).
std::string flat_text(GMARK_Tree_Flat * f, const GMARK_Tree_Node * n) {
  std::string out = name_of(n);
  std::string kids;
  for (GMARK_Tree_Node * c = gmark_tree_flat_first_child(f, n); c; c = gmark_tree_flat_next_sibling(f, c)) {
    EXPECT_EQ(gmark_tree_flat_parent(f, c), n) << name_of(c) << " under " << name_of(n);
    kids += (kids.empty() ? "" : " ") + flat_text(f, c);
  }
  return kids.empty() ? out : out + "(" + kids + ")";
}

const char * const kSlots =
    "<!DOCTYPE html><div id=h><template shadowrootmode=open><slot id=named name=n></slot><p id=in>x</p><slot id=def><i id=fb></i></slot><slot id=again></slot></template>"
    "<b id=b1></b>t<b id=b2 slot=n></b><b id=lost slot=none></b><b id=b3 slot=n></b></div>";

TEST(ShadowTree, AttachRefusesWhatTheDomRefuses) {
  GMARK_Tree_Document * d = parse("<!DOCTYPE html><div id=a></div><ul id=u></ul><x-y id=c></x-y><template id=t></template>");
  GMARK_Tree_Node * root = gmark_tree_document_root(d);
  GMARK_Tree_Node * out = nullptr;
  EXPECT_EQ(gmark_tree_element_attach_shadow(by_id(root, "u"), nullptr, &out), GMARK_TREE_E_STATE);
  EXPECT_EQ(gmark_tree_element_attach_shadow(by_id(root, "t"), nullptr, &out), GMARK_TREE_E_STATE);
  EXPECT_EQ(gmark_tree_element_attach_shadow(root, nullptr, &out), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_element_attach_shadow(by_id(root, "c"), nullptr, &out), GMARK_TREE_OK);
  GMARK_Tree_Node * a = by_id(root, "a");
  ASSERT_EQ(gmark_tree_element_attach_shadow(a, nullptr, &out), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_element_attach_shadow(a, nullptr, nullptr), GMARK_TREE_E_STATE);
  EXPECT_EQ(gmark_tree_element_shadow_root(a), out);
  EXPECT_EQ(gmark_tree_shadow_root_host(out), a);
  EXPECT_EQ(gmark_tree_node_parent(out), nullptr);
  EXPECT_EQ(gmark_tree_element_template_content(a), nullptr);
  EXPECT_EQ(gmark_tree_element_ensure_template_content(a, nullptr), GMARK_TREE_E_STATE);
  EXPECT_EQ(gmark_tree_remove(out), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_node_free(out), GMARK_TREE_E_STATE);
  EXPECT_EQ(gmark_tree_append_child(out, a), GMARK_TREE_E_HIERARCHY) << "a host cannot go into its own shadow tree";
  gmark_tree_document_free(d);
}

TEST(ShadowTree, ACloneTakesTheRootOnlyWhenItIsClonable) {
  GMARK_Tree_Document * d = parse("<!DOCTYPE html><div id=no><template shadowrootmode=open><p></p></template></div>"
                                  "<div id=yes><template shadowrootmode=closed shadowrootclonable><p></p></template></div>");
  GMARK_Tree_Node * root = gmark_tree_document_root(d);
  for (const char * id : {"no", "yes"}) {
    GMARK_Tree_Node * copy = nullptr;
    ASSERT_EQ(gmark_tree_clone(d, by_id(root, id), true, &copy), GMARK_TREE_OK);
    GMARK_Tree_Node * r = gmark_tree_element_shadow_root(copy);
    EXPECT_EQ(r != nullptr, std::string(id) == "yes") << id;
    if (r) {
      GMARK_Tree_Shadow_Options o;
      ASSERT_TRUE(gmark_tree_shadow_root_options(r, &o));
      EXPECT_EQ(o.mode, GMARK_TREE_SHADOW_CLOSED);
      EXPECT_TRUE(o.clonable);
      EXPECT_TRUE(gmark_tree_equal(copy, by_id(root, id)));
    }
    EXPECT_EQ(gmark_tree_node_free(copy), GMARK_TREE_OK);
  }
  gmark_tree_document_free(d);
}

TEST(ShadowTree, TheParserMakesDeclarativeShadowRootsOnlyWhereAllowed) {
  const std::string html = "<!DOCTYPE html><div id=h><template shadowrootmode=open shadowrootserializable><table><tr><td id=c></table><p id=p></template><b id=b></b></div>"
                           "<ul id=u><template id=tu shadowrootmode=open></template></ul>"
                           "<div id=two><template shadowrootmode=open></template><template id=second shadowrootmode=open></template></div>"
                           "<div id=bad><template id=tb shadowrootmode=shut></template></div>";
  GMARK_Tree_Document * d = parse(html);
  GMARK_Tree_Node * root = gmark_tree_document_root(d);
  GMARK_Tree_Node * h = by_id(root, "h");
  GMARK_Tree_Node * r = gmark_tree_element_shadow_root(h);
  ASSERT_NE(r, nullptr);
  EXPECT_EQ(name_of(gmark_tree_node_first_child(h)), "b") << "the template is not in the tree";
  EXPECT_EQ(name_of(gmark_tree_node_first_child(r)), "table");
  EXPECT_EQ(name_of(gmark_tree_node_last_child(r)), "p");
  GMARK_Tree_Shadow_Options o;
  ASSERT_TRUE(gmark_tree_shadow_root_options(r, &o));
  EXPECT_TRUE(o.declarative);
  EXPECT_TRUE(o.serializable);
  EXPECT_NE(by_id(root, "tu"), nullptr) << "a ul is no host";
  EXPECT_NE(by_id(root, "second"), nullptr) << "a host takes one";
  EXPECT_NE(by_id(root, "tb"), nullptr);
  gmark_tree_document_free(d);

  d = parse(html, false);
  EXPECT_EQ(gmark_tree_element_shadow_root(by_id(gmark_tree_document_root(d), "h")), nullptr);
  gmark_tree_document_free(d);
}

TEST(ShadowTree, SlotsTakeTheChildrenByNameAndTheFlatTreeFollows) {
  GMARK_Tree_Document * d = parse(kSlots);
  GMARK_Tree_Node * root = gmark_tree_document_root(d);
  GMARK_Tree_Flat * f = nullptr;
  ASSERT_EQ(gmark_tree_flat_new(d, &f), GMARK_TREE_OK);
  GMARK_Tree_Node * h = by_id(root, "h");
  EXPECT_EQ(flat_text(f, h), "h(named(b2 b3) in('x') def(b1 't') again)");
  EXPECT_EQ(name_of(gmark_tree_flat_assigned_slot(f, by_id(root, "b3"))), "named");
  EXPECT_EQ(gmark_tree_flat_assigned_slot(f, by_id(root, "lost")), nullptr);
  EXPECT_EQ(gmark_tree_flat_parent(f, by_id(root, "lost")), nullptr);
  EXPECT_EQ(gmark_tree_flat_parent(f, by_id(root, "fb")), nullptr) << "fallback that is not shown";
  // a change of the tree is seen: the fallback comes back when the default slot's nodes go
  GMARK_Tree_Node * b1 = by_id(root, "b1");
  ASSERT_EQ(gmark_tree_element_set_attribute(b1, nullptr, nullptr, "slot", "n", 1), GMARK_TREE_OK);
  GMARK_Tree_Node * t = gmark_tree_node_next_sibling(b1);
  ASSERT_EQ(gmark_tree_remove(t), GMARK_TREE_OK);
  EXPECT_EQ(flat_text(f, h), "h(named(b1 b2 b3) in('x') def(fb) again)");
  gmark_tree_flat_free(f);
  gmark_tree_document_free(d);
}

}  // namespace
