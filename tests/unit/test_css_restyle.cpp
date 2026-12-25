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
 * gmark_css_rule_index_restyles() (css_sheet.h). Directed cases say which elements are answered; random trees, sheets and edits say that every element whose computed style
 * differs is answered or lies below one that is.
 */

#include <algorithm>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/html.h>

#include "../css_cascade_test_support.h"
#include "../css_test_support.h"

namespace {

using Node = GMARK_Tree_Node;

bool element(const Node * n) {
  return n && gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT;
}

void elements_under(Node * n, std::vector<Node *> & out) {
  for (Node * c = gmark_tree_node_first_child(n); c; c = gmark_tree_node_next_sibling(c)) {
    if (element(c)) {
      out.push_back(c);
      elements_under(c, out);
    }
  }
}

std::string attribute(const Node * n, const char * name, bool * has = nullptr) {
  GMARK_Tree_Attribute a;
  const bool found = gmark_tree_element_get_attribute(n, nullptr, name, &a);
  if (has) {
    *has = found;
  }
  return found ? std::string(a.value, a.value_length) : std::string();
}

/// A parsed page, one sheet in a frozen index, and the hover state.
struct Page {
  GMARK_Tree_Document * doc = nullptr;
  GMARK_CSS_Rule_Index * index = nullptr;
  std::set<const Node *> hovered;

  Page(const std::string & html, const std::string & css, bool html_sheets = false) {
    GMARK_HTML_Result r;
    memset(&r, 0, sizeof r);
    EXPECT_EQ(gmark_html_parse(html.data(), html.size(), nullptr, &doc, &r), GMARK_HTML_OK);
    gmark_html_result_free(&r);
    css_test::Parsed p;
    css_test::parse_into(p, gmark_css_parse_stylesheet, css);
    EXPECT_EQ(p.status, GMARK_CSS_OK);
    GMARK_CSS_Sheet * sheet = nullptr;
    EXPECT_EQ(gmark_css_sheet_compile(p.tree, cas::R(), nullptr, &sheet, nullptr), GMARK_CSS_OK);
    GMARK_CSS_Rule_Index_Options io = gmark_css_rule_index_options_default();
    io.html_document = true;
    GMARK_CSS_Conditions * conditions = nullptr; /* the user-agent sheet has `@media (scripting)` */
    EXPECT_EQ(gmark_css_conditions_new(cas::R(), nullptr, &conditions), GMARK_CSS_OK);
    io.conditions = conditions;
    EXPECT_EQ(gmark_css_rule_index_new(cas::R(), &io, &index), GMARK_CSS_OK);
    gmark_css_conditions_free(conditions);
    GMARK_CSS_Sheet_Registration reg;
    memset(&reg, 0, sizeof reg);
    reg.origin = GMARK_CSS_ORIGIN_AUTHOR;
    EXPECT_EQ(gmark_css_rule_index_add_sheet(index, sheet, &reg, nullptr), GMARK_CSS_OK);
    gmark_css_sheet_free(sheet);
    if (html_sheets) {
      for (GMARK_CSS_HTML_UA_Kind kind : {GMARK_CSS_HTML_UA_STANDARD, GMARK_CSS_HTML_UA_CSS_MODULES}) {
        GMARK_CSS_Sheet * ua = nullptr;
        EXPECT_EQ(gmark_css_html_ua_sheet_new(cas::R(), kind, nullptr, &ua, nullptr), GMARK_CSS_OK);
        reg.origin = GMARK_CSS_ORIGIN_USER_AGENT;
        EXPECT_EQ(gmark_css_rule_index_add_sheet(index, ua, &reg, nullptr), GMARK_CSS_OK);
        gmark_css_sheet_free(ua);
      }
      EXPECT_EQ(gmark_css_rule_index_add_html_presentational_hints(index, nullptr, nullptr), GMARK_CSS_OK);
    }
    EXPECT_EQ(gmark_css_rule_index_freeze(index, nullptr), GMARK_CSS_OK);
  }
  ~Page() {
    gmark_css_rule_index_free(index);
    gmark_tree_document_free(doc);
  }

