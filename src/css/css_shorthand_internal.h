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
 * What the shorthand files share: the declaration block, the text buffer, the exact writing of a typed value (every number as the shortest
 * digits that read back, not the six CSSOM's text shows, because a longhand made from a shorthand's text must keep what was written), and the
 * parse of a longhand's text. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_SHORTHAND_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_SHORTHAND_INTERNAL_H

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_shorthand.h>
#include <ghoti.io/markup/macros.h>

#include "css_compute_tables.h"
#include "css_internal.h"
#include "css_pending.h"
#include "css_property_canon.h"
#include "css_registry_internal.h"
#include "css_tables.h"
#include "css_value_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// A growable text buffer.
typedef struct {
  GMARK_Allocator alloc;
  char * data;
  size_t len, cap;
  bool oom;
} tbuf;

void tb_init(tbuf * b, const GMARK_Allocator * alloc);
bool tb_put(tbuf * b, const char * s, size_t n);
bool tb_puts(tbuf * b, const char * s);
/// The text, NUL-terminated and owned by the caller afterward; the buffer is empty again.
char * tb_take(tbuf * b, size_t * len);
void tb_free(tbuf * b);

/// Write a typed value as CSS text, exactly: numbers are the shortest digits that read back. False on memory.
bool css_exact_text(tbuf * b, const GMARK_CSS_Value * v);

/// A number written exactly (at least 64 bytes of `out`); returns the length.
size_t css_exact_number(double v, char * out);

/// An exact scope: while one is open on the calling thread, css_cssom_number() writes the shortest digits that read back to the same value (nothing is rounded; an exponent for a value
/// below 1e-6 or from 1e21), and the canonical rewriting of a percentage as a number (css_property_canon.c) rounds nothing. It is the text a value is *kept* in (the cascade's reading of
/// an element's inline declaration, cssom_inline.c) and not the text CSSOM shows (`cssText`, the `style` attribute). Scopes nest; every enter has a leave.
GMARK_INTERNAL_API void css_exact_numbers_enter(void);
GMARK_INTERNAL_API void css_exact_numbers_leave(void);
GMARK_INTERNAL_API bool css_exact_numbers_active(void);

/// Leave every scope that is open, for a text inside of one that is shown after all; the value returned is given to css_exact_numbers_resume().
unsigned css_exact_numbers_suspend(void);
void css_exact_numbers_resume(unsigned depth);

/// The class row of a property in the generated table (css_compute.c), following an override to the property of the same name in the pin.
const css_tbl_compute * css_compute_row(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id id, GMARK_CSS_Property_Id * generated_id);

/// The block's item.
typedef struct {
  GMARK_CSS_Property_Id property;
  char * custom_name;
  size_t custom_length;
  bool important;
  bool opaque;                 ///< A declaration kept as written (gmark_css_block_set_opaque()): `raw` holds the value; `set` is NULL.
  GMARK_CSS_Property_Outcome outcome;
  GMARK_CSS_Wide_Keyword wide;
  GMARK_CSS_Value_Set * set;   ///< Retained.
  GMARK_CSS_Property_Id shorthand;
  size_t declaration;
  uint32_t context;            ///< The tree scope whose names the declaration refers to (GMARK_CSS_Declaration_Item::context).
  uint32_t base;               ///< The number + 1 of its base URL in the block's `bases`; 0 for none.
  char * raw;                  ///< Opaque: the value text (NUL-terminated).
  size_t raw_length;
  bool tainted;                ///< A custom property declared with an attr()-tainted value (css_block_mark_last_tainted()): its computed value is tainted as a whole, as if an attr() had made it.
  bool computed;               ///< The value is a computed value already (css_block_mark_last_computed()): it is taken as it is.
  uint16_t assumed;            ///< The assumed metrics (GMARK_CSS_Assumed_Metric) behind a value an animation or a transition made (css_block_mark_last_assumed()); 0 for a declaration.
  bool hint;                   ///< The winner is a presentational hint's declaration (css_block_mark_last_hint()).
  bool fragment;               ///< The winner is a declaration of the fragment box the block is of (css_block_mark_last_fragment()).
  bool dead;                   ///< Removed (gmark_css_block_remove()): a slot that every reader skips until the next compaction. Its set and name are released.
  size_t prev;                 ///< With the index: the slot + 1 of the previous item of the same property or custom name (0: none); the chain is what a removal kills whole.
} blk_item;

