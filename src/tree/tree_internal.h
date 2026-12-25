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
 * The markup tree's internal structures.
 *
 * ## Why a node is shaped the way it is
 *
 * Every node carries `parent`, `first_child`, `last_child`, `prev` and `next`,
 * and the last two do double duty. A node in the tree uses them as sibling
 * links. A node out of the tree has no siblings, so it uses them as the links
 * of the document's list of detached nodes - which is what lets a document
 * free a node nobody ever inserted, without costing every node two more
 * pointers. The public accessors say NULL for a sibling when there is no
 * parent, so the sharing is invisible from outside; everything in src/tree
 * that reads `prev` or `next` must know which meaning it has, and the rule is
 * `parent != NULL`.
 *
 * A template's content fragment is the one other exception to "no parent means
 * detached": its raw `parent` is the element that owns it, so that a walk can
 * climb back out, and the flag MARKUP_F_CONTENT says it is not that element's
 * child. The walk the library uses for freeing, cloning and comparing treats an
 * element's content as a child before its real children (the "extended"
 * order); the public walk does not.
 *
 * Names are interned per document and reference counted, so a namespace URI
 * that appears on ten thousand elements is stored once and two names are equal
 * if their atoms are the same pointer.
 */

#ifndef GHOTI_IO_GMARK_SRC_TREE_TREE_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_TREE_TREE_INTERNAL_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** One interned string: a namespace URI, a prefix or a name. */
typedef struct markup_atom {
  struct markup_atom * next; ///< Next in the bucket's chain.
  size_t hash;               ///< The full hash, kept to make resizing cheap.
  size_t refs;               ///< References from nodes and attributes.
  size_t scratch;            ///< Used only by markup_check_invariants().
  size_t length;             ///< Bytes of `text`, not counting the NUL.
#ifdef __cplusplus
  char text[1];              ///< The bytes, NUL-terminated. (A flexible array
                             ///< member in C; C++ has none, and a test that
                             ///< includes this header never allocates one.)
#else
  char text[];               ///< The bytes, NUL-terminated.
#endif
} markup_atom;

/** Node flags. */
enum {
  MARKUP_F_ROOT = 1,    ///< The document's own root node.
  MARKUP_F_CONTENT = 2, ///< A template element's content fragment.
  MARKUP_F_LOCATION = 4, ///< `offset`, `line` and `column` are meaningful.
  MARKUP_F_SHADOW = 8    ///< With MARKUP_F_CONTENT: the fragment is its element's shadow root, not a template's content.
};

/** One attribute of an element. */
typedef struct {
  markup_atom * ns;     ///< NULL for none.
  markup_atom * prefix; ///< NULL for none.
  markup_atom * local;  ///< Never NULL.
  char * value;         ///< NUL-terminated copy.
  size_t value_length;
  size_t offset;        ///< Location, if `has_location`.
  uint32_t line;
  uint32_t column;
  uint32_t source_id;
  uint32_t reference_source_id;
  size_t raw_offset;
  uint8_t has_raw_offset;
  uint8_t has_location;
  uint8_t origin;
  uint8_t normalization_changed;
} markup_attr;

/** The part of every node. */
struct GMARK_Tree_Node {
  uint8_t kind;  ///< A GMARK_Tree_Kind.
  uint8_t flags; ///< MARKUP_F_*.
  /// Text, CDATA and comment nodes only: log2 of the size of the data buffer once markup_text_append() has
  /// grown it (0: the buffer is exactly the data and its NUL). It lives in the padding after `flags`.
  uint8_t cap_log2;
  uint32_t line;
  uint32_t column;
  size_t offset;
  uint32_t source_id;
  uint32_t reference_source_id;
  size_t raw_offset;
  uint8_t has_raw_offset;
  uint8_t shadow_options; ///< A shadow root's MARKUP_SHADOW_* bits.
  /// One more than the levels of nodes below this one, template contents counted, or 0 when not known. Where it is known it is known of every node below, so a change forgets it up the
  /// parents only as far as it was (tree_document.c).
  uint32_t height;
  struct GMARK_Tree_Document * doc;
  struct GMARK_Tree_Node * parent;
  struct GMARK_Tree_Node * first_child;
  struct GMARK_Tree_Node * last_child;
  struct GMARK_Tree_Node * prev; ///< Sibling, or detached-list neighbour.
  struct GMARK_Tree_Node * next;
  /// The document's stamp clock (`GMARK_Tree_Document::stamp_clock`) when this node was made and then when its data was last
  /// set (gmark_tree_node_data_generation()). Never moved by a change of where the node is, nor of an attribute.
  uint64_t data_stamp;
  /// The same clock when the node was made and then when its list of children last changed (gmark_tree_node_children_generation()).
  uint64_t children_stamp;
};

