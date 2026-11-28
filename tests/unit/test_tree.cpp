/**
 * @file
 *
 * The markup tree's contract: what each operation returns and what it leaves
 * behind.
 *
 * The rules asserted here are the DOM's - "pre-insert validity" - which is the
 * only specification a tree shared by XML and HTML has, and they are written
 * out in this file as a table of kinds rather than read back from the code. The
 * model-based test (test_tree_model.cpp) checks the same rules a second way,
 * against a reference implementation, over random sequences of operations.
 *
 * Every test ends the same way, in the fixture: the tree's invariants hold,
 * the allocator holds nothing, and it was never asked to free a pointer it did
 * not give out. A test that only asserted what its operation returned would
 * pass for an operation that corrupted a neighbouring link.
 *
 * Copyright 2026 by Corey Pennycuff
 */

#include <algorithm>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/tree.h>

#include "../../src/tree/tree_internal.h"
#include "../tree_test_support.h"

namespace {

using Node = GMARK_Tree_Node;

class MarkupTree : public ::testing::Test {
 protected:
  FaultAllocator fa;
  GMARK_Tree_Document * doc = nullptr;

  GMARK_Tree_Document * new_doc(GMARK_Tree_Options opts) {
    opts.allocator = &fa.alloc;
    GMARK_Tree_Document * d = nullptr;
    EXPECT_EQ(gmark_tree_document_new(&opts, &d), GMARK_TREE_OK);
    return d;
  }

  void SetUp() override {
    doc = new_doc(gmark_tree_options_default());
  }

  void check() {
    const char * problem = markup_check_invariants(doc);
    EXPECT_STREQ(problem ? problem : "ok", "ok");
  }

  void TearDown() override {
    if (doc) {
      check();
      gmark_tree_document_free(doc);
    }
    EXPECT_TRUE(fa.live.empty()) << fa.live.size() << " blocks leaked";
    EXPECT_EQ(fa.bad_frees, 0u);
  }

  Node * element(const char * local, const char * ns = nullptr,
      const char * prefix = nullptr) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_element(doc, ns, prefix, local, &n),
        GMARK_TREE_OK);
    return n;
  }
  Node * text(const char * s) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_text(doc, s, strlen(s), &n), GMARK_TREE_OK);
    return n;
  }
  Node * comment(const char * s) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_comment(doc, s, strlen(s), &n), GMARK_TREE_OK);
    return n;
  }
  Node * fragment() {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_fragment(doc, &n), GMARK_TREE_OK);
    return n;
  }
  Node * doctype(const char * name = "html") {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_doctype(doc, name, nullptr, nullptr, &n),
        GMARK_TREE_OK);
    return n;
  }
  Node * root() {
    return gmark_tree_document_root(doc);
  }
  std::string dump(const Node * n) {
    return dump_to_string(n);
  }
  // Names of a node's children, in order, for compact assertions.
  std::string kids(const Node * parent) {
    std::string out;
    for (Node * c = gmark_tree_node_first_child(parent); c;
        c = gmark_tree_node_next_sibling(c)) {
      if (!out.empty()) {
        out += ' ';
      }
      const char * local = gmark_tree_element_local_name(c);
      out += local ? local : "#";
    }
    return out;
  }
};

}  // namespace

// ---- Documents -------------------------------------------------------------

TEST_F(MarkupTree, ANewDocumentHoldsOnlyItsRoot) {
  EXPECT_EQ(gmark_tree_node_kind(root()), GMARK_TREE_KIND_DOCUMENT);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 1u);
  EXPECT_EQ(gmark_tree_node_first_child(root()), nullptr);
  EXPECT_EQ(gmark_tree_document_element(doc), nullptr);
  EXPECT_EQ(gmark_tree_document_doctype(doc), nullptr);
  EXPECT_EQ(gmark_tree_node_document(root()), doc);
  EXPECT_EQ(dump(root()), "#document\n");
}

TEST_F(MarkupTree, TheDefaultOptionsAreWhatTheHeaderSays) {
  const GMARK_Tree_Options o = gmark_tree_options_default();
  EXPECT_EQ(o.allocator, nullptr);
  EXPECT_EQ(o.max_depth, 256u);
  EXPECT_EQ(o.max_nodes, 0u);
  EXPECT_EQ(o.max_attributes, 1024u);
}

TEST_F(MarkupTree, DocumentNewRefusesANullOutputAndWritesNothingOnFailure) {
  EXPECT_EQ(gmark_tree_document_new(nullptr, nullptr), GMARK_TREE_E_INVALID);
  GMARK_Tree_Document * d = reinterpret_cast<GMARK_Tree_Document *>(0x1);
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.allocator = &fa.alloc;
  fa.arm(1);
  EXPECT_EQ(gmark_tree_document_new(&o, &d), GMARK_TREE_E_OOM);
  fa.disarm();
  EXPECT_EQ(d, reinterpret_cast<GMARK_Tree_Document *>(0x1));
}

TEST_F(MarkupTree, DocumentNewFailsCleanlyWhenTheRootCannotBeAllocated) {
  // Two allocations: the document, then its root. Failing the second must give
  // back the first, which the fixture's leak check reports if it does not.
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.allocator = &fa.alloc;
  GMARK_Tree_Document * d = nullptr;
  fa.arm(2);
  EXPECT_EQ(gmark_tree_document_new(&o, &d), GMARK_TREE_E_OOM);
  EXPECT_EQ(d, nullptr);
  fa.disarm();
}

TEST_F(MarkupTree, FreeingNullIsIgnored) {
  gmark_tree_document_free(nullptr);
}

TEST_F(MarkupTree, TheDocumentModeStartsAsNoQuirksAndCanBeSet) {
  EXPECT_EQ(gmark_tree_document_mode(doc), GMARK_TREE_MODE_NO_QUIRKS);
  gmark_tree_document_set_mode(doc, GMARK_TREE_MODE_QUIRKS);
  EXPECT_EQ(gmark_tree_document_mode(doc), GMARK_TREE_MODE_QUIRKS);
  EXPECT_EQ(gmark_tree_document_mode(nullptr), GMARK_TREE_MODE_NO_QUIRKS);
}

TEST_F(MarkupTree, TheEncodingIsRecordedWithHowItWasDecided) {
  GMARK_Tree_Encoding_Source source = GMARK_TREE_ENCODING_CALLER;
  EXPECT_EQ(gmark_tree_document_encoding(doc, &source), nullptr);
  EXPECT_EQ(source, GMARK_TREE_ENCODING_UNKNOWN);

  ASSERT_EQ(gmark_tree_document_set_encoding(doc, "utf-8",
                GMARK_TREE_ENCODING_BOM), GMARK_TREE_OK);
  EXPECT_STREQ(gmark_tree_document_encoding(doc, &source), "utf-8");
  EXPECT_EQ(source, GMARK_TREE_ENCODING_BOM);

  // Clearing the label clears the source with it: a source for no label is a
  // claim about nothing.
  ASSERT_EQ(gmark_tree_document_set_encoding(doc, nullptr,
                GMARK_TREE_ENCODING_BOM), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_document_encoding(doc, &source), nullptr);
  EXPECT_EQ(source, GMARK_TREE_ENCODING_UNKNOWN);
}

TEST_F(MarkupTree, AFailedEncodingChangeKeepsTheOldLabel) {
  ASSERT_EQ(gmark_tree_document_set_encoding(doc, "utf-8",
                GMARK_TREE_ENCODING_CALLER), GMARK_TREE_OK);
  fa.arm(1);
  EXPECT_EQ(gmark_tree_document_set_encoding(doc, "latin-1",
                GMARK_TREE_ENCODING_DECLARATION), GMARK_TREE_E_OOM);
  fa.disarm();
  GMARK_Tree_Encoding_Source source;
  EXPECT_STREQ(gmark_tree_document_encoding(doc, &source), "utf-8");
  EXPECT_EQ(source, GMARK_TREE_ENCODING_CALLER);
  EXPECT_EQ(gmark_tree_document_set_encoding(doc, "\xff",
                GMARK_TREE_ENCODING_CALLER), GMARK_TREE_E_ENCODING);
}

TEST_F(MarkupTree, TheXmlDeclarationIsRecorded) {
  GMARK_Tree_Standalone standalone = GMARK_TREE_STANDALONE_YES;
  EXPECT_EQ(gmark_tree_document_xml_version(doc, &standalone), nullptr);
  EXPECT_EQ(standalone, GMARK_TREE_STANDALONE_UNSPECIFIED);
  ASSERT_EQ(gmark_tree_document_set_xml_declaration(doc, "1.0",
                GMARK_TREE_STANDALONE_NO), GMARK_TREE_OK);
  EXPECT_STREQ(gmark_tree_document_xml_version(doc, &standalone), "1.0");
  EXPECT_EQ(standalone, GMARK_TREE_STANDALONE_NO);
  ASSERT_EQ(gmark_tree_document_set_xml_declaration(doc, nullptr,
                GMARK_TREE_STANDALONE_YES), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_document_xml_version(doc, &standalone), nullptr);
  EXPECT_EQ(standalone, GMARK_TREE_STANDALONE_UNSPECIFIED);
}

// ---- Making nodes ----------------------------------------------------------

TEST_F(MarkupTree, ANewElementIsDetachedAndKnowsItsName) {
  Node * e = element("svg", GMARK_TREE_NS_SVG, "s");
  EXPECT_EQ(gmark_tree_node_kind(e), GMARK_TREE_KIND_ELEMENT);
  EXPECT_EQ(gmark_tree_node_parent(e), nullptr);
  EXPECT_STREQ(gmark_tree_element_namespace(e), GMARK_TREE_NS_SVG);
  EXPECT_STREQ(gmark_tree_element_prefix(e), "s");
  EXPECT_STREQ(gmark_tree_element_local_name(e), "svg");
  EXPECT_EQ(gmark_tree_node_document(e), doc);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 2u);
}

TEST_F(MarkupTree, AnEmptyNamespaceOrPrefixIsNoNamespaceOrPrefix) {
  Node * e = element("a", "", "");
  EXPECT_EQ(gmark_tree_element_namespace(e), nullptr);
  EXPECT_EQ(gmark_tree_element_prefix(e), nullptr);
  EXPECT_TRUE(gmark_tree_element_is(e, nullptr, "a"));
  EXPECT_TRUE(gmark_tree_element_is(e, "", "a"));
}

TEST_F(MarkupTree, ElementIsComparesNamespaceAndLocalNameAndIgnoresThePrefix) {
  Node * e = element("rect", GMARK_TREE_NS_SVG, "x");
  EXPECT_TRUE(gmark_tree_element_is(e, GMARK_TREE_NS_SVG, "rect"));
  EXPECT_FALSE(gmark_tree_element_is(e, nullptr, "rect"));
  EXPECT_FALSE(gmark_tree_element_is(e, GMARK_TREE_NS_HTML, "rect"));
  EXPECT_FALSE(gmark_tree_element_is(e, GMARK_TREE_NS_SVG, "Rect"));
  EXPECT_FALSE(gmark_tree_element_is(text("t"), nullptr, "rect"));
  EXPECT_FALSE(gmark_tree_element_is(nullptr, nullptr, "rect"));
  EXPECT_FALSE(gmark_tree_element_is(e, nullptr, nullptr));
}

TEST_F(MarkupTree, ANameThatIsNotXmlIsStoredBecauseHtmlHasThem) {
  // The HTML parser builds elements with names like these; refusing them here
  // would make the tree unable to hold what it exists to hold.
  for (const char * name : {"a$b", "x:y", "1st", "-", "a b", "\xE2\x82\xAC"}) {
    Node * n = nullptr;
    EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, name, &n),
        GMARK_TREE_OK) << name;
    EXPECT_STREQ(gmark_tree_element_local_name(n), name);
  }
}

