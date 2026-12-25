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
 * @file tree_document.h
 * @brief Building, reading and changing a markup document.
 *
 * ## Ownership
 *
 * A document owns every node made in it, **including a node that is not in the
 * tree**. gmark_tree_create_element() hands back a node with no parent; it is
 * the document's until it is inserted, and if the caller never inserts it,
 * gmark_tree_document_free() still releases it. The point is the error path:
 * a function that creates three nodes and fails on the fourth leaks nothing.
 * gmark_tree_node_free() releases a detached node early, and only a detached
 * one.
 *
 * A node never belongs to two documents. Inserting a node from another
 * document fails with GMARK_TREE_E_WRONG_DOCUMENT; gmark_tree_clone() makes
 * a copy in the target document, which is the way across.
 *
 * ## Names
 *
 * A name is a namespace URI, a prefix and a local name. All three are
 * NUL-terminated UTF-8; the namespace and the prefix may be NULL, the local
 * name may not be empty. **An empty namespace or prefix is the same as NULL**:
 * XML's `xmlns=""` undeclares a namespace and the DOM reads that as null, and a
 * tree that kept both would hold two "no namespace"s that compare unequal. **The tree does not check that a name is a valid XML
 * name**, because the HTML parser builds elements called `a$b` and `x:y` that
 * XML would refuse; gmark_tree_is_xml_name() and its siblings in
 * tree_escape.h are what an XML writer asks. Two names are the same name if
 * their namespace and local name are equal; the prefix is spelling.
 *
 * Every string returned from this API is valid until the node it came from is
 * freed or the field is changed, whichever comes first.
 *
 * ## Complexity
 *
 * Insertion of a node with no children is O(depth of the parent), and O(size
 * of the subtree) otherwise when max_depth is set (see
 * GMARK_Tree_Options::max_depth). Removal is O(1). Every walk this library
 * makes, freeing and cloning included, is iterative, so no tree is too deep to
 * release.
 *
 * ## Threads
 *
 * A document and everything in it is used from one thread at a time. Reading
 * does not change anything and may be shared if nobody writes.
 */

#ifndef GHOTI_IO_GMARK_TREE_TREE_DOCUMENT_H
#define GHOTI_IO_GMARK_TREE_TREE_DOCUMENT_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_core.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief A markup document: the owner of its nodes, and the holder of what is
 *   true of the document as a whole.
 */
typedef struct GMARK_Tree_Document GMARK_Tree_Document;

/**
 * @brief A node of a document. Opaque.
 *
 * Document, fragment, doctype, element, text, CDATA section, comment and
 * processing instruction are all this type; gmark_tree_node_kind() says which.
 * An attribute is not a node.
 */
typedef struct GMARK_Tree_Node GMARK_Tree_Node;

/** The namespace of XML itself, bound to the prefix `xml`. */
#define GMARK_TREE_NS_XML "http://www.w3.org/XML/1998/namespace"
/** The namespace of namespace declarations: `xmlns` and `xmlns:*` attributes. */
#define GMARK_TREE_NS_XMLNS "http://www.w3.org/2000/xmlns/"
/** The HTML and XHTML namespace. */
#define GMARK_TREE_NS_HTML "http://www.w3.org/1999/xhtml"
/** The SVG namespace. */
#define GMARK_TREE_NS_SVG "http://www.w3.org/2000/svg"
/** The MathML namespace. */
#define GMARK_TREE_NS_MATHML "http://www.w3.org/1998/Math/MathML"
/** The XLink namespace, which SVG's `href` has used. */
#define GMARK_TREE_NS_XLINK "http://www.w3.org/1999/xlink"

typedef enum {
  GMARK_TREE_ATTRIBUTE_EXPLICIT = 0,
  GMARK_TREE_ATTRIBUTE_DEFAULTED = 1
} GMARK_Tree_Attribute_Origin;

/**
 * @struct GMARK_Tree_Attribute
 * @brief A view of one attribute.
 *
 * Valid until the owning element's attributes are next changed or the element
 * is freed. `value` is always NUL-terminated, in addition to `value_length`
 * saying how long it is, so a value without an embedded NUL is a C string.
 * `origin` reports whether a DTD supplied the attribute or it appeared in the
 * start tag. Programmatically created attributes are explicit by default.
 */
typedef struct {
  const char * ns;     ///< Namespace URI, or NULL for none.
  const char * prefix; ///< Prefix as written, or NULL.
  const char * local;  ///< Local name. Never NULL, never empty.
  const char * value;  ///< The value.
  size_t value_length; ///< Bytes of `value`.
  GMARK_Tree_Attribute_Origin origin; ///< Explicit or supplied by the DTD.
} GMARK_Tree_Attribute;

/* ---- Documents ---------------------------------------------------------- */

/**
 * @brief Create an empty document.
 *
 * The document starts with its root node (kind DOCUMENT) and nothing in it.
 *
 * @param opts Options, or NULL for gmark_tree_options_default().
 * @param out Receives the document. Written only on success.
 * @return GMARK_TREE_OK, GMARK_TREE_E_INVALID if `out` is NULL, or
 *   GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_document_new(
    const GMARK_Tree_Options * opts, GMARK_Tree_Document ** out);

/**
 * @brief Release a document and every node made in it.
 *
 * Detached nodes included. Safe for a document of any depth. NULL is ignored.
 *
 * @param doc The document.
 */
GMARK_API void gmark_tree_document_free(GMARK_Tree_Document * doc);

/**
 * @brief The root node of the document, which has kind DOCUMENT.
 *
 * @param doc The document.
 * @return The root, or NULL if `doc` is NULL.
 */
GMARK_API GMARK_Tree_Node * gmark_tree_document_root(
    const GMARK_Tree_Document * doc);

/**
 * @brief The document's root element, or NULL if it has none.
 *
 * @param doc The document.
 * @return The one element child of the root.
 */
GMARK_API GMARK_Tree_Node * gmark_tree_document_element(
    const GMARK_Tree_Document * doc);

/**
 * @brief The document's doctype, or NULL if it has none.
 *
 * @param doc The document.
 * @return The one doctype child of the root.
 */
