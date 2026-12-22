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
 * `CSSStyleDeclaration` (css_cssom_decl.h): the declaration object of every owner, over the declaration block, with CSSOM's operations in the order the
 * specification gives their steps. The element-owned half (validation by content, write-back) is cssom_inline.c; the IDL attribute names cssom_decl_idl.c.
 *
 * A mutation is made in three parts so that the strong guarantee holds: everything that can fail is done first (the parse, the clone of an element's block, the
 * serialization and the copy that the attribute's remembered string will be, the owner's `prepare`), then the caller's attribute is written, and only then
 * is the object changed, by pointer swaps and an infallible commit.
 */

#include <stdlib.h>
#include <string.h>

#include <ghoti.io/security/sha256.h>

#include "css_internal.h"
#include "css_registry_internal.h"
#include "css_shorthand_internal.h"
#include "cssom_computed_internal.h"
#include "cssom_internal.h"
#include "cssom_rule_internal.h"
#include "cssom_typed.h"

#define SIZEOF_DECL sizeof(GMARK_CSSOM_Decl)

/* ---- the object ------------------------------------------------------------------------------------------------------------------------------------ */

/// The declaration an object is: `obj` is its first member (C17 6.7.2.1p15), converted through a void pointer for the reason css_rule_from_obj() gives.
static GMARK_CSSOM_Decl * decl_from_obj(css_obj * o) {
  void * p = o;
  return (GMARK_CSSOM_Decl *)p;
}

static void decl_destroy(css_obj * o) {
  GMARK_CSSOM_Decl * d = decl_from_obj(o);
  css_core * core = o->core;
  GMARK_Allocator a = core->alloc;
  if (d->owner_kind == GMARK_CSSOM_DECL_ELEMENT) {
    css_inline_forget(core, d);
  }
  if (d->comp) {
    css_computed_forget(d);
  }
  gmark_allocator_free(&a, d->remembered);
  gmark_allocator_free(&a, d->exact);
  gmark_css_block_free(d->block);
  css_typed_free(d);
  gmark_allocator_free(&a, d);
}

