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
 * The per-node stamps of a Markup document (tree_document.h, gmark_tree_node_data_generation() and gmark_tree_node_children_generation()): the stamp a node gets when it is made and
 * each time its data is set or its list of children changes, so that a consumer can tell that **this** text or **this** parent changed without walking the document.
 *
 * What the file holds to the code:
 *
 *   - A table of every public function that can change a node (the headers are read, so a function added to them without a row, or an exclusion with its reason, fails the test),
 *     each with the scenarios that exercise it and, for each, EXACTLY which nodes' data stamp and children stamp move. A node a scenario does not list must not move: that is the point of
 *     the feature, an unrelated node keeping its stamp. The same table is then run again with the first allocation failing, then the second, and so on until the call gets through: a call
 *     that fails moves nothing.
 *   - The paths that are not public: the parsers build trees by calls that no header names (appending characters to a text node, moving the children of one node to another, linking with no rule
 *     checked), and a parse is held to the same invariants.
 *   - The rules that need more than one document or a reused address: a node made later always has a larger stamp than any made earlier, a freed node's address reused by a new node does not
 *     repeat the old stamp, and a node cloned into another document has stamps of that document's clock.
 *
 * The mutation scenarios are also what tools/tree/plant-stamps.py plants defects in: a mutator that forgets its stamp, or moves the wrong one, must be caught here.
 */

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/html.h>
#include <ghoti.io/markup/tree.h>
#include <ghoti.io/markup/xml.h>

#include "../../src/tree/tree_internal.h"
#include "../tree_test_support.h"

namespace {

using Node = GMARK_Tree_Node;
using Status = GMARK_Tree_Status;

uint64_t dg(const Node * n) {
  return gmark_tree_node_data_generation(n);
}
uint64_t cg(const Node * n) {
  return gmark_tree_node_children_generation(n);
}

// ---------------------------------------------------------------------------
// The scene every scenario starts from
// ---------------------------------------------------------------------------

/*
 * document
 *   doctype `dt`
 *   html `html`
 *     body `body`: text `t1`, comment `c1`, processing instruction `pi`, CDATA `cd`, element `e` (text `t2`)
 *     element `u` (text `ut`)                       <- the unrelated subtree
 *     template `tm`, whose content `tc` holds text `tct`
 * detached: element `det`, text `dtt`, doctype `dtd`, fragment `fr` (texts `f1`, `f2`)
 */
struct Scene {
  FaultAllocator fa;
  GMARK_Tree_Document * doc = nullptr;
  std::map<std::string, Node *> by;
  std::vector<std::string> order;

  Scene() {
    GMARK_Tree_Options o = gmark_tree_options_default();
    o.allocator = &fa.alloc;
    EXPECT_EQ(gmark_tree_document_new(&o, &doc), GMARK_TREE_OK);
    name("root", gmark_tree_document_root(doc));
    name("dt", doctype("html"));
    name("html", element("html"));
    name("body", element("body"));
    name("t1", text("one"));
    name("c1", comment("c"));
    name("pi", pi("target", "data"));
    name("cd", cdata("cd"));
    name("e", element("e"));
    name("t2", text("two"));
    name("u", element("u"));
    name("ut", text("unrelated"));
    name("tm", element("template"));
    name("tct", text("in the template"));
    name("det", element("det"));
    name("dtt", text("detached"));
    name("dtd", doctype("other"));
    name("f1", text("f1"));
    name("f2", text("f2"));
    Node * fr = nullptr;
    EXPECT_EQ(gmark_tree_create_fragment(doc, &fr), GMARK_TREE_OK);
    name("fr", fr);
    EXPECT_EQ(gmark_tree_append_child(by["root"], by["dt"]), GMARK_TREE_OK);
    EXPECT_EQ(gmark_tree_append_child(by["root"], by["html"]), GMARK_TREE_OK);
    EXPECT_EQ(gmark_tree_append_child(by["html"], by["body"]), GMARK_TREE_OK);
    for (const char * k : {"t1", "c1", "pi", "cd", "e"}) {
      EXPECT_EQ(gmark_tree_append_child(by["body"], by[k]), GMARK_TREE_OK);
    }
    EXPECT_EQ(gmark_tree_append_child(by["e"], by["t2"]), GMARK_TREE_OK);
    EXPECT_EQ(gmark_tree_append_child(by["html"], by["u"]), GMARK_TREE_OK);
    EXPECT_EQ(gmark_tree_append_child(by["u"], by["ut"]), GMARK_TREE_OK);
    EXPECT_EQ(gmark_tree_append_child(by["html"], by["tm"]), GMARK_TREE_OK);
    Node * content = nullptr;
    EXPECT_EQ(gmark_tree_element_ensure_template_content(by["tm"], &content), GMARK_TREE_OK);
    name("tc", content);
    EXPECT_EQ(gmark_tree_append_child(content, by["tct"]), GMARK_TREE_OK);
    EXPECT_EQ(gmark_tree_append_child(by["fr"], by["f1"]), GMARK_TREE_OK);
    EXPECT_EQ(gmark_tree_append_child(by["fr"], by["f2"]), GMARK_TREE_OK);
    EXPECT_EQ(markup_check_invariants(doc), nullptr);
  }
  Scene(const Scene &) = delete;
  Scene & operator=(const Scene &) = delete;
  ~Scene() {
    gmark_tree_document_free(doc);
    EXPECT_TRUE(fa.live.empty()) << "a node or a string was leaked";
    EXPECT_EQ(fa.bad_frees, 0u);
  }

  void name(const std::string & label, Node * n) {
    ASSERT_NE(n, nullptr) << label;
    by[label] = n;
    order.push_back(label);
  }
  Node * element(const char * local) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, local, &n), GMARK_TREE_OK);
    return n;
  }
  Node * text(const char * data) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_text(doc, data, std::strlen(data), &n), GMARK_TREE_OK);
    return n;
  }
  Node * comment(const char * data) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_comment(doc, data, std::strlen(data), &n), GMARK_TREE_OK);
    return n;
  }
  Node * cdata(const char * data) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_cdata(doc, data, std::strlen(data), &n), GMARK_TREE_OK);
    return n;
  }
  Node * pi(const char * target, const char * data) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_processing_instruction(doc, target, data, std::strlen(data), &n), GMARK_TREE_OK);
    return n;
  }
  Node * doctype(const char * name_) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_doctype(doc, name_, nullptr, nullptr, &n), GMARK_TREE_OK);
    return n;
  }
  Node * operator[](const char * label) const {
    return by.at(label);
  }
};

struct Stamps {
  uint64_t data, children;
};

struct Snapshot {
  std::map<std::string, Stamps> at;
  uint64_t generation = 0;
  uint64_t highest = 0;  // the largest stamp of any node of the scene
};

Snapshot snapshot(const Scene & s) {
  Snapshot out;
  for (const std::string & label : s.order) {
    const Node * n = s.by.at(label);
    out.at[label] = {dg(n), cg(n)};
    out.highest = std::max({out.highest, dg(n), cg(n)});
  }
  out.generation = gmark_tree_document_generation(s.doc);
  return out;
}

// ---------------------------------------------------------------------------
// The table of mutators
// ---------------------------------------------------------------------------

struct Row {
  std::string api;                   // the public function the row exercises
  std::string what;                  // the scenario
  std::function<Status(Scene &, std::vector<Node *> &)> run;  // the call, and the nodes it made (to be held to "newer than everything")
  std::vector<std::string> data;     // the nodes whose data stamp moves, and no other
  std::vector<std::string> children; // the nodes whose children stamp moves, and no other
  Status want = GMARK_TREE_OK;       // what the call returns, when `any_status` is false
  bool any_status = false;
  std::function<void(Scene &)> prep; // what the scenario needs done first, before the stamps are read and before any allocation is failed
  std::vector<std::string> gone;     // nodes the call frees when it succeeds: not read afterwards
};

Status dtd_insert(Scene & s, const char * text) {
  return gmark_tree_doctype_insert_syntax(s["dt"], 0, GMARK_TREE_DTD_ELEMENT, text, std::strlen(text), nullptr);
}