TEST_F(MarkupTree, ACreationFunctionRefusesBadArgumentsAndWritesNothing) {
  Node * sentinel = reinterpret_cast<Node *>(0x1);
  Node * n = sentinel;
  EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, "", &n),
      GMARK_TREE_E_NAME);
  EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, nullptr, &n),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_create_element(nullptr, nullptr, nullptr, "a", &n),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, "a", nullptr),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, "\xC3\x28", &n),
      GMARK_TREE_E_ENCODING);
  EXPECT_EQ(gmark_tree_create_element(doc, "\xFF", nullptr, "a", &n),
      GMARK_TREE_E_ENCODING);
  EXPECT_EQ(gmark_tree_create_element(doc, nullptr, "\xFF", "a", &n),
      GMARK_TREE_E_ENCODING);
  EXPECT_EQ(gmark_tree_create_text(doc, nullptr, 3, &n), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_create_text(doc, "\xC0\x80", 2, &n),
      GMARK_TREE_E_ENCODING);
  EXPECT_EQ(gmark_tree_create_processing_instruction(doc, "", "", 0, &n),
      GMARK_TREE_E_NAME);
  EXPECT_EQ(gmark_tree_create_doctype(doc, nullptr, nullptr, nullptr, &n),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(n, sentinel);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 1u);
}

TEST_F(MarkupTree, TextMayHoldANulAndKeepsItsLength) {
  Node * n = nullptr;
  ASSERT_EQ(gmark_tree_create_text(doc, "a\0b", 3, &n), GMARK_TREE_OK);
  size_t length = 0;
  const char * data = gmark_tree_node_data(n, &length);
  ASSERT_EQ(length, 3u);
  EXPECT_EQ(std::string(data, length), std::string("a\0b", 3));
  EXPECT_EQ(data[3], '\0');
}

TEST_F(MarkupTree, EmptyTextIsAllowedAndSoIsANullPointerWithNoLength) {
  Node * n = nullptr;
  ASSERT_EQ(gmark_tree_create_text(doc, nullptr, 0, &n), GMARK_TREE_OK);
  size_t length = 99;
  EXPECT_STREQ(gmark_tree_node_data(n, &length), "");
  EXPECT_EQ(length, 0u);
}

TEST_F(MarkupTree, ADoctypeTellsAnAbsentIdentifierFromAnEmptyOne) {
  Node * absent = nullptr;
  Node * empty = nullptr;
  ASSERT_EQ(gmark_tree_create_doctype(doc, "html", nullptr, nullptr, &absent),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_create_doctype(doc, "html", "", "", &empty),
      GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_doctype_public_id(absent), nullptr);
  EXPECT_EQ(gmark_tree_doctype_system_id(absent), nullptr);
  EXPECT_STREQ(gmark_tree_doctype_public_id(empty), "");
  EXPECT_STREQ(gmark_tree_doctype_system_id(empty), "");
  EXPECT_NE(dump(absent), dump(empty));
  EXPECT_FALSE(gmark_tree_equal(absent, empty));
}

TEST_F(MarkupTree, ADoctypeNameMayBeEmptyBecauseHtmlAllowsIt) {
  Node * n = nullptr;
  ASSERT_EQ(gmark_tree_create_doctype(doc, "", nullptr, nullptr, &n),
      GMARK_TREE_OK);
  EXPECT_STREQ(gmark_tree_doctype_name(n), "");
}

TEST_F(MarkupTree, AProcessingInstructionHasATargetAndData) {
  Node * n = nullptr;
  ASSERT_EQ(gmark_tree_create_processing_instruction(
                doc, "xml-stylesheet", "href=\"a.css\"", 12, &n), GMARK_TREE_OK);
  EXPECT_STREQ(gmark_tree_pi_target(n), "xml-stylesheet");
  size_t length = 0;
  EXPECT_EQ(std::string(gmark_tree_node_data(n, &length), 12),
      "href=\"a.css\"");
  EXPECT_EQ(gmark_tree_pi_target(text("x")), nullptr);
}

TEST_F(MarkupTree, AccessorsForTheWrongKindAnswerNullAndNotACrash) {
  Node * t = text("t");
  EXPECT_EQ(gmark_tree_element_local_name(t), nullptr);
  EXPECT_EQ(gmark_tree_element_namespace(t), nullptr);
  EXPECT_EQ(gmark_tree_doctype_name(t), nullptr);
  EXPECT_EQ(gmark_tree_node_data(element("a"), nullptr), nullptr);
  EXPECT_EQ(gmark_tree_element_attribute_count(t), 0u);
  EXPECT_EQ(gmark_tree_node_kind(nullptr), GMARK_TREE_KIND_NONE);
  EXPECT_EQ(gmark_tree_node_parent(nullptr), nullptr);
  EXPECT_EQ(gmark_tree_node_first_child(nullptr), nullptr);
  EXPECT_EQ(gmark_tree_node_child_count(nullptr), 0u);
  EXPECT_EQ(gmark_tree_node_document(nullptr), nullptr);
}

TEST_F(MarkupTree, SettingDataReplacesItAndChecksIt) {
  Node * t = text("old");
  ASSERT_EQ(gmark_tree_node_set_data(t, "new data", 8), GMARK_TREE_OK);
  size_t length = 0;
  const char * data = gmark_tree_node_data(t, &length);
  EXPECT_EQ(std::string(data, length), "new data");
  EXPECT_EQ(gmark_tree_node_set_data(t, "\xFF", 1), GMARK_TREE_E_ENCODING);
  EXPECT_EQ(gmark_tree_node_set_data(element("e"), "x", 1),
      GMARK_TREE_E_INVALID);
  fa.arm(1);
  EXPECT_EQ(gmark_tree_node_set_data(t, "again", 5), GMARK_TREE_E_OOM);
  fa.disarm();
  data = gmark_tree_node_data(t, &length);
  EXPECT_EQ(std::string(data, length), "new data");
}

// ---- Which kinds may hold which -------------------------------------------

namespace {

enum Want { kOk, kHierarchy };

// The DOM's table, written from the specification and not from the code:
// "pre-insert validity" step 2 (the parent must be a document, document
// fragment or element) and 4 (a Text node cannot go in a document; a doctype
// only goes in a document), with the document's one-element rule tested
// separately.
Want expected(GMARK_Tree_Kind parent, GMARK_Tree_Kind child) {
  const bool container = parent == GMARK_TREE_KIND_DOCUMENT
      || parent == GMARK_TREE_KIND_FRAGMENT || parent == GMARK_TREE_KIND_ELEMENT;
  if (!container) {
    return kHierarchy;
  }
  switch (child) {
    case GMARK_TREE_KIND_ELEMENT:
    case GMARK_TREE_KIND_COMMENT:
    case GMARK_TREE_KIND_PROCESSING_INSTRUCTION:
      return kOk;
    case GMARK_TREE_KIND_TEXT:
    case GMARK_TREE_KIND_CDATA:
      return parent == GMARK_TREE_KIND_DOCUMENT ? kHierarchy : kOk;
    case GMARK_TREE_KIND_DOCTYPE:
      return parent == GMARK_TREE_KIND_DOCUMENT ? kOk : kHierarchy;
    case GMARK_TREE_KIND_FRAGMENT:
      return kOk;  // an empty fragment inserts nothing
    default:
      return kHierarchy;
  }
}

}  // namespace

TEST_F(MarkupTree, EveryParentAndChildKindIsAllowedExactlyWhereTheDomAllowsIt) {
  const GMARK_Tree_Kind kinds[] = {
      GMARK_TREE_KIND_DOCUMENT, GMARK_TREE_KIND_FRAGMENT,
      GMARK_TREE_KIND_ELEMENT, GMARK_TREE_KIND_TEXT, GMARK_TREE_KIND_CDATA,
      GMARK_TREE_KIND_COMMENT, GMARK_TREE_KIND_PROCESSING_INSTRUCTION,
      GMARK_TREE_KIND_DOCTYPE};
  auto make = [&](GMARK_Tree_Kind k) -> Node * {
    Node * n = nullptr;
    switch (k) {
      case GMARK_TREE_KIND_DOCUMENT: return root();
      case GMARK_TREE_KIND_FRAGMENT: return fragment();
      case GMARK_TREE_KIND_ELEMENT: return element("e");
      case GMARK_TREE_KIND_TEXT: return text("t");
      case GMARK_TREE_KIND_CDATA:
        EXPECT_EQ(gmark_tree_create_cdata(doc, "c", 1, &n), GMARK_TREE_OK);
        return n;
      case GMARK_TREE_KIND_COMMENT: return comment("c");
      case GMARK_TREE_KIND_PROCESSING_INSTRUCTION:
        EXPECT_EQ(gmark_tree_create_processing_instruction(
                      doc, "t", "d", 1, &n), GMARK_TREE_OK);
        return n;
      case GMARK_TREE_KIND_DOCTYPE: return doctype();
      default: return nullptr;
    }
  };
  for (GMARK_Tree_Kind pk : kinds) {
    for (GMARK_Tree_Kind ck : kinds) {
      if (ck == GMARK_TREE_KIND_DOCUMENT) {
        continue;  // tested below: a document is never a child
      }
      Node * parent = make(pk);
      Node * child = make(ck);
      const std::string before = dump(parent);
      const GMARK_Tree_Status got = gmark_tree_append_child(parent, child);
      SCOPED_TRACE(std::string("parent kind ") + std::to_string(pk)
          + ", child kind " + std::to_string(ck));
      if (expected(pk, ck) == kOk) {
        EXPECT_EQ(got, GMARK_TREE_OK);
      }
      else {
        EXPECT_EQ(got, GMARK_TREE_E_HIERARCHY);
        EXPECT_EQ(dump(parent), before) << "a refused insertion changed the tree";
        EXPECT_EQ(gmark_tree_node_parent(child), nullptr);
      }
      if (pk == GMARK_TREE_KIND_DOCUMENT && got == GMARK_TREE_OK) {
        // Leave the document empty for the next combination.
        ASSERT_EQ(gmark_tree_remove(child), GMARK_TREE_OK);
      }
      check();
    }
  }
}

TEST_F(MarkupTree, ADocumentIsNeverAChildAndNeverMoves) {
  Node * e = element("e");
  EXPECT_EQ(gmark_tree_append_child(e, root()), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_remove(root()), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_node_free(root()), GMARK_TREE_E_STATE);
  EXPECT_EQ(gmark_tree_replace(root(), e), GMARK_TREE_E_INVALID);
}

// ---- The document's own rules ----------------------------------------------

