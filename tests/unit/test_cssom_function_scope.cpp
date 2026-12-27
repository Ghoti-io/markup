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
 * The tree-scoped names of `@function` and `@mixin` in a document with shadow trees. CSS Functions and Mixins 1: "The name of a @function rule is a tree-scoped name", "Let function be the
 * result of dereferencing the dashed function's name as a tree-scoped reference", "Due to tree-scoping, the same function name may appear multiple times on the stack while referring to
 * different custom functions"; CSS Shadow Module 1, "Tree-Scoped Names and References": "[tree-scoped names] are associated with the root of the element hosting the stylesheet that the
 * at-rule or property is declared in", "These references implicitly capture a node tree root along with their specified value ... This root reference stays with the tree-scoped reference as
 * it is inherited", and, for a global name, "first search only the tree-scoped names associated with the same root as the tree-scoped reference. If no relevant tree-scoped name is
 * found, and the root is a shadow root, then repeat this search in the root's host's node tree (recursively)".
 *
 * The cases are those of the pinned pages `css/css-mixins/functions/function-shadow.html`, `function-shadow-cache.html`, `function-definition-scope.html` and
 * `css/css-mixins/mixins/mixin-shadow-dom.html`, built on a tree made in memory (tests/css_synth_tree.h), since the Markup library has no shadow roots.
 */

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <map>
#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "../css_registry_test_support.h"
#include "../css_synth_tree.h"
#include "../cssom_computed_test_support.h"
#include "../cssom_document_test_support.h"

using namespace cod;

namespace {

/// A document over a synthetic tree; `shadow()` makes the scope of a shadow root (nested in the scope of the tree its host is in) and `sheet()` puts a sheet in a scope.
struct Sw {
  synth::Tree t;
  GMARK_CSS_Selector_Match_Options mo;
  std::unique_ptr<Doc> doc;
  std::vector<std::unique_ptr<Sheet>> sheets;
  std::vector<std::unique_ptr<Scope>> scopes;
  std::vector<std::pair<int, GMARK_CSSOM_Scope *>> by_tree;   ///< the synthetic tree scope number, the scope made for it
  cc::Layout layout;                                           ///< the animations of the document are all at `layout.now` milliseconds

  explicit Sw(const GMARK_Allocator * alloc = nullptr) {
    /* the flat tree: the top element of a shadow tree inherits from its host */
    t.table.inheritance_parent = [](void * user, GMARK_CSS_Element_Handle h) -> GMARK_CSS_Element_Handle {
      synth::Tree * tree = static_cast<synth::Tree *>(user);
      const synth::El & e = tree->e[synth::Tree::idx(h)];
      return synth::Tree::H(e.parent ? e.parent : e.host);
    };
    /* the siblings of an element are the elements with its parent in its tree scope (the top elements of a shadow tree are siblings of each other) */
    t.table.sibling_index = [](void * user, GMARK_CSS_Element_Handle h) -> size_t {
      synth::Tree * tree = static_cast<synth::Tree *>(user);
      const int me = synth::Tree::idx(h);
      size_t n = 0;
      for (int i = 1; i <= me; i++) {
        n += tree->e[i].parent == tree->e[me].parent && tree->e[i].scope == tree->e[me].scope;
      }
      return n;
    };
    t.table.sibling_count = [](void * user, GMARK_CSS_Element_Handle h) -> size_t {
      synth::Tree * tree = static_cast<synth::Tree *>(user);
      const int me = synth::Tree::idx(h);
      size_t n = 0;
      for (size_t i = 1; i < tree->e.size(); i++) {
        n += tree->e[i].parent == tree->e[me].parent && tree->e[i].scope == tree->e[me].scope;
      }
      return n;
    };
    mo = gmark_css_selector_match_options_default();
    mo.html_document = true;
    layout.timeline = true;
    doc = std::make_unique<Doc>([&](GMARK_CSSOM_Config & c) {
      c.element_interface = &t.table;
      c.match_options = &mo;
      layout.install(c);
    }, alloc);
    EXPECT_EQ(doc->status, alloc ? doc->status : GMARK_CSS_OK);
  }
  /// The shadow root of `host`, its scope nested in the scope of the tree the host is in.
  int shadow(int host) {
    const int tree = t.attach_shadow(host);
    GMARK_CSSOM_Scope * parent = scope_of(t.e[host].scope);
    scopes.push_back(std::make_unique<Scope>(doc->d, synth::Tree::scope_handle(tree), true, parent));
    EXPECT_EQ(scopes.back()->status, GMARK_CSS_OK);
    by_tree.emplace_back(tree, scopes.back()->s);
    return tree;
  }
  GMARK_CSSOM_Scope * scope_of(int tree) const {
    if (tree == 0) {
      return gmark_cssom_document_scope(doc->d);
    }
    for (const auto & p : by_tree) {
      if (p.first == tree) {
        return p.second;
      }
    }
    return nullptr;
  }
  /// An owner sheet of the tree scope (0: the document's), at the end of its list.
  GMARK_CSSOM_Sheet * sheet(int tree, const std::string & text) {
    sheets.push_back(std::make_unique<Sheet>(*doc, text));
    EXPECT_EQ(sheets.back()->status, GMARK_CSS_OK);
    GMARK_CSSOM_Scope * scope = scope_of(tree);
    EXPECT_EQ(gmark_cssom_scope_insert_sheet(scope, sheets.back()->s, gmark_cssom_scope_sheet_count(scope), nullptr), GMARK_CSS_OK);
    return sheets.back()->s;
  }
  /// The value of a property of an element, as getComputedStyle() answers.
  std::string get(int element, const char * property) {
    GMARK_CSSOM_Decl * d = nullptr;
    EXPECT_EQ(gmark_cssom_computed_style(doc->d, synth::Tree::H(element), nullptr, 0, &d), GMARK_CSS_OK);
    cot::Decl owner(d);
    return cot::get(d, property);
  }
};

// "@function works inside shadow": a function a shadow tree defines is its own, and wins over the document's of the same name.
TEST(CssomFunctionScope, AShadowTreeFindsItsOwnFunctionBeforeTheDocumentsOfTheSameName) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int target = w.t.add_in_shadow(sr, "div", "target");
  w.sheet(0, "@function --a() { result: 42px; }");
  w.sheet(sr, "@function --a() { result: 10px; } #target { --actual: --a(); width: --a(); }");
  EXPECT_EQ(w.get(target, "--actual"), "10px");
  EXPECT_EQ(w.get(target, "width"), "10px");
}

// "Looking up document-global function": a name the shadow tree does not define is looked for in the tree of its host.
TEST(CssomFunctionScope, ANameTheShadowTreeDoesNotDefineIsLookedForInTheTreeOfItsHost) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int target = w.t.add_in_shadow(sr, "div", "target");
  w.sheet(0, "@function --a() { result: 42px; }");
  w.sheet(sr, "#target { --actual: --a(); }");
  EXPECT_EQ(w.get(target, "--actual"), "42px");
}

// "@function defined in outer shadow is visible", "Combining functions from various scopes": the search goes up through every shadow tree, one at a time.
TEST(CssomFunctionScope, TheSearchGoesUpThroughEveryEnclosingShadowTree) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int outer = w.shadow(host);
  const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
  const int inner = w.shadow(inner_host);
  const int target = w.t.add_in_shadow(inner, "div", "target");
  w.sheet(0, "@function --a() { result: 42px; }");
  w.sheet(outer, "@function --b() { result: B; }");
  w.sheet(inner, "@function --c() { result: C; } #target { --actual: --a() --b() --c(); }");
  EXPECT_EQ(w.get(target, "--actual"), "42px B C");
}

// "Outer functions can't see inner functions": a function is looked up where it is defined, so what its body calls is the outer tree's, and the same name in the inner tree is another function.
TEST(CssomFunctionScope, AFunctionsBodyIsLookedUpInTheTreeThatDefinedIt) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int outer = w.shadow(host);
  const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
  const int inner = w.shadow(inner_host);
  const int target = w.t.add_in_shadow(inner, "div", "target");
  w.sheet(outer, "@function --b() { result: --c(); } @function --c() { result: 20px; }");
  w.sheet(inner, "@function --c() { result: C; } #target { --actual: --b() --c(); }");
  EXPECT_EQ(w.get(target, "--actual"), "20px C");
}