std::vector<Row> make_table() {
  std::vector<Row> t;
  auto add = [&](const char * api, const char * what, std::function<Status(Scene &, std::vector<Node *> &)> run, std::vector<std::string> data, std::vector<std::string> children,
                 Status want = GMARK_TREE_OK) {
    Row r;
    r.api = api;
    r.what = what;
    r.run = std::move(run);
    r.data = std::move(data);
    r.children = std::move(children);
    r.want = want;
    t.push_back(std::move(r));
  };
  auto add_any = [&](const char * api, const char * what, std::function<Status(Scene &, std::vector<Node *> &)> run) {
    Row r;
    r.api = api;
    r.what = what;
    r.run = std::move(run);
    r.any_status = true;
    t.push_back(std::move(r));
  };
  using Made = std::vector<Node *>;
  auto prepare = [&](std::function<void(Scene &)> prep) { t.back().prep = std::move(prep); };

  // ---- the document: no node's stamp ----------------------------------------------------------------------------------------------------------------------
  add("gmark_tree_document_set_mode", "another mode", [](Scene & s, Made &) { gmark_tree_document_set_mode(s.doc, GMARK_TREE_MODE_QUIRKS); return GMARK_TREE_OK; }, {}, {});
  add("gmark_tree_document_set_encoding", "an encoding", [](Scene & s, Made &) { return gmark_tree_document_set_encoding(s.doc, "utf-8", GMARK_TREE_ENCODING_DECLARATION); }, {}, {});
  add("gmark_tree_document_set_xml_declaration", "a declaration", [](Scene & s, Made &) { return gmark_tree_document_set_xml_declaration(s.doc, "1.0", GMARK_TREE_STANDALONE_YES); }, {}, {});

  // ---- making a node: new stamps, and no other node moves ---------------------------------------------------------------------------------------------------
  add("gmark_tree_create_element", "an element", [](Scene & s, Made & m) {
    Node * n = nullptr;
    const Status st = gmark_tree_create_element(s.doc, nullptr, nullptr, "made", &n);
    if (n) m.push_back(n);
    return st;
  }, {}, {});
  add("gmark_tree_create_text", "a text node", [](Scene & s, Made & m) {
    Node * n = nullptr;
    const Status st = gmark_tree_create_text(s.doc, "x", 1, &n);
    if (n) m.push_back(n);
    return st;
  }, {}, {});
  add("gmark_tree_create_cdata", "a CDATA section", [](Scene & s, Made & m) {
    Node * n = nullptr;
    const Status st = gmark_tree_create_cdata(s.doc, "x", 1, &n);
    if (n) m.push_back(n);
    return st;
  }, {}, {});
  add("gmark_tree_create_comment", "a comment", [](Scene & s, Made & m) {
    Node * n = nullptr;
    const Status st = gmark_tree_create_comment(s.doc, "x", 1, &n);
    if (n) m.push_back(n);
    return st;
  }, {}, {});
  add("gmark_tree_create_processing_instruction", "a processing instruction", [](Scene & s, Made & m) {
    Node * n = nullptr;
    const Status st = gmark_tree_create_processing_instruction(s.doc, "t", "d", 1, &n);
    if (n) m.push_back(n);
    return st;
  }, {}, {});
  add("gmark_tree_create_entity_reference", "an entity reference", [](Scene & s, Made & m) {
    Node * n = nullptr;
    const Status st = gmark_tree_create_entity_reference(s.doc, "amp", 3, &n);
    if (n) m.push_back(n);
    return st;
  }, {}, {});
  add("gmark_tree_create_doctype", "a doctype", [](Scene & s, Made & m) {
    Node * n = nullptr;
    const Status st = gmark_tree_create_doctype(s.doc, "x", "pub", "sys", &n);
    if (n) m.push_back(n);
    return st;
  }, {}, {});
  add("gmark_tree_create_fragment", "a fragment", [](Scene & s, Made & m) {
    Node * n = nullptr;
    const Status st = gmark_tree_create_fragment(s.doc, &n);
    if (n) m.push_back(n);
    return st;
  }, {}, {});
  add("gmark_tree_create_text", "a refused one (bytes that are not UTF-8) makes nothing", [](Scene & s, Made & m) {
    Node * n = nullptr;
    const Status st = gmark_tree_create_text(s.doc, "\xff", 1, &n);
    if (n) m.push_back(n);
    return st;
  }, {}, {}, GMARK_TREE_E_ENCODING);

  // ---- a node's data: that node's data stamp, nothing else --------------------------------------------------------------------------------------------------
  add("gmark_tree_node_set_data", "a text node", [](Scene & s, Made &) { return gmark_tree_node_set_data(s["t1"], "other", 5); }, {"t1"}, {});
  add("gmark_tree_node_set_data", "a comment", [](Scene & s, Made &) { return gmark_tree_node_set_data(s["c1"], "other", 5); }, {"c1"}, {});
  add("gmark_tree_node_set_data", "a processing instruction", [](Scene & s, Made &) { return gmark_tree_node_set_data(s["pi"], "other", 5); }, {"pi"}, {});
  add("gmark_tree_node_set_data", "a CDATA section", [](Scene & s, Made &) { return gmark_tree_node_set_data(s["cd"], "", 0); }, {"cd"}, {});
  add("gmark_tree_node_set_data", "the data it already has (a set is a change, as for the document's generation)", [](Scene & s, Made &) { return gmark_tree_node_set_data(s["t1"], "one", 3); },
      {"t1"}, {});
  add("gmark_tree_node_set_data", "a text node in a template's content", [](Scene & s, Made &) { return gmark_tree_node_set_data(s["tct"], "x", 1); }, {"tct"}, {});
  add("gmark_tree_node_set_data", "a detached text node", [](Scene & s, Made &) { return gmark_tree_node_set_data(s["dtt"], "x", 1); }, {"dtt"}, {});
  add("gmark_tree_node_set_data", "bytes that are not UTF-8 are refused and move nothing", [](Scene & s, Made &) { return gmark_tree_node_set_data(s["t1"], "\xc3", 1); }, {}, {},
      GMARK_TREE_E_ENCODING);
  add("gmark_tree_node_set_data", "an element has no data and the call is refused", [](Scene & s, Made &) { return gmark_tree_node_set_data(s["body"], "x", 1); }, {}, {},
      GMARK_TREE_E_INVALID);

  // ---- a doctype's internal subset, an attribute, a location: neither stamp ---------------------------------------------------------------------------------------
  add("gmark_tree_doctype_insert_syntax", "a declaration", [](Scene & s, Made &) { return dtd_insert(s, "<!ELEMENT root ANY>"); }, {}, {});
  add("gmark_tree_doctype_insert_syntax", "a declaration that is not one is refused", [](Scene & s, Made &) { return dtd_insert(s, "<!ELEMENT"); }, {}, {}, GMARK_TREE_E_DTD_SYNTAX);
  add("gmark_tree_doctype_replace_syntax", "a declaration", [](Scene & s, Made &) {
    return gmark_tree_doctype_replace_syntax(s["dt"], 0, GMARK_TREE_DTD_ELEMENT, "<!ELEMENT root EMPTY>", 21, nullptr);
  }, {}, {});
  prepare([](Scene & s) { EXPECT_EQ(dtd_insert(s, "<!ELEMENT root ANY>"), GMARK_TREE_OK); });
  add("gmark_tree_doctype_move_syntax", "an item", [](Scene & s, Made &) { return gmark_tree_doctype_move_syntax(s["dt"], 0, 1, nullptr); }, {}, {});
  prepare([](Scene & s) {
    EXPECT_EQ(dtd_insert(s, "<!ELEMENT a ANY>"), GMARK_TREE_OK);
    EXPECT_EQ(dtd_insert(s, "<!ELEMENT b ANY>"), GMARK_TREE_OK);
  });
  add("gmark_tree_doctype_remove_syntax", "an item", [](Scene & s, Made &) { return gmark_tree_doctype_remove_syntax(s["dt"], 0, nullptr); }, {}, {});
  prepare([](Scene & s) { EXPECT_EQ(dtd_insert(s, "<!ELEMENT a ANY>"), GMARK_TREE_OK); });
  add("gmark_tree_node_set_location", "a location", [](Scene & s, Made &) {
    GMARK_Tree_Location loc;
    std::memset(&loc, 0, sizeof loc);
    loc.line = 7;
    gmark_tree_node_set_location(s["body"], &loc);
    gmark_tree_node_set_location(s["t1"], &loc);
    return GMARK_TREE_OK;
  }, {}, {});
  add("gmark_tree_element_set_attribute", "a new attribute", [](Scene & s, Made &) { return gmark_tree_element_set_attribute(s["body"], nullptr, nullptr, "class", "a", 1); }, {}, {});
  add("gmark_tree_element_set_attribute", "a new value of an attribute", [](Scene & s, Made &) { return gmark_tree_element_set_attribute(s["body"], nullptr, nullptr, "class", "b", 1); }, {}, {});
  prepare([](Scene & s) { EXPECT_EQ(gmark_tree_element_set_attribute(s["body"], nullptr, nullptr, "class", "a", 1), GMARK_TREE_OK); });
  add("gmark_tree_element_set_attribute", "an attribute of an element whose content is a template's", [](Scene & s, Made &) {
    return gmark_tree_element_set_attribute(s["tm"], nullptr, nullptr, "id", "x", 1);
  }, {}, {});
  add("gmark_tree_element_set_attribute", "a refused one", [](Scene & s, Made &) { return gmark_tree_element_set_attribute(s["body"], nullptr, nullptr, "", "v", 1); }, {}, {},
      GMARK_TREE_E_NAME);
  add("gmark_tree_element_remove_attribute", "an attribute", [](Scene & s, Made &) {
    return gmark_tree_element_remove_attribute(s["body"], nullptr, "class") ? GMARK_TREE_OK : GMARK_TREE_E_INVALID;
  }, {}, {});
  prepare([](Scene & s) { EXPECT_EQ(gmark_tree_element_set_attribute(s["body"], nullptr, nullptr, "class", "a", 1), GMARK_TREE_OK); });
  add("gmark_tree_element_remove_attribute", "one that is not there", [](Scene & s, Made &) { return gmark_tree_element_remove_attribute(s["body"], nullptr, "id") ? GMARK_TREE_OK : GMARK_TREE_E_INVALID; },
      {}, {}, GMARK_TREE_E_INVALID);
  add("gmark_tree_element_set_attribute_location", "a location", [](Scene & s, Made &) {
    GMARK_Tree_Location loc;
    std::memset(&loc, 0, sizeof loc);
    loc.line = 3;
    return gmark_tree_element_set_attribute_location(s["body"], 0, &loc);
  }, {}, {});
  prepare([](Scene & s) { EXPECT_EQ(gmark_tree_element_set_attribute(s["body"], nullptr, nullptr, "class", "a", 1), GMARK_TREE_OK); });
  add("gmark_tree_element_set_attribute_origin", "an origin", [](Scene & s, Made &) { return gmark_tree_element_set_attribute_origin(s["body"], 0, GMARK_TREE_ATTRIBUTE_DEFAULTED); }, {}, {});
  prepare([](Scene & s) { EXPECT_EQ(gmark_tree_element_set_attribute(s["body"], nullptr, nullptr, "class", "a", 1), GMARK_TREE_OK); });

  // ---- a template's content: a node of its own, and not one of the element's children --------------------------------------------------------------------------
  add("gmark_tree_element_ensure_template_content", "making the content (a new fragment; the element's own stamps stay)", [](Scene & s, Made & m) {
    Node * out = nullptr;
    const Status st = gmark_tree_element_ensure_template_content(s["body"], &out);
    if (out) m.push_back(out);
    return st;
  }, {}, {});
  add("gmark_tree_element_ensure_template_content", "asking again makes nothing", [](Scene & s, Made &) {
    Node * out = nullptr;
    return gmark_tree_element_ensure_template_content(s["tm"], &out);
  }, {}, {});

  // ---- a shadow root: a fragment of its own, as a template's content is ------------------------------------------------------------------------------------------
  const auto host = [](Scene & s) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_element(s.doc, GMARK_TREE_NS_HTML, nullptr, "div", &n), GMARK_TREE_OK);
    s.name("host", n);
  };
  add("gmark_tree_element_attach_shadow", "making the root (a new fragment; what the host shows changes, so its children stamp moves)", [](Scene & s, Made & m) {
    Node * out = nullptr;
    const Status st = gmark_tree_element_attach_shadow(s["host"], nullptr, &out);
    if (out) m.push_back(out);
    return st;
  }, {}, {"host"});
  prepare(host);
  add("gmark_tree_element_attach_shadow", "a second root is refused", [](Scene & s, Made &) { return gmark_tree_element_attach_shadow(s["host"], nullptr, nullptr); }, {}, {},
      GMARK_TREE_E_STATE);
  prepare([host](Scene & s) {
    host(s);
    EXPECT_EQ(gmark_tree_element_attach_shadow(s["host"], nullptr, nullptr), GMARK_TREE_OK);
  });

  // ---- the child list --------------------------------------------------------------------------------------------------------------------------------------------
  add("gmark_tree_insert_before", "a detached node before a child: the parent's list, and not the node's, its siblings', its ancestors' or the unrelated subtree's",
      [](Scene & s, Made &) { return gmark_tree_insert_before(s["body"], s["det"], s["t1"]); }, {}, {"body"});
  add("gmark_tree_insert_before", "a node from another parent: both parents' lists, and the node keeps its own stamps and its children's",
      [](Scene & s, Made &) { return gmark_tree_insert_before(s["u"], s["e"], s["ut"]); }, {}, {"body", "u"});
  add("gmark_tree_insert_before", "a subtree with children into a template's content (a subtree moved): only the two parents",
      [](Scene & s, Made &) { return gmark_tree_insert_before(s["tc"], s["e"], nullptr); }, {}, {"body", "tc"});
  add("gmark_tree_insert_before", "a fragment: the new parent's list and the fragment's, which it empties; the fragment's children keep their stamps",
      [](Scene & s, Made &) { return gmark_tree_insert_before(s["body"], s["fr"], s["c1"]); }, {}, {"body", "fr"});
  add("gmark_tree_insert_before", "an empty fragment changes nothing", [](Scene & s, Made &) { return gmark_tree_insert_before(s["body"], s["efr"], s["c1"]); }, {}, {});
  prepare([](Scene & s) {
    Node * empty = nullptr;
    EXPECT_EQ(gmark_tree_create_fragment(s.doc, &empty), GMARK_TREE_OK);
    s.name("efr", empty);
  });
  add("gmark_tree_insert_before", "a child before itself leaves the order and counts as a change of the parent, as for the document's generation",
      [](Scene & s, Made &) { return gmark_tree_insert_before(s["body"], s["c1"], s["c1"]); }, {}, {"body"});
  add("gmark_tree_insert_before", "a node into a template's content: the content's list, not the element's", [](Scene & s, Made &) { return gmark_tree_insert_before(s["tc"], s["det"], s["tct"]); },
      {}, {"tc"});
  add("gmark_tree_insert_before", "a node from the template's content out to a parent: the content's list and the parent's", [](Scene & s, Made &) {
    return gmark_tree_insert_before(s["u"], s["tct"], nullptr);
  }, {}, {"tc", "u"});
  add("gmark_tree_insert_before", "an ancestor into its descendant is refused and moves nothing", [](Scene & s, Made &) { return gmark_tree_insert_before(s["e"], s["body"], nullptr); }, {}, {},
      GMARK_TREE_E_HIERARCHY);
  add("gmark_tree_insert_before", "a reference that is not a child is refused and moves nothing", [](Scene & s, Made &) { return gmark_tree_insert_before(s["body"], s["det"], s["ut"]); },
      {}, {}, GMARK_TREE_E_INVALID);
  add("gmark_tree_insert_before", "a text node under the document is refused and moves nothing", [](Scene & s, Made &) { return gmark_tree_insert_before(s["root"], s["dtt"], nullptr); }, {}, {},
      GMARK_TREE_E_HIERARCHY);
  add("gmark_tree_append_child", "a detached node", [](Scene & s, Made &) { return gmark_tree_append_child(s["u"], s["det"]); }, {}, {"u"});
  add("gmark_tree_append_child", "a child of its own parent moves to the end: the parent's list", [](Scene & s, Made &) { return gmark_tree_append_child(s["body"], s["t1"]); }, {}, {"body"});
  add("gmark_tree_append_child", "a child of another parent", [](Scene & s, Made &) { return gmark_tree_append_child(s["u"], s["t1"]); }, {}, {"body", "u"});
  add("gmark_tree_append_child", "a fragment into a template's content", [](Scene & s, Made &) { return gmark_tree_append_child(s["tc"], s["fr"]); }, {}, {"tc", "fr"});
  add("gmark_tree_append_child", "a text node under a node that cannot hold one is refused", [](Scene & s, Made &) { return gmark_tree_append_child(s["t1"], s["dtt"]); }, {}, {},
      GMARK_TREE_E_HIERARCHY);
  add("gmark_tree_remove", "a child: the old parent's list, and not the node's own", [](Scene & s, Made &) { return gmark_tree_remove(s["t1"]); }, {}, {"body"});
  add("gmark_tree_remove", "a subtree: the old parent's list, and not the node's, nor its children's", [](Scene & s, Made &) { return gmark_tree_remove(s["e"]); }, {}, {"body"});
  add("gmark_tree_remove", "a node that is out of the tree is no change", [](Scene & s, Made &) { return gmark_tree_remove(s["det"]); }, {}, {});
  add("gmark_tree_remove", "the root is refused", [](Scene & s, Made &) { return gmark_tree_remove(s["root"]); }, {}, {}, GMARK_TREE_E_INVALID);
  add("gmark_tree_remove", "a template's content is refused", [](Scene & s, Made &) { return gmark_tree_remove(s["tc"]); }, {}, {}, GMARK_TREE_E_INVALID);
  add("gmark_tree_replace", "a child by a detached node: the parent's list", [](Scene & s, Made &) { return gmark_tree_replace(s["t1"], s["det"]); }, {}, {"body"});
  add("gmark_tree_replace", "a child by a fragment: the parent's list and the fragment's", [](Scene & s, Made &) { return gmark_tree_replace(s["t1"], s["fr"]); }, {}, {"body", "fr"});
  add("gmark_tree_replace", "a child by a node of another parent: both parents' lists", [](Scene & s, Made &) { return gmark_tree_replace(s["t1"], s["ut"]); }, {}, {"body", "u"});
  add("gmark_tree_replace", "a node by itself changes nothing", [](Scene & s, Made &) { return gmark_tree_replace(s["t1"], s["t1"]); }, {}, {});
  add("gmark_tree_replace", "a node that is not in a tree is refused", [](Scene & s, Made &) { return gmark_tree_replace(s["det"], s["dtt"]); }, {}, {}, GMARK_TREE_E_INVALID);
  add("gmark_tree_replace", "a refusal moves nothing", [](Scene & s, Made &) { return gmark_tree_replace(s["e"], s["body"]); }, {}, {}, GMARK_TREE_E_HIERARCHY);
  add("gmark_tree_node_free", "a detached node", [](Scene & s, Made &) { return gmark_tree_node_free(s["det"]); }, {}, {});
  t.back().gone = {"det"};
  add("gmark_tree_node_free", "a node in the tree is refused", [](Scene & s, Made &) { return gmark_tree_node_free(s["body"]); }, {}, {}, GMARK_TREE_E_STATE);

  // ---- a copy: new nodes; the original, and every other node, keep their stamps ----------------------------------------------------------------------------------
  add("gmark_tree_clone", "a subtree, deep", [](Scene & s, Made & m) {
    Node * out = nullptr;
    const Status st = gmark_tree_clone(s.doc, s["body"], true, &out);
    if (out) m.push_back(out);
    return st;
  }, {}, {});
  add("gmark_tree_clone", "a text node", [](Scene & s, Made & m) {
    Node * out = nullptr;
    const Status st = gmark_tree_clone(s.doc, s["t1"], false, &out);
    if (out) m.push_back(out);
    return st;
  }, {}, {});
  add("gmark_tree_clone", "a template with its content", [](Scene & s, Made & m) {
    Node * out = nullptr;
    const Status st = gmark_tree_clone(s.doc, s["tm"], true, &out);
    if (out) m.push_back(out);
    return st;
  }, {}, {});

  // ---- the XML validator reads the tree and keeps its evidence in the document -----------------------------------------------------------------------------------
  add_any("gmark_xml_revalidate", "a hand-built document", [](Scene & s, Made &) {
    GMARK_XML_Validation_Result r;
    GMARK_XML_Error e;
    return static_cast<Status>(gmark_xml_revalidate(s.doc, nullptr, &r, &e) == GMARK_XML_OK ? GMARK_TREE_OK : GMARK_TREE_E_INVALID);
  });
  add_any("gmark_xml_refresh_external_dtd", "a document with no external subset", [](Scene & s, Made &) {
    GMARK_XML_Validation_Result r;
    GMARK_XML_Error e;
    return static_cast<Status>(gmark_xml_refresh_external_dtd(s.doc, nullptr, &r, &e) == GMARK_XML_OK ? GMARK_TREE_OK : GMARK_TREE_E_INVALID);
  });
  return t;
}