typedef struct {
  struct GMARK_Tree_Node base;
  markup_atom * ns;
  markup_atom * prefix;
  markup_atom * local;
  markup_attr * attrs;
  size_t attr_count;
  size_t attr_capacity;
  struct GMARK_Tree_Node * content; ///< Template content, or NULL.
} markup_element;

/** Text, CDATA and comment nodes. */
typedef struct {
  struct GMARK_Tree_Node base;
  char * data;
  size_t length;
  GMARK_Tree_Text_Span * spans;
  size_t span_count;
  size_t span_capacity;
} markup_text;

typedef struct {
  struct GMARK_Tree_Node base;
  markup_atom * target;
  char * data;
  size_t length;
} markup_pi;

typedef struct {
  int kind;
  char * source;
  size_t length;
  GMARK_Tree_Location location;
  char * parameter_entity;
  uint64_t sequence;
  uint8_t external_context;
  uint8_t applies_to_document;
} markup_dtd_syntax;

typedef struct {
  int kind;
  char * element_name;
  size_t element_name_length;
  char * name;
  size_t name_length;
  const char * source; ///< Borrowed from the retained syntax record.
  size_t source_length;
  GMARK_Tree_Location location;
  uint8_t external_context;
  uint8_t entity_unparsed;
  /** Where the retained syntax record was when the binding was made (0 the
   *  internal subset, 1 external, 2 generated): a hint a copy checks before
   *  it searches, never trusted on its own. */
  uint8_t syntax_array;
  size_t syntax_position;
} markup_dtd_binding;

/** One slot of a doctype's binding index: the binding's position plus one
 *  (0 is empty) and its hash. */
typedef struct {
  size_t position;
  size_t hash;
} markup_binding_slot;

/**
 * An index of a doctype's `bindings` by (kind, element, name), kept in step by
 * markup_doctype_set_binding() and rebuilt from the array whenever it finds
 * the array is not the one it filed. A doctype struct is copied by value in
 * places (a staged replay, a rebuild), and a copy must not touch its
 * original's table: `owner` is the doctype the table belongs to, and a copy
 * that finds another owner starts a table of its own.
 */
typedef struct {
  const void * owner;
  const markup_dtd_binding * array; ///< The array the table was filed from.
  size_t filed;                     ///< bindings[0, filed) are in the table.
  markup_binding_slot * slots;
  size_t capacity;                  ///< A power of two, or 0.
} markup_binding_index;

typedef struct {
  GMARK_Tree_Source view;
  char * owned_name;
  char * owned_base_uri;
  char * owned_encoding;
  const struct GMARK_Tree_Document * origin_doc;
  uint32_t origin_id;
} markup_source;

typedef struct {
  GMARK_Tree_DTD_Unread_Resource view;
  char * owned_name;
  char * owned_system_id;
} markup_dtd_unread_resource;

typedef struct {
  struct GMARK_Tree_Node base;
  char * name;
  char * public_id; ///< NULL when absent.
  char * system_id; ///< NULL when absent.
  markup_dtd_syntax * syntax;
  size_t syntax_count;
  size_t syntax_capacity;
  markup_dtd_syntax * external_syntax;
  size_t external_syntax_count;
  size_t external_syntax_capacity;
  markup_dtd_syntax * generated_syntax;
  size_t generated_syntax_count;
  size_t generated_syntax_capacity;
  markup_dtd_binding * bindings;
  size_t binding_count;
  size_t binding_capacity;
  markup_binding_index binding_index;
  /** Per syntax array, one past the record the last binding was made from: a
   *  rebuild binds the records in sequence order, so the next is usually
   *  there. A hint, checked before it is used. */
  size_t syntax_cursor[3];
  uint64_t next_syntax_sequence;
  /* Optional transient budget used while XML revalidation rebuilds indexes. */
  size_t *validation_memory_used;
  size_t validation_memory_limit;
} markup_doctype;

/*
 * A node's struct from the node. `base` is the first member of each of the
 * four, so a pointer to the node and a pointer to its struct are the same
 * address, and converting one to the other is defined when the node is of that
 * struct's kind (C17 6.7.2.1p15); the caller is the one who knows it is. The
 * conversion goes through a void pointer because -Wstrict-aliasing=1, which the
 * library is built with, warns on every direct conversion between two struct
 * pointer types and cannot tell this one from a pun. The other direction needs
 * no conversion at all: `&e->base`.
 */