TEST_F(MarkupTree, ADocumentHoldsOneElement) {
  ASSERT_EQ(gmark_tree_append_child(root(), element("a")), GMARK_TREE_OK);
  Node * b = element("b");
  EXPECT_EQ(gmark_tree_append_child(root(), b), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(gmark_tree_node_parent(b), nullptr);
  EXPECT_EQ(kids(root()), "a");
}

TEST_F(MarkupTree, ADocumentHoldsOneDoctypeAndItComesBeforeTheElement) {
  Node * a = element("a");
  Node * d1 = doctype("one");
  Node * d2 = doctype("two");
  ASSERT_EQ(gmark_tree_append_child(root(), a), GMARK_TREE_OK);
  // After the element: refused.
  EXPECT_EQ(gmark_tree_append_child(root(), d1), GMARK_TREE_E_HIERARCHY);
  // Before the element: accepted.
  ASSERT_EQ(gmark_tree_insert_before(root(), d1, a), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_document_doctype(doc), d1);
  // A second doctype: refused.
  EXPECT_EQ(gmark_tree_insert_before(root(), d2, d1), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(kids(root()), "# a");
}

TEST_F(MarkupTree, CommentsAndInstructionsMayStandAnywhereInADocument) {
  Node * a = element("a");
  Node * c1 = comment("before");
  Node * c2 = comment("after");
  Node * d = doctype();
  ASSERT_EQ(gmark_tree_append_child(root(), a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_insert_before(root(), c1, a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(root(), c2), GMARK_TREE_OK);
  // And a doctype may still go before the element but after a comment.
  ASSERT_EQ(gmark_tree_insert_before(root(), d, a), GMARK_TREE_OK);
  EXPECT_EQ(kids(root()), "# # a #");
}

TEST_F(MarkupTree, ReplacingTheOnlyElementWithAnotherSucceeds) {
  Node * a = element("a");
  Node * b = element("b");
  ASSERT_EQ(gmark_tree_append_child(root(), a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_replace(a, b), GMARK_TREE_OK);
  EXPECT_EQ(kids(root()), "b");
  EXPECT_EQ(gmark_tree_node_parent(a), nullptr);
  EXPECT_EQ(gmark_tree_document_element(doc), b);
}

TEST_F(MarkupTree, ReplacingAnElementWithATextNodeUnderADocumentIsRefused) {
  Node * a = element("a");
  ASSERT_EQ(gmark_tree_append_child(root(), a), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_replace(a, text("t")), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(kids(root()), "a");
}

TEST_F(MarkupTree, ReplacingADoctypeWithAnElementPutsTheElementInItsPlace) {
  Node * d = doctype();
  ASSERT_EQ(gmark_tree_append_child(root(), d), GMARK_TREE_OK);
  Node * a = element("a");
  ASSERT_EQ(gmark_tree_replace(d, a), GMARK_TREE_OK);
  EXPECT_EQ(kids(root()), "a");
}

// ---- Fragments -------------------------------------------------------------

TEST_F(MarkupTree, InsertingAFragmentInsertsItsChildrenInOrderAndEmptiesIt) {
  Node * parent = element("p");
  Node * f = fragment();
  for (const char * name : {"a", "b", "c"}) {
    ASSERT_EQ(gmark_tree_append_child(f, element(name)), GMARK_TREE_OK);
  }
  Node * existing = element("x");
  ASSERT_EQ(gmark_tree_append_child(parent, existing), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_insert_before(parent, f, existing), GMARK_TREE_OK);
  EXPECT_EQ(kids(parent), "a b c x");
  EXPECT_EQ(gmark_tree_node_first_child(f), nullptr);
  EXPECT_EQ(gmark_tree_node_parent(f), nullptr);
}

TEST_F(MarkupTree, AFragmentWithTwoElementsCannotGoIntoADocumentAndNothingMoves) {
  Node * f = fragment();
  ASSERT_EQ(gmark_tree_append_child(f, element("a")), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(f, element("b")), GMARK_TREE_OK);
  const std::string before = dump(f);
  EXPECT_EQ(gmark_tree_append_child(root(), f), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(dump(f), before);
  EXPECT_EQ(gmark_tree_node_first_child(root()), nullptr);
}

TEST_F(MarkupTree, AFragmentWithTextCannotGoIntoADocument) {
  Node * f = fragment();
  ASSERT_EQ(gmark_tree_append_child(f, text("t")), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(root(), f), GMARK_TREE_E_HIERARCHY);
}

TEST_F(MarkupTree, ADoctypeAndAnElementInAFragmentGoIntoADocumentTogether) {
  Node * f = fragment();
  Node * d = doctype();
  Node * a = element("a");
  // A fragment cannot itself hold a doctype, so this goes in the other way: a
  // document's children moved through a fragment.
  EXPECT_EQ(gmark_tree_append_child(f, d), GMARK_TREE_E_HIERARCHY);
  ASSERT_EQ(gmark_tree_append_child(f, a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(root(), f), GMARK_TREE_OK);
  EXPECT_EQ(kids(root()), "a");
}

TEST_F(MarkupTree, AFragmentCannotBeInsertedIntoOneOfItsOwnChildren) {
  Node * f = fragment();
  Node * a = element("a");
  ASSERT_EQ(gmark_tree_append_child(f, a), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(a, f), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(gmark_tree_append_child(f, f), GMARK_TREE_E_HIERARCHY);
}

// ---- No cycles ---------------------------------------------------------------

TEST_F(MarkupTree, ANodeCannotBeInsertedIntoItselfOrIntoADescendant) {
  Node * a = element("a");
  Node * b = element("b");
  Node * c = element("c");
  ASSERT_EQ(gmark_tree_append_child(a, b), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(b, c), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(a, a), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(gmark_tree_append_child(b, a), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(gmark_tree_append_child(c, a), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(gmark_tree_append_child(c, b), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(gmark_tree_replace(c, a), GMARK_TREE_E_HIERARCHY);
  EXPECT_EQ(dump(a), "<a>\n  <b>\n    <c>\n");
}

TEST_F(MarkupTree, ANodeCannotBeInsertedIntoItsOwnTemplateContent) {
  Node * t = element("template", GMARK_TREE_NS_HTML);
  Node * content = nullptr;
  ASSERT_EQ(gmark_tree_element_ensure_template_content(t, &content),
      GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(content, t), GMARK_TREE_E_HIERARCHY);
}

// ---- Moving, removing, replacing -------------------------------------------

TEST_F(MarkupTree, InsertingANodeThatIsInTheTreeMovesIt) {
  Node * p = element("p");
  Node * q = element("q");
  Node * x = element("x");
  ASSERT_EQ(gmark_tree_append_child(p, x), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(q, x), GMARK_TREE_OK);
  EXPECT_EQ(kids(p), "");
  EXPECT_EQ(kids(q), "x");
  EXPECT_EQ(gmark_tree_node_parent(x), q);
}

TEST_F(MarkupTree, MovingANodeWithinItsParentReordersIt) {
  Node * p = element("p");
  Node * a = element("a");
  Node * b = element("b");
  Node * c = element("c");
  for (Node * n : {a, b, c}) {
    ASSERT_EQ(gmark_tree_append_child(p, n), GMARK_TREE_OK);
  }
  ASSERT_EQ(gmark_tree_insert_before(p, c, a), GMARK_TREE_OK);
  EXPECT_EQ(kids(p), "c a b");
  ASSERT_EQ(gmark_tree_append_child(p, c), GMARK_TREE_OK);
  EXPECT_EQ(kids(p), "a b c");
  // Before itself, and before its own next sibling, leave it where it is.
  ASSERT_EQ(gmark_tree_insert_before(p, b, b), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_insert_before(p, b, c), GMARK_TREE_OK);
  EXPECT_EQ(kids(p), "a b c");
}

TEST_F(MarkupTree, ARemovedNodeStaysValidAndCanGoBack) {
  Node * p = element("p");
  Node * x = element("x");
  Node * y = element("y");
  ASSERT_EQ(gmark_tree_append_child(p, x), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(x, y), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_remove(x), GMARK_TREE_OK);
  EXPECT_EQ(kids(p), "");
  EXPECT_EQ(gmark_tree_node_parent(x), nullptr);
  EXPECT_EQ(gmark_tree_node_first_child(x), y);
  EXPECT_EQ(gmark_tree_node_next_sibling(x), nullptr);
  EXPECT_EQ(gmark_tree_remove(x), GMARK_TREE_OK);  // already detached
  ASSERT_EQ(gmark_tree_append_child(p, x), GMARK_TREE_OK);
  EXPECT_EQ(dump(p), "<p>\n  <x>\n    <y>\n");
}

TEST_F(MarkupTree, SiblingLinksAreRightAfterInsertionsAndRemovals) {
  Node * p = element("p");
  Node * a = element("a");
  Node * b = element("b");
  Node * c = element("c");
  ASSERT_EQ(gmark_tree_append_child(p, a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(p, c), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_insert_before(p, b, c), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_node_previous_sibling(b), a);
  EXPECT_EQ(gmark_tree_node_next_sibling(b), c);
  EXPECT_EQ(gmark_tree_node_last_child(p), c);
  EXPECT_EQ(gmark_tree_node_child_count(p), 3u);
  ASSERT_EQ(gmark_tree_remove(b), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_node_next_sibling(a), c);
  EXPECT_EQ(gmark_tree_node_previous_sibling(c), a);
  ASSERT_EQ(gmark_tree_remove(a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_remove(c), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_node_first_child(p), nullptr);
  EXPECT_EQ(gmark_tree_node_last_child(p), nullptr);
}

TEST_F(MarkupTree, ADetachedNodeReportsNoSiblingsEvenThoughItSharesTheirStorage) {
  // Detached nodes chain through the same two fields as siblings do. Two of
  // them must not look like neighbours.
  Node * a = element("a");
  Node * b = element("b");
  EXPECT_EQ(gmark_tree_node_next_sibling(a), nullptr);
  EXPECT_EQ(gmark_tree_node_previous_sibling(a), nullptr);
  EXPECT_EQ(gmark_tree_node_next_sibling(b), nullptr);
  EXPECT_EQ(gmark_tree_node_previous_sibling(b), nullptr);
}

TEST_F(MarkupTree, ReplaceFollowsTheNewNodesAcrossParents) {
  Node * p = element("p");
  Node * q = element("q");
  Node * old_child = element("old");
  Node * mover = element("mover");
  ASSERT_EQ(gmark_tree_append_child(p, old_child), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(q, mover), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_replace(old_child, mover), GMARK_TREE_OK);
  EXPECT_EQ(kids(p), "mover");
  EXPECT_EQ(kids(q), "");
  EXPECT_EQ(gmark_tree_node_parent(old_child), nullptr);
}

TEST_F(MarkupTree, ReplacingANodeWithItsOwnChildPromotesTheChild) {
  Node * p = element("p");
  Node * a = element("a");
  Node * b = element("b");
  ASSERT_EQ(gmark_tree_append_child(p, a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(a, b), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_replace(a, b), GMARK_TREE_OK);
  EXPECT_EQ(kids(p), "b");
  EXPECT_EQ(kids(a), "");
}

TEST_F(MarkupTree, ReplacingANodeWithItselfDoesNothing) {
  Node * p = element("p");
  Node * a = element("a");
  ASSERT_EQ(gmark_tree_append_child(p, a), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_replace(a, a), GMARK_TREE_OK);
  EXPECT_EQ(kids(p), "a");
}

TEST_F(MarkupTree, ReplaceOfADetachedNodeIsRefused) {
  EXPECT_EQ(gmark_tree_replace(element("a"), element("b")), GMARK_TREE_E_INVALID);
}

TEST_F(MarkupTree, InsertingANodeBeforeItselfWhenItIsNotAChildOfTheParentIsInvalidNotAnAppend) {
  // Found by the model test. "Insert x before x" leaves x where it is when x is
  // a child of the parent, and the library once applied that adjustment first
  // and validated after, so for an x that was *not* a child the reference
  // became "the end" and the call appended x - or failed with a different
  // status for a different reason - instead of refusing the reference.
  Node * p = element("p");
  Node * q = element("q");
  Node * x = element("x");
  ASSERT_EQ(gmark_tree_append_child(q, x), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_insert_before(p, x, x), GMARK_TREE_E_INVALID);
  EXPECT_EQ(kids(p), "");
  EXPECT_EQ(kids(q), "x");
  // Detached, too: its next link is the detached list's, not a sibling's.
  Node * y = element("y");
  EXPECT_EQ(gmark_tree_insert_before(p, y, y), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_node_parent(y), nullptr);
  // And a node that is its own parent and its own reference is the same mistake.
  EXPECT_EQ(gmark_tree_insert_before(y, y, y), GMARK_TREE_E_INVALID);
}

TEST_F(MarkupTree, AReferenceThatIsNotAChildOfTheParentIsInvalid) {
  Node * p = element("p");
  Node * q = element("q");
  Node * x = element("x");
  ASSERT_EQ(gmark_tree_append_child(q, x), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_insert_before(p, element("y"), x), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_insert_before(nullptr, x, nullptr), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_insert_before(p, nullptr, nullptr), GMARK_TREE_E_INVALID);
}

// ---- Ownership -------------------------------------------------------------

TEST_F(MarkupTree, ADocumentFreesNodesThatNeverWentIntoTheTree) {
  // The fixture checks nothing leaked.
  element("never-inserted");
  Node * a = element("a");
  ASSERT_EQ(gmark_tree_append_child(a, text("kid")), GMARK_TREE_OK);
}

TEST_F(MarkupTree, FreeingADetachedNodeReleasesItsWholeSubtreeAndCountsIt) {
  Node * a = element("a");
  ASSERT_EQ(gmark_tree_append_child(a, element("b")), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(a, text("t")), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 4u);
  ASSERT_EQ(gmark_tree_node_free(a), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 1u);
}

TEST_F(MarkupTree, FreeingANodeThatIsStillInTheTreeIsRefused) {
  Node * a = element("a");
  ASSERT_EQ(gmark_tree_append_child(root(), a), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_node_free(a), GMARK_TREE_E_STATE);
  EXPECT_EQ(gmark_tree_node_free(nullptr), GMARK_TREE_E_INVALID);
  EXPECT_EQ(kids(root()), "a");
}

TEST_F(MarkupTree, ANodeFromAnotherDocumentCannotBeInserted) {
  GMARK_Tree_Document * other = new_doc(gmark_tree_options_default());
  Node * foreign = nullptr;
  ASSERT_EQ(gmark_tree_create_element(other, nullptr, nullptr, "f", &foreign),
      GMARK_TREE_OK);
  Node * mine = element("m");
  EXPECT_EQ(gmark_tree_append_child(mine, foreign), GMARK_TREE_E_WRONG_DOCUMENT);
  EXPECT_EQ(gmark_tree_append_child(foreign, mine), GMARK_TREE_E_WRONG_DOCUMENT);
  gmark_tree_document_free(other);
}

// ---- Attributes ------------------------------------------------------------

TEST_F(MarkupTree, AnAttributeIsAddedFoundAndReadBackWithItsLength) {
  Node * e = element("e");
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "id", "x1", 2),
      GMARK_TREE_OK);
  GMARK_Tree_Attribute a;
  ASSERT_TRUE(gmark_tree_element_get_attribute(e, nullptr, "id", &a));
  EXPECT_STREQ(a.local, "id");
  EXPECT_EQ(std::string(a.value, a.value_length), "x1");
  EXPECT_EQ(a.value[a.value_length], '\0');
  EXPECT_EQ(a.ns, nullptr);
  EXPECT_EQ(a.prefix, nullptr);
  EXPECT_EQ(gmark_tree_element_attribute_count(e), 1u);
  EXPECT_FALSE(gmark_tree_element_get_attribute(e, nullptr, "class", &a));
}

TEST_F(MarkupTree, AttributesKeepTheOrderTheyWereAddedIn) {
  Node * e = element("e");
  for (const char * n : {"c", "a", "b"}) {
    ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, n, "1", 1),
        GMARK_TREE_OK);
  }
  GMARK_Tree_Attribute a;
  std::string order;
  for (size_t i = 0; i < 3; i++) {
    ASSERT_EQ(gmark_tree_element_attribute_at(e, i, &a), GMARK_TREE_OK);
    order += a.local;
  }
  EXPECT_EQ(order, "cab");
  EXPECT_EQ(gmark_tree_element_attribute_at(e, 3, &a), GMARK_TREE_E_INVALID);
}

TEST_F(MarkupTree, SettingAnAttributeAgainReplacesItInPlace) {
  Node * e = element("e");
  for (const char * n : {"a", "b", "c"}) {
    ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, n, "1", 1),
        GMARK_TREE_OK);
  }
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, "p", "b", "two", 3),
      GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_element_attribute_count(e), 3u);
  GMARK_Tree_Attribute a;
  ASSERT_EQ(gmark_tree_element_attribute_at(e, 1, &a), GMARK_TREE_OK);
  EXPECT_STREQ(a.local, "b");
  EXPECT_STREQ(a.prefix, "p");  // the new spelling is taken
  EXPECT_EQ(std::string(a.value, a.value_length), "two");
}

TEST_F(MarkupTree, ReplacingAnAttributesPrefixReleasesTheOldPrefix) {
  // The fixture's invariant check counts every reference to every interned
  // name; a prefix that was replaced and not released shows up there as a
  // reference count one too high.
  Node * e = element("e");
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, "old", "a", "1", 1),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, "new", "a", "2", 1),
      GMARK_TREE_OK);
  GMARK_Tree_Attribute a;
  ASSERT_TRUE(gmark_tree_element_get_attribute(e, nullptr, "a", &a));
  EXPECT_STREQ(a.prefix, "new");
  // Back to no prefix at all.
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "a", "3", 1),
      GMARK_TREE_OK);
  ASSERT_TRUE(gmark_tree_element_get_attribute(e, nullptr, "a", &a));
  EXPECT_EQ(a.prefix, nullptr);
  EXPECT_EQ(markup_check_invariants(doc), nullptr);
}

TEST_F(MarkupTree, CreationFailsCleanlyAtEveryAllocationAndLeavesNothingBehind) {
  // Each creation function, with its allocations failed one at a time. A
  // namespace, a prefix and a name are interned in turn, so a failure part way
  // has to release the ones already taken.
  struct Case {
    const char * name;
    std::function<GMARK_Tree_Status()> run;
  };
  Node * out = nullptr;
  const Case cases[] = {
      {"element", [&] {
         return gmark_tree_create_element(doc, "urn:n", "p", "e", &out);
       }},
      {"text", [&] { return gmark_tree_create_text(doc, "text", 4, &out); }},
      {"cdata", [&] { return gmark_tree_create_cdata(doc, "cd", 2, &out); }},
      {"comment", [&] { return gmark_tree_create_comment(doc, "c", 1, &out); }},
      {"pi", [&] {
         return gmark_tree_create_processing_instruction(doc, "t", "d", 1, &out);
       }},
      {"doctype", [&] {
         return gmark_tree_create_doctype(doc, "html", "pub", "sys", &out);
       }},
      {"fragment", [&] { return gmark_tree_create_fragment(doc, &out); }},
  };
  for (const Case & c : cases) {
    // How many allocations a good run makes.
    fa.arm(0);
    ASSERT_EQ(c.run(), GMARK_TREE_OK) << c.name;
    const size_t total = fa.calls;
    ASSERT_GE(total, 1u) << c.name;
    ASSERT_EQ(gmark_tree_node_free(out), GMARK_TREE_OK);
    const size_t nodes = gmark_tree_document_node_count(doc);
    for (size_t n = 1; n <= total; n++) {
      out = reinterpret_cast<Node *>(0x1);
      fa.arm(n);
      const GMARK_Tree_Status s = c.run();
      fa.disarm();
      if (s == GMARK_TREE_OK) {
        // The name table's growth is best effort: a failure there is absorbed.
        ASSERT_EQ(gmark_tree_node_free(out), GMARK_TREE_OK);
        continue;
      }
      EXPECT_EQ(s, GMARK_TREE_E_OOM) << c.name << ", allocation " << n;
      EXPECT_EQ(out, reinterpret_cast<Node *>(0x1)) << c.name;
      EXPECT_EQ(gmark_tree_document_node_count(doc), nodes) << c.name;
      check();
    }
  }
}

TEST_F(MarkupTree, TheSameLocalNameInTwoNamespacesIsTwoAttributes) {
  Node * e = element("e");
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "href", "a", 1),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_element_set_attribute(
                e, GMARK_TREE_NS_XLINK, "xlink", "href", "b", 1), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_element_attribute_count(e), 2u);
  GMARK_Tree_Attribute a;
  ASSERT_TRUE(gmark_tree_element_get_attribute(e, nullptr, "href", &a));
  EXPECT_EQ(std::string(a.value, a.value_length), "a");
  ASSERT_TRUE(gmark_tree_element_get_attribute(e, GMARK_TREE_NS_XLINK, "href", &a));
  EXPECT_EQ(std::string(a.value, a.value_length), "b");
  EXPECT_TRUE(gmark_tree_element_get_attribute(e, "", "href", nullptr));
}

TEST_F(MarkupTree, AnAttributeValueMayBeEmptyOrHoldANul) {
  Node * e = element("e");
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "a", nullptr, 0),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "b", "x\0y", 3),
      GMARK_TREE_OK);
  GMARK_Tree_Attribute a;
  ASSERT_TRUE(gmark_tree_element_get_attribute(e, nullptr, "a", &a));
  EXPECT_EQ(a.value_length, 0u);
  ASSERT_TRUE(gmark_tree_element_get_attribute(e, nullptr, "b", &a));
  EXPECT_EQ(std::string(a.value, a.value_length), std::string("x\0y", 3));
}