// The same, through a local variable of the body, and through a parameter default ("parameter defaults resolve names in the definition scope").
TEST(CssomFunctionScope, ALocalVariableAndAParameterDefaultAreLookedUpInTheDefinitionScope) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int outer = w.shadow(host);
  const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
  const int inner = w.shadow(inner_host);
  const int target = w.t.add_in_shadow(inner, "div", "target");
  w.sheet(outer, "@function --b() { --lb: --c(); result: var(--lb); } @function --c() { result: 22px; } @function --d(--p: --c()) { result: var(--p); }");
  w.sheet(inner, "@function --c() { result: C; } @function --e() { --le: --b() --c(); result: var(--le); } #target { --actual: --e(); --dflt: --d(); --given: --d(--c()); }");
  EXPECT_EQ(w.get(target, "--actual"), "22px C");
  EXPECT_EQ(w.get(target, "--dflt"), "22px") << "the default is the outer tree's --c()";
  EXPECT_EQ(w.get(target, "--given"), "C") << "an argument is substituted where the call is";
}

// "Function with same name in different scopes": inner --a calls --b of the outer tree, which calls the outer --a: the two --a are different functions, so nothing is in a cycle.
TEST(CssomFunctionScope, TwoFunctionsOfOneNameInDifferentTreesAreNotACycle) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int outer = w.shadow(host);
  const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
  const int inner = w.shadow(inner_host);
  const int target = w.t.add_in_shadow(inner, "div", "target");
  w.sheet(outer, "@function --a() { result: 24px; } @function --b() { result: --a(); }");
  w.sheet(inner, "@function --a() { result: --b(); } #target { --actual: --a(); }");
  EXPECT_EQ(w.get(target, "--actual"), "24px");
}

// "::part() can not see inner functions": the rule is in the outer tree, so the names it uses are that tree's, though the element is in the inner one.
TEST(CssomFunctionScope, APartRuleUsesTheNamesOfItsOwnTreeAndNotThoseOfTheElement) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int outer = w.shadow(host);
  const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
  const int inner = w.shadow(inner_host);
  const int target = w.t.add_in_shadow(inner, "div", "target");
  w.t.e[target].parts.insert({inner_host, "target"});
  w.sheet(0, "@function --a() { result: 42px; }");
  w.sheet(outer, "@function --b() { result: 14px; } ::part(target) { --actual: --a() --b(); }");
  w.sheet(inner, "@function --a() { result: FAIL-a; } @function --b() { result: FAIL-b; }");
  EXPECT_EQ(w.get(target, "--actual"), "42px 14px");
}

// "::slotted() can see inner functions" and ":host can see inner functions": the rule is in the shadow tree whatever element it matches, so it sees that tree's functions and those above it.
TEST(CssomFunctionScope, ASlottedAndAHostRuleUseTheNamesOfTheShadowTreeThatHoldsThem) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int light = w.t.add(host, "div", "light");
  const int outer = w.shadow(host);
  const int slot = w.t.add_in_shadow(outer, "slot");
  w.t.e[light].slot = slot;
  w.sheet(0, "@function --a() { result: 42px; }");
  w.sheet(outer, "@function --c() { result: 15px; } ::slotted(#light) { --actual: --a() --c(); } :host { --h: --a() --c(); }");
  EXPECT_EQ(w.get(light, "--actual"), "42px 15px");
  EXPECT_EQ(w.get(host, "--h"), "42px 15px");
}

// ":host resolves nested references of an outer-scope function" and "... local var referencing nested function of outer-scope function" (function-shadow.html): a `:host` rule of the shadow tree
// calls a function of the tree above, whose own calls are that tree's.
TEST(CssomFunctionScope, AHostRuleCallsAFunctionOfTheOuterTreeWhoseOwnCallsAreThatTreesToo) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  w.sheet(0, "@function --nested() { result: --leaf(); } @function --leaf() { result: 30px; } @function --viavar() { --tmp: --leaf(); result: var(--tmp); }");
  w.sheet(sr, "@function --leaf() { result: shadow-leaf; } :host { --a: --nested(); --b: --viavar(); --c: --leaf(); }");
  EXPECT_EQ(w.get(host, "--a"), "30px");
  EXPECT_EQ(w.get(host, "--b"), "30px");
  EXPECT_EQ(w.get(host, "--c"), "shadow-leaf") << "the rule is the shadow tree's, so its own call finds the shadow tree's function";
}

// "Tree scope is respected for otherwise identical styles" (function-shadow-cache.html): two shadow trees whose rules look the same but whose functions differ are not answered from one memo.
TEST(CssomFunctionScope, TwoTreesWithIdenticalRulesAreNotAnsweredFromOneCache) {
  Sw w;
  const int host1 = w.t.add(0, "div", "host1");
  const int host2 = w.t.add(0, "div", "host2");
  const int s1 = w.shadow(host1);
  const int s2 = w.shadow(host2);
  const int t1 = w.t.add_in_shadow(s1, "div", "target");
  const int t2 = w.t.add_in_shadow(s2, "div", "target");
  w.sheet(0, "@function --a() { result: 42px; }");
  w.sheet(s1, "@function --a() { result: 10px; } div { width: --a(); }");
  w.sheet(s2, "div { width: --a(); }");
  EXPECT_EQ(w.get(t1, "width"), "10px");
  EXPECT_EQ(w.get(t2, "width"), "42px");
  EXPECT_EQ(w.get(t1, "width"), "10px") << "and again";
}

// "This root reference stays with the tree-scoped reference as it is inherited": a custom property is substituted where it is declared, so what a child in another tree inherits is the value
// the declaring tree's function made, whatever the child's tree defines.
TEST(CssomFunctionScope, AnInheritedCustomPropertyKeepsTheValueItsDeclaringTreeMadeOfTheCall) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int child = w.t.add_in_shadow(sr, "div", "child");
  w.sheet(0, "@function --a() { result: 42px; } #host { --v: --a(); }");
  w.sheet(sr, "@function --a() { result: 10px; } #child { --w: --a(); }");
  EXPECT_EQ(w.get(child, "--w"), "10px");
  EXPECT_EQ(w.get(child, "--v"), "42px") << "inherited from the host, which the document's rule declared";
}

// The attribute stylesheet of an element lives in the shadow tree the element is in.
TEST(CssomFunctionScope, AStyleAttributeUsesTheNamesOfTheTreeItsElementIsIn) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int target = w.t.add_in_shadow(sr, "div", "target");
  w.t.e[target].attrs["style"] = "--actual: --a()";
  const int plain = w.t.add(host, "div", "plain");
  w.t.e[plain].attrs["style"] = "--actual: --a()";
  w.sheet(0, "@function --a() { result: 42px; }");
  w.sheet(sr, "@function --a() { result: 10px; }");
  EXPECT_EQ(w.get(target, "--actual"), "10px");
  EXPECT_EQ(w.get(plain, "--actual"), "42px") << "an element of the document, in the light tree of the same host";
}

// "Cascade layers are scoped to their origin and context": a layer order the shadow tree declares does not decide between the document's rules, nor the other way round.
TEST(CssomFunctionScope, LayersAreTheirTreesOwn) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int target = w.t.add_in_shadow(sr, "div", "target");
  /* the document orders b above a; the shadow tree, a above b: each tree's own order decides among its own rules */
  w.sheet(0, "@layer a, b; @layer b { @function --d() { result: doc-b; } } @layer a { @function --d() { result: doc-a; } } #host { --doc: --d(); }");
  w.sheet(sr, "@layer b, a; @layer b { @function --d() { result: sh-b; } } @layer a { @function --d() { result: sh-a; } } #target { --sh: --d(); }");
  EXPECT_EQ(w.get(host, "--doc"), "doc-b");
  EXPECT_EQ(w.get(target, "--sh"), "sh-a");
}

// A function the document defines is not visible from another shadow tree's function of the same name defined later in the document: one name, one function, in each tree.
TEST(CssomFunctionScope, TheLaterRuleOfATreeWinsOnlyInItsOwnTree) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int target = w.t.add_in_shadow(sr, "div", "target");
  w.sheet(sr, "@function --a() { result: shadow; }");
  w.sheet(0, "@function --a() { result: first; }");
  w.sheet(0, "@function --a() { result: second; } #host { --doc: --a(); }");
  w.sheet(sr, "#target { --sh: --a(); }");
  EXPECT_EQ(w.get(host, "--doc"), "second");
  EXPECT_EQ(w.get(target, "--sh"), "shadow");
}