/// Public functions of the headers that change something, and are not rows, with the reason. A function that is neither a row nor here fails EveryMutatorOfTheHeadersIsInTheTable.
const std::map<std::string, std::string> & excluded() {
  static const std::map<std::string, std::string> e = {
      {"gmark_tree_document_free", "it ends the document: there is no node left to ask for a stamp"},
  };
  return e;
}

/// The names of the public functions in a header's text that take a node or a document they may change: `GMARK_API ... name(... GMARK_Tree_Node * x ...)` or a `GMARK_Tree_Document * x`,
/// neither const nor a pointer to a pointer (an out parameter).
std::vector<std::string> mutators_in(const std::string & text) {
  std::vector<std::string> out;
  size_t at = 0;
  while ((at = text.find("GMARK_API", at)) != std::string::npos) {
    const size_t end = text.find(';', at);
    if (end == std::string::npos) {
      break;
    }
    const std::string decl = text.substr(at, end - at);
    const size_t open = decl.find('(');
    if (open != std::string::npos) {
      const std::string params = decl.substr(open);
      bool takes = false;
      for (const char * type : {"GMARK_Tree_Node", "GMARK_Tree_Document"}) {
        const size_t len = std::strlen(type);
        for (size_t at2 = params.find(type); at2 != std::string::npos; at2 = params.find(type, at2 + len)) {
          // the identifier must end here (GMARK_Tree_Node_Something is another type)
          if (at2 + len < params.size() && (std::isalnum(static_cast<unsigned char>(params[at2 + len])) || params[at2 + len] == '_')) {
            continue;
          }
          size_t b2 = at2;
          while (b2 > 0 && std::isspace(static_cast<unsigned char>(params[b2 - 1]))) {
            b2--;
          }
          const bool is_const = b2 >= 5 && params.compare(b2 - 5, 5, "const") == 0;
          size_t f = at2 + len, stars = 0;
          for (; f < params.size() && (std::isspace(static_cast<unsigned char>(params[f])) || params[f] == '*'); f++) {
            stars += params[f] == '*';
          }
          if (!is_const && stars == 1) {
            takes = true;
          }
        }
      }
      size_t b = open;
      while (b > 0 && (std::isalnum(static_cast<unsigned char>(decl[b - 1])) || decl[b - 1] == '_')) {
        b--;
      }
      const std::string name = decl.substr(b, open - b);
      if (takes && name.rfind("gmark_", 0) == 0) {
        out.push_back(name);
      }
    }
    at = end;
  }
  return out;
}