GMARK_API GMARK_Tree_Node * gmark_tree_document_doctype(
    const GMARK_Tree_Document * doc);

/**
 * @brief Look up a document-owned XML source descriptor by location source ID.
 *
 * The returned `name` is borrowed from `doc` and remains valid until the
 * document is freed. The output is written only on success. IDs from a
 * different document have no meaning unless that document's descriptors were
 * imported by cloning its nodes.
 */
GMARK_API bool gmark_tree_document_source(
    const GMARK_Tree_Document * doc, uint32_t source_id,
    GMARK_Tree_Source * out);

/**
 * @brief How many nodes the document holds, detached ones and template
 *   contents included.
 *
 * The figure max_nodes is checked against.
 *
 * @param doc The document.
 * @return The count, including the root.
 */
GMARK_API size_t gmark_tree_document_node_count(
    const GMARK_Tree_Document * doc);

/** Whether retained DTD knowledge is incomplete or stale after an edit. */
GMARK_API bool gmark_tree_document_dtd_knowledge_incomplete(
    const GMARK_Tree_Document * doc);

typedef enum {
  GMARK_TREE_DTD_RESOURCE_EXTERNAL_SUBSET = 0,
  GMARK_TREE_DTD_RESOURCE_PARAMETER_ENTITY,
  GMARK_TREE_DTD_RESOURCE_GENERAL_ENTITY
} GMARK_Tree_DTD_Resource_Kind;

typedef struct {
  GMARK_Tree_DTD_Resource_Kind kind;
  const char * name;      ///< Entity name, or NULL for the external subset.
  const char * system_id; ///< Identifier requested from the resolver.
  GMARK_Tree_Location location; ///< Request location in the document/source.
} GMARK_Tree_DTD_Unread_Resource;

/** Count external resources declined or unavailable during DTD processing. */
GMARK_API size_t gmark_tree_document_dtd_unread_resource_count(
    const GMARK_Tree_Document * doc);
/** Read one unavailable resource record; strings are borrowed from the doc. */
GMARK_API bool gmark_tree_document_dtd_unread_resource(
    const GMARK_Tree_Document * doc, size_t index,
    GMARK_Tree_DTD_Unread_Resource * out);

/**
 * @brief Whether the document was made by the XML parser (an XHTML document read as XML is one: its names are case-sensitive, which a query must know).
 *
 * False for an HTML parse and for a document built by hand.
 */
GMARK_API bool gmark_tree_document_parsed_as_xml(const GMARK_Tree_Document * doc);

/** @brief The document mode; NO_QUIRKS unless something set it. */
GMARK_API GMARK_Tree_Mode gmark_tree_document_mode(
    const GMARK_Tree_Document * doc);

/** @brief Set the document mode. Ignored if `doc` is NULL. */
GMARK_API void gmark_tree_document_set_mode(
    GMARK_Tree_Document * doc, GMARK_Tree_Mode mode);

/**
 * @brief The document's generation: a counter that advances on **every** change of the document.
 *
 * A node linked into, or unlinked from, a parent (an insertion, a removal, a replacement, a fragment's children moving), an element's attribute set or removed, a node's data
 * replaced, a `<template>`'s content created, a doctype's internal subset edited and a change of the document mode each advance it by at least one. A change of a node's
 * recorded location does not. Two reads that return the same value saw the same tree, so a consumer that derives something from the tree (a style sheet from a `<style>`
 * element's text) can skip its walk when the value is the one it saw last. The value is not a count of anything: only equality and "greater" mean something. It is 0 for NULL.
 *
 * Like every read of a document, this is not synchronized with a writer.
 */
GMARK_API uint64_t gmark_tree_document_generation(const GMARK_Tree_Document * doc);

/**
 * @brief When a node's data was last set: a per-node stamp, so that a consumer can tell that **this** text changed without walking the document.
 *
 * It is the stamp the node got when it was made, and then the one each time its data was set: gmark_tree_node_set_data() (the same data again included, as for the document's
 * generation), and the parsers appending characters to a text node while they build. A node made later always has a larger stamp than any node made earlier **in the same
 * document**, and a change gives the node a stamp larger than every stamp the document had issued, so equal stamps of one node mean the data was not set in between, and the stamp
 * of a node that took the address of a freed one is never the freed node's. The stamps of one document are comparable with each other; those of two documents are not, and the
 * clone of a node into another document is a new node there and has the stamp the document gave it, however far along the source's was.
 *
 * Only a change of the data moves it. Linking the node somewhere else (moving it to another parent), unlinking it, an attribute, a recorded location and a change of another
 * node do not. A node of a kind with no data (an element, a doctype, a fragment, the document) keeps the stamp it was made with: a doctype's internal subset is not data.
 * Whenever a stamp moves, gmark_tree_document_generation() moves too, so a consumer that finds the generation as it left it need not read any stamp. Only equality and "greater" mean something;
 * the value is not a count of anything. It is 0 for NULL. It is O(1), and like every read of a document it is not synchronized with a writer.
 */
GMARK_API uint64_t gmark_tree_node_data_generation(const GMARK_Tree_Node * node);

/**
 * @brief When a node's list of children last changed: a per-node stamp, so that a consumer can tell that **this** node's children changed without walking the document.
 *
 * It is the stamp the node got when it was made, and then the one each time a child was linked into its list or unlinked from it: gmark_tree_insert_before() and
 * gmark_tree_append_child() (for the new parent, and for the old one when the node comes from another parent; a fragment's children moving in change the fragment's list too,
 * which they empty), gmark_tree_remove(), gmark_tree_replace() (for the parent, and for the old parent of the node that replaces it), and the parsers' own moves while they build. Whatever a caller builds on these (normalize,
 * replacing all the children, setting the text content or the inner HTML, splitting a text node) is a sequence of those calls and moves the stamp of each parent it touches. A node that is
 * moved to another parent changes the lists of the two parents and keeps **its own** stamps; a node a call does not name and does not change keeps its stamp, so a change deep in the tree moves
 * the stamp of the one parent it happened in and not of its ancestors, its siblings or any other node. A move within the same parent (a node inserted before itself, a node moved to the
 * end of its own parent) counts as a change, as for the document's generation. The content of a `<template>` is a fragment of its own: a change of it moves the fragment's stamp, not the element's,
 * because the content is not one of the element's children. Attaching a shadow root (gmark_tree_element_attach_shadow(), the parsers' declarative roots included)
 * moves the host's stamp: the host's child list is unchanged, but the children it shows in the flat tree (GMARK_Tree_Flat) are the root's from then on. A later change inside the root
 * moves the stamp of the node it happens in, the root's own for its child list, and not the host's. Setting, removing or replacing an attribute, a document mode and a doctype's internal subset move no stamp, and neither does a refused call.
 * Ordering and comparing across documents are as for gmark_tree_node_data_generation(). It is 0 for NULL, and O(1).
 */
