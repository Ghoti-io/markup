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
 * The flat-tree walk of the element interface (css_element.h, `flat_child`): the children it gives are exactly the elements whose `inheritance_parent` is the element, over
 * nested shadow trees, slots, fallback content, a host with no shadow tree and a light child that no slot takes; two defective adapters are each seen by that comparison; and
 * a cyclic, endless or inconsistent answer ends in an error.
 */

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>

#include "../css_synth_tree.h"

namespace {

using synth::Tree;

/// What a planted adapter gets wrong.
enum Defect { SOUND, DROPS_A_SLOTTED_CHILD, GIVES_A_HOST_ITS_LIGHT_CHILD };

/// A flat tree over the synthetic tree, answered twice and independently: upward (`inheritance_parent`) and downward (`flat_child`).
struct Flat {
  Tree tree;
  Defect defect = SOUND;
  size_t calls = 0;
  GMARK_CSS_Element_Interface table;

  int count() const {
    return static_cast<int>(tree.e.size()) - 1;
  }

  bool has_assigned(int slot) const {
    for (int i = 1; i <= count(); i++) {
      if (tree.e[i].slot == slot) {
        return true;
      }
    }
    return false;
  }

  int parent_of(int x) const {
    const synth::El & el = tree.e[x];
    if (el.slot) {
      return el.slot;
    }
    if (el.parent) {
      const synth::El & p = tree.e[el.parent];
      if (p.shadow || (p.name == "slot" && has_assigned(el.parent))) {
        return 0; // a light child no slot takes, or fallback content that is not used: in no flat tree
      }
      return el.parent;
    }
    return el.host; // a top element of a shadow tree, or (0) the document element
  }

  std::vector<int> children_of(int x) const {
    const synth::El & el = tree.e[x];
    std::vector<int> out;
    if (el.shadow) {
      for (int i = 1; i <= count(); i++) {
        if (!tree.e[i].parent && tree.e[i].scope == el.shadow) {
          out.push_back(i);
        }
      }
      if (defect == GIVES_A_HOST_ITS_LIGHT_CHILD && el.first) {
        out.push_back(el.first);
      }
      return out;
    }
    if (el.name == "slot") {
      for (int i = 1; i <= count(); i++) {
        if (tree.e[i].slot == x) {
          out.push_back(i);
        }
      }
      if (!out.empty()) {
        if (defect == DROPS_A_SLOTTED_CHILD) {
          out.pop_back();
        }
        return out;
      }
    }
    for (int c = el.first; c; c = tree.e[c].next) {
      out.push_back(c);
    }
    return out;
  }

  Flat() {
    std::memset(&table, 0, sizeof table);
    table.size = sizeof table;
    table.user = this;
    table.inheritance_parent = [](void * u, GMARK_CSS_Element_Handle h) {
      Flat * f = static_cast<Flat *>(u);
      f->calls++;
      return Tree::H(f->parent_of(Tree::idx(h)));
    };
    table.flat_child = [](void * u, GMARK_CSS_Element_Handle h, GMARK_CSS_Element_Handle previous) -> GMARK_CSS_Element_Handle {
      Flat * f = static_cast<Flat *>(u);
      f->calls++;
      const std::vector<int> kids = f->children_of(Tree::idx(h));
      if (!previous) {
        return kids.empty() ? nullptr : Tree::H(kids[0]);
      }
      const auto it = std::find(kids.begin(), kids.end(), Tree::idx(previous));
      return it == kids.end() || it + 1 == kids.end() ? nullptr : Tree::H(*(it + 1));
    };
  }

  std::string name(int x) const {
    return tree.e[x].id.empty() ? tree.e[x].name : tree.e[x].id;
  }