TEST_F(MarkupTree, RemovingAnAttributeKeepsTheOthersInOrder) {
  Node * e = element("e");
  for (const char * n : {"a", "b", "c"}) {
    ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, n, n, 1),
        GMARK_TREE_OK);
  }
  EXPECT_TRUE(gmark_tree_element_remove_attribute(e, nullptr, "b"));
  EXPECT_FALSE(gmark_tree_element_remove_attribute(e, nullptr, "b"));
  EXPECT_FALSE(gmark_tree_element_remove_attribute(e, nullptr, "zzz"));
  EXPECT_EQ(dump(e), "<e>\n  @a=\"a\"\n  @c=\"c\"\n");
}

TEST_F(MarkupTree, AnAttributeNameIsLookedUpWithoutInterningIt) {
  Node * e = element("e");
  const size_t nodes = gmark_tree_document_node_count(doc);
  fa.arm(1);  // any allocation at all would be the failure
  GMARK_Tree_Attribute a;
  EXPECT_FALSE(gmark_tree_element_get_attribute(e, "urn:never-seen", "never", &a));
  EXPECT_FALSE(gmark_tree_element_remove_attribute(e, nullptr, "never"));
  EXPECT_FALSE(fa.failed);
  fa.disarm();
  EXPECT_EQ(gmark_tree_document_node_count(doc), nodes);
}

TEST_F(MarkupTree, AttributeArgumentsAreChecked) {
  Node * e = element("e");
  EXPECT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "", "v", 1),
      GMARK_TREE_E_NAME);
  EXPECT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, nullptr, "v", 1),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "a", nullptr, 3),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "a", "\xFF", 1),
      GMARK_TREE_E_ENCODING);
  EXPECT_EQ(gmark_tree_element_set_attribute(
                text("t"), nullptr, nullptr, "a", "v", 1), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_element_attribute_count(e), 0u);
}

TEST_F(MarkupTree, AnAttributeLocationIsRememberedPerAttribute) {
  Node * e = element("e");
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "a", "1", 1),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "b", "2", 1),
      GMARK_TREE_OK);
  EXPECT_FALSE(gmark_tree_element_attribute_location(e, 0, nullptr));
  const GMARK_Tree_Location where = {40, 3, 9, 0, 0, 0, false};
  ASSERT_EQ(gmark_tree_element_set_attribute_location(e, 1, &where), GMARK_TREE_OK);
  GMARK_Tree_Location got = {};
  ASSERT_TRUE(gmark_tree_element_attribute_location(e, 1, &got));
  EXPECT_EQ(got.offset, 40u);
  EXPECT_EQ(got.line, 3u);
  EXPECT_EQ(got.column, 9u);
  EXPECT_FALSE(gmark_tree_element_attribute_location(e, 0, nullptr));
  ASSERT_EQ(gmark_tree_element_set_attribute_location(e, 1, nullptr), GMARK_TREE_OK);
  EXPECT_FALSE(gmark_tree_element_attribute_location(e, 1, nullptr));
  EXPECT_EQ(gmark_tree_element_set_attribute_location(e, 2, &where),
      GMARK_TREE_E_INVALID);
}