  std::vector<Node *> all() const {
    std::vector<Node *> out;
    elements_under(gmark_tree_document_root(doc), out);
    return out;
  }
  Node * id(const std::string & value) const {
    for (Node * n : all()) {
      if (attribute(n, "id") == value) {
        return n;
      }
    }
    return nullptr;
  }

  static uint64_t state(void * user, const Node * n) {
    return static_cast<Page *>(user)->hovered.count(n) ? GMARK_CSS_STATE_HOVER : 0;
  }
  GMARK_CSS_Markup_Adapter * adapter() {
    GMARK_CSS_Markup_Options o;
    memset(&o, 0, sizeof o);
    o.state = state;
    o.user = this;
    GMARK_CSS_Markup_Adapter * a = nullptr;
    EXPECT_EQ(gmark_css_markup_adapter_new(doc, &o, &a), GMARK_CSS_OK);
    return a;
  }

  /// The hash of each element's computed style.
  std::map<const Node *, std::string> styles() {
    std::map<const Node *, std::string> out;
    std::map<const Node *, GMARK_CSS_Computed_Style *> computed;
    GMARK_CSS_Markup_Adapter * a = adapter();
    const GMARK_CSS_Element_Interface * iface = gmark_css_markup_interface(a);
    GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(a);
    GMARK_CSS_Selector_Match_Context * match = nullptr;
    EXPECT_EQ(gmark_css_selector_match_context_new(iface, &mo, &match), GMARK_CSS_OK);
    GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
    co.elements = iface;
    GMARK_CSS_Compute_Context * cc = nullptr;
    EXPECT_EQ(gmark_css_compute_context_new(cas::R(), nullptr, &co, &cc, nullptr), GMARK_CSS_OK);
    GMARK_CSS_Style_Options so = gmark_css_style_options_default();
    so.rules = index;
    so.match = match;
    for (Node * n : all()) {
      const Node * parent = gmark_tree_node_parent(n);
      GMARK_CSS_Computed_Style * style = nullptr;
      GMARK_CSS_Compute_Result result{};
      const GMARK_CSS_Status st = gmark_css_style_compute(cc, gmark_css_markup_handle(n), computed.count(parent) ? computed[parent] : nullptr, nullptr, 0, &so, &style, &result);
      EXPECT_EQ(st, GMARK_CSS_OK) << result.name;
      if (st != GMARK_CSS_OK) {
        break;
      }
      computed[n] = style;
      unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH];
      EXPECT_EQ(gmark_css_computed_hash(style, hash), GMARK_CSS_OK);
      out[n] = std::string(reinterpret_cast<char *>(hash), sizeof hash);
    }
    for (auto & c : computed) {
      gmark_css_computed_free(c.second);
    }
    gmark_css_compute_context_free(cc);
    gmark_css_selector_match_context_free(match);
    gmark_css_markup_adapter_free(a);
    return out;
  }

  struct Answer {
    bool all = false;
    std::vector<const Node *> elements;
    bool covers(const Node * n) const {
      for (; n && !all; n = gmark_tree_node_parent(n)) {
        if (std::find(elements.begin(), elements.end(), n) != elements.end()) {
          return true;
        }
      }
      return all;
    }
  };
  Answer answer(const GMARK_CSS_Edit & edit) {
    Answer out;
    GMARK_CSS_Markup_Adapter * a = adapter();
    const auto report = [](void * user, GMARK_CSS_Element_Handle e) { static_cast<Answer *>(user)->elements.push_back(static_cast<const Node *>(e)); };
    EXPECT_EQ(gmark_css_rule_index_restyles(index, gmark_css_markup_interface(a), &edit, report, &out, &out.all), GMARK_CSS_OK);
    gmark_css_markup_adapter_free(a);
    return out;
  }

  /// The answer as ids, sorted; "*" for every element.
  std::string ids(const GMARK_CSS_Edit & edit) {
    const Answer a = answer(edit);
    if (a.all) {
      return "*";
    }
    std::vector<std::string> names;
    for (const Node * n : a.elements) {
      names.push_back(attribute(n, "id"));
    }
    std::sort(names.begin(), names.end());
    std::string out;
    for (const std::string & s : names) {
      out += (out.empty() ? "" : " ") + s;
    }
    return out;
  }
};