std::set<std::string> mutators_of_the_headers() {
  const std::string here = __FILE__;
  const std::filesystem::path dir = std::filesystem::path(here.substr(0, here.find_last_of('/'))) / ".." / ".." / "include" / "ghoti.io" / "markup";
  std::set<std::string> found;
  for (const auto & entry : std::filesystem::recursive_directory_iterator(dir)) {
    if (entry.path().extension() != ".h") {
      continue;
    }
    std::ifstream in(entry.path(), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    for (const std::string & n : mutators_in(ss.str())) {
      found.insert(n);
    }
  }
  return found;
}

TEST(MarkupStamps, EveryMutatorOfTheHeadersIsInTheTableOrExcludedWithAReason) {
  const std::set<std::string> found = mutators_of_the_headers();
  EXPECT_GE(found.size(), 28u) << "the reading found the mutators";
  std::set<std::string> rows;
  for (const Row & r : make_table()) {
    rows.insert(r.api);
  }
  for (const std::string & f : found) {
    EXPECT_TRUE(rows.count(f) || excluded().count(f)) << f << " can change a node or a document and has no row in the table of stamps";
  }
  for (const std::string & r : rows) {
    EXPECT_TRUE(found.count(r)) << r << " is in the table and no header declares it as a function that takes a node or a document it may change";
    EXPECT_EQ(excluded().count(r), 0u) << r << " is both a row and excluded";
  }
  for (const auto & e : excluded()) {
    EXPECT_TRUE(found.count(e.first)) << e.first << " is excluded and no header has it";
    EXPECT_FALSE(e.second.empty());
  }
  // the control: the reading, run on a header with a mutator the table does not know, finds it, and passes over what it must not take
  const std::string synthetic =
      "GMARK_API Status gmark_tree_made_up(GMARK_Tree_Node * node);\n"
      "GMARK_API Status gmark_tree_made_up_doc(int x, GMARK_Tree_Document * doc);\n"
      "GMARK_API Status gmark_tree_reads(const GMARK_Tree_Node * node);\n"
      "GMARK_API Status gmark_tree_out_only(GMARK_Tree_Node ** out);\n"
      "GMARK_API Status gmark_tree_reads_doc(const GMARK_Tree_Document * doc, GMARK_Tree_Node ** out);\n";
  const std::vector<std::string> control = mutators_in(synthetic);
  ASSERT_EQ(control.size(), 2u);
  EXPECT_EQ(control[0], "gmark_tree_made_up");
  EXPECT_EQ(control[1], "gmark_tree_made_up_doc");
  EXPECT_EQ(rows.count(control[0]) + excluded().count(control[0]), 0u) << "and the table has neither, which is what fails the test above";
}

// ---------------------------------------------------------------------------
// The builders' own calls: what no header names
// ---------------------------------------------------------------------------

/// The same table for the calls the parsers and clone() build trees with (tree_internal.h): linking with no rule checked, moving all the children of one node to another, appending characters to a
/// text node. They are not part of the interface, and they are where a parser changes a tree that is already built (the adoption agency moves a node's children, a text node gets more characters).
std::vector<Row> make_internal_table() {
  std::vector<Row> t;
  auto add = [&](const char * api, const char * what, std::function<Status(Scene &, std::vector<Node *> &)> run, std::vector<std::string> data, std::vector<std::string> children) {
    Row r;
    r.api = api;
    r.what = what;
    r.run = std::move(run);
    r.data = std::move(data);
    r.children = std::move(children);
    t.push_back(std::move(r));
  };
  using Made = std::vector<Node *>;
  add("markup_append_unchecked", "a detached node", [](Scene & s, Made &) { markup_append_unchecked(s["u"], s["det"]); return GMARK_TREE_OK; }, {}, {"u"});
  add("markup_append_unchecked", "a detached text node",
      [](Scene & s, Made &) { markup_append_unchecked(s["u"], s["dtt"]); return GMARK_TREE_OK; }, {}, {"u"});
  add("markup_insert_unchecked", "a detached node before a child", [](Scene & s, Made &) { markup_insert_unchecked(s["body"], s["det"], s["t1"]); return GMARK_TREE_OK; }, {}, {"body"});
  add("markup_insert_unchecked", "a node of another parent: both lists", [](Scene & s, Made &) { markup_insert_unchecked(s["u"], s["t1"], nullptr); return GMARK_TREE_OK; }, {}, {"body", "u"});
  add("markup_detach_unchecked", "a child", [](Scene & s, Made &) { markup_detach_unchecked(s["t1"]); return GMARK_TREE_OK; }, {}, {"body"});
  add("markup_detach_unchecked", "a node that has no parent changes nothing", [](Scene & s, Made &) { markup_detach_unchecked(s["det"]); return GMARK_TREE_OK; }, {}, {});
  add("markup_move_children_unchecked", "every child of one node to the end of another's: both lists, none of the children's stamps",
      [](Scene & s, Made &) { markup_move_children_unchecked(s["body"], s["u"]); return GMARK_TREE_OK; }, {}, {"body", "u"});
  add("markup_move_children_unchecked", "from a node that has none changes nothing", [](Scene & s, Made &) { markup_move_children_unchecked(s["det"], s["u"]); return GMARK_TREE_OK; }, {}, {});
  add("markup_move_children_unchecked", "into a node that has none", [](Scene & s, Made &) { markup_move_children_unchecked(s["body"], s["det"]); return GMARK_TREE_OK; }, {}, {"body", "det"});
  add("markup_set_content_unchecked", "a detached fragment as an element's content: the content is not one of the element's children",
      [](Scene & s, Made &) { markup_set_content_unchecked(s["det"], s["fr"]); return GMARK_TREE_OK; }, {}, {});
  add("markup_text_append", "characters to a text node", [](Scene & s, Made &) {
    size_t cap = 0;
    return markup_text_append(s.doc, s["t1"], &cap, "more", 4);
  }, {"t1"}, {});
  add("markup_text_append", "characters to a comment", [](Scene & s, Made &) {
    size_t cap = 0;
    return markup_text_append(s.doc, s["c1"], &cap, "more", 4);
  }, {"c1"}, {});
  add("markup_text_append", "twice, the second into the buffer the first grew", [](Scene & s, Made &) {
    size_t cap = 0;
    const Status st = markup_text_append(s.doc, s["t1"], &cap, "more", 4);
    return st == GMARK_TREE_OK ? markup_text_append(s.doc, s["t1"], &cap, "again", 5) : st;
  }, {"t1"}, {});
  add("markup_discard_detached", "a detached node", [](Scene & s, Made &) { markup_discard_detached(s.doc, s["det"]); return GMARK_TREE_OK; }, {}, {});
  t.back().gone = {"det"};
  return t;
}

const std::map<std::string, std::string> & internal_excluded() {
  static const std::map<std::string, std::string> e = {
      {"markup_free_subtree", "it releases a subtree whose top is on no list, and every node in it, including the one it is called on: nothing is left to ask"},
  };
  return e;
}

/// The names in tree_internal.h of the calls that change a tree already built: those that link or move with no rule checked, append characters, or release a detached subtree.
std::set<std::string> internal_mutators() {
  const std::string here = __FILE__;
  std::ifstream in(here.substr(0, here.find_last_of('/')) + "/../../src/tree/tree_internal.h", std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  const std::string text = ss.str();
  std::set<std::string> out;
  for (size_t at = text.find("markup_"); at != std::string::npos; at = text.find("markup_", at + 1)) {
    if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_')) {
      continue;
    }
    size_t e = at;
    while (e < text.size() && (std::islower(static_cast<unsigned char>(text[e])) || text[e] == '_')) {
      e++;
    }
    size_t f = e;
    while (f < text.size() && std::isspace(static_cast<unsigned char>(text[f]))) {
      f++;
    }
    const std::string name = text.substr(at, e - at);
    const bool ends = name.size() > 10 && name.compare(name.size() - 10, 10, "_unchecked") == 0;
    if (f < text.size() && text[f] == '(' && (ends || name == "markup_text_append" || name == "markup_discard_detached" || name == "markup_free_subtree")) {
      out.insert(name);
    }
  }
  return out;
}

TEST(MarkupStamps, EveryCallTheBuildersMakeInTheInternalHeaderIsInTheTableOrExcludedWithAReason) {
  const std::set<std::string> found = internal_mutators();
  EXPECT_GE(found.size(), 8u) << "the reading found them";
  std::set<std::string> rows;
  for (const Row & r : make_internal_table()) {
    rows.insert(r.api);
  }
  for (const std::string & f : found) {
    EXPECT_TRUE(rows.count(f) || internal_excluded().count(f)) << f << " changes a tree and has no row in the table of the builders' calls";
  }
  for (const std::string & r : rows) {
    EXPECT_TRUE(found.count(r)) << r << " is a row and tree_internal.h does not declare it";
  }
  for (const auto & e : internal_excluded()) {
    EXPECT_TRUE(found.count(e.first)) << e.first << " is excluded and tree_internal.h does not declare it";
  }
}

// ---------------------------------------------------------------------------
// Running a row
// ---------------------------------------------------------------------------

struct Counters {
  size_t runs = 0;       // rows run with no failure injected
  size_t failures = 0;   // runs in which an allocation was failed and the call reported it
  size_t survived = 0;   // runs in which an allocation was failed and the call went on without it
  size_t expected_moves = 0, expected_still = 0;  // stamps held to "moves" and to "stays", for a denominator
  size_t made = 0;       // nodes held to "newer than everything"
};

/// Run one row, the `fail_at`-th allocation failing (0: none). Returns whether an allocation was failed.
bool run_row(const Row & row, size_t fail_at, Counters & c) {
  Scene s;
  if (row.prep) {
    row.prep(s);
  }
  const Snapshot before = snapshot(s);
  std::vector<Node *> made;
  s.fa.arm(fail_at);
  const Status status = row.run(s, made);
  const bool failed = s.fa.failed;
  s.fa.disarm();
  const std::string where = row.api + " (" + row.what + ")" + (fail_at ? ", allocation " + std::to_string(fail_at) + " failing" : "");

  const bool oom = failed && status == GMARK_TREE_E_OOM;
  if (oom) {
    c.failures++;
  }
  else if (failed) {
    c.survived++;
  }
  else if (fail_at == 0) {
    c.runs++;
  }
  if (!oom && !row.any_status) {
    EXPECT_EQ(status, row.want) << where;
  }
  for (const std::string & g : row.gone) {
    s.order.erase(std::remove(s.order.begin(), s.order.end(), g), s.order.end());
  }
  const Snapshot after = snapshot(s);
  bool any_moved = false;
  for (const std::string & label : s.order) {
    const bool wants_data = !oom && std::find(row.data.begin(), row.data.end(), label) != row.data.end();
    const bool wants_children = !oom && std::find(row.children.begin(), row.children.end(), label) != row.children.end();
    const Stamps b = before.at.at(label), a = after.at.at(label);
    // a refused or unchanging row moves nothing; a row that names a node moves exactly that stamp
    if (!row.any_status || oom) {
      if (wants_data) {
        EXPECT_GT(a.data, b.data) << where << ": the data stamp of " << label << " did not move";
        c.expected_moves++;
      }
      else {
        EXPECT_EQ(a.data, b.data) << where << ": the data stamp of " << label << " moved";
        c.expected_still++;
      }
      if (wants_children) {
        EXPECT_GT(a.children, b.children) << where << ": the children stamp of " << label << " did not move";
        c.expected_moves++;
      }
      else {
        EXPECT_EQ(a.children, b.children) << where << ": the children stamp of " << label << " moved";
        c.expected_still++;
      }
    }
    else {
      EXPECT_EQ(a.data, b.data) << where << ": the data stamp of " << label << " moved";
      EXPECT_EQ(a.children, b.children) << where << ": the children stamp of " << label << " moved";
      c.expected_still += 2;
    }
    any_moved |= a.data != b.data || a.children != b.children;
  }
  // a stamp moves only with the document's generation, so a consumer that skips on the generation never skips a change of a stamp
  if (any_moved) {
    EXPECT_GT(after.generation, before.generation) << where << ": a stamp moved and the generation did not";
  }
  // a node the call made is newer than every node that was there
  std::set<uint64_t> seen;
  for (const Node * n : made) {
    EXPECT_GT(dg(n), before.highest) << where;
    EXPECT_GT(cg(n), before.highest) << where;
    EXPECT_TRUE(seen.insert(dg(n)).second) << where << ": two nodes of one call share a stamp";
    c.made++;
  }
  const char * problem = markup_check_invariants(s.doc);
  EXPECT_STREQ(problem ? problem : "ok", "ok") << where;
  return failed;
}

TEST(MarkupStamps, EachMutatorMovesTheStampsItShouldAndNoOtherNode) {
  Counters c;
  std::set<std::string> apis;
  for (const Row & row : make_table()) {
    apis.insert(row.api);
    run_row(row, 0, c);
  }
  EXPECT_GT(c.runs, 70u);
  EXPECT_GT(c.expected_moves, 25u) << "stamps held to moving";
  EXPECT_GT(c.expected_still, 2000u) << "stamps held to staying (the unrelated nodes the feature exists for)";
  EXPECT_GT(c.made, 8u);
  // the denominator: a table of scenarios that moved nothing would hold everything to "stays" and pass
  size_t with_moves = 0;
  for (const Row & row : make_table()) {
    with_moves += !row.data.empty() || !row.children.empty();
  }
  EXPECT_GT(with_moves, 18u);
}

TEST(MarkupStamps, EachCallTheBuildersMakeMovesTheStampsItShouldAndNoOtherNode) {
  Counters c;
  for (const Row & row : make_internal_table()) {
    run_row(row, 0, c);
  }
  EXPECT_GT(c.runs, 10u);
  EXPECT_GT(c.expected_moves, 8u);
  EXPECT_GT(c.expected_still, 500u);
}

TEST(MarkupStamps, AFailedAllocationMovesNothingAndACallThatGetsThroughMovesWhatItShould) {
  Counters c;
  size_t rows_that_allocate = 0;
  std::vector<Row> all = make_table();
  for (Row & r : make_internal_table()) {
    all.push_back(std::move(r));
  }
  for (const Row & row : all) {
    if (row.want != GMARK_TREE_OK) {
      continue;  // a refused call is checked with no failure: it allocates nothing before it refuses
    }
    bool any = false;
    for (size_t n = 1; n < 400; n++) {
      if (!run_row(row, n, c)) {
        break;
      }
      any = true;
      ASSERT_LT(n, 399u) << row.api << " (" << row.what << ") never got through";
    }
    rows_that_allocate += any;
  }
  EXPECT_GT(c.failures, 40u) << "allocations failed, and the call said so";
  EXPECT_GT(rows_that_allocate, 12u);
}

// ---------------------------------------------------------------------------
// What the table cannot say
// ---------------------------------------------------------------------------

TEST(MarkupStamps, NullIsZero) {
  EXPECT_EQ(gmark_tree_node_data_generation(nullptr), 0u);
  EXPECT_EQ(gmark_tree_node_children_generation(nullptr), 0u);
}

TEST(MarkupStamps, ANodeThatIsNeverChangedKeepsTheStampItWasMadeWithAndTheStampsAreNotZero) {
  Scene s;
  for (const std::string & label : s.order) {
    EXPECT_GT(dg(s[label.c_str()]), 0u) << label;
    EXPECT_GT(cg(s[label.c_str()]), 0u) << label;
  }
  // an element made and never touched: both stamps are the one it was made with
  Node * e = s.element("fresh");
  EXPECT_EQ(dg(e), cg(e));
  const uint64_t made = dg(e);
  ASSERT_EQ(gmark_tree_append_child(s["u"], e), GMARK_TREE_OK);
  EXPECT_EQ(dg(e), made) << "linking moves the parent's list";
  EXPECT_EQ(cg(e), made);
  ASSERT_EQ(gmark_tree_remove(e), GMARK_TREE_OK);
  EXPECT_EQ(dg(e), made);
  EXPECT_EQ(cg(e), made);
}

TEST(MarkupStamps, AChangeDeepInTheTreeMovesTheStampOfTheNodeItHappenedInAndNoAncestor) {
  Scene s;
  // a chain: html > body > e > a > b > c > text
  Node * parent = s["e"];
  std::vector<Node *> chain = {s["root"], s["html"], s["body"], s["e"]};
  for (const char * name : {"a", "b", "c"}) {
    Node * n = s.element(name);
    ASSERT_EQ(gmark_tree_append_child(parent, n), GMARK_TREE_OK);
    chain.push_back(n);
    parent = n;
  }
  Node * leaf = s.text("deep");
  ASSERT_EQ(gmark_tree_append_child(parent, leaf), GMARK_TREE_OK);
  std::vector<uint64_t> d, c;
  for (Node * n : chain) {
    d.push_back(dg(n));
    c.push_back(cg(n));
  }
  const uint64_t leaf_children = cg(leaf);
  ASSERT_EQ(gmark_tree_node_set_data(leaf, "changed", 7), GMARK_TREE_OK);
  for (size_t i = 0; i < chain.size(); i++) {
    EXPECT_EQ(dg(chain[i]), d[i]) << "an ancestor's data stamp, level " << i;
    EXPECT_EQ(cg(chain[i]), c[i]) << "an ancestor's children stamp, level " << i;
  }
  EXPECT_EQ(cg(leaf), leaf_children);
  Node * more = s.text("more");
  ASSERT_EQ(gmark_tree_append_child(parent, more), GMARK_TREE_OK);
  for (size_t i = 0; i + 1 < chain.size(); i++) {
    EXPECT_EQ(cg(chain[i]), c[i]) << "inserting into the deepest parent moves no ancestor, level " << i;
  }
  EXPECT_GT(cg(chain.back()), c.back());
}

TEST(MarkupStamps, OneChangeInALargeDocumentMovesOneStampAndTheOthersStayThePoint) {
  Scene s;
  std::vector<Node *> paragraphs, texts;
  for (int i = 0; i < 2000; i++) {
    Node * p = s.element("p");
    Node * t = s.text("some text");
    ASSERT_EQ(gmark_tree_append_child(s["u"], p), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_append_child(p, t), GMARK_TREE_OK);
    paragraphs.push_back(p);
    texts.push_back(t);
  }
  std::vector<uint64_t> td, pc;
  for (size_t i = 0; i < paragraphs.size(); i++) {
    td.push_back(dg(texts[i]));
    pc.push_back(cg(paragraphs[i]));
  }
  const uint64_t u = cg(s["u"]), body = cg(s["body"]);
  ASSERT_EQ(gmark_tree_node_set_data(texts[1234], "changed", 7), GMARK_TREE_OK);
  Node * extra = s.text("extra");
  ASSERT_EQ(gmark_tree_append_child(paragraphs[777], extra), GMARK_TREE_OK);
  size_t moved_data = 0, moved_children = 0;
  for (size_t i = 0; i < paragraphs.size(); i++) {
    moved_data += dg(texts[i]) != td[i];
    moved_children += cg(paragraphs[i]) != pc[i];
  }
  EXPECT_EQ(moved_data, 1u);
  EXPECT_EQ(moved_children, 1u);
  EXPECT_NE(dg(texts[1234]), td[1234]);
  EXPECT_NE(cg(paragraphs[777]), pc[777]);
  EXPECT_EQ(cg(s["u"]), u);
  EXPECT_EQ(cg(s["body"]), body);
}

TEST(MarkupStamps, AMovedSubtreeKeepsEveryStampInsideItAndTheTwoParentsMove) {
  Scene s;
  Node * deep = s.element("deep");
  Node * leaf = s.text("leaf");
  ASSERT_EQ(gmark_tree_append_child(s["e"], deep), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(deep, leaf), GMARK_TREE_OK);
  const Stamps top = {dg(s["e"]), cg(s["e"])}, mid = {dg(deep), cg(deep)}, low = {dg(leaf), cg(leaf)};
  const uint64_t old_parent = cg(s["body"]), new_parent = cg(s["u"]);
  ASSERT_EQ(gmark_tree_append_child(s["u"], s["e"]), GMARK_TREE_OK);
  EXPECT_EQ(dg(s["e"]), top.data);
  EXPECT_EQ(cg(s["e"]), top.children);
  EXPECT_EQ(dg(deep), mid.data);
  EXPECT_EQ(cg(deep), mid.children);
  EXPECT_EQ(dg(leaf), low.data);
  EXPECT_EQ(cg(leaf), low.children);
  EXPECT_GT(cg(s["body"]), old_parent);
  EXPECT_GT(cg(s["u"]), new_parent);
}

TEST(MarkupStamps, TheStampMovesBeforeTheCallReturnsSoAReaderBetweenTwoCallsNeverSeesTheOldOne) {
  // a consumer remembers (node, stamp) and compares: a change, then a read, then another change, then a read; each read sees a stamp it has not seen before
  Scene s;
  std::set<uint64_t> seen = {cg(s["body"])};
  for (int i = 0; i < 50; i++) {
    Node * n = s.element("x");
    ASSERT_EQ(gmark_tree_append_child(s["body"], n), GMARK_TREE_OK);
    EXPECT_TRUE(seen.insert(cg(s["body"])).second) << "an insertion " << i;
    ASSERT_EQ(gmark_tree_remove(n), GMARK_TREE_OK);
    EXPECT_TRUE(seen.insert(cg(s["body"])).second) << "a removal " << i;
  }
  seen = {dg(s["t1"])};
  for (int i = 0; i < 50; i++) {
    ASSERT_EQ(gmark_tree_node_set_data(s["t1"], "same", 4), GMARK_TREE_OK);
    EXPECT_TRUE(seen.insert(dg(s["t1"])).second) << "a set " << i;
  }
}

// ---------------------------------------------------------------------------
// Creation, and an address that is reused
// ---------------------------------------------------------------------------

/// An allocator that hands a freed block back to the next request of that size, most recent first, so that a node freed and a node made afterwards are at one address whatever the C library
/// (or a sanitizer's quarantine) would have done.
struct RecyclingAllocator {
  GMARK_Allocator alloc;
  std::unordered_map<void *, size_t> sizes;
  std::map<size_t, std::vector<void *>> pool;
  size_t reused = 0;

  RecyclingAllocator() {
    alloc.ctx = this;
    alloc.malloc_fn = &RecyclingAllocator::do_malloc;
    alloc.calloc_fn = &RecyclingAllocator::do_calloc;
    alloc.realloc_fn = &RecyclingAllocator::do_realloc;
    alloc.free_fn = &RecyclingAllocator::do_free;
  }
  ~RecyclingAllocator() {
    for (auto & kv : pool) {
      for (void * p : kv.second) {
        std::free(p);
      }
    }
    for (auto & kv : sizes) {
      std::free(kv.first);
    }
  }
  void * take(size_t size) {
    auto it = pool.find(size);
    if (it != pool.end() && !it->second.empty()) {
      void * p = it->second.back();
      it->second.pop_back();
      sizes[p] = size;
      reused++;
      return p;
    }
    void * p = std::malloc(size ? size : 1);
    if (p) {
      sizes[p] = size;
    }
    return p;
  }
  static void * do_malloc(void * ctx, size_t size) {
    return static_cast<RecyclingAllocator *>(ctx)->take(size);
  }
  static void * do_calloc(void * ctx, size_t n, size_t size) {
    void * p = static_cast<RecyclingAllocator *>(ctx)->take(n * size);
    if (p) {
      std::memset(p, 0, n * size);
    }
    return p;
  }
  static void do_free(void * ctx, void * p) {
    auto * self = static_cast<RecyclingAllocator *>(ctx);
    if (!p) {
      return;
    }
    auto it = self->sizes.find(p);
    if (it == self->sizes.end()) {
      return;
    }
    self->pool[it->second].push_back(p);
    self->sizes.erase(it);
  }
  static void * do_realloc(void * ctx, void * p, size_t size) {
    auto * self = static_cast<RecyclingAllocator *>(ctx);
    void * q = self->take(size);
    if (q && p) {
      auto it = self->sizes.find(p);
      if (it != self->sizes.end()) {
        std::memcpy(q, p, it->second < size ? it->second : size);
        do_free(ctx, p);
      }
    }
    return q;
  }
};

struct RecyclingDoc {
  RecyclingAllocator ra;
  GMARK_Tree_Document * doc = nullptr;
  RecyclingDoc() {
    GMARK_Tree_Options o = gmark_tree_options_default();
    o.allocator = &ra.alloc;
    EXPECT_EQ(gmark_tree_document_new(&o, &doc), GMARK_TREE_OK);
  }
  ~RecyclingDoc() {
    gmark_tree_document_free(doc);
  }
};

TEST(MarkupStamps, ANodeThatTakesTheAddressOfAFreedOneNeverRepeatsItsStamps) {
  RecyclingDoc d;
  size_t same_address = 0;
  std::set<uint64_t> issued;
  for (int i = 0; i < 200; i++) {
    Node * n = nullptr;
    // alternate kinds so that both the element size and the text size are reused
    ASSERT_EQ(i % 2 ? gmark_tree_create_text(d.doc, "x", 1, &n) : gmark_tree_create_element(d.doc, nullptr, nullptr, "e", &n), GMARK_TREE_OK);
    EXPECT_TRUE(issued.insert(dg(n)).second) << "the stamp of a node made at step " << i << " was issued before";
    // the data stamp and the children stamp of a new node are the same number; the next node's are larger than both
    EXPECT_EQ(dg(n), cg(n));
    const uint64_t first = dg(n);
    ASSERT_EQ(gmark_tree_node_free(n), GMARK_TREE_OK);
    // the next node of this kind lands where this one was
    Node * again = nullptr;
    ASSERT_EQ(i % 2 ? gmark_tree_create_text(d.doc, "x", 1, &again) : gmark_tree_create_element(d.doc, nullptr, nullptr, "e", &again), GMARK_TREE_OK);
    if (again == n) {
      same_address++;
    }
    EXPECT_GT(dg(again), first) << "a node made after another is newer, at the same address too";
    EXPECT_TRUE(issued.insert(dg(again)).second);
    ASSERT_EQ(gmark_tree_node_free(again), GMARK_TREE_OK);
  }
  EXPECT_GT(same_address, 150u) << "the allocator did put a new node where the freed one was";
}

TEST(MarkupStamps, AFreedNodeInATreeThatIsRebuiltAtTheSameAddressesRepeatsNoStamp) {
  RecyclingDoc d;
  // build a tree, record every node's address and stamps, free the whole of it (a removed subtree), build the same shape again: each node is somewhere that was somebody's
  GMARK_Tree_Node * parent = nullptr;
  ASSERT_EQ(gmark_tree_create_element(d.doc, nullptr, nullptr, "outer", &parent), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(gmark_tree_document_root(d.doc), parent), GMARK_TREE_OK);
  std::map<Node *, Stamps> old;
  std::vector<Node *> kids;
  for (int i = 0; i < 20; i++) {
    Node * t = nullptr;
    ASSERT_EQ(gmark_tree_create_text(d.doc, "t", 1, &t), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_append_child(parent, t), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_node_set_data(t, "changed", 7), GMARK_TREE_OK);
    old[t] = {dg(t), cg(t)};
    kids.push_back(t);
  }
  old[parent] = {dg(parent), cg(parent)};
  ASSERT_EQ(gmark_tree_remove(parent), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_node_free(parent), GMARK_TREE_OK);
  size_t same = 0;
  std::vector<Node *> again;
  for (int i = 0; i < 20; i++) {
    Node * t = nullptr;
    ASSERT_EQ(gmark_tree_create_text(d.doc, "t", 1, &t), GMARK_TREE_OK);
    again.push_back(t);
    auto it = old.find(t);
    if (it != old.end()) {
      same++;
      EXPECT_GT(dg(t), it->second.data) << "a node that took a freed node's address has newer stamps";
      EXPECT_GT(cg(t), it->second.children);
    }
    for (const auto & kv : old) {
      EXPECT_NE(dg(t), kv.second.data);
      EXPECT_NE(dg(t), kv.second.children);
    }
  }
  EXPECT_GT(same, 10u) << "the rebuilt nodes did land on the freed ones' addresses";
}

// ---------------------------------------------------------------------------
// Another document
// ---------------------------------------------------------------------------

TEST(MarkupStamps, ANodeClonedIntoAnotherDocumentGetsThatDocumentsStampsAndNeverGoesBackwardsThere) {
  // The tree has no adoption: a node never belongs to two documents and a copy is the way across (gmark_tree_clone()). The copy is a node made in the destination, so its stamps are
  // that document's clock's, however far along the source's clock is; stamps are comparable within a document and a stamp is not carried across.
  Scene ahead;   // a document whose clock has run on
  for (int i = 0; i < 500; i++) {
    ASSERT_EQ(gmark_tree_node_set_data(ahead["t1"], i % 2 ? "a" : "b", 1), GMARK_TREE_OK);
  }
  Scene behind;  // one whose clock has not
  const uint64_t source_data = dg(ahead["t1"]), source_children = cg(ahead["body"]);
  ASSERT_GT(source_data, 400u);
  const Snapshot earlier = snapshot(behind);
  ASSERT_LT(earlier.highest, source_data) << "the destination's clock is behind the source's";

  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(behind.doc, ahead["body"], true, &copy), GMARK_TREE_OK);
  std::vector<Node *> all;
  for (Node * n = copy; n; n = gmark_tree_node_next_in_order(copy, n, false)) {
    all.push_back(n);
    if (all.size() > 100) break;
  }
  ASSERT_GT(all.size(), 5u);
  std::set<uint64_t> mine;
  for (Node * n : all) {
    EXPECT_GT(dg(n), earlier.highest) << "a node of the copy is newer than everything that was in the destination";
    EXPECT_GT(cg(n), earlier.highest);
    EXPECT_LT(dg(n), source_data) << "and it is not the source's stamp carried over";
    mine.insert(dg(n));
  }
  EXPECT_EQ(mine.size(), all.size()) << "every node of the copy has a stamp of its own";
  // linking the copy changes the destination parent's list, which is newer than the copy's nodes: the destination's stamps are ordered
  ASSERT_EQ(gmark_tree_append_child(behind["u"], copy), GMARK_TREE_OK);
  for (Node * n : all) {
    EXPECT_GT(cg(behind["u"]), dg(n));
  }
  // and nothing of the source moved
  EXPECT_EQ(dg(ahead["t1"]), source_data);
  EXPECT_EQ(cg(ahead["body"]), source_children);
  // and a change in the destination moves the destination's stamp past the copy's, though it is far below the source's
  ASSERT_EQ(gmark_tree_node_set_data(behind["t1"], "x", 1), GMARK_TREE_OK);
  EXPECT_LT(dg(behind["t1"]), source_data);
  for (Node * n : all) {
    EXPECT_GT(dg(behind["t1"]), dg(n));
  }
  EXPECT_EQ(markup_check_invariants(behind.doc), nullptr);
}