// ---- Locations -------------------------------------------------------------

TEST_F(MarkupTree, ANodeBuiltByHandHasNoLocationAndOneSetIsKept) {
  Node * e = element("e");
  EXPECT_FALSE(gmark_tree_node_location(e, nullptr));
  const GMARK_Tree_Location where = {1234, 7, 22, 0, 0, 0, false};
  gmark_tree_node_set_location(e, &where);
  GMARK_Tree_Location got = {};
  ASSERT_TRUE(gmark_tree_node_location(e, &got));
  EXPECT_EQ(got.offset, 1234u);
  EXPECT_EQ(got.line, 7u);
  EXPECT_EQ(got.column, 22u);
  gmark_tree_node_set_location(e, nullptr);
  EXPECT_FALSE(gmark_tree_node_location(e, nullptr));
}

TEST_F(MarkupTree, ALineBeyondThirtyTwoBitsSaturatesAndTheOffsetDoesNot) {
  Node * e = element("e");
  // (As wide as a size_t allows: with a 64-bit one the line is far past 32 bits and saturates; with a 32-bit one no line
  // can be, and the test says only that nothing changes. suite/tools/xarch/markup.sh i686 runs that arm.)
  const GMARK_Tree_Location where = {SIZE_MAX / 3, SIZE_MAX / 5, (size_t)5, 0, 0, 0, false};
  gmark_tree_node_set_location(e, &where);
  GMARK_Tree_Location got = {};
  ASSERT_TRUE(gmark_tree_node_location(e, &got));
  EXPECT_EQ(got.offset, SIZE_MAX / 3);
  EXPECT_EQ(got.line, (size_t)std::min<unsigned long long>(SIZE_MAX / 5, UINT32_MAX));
  if (sizeof(size_t) > 4) {
    EXPECT_EQ(got.line, (size_t)UINT32_MAX);
  }
  EXPECT_EQ(got.column, 5u);
}

// ---- Walking ---------------------------------------------------------------

namespace {

// <a><b><c/></b><d/></a> plus a sibling <e/> beside a, under a fragment.
struct Walk {
  Node *top, *a, *b, *c, *d, *e;
};

}  // namespace

TEST_F(MarkupTree, NextInOrderIsAPreOrderWalkConfinedToItsRoot) {
  Walk w;
  w.top = fragment();
  w.a = element("a");
  w.b = element("b");
  w.c = element("c");
  w.d = element("d");
  w.e = element("e");
  ASSERT_EQ(gmark_tree_append_child(w.top, w.a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(w.a, w.b), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(w.b, w.c), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(w.a, w.d), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(w.top, w.e), GMARK_TREE_OK);

  std::string order;
  for (Node * n = w.a; n; n = gmark_tree_node_next_in_order(w.a, n, false)) {
    order += gmark_tree_element_local_name(n);
  }
  EXPECT_EQ(order, "abcd") << "confined to a's subtree: e is outside it";

  order.clear();
  for (Node * n = w.top; n; n = gmark_tree_node_next_in_order(w.top, n, false)) {
    const char * l = gmark_tree_element_local_name(n);
    order += l ? l : "#";
  }
  EXPECT_EQ(order, "#abcde");
}

TEST_F(MarkupTree, NextInOrderCanSkipTheChildrenOfTheNodeItIsAt) {
  Node * a = element("a");
  Node * b = element("b");
  Node * c = element("c");
  Node * d = element("d");
  ASSERT_EQ(gmark_tree_append_child(a, b), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(b, c), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(a, d), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_node_next_in_order(a, b, true), d);
  EXPECT_EQ(gmark_tree_node_next_in_order(a, b, false), c);
  EXPECT_EQ(gmark_tree_node_next_in_order(a, d, true), nullptr);
  EXPECT_EQ(gmark_tree_node_next_in_order(a, a, true), nullptr);
  EXPECT_EQ(gmark_tree_node_next_in_order(nullptr, a, false), nullptr);
}

TEST_F(MarkupTree, TextContentJoinsTextAndCdataAndSkipsComments) {
  Node * e = element("e");
  Node * inner = element("i");
  Node * cd = nullptr;
  ASSERT_EQ(gmark_tree_create_cdata(doc, "<c>", 3, &cd), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(e, text("a")), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(e, comment("skipped")), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(e, inner), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(inner, text("b")), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(inner, cd), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(e, text("z")), GMARK_TREE_OK);

  char * out = nullptr;
  size_t length = 0;
  ASSERT_EQ(gmark_tree_node_text_content(e, nullptr, &out, &length),
      GMARK_TREE_OK);
  EXPECT_EQ(std::string(out, length), "ab<c>z");
  EXPECT_EQ(out[length], '\0');
  gmark_tree_string_free(&fa.alloc, out);

  // And an element with no text gives an empty string, not NULL.
  ASSERT_EQ(gmark_tree_node_text_content(element("empty"), nullptr, &out, &length),
      GMARK_TREE_OK);
  EXPECT_STREQ(out, "");
  gmark_tree_string_free(&fa.alloc, out);
}

TEST_F(MarkupTree, TextContentFailsCleanlyWhenItCannotAllocate) {
  Node * e = element("e");
  ASSERT_EQ(gmark_tree_append_child(e, text("abc")), GMARK_TREE_OK);
  char * out = reinterpret_cast<char *>(0x1);
  fa.arm(1);
  EXPECT_EQ(gmark_tree_node_text_content(e, nullptr, &out, nullptr),
      GMARK_TREE_E_OOM);
  fa.disarm();
  EXPECT_EQ(out, reinterpret_cast<char *>(0x1));
}

// ---- Template contents -----------------------------------------------------

TEST_F(MarkupTree, ATemplatesContentIsAFragmentThatIsNotItsChild) {
  Node * t = element("template", GMARK_TREE_NS_HTML);
  EXPECT_EQ(gmark_tree_element_template_content(t), nullptr);
  Node * content = nullptr;
  ASSERT_EQ(gmark_tree_element_ensure_template_content(t, &content),
      GMARK_TREE_OK);
  ASSERT_NE(content, nullptr);
  EXPECT_EQ(gmark_tree_element_template_content(t), content);
  EXPECT_EQ(gmark_tree_node_kind(content), GMARK_TREE_KIND_FRAGMENT);
  EXPECT_EQ(gmark_tree_node_parent(content), nullptr);
  EXPECT_EQ(gmark_tree_node_first_child(t), nullptr);

  Node * again = nullptr;
  ASSERT_EQ(gmark_tree_element_ensure_template_content(t, &again), GMARK_TREE_OK);
  EXPECT_EQ(again, content) << "ensuring twice must not make a second fragment";

  ASSERT_EQ(gmark_tree_append_child(content, element("inside")), GMARK_TREE_OK);
  EXPECT_EQ(dump(t), "<{http://www.w3.org/1999/xhtml}template>\n"
                     "  #template-content\n"
                     "    <inside>\n");
}

TEST_F(MarkupTree, ATemplatesContentCannotBeInsertedRemovedOrFreedOnItsOwn) {
  Node * t = element("template");
  Node * content = nullptr;
  ASSERT_EQ(gmark_tree_element_ensure_template_content(t, &content),
      GMARK_TREE_OK);
  Node * p = element("p");
  EXPECT_EQ(gmark_tree_append_child(p, content), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_remove(content), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_node_free(content), GMARK_TREE_E_STATE);
  EXPECT_EQ(gmark_tree_insert_before(t, element("x"), content),
      GMARK_TREE_E_INVALID);
}

TEST_F(MarkupTree, TemplateContentIsReleasedWithItsElementAndCounted) {
  Node * t = element("template");
  Node * content = nullptr;
  ASSERT_EQ(gmark_tree_element_ensure_template_content(t, &content),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(content, element("a")), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 4u);
  ASSERT_EQ(gmark_tree_node_free(t), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 1u);
}

TEST_F(MarkupTree, TemplatesNestedInsideTemplatesAreReleasedWithoutRecursion) {
  // Content inside content, ten thousand deep. Each level is reached through a
  // template's content, which is not a child, so this is the shape a walk that
  // only followed children would miss and a recursive one would blow the stack
  // on.
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_depth = 0;
  gmark_tree_document_free(doc);
  doc = new_doc(o);
  Node * outer = element("template");
  Node * cur = outer;
  for (int i = 0; i < 10000; i++) {
    Node * content = nullptr;
    ASSERT_EQ(gmark_tree_element_ensure_template_content(cur, &content),
        GMARK_TREE_OK);
    Node * inner = element("template");
    ASSERT_EQ(gmark_tree_append_child(content, inner), GMARK_TREE_OK);
    cur = inner;
  }
  EXPECT_EQ(gmark_tree_document_node_count(doc), 1u + 1 + 10000 * 2);
  ASSERT_EQ(gmark_tree_node_free(outer), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 1u);
}

// ---- Cloning and comparing -------------------------------------------------

namespace {

// A tree touching every kind, attribute and a template, built into `doc`.
Node * build_sample(GMARK_Tree_Document * doc) {
  Node *e, *t, *c, *p, *cd, *inner, *content;
  gmark_tree_create_element(doc, GMARK_TREE_NS_SVG, "s", "svg", &e);
  gmark_tree_element_set_attribute(e, nullptr, nullptr, "id", "root", 4);
  gmark_tree_element_set_attribute(
      e, GMARK_TREE_NS_XLINK, "xlink", "href", "#a", 2);
  const GMARK_Tree_Location where = {7, 2, 3, 0, 0, 0, false};
  gmark_tree_element_set_attribute_location(e, 0, &where);
  gmark_tree_node_set_location(e, &where);
  gmark_tree_create_text(doc, "hello", 5, &t);
  gmark_tree_create_comment(doc, " note ", 6, &c);
  gmark_tree_create_processing_instruction(doc, "pi", "data", 4, &p);
  gmark_tree_create_cdata(doc, "<raw>", 5, &cd);
  gmark_tree_create_element(doc, nullptr, nullptr, "template", &inner);
  gmark_tree_element_ensure_template_content(inner, &content);
  Node * leaf;
  gmark_tree_create_element(doc, nullptr, nullptr, "leaf", &leaf);
  gmark_tree_append_child(content, leaf);
  for (Node * n : {t, c, p, cd, inner}) {
    gmark_tree_append_child(e, n);
  }
  return e;
}

}  // namespace

TEST_F(MarkupTree, ADeepCloneIsEqualToTheOriginalAndSharesNothingWithIt) {
  Node * original = build_sample(doc);
  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(doc, original, true, &copy), GMARK_TREE_OK);
  EXPECT_NE(copy, original);
  EXPECT_EQ(gmark_tree_node_parent(copy), nullptr);
  EXPECT_TRUE(gmark_tree_equal(original, copy));
  EXPECT_EQ(dump(original), dump(copy));
  // Changing the copy does not touch the original.
  ASSERT_EQ(gmark_tree_element_set_attribute(copy, nullptr, nullptr, "id", "x", 1),
      GMARK_TREE_OK);
  EXPECT_FALSE(gmark_tree_equal(original, copy));
  GMARK_Tree_Attribute a;
  ASSERT_TRUE(gmark_tree_element_get_attribute(original, nullptr, "id", &a));
  EXPECT_EQ(std::string(a.value, a.value_length), "root");
}