GMARK_CSS_String text_of(const char * s) {
  return GMARK_CSS_String{s, strlen(s)};
}

GMARK_CSS_Edit attribute_edit(Node * e, const char * name, const std::string * old) {
  GMARK_CSS_Edit edit;
  memset(&edit, 0, sizeof edit);
  edit.kind = GMARK_CSS_EDIT_ATTRIBUTE;
  edit.element = gmark_css_markup_handle(e);
  edit.name = text_of(name);
  if (old) {
    edit.old_value = GMARK_CSS_String{old->data(), old->size()};
  }
  return edit;
}

/// Set an attribute and say what that restyles.
std::string set(Page & p, const std::string & id, const char * name, const char * value) {
  Node * e = p.id(id);
  bool had = false;
  const std::string old = attribute(e, name, &had);
  EXPECT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, name, value, strlen(value)), GMARK_TREE_OK);
  return p.ids(attribute_edit(e, name, had ? &old : nullptr));
}

Node * neighbour(Node * n, bool next) {
  while (n && !element(n)) {
    n = next ? gmark_tree_node_next_sibling(n) : gmark_tree_node_previous_sibling(n);
  }
  return n;
}

GMARK_CSS_Edit children_edit(Node * parent, Node * previous, Node * next) {
  GMARK_CSS_Edit edit;
  memset(&edit, 0, sizeof edit);
  edit.kind = GMARK_CSS_EDIT_CHILDREN;
  edit.element = gmark_css_markup_handle(parent);
  edit.previous = previous ? gmark_css_markup_handle(previous) : nullptr;
  edit.next = next ? gmark_css_markup_handle(next) : nullptr;
  return edit;
}

GMARK_CSS_Edit removal(Node * e) {
  Node * parent = gmark_tree_node_parent(e);
  Node * previous = neighbour(gmark_tree_node_previous_sibling(e), false);
  Node * next = neighbour(gmark_tree_node_next_sibling(e), true);
  EXPECT_EQ(gmark_tree_remove(e), GMARK_TREE_OK);
  return children_edit(parent, previous, next);
}

const char * const PAGE = "<!DOCTYPE html><div id=r><div id=c class=c><p id=p1></p><p id=p2></p><p id=p3><span id=s></span></p></div><p id=q class=b></p></div>";

struct Case {
  const char * name, * css, * element, * attribute, * value, * answer;
};

