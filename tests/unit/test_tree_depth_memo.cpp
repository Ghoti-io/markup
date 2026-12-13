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
 * The depth limit of a tree (GMARK_Tree_Options::max_depth): what an insertion is refused for after any mix of moves and frees is what a count up the parents says, and building a deep
 * chain climbs a number of parents in proportion to its length.
 */

#include <gtest/gtest.h>

#include <vector>

#include <ghoti.io/markup/tree.h>

#include "../../src/tree/tree_internal.h"

namespace {

typedef GMARK_Tree_Node Node;

struct Doc {
  GMARK_Tree_Document * d = nullptr;
  explicit Doc(size_t max_depth) {
    GMARK_Tree_Options o = gmark_tree_options_default();
    o.max_depth = max_depth;
    EXPECT_EQ(gmark_tree_document_new(&o, &d), GMARK_TREE_OK);
  }
  ~Doc() {
    gmark_tree_document_free(d);
  }
  Node * make() {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_element(d, GMARK_TREE_NS_HTML, nullptr, "div", &n), GMARK_TREE_OK);
    return n;
  }
};

size_t depth(const Node * n) {
  size_t k = 0;
  for (; gmark_tree_node_parent(n); n = gmark_tree_node_parent(n)) {
    k++;
  }
  return k;
}

size_t height(const Node * n) {
  size_t best = 0;
  for (const Node * c = gmark_tree_node_first_child(n); c; c = gmark_tree_node_next_sibling(c)) {
    const size_t h = 1 + height(c);
    best = h > best ? h : best;
  }
  return best;
}

bool inside(const Node * n, const Node * top) {
  for (; n; n = gmark_tree_node_parent(n)) {
    if (n == top) {
      return true;
    }
  }
  return false;
}

TEST(TreeDepthLimit, RefusalsAfterMovesAndFreesAreThoseOfACountUpTheParents) {
  for (uint32_t seed = 1; seed <= 20; seed++) {
    const size_t max_depth = 6;
    Doc doc(max_depth);
    uint32_t state = seed;
    const auto next = [&state](uint32_t n) {
      state = state * 1103515245u + 12345u;
      return (state >> 16) % n;
    };
    std::vector<Node *> nodes = {gmark_tree_document_root(doc.d)};
    nodes.push_back(doc.make());
    ASSERT_EQ(gmark_tree_append_child(nodes[0], nodes[1]), GMARK_TREE_OK);
    for (int round = 0; round < 1500; round++) {
      Node * parent = nodes[1 + next(static_cast<uint32_t>(nodes.size() - 1))];
      const uint32_t what = next(10);
      if (what < 5 || nodes.size() < 3) {
        Node * child = doc.make();
        const bool fits = depth(parent) + 1 <= max_depth;
        ASSERT_EQ(gmark_tree_append_child(parent, child) == GMARK_TREE_OK, fits) << seed << " " << round;
        nodes.push_back(child);
        continue;
      }
      const size_t at = 1 + next(static_cast<uint32_t>(nodes.size() - 1));
      Node * x = nodes[at];
      if (what < 8) {
        if (inside(parent, x)) {
          continue;
        }
        const bool fits = depth(parent) + 1 + height(x) <= max_depth;
        ASSERT_EQ(gmark_tree_append_child(parent, x) == GMARK_TREE_OK, fits) << seed << " " << round;
      }
      else if (what == 8) {
        if (gmark_tree_node_parent(x)) {
          ASSERT_EQ(gmark_tree_remove(x), GMARK_TREE_OK);
        }
      }
      else if (!gmark_tree_node_parent(x) && !gmark_tree_node_first_child(x)) {
        ASSERT_EQ(gmark_tree_node_free(x), GMARK_TREE_OK);
        nodes.erase(nodes.begin() + static_cast<long>(at));
      }
    }
  }
}