// The document does not see a shadow tree's functions.
TEST(CssomFunctionScope, TheDocumentDoesNotSeeTheFunctionsOfAShadowTree) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  w.sheet(sr, "@function --only-inside() { result: 1px; }");
  w.sheet(0, "#host { --doc: --only-inside(); }");
  EXPECT_EQ(w.get(host, "--doc"), "");
  GMARK_CSSOM_Document * d = w.doc->d;
  const GMARK_CSS_Function_Set * set = nullptr;
  bool applied = false;
  ASSERT_EQ(gmark_cssom_document_function_rules(d, &set, &applied), GMARK_CSS_OK);
  GMARK_CSS_Function_Info info;
  EXPECT_FALSE(gmark_css_function_find(set, "--only-inside", 13, &info)) << "not the document's";
  ASSERT_TRUE(gmark_css_function_find_in(set, "--only-inside", 13, 1, &info)) << "the shadow tree's";
  EXPECT_EQ(info.context, 1u);
}

// A shadow tree that is moved to another host (reparented) finds the names of its new host's tree.
TEST(CssomFunctionScope, AReparentedShadowTreeFindsTheNamesOfItsNewHostsTree) {
  Sw w;
  const int host1 = w.t.add(0, "div", "host1");
  const int outer = w.shadow(host1);
  const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
  const int inner = w.shadow(inner_host);
  const int target = w.t.add_in_shadow(inner, "div", "target");
  w.sheet(0, "@function --a() { result: document; }");
  w.sheet(outer, "@function --a() { result: outer; }");
  w.sheet(inner, "#target { --actual: --a(); }");
  EXPECT_EQ(w.get(target, "--actual"), "outer");
  ASSERT_EQ(gmark_cssom_scope_reparent(w.scope_of(inner), w.doc->d, gmark_cssom_document_scope(w.doc->d), nullptr), GMARK_CSS_OK);
  gmark_cssom_document_tree_changed(w.doc->d);
  EXPECT_EQ(w.get(target, "--actual"), "document");
}

/* ---- mixins ---------------------------------------------------------------------------------------------------------------------------------------------- */