TEST(CssRestyle, TheAnswerFollowsTheWayFromTheCompound) {
  const Case cases[] = {
      {"a class no rule names", ".a .b{color:red}", "p1", "class", "zz", ""},
      {"the outer compound of a descendant selector", ".a .b{color:red}", "p3", "class", "a", "p3"},
      {"the subject", ".a .b{color:red}", "s", "class", "b", "s"},
      {"next sibling", ".a + p{color:red}", "p1", "class", "a", "p2"},
      {"later siblings", ".a ~ p{color:red}", "p1", "class", "a", "p2 p3"},
      {"two next siblings", ".a + p + p{color:red}", "p1", "class", "a", "p2 p3"},
      {"a sibling and then down", ".a ~ p span{color:red}", "p1", "class", "a", "p2 p3"},
      {"down and then a sibling", ".a span + b{color:red}", "p3", "class", "a", "p3"},
      {"through :not()", "p:not(.a) ~ p{color:red}", "p2", "class", "a", "p3"},
      {"a list inside :is() is concatenated", ":is(.a + p) > span{color:red}", "p2", "class", "a", "p3"},
      {":has() answers the anchor", ".c:has(.a) .q{color:red}", "s", "class", "a", "c"},
      {":has() and then a sibling", ".c:has(.a) + p{color:red}", "s", "class", "a", "q"},
      {":has() of a later sibling", "p:has(~ .a){color:red}", "p3", "class", "a", "p1 p2"},
      {"of S moves the numbers of the siblings", "p:nth-child(1 of .a){color:red}", "p2", "class", "a", "p1 p2 p3"},
      {"an id", "#zz > p{color:red}", "c", "id", "zz", "zz"},
      {"an attribute a selector names", "[title] + p{color:red}", "p1", "title", "t", "p1 p2"},
      {"a data attribute nothing names", "p{color:red}", "p1", "data-y", "t", ""},
      {"a data attribute attr() reads", "p::before{content:attr(data-y)}", "p1", "data-y", "t", "p1"},
      {"any other attribute may be a hint", "p{color:red}", "p1", "width", "3", "p1"},
      {"a scope's root", "@scope (.a) to (.z) { span { color: red } }", "p3", "class", "a", "p3"},
      {"a scope's root before a sibling", "@scope (.a + p) { span { color: red } }", "p2", "class", "a", "p3"},
      {"a language reaches below, and the way goes on from there", "p:lang(de) + p{color:red}", "p1", "lang", "de", "p1 p2"},
      {"a list inside :has() reaches above the anchor", "#p3:has(:is(.a span)){color:red}", "c", "class", "a", "c"},
      {"a list of siblings inside :has() may be beside the anchor", "p:has(~ :is(.a ~ b)) > span{color:red}", "p1", "class", "a", "p2 p3"},
      {"nesting", ".a { color: blue; & + p { color: red } }", "p1", "class", "a", "p1 p2"},
  };
  for (const Case & c : cases) {
    Page p(PAGE, c.css);
    EXPECT_EQ(set(p, c.element, c.attribute, c.value), c.answer) << c.name;
  }
}

TEST(CssRestyle, AChangeOfAChildListAnswersByPlace) {
  const struct {
    const char * name, * css, * removed, * answer;
  } cases[] = {
      {"nothing asks about places", "p{color:red}", "p1", ""},
      {"first child", "p:first-child{color:red}", "p1", "p2 p3"},
      {"the place is tested by the compound", "span:first-child{color:red}", "p1", ""},
      {"next sibling", "p + p{color:red}", "p1", "p2"},
      {"later siblings", "p ~ p{color:red}", "p1", "p2 p3"},
      {":empty", "span:empty + b, p:empty{color:red}", "s", "p3"},
      {":has()", ".c:has(span){color:red}", "s", "c"},
      {"sibling-index()", "p{width:calc(sibling-index() * 1px)}", "p1", "p2 p3"},
  };
  for (const auto & c : cases) {
    Page p(PAGE, c.css);
    const GMARK_CSS_Edit edit = removal(p.id(c.removed));
    EXPECT_EQ(p.ids(edit), c.answer) << c.name;
  }
}

TEST(CssRestyle, ADirectionFoundInTheTextAnswersTheElementThatLooksForIt) {
  Page p("<!DOCTYPE html><div id=o dir=auto><p id=a dir=ltr>\xd7\x90</p><p id=b>x</p></div>", "p:dir(rtl){color:red}");
  GMARK_CSS_Edit edit = attribute_edit(p.id("b"), "x", nullptr);
  edit.kind = GMARK_CSS_EDIT_TEXT;
  EXPECT_EQ(p.ids(edit), "o") << "a text below `dir=auto`";
  const std::string old = "ltr";
  EXPECT_EQ(gmark_tree_element_remove_attribute(p.id("a"), nullptr, "dir"), true);
  EXPECT_EQ(p.ids(attribute_edit(p.id("a"), "dir", &old)), "o") << "its text is looked at once it has no `dir` of its own";
}

/* The sheets of the HTML Standard are in every page's index: with them an edit must still name few elements, or the list is of no use. */
TEST(CssRestyle, TheStandardSheetsLeaveTheAnswerSmall) {
  Page p(PAGE, ".a .b{color:red}", true);
  EXPECT_EQ(set(p, "p1", "class", "zz"), "");
  EXPECT_EQ(set(p, "p3", "class", "a"), "p3");
  const GMARK_CSS_Edit edit = removal(p.id("p2"));
  EXPECT_NE(p.ids(edit), "*");
}