TEST_F(MarkupTree, ADoctypeExternalSnapshotIsReadOnlyOwnedAndCloned) {
  Node * original = doctype("root");
  GMARK_Tree_Location where = {12, 2, 4, 0, 0, 12, true};
  ASSERT_EQ(markup_doctype_append_syntax(original, GMARK_TREE_DTD_ENTITY,
      "<!ENTITY internal 'i'>", 22, &where), GMARK_TREE_OK);
  ASSERT_EQ(markup_doctype_append_external_syntax(original,
      GMARK_TREE_DTD_ENTITY, "<!ENTITY external 'e'>", 22, &where),
      GMARK_TREE_OK);
  ASSERT_EQ(markup_doctype_append_generated_syntax(original,
      GMARK_TREE_DTD_ENTITY, "<!ENTITY from-pe 'g'>",
      sizeof("<!ENTITY from-pe 'g'>") - 1, &where, "declarations", true),
      GMARK_TREE_OK);
  ASSERT_EQ(markup_doctype_set_binding(original, GMARK_TREE_DTD_ENTITY,
      nullptr, 0, "internal", 8, "<!ENTITY internal 'i'>", 22, &where,
      false, false), GMARK_TREE_OK);

  EXPECT_EQ(gmark_tree_doctype_syntax_count(original), 1u);
  EXPECT_EQ(gmark_tree_doctype_external_syntax_count(original), 1u);
  GMARK_Tree_DTD_Syntax got = {};
  ASSERT_TRUE(gmark_tree_doctype_external_syntax(original, 0, &got));
  EXPECT_EQ(got.kind, GMARK_TREE_DTD_ENTITY);
  EXPECT_EQ(std::string(got.source, got.source_length), "<!ENTITY external 'e'>");
  EXPECT_EQ(got.location.offset, 12u);

  GMARK_Tree_DTD_Syntax unchanged = {};
  unchanged.source = "sentinel";
  EXPECT_FALSE(gmark_tree_doctype_external_syntax(original, 1, &unchanged));
  EXPECT_STREQ(unchanged.source, "sentinel");
  EXPECT_FALSE(gmark_tree_doctype_external_syntax(original, 0, nullptr));

  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(doc, original, true, &copy), GMARK_TREE_OK);
  EXPECT_TRUE(gmark_tree_equal(original, copy));
  ASSERT_TRUE(gmark_tree_doctype_external_syntax(copy, 0, &got));
  EXPECT_EQ(std::string(got.source, got.source_length), "<!ENTITY external 'e'>");
  EXPECT_EQ(got.location.source_id, where.source_id);
  EXPECT_EQ(got.location.reference_source_id, where.reference_source_id);
  EXPECT_EQ(got.location.offset, where.offset);
  EXPECT_EQ(gmark_tree_doctype_generated_syntax_count(copy), 1u);
  EXPECT_EQ(reinterpret_cast<markup_doctype *>(copy)->binding_count, 1u);

  Node * different = doctype("root");
  ASSERT_EQ(markup_doctype_append_external_syntax(different,
      GMARK_TREE_DTD_ENTITY, "<!ENTITY external 'other'>",
      sizeof("<!ENTITY external 'other'>") - 1, &where),
      GMARK_TREE_OK);
  EXPECT_FALSE(gmark_tree_equal(original, different));
  Node * internal_difference = doctype("root");
  ASSERT_EQ(markup_doctype_append_syntax(internal_difference,
      GMARK_TREE_DTD_ENTITY, "<!ENTITY internal 'different'>",
      sizeof("<!ENTITY internal 'different'>") - 1, &where), GMARK_TREE_OK);
  EXPECT_FALSE(gmark_tree_equal(original, internal_difference));
  Node * binding_difference = nullptr;
  ASSERT_EQ(gmark_tree_clone(doc, original, true, &binding_difference),
      GMARK_TREE_OK);
  ASSERT_EQ(markup_doctype_set_binding(binding_difference,
      GMARK_TREE_DTD_ENTITY, nullptr, 0, "other", 5,
      "<!ENTITY internal 'i'>", 22, &where, false, false),
      GMARK_TREE_OK);
  EXPECT_FALSE(gmark_tree_equal(original, binding_difference));
  EXPECT_STREQ(got.source, "<!ENTITY external 'e'>");
}

TEST_F(MarkupTree, ClonePreservesIncompleteDtdKnowledgeAcrossDocuments) {
  Node * original = doctype("root");
  ASSERT_EQ(markup_source_add(doc, 4, 0, GMARK_TREE_SOURCE_EXTERNAL_SUBSET,
      "urn:root.dtd"), GMARK_TREE_OK);
  const GMARK_Tree_Location where = {19, 3, 7, 4, 0, 21, true};
  ASSERT_EQ(markup_doctype_append_syntax(original, GMARK_TREE_DTD_ENTITY,
      "<!ENTITY local 'value'>", sizeof("<!ENTITY local 'value'>") - 1,
      &where), GMARK_TREE_OK);
  ASSERT_EQ(markup_document_add_unread_resource(doc,
      GMARK_TREE_DTD_RESOURCE_EXTERNAL_SUBSET, nullptr, "root.dtd", &where),
      GMARK_TREE_OK);
  ASSERT_TRUE(gmark_tree_document_dtd_knowledge_incomplete(doc));

  GMARK_Tree_Document * target = new_doc(gmark_tree_options_default());
  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(target, original, true, &copy), GMARK_TREE_OK);
  EXPECT_TRUE(gmark_tree_equal(original, copy));
  EXPECT_TRUE(gmark_tree_document_dtd_knowledge_incomplete(target));
  ASSERT_EQ(gmark_tree_document_dtd_unread_resource_count(target), 1u);
  GMARK_Tree_DTD_Unread_Resource unread = {};
  ASSERT_TRUE(gmark_tree_document_dtd_unread_resource(target, 0, &unread));
  EXPECT_EQ(unread.kind, GMARK_TREE_DTD_RESOURCE_EXTERNAL_SUBSET);
  ASSERT_NE(unread.system_id, nullptr);
  EXPECT_STREQ(unread.system_id, "root.dtd");
  EXPECT_NE(unread.location.source_id, 4u);
  GMARK_Tree_DTD_Syntax syntax = {};
  ASSERT_TRUE(gmark_tree_doctype_syntax(copy, 0, &syntax));
  EXPECT_NE(syntax.location.source_id, 4u);
  EXPECT_EQ(syntax.location.offset, where.offset);
  gmark_tree_document_free(target);
}

TEST_F(MarkupTree, FailedDtdCloneLeavesNoNodesSourcesOrKnowledgeBehind) {
  Node * original = doctype("root");
  ASSERT_EQ(markup_source_add(doc, 9, 0, GMARK_TREE_SOURCE_EXTERNAL_SUBSET,
      "urn:root.dtd"), GMARK_TREE_OK);
  const GMARK_Tree_Location where = {3, 1, 4, 9, 0, 5, true};
  ASSERT_EQ(markup_doctype_append_syntax(original, GMARK_TREE_DTD_ENTITY,
      "<!ENTITY local 'value'>", sizeof("<!ENTITY local 'value'>") - 1,
      &where), GMARK_TREE_OK);
  ASSERT_EQ(markup_document_add_unread_resource(doc,
      GMARK_TREE_DTD_RESOURCE_EXTERNAL_SUBSET, nullptr, "root.dtd", &where),
      GMARK_TREE_OK);

  bool reached_success = false;
  for (size_t fail_at = 1; fail_at < 48 && !reached_success; fail_at++) {
    GMARK_Tree_Document * target = new_doc(gmark_tree_options_default());
    Node * out = reinterpret_cast<Node *>(0x1);
    fa.arm(fail_at);
    const GMARK_Tree_Status status =
        gmark_tree_clone(target, original, true, &out);
    fa.disarm();
    if (status == GMARK_TREE_OK) {
      reached_success = true;
      EXPECT_NE(out, reinterpret_cast<Node *>(0x1));
      EXPECT_TRUE(gmark_tree_equal(original, out));
      EXPECT_TRUE(gmark_tree_document_dtd_knowledge_incomplete(target));
      EXPECT_EQ(gmark_tree_node_free(out), GMARK_TREE_OK);
    }
    else {
      EXPECT_EQ(status, GMARK_TREE_E_OOM) << "allocation " << fail_at;
      EXPECT_EQ(out, reinterpret_cast<Node *>(0x1));
      EXPECT_EQ(gmark_tree_document_node_count(target), 1u);
      EXPECT_EQ(target->source_count, 0u);
      EXPECT_EQ(gmark_tree_document_dtd_unread_resource_count(target), 0u);
      EXPECT_FALSE(gmark_tree_document_dtd_knowledge_incomplete(target));
    }
    gmark_tree_document_free(target);
  }
  EXPECT_TRUE(reached_success);
}

TEST_F(MarkupTree, ClonePreservesSkippedReferenceStateAndSourceProvenance) {
  ASSERT_EQ(markup_source_add(doc, 4, 0,
      GMARK_TREE_SOURCE_EXTERNAL_ENTITY, "urn:entity"),
      GMARK_TREE_OK);
  Node * original = nullptr;
  ASSERT_EQ(gmark_tree_create_entity_reference(doc, "missing", 7, &original),
      GMARK_TREE_OK);
  const GMARK_Tree_Location where = {29, 4, 8, 4, 0, 31, true};
  gmark_tree_node_set_location(original, &where);

  GMARK_Tree_Document * target = new_doc(gmark_tree_options_default());
  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(target, original, true, &copy), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_node_kind(copy), GMARK_TREE_KIND_ENTITY_REFERENCE);
  EXPECT_STREQ(gmark_tree_entity_reference_name(copy), "missing");
  EXPECT_TRUE(gmark_tree_equal(original, copy));
  GMARK_Tree_Location cloned = {};
  ASSERT_TRUE(gmark_tree_node_location(copy, &cloned));
  EXPECT_NE(cloned.source_id, 0u);
  EXPECT_EQ(cloned.offset, where.offset);
  EXPECT_EQ(cloned.raw_offset, where.raw_offset);
  gmark_tree_document_free(target);
}

TEST_F(MarkupTree, ClonePreservesMixedTextSpansAndDetachKeepsDtdOwnership) {
  ASSERT_EQ(markup_source_add(doc, 5, 0,
      GMARK_TREE_SOURCE_EXTERNAL_ENTITY, "urn:first"), GMARK_TREE_OK);
  ASSERT_EQ(markup_source_add(doc, 6, 0,
      GMARK_TREE_SOURCE_EXTERNAL_ENTITY, "urn:second"), GMARK_TREE_OK);
  Node * mixed = nullptr;
  ASSERT_EQ(gmark_tree_create_text(doc, "ab", 2, &mixed), GMARK_TREE_OK);
  const GMARK_Tree_Location first = {0, 1, 1, 5, 0, 0, true};
  const GMARK_Tree_Location second = {0, 1, 1, 6, 0, 0, true};
  ASSERT_EQ(markup_text_add_span(doc, mixed, 0, 1, &first), GMARK_TREE_OK);
  ASSERT_EQ(markup_text_add_span(doc, mixed, 1, 1, &second), GMARK_TREE_OK);

  GMARK_Tree_Document * target = new_doc(gmark_tree_options_default());
  Node * cloned = nullptr;
  ASSERT_EQ(gmark_tree_clone(target, mixed, true, &cloned), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_text_span_count(cloned), 2u);
  GMARK_Tree_Text_Span span = {};
  ASSERT_TRUE(gmark_tree_text_span_at(cloned, 0, &span));
  EXPECT_NE(span.location.source_id, 5u);
  ASSERT_TRUE(gmark_tree_text_span_at(cloned, 1, &span));
  EXPECT_NE(span.location.source_id, 6u);
  gmark_tree_document_free(target);

  Node * dt = doctype("root");
  const GMARK_Tree_Location dtd_location = {};
  ASSERT_EQ(markup_doctype_append_syntax(dt, GMARK_TREE_DTD_COMMENT,
      "<!-- retained -->", sizeof("<!-- retained -->") - 1,
      &dtd_location),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(root(), dt), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_remove(dt), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_doctype_syntax_count(dt), 1u);
  EXPECT_EQ(gmark_tree_node_document(dt), doc);
  ASSERT_EQ(gmark_tree_node_free(dt), GMARK_TREE_OK);
}