static inline markup_element * markup_element_of(GMARK_Tree_Node * node) {
  void * p = node;
  return (markup_element *)p;
}
static inline const markup_element * markup_element_of_const(const GMARK_Tree_Node * node) {
  const void * p = node;
  return (const markup_element *)p;
}
static inline markup_text * markup_text_of(GMARK_Tree_Node * node) {
  void * p = node;
  return (markup_text *)p;
}
static inline const markup_text * markup_text_of_const(const GMARK_Tree_Node * node) {
  const void * p = node;
  return (const markup_text *)p;
}
static inline markup_pi * markup_pi_of(GMARK_Tree_Node * node) {
  void * p = node;
  return (markup_pi *)p;
}
static inline const markup_pi * markup_pi_of_const(const GMARK_Tree_Node * node) {
  const void * p = node;
  return (const markup_pi *)p;
}
static inline markup_doctype * markup_doctype_of(GMARK_Tree_Node * node) {
  void * p = node;
  return (markup_doctype *)p;
}
static inline const markup_doctype * markup_doctype_of_const(const GMARK_Tree_Node * node) {
  const void * p = node;
  return (const markup_doctype *)p;
}

struct GMARK_Tree_Document {
  GMARK_Allocator allocator;
  GMARK_Tree_Options options;
  markup_atom ** buckets;
  size_t bucket_count;
  size_t atom_count;
  size_t seed;
  size_t node_count;
  size_t shadow_roots; ///< Shadow roots ever made here: 0 lets a question about a node's tree be answered without climbing.
  struct GMARK_Tree_Node * root;
  struct GMARK_Tree_Node * detached; ///< Head of the detached-node list.
  GMARK_Tree_Mode mode;
  uint64_t generation; ///< Advances on every change of the tree, of an attribute, of a node's data and of the mode (gmark_tree_document_generation()).
  /// The source of the per-node stamps: it advances when a node is made and when a node's data or child list changes, and each of those
  /// gives the node the new value, so no stamp is issued twice by one document. It is separate from `generation`, which a node's creation
  /// must not move (a detached node is not part of the tree).
  uint64_t stamp_clock;
  /* the depth of one node, the last parent an insertion was checked against the depth limit for: appending down a chain asks next for that node's child, one step away. NULL after any
     change that may have moved it (see markup_depth_forget()) */
  const struct GMARK_Tree_Node * depth_node;
  size_t depth_value;
  uint64_t depth_steps;          ///< Parents climbed to find depths: what the tests bound.
  uint64_t height_steps;         ///< Nodes whose height was worked out: what the tests bound.
  char * encoding;
  GMARK_Tree_Encoding_Source encoding_source;
  char * xml_version;
  uint8_t parsed_as_xml; ///< made by the XML parser, whose names are case-sensitive whatever the namespace
  GMARK_Tree_Standalone standalone;
  uint8_t dtd_knowledge_incomplete;
  uint8_t dtd_knowledge_stale;
  markup_source * sources;
  size_t source_count;
  size_t source_capacity;
  markup_dtd_unread_resource * dtd_unread_resources;
  size_t dtd_unread_resource_count;
  size_t dtd_unread_resource_capacity;
  struct markup_xml_validation_diagnostic * xml_validation_diagnostics;
  size_t xml_validation_diagnostic_count;
  unsigned char xml_validation_diagnostics_truncated;
  unsigned char xml_validation_ran;
  unsigned char xml_validation_has_violation;
  unsigned char xml_validation_stale;
};

/** The next stamp of `doc`'s clock. Every stamp a node of `doc` holds came from here and is smaller than this one. */
static inline uint64_t markup_stamp_next(struct GMARK_Tree_Document * doc) {
  return ++doc->stamp_clock;
}

typedef struct markup_xml_validation_diagnostic {
  uint32_t code;
  GMARK_Tree_Location location;
  const char * message;
} markup_xml_validation_diagnostic;

/** The bits of GMARK_Tree_Node::shadow_options. */
enum {
  MARKUP_SHADOW_CLOSED = 1,
  MARKUP_SHADOW_DELEGATES_FOCUS = 2,
  MARKUP_SHADOW_CLONABLE = 4,
  MARKUP_SHADOW_SERIALIZABLE = 8,
  MARKUP_SHADOW_DECLARATIVE = 16
};

/** Mark document-scoped validity evidence as stale after a semantic edit. */
void markup_validation_invalidate(GMARK_Tree_Document *doc);

/* ---- memory ------------------------------------------------------------- */

void * markup_alloc(struct GMARK_Tree_Document * doc, size_t size);
void * markup_realloc(
    struct GMARK_Tree_Document * doc, void * ptr, size_t size);