TEST(CssRestyle, AStateASheetAndWhatIsNotToldAnswer) {
  Page p(PAGE, "p:hover span{color:red} .b:hover{color:red}");
  GMARK_CSS_Edit edit = attribute_edit(p.id("p3"), "x", nullptr);
  edit.kind = GMARK_CSS_EDIT_STATE;
  edit.state = GMARK_CSS_STATE_HOVER;
  EXPECT_EQ(p.ids(edit), "p3");
  edit.state = GMARK_CSS_STATE_FOCUS;
  EXPECT_EQ(p.ids(edit), "");
  edit.kind = GMARK_CSS_EDIT_SHEETS;
  EXPECT_EQ(p.ids(edit), "*");
  edit.kind = GMARK_CSS_EDIT_ATTRIBUTE;
  edit.name = GMARK_CSS_String{nullptr, 0};
  EXPECT_EQ(p.ids(edit), "*");
}

/* ---- random trees, sheets and edits ---------------------------------------------------------------------------- */

struct Random {
  std::mt19937 g;
  explicit Random(unsigned seed) : g(seed) {}
  int below(int n) { return (int)(g() % (unsigned)n); }
  bool one_in(int n) { return below(n) == 0; }
  std::string pick(const std::vector<std::string> & v) { return v[(size_t)below((int)v.size())]; }

  std::string tag() { return pick({"div", "p", "span", "section"}); }
  std::string cls() { return pick({"a", "b", "c", "d", "e"}); }

  std::string plain() {
    switch (below(6)) {
    case 0: return tag();
    case 1: return "#i" + std::to_string(below(6));
    case 2: return pick({"[data-x]", "[data-x=\"1\"]", "[title]", "[class~=\"a\"]", "[lang|=\"de\"]"});
    default: return "." + cls();
    }
  }
  std::string pseudo(int depth) {
    switch (below(depth < 2 ? 12 : 8)) {
    case 0: return pick({":first-child", ":last-child", ":only-child", ":first-of-type", ":nth-child(2)", ":nth-last-child(odd)", ":nth-last-of-type(2)"});
    case 1: return ":empty";
    case 2: return ":hover";
    case 3: return pick({":lang(de)", ":dir(rtl)"});
    case 4: return pick({":checked", ":disabled", ":link", ":read-write", ":placeholder-shown"});
    case 5: return ":nth-child(1 of " + complex(depth + 1) + ")";
    case 6:
    case 7: return "." + cls();
    case 8: return ":not(" + complex(depth + 1) + ")";
    case 9: return ":is(" + complex(depth + 1) + ", " + complex(depth + 1) + ")";
    case 10: return ":where(" + complex(depth + 1) + ")";
    default: return depth ? "." + cls() : ":has(" + pick({"", "> ", "+ ", "~ "}) + complex(1) + ")";
    }
  }
  std::string compound(int depth) {
    std::string s = one_in(2) ? plain() : tag();
    if (depth < 3 && one_in(3)) {
      s += pseudo(depth);
    }
    return s;
  }
  std::string complex(int depth) {
    std::string s = compound(depth);
    for (int n = below(depth ? 2 : 3); n > 0; n--) {
      s += pick({" ", " > ", " + ", " ~ "}) + compound(depth);
    }
    return s;
  }
  std::string sheet() {
    std::string s;
    for (int k = 0, n = 1 + below(5); k < n; k++) {
      const std::string decl = "--r" + std::to_string(k) + ": 1";
      switch (below(12)) {
      case 0: s += "@scope (" + complex(1) + ") to (" + complex(1) + ") { " + complex(1) + " { " + decl + " } }\n"; break;
      case 1: s += compound(0) + " { " + pick({"& ", "& > ", "& + ", "& ~ "}) + compound(1) + " { " + decl + " } }\n"; break;
      case 2: s += complex(0) + " { --v" + std::to_string(k) + ": attr(data-x) }\n"; break;
      case 3: s += complex(0) + " { width: calc(sibling-index() * 1px) }\n"; break;
      default: s += complex(0) + " { " + decl + " }\n"; break;
      }
    }
    return s;
  }
  std::string attributes() {
    std::string s;
    if (one_in(2)) {
      s += " class=\"" + cls() + (one_in(3) ? " " + cls() : "") + "\"";
    }
    if (one_in(5)) {
      s += " id=i" + std::to_string(below(6));
    }
    if (one_in(6)) {
      s += " data-x=" + std::to_string(below(2));
    }
    if (one_in(12)) {
      s += " lang=" + pick({"de", "en"});
    }
    if (one_in(12)) {
      s += " dir=" + pick({"rtl", "ltr", "auto"});
    }
    return s;
  }
  std::string tree(int depth) {
    std::string s;
    for (int n = depth ? below(5 - depth) + (depth < 2) : 3; n > 0; n--) {
      if (one_in(12)) {
        s += pick({"<input type=checkbox>", "<textarea placeholder=x></textarea>", "<a>x</a>", "<fieldset><legend></legend><input></fieldset>"});
        continue;
      }
      const std::string t = one_in(3) ? "div" : pick({"div", "span", "section"});
      s += "<" + t + attributes() + ">";
      if (one_in(5)) {
        s += pick({"x", "\xd7\x90"});
      }
      if (depth < 3) {
        s += tree(depth + 1);
      }
      s += "</" + t + ">";
    }
    return s;
  }

