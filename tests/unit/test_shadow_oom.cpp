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
 * Allocation failure and shadow trees: every allocation of the parse of declarative shadow roots, of attaching one, of the flat tree and of a CSSOM sync
 * with shadow scopes is failed in turn. A failure is reported as one (or, for the flat tree, answered without its cache), leaves what it was asked to
 * change consistent, and leaks nothing.
 */

#include <gtest/gtest.h>

#include <ghoti.io/markup/html.h>

#include <string>
#include <vector>

#include "../cssom_markup_test_support.h"
#include "../tree_test_support.h"

using namespace com;

namespace {

const std::string kPage = "<!DOCTYPE html><style>#h::part(pt){width:1px}</style><div id=h><template shadowrootmode=open><style>::slotted(b){width:2px} :host:has(p){height:3px}</style>"
                          "<slot name=a></slot><p part=pt></p><slot></slot><x-a exportparts='in:out'><template shadowrootmode=closed><slot></slot><i part=in></i></template><s></s></x-a></template>"
                          "<b slot=a></b>text<b></b><u slot=none></u></div><section><template shadowrootmode=open><slot><em></em></slot></template><em></em></section>";

void parse(const GMARK_Allocator * al, GMARK_Tree_Document ** out, GMARK_HTML_Status * status) {
  GMARK_HTML_Parse_Options o = gmark_html_parse_options_default();
  o.declarative_shadow_roots = true;
  o.allocator = al;
  *out = nullptr;
  *status = gmark_html_parse(kPage.data(), kPage.size(), &o, out, nullptr);
}

void every_node(const GMARK_Tree_Node * top, std::vector<const GMARK_Tree_Node *> & out) {
  for (const GMARK_Tree_Node * n = gmark_tree_node_first_child(top); n; n = gmark_tree_node_next_sibling(n)) {
    out.push_back(n);
    if (gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT) {
      if (const GMARK_Tree_Node * r = gmark_tree_element_shadow_root(n)) {
        every_node(r, out);
      }
    }
    every_node(n, out);
  }
}

/// Every answer of a flat tree about every node.
std::vector<const void *> answers(GMARK_Tree_Flat * f, const std::vector<const GMARK_Tree_Node *> & nodes) {
  std::vector<const void *> a;
  for (const GMARK_Tree_Node * n : nodes) {
    a.push_back(gmark_tree_flat_assigned_slot(f, n));
    a.push_back(gmark_tree_flat_first_assigned(f, n));
    a.push_back(gmark_tree_flat_next_assigned(f, n));
    a.push_back(gmark_tree_flat_parent(f, n));
    a.push_back(gmark_tree_flat_first_child(f, n));
    a.push_back(gmark_tree_flat_next_sibling(f, n));
  }
  return a;
}

TEST(ShadowOom, TheParseOfDeclarativeShadowRoots) {
  GMARK_Tree_Document * want = nullptr;
  GMARK_HTML_Status ws;
  parse(nullptr, &want, &ws);
  ASSERT_EQ(ws, GMARK_HTML_OK);
  size_t failures = 0;
  for (size_t n = 1; n < 4000; n++) {
    FaultAllocator fa;
    fa.arm(n);
    GMARK_Tree_Document * d = nullptr;
    GMARK_HTML_Status st;
    parse(&fa.alloc, &d, &st);
    const bool fired = fa.failed;
    fa.disarm();
    if (st == GMARK_HTML_OK) {
      EXPECT_TRUE(gmark_tree_equal(gmark_tree_document_root(d), gmark_tree_document_root(want))) << "a parse that says it succeeded after failed allocation " << n;
    }
    else {
      failures++;
      EXPECT_EQ(st, GMARK_HTML_E_OOM) << n;
      EXPECT_EQ(d, nullptr) << n;
    }
    gmark_tree_document_free(d);
    EXPECT_TRUE(fa.live.empty()) << "nothing leaks (" << n << ")";
    EXPECT_EQ(fa.bad_frees, 0u);
    if (!fired) {
      break;
    }
  }
  EXPECT_GT(failures, 0u);
  gmark_tree_document_free(want);
}

TEST(ShadowOom, Attaching) {
  size_t failures = 0;
  for (size_t n = 1; n < 100; n++) {
    FaultAllocator fa;
    bool fired = false;
    {
      GMARK_HTML_Parse_Options o = gmark_html_parse_options_default();
      o.allocator = &fa.alloc;
      GMARK_Tree_Document * d = nullptr;
      const std::string html = "<!DOCTYPE html><div></div>";
      ASSERT_EQ(gmark_html_parse(html.data(), html.size(), &o, &d, nullptr), GMARK_HTML_OK);
      std::vector<const GMARK_Tree_Node *> nodes;
      every_node(gmark_tree_document_root(d), nodes);
      GMARK_Tree_Node * host = const_cast<GMARK_Tree_Node *>(nodes.back());
      GMARK_Tree_Node * root = nullptr;
      fa.arm(n);
      GMARK_Tree_Status st = gmark_tree_element_attach_shadow(host, nullptr, &root);
      fired = fa.failed;
      fa.disarm();
      if (st != GMARK_TREE_OK) {
        failures++;
        EXPECT_EQ(st, GMARK_TREE_E_OOM) << n;
        EXPECT_EQ(gmark_tree_element_shadow_root(host), nullptr) << n;
        EXPECT_EQ(gmark_tree_element_attach_shadow(host, nullptr, &root), GMARK_TREE_OK) << n;
      }
      EXPECT_EQ(gmark_tree_element_shadow_root(host), root) << n;
      EXPECT_EQ(gmark_tree_shadow_root_host(root), host) << n;
      gmark_tree_document_free(d);
    }
    EXPECT_TRUE(fa.live.empty()) << "nothing leaks (" << n << ")";
    if (!fired) {
      break;
    }
  }
  EXPECT_GT(failures, 0u);
}

TEST(ShadowOom, TheFlatTreeAnswersTheSameWithoutMemory) {
  size_t refused = 0;
  for (size_t n = 1; n < 400; n++) {
    FaultAllocator fa;
    bool fired = false;
    {
      GMARK_Tree_Document * d = nullptr;
      GMARK_HTML_Status st;
      parse(&fa.alloc, &d, &st);
      ASSERT_EQ(st, GMARK_HTML_OK);
      std::vector<const GMARK_Tree_Node *> nodes;
      every_node(gmark_tree_document_root(d), nodes);
      GMARK_Tree_Flat * healthy = nullptr;
      ASSERT_EQ(gmark_tree_flat_new(d, &healthy), GMARK_TREE_OK);
      const auto want = answers(healthy, nodes);
      gmark_tree_flat_free(healthy);
      fa.arm(n);
      GMARK_Tree_Flat * f = nullptr;
      const GMARK_Tree_Status made = gmark_tree_flat_new(d, &f);
      if (made != GMARK_TREE_OK) {
        refused++;
        EXPECT_EQ(made, GMARK_TREE_E_OOM) << n;
        EXPECT_EQ(f, nullptr) << n;
      }
      else {
        EXPECT_EQ(answers(f, nodes), want) << "with allocation " << n << " failed";
        EXPECT_EQ(answers(f, nodes), want) << "and afterwards (" << n << ")";
      }
      fired = fa.failed;
      fa.disarm();
      gmark_tree_flat_free(f);
      gmark_tree_document_free(d);
    }
    EXPECT_TRUE(fa.live.empty()) << "nothing leaks (" << n << ")";
    if (!fired) {
      break;
    }
  }
  EXPECT_GT(refused, 0u);
}

TEST(ShadowOom, ASyncWithShadowScopes) {
  size_t failures = 0;
  std::string want;
  for (size_t n = 0; n < 6000; n++) {
    FaultAllocator fa;
    bool fired = false;
    {
      GMARK_CSSOM_Markup_Options o = gmark_cssom_markup_options_default();
      o.shadow_trees = true;
      GMARK_Tree_Document * d = nullptr;
      GMARK_HTML_Status hs;
      parse(&fa.alloc, &d, &hs);
      ASSERT_EQ(hs, GMARK_HTML_OK);
      GMARK_CSS_Markup_Adapter * adapter = nullptr;
      ASSERT_EQ(gmark_css_markup_adapter_new(d, nullptr, &adapter), GMARK_CSS_OK);
      GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(adapter);
      {
        Doc doc(
            [&](GMARK_CSSOM_Config & c) {
              c.element_interface = gmark_css_markup_interface(adapter);
              c.match_options = &mo;
              c.tree_version = &gmark_cssom_markup_tree_version;
              c.tree_version_user = d;
            },
            &fa.alloc);
        GMARK_CSSOM_Markup_Binding * binding = nullptr;
        ASSERT_EQ(gmark_cssom_markup_binding_new(doc.d, gmark_cssom_document_scope(doc.d), d, &o, &binding), GMARK_CSS_OK);
        if (n) {
          fa.arm(n);
        }
        const GMARK_CSS_Status st = gmark_cssom_markup_sync(binding, nullptr);
        fired = fa.failed;
        fa.disarm();
        if (st != GMARK_CSS_OK) {
          failures++;
          EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
          EXPECT_EQ(gmark_cssom_markup_sync(binding, nullptr), GMARK_CSS_OK) << n;
        }
        /* what the page's rules say of its elements, in every tree */
        std::vector<const GMARK_Tree_Node *> nodes;
        every_node(gmark_tree_document_root(d), nodes);
        std::string got;
        const GMARK_CSS_Rule_Index * x = nullptr;
        EXPECT_EQ(gmark_cssom_document_index(doc.d, &x), GMARK_CSS_OK);
        GMARK_CSS_Selector_Match_Context * ctx = nullptr;
        EXPECT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(adapter), &mo, &ctx), GMARK_CSS_OK);
        for (const GMARK_Tree_Node * e : nodes) {
          if (gmark_tree_node_kind(e) != GMARK_TREE_KIND_ELEMENT) {
            continue;
          }
          cas::Set set(nullptr);
          EXPECT_EQ(gmark_css_rules_collect(x, ctx, gmark_css_markup_handle(e), nullptr, set.s, nullptr, nullptr), GMARK_CSS_OK);
          cas::Out out(set);
          got += std::string(gmark_tree_element_local_name(e)) + " " + out.value("width") + " " + out.value("height") + "\n";
        }
        gmark_css_selector_match_context_free(ctx);
        if (!n) {
          want = got;
          EXPECT_NE(want.find("b 2px"), std::string::npos) << want;
        }
        else {
          EXPECT_EQ(got, want) << "after allocation " << n;
        }
        gmark_cssom_markup_binding_free(binding);
      }
      gmark_css_markup_adapter_free(adapter);
      gmark_tree_document_free(d);
    }
    EXPECT_TRUE(fa.live.empty()) << "nothing leaks (" << n << ")";
    EXPECT_EQ(fa.bad_frees, 0u);
    if (n && !fired) {
      break;
    }
  }
  EXPECT_GT(failures, 0u);
}

}  // namespace