struct GMARK_CSS_Declaration_Block {
  const GMARK_CSS_Registry * registry;
  GMARK_Allocator alloc;
  GMARK_CSS_Declaration_Options options;
  blk_item * items;
  size_t count, cap;           ///< Slots used (live and dead) and allocated.
  size_t live;                 ///< Slots that are not dead: what gmark_css_block_count() answers.
  size_t next_declaration;
  char ** bases;               ///< The base URLs of the declarations (GMARK_CSS_Declaration_Item::base_url), each once where equal ones come one after another.
  size_t nbases;
  uint32_t tree_context;       ///< The context of the tree scope the element the block is for is in (css_block_set_tree_context()); 0 for the document's.
  const GMARK_CSS_Computed_Style * fragment_element; ///< The style of the element itself, for the block of one of its fragment boxes (css_block_set_fragment_element()). Borrowed.
  bool html_table;             ///< The block is of an HTML `table` element (css_block_set_html_table()).
  /* The index (css_block.c): open addressing over the property id, or the case-sensitive name of a custom property, to the last item of that key. It is built by the first
     operation that needs it (set, remove, find on a mutable block) and kept from then on, so a block that only adds and is read (the cascade's) pays nothing for it. */
  size_t * index;              ///< NULL, or `index_cap` entries: 0 empty, SIZE_MAX a tombstone, else the slot + 1 of the last item of a key.
  size_t index_cap;            ///< A power of two.
  size_t index_used;           ///< Entries that are not empty (tombstones included).
  size_t index_tombs;          ///< Tombstones.
  uint32_t * covered;          ///< NULL, or one count per property id: the live opaque shorthands whose longhands include it (built by the first opaque shorthand).
  size_t opaque_shorthands;    ///< Live opaque items whose property is a shorthand.
  uint64_t probes;             ///< Entries looked at by the index since the block was made (the counter the cost tests assert).
  bool parse_mode;             ///< The block is being built from a parsed list of declarations (css_decl_block_from_declarations): a later declaration of a property **removes** the earlier one and is appended
                               ///< (both browsers write `color:red;margin:1px;color:blue` as `margin: 1px; color: blue;`), where setProperty() replaces in place. An important one is still kept.
};

/// A mutable block's items as css_block.c keeps them, for the writer of cssText and the shorthand text: slot `i` is dead when `b->items[i].dead`.
/// The properties and custom names a shorthand sets (its longhands and the properties it resets, nested shorthands followed); false when there are more than `cap`.
/// Squeeze out the slots that removals left dead (the order of the rest is kept). Nothing is allocated.
void css_block_compact(GMARK_CSS_Declaration_Block * block);

/// Make room in a new, empty block for exactly @p n declarations, for a caller that knows how many come: growing by doubling holds up to twice as many.
GMARK_CSS_Status css_block_room(GMARK_CSS_Declaration_Block * block, size_t n);
/// The block's cssText into a buffer (css_shorthand_serialize.c).
GMARK_CSS_Status css_block_text(const GMARK_CSS_Declaration_Block * block, tbuf * out);
/// css_block_text() that also notes the longhands it writes with no value (css_pending.h). `list` may be NULL.
GMARK_CSS_Status css_block_text_pending(const GMARK_CSS_Declaration_Block * block, tbuf * out, css_lost_list * list);

/// gmark_css_block_set() and _set_custom() with the rule of a list of declarations: `keep_important` leaves an important declaration of the property alone when the new one is not.
GMARK_CSS_Status css_block_set_ex(GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Property_Value * value, bool important, bool keep_important,
    GMARK_CSS_Block_Change * change, GMARK_CSS_Shorthand_Result * result);
GMARK_CSS_Status css_block_set_custom_ex(GMARK_CSS_Declaration_Block * block, const char * name, size_t name_length, const GMARK_CSS_Property_Value * value,
    bool important, bool keep_important, GMARK_CSS_Block_Change * change);
/// gmark_css_block_set_opaque() with the rule of a list of declarations: `keep_important` leaves an important declaration of the property alone when the new one is not.
GMARK_CSS_Status css_block_set_opaque_ex(GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id property, const char * raw, size_t raw_length, bool important,
    bool keep_important, GMARK_CSS_Block_Change * change);
/// Build the block's index now (the first operation that needs it does anyway): the only step of a find that can fail.
GMARK_CSS_Status css_block_prepare(GMARK_CSS_Declaration_Block * block);