void markup_free(struct GMARK_Tree_Document * doc, void * ptr);
/** Copy `len` bytes and a NUL. NULL on allocation failure. */
char * markup_copy(
    struct GMARK_Tree_Document * doc, const char * bytes, size_t len);
GMARK_Tree_Status markup_doctype_append_syntax(
    struct GMARK_Tree_Node * node, int kind, const char * source,
    size_t length, const GMARK_Tree_Location * location);
GMARK_Tree_Status markup_doctype_append_external_syntax(
    struct GMARK_Tree_Node * node, int kind, const char * source,
    size_t length, const GMARK_Tree_Location * location);
GMARK_Tree_Status markup_doctype_append_generated_syntax(
    struct GMARK_Tree_Node * node, int kind, const char * source,
    size_t length, const GMARK_Tree_Location * location,
    const char * parameter_entity, int external_context);
void markup_doctype_mark_last_syntax_unapplied(
    struct GMARK_Tree_Node * node);
GMARK_Tree_Status markup_doctype_set_binding(
    struct GMARK_Tree_Node * node, int kind, const char * element_name,
    size_t element_name_length, const char * name, size_t name_length,
    const char * source, size_t source_length,
    const GMARK_Tree_Location * location, int external_context,
    int entity_unparsed);
/** As markup_doctype_set_binding(), for a binding of another doctype whose
 *  syntax was copied to `node` in the same order (a deep copy). */
GMARK_Tree_Status markup_doctype_copy_binding(
    struct GMARK_Tree_Node * node, const markup_dtd_binding * binding,
    const GMARK_Tree_Location * location);
void markup_doctype_clear_bindings(struct GMARK_Tree_Node * node);
/** Free the bindings and the binding index. */
void markup_doctype_free_bindings(struct GMARK_Tree_Node * node);
/** Free the binding index of `node` if `node` made it, leaving the bindings:
 *  for a doctype copied by value whose bindings were handed to another. */
void markup_doctype_release_binding_index(struct GMARK_Tree_Node * node);
/** Record a physical source. The table stays in ascending `id` order, so an
 *  `id` above every recorded one (a parser's next) is appended in constant
 *  time; a lower one is inserted in place. A recorded `id` is refused. */
GMARK_Tree_Status markup_source_add(GMARK_Tree_Document * doc,
    uint32_t id, uint32_t parent_id, GMARK_Tree_Source_Kind kind,
    const char * name);
/** The source recorded under `id`, by binary search, or NULL. */
markup_source * markup_source_find(const GMARK_Tree_Document * doc,
    uint32_t id);
GMARK_Tree_Status markup_source_set_external_metadata(
    GMARK_Tree_Document *doc, uint32_t id, const char *base_uri,
    const char *encoding, uintptr_t resolver_identity_token,
    size_t byte_count, const unsigned char sha256[32]);
GMARK_Tree_Status markup_document_add_unread_resource(
    GMARK_Tree_Document * doc, GMARK_Tree_DTD_Resource_Kind kind,
    const char * name, const char * system_id,
    const GMARK_Tree_Location * location);
GMARK_Tree_Status markup_text_add_span(GMARK_Tree_Document * doc,
    struct GMARK_Tree_Node * node, size_t start, size_t length,
    const GMARK_Tree_Location * location);

/* ---- atoms -------------------------------------------------------------- */

/** Intern `len` bytes, taking a reference. NULL on allocation failure. */
markup_atom * markup_atom_intern(
    struct GMARK_Tree_Document * doc, const char * bytes, size_t len);
/** The atom for these bytes if there is one; takes no reference. */
markup_atom * markup_atom_find(
    const struct GMARK_Tree_Document * doc, const char * bytes, size_t len);
void markup_atom_release(
    struct GMARK_Tree_Document * doc, markup_atom * atom);

/* ---- strings ------------------------------------------------------------ */

/**
 * Check a name or data string: GMARK_TREE_OK, or E_ENCODING for bytes that
 * are not UTF-8. NULL with length 0 is fine.
 */
GMARK_Tree_Status markup_check_utf8(const char * bytes, size_t len);

/* ---- XML name productions ----------------------------------------------- */

/** XML 1.0 (Fifth Edition) production [4], NameStartChar. */
bool markup_xml_name_start_char(uint32_t c);
/** Production [4a], NameChar. */
bool markup_xml_name_char(uint32_t c);

/* ---- walking ------------------------------------------------------------ */

/** The first of a node's extended children: its template content, else its
 *  first child. */
