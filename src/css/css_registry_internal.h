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
 * What css_property.c needs of the registry beyond its public header. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_REGISTRY_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_REGISTRY_INTERNAL_H

#include <ghoti.io/cutil/atomic.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_registry.h>

#include "css_creg.h"

/**
 * @brief The compiled grammar of a property (an alias's target's), compiling it first if need be.
 *
 * @param state Receives the state (GMARK_CSS_GRAMMAR_OK when `compiled` is set).
 * @param compiled Receives the grammar, or NULL when there is none to match.
 * @param grammar_result NULL, or receives the report of the compile.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (an id the registry does not have); GMARK_CSS_E_OOM.
 */
GMARK_CSS_Status css_registry_property_compiled(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id id,
    GMARK_CSS_Grammar_State * state, const GMARK_CSS_Compiled ** compiled, GMARK_CSS_Grammar_Result * grammar_result);

/** @brief As css_registry_property_compiled(), for a descriptor of the generated layer. */
GMARK_CSS_Status css_registry_descriptor_compiled(const GMARK_CSS_Registry * registry, GMARK_CSS_Descriptor_Id id,
    GMARK_CSS_Grammar_State * state, const GMARK_CSS_Compiled ** compiled, GMARK_CSS_Grammar_Result * grammar_result);

/** @brief The grammar `<declaration-value>?` compiled, which a value with a substitution function in it is matched against. */
GMARK_CSS_Status css_registry_pending_grammar(const GMARK_CSS_Registry * registry, const GMARK_CSS_Compiled ** compiled);

/**
 * @brief Whether a grammar reference resolves to a definition (and that definition can be parsed): the registry's pin first, then the
 *   function types, in the scope of a property (0 for none). The native types of the engine are not asked.
 */
bool css_registry_resolvable(const GMARK_CSS_Registry * registry, GMARK_CSS_Ref_Kind kind, const char * name, size_t length,
    GMARK_CSS_Property_Id scope);

/** @brief Units of work the registrations (and the lookups made through css_registry_find_counted()) have done: hash probes, binary search
 *  steps, and the bytes of names hashed, folded and copied. For the quadratic-nesting suite, which holds it to a ratio. */
size_t css_registry_work(const GMARK_CSS_Registry * registry);

/** @brief gmark_css_registry_find_property() of a name the pinned tables have, for code that asks again for every
 * element: the id is found once and kept in `*kept` (zero-initialised, one for each name). A registry with entries or
 * overrides of its caller's own, under which a name may mean something else, is searched each time. */
GMARK_CSS_Property_Id css_registry_find_builtin(const GMARK_CSS_Registry * registry, const char * name, size_t length,
    GCU_Atomic_Int * kept);

/** @brief gmark_css_registry_find_property() that adds its work to `*work`. */
GMARK_CSS_Property_Id css_registry_find_counted(const GMARK_CSS_Registry * registry, const char * name, size_t length, size_t * work);

/** @brief The allocator the registry was made with (a copy lives in the registry). */
const GMARK_Allocator * css_registry_allocator(const GMARK_CSS_Registry * registry);

/** @brief The match options the registry validates under (allocator unset). */
const GMARK_CSS_Match_Options * css_registry_match_options(const GMARK_CSS_Registry * registry);


/**
 * @brief Make a custom property registration, validated as CSS.registerProperty() validates (see gmark_css_registry_register_custom()), without adding it to the
 *   registry. `syntax` NULL is `*`; `initial` NULL is none (the guaranteed-invalid value, whatever the syntax). The name is checked as a custom property name string; a caller that has a dashed identifier has one.
 *   The grammars are compiled under the registry's resolver.
 */
GMARK_CSS_Status css_registry_make_creg(const GMARK_CSS_Registry * registry, const char * name, size_t name_length, const char * syntax, size_t syntax_length,
    bool inherits, const char * initial, size_t initial_length, css_creg ** out, GMARK_CSS_Registry_Result * result, css_creg_why * why);

/** @brief The registration of the caller with this name, or NULL. `work` (may be NULL) counts the probes. */
const css_creg * css_registry_find_creg(const GMARK_CSS_Registry * registry, const char * name, size_t length, size_t * work);

/** @brief The `index`th registration of the caller (in the order they were made), or NULL. */
const css_creg * css_registry_creg_at(const GMARK_CSS_Registry * registry, size_t index);


/**
 * @brief Compile a syntax string for matching (every type component, under the registry's resolver), outside any registration. GMARK_CSS_E_GRAMMAR when the text
 *   is not a syntax string; GMARK_CSS_E_OOM; GMARK_CSS_E_INTERNAL when a component does not compile.
 */
GMARK_CSS_Status css_registry_compile_syntax(const GMARK_CSS_Registry * registry, const char * text, size_t length, css_compiled_syntax ** out);

#endif /* GHOTI_IO_GMARK_SRC_CSS_CSS_REGISTRY_INTERNAL_H */