TEST(MarkupStamps, ANodeOfAnotherDocumentIsRefusedAndMovesNoStamp) {
  Scene a, b;
  const Snapshot sa = snapshot(a), sb = snapshot(b);
  EXPECT_EQ(gmark_tree_append_child(a["u"], b["det"]), GMARK_TREE_E_WRONG_DOCUMENT);
  EXPECT_EQ(gmark_tree_insert_before(a["body"], b["dtt"], a["t1"]), GMARK_TREE_E_WRONG_DOCUMENT);
  EXPECT_EQ(gmark_tree_replace(a["t1"], b["dtt"]), GMARK_TREE_E_WRONG_DOCUMENT);
  for (const std::string & label : a.order) {
    EXPECT_EQ(dg(a[label.c_str()]), sa.at.at(label).data) << label;
    EXPECT_EQ(cg(a[label.c_str()]), sa.at.at(label).children) << label;
    EXPECT_EQ(dg(b[label.c_str()]), sb.at.at(label).data) << label;
    EXPECT_EQ(cg(b[label.c_str()]), sb.at.at(label).children) << label;
  }
}

TEST(MarkupStamps, TwoDocumentsKeepClocksOfTheirOwnAndOneDoesNotMoveTheOther) {
  Scene a, b;
  const Snapshot sb = snapshot(b);
  for (int i = 0; i < 20; i++) {
    ASSERT_EQ(gmark_tree_node_set_data(a["t1"], "x", 1), GMARK_TREE_OK);
    Node * n = a.element("x");
    ASSERT_EQ(gmark_tree_append_child(a["u"], n), GMARK_TREE_OK);
  }
  const Snapshot after = snapshot(b);
  for (const std::string & label : b.order) {
    EXPECT_EQ(after.at.at(label).data, sb.at.at(label).data);
    EXPECT_EQ(after.at.at(label).children, sb.at.at(label).children);
  }
  EXPECT_EQ(after.generation, sb.generation);
}