TEST_F(MarkupTree, DtdSyntaxLocationsMustReferenceDocumentSources) {
  GMARK_Tree_Document * invalid_doc =
      new_doc(gmark_tree_options_default());
  Node * node = nullptr;
  ASSERT_EQ(gmark_tree_create_doctype(invalid_doc, "root", nullptr, nullptr,
      &node), GMARK_TREE_OK);
  GMARK_Tree_Location where = {0, 0, 0, 7, 0, 0, false};
  ASSERT_EQ(markup_doctype_append_external_syntax(node,
      GMARK_TREE_DTD_ELEMENT, "<!ELEMENT root EMPTY>",
      sizeof("<!ELEMENT root EMPTY>") - 1, &where), GMARK_TREE_OK);
  EXPECT_NE(markup_check_invariants(invalid_doc), nullptr);
  gmark_tree_document_free(invalid_doc);
}

TEST_F(MarkupTree, ACloneKeepsLocationsAndTheTemplateContent) {
  Node * original = build_sample(doc);
  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(doc, original, true, &copy), GMARK_TREE_OK);
  GMARK_Tree_Location got = {};
  ASSERT_TRUE(gmark_tree_node_location(copy, &got));
  EXPECT_EQ(got.line, 2u);
  ASSERT_TRUE(gmark_tree_element_attribute_location(copy, 0, &got));
  EXPECT_EQ(got.offset, 7u);
  Node * tmpl = gmark_tree_node_last_child(copy);
  ASSERT_NE(gmark_tree_element_template_content(tmpl), nullptr);
  EXPECT_NE(gmark_tree_element_template_content(tmpl),
      gmark_tree_element_template_content(gmark_tree_node_last_child(original)));
}

TEST_F(MarkupTree, AShallowCloneHasTheAttributesAndNoChildren) {
  Node * original = build_sample(doc);
  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(doc, original, false, &copy), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_node_first_child(copy), nullptr);
  EXPECT_EQ(gmark_tree_element_attribute_count(copy), 2u);
  EXPECT_FALSE(gmark_tree_equal(original, copy));
}

TEST_F(MarkupTree, AShallowCloneOfATemplateDoesNotCopyItsContent) {
  Node * t = element("template");
  Node * content = nullptr;
  ASSERT_EQ(gmark_tree_element_ensure_template_content(t, &content),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(content, element("x")), GMARK_TREE_OK);
  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(doc, t, false, &copy), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_element_template_content(copy), nullptr);
}

TEST_F(MarkupTree, FailedMixedTextCloneDoesNotLeaveDetachedNodeBehind) {
  Node * original = text("source");
  const GMARK_Tree_Location where{};
  ASSERT_EQ(markup_text_add_span(doc, original, 0, 6, &where),
      GMARK_TREE_OK);
  const size_t nodes_before = gmark_tree_document_node_count(doc);
  Node * copy = reinterpret_cast<Node *>(0x1);

  // Text creation takes two allocations; span copying is the third.
  fa.arm(3);
  const GMARK_Tree_Status status = gmark_tree_clone(doc, original, false,
      &copy);
  fa.disarm();

  EXPECT_EQ(status, GMARK_TREE_E_OOM);
  EXPECT_EQ(copy, reinterpret_cast<Node *>(0x1));
  EXPECT_TRUE(fa.failed);
  EXPECT_EQ(gmark_tree_document_node_count(doc), nodes_before);
  EXPECT_EQ(markup_check_invariants(doc), nullptr);
}

TEST_F(MarkupTree, CloningIsHowANodeCrossesDocuments) {
  Node * original = build_sample(doc);
  GMARK_Tree_Document * other = new_doc(gmark_tree_options_default());
  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(other, original, true, &copy), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_node_document(copy), other);
  EXPECT_TRUE(gmark_tree_equal(original, copy));
  // The namespace string the copy reports is the other document's own.
  EXPECT_STREQ(gmark_tree_element_namespace(copy), GMARK_TREE_NS_SVG);
  EXPECT_EQ(markup_check_invariants(other), nullptr);
  gmark_tree_document_free(other);
}

TEST_F(MarkupTree, ADocumentCannotBeCloned) {
  Node * copy = nullptr;
  EXPECT_EQ(gmark_tree_clone(doc, root(), true, &copy), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_clone(doc, nullptr, true, &copy), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_clone(nullptr, element("a"), true, &copy),
      GMARK_TREE_E_INVALID);
}

TEST_F(MarkupTree, ACloneStopsAtTheDocumentsNodeLimitAndLeavesNothingBehind) {
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_nodes = 7;
  GMARK_Tree_Document * small = new_doc(o);
  Node * copy = reinterpret_cast<Node *>(0x1);
  Node * original = build_sample(doc);  // far more than seven nodes
  EXPECT_EQ(gmark_tree_clone(small, original, true, &copy), GMARK_TREE_E_LIMIT);
  EXPECT_EQ(copy, reinterpret_cast<Node *>(0x1));
  EXPECT_EQ(gmark_tree_document_node_count(small), 1u);
  EXPECT_EQ(markup_check_invariants(small), nullptr);
  gmark_tree_document_free(small);
}

TEST_F(MarkupTree, EqualityIgnoresAttributeOrderButNotPrefixesOrValues) {
  auto with = [&](std::initializer_list<std::pair<const char *, const char *>> attrs,
                 const char * prefix) {
    Node * e = element("e", nullptr, prefix);
    for (auto & kv : attrs) {
      EXPECT_EQ(gmark_tree_element_set_attribute(
                    e, nullptr, nullptr, kv.first, kv.second, strlen(kv.second)),
          GMARK_TREE_OK);
    }
    return e;
  };
  Node * ab = with({{"a", "1"}, {"b", "2"}}, nullptr);
  Node * ba = with({{"b", "2"}, {"a", "1"}}, nullptr);
  Node * other_value = with({{"a", "1"}, {"b", "3"}}, nullptr);
  Node * fewer = with({{"a", "1"}}, nullptr);
  Node * prefixed = with({{"a", "1"}, {"b", "2"}}, "p");
  EXPECT_TRUE(gmark_tree_equal(ab, ba));
  EXPECT_FALSE(gmark_tree_equal(ab, other_value));
  EXPECT_FALSE(gmark_tree_equal(ab, fewer));
  EXPECT_FALSE(gmark_tree_equal(fewer, ab));
  EXPECT_FALSE(gmark_tree_equal(ab, prefixed));
}

TEST_F(MarkupTree, EqualityDistinguishesTemplateContentFromChildren) {
  Node * a = element("template");
  Node * b = element("template");
  Node * content = nullptr;
  ASSERT_EQ(gmark_tree_element_ensure_template_content(a, &content),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(content, element("x")), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(b, element("x")), GMARK_TREE_OK);
  EXPECT_FALSE(gmark_tree_equal(a, b));
  EXPECT_FALSE(gmark_tree_equal(b, a));
}

TEST_F(MarkupTree, EqualityDistinguishesKindsAndData) {
  EXPECT_TRUE(gmark_tree_equal(nullptr, nullptr));
  EXPECT_FALSE(gmark_tree_equal(nullptr, text("a")));
  EXPECT_TRUE(gmark_tree_equal(text("a"), text("a")));
  EXPECT_FALSE(gmark_tree_equal(text("a"), text("b")));
  EXPECT_FALSE(gmark_tree_equal(text("a"), comment("a")));
  EXPECT_FALSE(gmark_tree_equal(text("a"), text("ab")));
}

// ---- Dump ------------------------------------------------------------------

TEST_F(MarkupTree, TheDumpOfASampleIsExactlyThis) {
  Node * e = build_sample(doc);
  EXPECT_EQ(dump(e),
      "<{http://www.w3.org/2000/svg}s:svg>\n"
      "  @id=\"root\"\n"
      "  @{http://www.w3.org/1999/xlink}xlink:href=\"#a\"\n"
      "  \"hello\"\n"
      "  <!--\" note \"-->\n"
      "  <?pi \"data\"?>\n"
      "  <![CDATA[\"<raw>\"]]>\n"
      "  <template>\n"
      "    #template-content\n"
      "      <leaf>\n");
}

TEST_F(MarkupTree, TheDumpEscapesWhatWouldMakeItAmbiguous) {
  Node * t = nullptr;
  ASSERT_EQ(gmark_tree_create_text(doc, "a\"b\\c\nd\te\rf\x01g\x7f", 14, &t),
      GMARK_TREE_OK);
  EXPECT_EQ(dump(t), "\"a\\\"b\\\\c\\nd\\te\\rf\\x01g\\x7F\"\n");
}

TEST_F(MarkupTree, TheDumpOfADocumentShowsItsDoctypeWithAbsentIdentifiersAsDashes) {
  Node * d = nullptr;
  ASSERT_EQ(gmark_tree_create_doctype(doc, "html", "-//W3C//DTD", nullptr, &d),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(root(), d), GMARK_TREE_OK);
  EXPECT_EQ(dump(root()), "#document\n  <!DOCTYPE \"html\" \"-//W3C//DTD\" ->\n");
}

// ---- Limits ----------------------------------------------------------------

TEST_F(MarkupTree, MaxDepthStopsAnInsertionExactlyAtTheLimit) {
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_depth = 3;
  gmark_tree_document_free(doc);
  doc = new_doc(o);
  // The document is depth 0, so the limit allows root > a > b > c.
  Node * a = element("a");
  Node * b = element("b");
  Node * c = element("c");
  Node * d = element("d");
  ASSERT_EQ(gmark_tree_append_child(root(), a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(a, b), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(b, c), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(c, d), GMARK_TREE_E_LIMIT);
  EXPECT_EQ(gmark_tree_node_parent(d), nullptr);
}

TEST_F(MarkupTree, MaxDepthCountsTheDescendantsOfASubtreeBeingMoved) {
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_depth = 3;
  gmark_tree_document_free(doc);
  doc = new_doc(o);
  Node * a = element("a");
  Node * b = element("b");
  Node * c = element("c");
  ASSERT_EQ(gmark_tree_append_child(b, c), GMARK_TREE_OK);  // b > c: height 1
  ASSERT_EQ(gmark_tree_append_child(root(), a), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(a, b), GMARK_TREE_OK);  // root>a>b>c = 3
  Node * x = element("x");
  ASSERT_EQ(gmark_tree_append_child(root(), x), GMARK_TREE_E_HIERARCHY)
      << "(the document already has an element)";
  // Deeper: b with c under it, placed under c's depth, would be depth 5.
  Node * deep = element("deep");
  ASSERT_EQ(gmark_tree_append_child(c, deep), GMARK_TREE_E_LIMIT);
  Node * sub = element("sub");
  Node * subkid = element("subkid");
  ASSERT_EQ(gmark_tree_append_child(sub, subkid), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(b, sub), GMARK_TREE_E_LIMIT)
      << "sub has a child, so putting it under b (depth 2) reaches depth 4";
  EXPECT_EQ(gmark_tree_append_child(a, sub), GMARK_TREE_OK)
      << "under a (depth 1) it reaches 3";
}

TEST_F(MarkupTree, MaxDepthCountsAFragmentsChildrenAtTheDepthTheyLandAt) {
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_depth = 2;
  gmark_tree_document_free(doc);
  doc = new_doc(o);
  Node * p = element("p");
  ASSERT_EQ(gmark_tree_append_child(root(), p), GMARK_TREE_OK);  // depth 1
  Node * f = fragment();
  Node * kid = element("kid");
  Node * grandkid = element("grandkid");
  ASSERT_EQ(gmark_tree_append_child(f, kid), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(p, f), GMARK_TREE_OK)
      << "kid lands at depth 2, which is the limit";
  Node * g = fragment();
  ASSERT_EQ(gmark_tree_append_child(g, grandkid), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_append_child(kid, g), GMARK_TREE_E_LIMIT)
      << "grandkid would land at depth 3";
}

TEST_F(MarkupTree, MaxDepthZeroMeansNoLimit) {
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_depth = 0;
  gmark_tree_document_free(doc);
  doc = new_doc(o);
  Node * cur = root();
  for (int i = 0; i < 2000; i++) {
    Node * e = element("e");
    ASSERT_EQ(gmark_tree_append_child(cur, e), GMARK_TREE_OK);
    cur = e;
    if (i == 0) {
      // Only one element may stand directly under the document, so the chain
      // continues beneath it.
    }
  }
}

TEST_F(MarkupTree, MaxNodesStopsCreationAndAFailedCreationCostsNothing) {
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_nodes = 3;
  gmark_tree_document_free(doc);
  doc = new_doc(o);  // the root is one
  Node * n = nullptr;
  ASSERT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, "a", &n), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, "b", &n), GMARK_TREE_OK);
  Node * sentinel = reinterpret_cast<Node *>(0x1);
  n = sentinel;
  EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, "c", &n),
      GMARK_TREE_E_LIMIT);
  EXPECT_EQ(gmark_tree_create_text(doc, "t", 1, &n), GMARK_TREE_E_LIMIT);
  EXPECT_EQ(gmark_tree_create_fragment(doc, &n), GMARK_TREE_E_LIMIT);
  EXPECT_EQ(n, sentinel);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 3u);
}

