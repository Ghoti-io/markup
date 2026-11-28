/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.
 */

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/xml.h>

#include "../../src/tree/tree_internal.h"
#include "../../src/xml/xml_internal.h"

namespace {

struct MemorySubset {
  std::string bytes;
  size_t at = 0;
  size_t closes = 0;
  int identity = 0;
};

static GMARK_XML_Source_Read_Result read_subset(void *handle,
    unsigned char *buffer, size_t capacity, size_t *read) {
  auto *source = static_cast<MemorySubset *>(handle);
  const size_t amount = std::min(capacity, source->bytes.size() - source->at);
  if (!amount) { *read = 0; return GMARK_XML_SOURCE_EOF; }
  std::memcpy(buffer, source->bytes.data() + source->at, amount);
  source->at += amount;
  *read = amount;
  return GMARK_XML_SOURCE_DATA;
}

static void close_subset(void *handle) {
  ++static_cast<MemorySubset *>(handle)->closes;
}

static GMARK_XML_Resolver_Result resolve_subset(
    const GMARK_XML_Resolve_Request *request, void *user,
    GMARK_XML_External_Source *out) {
  if (request->kind != GMARK_XML_RESOURCE_EXTERNAL_SUBSET)
    return GMARK_XML_RESOLVER_DECLINED;
  auto *source = static_cast<MemorySubset *>(user);
  *out = {source, &source->identity, "memory:external.dtd", read_subset, close_subset};
  return GMARK_XML_RESOLVER_OPENED;
}

static const markup_doctype *doctype(const GMARK_Tree_Document *doc) {
  return reinterpret_cast<const markup_doctype *>(
      gmark_tree_document_doctype(doc));
}

static const markup_dtd_binding *binding(const markup_doctype *d,
    int kind, const char *element, const char *name) {
  for (size_t i = 0; i < d->binding_count; ++i) {
    const auto &candidate = d->bindings[i];
    if (candidate.kind == kind && candidate.name == std::string(name)
        && ((!element && !candidate.element_name)
            || (element && candidate.element_name
                && candidate.element_name == std::string(element))))
      return &candidate;
  }
  return nullptr;
}

TEST(XmlDtdBinding, FirstEntityAndElementBindingsWinAndSyntaxStaysVisible) {
  const std::string input =
      "<!DOCTYPE root ["
      "<!ENTITY % decl \"<!ENTITY item 'from-pe'>\">%decl;"
      "<!ENTITY item 'shadow'>"
      "<!ELEMENT root EMPTY><!ELEMENT root ANY>"
      "]><root/>";
  auto options = gmark_xml_parse_options_default();
  options.dtd_mode = GMARK_XML_DTD_PROCESS;
  GMARK_Tree_Document *doc = nullptr;
  GMARK_XML_Error error{};
  ASSERT_EQ(gmark_xml_parse(input.data(), input.size(), &options, &doc, &error),
      GMARK_XML_OK) << error.message;
  ASSERT_NE(doc, nullptr);
  const auto *d = doctype(doc);
  ASSERT_NE(d, nullptr);
  EXPECT_EQ(d->syntax_count, 5u);
  EXPECT_EQ(d->generated_syntax_count, 1u);
  ASSERT_EQ(d->binding_count, 3u);
  const auto *parameter = binding(d, 4, nullptr, "decl");
  ASSERT_NE(parameter, nullptr);
  const auto *entity = binding(d, GMARK_TREE_DTD_ENTITY, nullptr, "item");
  ASSERT_NE(entity, nullptr);
  EXPECT_NE(std::string(entity->source, entity->source_length).find("'from-pe'"),
      std::string::npos);
  GMARK_Tree_DTD_Syntax generated{};
  ASSERT_TRUE(gmark_tree_doctype_generated_syntax(
      gmark_tree_document_doctype(doc), 0, &generated));
  EXPECT_STREQ(generated.parameter_entity, "decl");
  const auto *element = binding(d, GMARK_TREE_DTD_ELEMENT, nullptr, "root");
  ASSERT_NE(element, nullptr);
  EXPECT_NE(std::string(element->source, element->source_length).find("EMPTY"),
      std::string::npos);
  EXPECT_EQ(markup_check_invariants(doc), nullptr);
  gmark_tree_document_free(doc);
}

TEST(XmlDtdBinding, ExternalBindingsFollowInternalPrecedenceAndAttlistsMerge) {
  MemorySubset external{
      "<!ENTITY item 'external'><!ELEMENT root ANY>"
      "<!ATTLIST root a CDATA 'external-a' b CDATA 'external-b'>"
      "<!NOTATION image SYSTEM 'external-image'>"};
  const std::string input =
      "<!DOCTYPE root SYSTEM 'memory:external.dtd' ["
      "<!ENTITY item 'internal'><!ELEMENT root EMPTY>"
      "<!ATTLIST root b CDATA 'internal-b'>"
      "<!NOTATION image SYSTEM 'internal-image'>"
      "]><root/>";
  auto options = gmark_xml_parse_options_default();
  options.dtd_mode = GMARK_XML_DTD_PROCESS;
  options.external_access = GMARK_XML_EXTERNAL_ACCESS_ALLOW;
  options.resolver = resolve_subset;
  options.resolver_user_data = &external;
  GMARK_Tree_Document *doc = nullptr;
  GMARK_XML_Error error{};
  ASSERT_EQ(gmark_xml_parse(input.data(), input.size(), &options, &doc, &error),
      GMARK_XML_OK) << error.message;
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(external.closes, 1u);
  const auto *d = doctype(doc);
  ASSERT_NE(d, nullptr);
  EXPECT_EQ(d->syntax_count, 4u);
  EXPECT_EQ(d->external_syntax_count, 4u);
  ASSERT_EQ(d->binding_count, 5u);
  const auto *entity = binding(d, GMARK_TREE_DTD_ENTITY, nullptr, "item");
  ASSERT_NE(entity, nullptr);
  EXPECT_FALSE(entity->external_context);
  EXPECT_NE(std::string(entity->source, entity->source_length).find("'internal'"),
      std::string::npos);
  const auto *element = binding(d, GMARK_TREE_DTD_ELEMENT, nullptr, "root");
  ASSERT_NE(element, nullptr);
  EXPECT_FALSE(element->external_context);
  EXPECT_NE(std::string(element->source, element->source_length).find("EMPTY"),
      std::string::npos);
  const auto *attr_a = binding(d, GMARK_TREE_DTD_ATTLIST, "root", "a");
  const auto *attr_b = binding(d, GMARK_TREE_DTD_ATTLIST, "root", "b");
  ASSERT_NE(attr_a, nullptr);
  ASSERT_NE(attr_b, nullptr);
  EXPECT_TRUE(attr_a->external_context);
  EXPECT_FALSE(attr_b->external_context);
  EXPECT_NE(std::string(attr_b->source, attr_b->source_length).find("'internal-b'"),
      std::string::npos);
  const auto *notation = binding(d, GMARK_TREE_DTD_NOTATION, nullptr, "image");
  ASSERT_NE(notation, nullptr);
  EXPECT_FALSE(notation->external_context);
  EXPECT_NE(std::string(notation->source, notation->source_length).find("internal-image"),
      std::string::npos);
  auto *root = gmark_tree_node_first_child(gmark_tree_document_root(doc));
  while (root && gmark_tree_node_kind(root) != GMARK_TREE_KIND_ELEMENT)
    root = gmark_tree_node_next_sibling(root);
  ASSERT_NE(root, nullptr);
  GMARK_Tree_Attribute attr{};
  ASSERT_TRUE(gmark_tree_element_get_attribute(root, nullptr, "a", &attr));
  EXPECT_STREQ(attr.value, "external-a");
  EXPECT_EQ(attr.origin, GMARK_TREE_ATTRIBUTE_DEFAULTED);
  ASSERT_TRUE(gmark_tree_element_get_attribute(root, nullptr, "b", &attr));
  EXPECT_STREQ(attr.value, "internal-b");
  EXPECT_EQ(attr.origin, GMARK_TREE_ATTRIBUTE_DEFAULTED);

  auto binding_snapshot = [](const markup_doctype *doctype) {
    std::vector<std::string> snapshot;
    for (size_t i = 0; i < doctype->binding_count; ++i) {
      const auto &item = doctype->bindings[i];
      snapshot.push_back(std::to_string(item.kind) + "|"
          + (item.element_name ? item.element_name : "") + "|" + item.name
          + "|" + std::string(item.source, item.source_length) + "|"
          + (item.external_context ? "external" : "internal"));
    }
    std::sort(snapshot.begin(), snapshot.end());
    return snapshot;
  };
  const auto before_rebuild = binding_snapshot(d);
  xml_ctx rebuild{};
  rebuild.allocator = &doc->allocator;
  rebuild.max_total_work = XML_DEFAULT_MAX_TOTAL_WORK;
  rebuild.max_validation_memory = XML_DEFAULT_MAX_VALIDATION_MEMORY;
  ASSERT_EQ(xml_doctype_rebuild_indexes(&rebuild,
      gmark_tree_document_doctype(doc)), GMARK_XML_OK) << rebuild.err.message;
  EXPECT_EQ(rebuild.dtd_binding_count, 5u);
  EXPECT_EQ(d->binding_count, 5u);
  EXPECT_EQ(binding_snapshot(d), before_rebuild);
  EXPECT_EQ(markup_check_invariants(doc), nullptr);
  xml_source_free(&rebuild);
  gmark_tree_document_free(doc);
}

TEST(XmlDtdBinding, DeclaredDefaultsAndTokenizedValuesPrecedeNamespaceBinding) {
  const std::string input =
      "<!DOCTYPE root ["
      "<!ENTITY ent 'entity-value'>"
      "<!ATTLIST root xmlns CDATA 'urn:default' xmlns:p CDATA 'urn:p' "
      "id ID '  a   b  ' explicit ID 'default-id' "
      "fixed CDATA #FIXED 'fixed-value' token NMTOKEN #IMPLIED "
      "char CDATA 'x&#x20;y' entity CDATA '&ent;' empty CDATA '' "
      "p:code CDATA 'default-code' required CDATA #REQUIRED "
      "implied CDATA #IMPLIED>"
      "]><root explicit='  custom  ' token='  x  y  '/>";
  auto options = gmark_xml_parse_options_default();
  options.dtd_mode = GMARK_XML_DTD_PROCESS;
  GMARK_Tree_Document *doc = nullptr;
  GMARK_XML_Error error{};
  ASSERT_EQ(gmark_xml_parse(input.data(), input.size(), &options, &doc, &error),
      GMARK_XML_OK) << error.message;
  ASSERT_NE(doc, nullptr);
  auto *root = gmark_tree_node_next_sibling(
      gmark_tree_node_first_child(gmark_tree_document_root(doc)));
  ASSERT_NE(root, nullptr);
  EXPECT_STREQ(gmark_tree_element_namespace(root), "urn:default");
  GMARK_Tree_Attribute attr{};
  ASSERT_TRUE(gmark_tree_element_get_attribute(root, nullptr, "id", &attr));
  EXPECT_STREQ(attr.value, "a b");
  EXPECT_EQ(attr.origin, GMARK_TREE_ATTRIBUTE_DEFAULTED);
  ASSERT_TRUE(gmark_tree_element_get_attribute(root, nullptr, "explicit", &attr));
  EXPECT_STREQ(attr.value, "custom");
  EXPECT_EQ(attr.origin, GMARK_TREE_ATTRIBUTE_EXPLICIT);
  ASSERT_TRUE(gmark_tree_element_get_attribute(root, nullptr, "char", &attr));
  EXPECT_STREQ(attr.value, "x y");
  ASSERT_TRUE(gmark_tree_element_get_attribute(root, nullptr, "entity", &attr));
  EXPECT_STREQ(attr.value, "entity-value");
  ASSERT_TRUE(gmark_tree_element_get_attribute(root, nullptr, "empty", &attr));
  EXPECT_STREQ(attr.value, "");
  EXPECT_FALSE(gmark_tree_element_get_attribute(root, nullptr, "required", &attr));
  EXPECT_FALSE(gmark_tree_element_get_attribute(root, nullptr, "implied", &attr));
  bool saw_code = false;
  for (size_t i = 0; i < gmark_tree_element_attribute_count(root); i++) {
    GMARK_Tree_Attribute candidate{};
    ASSERT_EQ(gmark_tree_element_attribute_at(root, i, &candidate), GMARK_TREE_OK);
    if (std::strcmp(candidate.local, "code") == 0) {
      saw_code = true;
      EXPECT_STREQ(candidate.ns, "urn:p");
      EXPECT_STREQ(candidate.value, "default-code");
      EXPECT_EQ(candidate.origin, GMARK_TREE_ATTRIBUTE_DEFAULTED);
    }
  }
  EXPECT_TRUE(saw_code);
  ASSERT_TRUE(gmark_tree_element_get_attribute(root, nullptr, "fixed", &attr));
  EXPECT_STREQ(attr.value, "fixed-value");
  EXPECT_EQ(attr.origin, GMARK_TREE_ATTRIBUTE_DEFAULTED);
  ASSERT_TRUE(gmark_tree_element_get_attribute(root, nullptr, "token", &attr));
  EXPECT_STREQ(attr.value, "x y");
  EXPECT_EQ(attr.origin, GMARK_TREE_ATTRIBUTE_EXPLICIT);
  GMARK_Tree_Attribute xmlns{};
  ASSERT_TRUE(gmark_tree_element_get_attribute(root,
      GMARK_TREE_NS_XMLNS, "xmlns", &xmlns));
  EXPECT_STREQ(xmlns.value, "urn:default");
  GMARK_Tree_Document *clone_doc = nullptr;
  ASSERT_EQ(gmark_tree_document_new(nullptr, &clone_doc), GMARK_TREE_OK);
  GMARK_Tree_Node *clone = nullptr;
  ASSERT_EQ(gmark_tree_clone(clone_doc, root, true, &clone), GMARK_TREE_OK);
  EXPECT_TRUE(gmark_tree_equal(root, clone));
  GMARK_Tree_Attribute cloned_attr{};
  ASSERT_TRUE(gmark_tree_element_get_attribute(clone, nullptr, "id", &cloned_attr));
  EXPECT_EQ(cloned_attr.origin, GMARK_TREE_ATTRIBUTE_DEFAULTED);
  gmark_tree_document_free(clone_doc);
  gmark_tree_document_free(doc);

  GMARK_XML_Reader *reader = gmark_xml_reader_new(&options);
  ASSERT_NE(reader, nullptr);
  for (size_t i = 0; i < input.size(); i++)
    ASSERT_EQ(gmark_xml_reader_feed(reader, input.data() + i, 1, &error),
        GMARK_XML_OK) << error.message;
  ASSERT_EQ(gmark_xml_reader_feed(reader, nullptr, 0, &error), GMARK_XML_OK)
      << error.message;
  bool saw_root = false;
  GMARK_XML_Event event{};
  while (gmark_xml_reader_next(reader, &event) == GMARK_XML_OK) {
    if (event.type != GMARK_XML_EVENT_ELEMENT_START
        || std::strcmp(event.local_name, "root") != 0) continue;
    saw_root = true;
    EXPECT_STREQ(event.namespace_uri, "urn:default");
    bool saw_defaulted_id = false;
    bool saw_explicit_token = false;
    for (size_t i = 0; i < event.attribute_count; i++) {
      const auto &attribute = event.attributes[i];
      if (std::strcmp(attribute.local_name, "id") == 0) {
        saw_defaulted_id = true;
        EXPECT_STREQ(attribute.value, "a b");
        EXPECT_EQ(attribute.origin, GMARK_TREE_ATTRIBUTE_DEFAULTED);
      }
      if (std::strcmp(attribute.local_name, "token") == 0) {
        saw_explicit_token = true;
        EXPECT_STREQ(attribute.value, "x y");
        EXPECT_EQ(attribute.origin, GMARK_TREE_ATTRIBUTE_EXPLICIT);
      }
    }
    EXPECT_TRUE(saw_defaulted_id);
    EXPECT_TRUE(saw_explicit_token);
  }
  EXPECT_TRUE(saw_root);
  gmark_xml_reader_free(reader);

  options.max_attributes = 1;
  doc = nullptr;
  EXPECT_EQ(gmark_xml_parse(input.data(), input.size(), &options, &doc, &error),
      GMARK_XML_E_LIMIT_ATTRIBUTES);
  EXPECT_EQ(doc, nullptr);
}

TEST(XmlDtdBinding, DefaultedAttributesAreCheckedAfterNamespaceBinding) {
  const std::string input =
      "<!DOCTYPE root [<!ATTLIST root p:a CDATA 'one' q:a CDATA 'two'>]>"
      "<root xmlns:p='urn:same' xmlns:q='urn:same'/>";
  auto options = gmark_xml_parse_options_default();
  options.dtd_mode = GMARK_XML_DTD_PROCESS;
  GMARK_Tree_Document *doc = nullptr;
  GMARK_XML_Error error{};
  EXPECT_EQ(gmark_xml_parse(input.data(), input.size(), &options, &doc, &error),
      GMARK_XML_E_DUPLICATE_ATTRIBUTE);
  EXPECT_EQ(doc, nullptr);
}

TEST(XmlDtdBinding, UnresolvedDefaultReferencesFailWithoutPublishingATree) {
  const std::string input =
      "<!DOCTYPE root [<!ATTLIST root value CDATA '&missing;'>]><root/>";
  auto options = gmark_xml_parse_options_default();
  options.dtd_mode = GMARK_XML_DTD_PROCESS;
  GMARK_Tree_Document *doc = nullptr;
  GMARK_XML_Error error{};
  EXPECT_EQ(gmark_xml_parse(input.data(), input.size(), &options, &doc, &error),
      GMARK_XML_E_ENTITY);
  EXPECT_EQ(doc, nullptr);
  EXPECT_EQ(error.byte_offset, input.find("<!ATTLIST"));
}

// The declarations are found by name through indexes (the parser's and the doctype's): with thousands of them, interleaved
// kinds and repeated names, every one is still found, the first binding of a name still wins, and an element's defaults
// still come in declaration order however its attribute-list declarations are spread through the subset.
TEST(XmlDtdBinding, ThousandsOfDeclarationsBindByNameAndTheFirstWins) {
  const size_t n = 3000;
  std::string subset = "<!DOCTYPE r [";
  for (size_t i = 0; i < n; ++i) {
    const std::string k = std::to_string(i);
    subset += "<!ENTITY e" + k + " \"v" + k + ";\">";
    subset += "<!ENTITY % p" + k + " \"<!-- " + k + " -->\">";
    subset += "<!NOTATION n" + k + " SYSTEM \"x" + k + "\">";
    subset += "<!ATTLIST x" + k + " a CDATA \"d" + k + "\">";
    if (i % 30 == 0) subset += "<!ATTLIST r a" + std::to_string(i / 30) + " CDATA \"r" + std::to_string(i / 30) + "\">";
  }
  for (size_t i = 0; i < n; i += 7) {
    const std::string k = std::to_string(i);
    subset += "<!ENTITY e" + k + " \"second\">";                 // ignored: the first binds
    subset += "<!ATTLIST x" + k + " a CDATA \"second\">";
  }
  subset += "<!ATTLIST r a5 CDATA \"second\" a100 CDATA \"last\">"; // a5 ignored, a100 new
  subset += "%p0;%p2999;]>";
  std::string body = "<r a7='explicit'>";
  std::string expected;
  for (size_t i = n; i-- > 0;) {
    const std::string k = std::to_string(i);
    body += "&e" + k + ";";
    expected += "v" + k + ";";
  }
  body += "<x0/><x2999/></r>";
  const std::string input = subset + body;

  GMARK_XML_Parse_Options options = gmark_xml_parse_options_default();
  options.dtd_mode = GMARK_XML_DTD_PROCESS;
  GMARK_Tree_Document *doc = nullptr;
  GMARK_XML_Error error{};
  ASSERT_EQ(gmark_xml_parse(input.data(), input.size(), &options, &doc, &error), GMARK_XML_OK) << error.message;
  EXPECT_EQ(markup_check_invariants(doc), nullptr);

  GMARK_Tree_Node *root = gmark_tree_document_element(doc);
  char *text = nullptr;
  size_t text_length = 0;
  ASSERT_EQ(gmark_tree_node_text_content(root, nullptr, &text, &text_length), GMARK_TREE_OK);
  EXPECT_EQ(std::string(text, text_length), expected);
  gmark_tree_string_free(nullptr, text);

  // r: the explicit a7 first, then the declared defaults in declaration order, a5 from its first declaration.
  ASSERT_EQ(gmark_tree_element_attribute_count(root), 101u);
  GMARK_Tree_Attribute a{};
  ASSERT_EQ(gmark_tree_element_attribute_at(root, 0, &a), GMARK_TREE_OK);
  EXPECT_EQ(std::string(a.local), "a7");
  EXPECT_EQ(std::string(a.value, a.value_length), "explicit");
  size_t at = 1;
  for (size_t j = 0; j <= 100; ++j) {
    if (j == 7) continue;
    ASSERT_EQ(gmark_tree_element_attribute_at(root, at++, &a), GMARK_TREE_OK);
    EXPECT_EQ(std::string(a.local), "a" + std::to_string(j));
    EXPECT_EQ(std::string(a.value, a.value_length), j == 100 ? std::string("last") : "r" + std::to_string(j));
  }
  GMARK_Tree_Node *x0 = gmark_tree_node_first_child(root);
  while (x0 && gmark_tree_node_kind(x0) != GMARK_TREE_KIND_ELEMENT) x0 = gmark_tree_node_next_sibling(x0);
  ASSERT_NE(x0, nullptr);
  ASSERT_TRUE(gmark_tree_element_get_attribute(x0, nullptr, "a", &a));
  EXPECT_EQ(std::string(a.value, a.value_length), "d0");

  // The doctype keeps one binding a key, each found, and a deep copy keeps them all.
  const markup_doctype *d = doctype(doc);
  ASSERT_NE(d, nullptr);
  EXPECT_EQ(d->binding_count, 4 * n + 101);
  for (size_t i = 0; i < n; i += 499) {
    const std::string k = std::to_string(i);
    const markup_dtd_binding *e = binding(d, GMARK_TREE_DTD_ENTITY, nullptr, ("e" + k).c_str());
    ASSERT_NE(e, nullptr) << k;
    EXPECT_EQ(std::string(e->source, e->source_length), "<!ENTITY e" + k + " \"v" + k + ";\">");
    EXPECT_NE(binding(d, GMARK_TREE_DTD_NOTATION, nullptr, ("n" + k).c_str()), nullptr) << k;
    EXPECT_NE(binding(d, GMARK_TREE_DTD_ATTLIST, ("x" + k).c_str(), "a"), nullptr) << k;
  }
  GMARK_Tree_Document *other = nullptr;
  GMARK_Tree_Node *copy = nullptr;
  ASSERT_EQ(gmark_tree_document_new(nullptr, &other), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_clone(other, gmark_tree_document_doctype(doc), true, &copy), GMARK_TREE_OK);
  const markup_doctype *c = reinterpret_cast<const markup_doctype *>(copy);
  ASSERT_EQ(c->binding_count, d->binding_count);
  for (size_t i = 0; i < d->binding_count; ++i) {
    EXPECT_EQ(c->bindings[i].kind, d->bindings[i].kind);
    EXPECT_EQ(std::string(c->bindings[i].name), std::string(d->bindings[i].name));
    EXPECT_EQ(std::string(c->bindings[i].source, c->bindings[i].source_length),
        std::string(d->bindings[i].source, d->bindings[i].source_length));
  }
  gmark_tree_node_free(copy);
  gmark_tree_document_free(other);
  gmark_tree_document_free(doc);
}

// Every entity expansion records a physical source; the table is kept in identifier order, which a lookup's binary
// search relies on, and a source recorded out of order goes to its place.
TEST(XmlDtdBinding, ExpansionSourcesStayInIdentifierOrder) {
  std::string input = "<!DOCTYPE r [<!ENTITY a \"&b;&b;\"><!ENTITY b \"x\">]><r>";
  for (int i = 0; i < 2000; ++i) input += "&a;";
  input += "</r>";
  GMARK_XML_Parse_Options options = gmark_xml_parse_options_default();
  options.dtd_mode = GMARK_XML_DTD_PROCESS;
  GMARK_Tree_Document *doc = nullptr;
  GMARK_XML_Error error{};
  ASSERT_EQ(gmark_xml_parse(input.data(), input.size(), &options, &doc, &error), GMARK_XML_OK) << error.message;
  ASSERT_EQ(doc->source_count, 1u + 3 * 2000);
  for (uint32_t id = 1; id <= doc->source_count; ++id) {
    GMARK_Tree_Source source{};
    ASSERT_TRUE(gmark_tree_document_source(doc, id, &source)) << id;
    EXPECT_EQ(source.id, id);
    if (id > 1) {
      EXPECT_STREQ(source.name, (id - 2) % 3 == 0 ? "a" : "b") << id;
      // Each &a; is followed by the two &b; inside it, whose parent is that a.
      EXPECT_EQ(source.reference_source_id, (id - 2) % 3 == 0 ? 1u : id - (id - 2) % 3) << id;
    }
  }
  EXPECT_FALSE(gmark_tree_document_source(doc, (uint32_t)doc->source_count + 1, nullptr));
  EXPECT_EQ(markup_check_invariants(doc), nullptr);

  // Out of order: inserted in place; a recorded identifier is refused.
  GMARK_Tree_Document *table = nullptr;
  ASSERT_EQ(gmark_tree_document_new(nullptr, &table), GMARK_TREE_OK);
  for (uint32_t id : {5u, 9u, 2u, 7u, 1u}) {
    ASSERT_EQ(markup_source_add(table, id, 0, GMARK_TREE_SOURCE_INTERNAL_ENTITY, "e"), GMARK_TREE_OK) << id;
  }
  EXPECT_EQ(markup_source_add(table, 7, 0, GMARK_TREE_SOURCE_INTERNAL_ENTITY, "e"), GMARK_TREE_E_INVALID);
  EXPECT_EQ(markup_source_add(table, 9, 0, GMARK_TREE_SOURCE_INTERNAL_ENTITY, "e"), GMARK_TREE_E_INVALID);
  ASSERT_EQ(table->source_count, 5u);
  const uint32_t order[] = {1, 2, 5, 7, 9};
  for (size_t i = 0; i < 5; ++i) EXPECT_EQ(table->sources[i].view.id, order[i]);
  EXPECT_FALSE(gmark_tree_document_source(table, 3, nullptr));
  EXPECT_TRUE(gmark_tree_document_source(table, 7, nullptr));
  gmark_tree_document_free(table);
  gmark_tree_document_free(doc);
}

} // namespace