TEST(TreeDepthLimit, ADepthCountedBeforeAnAncestorLeftIsNotTheDepthAfter) {
  Doc doc(4);
  Node * a = doc.make();
  Node * b = doc.make();
  Node * c = doc.make();
  ASSERT_EQ(gmark_tree_append_child(gmark_tree_document_root(doc.d), a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(a, b), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(b, c), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(c, doc.make()), GMARK_TREE_OK); /* c is at depth 3, and counted */
  ASSERT_EQ(gmark_tree_remove(a), GMARK_TREE_OK);                   /* now 2 */
  ASSERT_EQ(gmark_tree_append_child(c, doc.make()), GMARK_TREE_OK);
  Node * d = doc.make();
  ASSERT_EQ(gmark_tree_append_child(c, d), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(d, doc.make()), GMARK_TREE_OK) << "4 from the top of the detached tree";
}

TEST(TreeDepthLimit, AChainIsBuiltWithOneClimbedParentForEachNode) {
  Doc doc(100000);
  Node * parent = gmark_tree_document_root(doc.d);
  for (size_t i = 0; i < 20000; i++) {
    Node * n = doc.make();
    ASSERT_EQ(gmark_tree_append_child(parent, n), GMARK_TREE_OK);
    Node * t = nullptr;
    ASSERT_EQ(gmark_tree_create_text(doc.d, "x", 1, &t), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_append_child(n, t), GMARK_TREE_OK);
    parent = n;
  }
  EXPECT_LE(doc.d->depth_steps, 3u * 20000);
}

TEST(TreeDepthLimit, AMovedSubtreesHeightIsWorkedOutOnceAndAgainOnlyWhereItChanged) {
  Doc doc(64);
  Node * root = gmark_tree_document_root(doc.d);
  Node * top = doc.make(), * one = doc.make(), * two = doc.make(), * moved = doc.make();
  ASSERT_EQ(gmark_tree_append_child(root, top), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(top, one), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(top, two), GMARK_TREE_OK);
  Node * leaf = nullptr;
  for (int i = 0; i < 1000; i++) { /* 3001 nodes, four levels */
    Node * a = doc.make(), * b = doc.make(), * c = doc.make();
    ASSERT_EQ(gmark_tree_append_child(b, c), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_append_child(a, b), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_append_child(moved, a), GMARK_TREE_OK);
    leaf = c;
  }
  ASSERT_EQ(gmark_tree_append_child(one, moved), GMARK_TREE_OK);
  const uint64_t before = doc.d->height_steps;
  for (int i = 0; i < 200; i++) {
    ASSERT_EQ(gmark_tree_append_child(i % 2 ? one : two, moved), GMARK_TREE_OK);
  }
  EXPECT_EQ(doc.d->height_steps - before, 0u) << "its height was worked out at the first move";
  /* 60 more levels below one leaf: the subtree does not fit any more, and the limit says so */
  ASSERT_EQ(gmark_tree_remove(moved), GMARK_TREE_OK);
  Node * deep = leaf;
  for (int i = 0; i < 60; i++) {
    Node * n = doc.make();
    ASSERT_EQ(gmark_tree_append_child(deep, n), GMARK_TREE_OK);
    deep = n;
  }
  const uint64_t again = doc.d->height_steps;
  EXPECT_EQ(gmark_tree_append_child(one, moved), GMARK_TREE_E_LIMIT) << "moved at depth 3 with 63 levels below";
  EXPECT_LE(doc.d->height_steps - again, 70u) << "only what changed and what is above it";
  ASSERT_EQ(gmark_tree_remove(deep), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(one, moved), GMARK_TREE_E_LIMIT) << "one level less is still too many";
  Node * branch = gmark_tree_node_parent(gmark_tree_node_parent(leaf)); /* the child of `moved` above the chain */
  ASSERT_EQ(gmark_tree_remove(branch), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(one, moved), GMARK_TREE_OK) << "the deep chain went with the branch it was in";
}

TEST(TreeDepthLimit, WhatGoesIntoATemplatesContentsCountsInTheHeightAlreadyWorkedOut) {
  Doc doc(8);
  Node * root = gmark_tree_document_root(doc.d);
  Node * holder = doc.make(), * low = holder;
  ASSERT_EQ(gmark_tree_append_child(root, holder), GMARK_TREE_OK);
  for (int i = 0; i < 4; i++) {
    Node * n = doc.make();
    ASSERT_EQ(gmark_tree_append_child(low, n), GMARK_TREE_OK);
    low = n;
  }
  Node * t = nullptr, * outer = doc.make(), * content = nullptr;
  ASSERT_EQ(gmark_tree_create_element(doc.d, GMARK_TREE_NS_HTML, nullptr, "template", &t), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(outer, t), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(holder, outer), GMARK_TREE_OK); /* the height of `outer` is worked out: 1 */
  ASSERT_EQ(gmark_tree_element_ensure_template_content(t, &content), GMARK_TREE_OK);
  Node * a = doc.make(), * b = doc.make();
  ASSERT_EQ(gmark_tree_append_child(a, b), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(content, a), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(low, outer), GMARK_TREE_E_LIMIT) << "depth 6, and template, contents, a, b below";
  ASSERT_EQ(gmark_tree_remove(a), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(low, outer), GMARK_TREE_OK) << "template and contents alone fit";
}

}  // namespace