TEST_F(MarkupTree, FreeingANodeMakesRoomUnderTheNodeLimit) {
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_nodes = 2;
  gmark_tree_document_free(doc);
  doc = new_doc(o);
  Node * a = nullptr;
  ASSERT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, "a", &a), GMARK_TREE_OK);
  Node * b = nullptr;
  EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, "b", &b),
      GMARK_TREE_E_LIMIT);
  ASSERT_EQ(gmark_tree_node_free(a), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_create_element(doc, nullptr, nullptr, "b", &b), GMARK_TREE_OK);
}

TEST_F(MarkupTree, MaxAttributesStopsAnElementFillingUpAndReplacingStillWorks) {
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_attributes = 2;
  gmark_tree_document_free(doc);
  doc = new_doc(o);
  Node * e = element("e");
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "a", "1", 1),
      GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "b", "1", 1),
      GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "c", "1", 1),
      GMARK_TREE_E_LIMIT);
  EXPECT_EQ(gmark_tree_element_set_attribute(e, nullptr, nullptr, "a", "2", 1),
      GMARK_TREE_OK) << "replacing adds no attribute";
  EXPECT_EQ(gmark_tree_element_attribute_count(e), 2u);
}

// ---- Depth: nothing recurses -----------------------------------------------

TEST_F(MarkupTree, ATreeAHundredThousandDeepIsClonedComparedDumpedAndFreed) {
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_depth = 0;
  gmark_tree_document_free(doc);
  doc = new_doc(o);
  Node * top = element("e");
  Node * cur = top;
  for (int i = 0; i < 100000; i++) {
    Node * e = element("e");
    ASSERT_EQ(gmark_tree_append_child(cur, e), GMARK_TREE_OK);
    cur = e;
  }
  Node * copy = nullptr;
  ASSERT_EQ(gmark_tree_clone(doc, top, true, &copy), GMARK_TREE_OK);
  EXPECT_TRUE(gmark_tree_equal(top, copy));
  // Not dumped at this depth: a dump indents each line by its depth, so its
  // output is quadratic in the depth by nature (a hundred thousand levels is
  // ten billion spaces), which is a property of the format and not of the walk.
  // The walk is exercised at a depth where the output is affordable.
  Node * shallow_top = element("e");
  Node * cur2 = shallow_top;
  for (int i = 0; i < 3000; i++) {
    Node * e = element("e");
    ASSERT_EQ(gmark_tree_append_child(cur2, e), GMARK_TREE_OK);
    cur2 = e;
  }
  FILE * sink = fopen("/dev/null", "w");
  ASSERT_NE(sink, nullptr);
  gmark_tree_dump(shallow_top, sink);
  fclose(sink);
  char * out = nullptr;
  ASSERT_EQ(gmark_tree_node_text_content(top, nullptr, &out, nullptr),
      GMARK_TREE_OK);
  gmark_tree_string_free(&fa.alloc, out);
  ASSERT_EQ(gmark_tree_node_free(top), GMARK_TREE_OK);
  // `copy` is freed by the document, which has to cope with it too.
}

TEST_F(MarkupTree, MovingASubtreeUnderMaxDepthZeroCostsNoWalk) {
  // Not a timing test: with no limit set the height of what is inserted is
  // never computed, which is what keeps a parser's reparenting linear.
  GMARK_Tree_Options o = gmark_tree_options_default();
  o.max_depth = 0;
  gmark_tree_document_free(doc);
  doc = new_doc(o);
  Node * a = element("a");
  Node * b = element("b");
  Node * cur = a;
  for (int i = 0; i < 1000; i++) {
    Node * e = element("e");
    ASSERT_EQ(gmark_tree_append_child(cur, e), GMARK_TREE_OK);
    cur = e;
  }
  for (int i = 0; i < 100; i++) {
    ASSERT_EQ(gmark_tree_append_child(b, a), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_remove(a), GMARK_TREE_OK);
  }
}

// ---- Arguments the header promises are checked ------------------------------

TEST_F(MarkupTree, ANullDocumentIsRefusedOrAnswersNullByEachFunctionsOwnContract) {
  EXPECT_EQ(gmark_tree_document_element(nullptr), nullptr);
  EXPECT_EQ(gmark_tree_document_doctype(nullptr), nullptr);
  EXPECT_EQ(gmark_tree_document_root(nullptr), nullptr);
  EXPECT_EQ(gmark_tree_document_node_count(nullptr), 0u);
  EXPECT_EQ(gmark_tree_document_set_encoding(nullptr, "utf-8",
                GMARK_TREE_ENCODING_CALLER), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_document_encoding(nullptr, nullptr), nullptr);
  EXPECT_EQ(gmark_tree_document_set_xml_declaration(nullptr, "1.0",
                GMARK_TREE_STANDALONE_NO), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_document_xml_version(nullptr, nullptr), nullptr);
  Node * n = nullptr;
  EXPECT_EQ(gmark_tree_create_fragment(nullptr, &n), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_create_fragment(doc, nullptr), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_create_processing_instruction(doc, nullptr, "d", 1, &n),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_create_processing_instruction(doc, "t", nullptr, 3, &n),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_create_processing_instruction(doc, "t", "d", 1, nullptr),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_create_processing_instruction(doc, "\xFF", "d", 1, &n),
      GMARK_TREE_E_ENCODING);
  EXPECT_EQ(gmark_tree_create_doctype(doc, "html", "\xFF", nullptr, &n),
      GMARK_TREE_E_ENCODING);
  EXPECT_EQ(gmark_tree_create_doctype(doc, "html", nullptr, "\xFF", &n),
      GMARK_TREE_E_ENCODING);
  EXPECT_EQ(gmark_tree_document_node_count(doc), 1u) << "nothing was made";
}

TEST_F(MarkupTree, ANullOrWrongKindNodeIsRefusedOrAnswersNullByEachFunctionsOwnContract) {
  Node * t = text("t");
  Node * e = element("e");
  char * out = reinterpret_cast<char *>(0x1);
  EXPECT_EQ(gmark_tree_node_data(nullptr, nullptr), nullptr);
  EXPECT_EQ(gmark_tree_node_set_data(nullptr, "x", 1), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_node_set_data(t, nullptr, 3), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_node_text_content(nullptr, nullptr, &out, nullptr),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_node_text_content(e, nullptr, nullptr, nullptr),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(out, reinterpret_cast<char *>(0x1));
  GMARK_Tree_Attribute a;
  EXPECT_FALSE(gmark_tree_element_get_attribute(e, nullptr, nullptr, &a));
  EXPECT_FALSE(gmark_tree_element_get_attribute(t, nullptr, "id", &a));
  EXPECT_FALSE(gmark_tree_element_get_attribute(nullptr, nullptr, "id", &a));
  EXPECT_FALSE(gmark_tree_element_remove_attribute(t, nullptr, "id"));
  EXPECT_FALSE(gmark_tree_element_remove_attribute(nullptr, nullptr, "id"));
  EXPECT_EQ(gmark_tree_element_attribute_at(t, 0, &a), GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_element_attribute_at(e, 0, nullptr), GMARK_TREE_E_INVALID);
  EXPECT_FALSE(gmark_tree_element_attribute_location(t, 0, nullptr));
  EXPECT_FALSE(gmark_tree_node_location(nullptr, nullptr));
  EXPECT_EQ(gmark_tree_element_template_content(t), nullptr);
  EXPECT_EQ(gmark_tree_element_ensure_template_content(t, nullptr),
      GMARK_TREE_E_INVALID);
  EXPECT_EQ(gmark_tree_node_next_sibling(nullptr), nullptr);
  EXPECT_EQ(gmark_tree_node_previous_sibling(nullptr), nullptr);
  EXPECT_EQ(gmark_tree_node_last_child(nullptr), nullptr);
}

TEST_F(MarkupTree, DumpingNothingWritesNothing) {
  gmark_tree_dump(nullptr, stdout);
  gmark_tree_dump(element("e"), nullptr);
}

TEST_F(MarkupTree, ANextInOrderWalkLeavesNullWhenTheNodeIsNotInsideTheRoot) {
  // The walk is confined to `root`'s subtree. Started at a node that is not in
  // it, it must not wander off through the node's own ancestors or the
  // detached list; it ends.
  Node * a = element("a");
  Node * b = element("b");
  Node * c = element("c");
  ASSERT_EQ(gmark_tree_append_child(a, b), GMARK_TREE_OK);
  EXPECT_EQ(gmark_tree_node_next_in_order(a, c, false), nullptr);
  EXPECT_EQ(gmark_tree_node_next_in_order(b, c, true), nullptr);
}

// ---- Statuses --------------------------------------------------------------

TEST(MarkupStatus, EveryStatusHasADistinctNonEmptyString) {
  const GMARK_Tree_Status all[] = {
      GMARK_TREE_OK, GMARK_TREE_E_INVALID, GMARK_TREE_E_OOM,
      GMARK_TREE_E_LIMIT, GMARK_TREE_E_HIERARCHY,
      GMARK_TREE_E_WRONG_DOCUMENT, GMARK_TREE_E_STATE, GMARK_TREE_E_NAME,
      GMARK_TREE_E_ENCODING, GMARK_TREE_E_UNREPRESENTABLE,
      GMARK_TREE_E_WRITE};
  std::vector<std::string> seen;
  for (GMARK_Tree_Status s : all) {
    const std::string text = gmark_tree_status_string(s);
    EXPECT_FALSE(text.empty());
    EXPECT_NE(text, "unknown status");
    for (const std::string & other : seen) {
      EXPECT_NE(text, other);
    }
    seen.push_back(text);
  }
  EXPECT_STREQ(gmark_tree_status_string((GMARK_Tree_Status)999), "unknown status");
}

// ---- What the markup tests do not cover, and why --------------------------
//
// With these four files (tree, model, escape, invariants) src/tree is covered
// to the line except the following, each of which was read and is a guard, not
// a promise:
//
//   tree_support.c   markup_copy(): len == SIZE_MAX          } arithmetic that
//                      markup_atom_intern(): name length       } would overflow
//                      grow_table(): doubling past SIZE_MAX    } size_t, for a
//                      markup_buf_append(): length + len       } string of
//                      markup_buf_append(): doubling           } ~2^63 bytes
//                      markup_check_utf8(): NULL with len > 0  } every caller has
//                                                              } already refused
//   tree_document.c      set_attribute(): attribute-array growth overflow
//
// None can be reached through the public API without an allocation of 2^63
// bytes, which no allocator here would grant and no test could construct, and
// they stay because the alternative is wrapping silently.