/// How two blocks differ, declaration by declaration: the longhands (ascending by id, without repeats) and custom properties (ascending by name) whose last declaration
/// is in one block only or says something else in the other. The custom names point into the blocks' memory.
typedef struct {
  GMARK_Allocator alloc;
  GMARK_CSS_Property_Id * ids;
  size_t id_count;
  GMARK_CSS_String * customs;
  size_t custom_count;
} css_block_delta;
GMARK_CSS_Status css_block_diff(GMARK_CSS_Declaration_Block * from, GMARK_CSS_Declaration_Block * to, css_block_delta * diff);
void css_block_diff_free(css_block_delta * diff);

#define CSS_LEAF_CAP 4096u   ///< Room for the leaves of any shorthand: `all` has about 600 and the properties the caller registered (a registry with more registered properties than fit makes `all` unusable: expand_one() refuses it, see MAX_LONGHANDS_OF_ONE).

bool css_shorthand_leaves(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id shorthand, GMARK_CSS_Property_Id * out, size_t cap, size_t * n);

/// Parse text as the value of a property. A VALID, WIDE or PENDING outcome fills `pv`; any other (INVALID, UNKNOWN) is OK with that outcome.
GMARK_CSS_Status css_parse_longhand(const GMARK_CSS_Registry * registry, const GMARK_Allocator * alloc, GMARK_CSS_Property_Id property,
    const char * text, size_t length, GMARK_CSS_Property_Value * pv);

/// The serialization of a property's value as CSSOM writes a specified value (the shortest form where the property has a rule for it): a new string.
GMARK_CSS_Status css_item_text(const GMARK_CSS_Registry * registry, const GMARK_Allocator * alloc, GMARK_CSS_Property_Id property,
    GMARK_CSS_Property_Outcome outcome, GMARK_CSS_Wide_Keyword wide, const GMARK_CSS_Value_Set * set, char ** out, size_t * out_len);

/// The initial value text of a property (a shorthand's is NULL).
const char * css_initial_text(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property);

/// css_block_text(), and whether the text says less than the block holds: `*lost` is true when a longhand left pending by a shorthand was written with no value, because the shorthand
/// could not be written (CSSOM; both browsers write the same text). A style made from such a text would not be the block's.
GMARK_CSS_Status css_block_text_lost(const GMARK_CSS_Declaration_Block * block, tbuf * out, bool * lost);

/* ---- system fonts (`font: caption`) ------------------------------------------------------------------------------------------------------------------
 *
 * A system font names values only the platform has, so the shorthand expands at parse time to its longhands (and the properties it resets) as **pending** values of the declaration, as a
 * shorthand that holds var() does: each longhand serializes as the empty string, the shorthand as the keyword, and the values are made when the style is computed, from the environment. */

/// Whether a value set is the pending value of a system font (the text is the keyword and nothing else); `*which` says which. NULL: false.
bool css_system_font_pending(const GMARK_CSS_Value_Set * set, GMARK_CSS_System_Font * which);

/// Whether a parsed value of `font` is a system font keyword.
bool css_system_font_value(const GMARK_CSS_Property_Value * pv, GMARK_CSS_System_Font * which);

/// The longhands of `font` (the reset ones too) for a description of the platform's font; a field of `d` that is zero, and every property no field names, is the keyword `initial`.
/// GMARK_CSS_E_INVALID with `*why` (a static sentence) when a field is out of range or the family is not a `font-family` value.
GMARK_CSS_Status css_system_font_longhands(const GMARK_CSS_Registry * registry, const GMARK_Allocator * alloc, GMARK_CSS_Property_Id font,
    const GMARK_CSS_System_Font_Description * d, GMARK_CSS_Longhand_List ** out, const char ** why);

/// A PENDING value that holds `text` as it is (css_property.c). The text must tokenize.
GMARK_CSS_Status css_property_pending_text(const GMARK_CSS_Registry * registry, const GMARK_Allocator * alloc, const char * text, size_t length, GMARK_CSS_Property_Value * out);

/// The shorthand text a block's longhands make (css_shorthand_serialize.c): `*out` is a new string, empty when the longhands do not make one.
GMARK_CSS_Status css_block_shorthand_text(const GMARK_CSS_Declaration_Block * block, GMARK_CSS_Property_Id shorthand, bool * all_wide,
    GMARK_CSS_Wide_Keyword * wide, char ** out, size_t * out_len, bool * important, GMARK_CSS_Shorthand_Result * result);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_SHORTHAND_INTERNAL_H