GMARK_API uint64_t gmark_tree_node_children_generation(const GMARK_Tree_Node * node);

/**
 * @brief Record the document's encoding and how it was decided.
 *
 * @param doc The document.
 * @param label The encoding's name as written, e.g. "utf-8", or NULL to clear
 *   it. Copied.
 * @param source How the label was reached.
 * @return GMARK_TREE_OK, GMARK_TREE_E_INVALID, GMARK_TREE_E_ENCODING if
 *   the label is not UTF-8, or GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_document_set_encoding(
    GMARK_Tree_Document * doc, const char * label,
    GMARK_Tree_Encoding_Source source);

/**
 * @brief The recorded encoding label, or NULL if none was recorded.
 *
 * @param doc The document.
 * @param source Receives how it was decided. May be NULL.
 * @return The label, valid until it is next set or the document is freed.
 */
GMARK_API const char * gmark_tree_document_encoding(
    const GMARK_Tree_Document * doc, GMARK_Tree_Encoding_Source * source);

/**
 * @brief Record the XML declaration's `version` and `standalone`.
 *
 * @param doc The document.
 * @param version The version string, e.g. "1.0", or NULL for no declaration.
 *   Copied.
 * @param standalone The pseudo-attribute.
 * @return GMARK_TREE_OK, GMARK_TREE_E_INVALID, GMARK_TREE_E_ENCODING or
 *   GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_document_set_xml_declaration(
    GMARK_Tree_Document * doc, const char * version,
    GMARK_Tree_Standalone standalone);

/**
 * @brief The recorded XML version, or NULL if there is no declaration.
 *
 * @param doc The document.
 * @param standalone Receives the pseudo-attribute. May be NULL.
 * @return The version string.
 */
GMARK_API const char * gmark_tree_document_xml_version(
    const GMARK_Tree_Document * doc, GMARK_Tree_Standalone * standalone);

/* ---- Making nodes ------------------------------------------------------- */

/**
 * @brief Create an element. It is detached.
 *
 * @param doc The document that will own it.
 * @param ns Namespace URI, or NULL for none.
 * @param prefix Prefix, or NULL.
 * @param local Local name. Not NULL, not empty.
 * @param out Receives the element. Written only on success.
 * @return GMARK_TREE_OK, GMARK_TREE_E_INVALID, GMARK_TREE_E_NAME,
 *   GMARK_TREE_E_ENCODING, GMARK_TREE_E_LIMIT or GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_create_element(
    GMARK_Tree_Document * doc, const char * ns, const char * prefix,
    const char * local, GMARK_Tree_Node ** out);

/**
 * @brief Create a text node. It is detached.
 *
 * @param doc The document that will own it.
 * @param data The characters, UTF-8; need not be terminated. A NUL is allowed.
 * @param length Bytes of `data`.
 * @param out Receives the node. Written only on success.
 * @return GMARK_TREE_OK, GMARK_TREE_E_INVALID, GMARK_TREE_E_ENCODING,
 *   GMARK_TREE_E_LIMIT or GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_create_text(
    GMARK_Tree_Document * doc, const char * data, size_t length,
    GMARK_Tree_Node ** out);

/** @brief Create a CDATA section. As gmark_tree_create_text(). */
GMARK_API GMARK_Tree_Status gmark_tree_create_cdata(
    GMARK_Tree_Document * doc, const char * data, size_t length,
    GMARK_Tree_Node ** out);

/** @brief Create a comment. As gmark_tree_create_text(). */
GMARK_API GMARK_Tree_Status gmark_tree_create_comment(
    GMARK_Tree_Document * doc, const char * data, size_t length,
    GMARK_Tree_Node ** out);

/**
 * @brief Create a processing instruction. It is detached.
 *
 * @param doc The document that will own it.
 * @param target The target name. Not NULL, not empty.
 * @param data The data, UTF-8; need not be terminated.
 * @param length Bytes of `data`.
 * @param out Receives the node. Written only on success.
 * @return As gmark_tree_create_element().
 */
GMARK_API GMARK_Tree_Status gmark_tree_create_processing_instruction(
    GMARK_Tree_Document * doc, const char * target, const char * data,
    size_t length, GMARK_Tree_Node ** out);

/** Create an unresolved entity-reference placeholder, used by XML parsers
 * when the caller explicitly elects to skip an unavailable external entity. */
GMARK_API GMARK_Tree_Status gmark_tree_create_entity_reference(
    GMARK_Tree_Document * doc, const char * name, size_t length,
    GMARK_Tree_Node ** out);
/** The unresolved entity's lexical name, or NULL for another node kind. */
GMARK_API const char * gmark_tree_entity_reference_name(
    const GMARK_Tree_Node * node);

/**
 * @brief Create a doctype. It is detached.
 *
 * The public and system identifiers are NULL when absent, and an empty string
 * is not the same thing: HTML tells `<!DOCTYPE html>` from
 * `<!DOCTYPE html PUBLIC "">`.
 *
 * @param doc The document that will own it.
 * @param name The name, which HTML allows to be empty. Not NULL.
 * @param public_id The public identifier, or NULL.
 * @param system_id The system identifier, or NULL.
 * @param out Receives the node. Written only on success.
 * @return As gmark_tree_create_element(), except that an empty name is
 *   accepted.
 */
