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
 * Shadow trees in the cascade: the Markup adapter's shadow callbacks, and the CSSOM binding's scopes, one for each shadow tree.
 */

#include <gtest/gtest.h>

#include <ghoti.io/markup/html.h>

#include "../cssom_markup_test_support.h"

using namespace com;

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

/// A CSSOM document over a shadow page, synced with the shadow trees.
struct Shadowed {
  GMARK_Tree_Document * markup;
  GMARK_CSS_Markup_Adapter * adapter = nullptr;
  GMARK_CSS_Selector_Match_Options mo{};
  std::unique_ptr<Doc> doc;
  GMARK_CSSOM_Markup_Binding * binding = nullptr;
  explicit Shadowed(const std::string & html) : markup(parse(html)) {
    EXPECT_EQ(gmark_css_markup_adapter_new(markup, nullptr, &adapter), GMARK_CSS_OK);
    mo = gmark_css_markup_match_options(adapter);
    doc = std::make_unique<Doc>([&](GMARK_CSSOM_Config & c) {
      c.element_interface = gmark_css_markup_interface(adapter);
      c.match_options = &mo;
      c.tree_version = &gmark_cssom_markup_tree_version;
      c.tree_version_user = markup;
    });
    GMARK_CSSOM_Markup_Options o = gmark_cssom_markup_options_default();
    o.shadow_trees = true;
    EXPECT_EQ(gmark_cssom_markup_binding_new(doc->d, gmark_cssom_document_scope(doc->d), markup, &o, &binding), GMARK_CSS_OK);
    EXPECT_EQ(gmark_cssom_markup_sync(binding, nullptr), GMARK_CSS_OK);
  }
  ~Shadowed() {
    gmark_cssom_markup_binding_free(binding);
    doc.reset();
    gmark_css_markup_adapter_free(adapter);
    gmark_tree_document_free(markup);
  }
  GMARK_Tree_Node * el(const char * id) const {
    return by_id(gmark_tree_document_root(markup), id);
  }
  std::string value(const char * id, const char * property) {
    const GMARK_CSS_Rule_Index * x = nullptr;
    EXPECT_EQ(gmark_cssom_document_index(doc->d, &x), GMARK_CSS_OK);
    GMARK_CSS_Selector_Match_Context * ctx = nullptr;
    EXPECT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(adapter), &mo, &ctx), GMARK_CSS_OK);
    cas::Set set(nullptr);
    EXPECT_EQ(gmark_css_rules_collect(x, ctx, gmark_css_markup_handle(el(id)), nullptr, set.s, nullptr, nullptr), GMARK_CSS_OK);
    cas::Out out(set);
    const std::string v = out.value(property);
    gmark_css_selector_match_context_free(ctx);
    return v;
  }
};

TEST(ShadowStyle, RulesStayInTheirTreeAndCrossByHostSlottedAndPart) {
  Shadowed s("<!DOCTYPE html><style>p{color:red} #h::part(pt){width:1px} #h::part(deep){height:2px}</style>"
             "<div id=h class=c><template shadowrootmode=open><style>:host(.c){margin-top:1px} ::slotted(b){margin-top:2px} p{color:green} slot{width:3px}</style>"
             "<p id=in part=pt></p><slot id=sl></slot><div id=h2 exportparts='inner : deep'><template shadowrootmode=open><i id=far part=inner></i></template></div></template>"
             "<b id=b></b><p id=out></p></div>");
  EXPECT_EQ(s.value("in", "color"), "green");
  EXPECT_EQ(s.value("out", "color"), "red");
  EXPECT_EQ(s.value("h", "margin-top"), "1px");
  EXPECT_EQ(s.value("b", "margin-top"), "2px");
  EXPECT_EQ(s.value("sl", "width"), "3px");
  EXPECT_EQ(s.value("in", "width"), "1px");
  EXPECT_EQ(s.value("far", "height"), "2px");
  const GMARK_CSS_Element_Interface * i = gmark_css_markup_interface(s.adapter);
  EXPECT_EQ(i->inheritance_parent(i->user, s.el("b")), s.el("sl"));
  EXPECT_EQ(i->inheritance_parent(i->user, s.el("in")), s.el("h"));
  EXPECT_EQ(i->parent(i->user, s.el("in")), nullptr);
}