// mixin-shadow-dom.html: "Style in shadow DOM should have access to outside non-adopted mixins", "...to inside mixins", and "Style outside shadow DOM should _not_ have access to inside mixins":
// the name of a mixin is a tree-scoped name too, so an `@apply` finds the mixin of its own tree and, failing that, of the nearest tree above it.
TEST(CssomMixinScope, AShadowTreeFindsItsOwnMixinsAndThoseOfTheTreesAboveItAndNotTheOtherWayRound) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int outer = w.shadow(host);
  const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
  const int inner = w.shadow(inner_host);
  const int in_doc = w.t.add(host, "p", "in-doc");
  const int in_outer = w.t.add_in_shadow(outer, "p", "in-outer");
  const int in_inner = w.t.add_in_shadow(inner, "p", "in-inner");
  const std::string all = "p { @apply --from-document; @apply --from-outer; @apply --from-inner; }";
  w.sheet(0, "@mixin --from-document { color: red }" + all);
  w.sheet(outer, "@mixin --from-outer { background-color: blue }" + all);
  w.sheet(inner, "@mixin --from-inner { width: 3px }" + all);
  EXPECT_EQ(w.get(in_inner, "color"), "rgb(255, 0, 0)") << "the document's mixin, from two trees down";
  EXPECT_EQ(w.get(in_inner, "background-color"), "rgb(0, 0, 255)") << "the outer tree's";
  EXPECT_EQ(w.get(in_inner, "width"), "3px") << "its own";
  EXPECT_EQ(w.get(in_outer, "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(w.get(in_outer, "background-color"), "rgb(0, 0, 255)");
  EXPECT_EQ(w.get(in_outer, "width"), "auto") << "the inner tree's mixin is not found from above";
  EXPECT_EQ(w.get(in_doc, "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(w.get(in_doc, "background-color"), "rgba(0, 0, 0, 0)") << "a shadow tree's mixin is not found from the document";
  EXPECT_EQ(w.get(in_doc, "width"), "auto");
}

// The mixin of the tree itself is the one an `@apply` of that tree finds, whatever the tree above has by that name.
TEST(CssomMixinScope, AMixinOfOneNameInTwoTreesIsFoundInTheTreeOfTheApply) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int in_doc = w.t.add(host, "p", "in-doc");
  const int in_shadow = w.t.add_in_shadow(sr, "p", "in-shadow");
  w.sheet(0, "@mixin --m { color: red } p { @apply --m }");
  w.sheet(sr, "@mixin --m { color: blue } p { @apply --m }");
  EXPECT_EQ(w.get(in_doc, "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(w.get(in_shadow, "color"), "rgb(0, 0, 255)");
}

/* ---- the tree-counting functions across a shadow boundary -------------------------------------------------------------------------------------------------------- */

// css-values-5: "A tree-counting function is a type of loosely-matched tree-scoped reference ... If the reference fails to match (because the element is, for example, in a descendent shadow tree
// from the stylesheet), the function returns 0. Note: This restriction is to avoid leaking shadow tree information to outer trees." The working group resolved on 1 in its place (w3c/csswg-drafts issue 13736), as
// the page tree-counting/tree-scoped-sibling-function.html asks and both browsers answer (GMARK_CSS_READING_TREE_COUNT_ACROSS_SHADOW), and the element's own numbers are what `:host` and the tree's own rules count.
TEST(CssomSiblingFunctionScope, ARuleOfAnOuterTreeSeesNoSiblingsOfAnElementOfAnInnerOne) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  w.t.add_in_shadow(sr, "div", "a");
  w.t.add_in_shadow(sr, "div", "b");
  const int part = w.t.add_in_shadow(sr, "div", "t1");
  w.t.e[part].parts.insert({host, "p"});
  const int plain = w.t.add_in_shadow(sr, "div", "t2");
  /* the top elements of the shadow tree are siblings of each other: an own-tree rule counts them, and an outer one does not see them */
  w.sheet(0, "#host::part(p) { z-index: sibling-index(); order: sibling-count(); }");
  w.sheet(sr, "#t2 { z-index: sibling-index(); order: sibling-count(); }");
  EXPECT_EQ(w.get(part, "z-index"), "1") << "the reference fails to match: the function returns 1";
  EXPECT_EQ(w.get(part, "order"), "1");
  EXPECT_EQ(w.get(plain, "z-index"), "4") << "an own-tree rule counts: the fourth top element of the shadow tree";
  EXPECT_EQ(w.get(plain, "order"), "4") << "of four";
}

/// The content boxes of the query containers of a test (the document's container interface asks them through a global, as a caller's layout would keep them).
std::map<const void *, GMARK_CSS_Container_Metrics> g_boxes;

bool box_of(void *, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Pseudo, GMARK_CSS_Container_Metrics * out) {
  const auto it = g_boxes.find(element);
  if (it == g_boxes.end()) {
    return false;
  }
  *out = it->second;
  return true;
}

/// A conditions object over the synthetic tree, with the document's container interface and the boxes of `g_boxes`, given to the document.
struct Containers {
  GMARK_CSS_Conditions * conditions = nullptr;
  GMARK_CSSOM_Document * d;
  explicit Containers(Sw & w) : d(w.doc->d) {
    g_boxes.clear();
    GMARK_CSS_Container_Interface ci;
    EXPECT_EQ(gmark_cssom_document_container_interface(d, &ci), GMARK_CSS_OK);
    ci.content_box = &box_of;
    GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
    co.element_interface = &w.t.table;
    co.container = &ci;
    EXPECT_EQ(gmark_css_conditions_new(R(), &co, &conditions), GMARK_CSS_OK);
    EXPECT_EQ(gmark_cssom_document_set_conditions(d, conditions, nullptr), GMARK_CSS_OK);
  }
  ~Containers() {
    gmark_cssom_document_set_conditions(d, nullptr, nullptr);
    gmark_css_conditions_free(conditions);
  }
};

// Conditional 5: "Tree counting functions ... are evaluated against the container element", and Values 5 makes each one a tree-scoped reference of the rule's tree. An `@container` rule of the document that
// reaches an element of a shadow tree through `::part()` finds its container in that shadow tree: the reference fails to match and the function is GMARK_CSS_READING_TREE_COUNT_ACROSS_SHADOW (1), in a size
// feature, a feature that substitutes a `var()`, and a `style()` range alike. A rule of the shadow tree counts the same container (the second top element of its tree), and a rule of the shadow tree whose
// container is in the document above it (the third child of the document's root) counts that one: the reference of an inner tree reaches an outer one.
TEST(CssomSiblingFunctionScope, AContainerQueryCountsTheContainerOnlyFromItsOwnTreeOrATreeBelow) {
  Sw w;
  const int root = w.t.add(0, "div", "root");
  w.t.add(root, "div");
  w.t.add(root, "div");
  const int outer = w.t.add(root, "div", "outer");
  const int host = w.t.add(outer, "div", "host");
  const int sr = w.shadow(host);
  w.t.add_in_shadow(sr, "span");
  const int cx = w.t.add_in_shadow(sr, "div", "cx");
  const int part = w.t.add(cx, "span", "t1");
  w.t.e[part].parts.insert({host, "p"});
  const int inner = w.t.add_in_shadow(sr, "span", "t3");
  Containers c(w);
  g_boxes[synth::Tree::H(cx)] = {300, 100};
  g_boxes[synth::Tree::H(outer)] = {300, 100};
  w.sheet(0, "#outer { container-type: inline-size }\n"
             "@container (width = calc(150px * sibling-index())) { #host::part(p) { --two: yes } }\n"
             "@container (width = calc(300px * sibling-index())) { #host::part(p) { --one: yes } }\n"
             "@container (width = calc(var(--w) * sibling-count())) { #host::part(p) { --one-var: yes } }\n"
             "@container style(calc(1px * sibling-index()) = 1px) { #host::part(p) { --one-style: yes } }\n"
             "@property --n { syntax: \"<integer>\"; inherits: false; initial-value: 7 }\n"
             "@container style(--n: sibling-index()) { #host::part(p) { --one-plain: yes } }\n");
  w.sheet(sr, "#cx { container-type: inline-size; --w: 300px; --n: 1 }\n"
              "@container (width = calc(150px * sibling-index())) { #t1 { --own: yes } }\n"
              "@container style(calc(1px * sibling-count()) = 3px) { #t1 { --own-style: yes } }\n"
              "@container (width = calc(100px * sibling-index())) { #t3 { --outer: yes } }\n");
  EXPECT_EQ(w.get(part, "--two"), "") << "the outer rule does not see the container's index in the shadow tree";
  EXPECT_EQ(w.get(part, "--one"), "yes") << "the reference fails to match: 1";
  EXPECT_EQ(w.get(part, "--one-var"), "yes") << "a feature with var() substituted on the container counts by the rule's tree too";
  EXPECT_EQ(w.get(part, "--one-style"), "yes") << "and so does a style() range operand";
  EXPECT_EQ(w.get(part, "--one-plain"), "yes") << "and a style() feature's value, computed as a declaration on the container";
  EXPECT_EQ(w.get(part, "--own"), "yes") << "the shadow tree's rule counts its own tree: the second top element";
  EXPECT_EQ(w.get(part, "--own-style"), "yes") << "of three";
  EXPECT_EQ(w.get(inner, "--outer"), "yes") << "an inner tree's rule counts a container of the tree above: the third child";
}

// One constructed sheet adopted by two trees is one list: the memo of a container's answer is kept by the tree of the rule, so the answer the shadow tree's copy of the rule gets is not given to the
// document's copy, which reaches the same element and container through `::part()`, or the other way round.
TEST(CssomSiblingFunctionScope, OneSheetAdoptedByTwoTreesAnswersEachTreesContainerQueryByItsOwnTree) {
  Sw w;
  const int root = w.t.add(0, "div", "root");
  const int host = w.t.add(root, "div", "host");
  const int sr = w.shadow(host);
  w.t.add_in_shadow(sr, "span");
  const int cx = w.t.add_in_shadow(sr, "div", "cx");
  const int t1 = w.t.add(cx, "span", "t1");
  w.t.e[t1].parts.insert({host, "p"});
  Containers c(w);
  g_boxes[synth::Tree::H(cx)] = {200, 100};
  Constructed k(*w.doc, "#cx { container-type: inline-size } @container (width = calc(100px * sibling-index())) { #t1 { --own: yes } ::part(p) { --outer: yes } }");
  ASSERT_EQ(k.status, GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_scope_adopted_insert(w.scope_of(sr), k.s, 0, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_scope_adopted_insert(w.scope_of(0), k.s, 0, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.get(t1, "--own"), "yes") << "the shadow tree's copy: the container is its second top element";
  EXPECT_EQ(w.get(t1, "--outer"), "") << "the document's copy counts 1";
}

// A tree-counting function in a container feature asks the element interface for the container's siblings; a table without `sibling_index` fails the read with GMARK_CSS_E_UNSUPPORTED naming it,
// never a guess.
TEST(CssomSiblingFunctionScope, AContainerQueryWithoutTheSiblingCallbackFailsNamingIt) {
  for (const bool count : {false, true}) {
    Sw w;
    const int cx = w.t.add(0, "div", "cx");
    const int t = w.t.add(cx, "span", "t");
    if (count) {
      w.t.table.sibling_count = nullptr;
    }
    else {
      w.t.table.sibling_index = nullptr;
    }
    Containers c(w);
    g_boxes[synth::Tree::H(cx)] = {100, 100};
    w.sheet(0, std::string("#cx { container-type: inline-size } @container (width = calc(100px * ") + (count ? "sibling-count" : "sibling-index") + "())) { #t { --q: yes } }");
    GMARK_CSSOM_Decl * d = nullptr;
    ASSERT_EQ(gmark_cssom_computed_style(w.doc->d, synth::Tree::H(t), nullptr, 0, &d), GMARK_CSS_OK);
    cot::Decl owner(d);
    size_t n = 0;
    EXPECT_EQ(gmark_cssom_decl_length(d, &n), GMARK_CSS_E_UNSUPPORTED) << count;
    GMARK_CSSOM_Computed_Failure f;
    std::memset(&f, 0, sizeof f);
    ASSERT_EQ(gmark_cssom_computed_failure(w.doc->d, &f), GMARK_CSS_OK);
    EXPECT_STREQ(f.callback, count ? "sibling_count" : "sibling_index");
  }
}

/* ---- @keyframes ----------------------------------------------------------------------------------------------------------------------------------------- */

// "The name of @keyframes is a tree-scoped name" (a global name: css-shadow-1 lists @keyframes, referenced by animation-name): a shadow tree's animation finds the `@keyframes` of its own tree first, then
// A name in a keyframe's declaration refers to the tree of the `@keyframes` rule, also once the animated value is the element's: the
// `@position-try` of an animated `position-try-fallbacks` is the shadow tree's (keyframes-tree-scoped-property-with-var.html).
TEST(CssomKeyframesScope, AnAnimatedNameIsLookedUpInTheTreeOfItsKeyframes) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int target = w.t.add_in_shadow(sr, "div", "target");
  w.sheet(0, "@position-try --f { width: 99px }");
  w.sheet(sr, "@position-try --f { width: 10px } @keyframes k { from { position-try-fallbacks: --f } } #target { position: absolute; width: 5px; animation: k 10s step-end; }");
  GMARK_CSS_Computed_Style * style = nullptr;
  ASSERT_EQ(gmark_cssom_document_position_option_style(w.doc->d, synth::Tree::H(target), nullptr, 0, 0, nullptr, &style), GMARK_CSS_OK);
  const GMARK_CSS_Property_Id width = gmark_css_registry_find_property(R(), "width", 5);
  const GMARK_CSS_Value * v = gmark_css_computed_root(style, width);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->number, 10.0);
  gmark_css_computed_free(style);
}

// those of the tree its host is in. The pinned pages css/css-shadow/keyframes-003.html .. 006 and css/css-mixins/functions/function-shadow-animations.html.
TEST(CssomKeyframesScope, ATreesAnimationFindsItsOwnKeyframesBeforeTheTreeAbovesAndNotTheOtherWayRound) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int own = w.t.add_in_shadow(sr, "div", "own");
  const int outer_only = w.t.add_in_shadow(sr, "div", "outer-only");
  const int light = w.t.add(host, "div", "light");
  w.sheet(0, "@keyframes k { from { width: 0px } to { width: 100px } } @keyframes only-outer { from { height: 0px } to { height: 80px } } #light { animation: k 10s linear; }");
  w.sheet(sr, "@keyframes k { from { width: 0px } to { width: 20px } } #own { animation: k 10s linear; } #outer-only { animation: only-outer 10s linear; }");
  w.layout.now = 5000;
  EXPECT_EQ(w.get(own, "width"), "10px") << "the shadow tree's k, not the document's";
  EXPECT_EQ(w.get(outer_only, "height"), "40px") << "a name the shadow tree does not have is the tree above's";
  EXPECT_EQ(w.get(light, "width"), "50px") << "the document's k for an element of the document";
}

// "These references implicitly capture a node tree root ... the root of the element hosting the stylesheet that the property ... is declared in": a `::part()` rule of the outer tree names the outer
// tree's animation, whatever tree its element is in, and a `:host` rule of the shadow tree names the shadow tree's, though its element is in the tree above.
TEST(CssomKeyframesScope, TheTreeOfTheDeclarationAndNotTheTreeOfTheElementDecidesWhichKeyframesAreNamed) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int part = w.t.add_in_shadow(sr, "div", "part");
  w.t.e[part].parts.insert({host, "p"});
  w.sheet(0, "@keyframes k { from { width: 0px } to { width: 100px } } #host::part(p) { animation: k 10s linear; }");
  w.sheet(sr, "@keyframes k { from { width: 0px } to { width: 20px } @keyframes-unused {} } :host { animation: k 10s linear; }");
  w.layout.now = 5000;
  EXPECT_EQ(w.get(part, "width"), "50px") << "the outer rule, the outer tree's keyframes";
  EXPECT_EQ(w.get(host, "width"), "10px") << "the shadow tree's rule, the shadow tree's keyframes, for the host";
}

// "Can animate typed custom property in shadow" (function-shadow-animations.html): the declarations of a keyframe refer to the names of the tree of its `@keyframes` rule, so a `--from()` in it is that tree's.
TEST(CssomKeyframesScope, AFunctionInAKeyframeIsTheFunctionOfTheTreeOfTheKeyframesRule) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int target = w.t.add_in_shadow(sr, "div", "target");
  w.sheet(0, "@function --from() { result: 1000px } @function --to() { result: 2000px }");
  w.sheet(sr, "@keyframes k { from { width: --from() } to { width: --to() } } @function --from() { result: 0px } @function --to() { result: 100px } #target { animation: k 10s linear; }");
  w.layout.now = 4000;
  EXPECT_EQ(w.get(target, "width"), "40px");
  w.layout.now = 9000;
  EXPECT_EQ(w.get(target, "width"), "90px");
}