GMARK_API GMARK_Tree_Status gmark_tree_create_doctype(
    GMARK_Tree_Document * doc, const char * name, const char * public_id,
    const char * system_id, GMARK_Tree_Node ** out);

/**
 * @brief Create an empty document fragment. It is detached.
 *
 * @param doc The document that will own it.
 * @param out Receives the fragment. Written only on success.
 * @return GMARK_TREE_OK, GMARK_TREE_E_INVALID, GMARK_TREE_E_LIMIT or
 *   GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_create_fragment(
    GMARK_Tree_Document * doc, GMARK_Tree_Node ** out);

/* ---- Reading a node ----------------------------------------------------- */

/** @brief The kind of a node; GMARK_TREE_KIND_NONE for NULL. */
GMARK_API GMARK_Tree_Kind gmark_tree_node_kind(const GMARK_Tree_Node * node);

/** @brief The document that owns a node, or NULL for NULL. */
GMARK_API GMARK_Tree_Document * gmark_tree_node_document(
    const GMARK_Tree_Node * node);

/**
 * @brief The parent of a node, or NULL for a detached node, a document, and a
 *   template's content.
 */
GMARK_API GMARK_Tree_Node * gmark_tree_node_parent(
    const GMARK_Tree_Node * node);

/** @brief The first child, or NULL. */
GMARK_API GMARK_Tree_Node * gmark_tree_node_first_child(
    const GMARK_Tree_Node * node);

/** @brief The last child, or NULL. */
GMARK_API GMARK_Tree_Node * gmark_tree_node_last_child(
    const GMARK_Tree_Node * node);

/** @brief The sibling before this node, or NULL. */
GMARK_API GMARK_Tree_Node * gmark_tree_node_previous_sibling(
    const GMARK_Tree_Node * node);

/** @brief The sibling after this node, or NULL. */
GMARK_API GMARK_Tree_Node * gmark_tree_node_next_sibling(
    const GMARK_Tree_Node * node);

/**
 * @brief How many children a node has. O(children).
 *
 * @param node The node.
 * @return The count; 0 for NULL and for a kind that has none.
 */
GMARK_API size_t gmark_tree_node_child_count(const GMARK_Tree_Node * node);

/**
 * @brief The next node in document order, without recursion.
 *
 * With `skip_children` false this is the next node of a pre-order walk of the
 * subtree rooted at `root`: the first child if there is one, else the next
 * sibling, else the next sibling of the nearest ancestor that has one. With
 * `skip_children` true the node's own children are passed over, which is what
 * a walk that has decided not to look inside wants.
 *
 * Template contents are not visited: they are not children.
 *
 * @param root Where the walk is confined to. The walk ends, returning NULL,
 *   rather than leave this subtree.
 * @param node The current node, `root` itself to start.
 * @param skip_children Do not descend into `node`.
 * @return The next node, or NULL at the end.
 */
GMARK_API GMARK_Tree_Node * gmark_tree_node_next_in_order(
    const GMARK_Tree_Node * root, const GMARK_Tree_Node * node,
    bool skip_children);

/**
 * @brief The characters of a text node, CDATA section or comment, or the data
 *   of a processing instruction.
 *
 * Always NUL-terminated in addition to `*length`.
 *
 * @param node The node.
 * @param length Receives the byte count. May be NULL.
 * @return The data, or NULL for any other kind of node.
 */
GMARK_API const char * gmark_tree_node_data(
    const GMARK_Tree_Node * node, size_t * length);

/**
 * @brief Replace the data of a text node, CDATA section, comment or processing
 *   instruction.
 *
 * @param node The node.
 * @param data The new data; need not be terminated.
 * @param length Bytes of `data`.
 * @return GMARK_TREE_OK; GMARK_TREE_E_INVALID for another kind of node;
 *   GMARK_TREE_E_ENCODING; GMARK_TREE_E_OOM, in which case the old data is
 *   still there.
 */
GMARK_API GMARK_Tree_Status gmark_tree_node_set_data(
    GMARK_Tree_Node * node, const char * data, size_t length);

/**
 * @brief The concatenated text of a node and everything inside it.
 *
 * Text nodes and CDATA sections only; comments and processing instructions
 * contribute nothing. This is what `textContent` is.
 *
 * @param node The node.
 * @param allocator The allocator for the result, or NULL for the document's.
 * @param out Receives a NUL-terminated string to release with
 *   gmark_tree_string_free(). Written only on success.
 * @param length Receives its length. May be NULL.
 * @return GMARK_TREE_OK, GMARK_TREE_E_INVALID or GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_node_text_content(
    const GMARK_Tree_Node * node, const GMARK_Allocator * allocator,
    char ** out, size_t * length);

/**
 * @brief Release a string this API returned.
 *
 * @param allocator The allocator it was made with, or NULL for the default.
 * @param string The string. NULL is ignored.
 */
GMARK_API void gmark_tree_string_free(
    const GMARK_Allocator * allocator, char * string);

/** @brief An element's namespace URI, or NULL. */
GMARK_API const char * gmark_tree_element_namespace(
    const GMARK_Tree_Node * element);

/** @brief An element's prefix, or NULL. */
GMARK_API const char * gmark_tree_element_prefix(
    const GMARK_Tree_Node * element);

/** @brief An element's local name; NULL if the node is not an element. */
GMARK_API const char * gmark_tree_element_local_name(
    const GMARK_Tree_Node * element);

/**
 * @brief Is this element called this?
 *
 * Namespace and local name, which is what makes two names the same; the
 * prefix is ignored.
 *
 * @param element The node.
 * @param ns A namespace URI, or NULL for none.
 * @param local A local name.
 * @return true if `element` is an element with exactly that name.
 */
GMARK_API bool gmark_tree_element_is(const GMARK_Tree_Node * element,
    const char * ns, const char * local);

/** @brief A processing instruction's target; NULL for any other kind. */
GMARK_API const char * gmark_tree_pi_target(const GMARK_Tree_Node * node);

/** @brief A doctype's name; NULL for any other kind. */
GMARK_API const char * gmark_tree_doctype_name(const GMARK_Tree_Node * node);