// ---------------------------------------------------------------------------
// The parsers: paths no header names
// ---------------------------------------------------------------------------

/// Every node of the document and of every template content, with the checks a built tree must satisfy.
void check_parsed(GMARK_Tree_Document * doc, const std::string & what, size_t * nodes_seen = nullptr) {
  const char * problem = markup_check_invariants(doc);
  ASSERT_STREQ(problem ? problem : "ok", "ok") << what;
  std::vector<Node *> stack = {gmark_tree_document_root(doc)};
  std::set<uint64_t> issued;
  while (!stack.empty()) {
    Node * n = stack.back();
    stack.pop_back();
    if (nodes_seen) (*nodes_seen)++;
    EXPECT_GT(dg(n), 0u) << what;
    EXPECT_GT(cg(n), 0u) << what;
    // an element is linked after it is made: its parent's list has a stamp newer than the element's
    Node * p = gmark_tree_node_parent(n);
    if (p && gmark_tree_node_kind(n) == GMARK_TREE_KIND_ELEMENT) {
      EXPECT_GT(cg(p), dg(n)) << what << ": a child was linked after it was made";
    }
    for (Node * c = gmark_tree_node_first_child(n); c; c = gmark_tree_node_next_sibling(c)) {
      stack.push_back(c);
    }
    if (Node * content = gmark_tree_element_template_content(n)) {
      stack.push_back(content);
    }
  }
}