// The keyframes of a shadow tree are not the document's: an animation of the document that names a shadow tree's keyframes finds none.
TEST(CssomKeyframesScope, TheDocumentDoesNotFindTheKeyframesOfAShadowTree) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  w.sheet(sr, "@keyframes inside { from { width: 0px } to { width: 20px } }");
  w.sheet(0, "#host { animation: inside 10s linear; }");
  w.layout.now = 5000;
  EXPECT_EQ(w.get(host, "width"), "auto");
}

// A shadow tree whose host is in a shadow tree that has no keyframes finds the document's: the search goes up one tree at a time.
TEST(CssomKeyframesScope, TheSearchSkipsATreeThatHasNoKeyframes) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int outer = w.shadow(host);
  const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
  const int inner = w.shadow(inner_host);
  const int target = w.t.add_in_shadow(inner, "div", "target");
  w.sheet(0, "@keyframes k { from { width: 0px } to { width: 100px } }");
  w.sheet(outer, "div { color: red }");
  w.sheet(inner, "#target { animation: k 10s linear; }");
  w.layout.now = 5000;
  EXPECT_EQ(w.get(target, "width"), "50px");
}

/* ---- memory ------------------------------------------------------------------------------------------------------------------------------------------- */

// Every allocation of a document with shadow trees that define functions, mixins and keyframes fails in turn: building the index, the function set with its links, the keyframes sets with theirs, and
// computing the animated style of an element of each tree. The status is out of memory or the right answer, never a wrong one, and nothing is left held.
TEST(CssomFunctionScope, EveryAllocationFailureOfADocumentWithShadowTreesIsAnOutOfMemoryOrTheRightAnswer) {
  auto run = [](const GMARK_Allocator * alloc, std::string * out) {
    Sw w(alloc);
    if (w.doc->status != GMARK_CSS_OK) {
      return false;
    }
    const int host = w.t.add(0, "div", "host");
    const int outer = w.shadow(host);
    const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
    const int inner = w.shadow(inner_host);
    const int target = w.t.add_in_shadow(inner, "p", "target");
    w.sheets.reserve(8);
    auto put = [&](int tree, const std::string & text) {
      w.sheets.push_back(std::make_unique<Sheet>(*w.doc, text));
      GMARK_CSSOM_Scope * scope = w.scope_of(tree);
      return w.sheets.back()->status == GMARK_CSS_OK && scope && gmark_cssom_scope_insert_sheet(scope, w.sheets.back()->s, gmark_cssom_scope_sheet_count(scope), nullptr) == GMARK_CSS_OK;
    };
    if (!put(0, "@function --a() { result: 42px } @mixin --m { color: red } @keyframes k { from { width: 0px } to { width: 100px } }") ||
        !put(outer, "@function --b() { result: --a() } @keyframes j { from { height: 0px } to { height: 10px } }") ||
        !put(inner, "p { @apply --m; --r: --b(); animation: k 10s linear, j 10s linear; }")) {
      return false;
    }
    w.layout.now = 5000;
    GMARK_CSSOM_Decl * d = nullptr;
    if (gmark_cssom_computed_style(w.doc->d, synth::Tree::H(target), nullptr, 0, &d) != GMARK_CSS_OK) {
      return false;
    }
    cot::Decl owner(d);
    *out = cot::get(d, "--r") + "|" + cot::get(d, "color") + "|" + cot::get(d, "width") + "|" + cot::get(d, "height");
    return true;
  };
  FaultAllocator fa;
  std::string want;
  fa.arm(0);
  ASSERT_TRUE(run(&fa.alloc, &want));
  EXPECT_EQ(want, "42px|rgb(255, 0, 0)|50px|5px");
  const size_t total = fa.calls;
  fa.disarm();
  EXPECT_TRUE(fa.live.empty());
  ASSERT_GT(total, 200u);
  size_t failed = 0, answered = 0;
  const size_t stride = total > 600 ? total / 600 : 1;
  for (size_t n = 1; n <= total; n += stride) {
    fa.arm(n);
    std::string got;
    const bool ok = run(&fa.alloc, &got);
    failed += fa.failed;
    if (ok) {
      answered++;
      /* a property read that ran out of memory says so, and the others are the answer */
      std::vector<std::string> g, w2;
      for (const std::string * src : {&got, &want}) {
        std::vector<std::string> & dst = src == &got ? g : w2;
        size_t from = 0;
        for (size_t at; (at = src->find('|', from)) != std::string::npos; from = at + 1) {
          dst.push_back(src->substr(from, at - from));
        }
        dst.push_back(src->substr(from));
      }
      ASSERT_EQ(g.size(), w2.size());
      for (size_t i = 0; i < g.size(); i++) {
        EXPECT_TRUE(g[i] == w2[i] || g[i] == "<out of memory>") << "allocation " << n << " read " << g[i] << " where the answer is " << w2[i];
      }
    }
    fa.disarm();
    EXPECT_TRUE(fa.live.empty()) << "allocation " << n << " left something held";
  }
  EXPECT_GT(failed, 200u);
  EXPECT_GT(answered, 0u);
}

// "A tree-scoped reference ... captures the root of the element hosting the stylesheet that the property is declared in ... This root reference stays with the tree-scoped reference as it is
// inherited" (CSS Shadow Module 1): the computed style says, for each property, the tree scope whose names the value refers to, which is where `font-family` finds its `@font-face`,
// `list-style-type` its `@counter-style`, `font-palette` its `@font-palette-values` and a `color()` its `@color-profile`.
struct Ctx {
  GMARK_CSS_Status status = GMARK_CSS_OK;
  std::map<std::string, uint32_t> of;   ///< the property name -> the context
  GMARK_CSS_Computed_Style * style = nullptr;
  ~Ctx() {
    gmark_css_computed_free(style);
  }
};

