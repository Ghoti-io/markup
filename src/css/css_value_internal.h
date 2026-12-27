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
 * What the value model's files share: the private part of a value set, and the
 * name test for the arbitrary substitution functions.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_VALUE_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_VALUE_INTERNAL_H

#include <ghoti.io/cutil/atomic.h>
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/macros.h>

#include "css_digest.h"
#include "css_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/// A set of typed values and the memory they live in.
/// A prefix an `@namespace` rule binds, both NUL-terminated.
typedef struct css_set_prefix {
  const char * prefix;
  const char * uri;
} css_set_prefix;

/// The prefixes of the sheet a declared value is from, kept in the set's arena for `attr()`, which names an attribute's namespace by prefix when the value is computed.
typedef struct css_set_namespaces {
  size_t count;
  const css_set_prefix * entries;
} css_set_namespaces;

struct GMARK_CSS_Value_Set {
  GMARK_Allocator alloc;           ///< The set itself and its blocks come from this.
  css_arena arena;                 ///< Every value, string and array.
  const GMARK_CSS_Value * root;    ///< The root value, or NULL.
  size_t count;                    ///< Values in all.
  GCU_Atomic_Int refs;             ///< Owners: 1 when made; gmark_css_value_set_free() releases one.
  GMARK_CSS_Value_Set ** deps;     ///< Sets this one keeps alive because its values point into them (each retained once); NULL if none.
  size_t ndeps;                    ///< Their number.
  size_t depcap;                   ///< Allocated entries of `deps`.
  const GMARK_CSS_Value_Set ** depidx; ///< An open-addressed index of `deps` (a power-of-two table, NULL for an empty slot), so that the "each retained once" check stays constant time when a value depends on many sets; NULL while `deps` is short enough to scan.
  size_t depidxcap;                ///< Slots of `depidx`; 0 when there is none.
  css_digest_cache digest;         ///< Of the root as it is written with every digit of its numbers, once a version of a style has asked for it (css_dump.c): nothing changes a set that is in a style.
  GCU_Atomic_Int interned;         ///< A document's table of equal sets holds this one (css_intern.h): it is not looked for again.
  const css_set_namespaces * namespaces; ///< Of a declared value that holds `attr()` or a `|`; NULL where its sheet binds no prefix, and for every other value.
  bool authored;                   ///< The value was set as a Typed OM object (css_typed.h): it is written as it is, without the canonical rewriting of a specified value (css_property_canon.c).
  bool html_align;                 ///< A computed `text-align-all` that an HTML alignment attribute or `center` gave (gmark_css_computed_text_align_from_html()); inheritance keeps the set, and so the mark.
};

/// Mark `v` GMARK_CSS_VFLAG_OMITTABLE when it is a length of zero (a literal one, not a math function).
void css_value_mark_omittable_zero(GMARK_CSS_Value * v);

/// Whether `root` is a list whose last item its serialization leaves out (GMARK_CSS_VFLAG_OMITTABLE): the computed or used value of a property, already in its shortest form, which the
/// rewriting of a specified value (css_property_canon.c) must not complete again.
bool css_value_omits_an_item(const GMARK_CSS_Value * root);

/// A new, empty set with one owner. NULL when the allocator refused.
GMARK_CSS_Value_Set * css_vset_new(const GMARK_Allocator * alloc);

/// Make `set` keep `other` alive for as long as it lives (a value of `set` points into `other`). `other` is retained; the same set is recorded once.
/// False (nothing recorded) when memory ran out.
bool css_vset_depend(GMARK_CSS_Value_Set * set, const GMARK_CSS_Value_Set * other);

/// Whether a function name is var, env or attr (ASCII case-insensitive).
bool css_is_substitution_name(const GMARK_CSS_String * name);

/// Whether every var(), env(), attr() and inherit() in `values`, a dashed function and random-item() meets its argument grammar (Values 5: "If a property value contains one or more arbitrary
/// substitution functions, and all of those functions are themselves syntactically valid according to their argument grammars, the entire value's grammar must be assumed to be valid at parse
/// time"): `*valid` is false when one does not, and the value is not valid at parse time whatever the grammar it would be matched against. Everything else is left to the substitution.
GMARK_CSS_Status css_substitution_syntax(const GMARK_CSS_Component_Value * values, size_t count, const GMARK_Allocator * allocator, bool * valid);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_VALUE_INTERNAL_H