TEST(ShadowStyle, HasSlottedCountsFlattenedNodes) {
  // the outer slot is empty, so the inner slot it is assigned to has nothing after flattening; with fallback it has
  Shadowed s("<!DOCTYPE html><div id=a><template shadowrootmode=open><div id=m><template shadowrootmode=open><style>:has-slotted{width:1px}</style><slot id=e></slot></template>"
             "<slot></slot></div><div id=m2><template shadowrootmode=open><style>:has-slotted{width:1px}</style><slot id=f></slot></template><slot><i></i></slot></div>"
             "<div id=m3><template shadowrootmode=open><style>:has-slotted{width:1px}</style><slot id=own><i></i></slot></template></div></template></div>");
  EXPECT_EQ(s.value("e", "width"), "-");
  EXPECT_EQ(s.value("f", "width"), "1px");
  EXPECT_EQ(s.value("own", "width"), "-") << "a slot showing its own fallback";
}

TEST(ShadowStyle, HasSlottedWithASelectorAsksTheFlattenedSlottedElements) {
  // csswg-drafts pull request 10586; `n` is assigned to a slot of the inner tree through the slot `pass`, whose own fallback counts there
  Shadowed s("<!DOCTYPE html><div id=a><template shadowrootmode=open><div id=m><template shadowrootmode=open>"
             "<style>:has-slotted(.a){width:1px}:has-slotted(*){height:2px}:has-slotted(div + p){margin-top:3px}</style><slot id=in></slot><slot id=own name=x><i class=a></i></slot></template>"
             "<slot id=pass></slot></div><div id=f><template shadowrootmode=open><style>:has-slotted(.a){width:1px}</style><slot id=deep></slot></template><slot name=none><b class=a></b></slot></div>"
             "</template><p></p><p class=a></p></div><div id=t><template shadowrootmode=open><style>:has-slotted(*){height:2px}</style><slot id=text></slot></template>x</div>");
  EXPECT_EQ(s.value("in", "width"), "1px");
  EXPECT_EQ(s.value("in", "height"), "2px");
  EXPECT_EQ(s.value("in", "margin-top"), "-") << "a compound selector only";
  EXPECT_EQ(s.value("own", "width"), "-") << "a slot showing its own fallback";
  EXPECT_EQ(s.value("deep", "width"), "1px") << "the fallback of a slot that is slotted";
  EXPECT_EQ(s.value("text", "height"), "-") << "text is no element";
}

TEST(ShadowStyle, VisitedIsWhatTheCallersHistorySays) {
  GMARK_HTML_Parse_Options po = gmark_html_parse_options_default();
  const char * html = "<a id=a href=\"/seen\">x</a><a id=b href=\"/new\">y</a><i id=c></i>";
  GMARK_Tree_Document * doc = nullptr;
  GMARK_HTML_Result hr;
  ASSERT_EQ(gmark_html_parse(html, strlen(html), &po, &doc, &hr), GMARK_HTML_OK);
  gmark_html_result_free(&hr);
  GMARK_CSS_Markup_Options o = {};
  o.visited = [](void *, const GMARK_Tree_Node * link) {
    GMARK_Tree_Attribute h;
    return gmark_tree_element_get_attribute(link, nullptr, "href", &h) && std::string(h.value, h.value_length) == "/seen";
  };
  GMARK_CSS_Markup_Adapter * ad = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(doc, &o, &ad), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_markup_match_options(ad).visited, GMARK_CSS_VISITED_RESTRICTED);
  const GMARK_CSS_Element_Interface * i = gmark_css_markup_interface(ad);
  const uint64_t links = GMARK_CSS_STATE_LINK | GMARK_CSS_STATE_VISITED;
  GMARK_Tree_Node * body = gmark_tree_node_last_child(gmark_tree_document_element(doc));
  GMARK_Tree_Node * a = gmark_tree_node_first_child(body), * b = gmark_tree_node_next_sibling(a), * c = gmark_tree_node_next_sibling(b);
  EXPECT_EQ(i->state(i->user, a) & links, (uint64_t)GMARK_CSS_STATE_VISITED);
  EXPECT_EQ(i->state(i->user, b) & links, (uint64_t)GMARK_CSS_STATE_LINK);
  EXPECT_EQ(i->state(i->user, c) & links, 0u) << "no link is asked about";
  EXPECT_EQ(i->state(i->user, gmark_tree_node_first_child(a)), 0u) << "a text node, which a painter may ask a style of";
  gmark_css_markup_adapter_free(ad);
  ASSERT_EQ(gmark_css_markup_adapter_new(doc, nullptr, &ad), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_markup_match_options(ad).visited, GMARK_CSS_VISITED_NEVER) << "without a history nothing is visited";
  gmark_css_markup_adapter_free(ad);
  gmark_tree_document_free(doc);
}