struct GMARK_Tree_Node * markup_ext_first(const struct GMARK_Tree_Node * n);
/** The extended sibling after `n`: after a template's content, the element's
 *  first child; otherwise `next`. */
struct GMARK_Tree_Node * markup_ext_next(const struct GMARK_Tree_Node * n);

/* ---- operations the other files in this directory share ----------------- */

/** Free a subtree of any depth without recursion. Its top must be on no list. */
void markup_free_subtree(
    struct GMARK_Tree_Document * doc, struct GMARK_Tree_Node * top);
/** Link a node that is on the detached list as `parent`'s last child, with no
 *  rule checked. For code that is building a copy of a tree that was valid. */
void markup_append_unchecked(
    struct GMARK_Tree_Node * parent, struct GMARK_Tree_Node * child);
/** Make a detached fragment `element`'s template content, with no rule checked. */
void markup_set_content_unchecked(
    struct GMARK_Tree_Node * element, struct GMARK_Tree_Node * fragment);
/** Take a node off the detached list and free it and everything under it. */
void markup_discard_detached(
    struct GMARK_Tree_Document * doc, struct GMARK_Tree_Node * node);

/* ---- for the HTML tree builder ------------------------------------------ */

/** A detached element named by atoms already interned in `doc`; takes a
 *  reference on each (`ns` may be NULL). No name or UTF-8 check. */
GMARK_Tree_Status markup_element_create_atoms(struct GMARK_Tree_Document * doc,
    markup_atom * ns, markup_atom * local, struct GMARK_Tree_Node ** out);
/** Add an attribute with no check for a duplicate and no limit (the tokenizer
 *  has removed duplicates and counted). `ns` and `prefix` may be NULL. */
GMARK_Tree_Status markup_element_append_attribute(
    struct GMARK_Tree_Document * doc, struct GMARK_Tree_Node * element,
    markup_atom * ns, markup_atom * prefix, const char * local,
    size_t local_length, const char * value, size_t value_length);
/** A detached copy of an element: name, prefix, attributes and location, no
 *  children. */
GMARK_Tree_Status markup_element_clone_shallow(
    struct GMARK_Tree_Document * doc, const struct GMARK_Tree_Node * src,
    struct GMARK_Tree_Node ** out);
/** Put `child` in `parent` before `reference` (NULL: last), from wherever it is,
 *  with no rule checked and no limit counted. */
void markup_insert_unchecked(struct GMARK_Tree_Node * parent,
    struct GMARK_Tree_Node * child, struct GMARK_Tree_Node * reference);
/** Take a node out of its parent, onto the detached list. A no-op for a node
 *  that has no parent. */
void markup_detach_unchecked(struct GMARK_Tree_Node * node);
/** Move every child of `from` to the end of `to`'s children. O(children). */
void markup_move_children_unchecked(
    struct GMARK_Tree_Node * from, struct GMARK_Tree_Node * to);
/** Append bytes to a text node's data. The buffer grows by doubling to a power of two, and the node
 *  remembers its size (`cap_log2`), so a caller that appends to a node now and then, among others, pays
 *  for a copy only when it grows. `*capacity` receives the size of the buffer afterwards; it is not read. */
GMARK_Tree_Status markup_text_append(struct GMARK_Tree_Document * doc,
    struct GMARK_Tree_Node * node, size_t * capacity, const char * bytes,
    size_t length);

/* ---- a growable buffer -------------------------------------------------- */

typedef struct {
  const GMARK_Allocator * allocator;
  char * data;
  size_t length;
  size_t capacity;
} markup_buf;

void markup_buf_init(markup_buf * buf, const GMARK_Allocator * allocator);
/** Append bytes. Keeps `data` NUL-terminated. E_OOM on failure, buf intact. */
GMARK_Tree_Status markup_buf_append(
    markup_buf * buf, const char * bytes, size_t len);
/** The sink that appends to a markup_buf. */
GMARK_Tree_Status markup_buf_sink_write(
    void * user, const char * bytes, size_t len);
void markup_buf_free(markup_buf * buf);

/* ---- checks for tests --------------------------------------------------- */

/**
 * Verify every invariant the tree promises.
 *
 * Parent, child and sibling links agree; the detached list is well formed; the
 * node count is the number of nodes there are; every interned string's
 * reference count is the number of references there are; no cycle; the
 * document's rules hold at every container; attribute names are unique.
 *
 * @return NULL if all hold, otherwise a static description of the first that
 *   does not.
 */
GMARK_INTERNAL_API const char * markup_check_invariants(
    const struct GMARK_Tree_Document * doc);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_TREE_TREE_INTERNAL_H