TEST(MarkupStamps, AParsedHtmlDocumentHasStampsThatSayItWasBuiltInOrder) {
  const char * pages[] = {
      "<!doctype html><html><head><title>t</title></head><body><p>a<b>b<i>c</b>d</i>e</p><table><tr><td>x</table>y</body></html>",
      "<p>1<p>2<ul><li>a<li>b</ul><b><p>x</b>y</p>",
      "<template><p>in <b>t</b></p></template><svg><foreignObject><p>x</p></foreignObject></svg>",
      "<table>foster<tr><td>cell</td></tr></table><a href=x>1<a href=y>2</a></a>",
      "<body>text&amp;more&lt;still</body>",
      "<!-- c --><?pi x?><div>\n<pre>\nx</pre></div>",
  };
  size_t nodes = 0;
  for (const char * page : pages) {
    GMARK_Tree_Document * doc = nullptr;
    ASSERT_EQ(gmark_html_parse(page, std::strlen(page), nullptr, &doc, nullptr), GMARK_HTML_OK) << page;
    check_parsed(doc, page, &nodes);
    gmark_tree_document_free(doc);
  }
  EXPECT_GT(nodes, 80u);
}

TEST(MarkupStamps, ACharacterAppendedByTheParserMovesTheTextsDataStamp) {
  // The tree builder appends to the text node at the insertion point as the tokenizer produces characters (markup_text_append): the data stamp is newer than the stamp the parent's list got when
  // the node was linked, so a consumer holding the stamp from the moment the node appeared sees the data changed.
  const char page[] = "<p>x</i>y</i>z</p>";  // an end tag that closes nothing is ignored, so the text goes on in a second and a third run
  GMARK_Tree_Document * doc = nullptr;
  ASSERT_EQ(gmark_html_parse(page, sizeof page - 1, nullptr, &doc, nullptr), GMARK_HTML_OK);
  Node * body = gmark_tree_node_last_child(gmark_tree_document_element(doc));
  ASSERT_NE(body, nullptr);
  Node * p = gmark_tree_node_first_child(body);
  ASSERT_NE(p, nullptr);
  Node * t = gmark_tree_node_first_child(p);
  ASSERT_NE(t, nullptr);
  ASSERT_EQ(gmark_tree_node_kind(t), GMARK_TREE_KIND_TEXT);
  size_t n = 0;
  EXPECT_STREQ(gmark_tree_node_data(t, &n), "xyz");
  EXPECT_GT(dg(t), cg(p)) << "the text was appended to after it was linked into the paragraph";
  gmark_tree_document_free(doc);
}