  /// Make one edit of the page and say what it was.
  GMARK_CSS_Edit edit(Page & p, std::vector<std::string> & keep, std::string & said) {
    const std::vector<Node *> all = p.all();
    std::vector<Node *> in_body;
    for (Node * n : all) {
      const std::string name = gmark_tree_element_local_name(n);
      if (name != "html" && name != "head" && name != "body") {
        in_body.push_back(n);
      }
    }
    if (in_body.empty()) {
      in_body.push_back(all.back());
    }
    Node * e = in_body[(size_t)below((int)in_body.size())];
    const std::string local = gmark_tree_element_local_name(e);
    switch (below(8)) {
    case 0: { /* put an element in */
      Node * made = nullptr;
      const std::string t = tag();
      EXPECT_EQ(gmark_tree_create_element(p.doc, GMARK_TREE_NS_HTML, nullptr, t.c_str(), &made), GMARK_TREE_OK);
      if (one_in(2)) {
        const std::string c = cls();
        gmark_tree_element_set_attribute(made, nullptr, nullptr, "class", c.data(), c.size());
      }
      std::vector<Node *> before;
      for (Node * c = gmark_tree_node_first_child(e); c; c = gmark_tree_node_next_sibling(c)) {
        before.push_back(c);
      }
      const int at = below((int)before.size() + 1);
      EXPECT_EQ(gmark_tree_insert_before(e, made, at < (int)before.size() ? before[(size_t)at] : nullptr), GMARK_TREE_OK);
      said = "insert " + t + " into " + local;
      return children_edit(e, neighbour(gmark_tree_node_previous_sibling(made), false), neighbour(gmark_tree_node_next_sibling(made), true));
    }
    case 1:
      if (in_body.size() > 3) {
        said = "remove " + local;
        return removal(e);
      }
      [[fallthrough]];
    case 2: { /* the text */
      Node * t = nullptr;
      for (Node * c = gmark_tree_node_first_child(e); c && !t; c = gmark_tree_node_next_sibling(c)) {
        if (gmark_tree_node_kind(c) == GMARK_TREE_KIND_TEXT) {
          t = c;
        }
      }
      const std::string value = pick({"", "y", "\xd7\x90"});
      said = "text of " + local + " = " + value;
      if (!t) {
        EXPECT_EQ(gmark_tree_create_text(p.doc, value.data(), value.size(), &t), GMARK_TREE_OK);
        EXPECT_EQ(gmark_tree_append_child(e, t), GMARK_TREE_OK);
      }
      else {
        EXPECT_EQ(gmark_tree_node_set_data(t, value.data(), value.size()), GMARK_TREE_OK);
      }
      GMARK_CSS_Edit edit = children_edit(e, nullptr, nullptr);
      edit.kind = GMARK_CSS_EDIT_TEXT;
      return edit;
    }
    case 3: { /* hover */
      const bool was = p.hovered.count(e);
      if (was) {
        p.hovered.erase(e);
      }
      else {
        p.hovered.insert(e);
      }
      said = "hover " + local;
      GMARK_CSS_Edit edit = children_edit(e, nullptr, nullptr);
      edit.kind = GMARK_CSS_EDIT_STATE;
      edit.state = GMARK_CSS_STATE_HOVER;
      return edit;
    }
    default: break;
    }
    std::string name = pick({"class", "class", "class", "id", "data-x", "title", "lang", "dir", "checked", "disabled", "href", "placeholder", "contenteditable"});
    if ((name == "checked" && local != "input") || (name == "href" && local != "a")) {
      name = "class";
    }
    bool had = false;
    keep.push_back(attribute(e, name.c_str(), &had));
    const std::string old = keep.back();
    std::string value = name == "class" ? cls() + (one_in(3) ? " " + cls() : "") : name == "id" ? "i" + std::to_string(below(6)) : name == "lang" ? pick({"de", "en"})
        : name == "dir" ? pick({"rtl", "ltr", "auto"}) : std::to_string(below(2));
    if (had && one_in(3)) {
      gmark_tree_element_remove_attribute(e, nullptr, name.c_str());
      value = "(removed)";
    }
    else {
      EXPECT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, name.c_str(), value.data(), value.size()), GMARK_TREE_OK);
    }
    said = name + " of " + local + ": " + (had ? old : std::string("(none)")) + " -> " + value;
    keep.push_back(name);
    GMARK_CSS_Edit edit = attribute_edit(e, keep.back().c_str(), nullptr);
    if (had) {
      keep.push_back(old);
      edit.old_value = GMARK_CSS_String{keep.back().data(), keep.back().size()};
      edit.name = text_of(keep[keep.size() - 2].c_str());
    }
    return edit;
  }
};