  /// Every element, both ways: where its flat children and the elements that inherit from it differ.
  std::vector<std::string> disagreements() const {
    std::vector<std::string> out;
    for (int p = 1; p <= count(); p++) {
      std::vector<int> down, up;
      GMARK_CSS_Element_Handle c = nullptr, previous = nullptr;
      for (int guard = 0; guard <= count(); guard++) {
        EXPECT_EQ(gmark_css_element_get_flat_child(&table, Tree::H(p), previous, &c, nullptr), GMARK_CSS_OK);
        if (!c) {
          break;
        }
        down.push_back(Tree::idx(c));
        previous = c;
      }
      for (int i = 1; i <= count(); i++) {
        GMARK_CSS_Element_Handle at = nullptr;
        EXPECT_EQ(gmark_css_element_get_inheritance_parent(&table, Tree::H(i), &at, nullptr), GMARK_CSS_OK);
        if (Tree::idx(at) == p) {
          up.push_back(i);
        }
      }
      std::sort(down.begin(), down.end());
      if (down != up) {
        out.push_back(name(p));
      }
    }
    return out;
  }

  std::string walk(int root, GMARK_CSS_Status expect = GMARK_CSS_OK) {
    struct Seen {
      Flat * f;
      std::string s;
    } seen{this, ""};
    GMARK_CSS_Element_Result r;
    const GMARK_CSS_Status st = gmark_css_element_walk_flat_tree(&table, Tree::H(root), nullptr,
        [](void * u, GMARK_CSS_Element_Handle h) {
          Seen * s = static_cast<Seen *>(u);
          s->s += (s->s.empty() ? "" : " ") + s->f->name(Tree::idx(h));
          return true;
        },
        &seen, &r);
    EXPECT_EQ(st, expect);
    EXPECT_EQ(r.status, st);
    return seen.s;
  }
};

/// A host with two light children for a named slot and one for none, a slot with unused fallback, a slot with used fallback, a nested host whose light child is a slot that is
/// itself assigned (a chain of slots), and a host-less element with a child.
struct Sample {
  Flat f;
  int root, host, a, b, c, plain, kid, wrap, s1, f1, s2, f2, f2a, inner, s3, s4, deep;