GMARK_CSS_Status css_decl_create(css_core * core, GMARK_CSSOM_Decl_Owner owner_kind, uint64_t internal, uint64_t external, uint64_t id, GMARK_CSSOM_Decl ** out) {
  GMARK_CSS_Status st = css_core_room(core, SIZEOF_DECL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_Allocator a = core->alloc;
  GMARK_CSSOM_Decl * d = gmark_allocator_calloc(&a, 1, SIZEOF_DECL);
  if (!d) {
    return GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Declaration_Options o = gmark_css_declaration_options_default();
  o.allocator = &core->alloc;
  o.max_declarations = core->config.max_declarations;
  o.max_output_bytes = core->config.max_output_bytes;
  st = gmark_css_block_new(core->registry, &o, &d->block);
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&a, d);
    return st;
  }
  if (id) {
    css_obj_init_id(&d->obj, core, GMARK_CSSOM_OBJECT_DECLARATION, internal, external, SIZEOF_DECL, decl_destroy, id);
  }
  else {
    css_obj_init(&d->obj, core, GMARK_CSSOM_OBJECT_DECLARATION, internal, external, SIZEOF_DECL, decl_destroy);
  }
  d->owner_kind = owner_kind;
  d->readonly = owner_kind == GMARK_CSSOM_DECL_COMPUTED;
  *out = d;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_decl_new(GMARK_CSSOM_Document * document, GMARK_CSSOM_Decl ** out) {
  if (!document || !out) {
    return GMARK_CSS_E_INVALID;
  }
  return css_decl_create(css_document_core(document), GMARK_CSSOM_DECL_FREE, 0, 1, 0, out);
}

GMARK_CSSOM_Decl * gmark_cssom_decl_retain(GMARK_CSSOM_Decl * decl) {
  if (decl) {
    css_obj_retain_external(&decl->obj);
  }
  return decl;
}

void gmark_cssom_decl_release(GMARK_CSSOM_Decl * decl) {
  if (decl) {
    css_obj_release_external(&decl->obj);
  }
}

GMARK_CSSOM_Decl_Owner gmark_cssom_decl_owner(const GMARK_CSSOM_Decl * decl) {
  return decl ? decl->owner_kind : GMARK_CSSOM_DECL_FREE;
}

bool gmark_cssom_decl_is_function_descriptors(const GMARK_CSSOM_Decl * decl) {
  return decl && decl->owner && decl->owner_kind == GMARK_CSSOM_DECL_RULE && css_rule_from_obj_const(decl->owner)->kind == GMARK_CSSOM_RULE_FUNCTION_DECLARATIONS;
}

bool gmark_cssom_decl_readonly(const GMARK_CSSOM_Decl * decl) {
  return decl ? decl->readonly : true;
}

uint64_t gmark_cssom_decl_version(const GMARK_CSSOM_Decl * decl) {
  return decl ? decl->version : 0;
}

GMARK_CSSOM_Document * gmark_cssom_decl_document(const GMARK_CSSOM_Decl * decl) {
  return decl ? decl->obj.core->document : NULL;
}

/* ---- names and values --------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  bool custom;          ///< A name beginning `--`.
  bool known;           ///< The registry has it (a custom property: its name can be written and read back).
  bool shorthand;       ///< A shorthand (`all` too: it is written as its longhands).
  GMARK_CSS_Property_Id id;   ///< The property, an alias followed; 0 for a custom property.
  const char * name;    ///< A custom property's name as given.
  size_t length;
} pref;

/// Whether the declaration is the `style` of a CSSFunctionDeclarations rule and the name is `result`: the descriptor of an `@function` body, which is kept in the block as a custom entry of that name
/// ("The {{CSSFunctionDescriptors}} ... `result`").
static bool is_function_result(const GMARK_CSSOM_Decl * decl, const char * name, size_t length) {
  if (!decl || !decl->owner || length != 6 || decl->owner_kind != GMARK_CSSOM_DECL_RULE) {
    return false;
  }
  if (css_rule_from_obj_const(decl->owner)->kind != GMARK_CSSOM_RULE_FUNCTION_DECLARATIONS) {
    return false;
  }
  static const char r[] = "result";
  for (size_t i = 0; i < 6; i++) {
    const char c = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
    if (c != r[i]) {
      return false;
    }
  }
  return true;
}

static void pref_resolve(const GMARK_CSSOM_Decl * decl, const css_core * core, const char * name, size_t length, pref * p) {
  memset(p, 0, sizeof *p);
  if (!name) {
    return;
  }
  if (is_function_result(decl, name, length)) {
    p->custom = true;
    p->name = "result";
    p->length = 6;
    p->known = true;
    return;
  }
  if (length >= 2 && name[0] == '-' && name[1] == '-') {
    p->custom = true;
    p->name = name;
    p->length = length;
    p->known = css_custom_name_ok(name, length);
    return;
  }
  GMARK_CSS_Property_Id id = gmark_css_registry_find_property(core->registry, name, length);
  if (!id) {
    return;
  }
  id = gmark_css_registry_resolve_alias(core->registry, id);
  GMARK_CSS_Property_Info info;
  if (!id || !gmark_css_registry_property_info(core->registry, id, &info) || (info.flags & GMARK_CSS_PROP_CUSTOM)) {
    return;
  }
  p->known = true;
  p->id = id;
  p->shorthand = (info.flags & GMARK_CSS_PROP_SHORTHAND) != 0;
}

/// The text of a declaration as getPropertyValue writes it: the empty string for a longhand left pending by a shorthand.
static GMARK_CSS_Status item_value_text(css_core * core, const GMARK_CSS_Declaration_Item * it, char ** out, size_t * n) {
  if (it->opaque) {
    *out = css_core_dup(core, it->raw.data, it->raw.length);
    *n = it->raw.length;
    return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  if (it->outcome == GMARK_CSS_PROP_RESULT_WIDE) {
    const char * k = gmark_css_wide_keyword_name(it->wide);
    *out = css_core_dup(core, k, strlen(k));
    *n = strlen(k);
    return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  if (it->custom_name.data || (it->outcome == GMARK_CSS_PROP_RESULT_PENDING && !it->shorthand)) {
    const GMARK_CSS_Value * root = gmark_css_value_set_root(it->set);
    const size_t len = root && root->text.data ? root->text.length : 0;
    *out = css_core_dup(core, len ? root->text.data : "", len);
    *n = len;
    return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  if (it->outcome == GMARK_CSS_PROP_RESULT_PENDING) {
    *out = css_core_dup(core, "", 0);
    *n = 0;
    return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  char * t = NULL;
  size_t len = 0;
  GMARK_CSS_Status st = css_item_text(core->registry, &core->alloc, it->property, it->outcome, it->wide, it->set, &t, &len);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *out = t;
  *n = len;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status empty_string(css_core * core, char ** out, size_t * n) {
  *out = css_core_dup(core, "", 0);
  *n = 0;
  return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
}

/// A buffer the block layer made from the default allocator, copied to the core's and freed.
static GMARK_CSS_Status adopt_buffer(css_core * core, char * buf, size_t n, char ** out) {
  char * mine = css_core_dup(core, buf, n);
  gmark_css_serialize_buffer_free(NULL, buf);
  *out = mine;
  return mine ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
}

/* ---- reading ------------------------------------------------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_cssom_decl_length(GMARK_CSSOM_Decl * decl, size_t * out) {
  if (!decl || !out) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = css_decl_validate(decl);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *out = gmark_css_block_count(decl->block) + css_typed_desc_count(decl);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_decl_item(GMARK_CSSOM_Decl * decl, size_t index, char ** out, size_t * out_length) {
  if (!decl || !out) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = decl->obj.core;
  GMARK_CSS_Status st = css_decl_validate(decl);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_block_compact(decl->block);
  GMARK_CSS_Declaration_Item it;
  size_t n = 0;
  const size_t in_block = gmark_css_block_count(decl->block);
  if (css_typed_desc_count(decl) && index >= in_block && index - in_block < decl->ndescs) {
    const css_desc * d = &decl->descs[index - in_block];
    *out = css_core_dup(core, d->name, d->name_length);
    if (!*out) {
      return GMARK_CSS_E_OOM;
    }
    if (out_length) {
      *out_length = d->name_length;
    }
    return GMARK_CSS_OK;
  }
  if (!gmark_css_block_item(decl->block, index, &it)) {
    st = empty_string(core, out, &n);
  }
  else if (it.custom_name.data) {
    *out = css_core_dup(core, it.custom_name.data, it.custom_name.length);
    n = it.custom_name.length;
    st = *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  else {
    GMARK_CSS_Property_Info info;
    gmark_css_registry_property_info(core->registry, it.property, &info);
    *out = css_core_dup(core, info.name, info.name_length);
    n = info.name_length;
    st = *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  if (st == GMARK_CSS_OK && out_length) {
    *out_length = n;
  }
  return st;
}

/// Whether the block's `name` longhand is written `value`.
static bool longhand_says(GMARK_CSSOM_Decl * decl, const char * name, const char * value) {
  css_core * core = decl->obj.core;
  GMARK_CSS_Declaration_Item it;
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(core->registry, name, strlen(name));
  char * text = NULL;
  size_t n = 0;
  if (!id || !gmark_css_block_find(decl->block, id, NULL, 0, &it) || item_value_text(core, &it, &text, &n) != GMARK_CSS_OK) {
    return false;
  }
  const bool says = n == strlen(value) && memcmp(text, value, n) == 0;
  gmark_cssom_buffer_free(&core->alloc, text);
  return says;
}

/// The computed `box-shadow` of an element with no shadow: the computed color of a shadow that is not there is a color all the same (`currentcolor` resolved), which `none` cannot say, so the
/// shorthand's grammar has no way to write the longhands and the shorthand would be empty. It is `none`, as both browsers write it: a color of no shadow changes nothing.
static bool computed_no_shadow(GMARK_CSSOM_Decl * decl, GMARK_CSS_Property_Id id) {
  css_core * core = decl->obj.core;
  return decl->owner_kind == GMARK_CSSOM_DECL_COMPUTED && gmark_css_registry_resolve_alias(core->registry, id) == gmark_css_registry_find_property(core->registry, "box-shadow", 10) &&
      longhand_says(decl, "box-shadow-offset", "none") && longhand_says(decl, "box-shadow-blur", "0px") && longhand_says(decl, "box-shadow-spread", "0px") &&
      longhand_says(decl, "box-shadow-position", "outset");
}

/// getPropertyValue for a resolved name, without the validation (the callers did it).
static GMARK_CSS_Status value_of(GMARK_CSSOM_Decl * decl, const pref * p, char ** out, size_t * out_length) {
  css_core * core = decl->obj.core;
  GMARK_CSS_Status st;
  size_t n = 0;
  const char * pos = NULL;
  size_t pos_length = 0;
  if (p->known && !p->custom) {
    st = css_computed_refusal(decl, p->id);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  if (!p->known) {
    st = empty_string(core, out, &n);
  }
  else if (p->shorthand && decl->owner_kind == GMARK_CSSOM_DECL_COMPUTED &&
           gmark_css_registry_resolve_alias(core->registry, p->id) == gmark_css_registry_find_property(core->registry, "background-position", 19)) {
    /* the computed `background-position` is a pair of offsets from the top left, not the longhands' origin keywords written as a shorthand */
    st = css_computed_position_text(decl, &pos, &pos_length);
    if (st == GMARK_CSS_OK && pos) {
      char * buf = css_core_dup(core, pos, pos_length);
      st = buf ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
      n = pos_length;
      if (st == GMARK_CSS_OK) {
        *out = buf;
      }
    }
    else if (st == GMARK_CSS_OK) {
      char * buf = NULL;
      st = gmark_css_block_shorthand_value(decl->block, p->id, &buf, &n, NULL);
      if (st == GMARK_CSS_OK) {
        st = adopt_buffer(core, buf, n, out);
      }
    }
  }
  else if (p->shorthand && computed_no_shadow(decl, p->id)) {
    char * buf = css_core_dup(core, "none", 4);
    st = buf ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
    n = 4;
    if (st == GMARK_CSS_OK) {
      *out = buf;
    }
  }
  else if (p->shorthand) {
    char * buf = NULL;
    st = gmark_css_block_shorthand_value(decl->block, p->id, &buf, &n, NULL);
    if (st == GMARK_CSS_OK) {
      st = adopt_buffer(core, buf, n, out);
    }
  }
  else {
    GMARK_CSS_Declaration_Item it;
    if (gmark_css_block_find(decl->block, p->id, p->custom ? p->name : NULL, p->length, &it)) {
      st = item_value_text(core, &it, out, &n);
    }
    else {
      st = empty_string(core, out, &n);
    }
  }
  if (st == GMARK_CSS_OK && out_length) {
    *out_length = n;
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_decl_get_property_value(GMARK_CSSOM_Decl * decl, const char * name, size_t name_length, char ** out, size_t * out_length) {
  if (!decl || !out || (!name && name_length)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = css_decl_validate(decl);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (css_typed_is_descriptor(decl, name, name_length)) {
    char lower[48];
    for (size_t i = 0; i < name_length; i++) {
      lower[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    }
    const css_desc * d = css_typed_desc_find(decl, lower, name_length);
    *out = css_core_dup(decl->obj.core, d ? d->text : "", d ? d->text_length : 0);
    if (out_length) {
      *out_length = d ? d->text_length : 0;
    }
    return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  pref p;
  pref_resolve(decl, decl->obj.core, name, name_length, &p);
  return value_of(decl, &p, out, out_length);
}

GMARK_CSS_Status gmark_cssom_decl_get_property_priority(GMARK_CSSOM_Decl * decl, const char * name, size_t name_length, const char ** out) {
  if (!decl || !out || (!name && name_length)) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = decl->obj.core;
  GMARK_CSS_Status st = css_decl_validate(decl);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *out = "";
  if (css_typed_is_descriptor(decl, name, name_length)) {
    char lower[48];
    for (size_t i = 0; i < name_length; i++) {
      lower[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    }
    const css_desc * d = css_typed_desc_find(decl, lower, name_length);
    if (d && d->important) {
      *out = "important";
    }
    return GMARK_CSS_OK;
  }
  pref p;
  pref_resolve(decl, core, name, name_length, &p);
  if (!p.known) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Declaration_Item it;
  if (!p.shorthand) {
    if (gmark_css_block_find(decl->block, p.id, p.custom ? p.name : NULL, p.length, &it) && it.important) {
      *out = "important";
    }
    return GMARK_CSS_OK;
  }
  if (gmark_css_block_find(decl->block, p.id, NULL, 0, &it) && it.opaque) {
    if (it.important) {
      *out = "important";
    }
    return GMARK_CSS_OK;   /* a shorthand kept as written */
  }
  /* CSSOM getPropertyPriority: for a shorthand, important when every longhand it maps to is in the declarations and is important */
  GMARK_CSS_Property_Id leaves[CSS_LEAF_CAP];
  size_t n = 0;
  if (!css_shorthand_leaves(core->registry, p.id, leaves, CSS_LEAF_CAP, &n) || n == 0) {
    return GMARK_CSS_OK;
  }
  for (size_t i = 0; i < n; i++) {
    if (!gmark_css_block_find(decl->block, leaves[i], NULL, 0, &it) || !it.important) {
      return GMARK_CSS_OK;
    }
  }
  *out = "important";
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_decl_value_set(GMARK_CSSOM_Decl * decl, const char * name, size_t name_length, GMARK_CSS_Value_Set ** out,
    GMARK_CSS_Wide_Keyword * wide, bool * important, bool * found) {
  if (!decl || !out || !found || (!name && name_length)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = css_decl_validate(decl);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  pref p;
  pref_resolve(decl, decl->obj.core, name, name_length, &p);
  *found = false;
  if (css_typed_is_descriptor(decl, name, name_length)) {
    return GMARK_CSS_OK;   /* a descriptor is not a property: it has no typed value here */
  }
  if (p.known && !p.custom && !p.shorthand) {
    st = css_computed_refusal(decl, p.id);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  GMARK_CSS_Declaration_Item it;
  if (!p.known || p.shorthand || !gmark_css_block_find(decl->block, p.id, p.custom ? p.name : NULL, p.length, &it) || it.opaque) {
    return GMARK_CSS_OK;   /* a declaration kept as written has no typed value */
  }
  *out = it.set ? gmark_css_value_set_retain(it.set) : NULL;
  if (wide) {
    *wide = it.outcome == GMARK_CSS_PROP_RESULT_WIDE ? it.wide : GMARK_CSS_WIDE_NONE;
  }
  if (important) {
    *important = it.important;
  }
  *found = true;
  return GMARK_CSS_OK;
}

/* ---- cssText ------------------------------------------------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_cssom_decl_css_text(GMARK_CSSOM_Decl * decl, char ** out, size_t * out_length) {
  if (!decl || !out) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = decl->obj.core;
  if (decl->owner_kind == GMARK_CSSOM_DECL_COMPUTED) {
    /* "Getting the cssText attribute must run these steps: If the computed flag is set, then return the empty string." */
    *out = css_core_dup(core, "", 0);
    if (out_length) {
      *out_length = 0;
    }
    return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Status st = css_decl_validate(decl);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  tbuf b;
  tb_init(&b, &core->alloc);
  st = css_block_text(decl->block, &b);
  if (st == GMARK_CSS_OK && decl->ndescs) {
    st = css_typed_desc_text(decl, &b);
  }
  if (st == GMARK_CSS_OK && b.len > core->config.max_output_bytes) {
    st = GMARK_CSS_E_LIMIT_OUTPUT;
  }
  if (st != GMARK_CSS_OK) {
    tb_free(&b);
    return st;
  }
  size_t n = 0;
  char * text = tb_take(&b, &n);
  if (!text) {
    return GMARK_CSS_E_OOM;
  }
  *out = text;
  if (out_length) {
    *out_length = n;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_decl_serialize(GMARK_CSSOM_Decl * decl, const GMARK_Tree_Sink * sink) {
  if (!decl || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  char * text = NULL;
  size_t n = 0;
  GMARK_CSS_Status st = gmark_cssom_decl_css_text(decl, &text, &n);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (n && sink->write(sink->user, text, n) != GMARK_TREE_OK) {
    st = GMARK_CSS_E_WRITE;
  }
  gmark_cssom_buffer_free(&decl->obj.core->alloc, text);
  return st;
}

/* ---- parsing a list of declarations ---------------------------------------------------------------------------------------------------------- */

/// A declaration the library cannot judge, kept as written (CSSOM keeps it; the cascade drops it only for computing): the property of the registry and the value's tokens
/// written out and trimmed. A name the registry does not have is not a declaration.
static GMARK_CSS_Status keep_opaque(css_core * core, GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Declaration * d) {
  GMARK_CSS_Property_Id id = gmark_css_registry_find_property(core->registry, d->name.data, d->name.length);
  if (id) {
    id = gmark_css_registry_resolve_alias(core->registry, id);
  }
  if (!id) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &core->alloc;
  char * text = NULL;
  size_t n = 0;
  GMARK_CSS_Status st = gmark_css_serialize_values_buffer(d->value, d->value_count, &so, &text, &n);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const char * p = text;
  size_t m = n;
  css_trim_value_text(&p, &m);
  if (m != 0) {
    st = css_block_set_opaque_ex(block, id, p, m, d->important, true, NULL);
    if (st == GMARK_CSS_OK) {
      core->counters.unjudgeable_preserved++;
    }
  }
  gmark_css_serialize_buffer_free(&so, text);
  return st;
}

GMARK_CSS_Status css_decl_block_from_declarations(css_core * core, const GMARK_CSS_Declaration * declarations, size_t count, bool quirks, GMARK_CSS_Declaration_Block ** out) {
  if (count > core->config.max_work) {
    return GMARK_CSS_E_LIMIT_WORK;
  }
  GMARK_CSS_Declaration_Options o = gmark_css_declaration_options_default();
  o.allocator = &core->alloc;
  o.max_declarations = core->config.max_declarations;
  o.max_output_bytes = core->config.max_output_bytes;
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Status st = gmark_css_block_new(core->registry, &o, &block);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Property_Options pro;
  memset(&pro, 0, sizeof pro);
  pro.allocator = &core->alloc;
  pro.quirks = quirks;
  block->parse_mode = true;
  for (size_t i = 0; st == GMARK_CSS_OK && i < count; i++) {
    const GMARK_CSS_Declaration * d = &declarations[i];
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    st = gmark_css_parse_property_declaration(core->registry, d, &pro, &pv);
    if (st == GMARK_CSS_E_UNSUPPORTED) {
      /* a property the registry has and the library cannot judge: the cascade drops the declaration for computing, but a declaration block keeps it, as written */
      gmark_css_property_value_free(&pv);
      st = keep_opaque(core, block, d);
      continue;
    }
    if (st == GMARK_CSS_OK && pv.outcome != GMARK_CSS_PROP_RESULT_UNKNOWN && pv.outcome != GMARK_CSS_PROP_RESULT_INVALID) {
      if (d->name.length >= 2 && d->name.data[0] == '-' && d->name.data[1] == '-') {
        if (css_custom_name_ok(d->name.data, d->name.length)) {
          st = css_block_set_custom_ex(block, d->name.data, d->name.length, &pv, d->important, true, NULL);
        }
      }
      else {
        GMARK_CSS_Shorthand_Result sr;
        st = css_block_set_ex(block, &pv, d->important, true, NULL, &sr);
        if (st == GMARK_CSS_E_UNSUPPORTED) {
          st = keep_opaque(core, block, d);   /* a shorthand the library cannot split: kept as one declaration */
        }
      }
    }
    gmark_css_property_value_free(&pv);
  }
  block->parse_mode = false;
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(block);
    return st;
  }
  *out = block;
  return GMARK_CSS_OK;
}

/// The block of a CSSFunctionDeclarations rule: "the declared declarations in the rule, in specified order", which are the custom properties (the local variables) and the `result` descriptor; "!important
/// invalidates declarations in function bodies" (CSS Functions and Mixins 1), and every other declaration is not a descriptor of the rule. `result` is kept as a custom entry of that name.
GMARK_CSS_Status css_decl_block_from_function_declarations(css_core * core, const GMARK_CSS_Declaration * declarations, size_t count, GMARK_CSS_Declaration_Block ** out) {
  if (count > core->config.max_work) {
    return GMARK_CSS_E_LIMIT_WORK;
  }
  GMARK_CSS_Declaration_Options o = gmark_css_declaration_options_default();
  o.allocator = &core->alloc;
  o.max_declarations = core->config.max_declarations;
  o.max_output_bytes = core->config.max_output_bytes;
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Status st = gmark_css_block_new(core->registry, &o, &block);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Property_Options pro;
  memset(&pro, 0, sizeof pro);
  pro.allocator = &core->alloc;
  block->parse_mode = true;
  for (size_t i = 0; st == GMARK_CSS_OK && i < count; i++) {
    GMARK_CSS_Declaration d = declarations[i];
    if (d.important) {
      continue;
    }
    const bool result = d.name.length == 6 && (d.name.data[0] | 32) == 'r' && (d.name.data[1] | 32) == 'e' && (d.name.data[2] | 32) == 's' && (d.name.data[3] | 32) == 'u' &&
        (d.name.data[4] | 32) == 'l' && (d.name.data[5] | 32) == 't';
    const bool custom = css_custom_name_ok(d.name.data, d.name.length);
    if (!result && !custom) {
      continue;
    }
    const char * keep_name = d.name.data;
    size_t keep_length = d.name.length;
    if (result) {
      d.name.data = "--result";   /* parsed as the custom property it is stored as */
      d.name.length = 8;
      keep_name = "result";
      keep_length = 6;
    }
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    st = gmark_css_parse_property_declaration(core->registry, &d, &pro, &pv);
    if (st == GMARK_CSS_OK && pv.outcome != GMARK_CSS_PROP_RESULT_UNKNOWN && pv.outcome != GMARK_CSS_PROP_RESULT_INVALID) {
      st = css_block_set_custom_ex(block, keep_name, keep_length, &pv, false, true, NULL);
    }
    gmark_css_property_value_free(&pv);
  }
  block->parse_mode = false;
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(block);
    return st;
  }
  *out = block;
  return GMARK_CSS_OK;
}

/// The block a text makes: the declarations of a style block, or with `function` those of a CSSFunctionDescriptors block (`result` and the local variables).
static GMARK_CSS_Status parse_block(css_core * core, const char * text, size_t length, bool quirks, bool function, GMARK_CSS_Declaration_Block ** out) {
  if (length > core->config.max_input_bytes) {
    return GMARK_CSS_E_LIMIT_INPUT;
  }
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = &core->alloc;
  po.max_input_bytes = core->config.max_input_bytes;
  po.count_errors_only = true;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Status st = gmark_css_parse_declaration_list(text ? text : "", length, &po, &tree, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = function ? css_decl_block_from_function_declarations(core, tree->declarations, tree->declaration_count, out) : css_decl_block_from_declarations(core, tree->declarations, tree->declaration_count, quirks, out);
  gmark_css_tree_free(tree);
  return st;
}

GMARK_CSS_Status css_decl_parse_block(css_core * core, const char * text, size_t length, bool quirks, GMARK_CSS_Declaration_Block ** out) {
  return parse_block(core, text, length, quirks, false, out);
}

/* ---- mutating --------------------------------------------------------------------------------------------------------------------------------------- */

typedef enum { EDIT_SET, EDIT_SET_CUSTOM, EDIT_REMOVE, EDIT_REMOVE_CUSTOM } edit_op;

typedef struct {
  edit_op op;
  const GMARK_CSS_Property_Value * value;
  bool important;
  GMARK_CSS_Property_Id id;
  const char * name;
  size_t length;
} edit;

static GMARK_CSS_Status run_edit(GMARK_CSS_Declaration_Block * block, const edit * e, GMARK_CSS_Block_Change * change, GMARK_CSSOM_Outcome * out) {
  GMARK_CSS_Status st;
  switch (e->op) {
  case EDIT_SET: {
    GMARK_CSS_Shorthand_Result sr;
    st = gmark_css_block_set(block, e->value, e->important, change, &sr);
    if (st == GMARK_CSS_E_UNSUPPORTED && out) {
      out->property = e->id;
      out->detail = sr.detail ? sr.detail : "the value of this property cannot be judged";
    }
    return st;
  }
  case EDIT_SET_CUSTOM:
    return gmark_css_block_set_custom(block, e->name, e->length, e->value, e->important, change);
  case EDIT_REMOVE:
    return gmark_css_block_remove(block, e->id, NULL, 0, change);
  default:
    return gmark_css_block_remove(block, 0, e->name, e->length, change);
  }
}

static bool element_live(const GMARK_CSSOM_Decl * d) {
  return d->owner_kind == GMARK_CSSOM_DECL_ELEMENT && !d->detached;
}

/// The start of a mutator, in the order the steps come: the library's checks, the read-only check ("If the readonly flag is set, then throw a
/// NoModificationAllowedError"), the owner's, and the validation of an element's attribute.
static GMARK_CSS_Status mutate_begin(GMARK_CSSOM_Decl * d, GMARK_CSSOM_Outcome * out) {
  css_core * core = d->obj.core;
  css_outcome_reset(out, core);
  GMARK_CSS_Status st = css_cssom_enter(core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (d->readonly) {
    return GMARK_CSS_E_NO_MODIFICATION;
  }
  if (d->ops && d->ops->prepare) {
    st = d->ops->prepare(d->owner, d);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  return css_decl_validate(d);
}

static int id_cmp(const void * a, const void * b) {
  const GMARK_CSS_Property_Id x = *(const GMARK_CSS_Property_Id *)a;
  const GMARK_CSS_Property_Id y = *(const GMARK_CSS_Property_Id *)b;
  return x < y ? -1 : x > y ? 1 : 0;
}

/// After a change is made: bump the declaration's version, tell the owner, and send the one event.
static void finish_change(GMARK_CSSOM_Decl * d, GMARK_CSS_Property_Id * ids, size_t id_count, const GMARK_CSS_String * customs, size_t custom_count,
    bool attribute_written, GMARK_CSSOM_Outcome * out) {
  css_core * core = d->obj.core;
  d->version++;
  if (id_count > 1) {
    qsort(ids, id_count, sizeof *ids, id_cmp);
  }
  css_cssom_event ev;
  memset(&ev, 0, sizeof ev);
  ev.kind = d->owner_kind == GMARK_CSSOM_DECL_ELEMENT ? GMARK_CSSOM_EVENT_INLINE_STYLE_CHANGED : GMARK_CSSOM_EVENT_DECLARATIONS_CHANGED;
  ev.declaration = d;
  ev.element = d->owner_kind == GMARK_CSSOM_DECL_ELEMENT ? d->element : NULL;
  ev.properties = ids;
  ev.property_count = id_count;
  ev.custom_names = customs;
  ev.custom_count = custom_count;
  ev.attribute_written = attribute_written;
  /* `all` is written as its longhands: the change is "all" when it holds every one of them (the list is sorted) */
  const GMARK_CSS_Property_Id all = gmark_css_registry_find_property(core->registry, "all", 3);
  GMARK_CSS_Property_Info all_info;
  if (all && gmark_css_registry_property_info(core->registry, all, &all_info) && all_info.longhand_count && id_count >= all_info.longhand_count) {
    ev.all_changed = true;
    for (size_t i = 0; i < all_info.longhand_count && ev.all_changed; i++) {
      const GMARK_CSS_Property_Id want = gmark_css_registry_longhand(core->registry, all, i);
      ev.all_changed = bsearch(&want, ids, id_count, sizeof *ids, id_cmp) != NULL;
    }
  }
  if (d->ops && d->ops->commit) {
    d->ops->commit(d->owner, d, &ev);
  }
  if (out) {
    out->kind = GMARK_CSSOM_CHANGED;
    out->attribute_written = attribute_written;
  }
  css_cssom_commit(core, &ev, out);
}

static void ignore(GMARK_CSSOM_Outcome * out, GMARK_CSSOM_Outcome_Kind kind, GMARK_CSS_Property_Id property, const char * detail);

void css_decl_finish_change(GMARK_CSSOM_Decl * d, GMARK_CSS_Property_Id * ids, size_t id_count, const GMARK_CSS_String * customs, size_t custom_count, bool attribute_written,
    GMARK_CSSOM_Outcome * out) {
  finish_change(d, ids, id_count, customs, custom_count, attribute_written, out);
}

/// Apply one edit: to the block in place, or for an element-owned declaration to a clone that is written to the attribute first.
static GMARK_CSS_Status apply_edit(GMARK_CSSOM_Decl * d, const edit * e, GMARK_CSSOM_Outcome * out) {
  css_core * core = d->obj.core;
  GMARK_CSS_Block_Change change;
  memset(&change, 0, sizeof change);
  GMARK_CSS_String custom;
  const bool is_custom = e->op == EDIT_SET_CUSTOM || e->op == EDIT_REMOVE_CUSTOM;
  custom.data = e->name;
  custom.length = e->length;
  GMARK_CSS_Status st;
  if (d->typed) {
    /* a typed rule's block: the edit is made on a copy, and kept only if the rule reads again with what the copy says */
    GMARK_CSS_Declaration_Block * copy = NULL;
    st = gmark_css_block_clone(d->block, &copy);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    st = run_edit(copy, e, &change, out);
    if (st != GMARK_CSS_OK || !change.changed) {
      gmark_css_block_free(copy);
      gmark_css_block_change_free(&change);
      return st;
    }
    bool accepted = false;
    st = css_typed_commit_block(d, copy, &accepted, out);
    if (st == GMARK_CSS_OK && accepted) {
      finish_change(d, change.ids, change.count, is_custom ? &custom : NULL, is_custom ? 1 : 0, false, out);
    }
    else if (st == GMARK_CSS_OK) {
      ignore(out, GMARK_CSSOM_IGNORED_INVALID_VALUE, e->id, "the rule does not take this declaration");
    }
    gmark_css_block_change_free(&change);
    return st;
  }
  if (!element_live(d)) {
    st = run_edit(d->block, e, &change, out);
    if (st == GMARK_CSS_OK && change.changed) {
      finish_change(d, change.ids, change.count, is_custom ? &custom : NULL, is_custom ? 1 : 0, false, out);
    }
    gmark_css_block_change_free(&change);
    return st;
  }
  GMARK_CSS_Declaration_Block * work = NULL;
  st = gmark_css_block_clone(d->block, &work);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = run_edit(work, e, &change, out);
  if (st != GMARK_CSS_OK || !change.changed) {
    gmark_css_block_free(work);
    gmark_css_block_change_free(&change);
    return st;
  }
  tbuf text;
  tb_init(&text, &core->alloc);
  st = css_block_text(work, &text);
  if (st == GMARK_CSS_OK && text.len > core->config.max_output_bytes) {
    st = GMARK_CSS_E_LIMIT_OUTPUT;
  }
  bool written = false;
  GMARK_CSS_Declaration_Block * old = d->block;
  if (st == GMARK_CSS_OK) {
    st = css_decl_write_attribute(d, text.data ? text.data : "", text.len, &written);
  }
  tb_free(&text);
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(work);
    gmark_css_block_change_free(&change);
    return st;
  }
  d->block = work;
  gmark_css_block_free(old);
  finish_change(d, change.ids, change.count, is_custom ? &custom : NULL, is_custom ? 1 : 0, written, out);
  gmark_css_block_change_free(&change);
  return GMARK_CSS_OK;
}

static bool ascii_ci_important(const char * s, size_t n) {
  static const char word[] = "important";
  if (n != 9) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (c >= 'A' && c <= 'Z') {
      c = (char)(c - 'A' + 'a');
    }
    if (c != word[i]) {
      return false;
    }
  }
  return true;
}

static void ignore(GMARK_CSSOM_Outcome * out, GMARK_CSSOM_Outcome_Kind kind, GMARK_CSS_Property_Id property, const char * detail) {
  if (out) {
    out->kind = kind;
    out->property = property;
    out->detail = detail;
  }
}

/// removeProperty after the start of the mutator: "Let value be the return value of invoking getPropertyValue() with property as argument. Let removed be false. ... If removed
/// is true, update style attribute for the CSS declaration block. Return value."
static GMARK_CSS_Status remove_after_begin(GMARK_CSSOM_Decl * decl, const pref * p, char ** old_value, size_t * old_length, GMARK_CSSOM_Outcome * out) {
  css_core * core = decl->obj.core;
  char * value = NULL;
  size_t value_length = 0;
  GMARK_CSS_Status st = value_of(decl, p, &value, &value_length);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (p->known) {
    edit e;
    memset(&e, 0, sizeof e);
    e.op = p->custom ? EDIT_REMOVE_CUSTOM : EDIT_REMOVE;
    e.id = p->id;
    e.name = p->name;
    e.length = p->length;
    st = apply_edit(decl, &e, out);
  }
  if (st != GMARK_CSS_OK || !old_value) {
    gmark_cssom_buffer_free(&core->alloc, value);
    return st;
  }
  *old_value = value;
  if (old_length) {
    *old_length = value_length;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_decl_remove_property(GMARK_CSSOM_Decl * decl, const char * name, size_t name_length, char ** old_value, size_t * old_length,
    GMARK_CSSOM_Outcome * outcome) {
  GMARK_CSSOM_Outcome local;
  GMARK_CSSOM_Outcome * out = outcome ? outcome : &local;
  if (!decl || (!name && name_length)) {
    return GMARK_CSS_E_INVALID;
  }
  /* "1. If the readonly flag is set, then throw a NoModificationAllowedError exception. 2. If property is not a custom property, let property be property converted to ASCII lowercase." */
  GMARK_CSS_Status st = mutate_begin(decl, out);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (css_typed_is_descriptor(decl, name, name_length)) {
    char * value = NULL;
    size_t value_length = 0;
    st = gmark_cssom_decl_get_property_value(decl, name, name_length, &value, &value_length);
    if (st == GMARK_CSS_OK) {
      st = css_typed_remove_descriptor(decl, name, name_length, out);
    }
    if (st != GMARK_CSS_OK || !old_value) {
      gmark_cssom_buffer_free(&decl->obj.core->alloc, value);
      return st;
    }
    *old_value = value;
    if (old_length) {
      *old_length = value_length;
    }
    return GMARK_CSS_OK;
  }
  pref p;
  pref_resolve(decl, decl->obj.core, name, name_length, &p);
  return remove_after_begin(decl, &p, old_value, old_length, out);
}

GMARK_CSS_Status gmark_cssom_decl_set_property(GMARK_CSSOM_Decl * decl, const char * name, size_t name_length, const char * value, size_t value_length,
    const char * priority, size_t priority_length, GMARK_CSSOM_Outcome * outcome) {
  return css_decl_set_property_as(decl, name, name_length, value, value_length, priority, priority_length, false, outcome);
}

GMARK_CSS_Status css_decl_set_property_as(GMARK_CSSOM_Decl * decl, const char * name, size_t name_length, const char * value, size_t value_length,
    const char * priority, size_t priority_length, bool authored, GMARK_CSSOM_Outcome * outcome) {
  GMARK_CSSOM_Outcome local;
  GMARK_CSSOM_Outcome * out = outcome ? outcome : &local;
  if (!decl || (!name && name_length) || (!value && value_length) || (!priority && priority_length)) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = decl->obj.core;
  /* 1. "If the readonly flag is set, then throw a NoModificationAllowedError exception." */
  GMARK_CSS_Status st = mutate_begin(decl, out);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  /* 2. "If property is not a custom property: let property be property converted to ASCII lowercase. If property is not a case-sensitive match for a supported CSS
        property, then return." */
  if (css_typed_is_descriptor(decl, name, name_length)) {
    if (value_length == 0) {
      return css_typed_remove_descriptor(decl, name, name_length, out);
    }
    if (priority_length != 0 && !ascii_ci_important(priority, priority_length)) {
      ignore(out, GMARK_CSSOM_IGNORED_BAD_PRIORITY, 0, "the priority is neither empty nor important");
      return GMARK_CSS_OK;
    }
    if (value_length > core->config.max_input_bytes) {
      return GMARK_CSS_E_LIMIT_INPUT;
    }
    return css_typed_set_descriptor(decl, name, name_length, value, value_length, priority_length != 0, out);
  }
  pref p;
  pref_resolve(decl, core, name, name_length, &p);
  if (!p.known) {
    ignore(out, GMARK_CSSOM_IGNORED_UNKNOWN_PROPERTY, 0, "not a supported property");
    return GMARK_CSS_OK;
  }
  /* 3. "If value is the empty string, invoke removeProperty() with property as argument and return." */
  if (value_length == 0) {
    return remove_after_begin(decl, &p, NULL, NULL, out);
  }
  /* 4. "If priority is not the empty string and is not an ASCII case-insensitive match for the string "important", then return." */
  if (priority_length != 0 && !ascii_ci_important(priority, priority_length)) {
    ignore(out, GMARK_CSSOM_IGNORED_BAD_PRIORITY, p.id, "the priority is neither empty nor important");
    return GMARK_CSS_OK;
  }
  if (value_length > core->config.max_input_bytes) {
    return GMARK_CSS_E_LIMIT_INPUT;
  }
  /* 5. "Let component value list be the result of parsing value for property property." 6. "If component value list is null, then return." (An invalid value, a
        value that holds `!important`, which the grammar of no property accepts.) */
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &core->alloc;
  po.quirks = decl->owner_kind == GMARK_CSSOM_DECL_ELEMENT && core->config.quirks;
  GMARK_CSS_Property_Value pv;
  /* the `result` descriptor of a CSSFunctionDescriptors is parsed as the custom property it is kept as */
  const bool as_result = p.custom && p.length == 6 && memcmp(p.name, "result", 6) == 0;
  st = gmark_css_parse_property_text(core->registry, as_result ? "--result" : p.custom ? p.name : name, as_result ? 8 : p.custom ? p.length : name_length, value, value_length, &po, &pv);
  if (st == GMARK_CSS_E_UNSUPPORTED) {
    out->property = p.id;
    out->detail = "the value of this property cannot be judged";
    gmark_css_property_value_free(&pv);
    return st;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_property_value_free(&pv);
    return st;
  }
  if (pv.outcome == GMARK_CSS_PROP_RESULT_UNKNOWN || pv.outcome == GMARK_CSS_PROP_RESULT_INVALID) {
    const bool unknown = pv.outcome == GMARK_CSS_PROP_RESULT_UNKNOWN;
    gmark_css_property_value_free(&pv);
    ignore(out, unknown ? GMARK_CSSOM_IGNORED_UNKNOWN_PROPERTY : GMARK_CSSOM_IGNORED_INVALID_VALUE, p.id,
        unknown ? "not a supported property" : "the value is not valid for the property");
    return GMARK_CSS_OK;
  }
  /* 7. onwards: "Let updated be false" ... set a CSS declaration for the property, or for each longhand of a shorthand. */
  if (authored && pv.set && !p.shorthand && !p.custom && pv.outcome == GMARK_CSS_PROP_RESULT_VALID) {
    pv.set->authored = true;
  }
  edit e;
  memset(&e, 0, sizeof e);
  e.op = p.custom ? EDIT_SET_CUSTOM : EDIT_SET;
  e.value = &pv;
  e.important = priority_length != 0;
  e.id = p.id;
  e.name = p.name;
  e.length = p.length;
  st = apply_edit(decl, &e, out);
  gmark_css_property_value_free(&pv);
  return st;
}

/// Whether two blocks list the same properties in the same order. A complete shorthand is written the same whatever the order of its longhands, so the text cannot tell.
static bool same_item_order(const GMARK_CSS_Declaration_Block * a, const GMARK_CSS_Declaration_Block * b) {
  size_t i = 0, j = 0;
  for (;;) {
    while (i < a->count && a->items[i].dead) {
      i++;
    }
    while (j < b->count && b->items[j].dead) {
      j++;
    }
    if (i == a->count || j == b->count) {
      return i == a->count && j == b->count;
    }
    const blk_item * x = &a->items[i];
    const blk_item * y = &b->items[j];
    if (x->property != y->property || x->custom_length != y->custom_length || (x->custom_length && memcmp(x->custom_name, y->custom_name, x->custom_length) != 0)) {
      return false;
    }
    i++;
    j++;
  }
}

GMARK_CSS_Status gmark_cssom_decl_set_css_text(GMARK_CSSOM_Decl * decl, const char * text, size_t length, GMARK_CSSOM_Outcome * outcome) {
  GMARK_CSSOM_Outcome local;
  GMARK_CSSOM_Outcome * out = outcome ? outcome : &local;
  if (!decl || (!text && length)) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = decl->obj.core;
  /* "1. If the readonly flag is set, then throw a NoModificationAllowedError exception." */
  GMARK_CSS_Status st = mutate_begin(decl, out);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (decl->typed) {
    return css_typed_set_css_text(decl, text, length, out);
  }
  /* "2. Empty the declarations. 3. Parse the given value and, if the return value is not the empty list, insert the items in the list into the declarations, in specified order." */
  GMARK_CSS_Declaration_Block * neu = NULL;
  st = parse_block(core, text, length, decl->owner_kind == GMARK_CSSOM_DECL_ELEMENT && core->config.quirks, gmark_cssom_decl_is_function_descriptors(decl), &neu);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  tbuf before, after;
  tb_init(&before, &core->alloc);
  tb_init(&after, &core->alloc);
  css_block_delta diff;
  memset(&diff, 0, sizeof diff);
  bool have_diff = false;
  /* what changed is asked of the values, with every digit, and not of the text that is shown, which `1.2345671px` and `1.2345674px` share */
  tbuf now;
  tb_init(&now, &core->alloc);
  css_exact_numbers_enter();
  st = css_block_text(decl->block, &before);
  if (st == GMARK_CSS_OK) {
    st = css_block_text(neu, &now);
  }
  css_exact_numbers_leave();
  if (st == GMARK_CSS_OK) {
    st = css_block_text(neu, &after);
  }
  if (st == GMARK_CSS_OK && (before.len > core->config.max_output_bytes || after.len > core->config.max_output_bytes)) {
    st = GMARK_CSS_E_LIMIT_OUTPUT;
  }
  const bool changed = st == GMARK_CSS_OK && (before.len != now.len || (now.len && memcmp(before.data, now.data, now.len) != 0));
  tb_free(&now);
  if (st == GMARK_CSS_OK && changed) {
    st = css_block_diff(decl->block, neu, &diff);
    have_diff = st == GMARK_CSS_OK;
  }
  bool written = false;
  if (st == GMARK_CSS_OK && element_live(decl)) {
    /* "4. Update style attribute for the CSS declaration block." Unconditional: also for text that changes nothing. */
    st = css_decl_write_attribute(decl, after.data ? after.data : "", after.len, &written);
  }
  tb_free(&before);
  tb_free(&after);
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(neu);
    if (have_diff) {
      css_block_diff_free(&diff);
    }
    return st;
  }
  if (!changed) {
    out->attribute_written = written;
    if (!same_item_order(decl->block, neu)) {
      /* the same text, a different order of the longhands of a shorthand: item(i) shows it, no property's value changed, so no event */
      GMARK_CSS_Declaration_Block * old = decl->block;
      decl->block = neu;
      gmark_css_block_free(old);
      return GMARK_CSS_OK;
    }
    gmark_css_block_free(neu);
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Declaration_Block * old = decl->block;
  decl->block = neu;
  /* the names of the custom properties in the event point into the old block and the new: the old one outlives the delivery */
  finish_change(decl, diff.ids, diff.id_count, diff.customs, diff.custom_count, written, out);
  gmark_css_block_free(old);
  css_block_diff_free(&diff);
  return GMARK_CSS_OK;
}

/* ---- the dump ------------------------------------------------------------------------------------------------------------------------------------- */

static const char * const owner_names[] = {"free", "rule", "element", "computed"};

static GMARK_CSS_Status put(const GMARK_Tree_Sink * sink, const char * s, size_t n) {
  return n == 0 || sink->write(sink->user, s, n) == GMARK_TREE_OK ? GMARK_CSS_OK : GMARK_CSS_E_WRITE;
}

static GMARK_CSS_Status puts_(const GMARK_Tree_Sink * sink, const char * s) {
  return put(sink, s, strlen(s));
}

/// A number in decimal, without the host's formatting.
static GMARK_CSS_Status put_u64(const GMARK_Tree_Sink * sink, uint64_t v) {
  char b[24];
  size_t n = sizeof b;
  do {
    b[--n] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  return put(sink, b + n, sizeof b - n);
}

static GMARK_CSS_Status decl_dump_walk(const GMARK_CSSOM_Decl * decl, const GMARK_Tree_Sink * sink) {
  css_core * core = decl->obj.core;
  GMARK_CSS_Status st = puts_(sink, "cssom-decl 1\nowner ");
  if (st == GMARK_CSS_OK) {
    st = puts_(sink, owner_names[decl->owner_kind]);
  }
  if (st == GMARK_CSS_OK) {
    st = puts_(sink, decl->readonly ? "\nreadonly 1\nversion " : "\nreadonly 0\nversion ");
  }
  if (st == GMARK_CSS_OK) {
    st = put_u64(sink, decl->version);
  }
  if (st == GMARK_CSS_OK) {
    st = puts_(sink, "\ndeclarations ");
  }
  if (st == GMARK_CSS_OK) {
    st = put_u64(sink, (uint64_t)gmark_css_block_count(decl->block));
  }
  if (st == GMARK_CSS_OK) {
    st = puts_(sink, "\n");
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < gmark_css_block_count(decl->block); i++) {
    GMARK_CSS_Declaration_Item it;
    gmark_css_block_item(decl->block, i, &it);
    GMARK_CSS_Property_Info info;
    gmark_css_registry_property_info(core->registry, it.property, &info);
    static const char * const outcomes[] = {"unknown", "valid", "wide", "pending", "invalid"};
    bool refused = false;   /* a resolved value that was not made is not written */
    for (size_t j = 0; decl->comp && !it.custom_name.data && j < decl->comp->nrefused; j++) {
      refused = refused || decl->comp->refused[j].id == it.property;
    }
    const char * outcome_name = refused ? "refused" : it.opaque ? "opaque" : outcomes[it.outcome];
    st = puts_(sink, "decl ");
    if (st == GMARK_CSS_OK) {
      st = it.custom_name.data ? put(sink, it.custom_name.data, it.custom_name.length) : put(sink, info.name, info.name_length);
    }
    if (st == GMARK_CSS_OK) {
      st = puts_(sink, it.important ? " important " : " normal ");
    }
    if (st == GMARK_CSS_OK) {
      st = puts_(sink, outcome_name);
    }
    if (st == GMARK_CSS_OK) {
      st = puts_(sink, " ");
    }
    char * v = NULL;
    size_t n = 0;
    if (st == GMARK_CSS_OK && !refused) {
      st = item_value_text(core, &it, &v, &n);
    }
    if (st == GMARK_CSS_OK) {
      st = put(sink, v, n);
      gmark_cssom_buffer_free(&core->alloc, v);
    }
    if (st == GMARK_CSS_OK) {
      st = puts_(sink, "\n");
    }
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < decl->ndescs; i++) {
    st = puts_(sink, "desc ");
    if (st == GMARK_CSS_OK) {
      st = put(sink, decl->descs[i].name, decl->descs[i].name_length);
    }
    if (st == GMARK_CSS_OK) {
      st = puts_(sink, decl->descs[i].important ? " important " : " normal ");
    }
    if (st == GMARK_CSS_OK) {
      st = put(sink, decl->descs[i].text, decl->descs[i].text_length);
    }
    if (st == GMARK_CSS_OK) {
      st = puts_(sink, "\n");
    }
  }
  if (st == GMARK_CSS_OK) {
    tbuf b;
    tb_init(&b, &core->alloc);
    /* the text of the block without the values that were not made */
    GMARK_CSS_Declaration_Block * made = NULL;
    if (decl->comp && decl->comp->nrefused) {
      st = gmark_css_block_clone(decl->block, &made);
      for (size_t j = 0; st == GMARK_CSS_OK && j < decl->comp->nrefused; j++) {
        st = gmark_css_block_remove(made, decl->comp->refused[j].id, NULL, 0, NULL);
      }
    }
    if (st == GMARK_CSS_OK) {
      st = css_block_text(made ? made : decl->block, &b);
    }
    gmark_css_block_free(made);
    if (st == GMARK_CSS_OK) {
      st = css_typed_desc_text(decl, &b);
    }
    if (st == GMARK_CSS_OK) {
      st = puts_(sink, "cssText ");
    }
    if (st == GMARK_CSS_OK) {
      st = put(sink, b.data, b.len);
    }
    if (st == GMARK_CSS_OK) {
      st = puts_(sink, "\n");
    }
    tb_free(&b);
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_decl_dump(const GMARK_CSSOM_Decl * decl, const GMARK_Tree_Sink * sink) {
  if (!decl || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  /* the sink is the caller's code, run in the middle of a walk over the declarations: a mutation from it is refused, as from any callback */
  css_core * core = decl->obj.core;
  core->in_callback++;
  const GMARK_CSS_Status st = decl_dump_walk(decl, sink);
  core->in_callback--;
  return st;
}

typedef struct {
  GSEC_Sha256 ctx;
  bool failed;
} hasher;

static GMARK_Tree_Status hash_write(void * user, const char * data, size_t n) {
  hasher * h = user;
  if (gsec_sha256_update(&h->ctx, data, n) != GSEC_OK) {
    h->failed = true;
    return GMARK_TREE_E_OOM;
  }
  return GMARK_TREE_OK;
}

GMARK_CSS_Status gmark_cssom_decl_hash(const GMARK_CSSOM_Decl * decl, unsigned char hash[GMARK_CSSOM_HASH_LENGTH]) {
  if (!decl || !hash) {
    return GMARK_CSS_E_INVALID;
  }
  hasher h;
  h.failed = false;
  if (gsec_sha256_init(&h.ctx) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  GMARK_Tree_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = &h;
  sink.write = hash_write;
  const GMARK_CSS_Status st = gmark_cssom_decl_dump(decl, &sink);
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_WRITE ? GMARK_CSS_E_INTERNAL : st;
  }
  if (gsec_sha256_final(&h.ctx, hash) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  return GMARK_CSS_OK;
}