TEST(CssRestyle, RandomEditsAreCovered) {
  const char * env = getenv("GMARK_RESTYLE_SEEDS");
  const unsigned seeds = env ? (unsigned)strtoul(env, nullptr, 10) : 150u;
  size_t edits = 0, changed = 0, answered = 0, every = 0, elements = 0, wrong = 0;
  const char * start = getenv("GMARK_RESTYLE_FIRST");
  const unsigned first = start ? (unsigned)strtoul(start, nullptr, 10) : 0u;
  for (unsigned seed = first; seed < first + seeds && wrong < 8; seed++) {
    Random r(seed);
    const std::string css = r.sheet();
    const std::string html = "<!DOCTYPE html><body>" + r.tree(0);
    Page p(html, css);
    std::map<const Node *, std::string> before = p.styles();
    for (int step = 0; step < 24; step++) {
      std::vector<std::string> keep;
      keep.reserve(8);
      std::string said;
      const GMARK_CSS_Edit edit = r.edit(p, keep, said);
      const std::map<const Node *, std::string> after = p.styles();
      const Page::Answer a = p.answer(edit);
      edits++;
      every += a.all;
      answered += a.elements.size();
      elements += after.size();
      for (const auto & s : after) {
        const auto was = before.find(s.first);
        /* An element made now may lie where a removed one lay, so an insertion is looked for by what was not there. */
        const bool differs = was == before.end() || was->second != s.second;
        changed += differs;
        if (differs && !a.covers(s.first)) {
          wrong++;
          ADD_FAILURE() << "seed " << seed << " step " << step << ": " << said << " does not answer a changed " << gmark_tree_element_local_name(s.first) << " class="
                        << attribute(s.first, "class") << "\n" << css << html;
          break;
        }
      }
      before = after;
    }
  }
  /* Too many is allowed and is slow: these keep the sweep from passing by answering everything. */
  EXPECT_EQ(every, 0u);
  EXPECT_LT(answered, elements / 4);
  EXPECT_GT(changed, edits / 10) << "the edits change styles";
  printf("seeds %u, edits %zu, elements seen %zu, changed %zu, answered %zu\n", seeds, edits, elements, changed, answered);
}

} // namespace