  Sample() {
    Tree & t = f.tree;
    root = t.add(0, "html", "root");
    host = t.add(root, "div", "host");
    a = t.add(host, "span", "a");
    b = t.add(host, "span", "b"); // no slot takes it
    c = t.add(host, "span", "c");
    plain = t.add(root, "div", "plain");
    kid = t.add(plain, "em", "kid");
    const int one = t.attach_shadow(host);
    wrap = t.add_in_shadow(one, "div", "wrap");
    s1 = t.add(wrap, "slot", "s1");
    f1 = t.add(s1, "i", "f1"); // fallback not used: s1 has assigned nodes
    s2 = t.add(wrap, "slot", "s2");
    f2 = t.add(s2, "i", "f2"); // fallback used
    f2a = t.add(f2, "b", "f2a");
    inner = t.add(wrap, "div", "inner");
    s3 = t.add(inner, "slot", "s3"); // a light child of `inner`, assigned to a slot of its shadow tree
    const int two = t.attach_shadow(inner);
    s4 = t.add_in_shadow(two, "slot", "s4");
    deep = t.add_in_shadow(two, "p", "deep");
    t.e[a].slot = s1;
    t.e[c].slot = s1;
    t.e[s3].slot = s4;
  }
};

TEST(CssFlatTree, TheChildrenAreExactlyTheElementsThatInheritFromTheElement) {
  Sample s;
  EXPECT_EQ(s.f.disagreements(), std::vector<std::string>{});
  EXPECT_EQ(s.f.walk(s.root), "root host wrap s1 a c s2 f2 f2a inner s4 s3 deep plain kid");
  EXPECT_EQ(s.f.walk(s.wrap), "wrap s1 a c s2 f2 f2a inner s4 s3 deep") << "a walk stays in its subtree";
  EXPECT_EQ(s.f.walk(s.a), "a");
}

TEST(CssFlatTree, ADroppedSlottedChildIsSeenByTheComparison) {
  Sample s;
  s.f.defect = DROPS_A_SLOTTED_CHILD;
  EXPECT_EQ(s.f.disagreements(), (std::vector<std::string>{"s1", "s4"}));
}

TEST(CssFlatTree, ALightChildOfAHostIsSeenByTheComparisonAndStopsTheWalk) {
  Sample s;
  s.f.defect = GIVES_A_HOST_ITS_LIGHT_CHILD;
  EXPECT_EQ(s.f.disagreements(), (std::vector<std::string>{"host", "inner"}));
  s.f.walk(s.root, GMARK_CSS_E_INVALID);
}

bool count_visits(void * user, GMARK_CSS_Element_Handle) {
  ++*static_cast<size_t *>(user);
  return true;
}

TEST(CssFlatTree, AVisitorThatReturnsFalseStopsTheWalk) {
  Sample s;
  size_t n = 0;
  EXPECT_EQ(gmark_css_element_walk_flat_tree(&s.f.table, Tree::H(s.root), nullptr,
                [](void * u, GMARK_CSS_Element_Handle) { return ++*static_cast<size_t *>(u) < 3; }, &n, nullptr),
      GMARK_CSS_OK);
  EXPECT_EQ(n, 3u);
}

TEST(CssFlatTree, ATableWithoutTheCallbackHasNoFlatWalk) {
  Sample s;
  GMARK_CSS_Element_Interface older = s.f.table;
  older.size = offsetof(GMARK_CSS_Element_Interface, flat_child); // a table built before the field
  GMARK_CSS_Element_Interface empty = s.f.table;
  empty.flat_child = nullptr;
  for (const GMARK_CSS_Element_Interface * t : {&older, &empty}) {
    EXPECT_FALSE(gmark_css_element_has(t, GMARK_CSS_ELEMENT_CB_FLAT_CHILD));
    GMARK_CSS_Element_Result r;
    GMARK_CSS_Element_Handle out = nullptr;
    EXPECT_EQ(gmark_css_element_get_flat_child(t, Tree::H(s.root), nullptr, &out, &r), GMARK_CSS_E_UNSUPPORTED);
    EXPECT_STREQ(r.callback, "flat_child");
    size_t n = 0;
    EXPECT_EQ(gmark_css_element_walk_flat_tree(t, Tree::H(s.root), nullptr, count_visits, &n, &r), GMARK_CSS_E_UNSUPPORTED);
    EXPECT_STREQ(r.callback, "flat_child");
    EXPECT_EQ(n, 0u) << "nothing is visited, the root included";
  }
  // the walk goes up by inheritance, so it needs that or the parent
  GMARK_CSS_Element_Interface no_up = s.f.table;
  no_up.inheritance_parent = nullptr;
  GMARK_CSS_Element_Result r;
  size_t n = 0;
  EXPECT_EQ(gmark_css_element_walk_flat_tree(&no_up, Tree::H(s.root), nullptr, count_visits, &n, &r), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_STREQ(r.callback, "parent");
  GMARK_CSS_Element_Handle out = nullptr;
  EXPECT_EQ(gmark_css_element_get_flat_child(&s.f.table, Tree::H(s.root), nullptr, nullptr, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_element_get_flat_child(nullptr, Tree::H(s.root), nullptr, &out, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_element_walk_flat_tree(nullptr, Tree::H(s.root), nullptr, count_visits, &n, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_element_walk_flat_tree(&s.f.table, nullptr, nullptr, count_visits, &n, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_element_walk_flat_tree(&s.f.table, Tree::H(s.root), nullptr, nullptr, &n, nullptr), GMARK_CSS_E_INVALID);
}

/// A table of numbers: the shape of the tree is the two functions.
GMARK_CSS_Element_Interface numbers(GMARK_CSS_Element_Handle (*up)(void *, GMARK_CSS_Element_Handle),
    GMARK_CSS_Element_Handle (*down)(void *, GMARK_CSS_Element_Handle, GMARK_CSS_Element_Handle)) {
  GMARK_CSS_Element_Interface t;
  std::memset(&t, 0, sizeof t);
  t.size = sizeof t;
  t.inheritance_parent = up;
  t.flat_child = down;
  return t;
}

/// A chain 1, 2, 3, ... with no end.
GMARK_CSS_Element_Interface endless_chain() {
  return numbers([](void *, GMARK_CSS_Element_Handle h) { return Tree::H(Tree::idx(h) - 1); },
      [](void *, GMARK_CSS_Element_Handle h, GMARK_CSS_Element_Handle previous) { return previous ? nullptr : Tree::H(Tree::idx(h) + 1); });
}

GMARK_CSS_Status walk(const GMARK_CSS_Element_Interface & t, size_t max_depth, size_t max_elements, size_t * visits) {
  GMARK_CSS_Flat_Walk_Options o;
  std::memset(&o, 0, sizeof o);
  o.max_depth = max_depth;
  o.max_elements = max_elements;
  *visits = 0;
  return gmark_css_element_walk_flat_tree(&t, Tree::H(1), &o, count_visits, visits, nullptr);
}

TEST(CssFlatTree, AnEndlessOrCyclicAnswerEndsInAnError) {
  size_t n = 0;
  EXPECT_EQ(walk(endless_chain(), 0, 0, &n), GMARK_CSS_E_LIMIT_ELEMENTS);
  EXPECT_EQ(n, 100000u) << "the default depth is that of the chain of a computed style";
  EXPECT_EQ(walk(endless_chain(), 50, 0, &n), GMARK_CSS_E_LIMIT_ELEMENTS);
  EXPECT_EQ(n, 50u);
  // 1 and 2 are each other's child, and each other's parent: consistent, and a cycle
  const GMARK_CSS_Element_Interface cycle = numbers([](void *, GMARK_CSS_Element_Handle h) { return Tree::H(3 - Tree::idx(h)); },
      [](void *, GMARK_CSS_Element_Handle h, GMARK_CSS_Element_Handle previous) { return previous ? nullptr : Tree::H(3 - Tree::idx(h)); });
  EXPECT_EQ(walk(cycle, 1000, 0, &n), GMARK_CSS_E_LIMIT_ELEMENTS);
  EXPECT_EQ(n, 1000u);
  // the sibling after 2 is 2 again: only the number of elements bounds it
  const GMARK_CSS_Element_Interface siblings = numbers([](void *, GMARK_CSS_Element_Handle h) { return Tree::H(Tree::idx(h) == 1 ? 0 : 1); },
      [](void *, GMARK_CSS_Element_Handle h, GMARK_CSS_Element_Handle) { return Tree::H(Tree::idx(h) == 1 ? 2 : 0); });
  EXPECT_EQ(walk(siblings, 0, 5000, &n), GMARK_CSS_E_LIMIT_WORK);
  EXPECT_EQ(n, 5000u);
  // a child that does not inherit from the element is not its child
  const GMARK_CSS_Element_Interface liar = numbers([](void *, GMARK_CSS_Element_Handle) { return Tree::H(0); },
      [](void *, GMARK_CSS_Element_Handle, GMARK_CSS_Element_Handle) { return Tree::H(2); });
  EXPECT_EQ(walk(liar, 0, 0, &n), GMARK_CSS_E_INVALID);
  EXPECT_EQ(n, 1u);
}

TEST(CssFlatTree, ALimitIsMetExactlyAndPassedByOne) {
  // 1 has the children 2, 3 and 4; 4 has the child 5
  const GMARK_CSS_Element_Interface t = numbers(
      [](void *, GMARK_CSS_Element_Handle h) {
        static const int up[] = {0, 0, 1, 1, 1, 4};
        return Tree::H(up[Tree::idx(h)]);
      },
      [](void *, GMARK_CSS_Element_Handle h, GMARK_CSS_Element_Handle previous) {
        const int p = Tree::idx(h), at = Tree::idx(previous);
        if (p == 1) {
          return Tree::H(!previous ? 2 : at < 4 ? at + 1 : 0);
        }
        return Tree::H(p == 4 && !previous ? 5 : 0);
      });
  size_t n = 0;
  EXPECT_EQ(walk(t, 3, 5, &n), GMARK_CSS_OK);
  EXPECT_EQ(n, 5u);
  EXPECT_EQ(walk(t, 2, 5, &n), GMARK_CSS_E_LIMIT_ELEMENTS);
  EXPECT_EQ(n, 4u);
  EXPECT_EQ(walk(t, 3, 4, &n), GMARK_CSS_E_LIMIT_WORK);
  EXPECT_EQ(n, 4u);
}

TEST(CssFlatTree, TheCostIsTheSizeOfTheSubtree) {
  for (int depth : {1, 0}) { // a chain, then one parent of many
    Flat f;
    const int root = f.tree.add(0, "r");
    int last = root;
    for (int i = 0; i < 400; i++) {
      last = f.tree.add(depth ? last : root, "e");
    }
    size_t n = 0;
    ASSERT_EQ(gmark_css_element_walk_flat_tree(&f.table, Tree::H(root), nullptr, count_visits, &n, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(n, 401u);
    EXPECT_LE(f.calls, 5 * n) << "a constant number of questions of each element";
  }
}

TEST(CssFlatTree, TheMarkupAdapterGivesItsTreeAsTheFlatTree) {
  const char * text = "<!DOCTYPE html><title>t</title><div id=a><p>one<b>two</b></p><!-- c --><template><i></i></template></div><span></span>";
  GMARK_Tree_Document * document = nullptr;
  ASSERT_EQ(gmark_html_parse(text, std::strlen(text), nullptr, &document, nullptr), GMARK_HTML_OK);
  GMARK_CSS_Markup_Adapter * adapter = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(document, nullptr, &adapter), GMARK_CSS_OK);
  const GMARK_CSS_Element_Interface * iface = gmark_css_markup_interface(adapter);
  struct Seen {
    const GMARK_CSS_Element_Interface * iface;
    std::vector<GMARK_CSS_Element_Handle> all;
  } seen{iface, {}};
  const GMARK_CSS_Element_Handle root = gmark_css_markup_handle(gmark_tree_document_element(document));
  ASSERT_EQ(gmark_css_element_walk_flat_tree(iface, root, nullptr,
                [](void * u, GMARK_CSS_Element_Handle h) {
                  static_cast<Seen *>(u)->all.push_back(h);
                  return true;
                },
                &seen, nullptr),
      GMARK_CSS_OK);
  std::string names;
  for (GMARK_CSS_Element_Handle h : seen.all) {
    GMARK_CSS_String s = {nullptr, 0};
    bool found = false;
    ASSERT_EQ(gmark_css_element_get_local_name(iface, h, &s, &found, nullptr), GMARK_CSS_OK);
    names += std::string(s.data, s.length) + " ";
  }
  EXPECT_EQ(names, "html head title body div p b template span ");
  // both ways, element by element
  for (GMARK_CSS_Element_Handle p : seen.all) {
    std::vector<GMARK_CSS_Element_Handle> down, up;
    GMARK_CSS_Element_Handle c = nullptr, previous = nullptr;
    for (;;) {
      ASSERT_EQ(gmark_css_element_get_flat_child(iface, p, previous, &c, nullptr), GMARK_CSS_OK);
      if (!c) {
        break;
      }
      down.push_back(c);
      previous = c;
    }
    for (GMARK_CSS_Element_Handle e : seen.all) {
      GMARK_CSS_Element_Handle at = nullptr;
      ASSERT_EQ(gmark_css_element_get_inheritance_parent(iface, e, &at, nullptr), GMARK_CSS_OK);
      if (at == p) {
        up.push_back(e);
      }
    }
    EXPECT_EQ(down, up);
  }
  gmark_css_markup_adapter_free(adapter);
  gmark_tree_document_free(document);
}

} // namespace