/** @brief A doctype's public identifier; NULL if absent or not a doctype. */
GMARK_API const char * gmark_tree_doctype_public_id(
    const GMARK_Tree_Node * node);

/** @brief A doctype's system identifier; NULL if absent or not a doctype. */
GMARK_API const char * gmark_tree_doctype_system_id(
    const GMARK_Tree_Node * node);

/** The retained source kind of one internal-subset item. */
typedef enum {
  GMARK_TREE_DTD_ELEMENT,
  GMARK_TREE_DTD_ATTLIST,
  GMARK_TREE_DTD_ENTITY,
  GMARK_TREE_DTD_NOTATION,
  GMARK_TREE_DTD_COMMENT,
  GMARK_TREE_DTD_PROCESSING_INSTRUCTION,
  GMARK_TREE_DTD_PARAMETER_REFERENCE
} GMARK_Tree_DTD_Syntax_Kind;

/**
 * One retained DTD construct. Raw internal and external syntax entries have a
 * NULL `parameter_entity`. Generated entries identify the PE that supplied
 * the declaration text.
 */
typedef struct {
  GMARK_Tree_DTD_Syntax_Kind kind;
  const char * source; ///< Decoded UTF-8 construct; valid while the doctype lives.
  size_t source_length;
  GMARK_Tree_Location location;
  /** NULL for raw syntax; the PE name that generated this declaration otherwise. */
  const char * parameter_entity;
} GMARK_Tree_DTD_Syntax;

/** Number of retained internal-subset constructs (zero for non-doctypes). */
GMARK_API size_t gmark_tree_doctype_syntax_count(
    const GMARK_Tree_Node * node);

/** Read a retained construct in declaration order. False for an invalid index;
 * `out` is unchanged when false is returned. */
GMARK_API bool gmark_tree_doctype_syntax(
    const GMARK_Tree_Node * node, size_t index,
    GMARK_Tree_DTD_Syntax * out);

/** Finite work ceiling for checked internal DTD edits. Zero selects 1 MiB. */
typedef struct {
  size_t max_work;
} GMARK_Tree_DTD_Edit_Options;

/** Return the finite default DTD edit limits. */
GMARK_API GMARK_Tree_DTD_Edit_Options
gmark_tree_dtd_edit_options_default(void);

/**
 * Insert or replace one checked internal-subset construct. `source` is the
 * complete XML spelling (for example `<!ELEMENT item EMPTY>`). The kind
 * selects the grammar production, and the shared XML DTD parser verifies both
 * that construct and the resulting complete internal subset before it is
 * published. External syntax remains read-only. Every failure leaves the
 * doctype unchanged.
 */
GMARK_API GMARK_Tree_Status gmark_tree_doctype_insert_syntax(
    GMARK_Tree_Node * doctype, size_t index,
    GMARK_Tree_DTD_Syntax_Kind kind, const char * source, size_t length,
    const GMARK_Tree_DTD_Edit_Options * options);
GMARK_API GMARK_Tree_Status gmark_tree_doctype_replace_syntax(
    GMARK_Tree_Node * doctype, size_t index,
    GMARK_Tree_DTD_Syntax_Kind kind, const char * source, size_t length,
    const GMARK_Tree_DTD_Edit_Options * options);
/** Move an item to `to_index` in the final list. */
GMARK_API GMARK_Tree_Status gmark_tree_doctype_move_syntax(
    GMARK_Tree_Node * doctype, size_t from_index, size_t to_index,
    const GMARK_Tree_DTD_Edit_Options * options);
/** Remove one internal-subset item. */
GMARK_API GMARK_Tree_Status gmark_tree_doctype_remove_syntax(
    GMARK_Tree_Node * doctype, size_t index,
    const GMARK_Tree_DTD_Edit_Options * options);

/**
 * Number of constructs in the caller-resolved external subset retained as a
 * read-only snapshot when a DOM tree is built. Event-only parsing has no
 * doctype node and therefore retains no snapshot. The snapshot has independent ownership from the
 * editable internal subset. It contains declarations, comments and processing
 * instructions in source order, including constructs in INCLUDE sections.
 * The text declaration and conditional-section delimiters are parser controls
 * and are not snapshot
 * entries; ignored-section contents are not retained. `source` contains the
 * complete construct after source decoding, with its original line-end code
 * points retained; it may differ from the resolver bytes when transcoding was
 * needed. Each construct's location identifies its start in the physical external source: source_id is
 * that source, offset is its decoded UTF-8 byte coordinate (a UTF-8 BOM counts;
 * a BOM consumed while transcoding does not), and line/column are relative to
 * that source.
 */
GMARK_API size_t gmark_tree_doctype_external_syntax_count(
    const GMARK_Tree_Node * node);

/**
 * Read one retained external-subset construct in declaration order. The
 * returned source is borrowed from the doctype and remains valid while it
 * lives. Its location identifies the construct start in the physical external
 * source, including that source's ID, decoded offset, line and column.
 * False for an invalid index or NULL output; `out` is unchanged then.
 */
GMARK_API bool gmark_tree_doctype_external_syntax(
    const GMARK_Tree_Node * node, size_t index, GMARK_Tree_DTD_Syntax * out);

/**
 * @brief Get the number of constructs parsed from parameter-entity text.
 * @param node A doctype node; may be NULL or another node kind.
 * @return The generated construct count, or zero for other nodes.
 */
GMARK_API size_t gmark_tree_doctype_generated_syntax_count(
    const GMARK_Tree_Node * node);
/**
 * @brief Read a construct parsed from parameter-entity replacement text.
 * @param node A doctype node.
 * @param index Zero-based generated construct index.
 * @param out Receives the construct kind, source, location, and PE name.
 * @return True when `index` is in range; false otherwise. `out` is unchanged
 *   on failure.
 *
 * The returned `source` and `parameter_entity` strings are borrowed from the
 * doctype and remain valid while it lives. `parameter_entity` is the lexical
 * name of the PE frame that supplied the construct text. The returned kind is
 * one of GMARK_TREE_DTD_ELEMENT, GMARK_TREE_DTD_ATTLIST,
 * GMARK_TREE_DTD_ENTITY, GMARK_TREE_DTD_NOTATION,
 * GMARK_TREE_DTD_COMMENT, GMARK_TREE_DTD_PROCESSING_INSTRUCTION, or
 * GMARK_TREE_DTD_PARAMETER_REFERENCE. Thus entries can be declarations,
 * comments, processing instructions, or retained parameter-entity reference
 * constructs.
 */