TEST(ShadowStyle, TheHostsHasLooksInItsShadowTreeAndTheArgumentOfHostOutside) {
  Shadowed s("<!DOCTYPE html><div id=h><template shadowrootmode=open><style>:host:has(section h1) p{width:1px} :has(>span):host p{height:2px} :host:has(>em) p{margin-top:3px}"
             " :host(:has(>em)) p{margin-left:4px} :host:has(h1) p{margin-right:5px} :has(h1) p{margin-bottom:6px}</style><p id=p></p><span><section><h1></h1></section></span></template><em></em></div>");
  EXPECT_EQ(s.value("p", "width"), "1px");
  EXPECT_EQ(s.value("p", "height"), "2px");
  EXPECT_NE(s.value("p", "margin-top"), "3px") << "the em is the host's child in the outer tree only";
  EXPECT_EQ(s.value("p", "margin-left"), "4px");
  EXPECT_EQ(s.value("p", "margin-right"), "5px");
  EXPECT_NE(s.value("p", "margin-bottom"), "6px") << "`:has()` alone does not name the featureless host";
}

// Against css-shadow-parts, whose part element map holds what is exported, and WPT exportparts-layered.html: Chromium and Firefox match a tree's own parts only.
TEST(ShadowStyle, HostPartDoesNotReachWhatAHostBelowExports) {
  Shadowed s("<!DOCTYPE html><div id=a><template shadowrootmode=open><style>:host::part(out){width:1px}</style><div exportparts='in:out'>"
             "<template shadowrootmode=open><i id=x part=in></i></template></div></template></div>");
  EXPECT_EQ(s.value("x", "width"), "-");
}

TEST(ShadowStyle, ASyncFollowsTheShadowTrees) {
  Shadowed s("<!DOCTYPE html><div id=h><template shadowrootmode=open><style>p{color:green}</style><p id=in></p></template></div><div id=late><p id=q></p></div>");
  GMARK_Tree_Node * r = nullptr;
  ASSERT_EQ(gmark_tree_element_attach_shadow(s.el("late"), nullptr, &r), GMARK_TREE_OK);
  GMARK_Tree_Node * st = make_style(s.markup, "p{color:blue}");
  append(r, st);
  GMARK_Tree_Node * p = make(s.markup, "p");
  set_attr(p, "id", "n");
  append(r, p);
  ASSERT_EQ(gmark_cssom_markup_sync(s.binding, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(s.value("n", "color"), "blue");
  EXPECT_EQ(s.value("in", "color"), "green");
  detach(s.el("h"));
  GMARK_CSSOM_Outcome o{};
  ASSERT_EQ(gmark_cssom_markup_sync(s.binding, &o), GMARK_CSS_OK);
  EXPECT_EQ(o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(s.value("n", "color"), "blue");
}

}  // namespace