static void read_contexts(Sw & w, int element, Ctx & out, std::initializer_list<const char *> names) {
  out.status = gmark_cssom_document_after_change_style(w.doc->d, synth::Tree::H(element), nullptr, 0, &out.style);
  if (out.status != GMARK_CSS_OK || !out.style) {
    return;
  }
  for (const char * n : names) {
    out.of[n] = gmark_css_computed_declaration_context(out.style, reg::find(R(), n));
  }
}

TEST(CssomDeclarationContext, AValueKeepsTheTreeScopeOfTheDeclarationThatGaveItAndInheritsItWithTheValue) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int outer = w.shadow(host);
  const int inner_host = w.t.add_in_shadow(outer, "div", "inner-host");
  const int other = w.t.add_in_shadow(outer, "div", "other");
  const int inner = w.shadow(inner_host);
  const int target = w.t.add_in_shadow(inner, "p", "target");
  const int sibling = w.t.add_in_shadow(inner, "p", "sibling");
  const int part = w.t.add_in_shadow(inner, "span", "part");
  w.t.e[part].parts.insert({inner_host, "label"});
  w.sheet(0, "#host { font-family: docfont; list-style-type: square } ::part(label) { }");
  w.sheet(outer, "#inner-host { font-family: outerfont; font-palette: --outer } #inner-host::part(label) { font-family: partfont; color: color(--prof 1 0 0) }");
  w.sheet(inner, "#target { font-family: innerfont; font-palette: --inner } #sibling { font-family: inherit }");
  const std::initializer_list<const char *> names = {"font-family", "list-style-type", "font-palette", "color", "font-size"};
  Ctx c_host, c_inner_host, c_other, c_target, c_sibling, c_part;
  read_contexts(w, host, c_host, names);
  read_contexts(w, inner_host, c_inner_host, names);
  read_contexts(w, other, c_other, names);
  read_contexts(w, target, c_target, names);
  read_contexts(w, sibling, c_sibling, names);
  read_contexts(w, part, c_part, names);
  for (const Ctx * c : {&c_host, &c_inner_host, &c_other, &c_target, &c_sibling, &c_part}) {
    ASSERT_EQ(c->status, GMARK_CSS_OK);
    ASSERT_NE(c->style, nullptr);
  }
  EXPECT_EQ(c_host.of["font-family"], 0u) << "declared in the document's tree";
  EXPECT_EQ(c_host.of["list-style-type"], 0u);
  const uint32_t outer_ctx = c_inner_host.of["font-family"];
  const uint32_t inner_ctx = c_target.of["font-family"];
  EXPECT_NE(outer_ctx, 0u) << "declared in the outer shadow tree's sheet";
  EXPECT_NE(inner_ctx, 0u);
  EXPECT_NE(outer_ctx, inner_ctx) << "two trees, two roots";
  EXPECT_EQ(c_inner_host.of["font-palette"], outer_ctx);
  EXPECT_EQ(c_target.of["font-palette"], inner_ctx);
  EXPECT_EQ(c_other.of["font-family"], 0u) << "an element of the outer tree that inherits the document's font-family keeps the document's root";
  EXPECT_EQ(c_other.of["list-style-type"], 0u) << "list-style-type is inherited, from the document's host";
  EXPECT_EQ(c_inner_host.of["list-style-type"], 0u);
  EXPECT_EQ(c_target.of["list-style-type"], 0u) << "inherited through two shadow roots from the document's tree, with the root of the declaration";
  EXPECT_EQ(c_sibling.of["font-family"], outer_ctx) << "`inherit` takes the parent's value and the root that stays with it: the top of the inner tree inherits from its host, whose value is the outer tree's";
  EXPECT_EQ(c_part.of["font-family"], outer_ctx) << "a ::part() rule of the outer tree gives its tree's root to an element of the inner one";
  EXPECT_EQ(c_part.of["color"], outer_ctx);
  EXPECT_EQ(c_host.of["color"], 0u);
  EXPECT_EQ(c_target.of["color"], 0u) << "a value that no declaration gave is the initial or the inherited one";
  EXPECT_EQ(c_target.of["font-size"], 0u);
  EXPECT_EQ(gmark_css_computed_declaration_context(nullptr, reg::find(R(), "font-family")), 0u);
  EXPECT_EQ(gmark_css_computed_declaration_context(c_target.style, 0), 0u);
  EXPECT_EQ(gmark_css_computed_declaration_context(c_target.style, (GMARK_CSS_Property_Id)100000), 0u);
}

TEST(CssomDeclarationContext, ADocumentWithNoShadowTreeKeepsNoTable) {
  Sw w;
  const int e = w.t.add(0, "div", "e");
  w.sheet(0, "#e { font-family: foo; color: red }");
  Ctx c;
  read_contexts(w, e, c, {"font-family", "color"});
  ASSERT_EQ(c.status, GMARK_CSS_OK);
  EXPECT_EQ(c.of["font-family"], 0u);
  EXPECT_EQ(c.of["color"], 0u);
}

TEST(CssomDeclarationContext, EveryAllocationFailureOfAStyleThatKeepsTheTableIsAnOutOfMemoryOrTheRightAnswer) {
  auto run = [](const GMARK_Allocator * alloc, uint32_t * outer_ctx, uint32_t * inner_ctx) {
    Sw w(alloc);
    if (w.doc->status != GMARK_CSS_OK) {
      return false;
    }
    const int host = w.t.add(0, "div", "host");
    const int outer = w.shadow(host);
    const int target = w.t.add_in_shadow(outer, "p", "target");
    w.sheets.reserve(4);
    w.sheets.push_back(std::make_unique<Sheet>(*w.doc, "#target { font-family: foo; list-style-type: square; margin-inline-start: 3px } #host { color: red }"));
    GMARK_CSSOM_Scope * scope = w.scope_of(outer);
    if (w.sheets.back()->status != GMARK_CSS_OK || !scope || gmark_cssom_scope_insert_sheet(scope, w.sheets.back()->s, gmark_cssom_scope_sheet_count(scope), nullptr) != GMARK_CSS_OK) {
      return false;
    }
    GMARK_CSS_Computed_Style * style = nullptr;
    if (gmark_cssom_document_after_change_style(w.doc->d, synth::Tree::H(target), nullptr, 0, &style) != GMARK_CSS_OK || !style) {
      return false;
    }
    *outer_ctx = gmark_css_computed_declaration_context(style, reg::find(R(), "font-family"));
    *inner_ctx = gmark_css_computed_declaration_context(style, reg::find(R(), "margin-left"));
    gmark_css_computed_free(style);
    return true;
  };
  FaultAllocator fa;
  uint32_t want_a = 0, want_b = 0;
  fa.arm(0);
  ASSERT_TRUE(run(&fa.alloc, &want_a, &want_b));
  const size_t total = fa.calls;
  fa.disarm();
  EXPECT_TRUE(fa.live.empty());
  EXPECT_NE(want_a, 0u);
  EXPECT_EQ(want_b, want_a) << "a flow-relative property takes the context of the declaration of its group";
  ASSERT_GT(total, 100u);
  size_t failed = 0, answered = 0;
  const size_t stride = total > 500 ? total / 500 : 1;
  for (size_t n = 1; n <= total; n += stride) {
    fa.arm(n);
    uint32_t a = 0, b = 0;
    const bool ok = run(&fa.alloc, &a, &b);
    failed += fa.failed;
    if (ok) {
      answered++;
      EXPECT_EQ(a, want_a) << "allocation " << n;
      EXPECT_EQ(b, want_b) << "allocation " << n;
    }
    fa.disarm();
    EXPECT_TRUE(fa.live.empty()) << "allocation " << n << " left something held";
  }
  EXPECT_GT(failed, 100u);
  (void)answered;   /* most failures end the read: each is on the path of an allocation its result needs */
}

/* ---- gmark_cssom_document_counter_style() ------------------------------------------------------------------------------------------------- */