GMARK_API bool gmark_tree_doctype_generated_syntax(
    const GMARK_Tree_Node * node, size_t index, GMARK_Tree_DTD_Syntax * out);

/**
 * @brief Where in the source a node came from.
 *
 * @param node The node.
 * @param out Receives the location. May be NULL to only ask.
 * @return true if the node has one; false for a node built by hand.
 */
GMARK_API bool gmark_tree_node_location(
    const GMARK_Tree_Node * node, GMARK_Tree_Location * out);

/**
 * @brief Number of physical-source runs retained for a text node.
 *
 * XML parsing with DTD processing can produce one text node from adjacent
 * physical sources; each run is represented by a span. Other node kinds and
 * nodes without recorded provenance report zero.
 */
GMARK_API size_t gmark_tree_text_span_count(const GMARK_Tree_Node * node);
/**
 * @brief Read one text provenance span.
 *
 * The span is copied to `out`; it remains meaningful while the node's owning
 * document is alive. Returns false for a non-text node, a NULL output, or an
 * out-of-range index.
 */
GMARK_API bool gmark_tree_text_span_at(const GMARK_Tree_Node * node,
    size_t index, GMARK_Tree_Text_Span * out);

/**
 * @brief Record where a node came from.
 *
 * Parsers call this; so may anything that builds a tree from a source.
 *
 * @param node The node.
 * @param location The location, or NULL to clear it.
 */
GMARK_API void gmark_tree_node_set_location(
    GMARK_Tree_Node * node, const GMARK_Tree_Location * location);

/* ---- Attributes --------------------------------------------------------- */

/**
 * @brief How many attributes an element has.
 *
 * @param element The element.
 * @return The count; 0 for NULL and for a node that is not an element.
 */
GMARK_API size_t gmark_tree_element_attribute_count(
    const GMARK_Tree_Node * element);

/**
 * @brief Read the attribute at an index.
 *
 * Attributes keep the order they were added in; replacing one's value does not
 * move it.
 *
 * @param element The element.
 * @param index From 0 to the count minus 1.
 * @param out Receives the view. Written only on success.
 * @return GMARK_TREE_OK or GMARK_TREE_E_INVALID.
 */
GMARK_API GMARK_Tree_Status gmark_tree_element_attribute_at(
    const GMARK_Tree_Node * element, size_t index,
    GMARK_Tree_Attribute * out);

/**
 * @brief Find an attribute by name.
 *
 * @param element The element.
 * @param ns The attribute's namespace URI, or NULL for none.
 * @param local The local name.
 * @param out Receives the view. May be NULL to only ask.
 * @return true if there is such an attribute.
 */
GMARK_API bool gmark_tree_element_get_attribute(
    const GMARK_Tree_Node * element, const char * ns, const char * local,
    GMARK_Tree_Attribute * out);

/**
 * @brief Add an attribute, or replace the value of the one with this name.
 *
 * Names are compared by namespace and local name. Replacing keeps the
 * attribute's place in the order and takes the new prefix.
 *
 * @param element The element.
 * @param ns The namespace URI, or NULL for none.
 * @param prefix The prefix, or NULL.
 * @param local The local name. Not NULL, not empty.
 * @param value The value; need not be terminated.
 * @param value_length Bytes of `value`.
 * @return GMARK_TREE_OK; GMARK_TREE_E_INVALID; GMARK_TREE_E_NAME;
 *   GMARK_TREE_E_ENCODING; GMARK_TREE_E_LIMIT if the element is full;
 *   GMARK_TREE_E_OOM. On failure the element is unchanged.
 */
GMARK_API GMARK_Tree_Status gmark_tree_element_set_attribute(
    GMARK_Tree_Node * element, const char * ns, const char * prefix,
    const char * local, const char * value, size_t value_length);

/**
 * @brief Remove an attribute.
 *
 * @param element The element.
 * @param ns The namespace URI, or NULL for none.
 * @param local The local name.
 * @return true if there was one to remove.
 */
GMARK_API bool gmark_tree_element_remove_attribute(
    GMARK_Tree_Node * element, const char * ns, const char * local);

/**
 * @brief Record where an attribute came from.
 *
 * @param element The element.
 * @param index The attribute's index.
 * @param location The location, or NULL to clear it.
 * @return GMARK_TREE_OK or GMARK_TREE_E_INVALID.
 */
GMARK_API GMARK_Tree_Status gmark_tree_element_set_attribute_location(
    GMARK_Tree_Node * element, size_t index,
    const GMARK_Tree_Location * location);

/** Set whether a parsed attribute was explicit or supplied by a DTD. */
GMARK_API GMARK_Tree_Status gmark_tree_element_set_attribute_origin(
    GMARK_Tree_Node * element, size_t index,
    GMARK_Tree_Attribute_Origin origin);

/**
 * @brief Where an attribute came from.
 *
 * @param element The element.
 * @param index The attribute's index.
 * @param out Receives the location. May be NULL to only ask.
 * @return true if it has one.
 */
GMARK_API bool gmark_tree_element_attribute_location(
    const GMARK_Tree_Node * element, size_t index,
    GMARK_Tree_Location * out);

/* ---- Template contents -------------------------------------------------- */

/**
 * @brief A template element's content, or NULL if it has none.
 *
 * HTML's `<template>` keeps what is inside it in a fragment that is not its
 * child, so that a walk of the page does not see it. The fragment belongs to
 * the element and is released with it. It has no parent, and cannot be
 * inserted or freed on its own.
 *
 * @param element The element.
 * @return The fragment, or NULL.
 */