TEST(MarkupStamps, AParsedXmlDocumentHasStampsThatSayItWasBuiltInOrder) {
  const char * pages[] = {
      "<?xml version=\"1.0\"?><!DOCTYPE r [<!ELEMENT r ANY><!ENTITY e \"text\">]><r a=\"1\">x<![CDATA[y]]>&e;<!--c--><?p d?><s/></r>",
      "<r>a &amp; b &#65; <s>one</s> two</r>",
  };
  size_t nodes = 0;
  for (const char * page : pages) {
    GMARK_Tree_Document * doc = nullptr;
    GMARK_XML_Error err;
    GMARK_XML_Parse_Options opts = gmark_xml_parse_options_default();
    opts.dtd_mode = GMARK_XML_DTD_PROCESS;
    ASSERT_EQ(gmark_xml_parse(page, std::strlen(page), &opts, &doc, &err), GMARK_XML_OK) << page << " " << err.message;
    check_parsed(doc, page, &nodes);
    gmark_tree_document_free(doc);
  }
  EXPECT_GT(nodes, 12u);
}

TEST(MarkupStamps, AFragmentParseAndASanitizedFragmentHaveStampsThatSayTheyWereBuiltInOrder) {
  const GMARK_HTML_Fragment_Context ctx = {GMARK_HTML_NS_HTML, "div", nullptr, 0, false, GMARK_TREE_MODE_NO_QUIRKS};
  const char markup[] = "<b>one<i>two</b>three</i><p>four<table><td>five</table>";
  GMARK_Tree_Document * scratch = nullptr;
  Node * frag = nullptr;
  ASSERT_EQ(gmark_html_parse_fragment(&ctx, markup, sizeof markup - 1, nullptr, &scratch, &frag, nullptr), GMARK_HTML_OK);
  EXPECT_EQ(markup_check_invariants(scratch), nullptr);
  ASSERT_NE(gmark_tree_node_first_child(frag), nullptr) << "the parser moved the children of its temporary root into the fragment";
  EXPECT_GT(cg(frag), dg(frag)) << "moving the children in changed the fragment's list";
  // the fragment's children go into a document of the caller's: a clone, and then an insertion
  Scene s;
  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(s.doc, frag, true, &copy), GMARK_TREE_OK);
  const uint64_t before = cg(s["body"]);
  ASSERT_EQ(gmark_tree_append_child(s["body"], copy), GMARK_TREE_OK);
  EXPECT_GT(cg(s["body"]), before);
  EXPECT_GT(cg(copy), 0u);
  gmark_tree_document_free(scratch);

  GMARK_Tree_Document * sdoc = nullptr;
  Node * sfrag = nullptr;
  const char dirty[] = "<p onclick=x>hi<script>alert(1)</script><b>bold</b></p>";
  ASSERT_EQ(gmark_html_sanitize_fragment(dirty, sizeof dirty - 1, nullptr, &sdoc, &sfrag, nullptr), GMARK_HTML_OK);
  EXPECT_EQ(markup_check_invariants(sdoc), nullptr);
  EXPECT_GT(cg(sfrag), 0u);
  gmark_tree_document_free(sdoc);
}

TEST(MarkupStamps, AParseWithEveryAllocationFailingInTurnLeavesNoStampThatIsZeroOrAheadOfTheClock) {
  // the invariant checker holds every stamp to "not zero and not ahead of the document's clock"; a parse that fails halfway frees what it made and the checker is not asked, so this runs
  // the parses that get through, with a failure injected before them, and checks the tree
  const char page[] = "<p>a<b>b<i>c</b>d</i><table><tr><td>x</table><template><p>t</p></template>";
  size_t through = 0, failed = 0;
  for (size_t n = 1; n < 3000; n++) {
    FaultAllocator fa;
    GMARK_HTML_Parse_Options opts = gmark_html_parse_options_default();
    opts.allocator = &fa.alloc;
    GMARK_Tree_Document * doc = nullptr;
    fa.arm(n);
    const GMARK_HTML_Status st = gmark_html_parse(page, sizeof page - 1, &opts, &doc, nullptr);
    fa.disarm();
    if (st == GMARK_HTML_OK) {
      through++;
      check_parsed(doc, "parse with allocation " + std::to_string(n) + " failing");
      gmark_tree_document_free(doc);
      if (!fa.failed) {
        break;
      }
    }
    else {
      failed++;
    }
    EXPECT_TRUE(fa.live.empty());
  }
  EXPECT_GT(failed, 40u) << "failures were injected and reported";
  EXPECT_GE(through, 1u);
}

}  // namespace