namespace {

struct Looked {
  const GMARK_CSS_Counter_Style * style = nullptr;
  uint64_t version = 0;
};

Looked look(Sw & w, const char * name, uint32_t context = 0) {
  Looked out;
  EXPECT_EQ(gmark_cssom_document_counter_style(w.doc->d, name, std::strlen(name), context, &out.style, &out.version), GMARK_CSS_OK) << name;
  return out;
}

/// The first symbol of the style that supplies the symbols: which rule was found.
std::string first_symbol(const GMARK_CSS_Counter_Style * s) {
  if (!s) {
    return "<none>";
  }
  const GMARK_CSS_Counter_Style * from = s->base ? s->base : s;
  return from->symbol_count ? std::string(from->symbols[0].text.data, from->symbols[0].text.length) : std::string("<no symbols>");
}

std::string symbol_of(Sw & w, const char * name, uint32_t context = 0) {
  return first_symbol(look(w, name, context).style);
}

std::string rule_of(const char * name, const char * symbol) {
  return std::string("@counter-style ") + name + " { system: cyclic; symbols: " + symbol + "; }";
}

}  // namespace

TEST(CssomCounterStyle, ADocumentWithNoRuleAnswersWithThePredefinedStyles) {
  Sw w;
  w.sheet(0, "div { list-style-type: lower-roman } @media screen { p { color: red } }");
  const Looked roman = look(w, "LOWER-Roman");
  EXPECT_EQ(roman.style, gmark_css_counter_style_predefined("lower-roman", 11));
  EXPECT_EQ(look(w, "lower-roman").version, roman.version);
  EXPECT_EQ(look(w, "nothing").style, nullptr);
  EXPECT_EQ(look(w, "Disc", 77).style, gmark_css_counter_style_predefined("disc", 4)) << "a context no scope has is the document's";
  const GMARK_CSS_Counter_Style * out = nullptr;
  EXPECT_EQ(gmark_cssom_document_counter_style(nullptr, "disc", 4, 0, &out, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_counter_style(w.doc->d, nullptr, 0, 0, &out, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_counter_style(w.doc->d, "disc", 4, 0, nullptr, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_counter_style(w.doc->d, "disc", 4, 0, &out, nullptr), GMARK_CSS_OK);
}

TEST(CssomCounterStyle, EveryChangeOfTheRulesIsSeenAndNothingElseMovesTheVersion) {
  Sw w;
  GMARK_CSSOM_Sheet * s = w.sheet(0, rule_of("lower-roman", "a") + rule_of("mine", "m") + "p { color: red }");
  const Looked first = look(w, "lower-roman");
  EXPECT_EQ(first_symbol(first.style), "a");
  EXPECT_NE(first.style->rule, nullptr);
  /* a change that is not of a counter style rebuilds nothing the caller can see */
  ASSERT_EQ(insert_rule(s, "q { color: blue }", 0).st, GMARK_CSS_OK);
  const Looked again = look(w, "lower-roman");
  EXPECT_EQ(again.version, first.version);
  EXPECT_EQ(again.style, first.style);
  /* insertRule, deleteRule */
  ASSERT_EQ(insert_rule(s, rule_of("lower-roman", "b").c_str(), gmark_cssom_sheet_rule_total(s)).st, GMARK_CSS_OK);
  const Looked inserted = look(w, "lower-roman");
  EXPECT_EQ(first_symbol(inserted.style), "b");
  EXPECT_NE(inserted.version, first.version);
  const GMARK_CSSOM_Rule_List * list = nullptr;
  ASSERT_EQ(gmark_cssom_sheet_rules(s, &list), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_sheet_delete_rule(s, gmark_cssom_rule_list_length(list) - 1, nullptr), GMARK_CSS_OK);
  const Looked deleted = look(w, "lower-roman");
  EXPECT_EQ(first_symbol(deleted.style), "a");
  EXPECT_NE(deleted.version, inserted.version);
  /* the setters of CSSCounterStyleRule */
  Rule mine = at(list, 2);
  ASSERT_TRUE(mine);
  ASSERT_EQ(gmark_cssom_rule_set_attribute(mine.r, "symbols", 7, "n", 1, nullptr), GMARK_CSS_OK);
  const Looked set = look(w, "mine");
  EXPECT_EQ(first_symbol(set.style), "n");
  EXPECT_NE(set.version, deleted.version);
  ASSERT_EQ(gmark_cssom_rule_set_attribute(mine.r, "name", 4, "yours", 5, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(look(w, "mine").style, nullptr);
  EXPECT_EQ(symbol_of(w, "yours"), "n");
  /* disabled, enabled, removed */
  ASSERT_EQ(gmark_cssom_sheet_set_disabled(s, true, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(look(w, "lower-roman").style, gmark_css_counter_style_predefined("lower-roman", 11));
  EXPECT_EQ(look(w, "yours").style, nullptr);
  ASSERT_EQ(gmark_cssom_sheet_set_disabled(s, false, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(symbol_of(w, "lower-roman"), "a");
  ASSERT_EQ(gmark_cssom_scope_remove_sheet(w.scope_of(0), s, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(look(w, "yours").style, nullptr);
}

TEST(CssomCounterStyle, ConditionsAndLayersAndImportsDecideWhichRuleWins) {
  Sw w;
  GMARK_CSSOM_Sheet * s = w.sheet(0, "@layer low, high; @media (min-width: 500px) { " + rule_of("wide", "w") + "} @supports (display: nothing-at-all) { " + rule_of("never", "n") + "}" +
      "@layer high { " + rule_of("layered", "h") + "} @layer low { " + rule_of("layered", "l") + "}" + rule_of("plain", "p") + "@layer high { " + rule_of("plain", "q") + "}");
  (void)s;
  EXPECT_EQ(symbol_of(w, "wide"), "w");
  EXPECT_EQ(look(w, "never").style, nullptr);
  EXPECT_EQ(symbol_of(w, "layered"), "h");
  EXPECT_EQ(symbol_of(w, "plain"), "p") << "an unlayered rule over a layered one";
  GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(nullptr);
  env.viewport.width = 300;
  GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
  co.media = &env;
  GMARK_CSS_Conditions * narrow = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(R(), &co, &narrow), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.doc->d, narrow, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(look(w, "wide").style, nullptr);
  gmark_css_conditions_free(narrow);

  /* imports: before the importer's own rules, in the import's layer, under its conditions */
  GMARK_CSSOM_Sheet * host = w.sheet(0, "@layer base, top; @import url(a.css) layer(top); @import url(b.css) layer(base); @import url(c.css) print; @import url(d.css) supports(display: nothing-at-all);"
                                        "@import url(e.css); " + rule_of("own", "o"));
  ASSERT_EQ(gmark_cssom_sheet_rules(host, nullptr), GMARK_CSS_E_INVALID);
  const GMARK_CSSOM_Rule_List * list = nullptr;
  ASSERT_EQ(gmark_cssom_sheet_rules(host, &list), GMARK_CSS_OK);
  EXPECT_EQ(look(w, "in-top").style, nullptr) << "an import with no sheet gives nothing";
  const struct {
    size_t at;
    std::string text;
  } children[] = {
      {1, rule_of("both", "t") + rule_of("in-top", "t")},
      {2, rule_of("both", "b")},
      {3, rule_of("printed", "c")},
      {4, rule_of("unsupported", "d")},
      {5, "@layer inner { " + rule_of("deep", "e") + "}" + rule_of("own", "e")},
  };
  std::vector<std::unique_ptr<Sheet>> kept;
  for (const auto & c : children) {
    kept.push_back(std::make_unique<Sheet>(*w.doc, c.text));
    Rule import = at(list, c.at);
    ASSERT_EQ(gmark_cssom_import_rule_complete(import.r, kept.back()->s, nullptr), GMARK_CSS_OK) << c.at;
  }
  EXPECT_EQ(symbol_of(w, "in-top"), "t");
  EXPECT_EQ(symbol_of(w, "both"), "t") << "`top` is the later layer, though its import comes first";
  EXPECT_EQ(look(w, "printed").style, nullptr);
  EXPECT_EQ(look(w, "unsupported").style, nullptr);
  EXPECT_EQ(symbol_of(w, "deep"), "e");
  EXPECT_EQ(symbol_of(w, "own"), "o");
  ASSERT_EQ(gmark_cssom_sheet_set_disabled(kept[4]->s, true, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(symbol_of(w, "deep"), "e") << "the disabled flag of an imported sheet takes nothing away, as in Chromium and Firefox";
  ASSERT_EQ(gmark_cssom_sheet_set_disabled(kept[4]->s, false, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(insert_rule(kept[4]->s, rule_of("later", "z").c_str(), 0).st, GMARK_CSS_OK);
  EXPECT_EQ(symbol_of(w, "later"), "z") << "a rule inserted into an imported sheet";
}

TEST(CssomCounterStyle, ATreeScopeHasItsOwnNamesAndThoseAbove) {
  Sw w;
  const int host = w.t.add(0, "div", "host");
  const int sr = w.shadow(host);
  const int inner_host = w.t.add_in_shadow(sr, "div", "innerhost");
  const int sr2 = w.shadow(inner_host);   /* a scope with no sheet between */
  const int deep_host = w.t.add_in_shadow(sr2, "div", "deephost");
  const int sr3 = w.shadow(deep_host);
  const int leaf = w.t.add_in_shadow(sr3, "div", "leaf");
  const int own = w.t.add_in_shadow(sr, "div", "own");
  /* a sheet in the shadow trees and none of counter styles in the document */
  w.sheet(sr, rule_of("mine", "s") + rule_of("lower-alpha", "S") + "#own { list-style-type: mine } #innerhost { list-style-type: inherit }");
  w.sheet(sr3, rule_of("leafs", "T") + "@counter-style up { system: extends mine; } @counter-style latin { system: extends lower-latin; }");
  w.sheet(0, "#host { list-style-type: mine }");
  auto context_of = [&](int element) {
    Ctx c;
    read_contexts(w, element, c, {"list-style-type"});
    EXPECT_EQ(c.status, GMARK_CSS_OK);
    return c.of["list-style-type"];
  };
  const uint32_t shadow = context_of(own);
  ASSERT_NE(shadow, 0u);
  EXPECT_EQ(context_of(host), 0u);
  EXPECT_EQ(context_of(leaf), 0u) << "inherited from the document: the reference is the document's";
  EXPECT_EQ(look(w, "mine", 0).style, nullptr) << "a shadow tree's name is not the document's";
  EXPECT_EQ(symbol_of(w, "mine", shadow), "s");
  EXPECT_EQ(symbol_of(w, "lower-alpha", shadow), "S");
  EXPECT_EQ(look(w, "lower-latin", shadow).style, gmark_css_counter_style_predefined("lower-latin", 11)) << "the user agent's references are not the shadow tree's";
  /* the third scope, past one with no sheet */
  const uint32_t third = gmark_cssom_scope_context(w.scope_of(sr3));
  const uint32_t second = gmark_cssom_scope_context(w.scope_of(sr2));
  EXPECT_EQ(symbol_of(w, "leafs", third), "T");
  EXPECT_EQ(symbol_of(w, "mine", third), "s");
  EXPECT_EQ(symbol_of(w, "up", third), "s");
  EXPECT_EQ(symbol_of(w, "mine", second), "s");
  EXPECT_EQ(look(w, "leafs", second).style, nullptr);
  EXPECT_EQ(symbol_of(w, "latin", third), "a");
  /* a rule of the document: under the shadow's, and what the user agent's references mean everywhere */
  w.sheet(0, rule_of("lower-alpha", "D") + rule_of("mine", "d"));
  EXPECT_EQ(symbol_of(w, "mine", 0), "d");
  EXPECT_EQ(symbol_of(w, "mine", third), "s");
  EXPECT_EQ(symbol_of(w, "lower-alpha", shadow), "S");
  EXPECT_EQ(symbol_of(w, "lower-latin", shadow), "D");
  EXPECT_EQ(symbol_of(w, "latin", third), "D");
  /* an adopted sheet takes part, and leaving takes it away */
  GMARK_CSSOM_Sheet_Options options = gmark_cssom_sheet_options_default();
  GMARK_CSSOM_Sheet * constructed = nullptr;
  ASSERT_EQ(gmark_cssom_sheet_new_constructed(w.doc->d, &options, &constructed), GMARK_CSS_OK);
  const std::string text = rule_of("adopted", "A");
  ASSERT_EQ(gmark_cssom_sheet_replace_sync(constructed, text.data(), text.size(), nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_scope_adopted_insert(w.scope_of(sr), constructed, 0, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(symbol_of(w, "adopted", shadow), "A");
  EXPECT_EQ(look(w, "adopted", 0).style, nullptr);
  ASSERT_EQ(gmark_cssom_scope_adopted_remove(w.scope_of(sr), 0, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(look(w, "adopted", shadow).style, nullptr);
  gmark_cssom_sheet_release(constructed);
}

TEST(CssomCounterStyle, AnAllocationFailureIsAStatusAndLeavesTheNextCallToAnswer) {
  FaultAllocator fa;
  long refused = 0;
  bool done = false;
  /* arm(0) never fails; each round fails one allocation of the lookup, the n-th it makes */
  for (size_t n = 1; n < 4000 && !done; n++) {
    fa.disarm();
    Sw w(&fa.alloc);
    const int host = w.t.add(0, "div", "host");
    const int sr = w.shadow(host);
    w.sheet(0, "@layer a; " + rule_of("lower-alpha", "D"));
    GMARK_CSSOM_Sheet * s = w.sheets.back()->s;
    w.sheet(sr, "@counter-style x { system: extends lower-latin; }");
    (void)look(w, "disc");
    ASSERT_EQ(insert_rule(s, rule_of("later", "L"), 1).st, GMARK_CSS_OK);
    const uint32_t context = gmark_cssom_scope_context(w.scope_of(sr));
    fa.arm(n);
    const GMARK_CSS_Counter_Style * out = nullptr;
    const GMARK_CSS_Status st = gmark_cssom_document_counter_style(w.doc->d, "x", 1, context, &out, nullptr);
    const bool failed = fa.failed;
    fa.disarm();
    if (!failed) {
      ASSERT_EQ(st, GMARK_CSS_OK);
      done = true;
    }
    else if (st != GMARK_CSS_OK) {
      EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
      refused++;
    }
    EXPECT_EQ(symbol_of(w, "x", context), "D") << n;
    EXPECT_EQ(symbol_of(w, "later"), "L") << n;
  }
  EXPECT_TRUE(done);
  EXPECT_GT(refused, 20);
}

// The names of the user-agent and user sheets are every tree's: they are found from a shadow tree that defines none, however many trees with no sheet are between, and a name an author's tree
// defines is that tree's.
TEST(CssomFunctionScope, TheNamesOfARegisteredSheetAreFoundFromEveryShadowTree) {
  Sw w;
  const std::string text = "@function --a() { result: 7px; } @mixin --m { --mixed: yes; }";
  GMARK_CSS_Tree * tree = nullptr;
  ASSERT_EQ(gmark_css_parse_stylesheet(text.data(), text.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Sheet * user = nullptr;
  ASSERT_EQ(gmark_css_sheet_compile(tree, R(), nullptr, &user, nullptr), GMARK_CSS_OK);
  gmark_css_tree_free(tree);
  ASSERT_EQ(gmark_cssom_document_register_sheet(w.doc->d, GMARK_CSS_ORIGIN_USER, user, nullptr), GMARK_CSS_OK);
  const int host = w.t.add(0, "div", "host");
  const int outer = w.shadow(host);
  const int middle = w.t.add_in_shadow(outer, "div", "middle");
  const int inner = w.shadow(middle);
  const int target = w.t.add_in_shadow(inner, "div", "target");
  w.sheet(inner, "#target { --actual: --a(); @apply --m; }");
  EXPECT_EQ(w.get(target, "--actual"), "7px");
  EXPECT_EQ(w.get(target, "--mixed"), "yes");
  w.sheet(0, "@function --a() { result: 8px; } @mixin --m { --mixed: document; }");
  EXPECT_EQ(w.get(target, "--actual"), "8px");
  EXPECT_EQ(w.get(target, "--mixed"), "document");
  w.sheet(inner, "@function --a() { result: 9px; } @mixin --m { --mixed: own; }");
  EXPECT_EQ(w.get(target, "--actual"), "9px");
  EXPECT_EQ(w.get(target, "--mixed"), "own");
  gmark_css_sheet_free(user);
}

}  // namespace