GMARK_API GMARK_Tree_Node * gmark_tree_element_template_content(
    const GMARK_Tree_Node * element);

/**
 * @brief Give an element a content fragment if it lacks one.
 *
 * @param element The element.
 * @param out Receives the fragment, new or existing. May be NULL.
 * @return GMARK_TREE_OK, GMARK_TREE_E_INVALID, GMARK_TREE_E_LIMIT or
 *   GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_element_ensure_template_content(
    GMARK_Tree_Node * element, GMARK_Tree_Node ** out);

/* ---- Shadow trees ------------------------------------------------------- */

/** @brief A shadow root's mode (DOM, "ShadowRootMode"). */
typedef enum {
  GMARK_TREE_SHADOW_OPEN = 0, ///< `open`: a script binding hands the root out.
  GMARK_TREE_SHADOW_CLOSED    ///< `closed`: it does not.
} GMARK_Tree_Shadow_Mode;

/** @brief What a shadow root is made with (DOM, `ShadowRootInit`). A zeroed struct is an open root with everything off. */
typedef struct {
  GMARK_Tree_Shadow_Mode mode; ///< Open or closed.
  bool delegates_focus;        ///< `delegatesFocus`.
  bool clonable;               ///< `clonable`: gmark_tree_clone() copies the root with its host only if set.
  bool serializable;           ///< `serializable`, kept for `getHTML()`.
  bool declarative;            ///< Made by the HTML parser from `<template shadowrootmode>`.
} GMARK_Tree_Shadow_Options;

/**
 * @brief Attach a shadow root to an element (DOM, `attachShadow`).
 *
 * The root is a fragment the element owns and is released with. It has no parent in the public walks
 * (gmark_tree_node_parent() is NULL, gmark_tree_node_next_in_order() does not enter it, and the
 * serializers leave it out, as `innerHTML` does); gmark_tree_shadow_root_host() says whose it is. It
 * takes children like any fragment and cannot be inserted, removed or freed on its own.
 *
 * Only an HTML element named `article`, `aside`, `blockquote`, `body`, `div`, `footer`, `h1` to `h6`,
 * `header`, `main`, `nav`, `p`, `section`, `span`, or with a valid custom element name may be a host.
 *
 * @param element The host.
 * @param options NULL for the defaults.
 * @param out Receives the shadow root. May be NULL.
 * @return GMARK_TREE_OK; GMARK_TREE_E_INVALID (not an element, or a mode that is none);
 *   GMARK_TREE_E_STATE (the element may not be a host, or is one already); GMARK_TREE_E_LIMIT;
 *   GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_element_attach_shadow(GMARK_Tree_Node * element,
    const GMARK_Tree_Shadow_Options * options, GMARK_Tree_Node ** out);

/** @brief The element's shadow root, open or closed, or NULL. */
GMARK_API GMARK_Tree_Node * gmark_tree_element_shadow_root(const GMARK_Tree_Node * element);

/** @brief The host of a shadow root; NULL for a node that is no shadow root. */
GMARK_API GMARK_Tree_Node * gmark_tree_shadow_root_host(const GMARK_Tree_Node * root);

/** @brief What a shadow root was made with. @return false for a node that is no shadow root. */
GMARK_API bool gmark_tree_shadow_root_options(const GMARK_Tree_Node * root, GMARK_Tree_Shadow_Options * out);

/** @brief The shadow root of the tree `node` is in (`node` itself if it is one), or NULL when its tree is not a shadow tree. */
GMARK_API GMARK_Tree_Node * gmark_tree_node_containing_shadow_root(const GMARK_Tree_Node * node);

/**
 * @brief Slot assignment and the flat tree of a document with shadow trees (DOM, "slots and slottables";
 * CSS Scoping, "the flat tree").
 *
 * The caller's object over one document, which must outlive it. It remembers each host's assignment and
 * forgets all of them when the document's generation moves, so it is right after any change; where there
 * is no memory to remember, it searches again, with the same answers. It is single threaded.
 *
 * Slots are assigned by name ("named" assignment); manual assignment is not supported.
 */
typedef struct GMARK_Tree_Flat GMARK_Tree_Flat;

/** @brief Make one. @return GMARK_TREE_OK, GMARK_TREE_E_INVALID or GMARK_TREE_E_OOM. */
GMARK_API GMARK_Tree_Status gmark_tree_flat_new(const GMARK_Tree_Document * doc, GMARK_Tree_Flat ** out);
/** @brief Free it; NULL is ignored. */
GMARK_API void gmark_tree_flat_free(GMARK_Tree_Flat * flat);
/** @brief The slot an element or text node is assigned to (`assignedSlot`, without the closed-mode rule), or NULL. */
GMARK_API GMARK_Tree_Node * gmark_tree_flat_assigned_slot(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node);
/** @brief The first node assigned to a slot (`assignedNodes()`, not flattened), or NULL. */
GMARK_API GMARK_Tree_Node * gmark_tree_flat_first_assigned(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * slot);
/** @brief The next node assigned to the slot `node` is assigned to, or NULL. */
GMARK_API GMARK_Tree_Node * gmark_tree_flat_next_assigned(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node);
/**
 * @brief The parent in the flat tree: the assigned slot of a host's child, the host of a shadow root's
 * child, else the parent element. NULL for the document element and for a node the flat tree does not
 * hold (a host's child no slot takes; the fallback content of a slot that has assigned nodes).
 */
GMARK_API GMARK_Tree_Node * gmark_tree_flat_parent(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node);
/**
 * @brief The first child in the flat tree, of any kind: of a host, its shadow root's; of a slot with
 * assigned nodes, the first of them; else the node's own.
 */
GMARK_API GMARK_Tree_Node * gmark_tree_flat_first_child(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node);
/** @brief The next sibling in the flat tree; NULL also for a node the flat tree does not hold. */
GMARK_API GMARK_Tree_Node * gmark_tree_flat_next_sibling(GMARK_Tree_Flat * flat, const GMARK_Tree_Node * node);

/* ---- Changing the tree -------------------------------------------------- */

/**
 * @brief Insert a node before another, or at the end.
 *
 * Inserting a node that is already in the tree moves it. Inserting a fragment
 * moves its children, in order, and leaves the fragment empty. The rules are
 * the DOM's: a document may hold one element and one doctype, the doctype
 * before the element, and no text; elements and fragments hold elements, text,
 * CDATA sections, comments and processing instructions; nothing else holds
 * anything; and a node cannot be put inside itself.
 *
 * All of it is checked before anything moves, so a failed insertion leaves the
 * tree as it was. When more than one thing is wrong the status is the first of
 * these that applies, in this order: a NULL argument (GMARK_TREE_E_INVALID); a
 * node from another document (GMARK_TREE_E_WRONG_DOCUMENT); a `child` that is
 * a document or a template's content (GMARK_TREE_E_INVALID); a `parent` that
 * cannot hold children (GMARK_TREE_E_HIERARCHY); a `reference` that is not a
 * child of `parent` (GMARK_TREE_E_INVALID); a cycle, or a kind that may not go
 * there (GMARK_TREE_E_HIERARCHY); the document's own rules about one element
 * and one doctype (GMARK_TREE_E_HIERARCHY); and last the depth limit
 * (GMARK_TREE_E_LIMIT). The order matters to a caller that acts differently
 * on a refused request than on a request that was never valid.
 *
 * Inserting a node before itself leaves it where it is, when it is a child of
 * `parent`; when it is not, the reference is invalid like any other.
 *
 * @param parent The new parent.
 * @param child The node to insert.
 * @param reference A child of `parent` to insert before, or NULL for the end.
 * @return GMARK_TREE_OK; GMARK_TREE_E_INVALID for a NULL, a `reference`
 *   that is not a child of `parent`, or a `child` that is a document;
 *   GMARK_TREE_E_WRONG_DOCUMENT; GMARK_TREE_E_HIERARCHY;
 *   GMARK_TREE_E_LIMIT.
 */
GMARK_API GMARK_Tree_Status gmark_tree_insert_before(
    GMARK_Tree_Node * parent, GMARK_Tree_Node * child,
    GMARK_Tree_Node * reference);

/**
 * @brief Insert a node as the last child.
 *
 * As gmark_tree_insert_before() with a NULL reference.
 */
GMARK_API GMARK_Tree_Status gmark_tree_append_child(
    GMARK_Tree_Node * parent, GMARK_Tree_Node * child);

/**
 * @brief Take a node out of the tree.
 *
 * The node and everything under it stay valid and stay the document's, as a
 * detached subtree. Removing a node that is already detached does nothing.
 *
 * @param node The node. Not a document, and not a template's content.
 * @return GMARK_TREE_OK, or GMARK_TREE_E_INVALID.
 */
GMARK_API GMARK_Tree_Status gmark_tree_remove(GMARK_Tree_Node * node);

/**
 * @brief Put one node where another is, and detach the other.
 *
 * Equivalent to insert-then-remove, but checked as one step: the rules are
 * applied to the tree as it would be after the replacement, so replacing a
 * document's only element with another element succeeds.
 *
 * @param old_child A child of some parent.
 * @param new_child The node to put there; a fragment's children are spliced in.
 * @return As gmark_tree_insert_before().
 */
GMARK_API GMARK_Tree_Status gmark_tree_replace(
    GMARK_Tree_Node * old_child, GMARK_Tree_Node * new_child);

/**
 * @brief Release a detached node and everything under it.
 *
 * @param node A node with no parent.
 * @return GMARK_TREE_OK; GMARK_TREE_E_STATE if the node is still in the
 *   tree, or is a document or a template's content; GMARK_TREE_E_INVALID for
 *   NULL.
 */
GMARK_API GMARK_Tree_Status gmark_tree_node_free(GMARK_Tree_Node * node);

/**
 * @brief Copy a node, into any document.
 *
 * The copy is detached, in `doc`. This is how a node crosses documents:
 * clone it into the target and free the original. Namespaces and prefixes are
 * copied as written; nothing is added or repaired. A document cannot be cloned
 * (use a fragment's children), and a template's content is cloned with it.
 * Doctypes copy retained declarations, the external snapshot, unresolved
 * resource records and source provenance. Their destination document inherits
 * the doctype's incomplete-knowledge state. Entity-reference nodes preserve
 * their unresolved spelling and provenance.
 *
 * The copy is not checked against `doc`'s max_depth: it is a detached tree, and
 * the limit is applied, subtree height included, when it is inserted. The node
 * and attribute limits are applied as it is built.
 *
 * @param doc The document the copy will belong to.
 * @param node The node to copy.
 * @param deep Copy the children too.
 * @param out Receives the copy. Written only on success, and on failure
 *   nothing is left behind in `doc`.
 * @return GMARK_TREE_OK, GMARK_TREE_E_INVALID, GMARK_TREE_E_LIMIT or
 *   GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_clone(
    GMARK_Tree_Document * doc, const GMARK_Tree_Node * node, bool deep,
    GMARK_Tree_Node ** out);

/**
 * @brief Are two trees the same?
 *
 * Structural: kinds, names (namespace and local, and the prefix too), data,
 * attributes as a set - order is not significant, as in the DOM - children in
 * order, template contents, and retained DTD syntax and external snapshot
 * content. DTD source locations, identities and ownership are ignored, as are
 * other source locations and which document a node lives in.
 *
 * @param a A node.
 * @param b A node.
 * @return true if they are equal. Two NULLs are equal.
 */
GMARK_API bool gmark_tree_equal(
    const GMARK_Tree_Node * a, const GMARK_Tree_Node * b);

/**
 * @brief Write a readable description of a subtree, for debugging and tests.
 *
 * One node per line, indented two spaces a level; an element's attributes on
 * lines of their own under it; text, comments and values quoted with
 * non-printing bytes escaped, so that the output is unambiguous and one tree
 * has exactly one dump. Names are written `{namespace}prefix:local`.
 *
 * @param node The root of what to describe.
 * @param file Where to write.
 */
GMARK_API void gmark_tree_dump(const GMARK_Tree_Node * node, FILE * file);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_TREE_TREE_DOCUMENT_H
