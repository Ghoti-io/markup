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
 * What the computed-value files share: the context, the style, the state of one computation, the value builder, and the interfaces between the
 * walker over value types (css_compute_value.c), the property algorithms (css_compute_algo.c), the units (css_compute_units.c) and the driver
 * (css_compute.c). Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_COMPUTE_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_COMPUTE_INTERNAL_H

#include <ghoti.io/cutil/atomic.h>
#include <ghoti.io/cutil/mutex.h>
#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/css/css_cascade.h>
#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_logical.h>
#include <ghoti.io/markup/css/css_presentation.h>
#include <ghoti.io/markup/macros.h>

#include <ghoti.io/markup/css/css_custom.h>

#include "css_anim_internal.h"
#include "css_cmap.h"
#include "css_color_compute.h"
#include "css_compute_tables.h"
#include "css_creg.h"
#include "css_html_hints_internal.h"
#include "css_rope.h"

#include "css_internal.h"
#include "css_math_internal.h"
#include "css_registry_internal.h"
#include "css_tables.h"
#include "css_value_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "css_style_range.h"

#ifdef __cplusplus
extern "C" {
#endif

/// Whether a row of a presentation table applies to an element of this namespace and local name (css_presentation.c).
bool css_presentation_applies(const GMARK_CSS_Presentation_Row * row, const char * ns, size_t ns_length, const char * local, size_t local_length);

/* ---- logical properties (css_logical.c) ------------------------------------------------------------------ */

/// What the name of a member of a logical group says: its group's kind, whether it is flow-relative, and its slot (physical) or descriptor (flow-relative:
/// sides 0 block-start, 1 block-end, 2 inline-start, 3 inline-end; corners 0 start-start, 1 start-end, 2 end-start, 3 end-end; axes 0 block, 1 inline).
typedef struct {
  uint8_t kind;     ///< GMARK_CSS_Logical_Kind.
  uint8_t logical;  ///< Flow-relative.
  uint8_t desc;     ///< See above.
  uint8_t slot;     ///< A physical member's slot.
} css_lmember;

/// Read a member's name in its group; false when the group or the name is not one of the rules'.
bool css_logical_describe(const char * group, const char * name, size_t length, css_lmember * out);
/// The slot a member is in this flow.
size_t css_logical_slot_of(const css_lmember * m, const GMARK_CSS_Flow * flow);

/* ---- the value builder ------------------------------------------------------------------------ */

/// A set being made: values go in its arena, sets its values point into are kept alive by it.
typedef struct {
  GMARK_CSS_Value_Set * set;   ///< The set under construction; NULL after css_vb_finish().
  GMARK_Allocator alloc;
  GMARK_CSS_Status status;     ///< OK until something failed (the first failure wins).
  size_t nodes;                ///< Values made.
  size_t max_nodes;            ///< The limit.
} css_vb;

/// Begin a set. False (and `vb->status`) when memory ran out.
bool css_vb_begin(css_vb * vb, const GMARK_Allocator * alloc, size_t max_nodes);
/// One zeroed value of the set's arena, counted against the limit; NULL (with the status) on failure.
GMARK_CSS_Value * css_vb_value(css_vb * vb);
/// An array of `n` zeroed values; NULL (with the status) on failure or past the limit.
GMARK_CSS_Value * css_vb_values(css_vb * vb, size_t n);
/// A NUL-terminated copy of `n` bytes in the arena.
const char * css_vb_str(css_vb * vb, const char * s, size_t n);
/// Keep another set alive for as long as this one lives (a value of this one points into it).
bool css_vb_dep(css_vb * vb, const GMARK_CSS_Value_Set * other);
/// Make the set whole with `root` (a value of its arena, or a value of a set it depends on) and give it up; the builder is spent.
GMARK_CSS_Value_Set * css_vb_finish(css_vb * vb, const GMARK_CSS_Value * root);
/// Release a set that was not finished.
void css_vb_abort(css_vb * vb);
/// Fail the builder.
void css_vb_fail(css_vb * vb, GMARK_CSS_Status status);

/// Fill `v` (zeroed) as a keyword with the given text (not interned: its atom is 0).
void css_v_keyword(css_vb * vb, GMARK_CSS_Value * v, const char * text);
void css_v_number(GMARK_CSS_Value * v, double number);
void css_v_integer(GMARK_CSS_Value * v, double number);
/** The value `v` of a calculation clamped to the range of its slot (the union of ranges when `src` has a `range_set`: the nearest bound, a tie to the higher). */
double css_value_clamp(const GMARK_CSS_Value * src, double v);
void css_v_percentage(GMARK_CSS_Value * v, double number);
/// A percentage whose exact value is `number + remainder` (GMARK_CSS_Value::number_lo): what a calculation that folded to one percentage leaves.
void css_v_percentage_dd(GMARK_CSS_Value * v, double number, double remainder);
void css_v_dimension(GMARK_CSS_Value * v, double number, GMARK_CSS_Unit unit);
/// A list whose children array is `kids` (already in the arena or in a set the builder depends on).
void css_v_list(GMARK_CSS_Value * v, const GMARK_CSS_Value * kids, size_t n, GMARK_CSS_List_Separator sep);
/// A function whose name is `name` (copied) and whose arguments are `kids`.
void css_v_function(css_vb * vb, GMARK_CSS_Value * v, const char * name, const GMARK_CSS_Value * kids, size_t n);

/* ---- the context ------------------------------------------------------------------------------ */

/// The properties the algorithms read by name (their ids in the registry).
enum {
  CSS_P_WRITING_MODE = 0, CSS_P_DIRECTION, CSS_P_TEXT_ORIENTATION, CSS_P_FONT_FAMILY, CSS_P_FONT_STYLE, CSS_P_FONT_WEIGHT,
  CSS_P_FONT_WIDTH, CSS_P_FONT_SYNTHESIS_STYLE, CSS_P_FONT_SIZE, CSS_P_FONT_SIZE_ADJUST, CSS_P_LINE_HEIGHT, CSS_P_FLOAT, CSS_P_POSITION, CSS_P_DISPLAY,
  CSS_P_COLOR, CSS_P_MATH_DEPTH, CSS_P_MATH_STYLE, CSS_P_TEXT_ALIGN_ALL, CSS_P_ALL, CSS_P_UNICODE_BIDI, CSS_P_COLOR_SCHEME, CSS_P_CUSTOM, CSS_P_OVERFLOW_X, CSS_P_OVERFLOW_Y,
  CSS_P_ANIMATION_NAME, CSS_P_CONTENT, CSS_P_BOX_ORIENT, CSS_P_CONTINUE, CSS_P_LIST_STYLE_POSITION, CSS_P_ZOOM, CSS_P_RUBY_POSITION, CSS_P_OVERLAY,
  CSS_P_FORCED_COLOR_ADJUST, CSS_P_TEXT_SHADOW, CSS_P_BACKGROUND_IMAGE, CSS_P_SCROLLBAR_COLOR, CSS_P_ACCENT_COLOR, CSS_P_FONT_VARIANT_EMOJI, CSS_P_CONTAIN, CSS_P_CONTENT_VISIBILITY,
  CSS_P_COUNT
};

/// What the context knows of one property (an index is the id minus one).
typedef struct {
  uint8_t klass;                 ///< GMARK_CSS_Compute_Class.
  uint8_t algo;                  ///< GMARK_CSS_Compute_Algorithm.
  uint8_t flags;                 ///< CSS_TBL_COMPUTE_*.
  bool inherited;                ///< Inherited (for `unset` and for a property without a declaration).
  bool shorthand;                ///< Has longhands (or is `all`).
  bool generated;                ///< From the pin.
  GMARK_CSS_Property_Id alias_of;///< For an alias: the target, followed.
  int32_t group;                 ///< The logical group (index into the context's groups), or -1.
  uint8_t member_kind;           ///< For a group member: 0 physical, 1 flow-relative.
  uint8_t member_slot;           ///< For a physical member: its slot.
  GMARK_CSS_Value_Set * initial; ///< The computed initial value, shared by every style; NULL when `initial_dependent` or there is none.
  GMARK_CSS_Value_Set * initial_spec; ///< The specified initial value (parsed); NULL when the property has none.
  bool initial_dependent;        ///< The computed initial value depends on the element: it is computed for each style.
  bool initial_unit;             ///< The specified initial value has a length in a unit that is the element's own (font-relative or container): the probes do not vary what it is computed against, so its computed initial value is made for each style.
  bool initial_zoom;             ///< The computed initial value depends on the element's effective zoom (a width snapped as a border width): the shared `initial` is the one of an effective zoom of 1, and a style whose effective zoom is another computes its own.
  uint32_t parent_initial;       ///< 1 + the index into a style's `pinit` when the computed initial value depends on the inheritance parent (the probe of a root and the probe of its child differ, or the initial value is `legacy`): every style records it when it computes the property (gmark_css_computed_is_initial()); 0 when it does not.
  const char * name;             ///< The property's name (owned by the registry).
  size_t name_length;
} css_pmeta;

/// A logical property group: its kind, and for each slot the physical property.
typedef struct {
  const char * name;
  GMARK_CSS_Logical_Kind kind;
  size_t nmembers;
  GMARK_CSS_Property_Id members[8];
  GMARK_CSS_Property_Id physical[4];  ///< The physical member of each slot.
  css_lmember described[8];           ///< What the name of each member says (css_logical_describe()), read once when the context is made.
} css_group;

struct GMARK_CSS_Compute_Context {
  GCU_Atomic_Int refs;                      ///< The caller (until gmark_css_compute_context_free()) and every style made with the context: the last of them destroys it.
  const GMARK_CSS_Registry * registry;
  GMARK_Allocator alloc;
  GMARK_CSS_Compute_Options options;
  GMARK_CSS_Environment env;
  size_t nprops;
  css_pmeta * meta;                         ///< `nprops` of them.
  css_group * groups;
  size_t ngroups;
  GMARK_CSS_Property_Id pid[CSS_P_COUNT];   ///< The properties the algorithms read by name; 0 where the registry has none.
  GMARK_CSS_Property_Id * order;            ///< The properties computed first (ids), then all the others.
  size_t norder;
  uint32_t * by_name;                       ///< The properties a style shows (not a shorthand or an alias, nor one that a caller overrode: the name is the override's), as indexes from 0 in the order of their names.
  size_t nby_name;
  css_digest_cache names;                   ///< Of the names of `by_name`, once a version of a style has asked for it.
  size_t nfirst;                            ///< How many of `order` come from the table.
  bool building;                            ///< The initial values are being made (single thread, inside gmark_css_compute_context_new()).
  char * base_url;                          ///< A copy of the environment's base URL, or NULL.
  char * language;                          ///< A copy of the environment's language, or NULL.
  GMARK_CSS_Element_Interface iface;        ///< The caller's tree (options.elements), copied; zeroed when there is none.
  bool has_iface;
  css_html_link_colors link_colors;          ///< The system colors an HTML `body` sets (css_html_hints.h); zeroed unless the CSSOM document that made the context set them.
  struct css_regvals * initial_regvals;     ///< The registered values of a style with no parent and no declaration (shared: a style holds a reference).
  struct css_ereg * regs;                   ///< The registered custom properties in effect, sorted by name (bytes); the caller's win over a stylesheet's.
  size_t nregs;
  GMARK_CSS_Substitute_Options sub;         ///< The limits of substitution, with the defaults applied.
  const GMARK_CSS_Function_Set * functions; ///< The custom functions the context was made with (borrowed), or NULL.
  const GMARK_CSS_At_Property_Set * rules;  ///< The `@property` rules' registrations the context was made with (borrowed), or NULL.
  GCU_MUTEX_T syntax_lock;                  ///< Guards the cache below.
  bool syntax_lock_made;
  size_t syntax_bytes;                      ///< The bytes of the texts in the cache (it holds at most 1 MiB of them, and none longer than 4 KiB).
  css_compiled_syntax ** syntax_cache;      ///< The syntaxes of `attr()` calls seen so far (compiled once, kept for the life of the context; entries never change).
  size_t nsyntax, capsyntax;
  size_t nparent_initial;                   ///< How many properties have a `parent_initial`: the length of every style's `pinit`.
  unsigned char * all_done;                 ///< `nprops` bytes of 1, never written: the `done` of a computation that only asks for one initial value of a finished style (gmark_css_computed_is_initial()).
  GMARK_CSS_Value_Set * content_none;       ///< The value `none` of `content`, made once: ::before and ::after compute a `normal` to it (css_style.c), and parsing it for each style cost a third of a document read.
};

/// Whether property `i` (an index, the id minus one) of a style has a value under the name it has: an overridden generated property does not.
bool css_style_visible(const GMARK_CSS_Computed_Style * style, size_t i);

/// A registered custom property in effect in a context.
typedef struct css_ereg {
  const css_creg * creg;
  GMARK_CSS_Custom_Value * initial;         ///< Its computed initial value (retained); NULL: the guaranteed-invalid value.
} css_ereg;

/// The class row of a property in the generated table, following an override to the property of the same name in the pin; NULL for a caller's own.
const css_tbl_compute * css_compute_row(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id id, GMARK_CSS_Property_Id * generated_id);

/* ---- a style ------------------------------------------------------------------------------------ */

/// What a style remembers of the root of inheritance, for `rem`, `rlh` and the root forms of the metrics.
typedef struct {
  bool valid;                   ///< The style has a root (every style of a chain does; a root's is its own).
  double font_px;               ///< The computed font-size of the root.
  GMARK_CSS_Value_Set * family; ///< Its font-family (retained).
  GMARK_CSS_Value_Set * size_adjust; ///< Its font-size-adjust (retained); NULL until it is computed.
  double weight, width_percent, oblique_degrees;
  GMARK_CSS_Font_Style style;
  bool has_oblique_angle, oblique_only;
  GMARK_CSS_Writing_Mode writing_mode;
  GMARK_CSS_Text_Orientation text_orientation;
  GMARK_CSS_Value_Set * line_height; ///< Its line-height (retained).
  uint16_t size_assumed;        ///< The assumed metrics (GMARK_CSS_Assumed_Metric) behind its font-size.
  uint16_t font_assumed;        ///< Behind the rest of what a metric of its font is asked with (family, weight, width, style, flow).
  uint16_t line_height_assumed; ///< Behind its line-height.
  GMARK_CSS_Color_Scheme scheme; ///< The page's used color scheme: the root's own, which an element that says `normal` uses.
  bool scheme_defaulted;         ///< The page's color scheme was the user agent default (Color Adjust 1: the annotation that the scheme was "defaulted").
  uint8_t forced_colors;         ///< The environment's forced colors mode (GMARK_CSS_Forced_Colors) the style was computed in.
} css_root_info;

/// A diagnostic a style keeps (css_style.h): its name is copied.
typedef struct {
  int kind, source;
  size_t entry;
  char * name_copy;
  size_t name_length;
  size_t offset, length, line, column;
} css_style_diag;


struct GMARK_CSS_Computed_Style {
  const GMARK_CSS_Compute_Context * cc;
  GMARK_Allocator alloc;
  GCU_Atomic_Int refs;                 ///< The owners (atomic: a style is shared by any number of threads).
  GMARK_CSS_Cascaded * cascaded;       ///< The cascade this style was made from (css_style.h), or NULL for a style made from a block.
  css_style_diag * diag;               ///< The kept diagnostics.
  size_t ndiag, diag_total;
  size_t n;                            ///< Properties.
  GMARK_CSS_Value_Set ** vals;         ///< A set (retained) for every property; NULL where none.
  struct css_varray * shared;          ///< Not NULL: `vals` and `pinit` are this array's, shared with other styles (css_intern.h) and never written.
  GMARK_CSS_Value_Set ** pinit;        ///< `npinit` sets (retained; they follow `vals` in the same allocation): for each property whose computed initial value depends on the inheritance parent (css_pmeta::parent_initial) its computed initial value in the context this style computed it in, NULL where none. A style does not keep its parent.
  size_t npinit;
  bool backdrop;                       ///< The style is a `::backdrop`'s: the top layer's changes are made to it as to an element rendered there (css_st_top_layer_styled()).
  bool content_initial_none;           ///< The style is a `::before`, a `::after` or the `::marker` of what is not a list item: the computed initial value of `content` is `none` (css_style.c), not `normal`.
  GMARK_CSS_Flow flow;
  double effective_zoom;                ///< CSS Viewport 1's effective zoom: the computed `zoom` times the inheritance parent's effective zoom (1 until `zoom` is computed; gmark_css_computed_effective_zoom()).
  uint32_t animation_context;          ///< The context of the tree scope whose `@keyframes` the `animation-name` of the style refers to (the declaration's: GMARK_CSS_Declaration_Item::context); 0 when none is declared.
  uint32_t * decl_context;             ///< For each property the context of the tree scope whose tree-scoped names the value refers to (GMARK_CSS_Declaration_Item::context of the declaration that gave it, or its parent's for an inherited value), or NULL while every one is 0 (no shadow tree is involved: nothing is allocated then). `n` entries.
  bool item_container;                 ///< The children of the element are items of a flex or grid container: it is one, or it is `display: contents` and so are its parent's (Display 3: it has no box, its children are its container's items).
  bool inlinifies_children;            ///< The boxes of the element's children are in a ruby box (Ruby 1, box fixup) or a run-in box, or in an inline box that is itself in one (Display 3, 2.7), or the element is `display: contents` and so are its parent's: algo_display() inlinifies a child's `display`.
  uint8_t box_writing_mode;            ///< The `writing-mode` of the box the element's children are directly in: its own, or its parent's box's for `display: contents`. A child whose `writing-mode` differs has a `flow-root` inner display type (Writing Modes 4, 3.2).
  bool annotations_vertical;           ///< A `ruby-text` child is an inter-character annotation, whose computed `writing-mode` is `vertical-rl` (CSS Ruby 1, "ruby-position"): the element's box has `ruby-position: inter-character` and the ruby container of that child is horizontal. A `display: contents` element passes on its parent's.
  bool legacy_clamp;                   ///< `display` was specified `-webkit-box` or `-webkit-inline-box`, the box is vertical (`-webkit-box-orient`) and `continue` is not `normal`, so the computed `display` is `flow-root` or `inline-block` and no longer says what it was (algo_display()).
  GMARK_CSS_Computed_Style * painted; ///< The style to draw with where `:visited` rules give colors (css_visited.h), owned; NULL: this one.
  struct css_cmap * custom;           ///< The unregistered custom properties (css_cmap.h): the parent's map with this element's declarations set, shared with it where nothing is declared.
  struct css_regvals * regvals;       ///< The registered ones (shared with the parent's style, or the context's, until this one declares one): a value for each of the context's `nregs`, NULL for the guaranteed-invalid value. NULL when the context has none.
  css_root_info root;
  uint16_t * assumed;                  ///< For each property the assumed metrics behind its value (bits of GMARK_CSS_Assumed_Metric), or NULL while there is none. `n` entries.
  uint16_t used_color_assumed;         ///< Those behind `used_color`.
  uint16_t custom_absent_assumed;      ///< Those that may have left a custom property of this style or of an ancestor with no value.
  bool custom_marked;                  ///< A custom property of this style or of an ancestor may carry a mark (the values carry their own): false means none does.
  bool forced_adjusted;                ///< Forced colors mode adjusts the element: the environment is in it and the computed `forced-color-adjust` is `auto` (set when `color` is computed).
  GMARK_CSS_Value_Set * used_color;    ///< The used value of `color` (retained): the computed value of it, or, where that is the keyword `currentcolor`, the used value the parent's style has (the initial value at the root, the originating element's for a highlight that inherited the keyword). Set once `color` is computed; never the keyword.
  GMARK_CSS_Value_Set * static_display; ///< The `display` the box would have with `position: static` and `float: none` (retained), where that is not its computed `display`; NULL otherwise (gmark_css_computed_static_display(), css_compute_algo.c).
  GMARK_CSS_Value_Set * hl_color;      ///< A highlight's own `color` as it was specified, when that is a color that holds `currentcolor` inside a function (a mix, a relative color, `light-dark()`) and the style has already resolved it against its originating element: the highlights below inherit this one and resolve it against their own (css_style.c, highlight_inherit()). NULL for every other style.
  GMARK_CSS_Element_Handle element;
  bool quirks;                         ///< The mode it was computed in (gmark_css_compute_style()): a computation made from the style alone (the value of a `style()` query) is in it too.
  css_anim_untimed anim_untimed;       ///< The properties an animation of the element targets and was not sampled for lack of a time (css_anim_sample.c).
  css_anim_untimed anim_applied;       ///< The properties an animation of the element applied a sampled value to (css_anim_sample.c): a transition does not start on them.
};

/* ---- one computation ---------------------------------------------------------------------------- */

/// What the declaration of a shorthand with a function in it came to once its functions were replaced, kept for the longhands that read it.
typedef struct {
  size_t declaration;
  bool invalid;                        ///< The replaced text is not a value of the shorthand (or is guaranteed-invalid).
  GMARK_CSS_Wide_Keyword wide;         ///< A CSS-wide keyword alone.
  GMARK_CSS_Longhand_List * list;      ///< The longhands, when it was a value.
  GMARK_CSS_Longhand_List ** cycle;    ///< `cycle()`: the shorthand expanded for each argument (`ncycle` of them); NULL otherwise.
  size_t ncycle;
  uint16_t assumed;                    ///< The assumed metrics behind what was substituted into it: every longhand that reads it has them.
} css_short_result;

/// A declaration whose functions were replaced and whose value then came to `revert`, `revert-layer` or `revert-rule` ("if a property value, after property replacement, contains only
/// a single CSS-wide keyword, its value is determined as if that keyword were its specified value all along", Values 5). The cascade is over by then, so a computation that was
/// asked to (css_compute_style_rolling()) records the property and goes on with the value invalid, and whoever ran the cascade rolls the declaration back and computes again.
typedef struct {
  GMARK_CSS_Property_Id property;      ///< A longhand, or 0 for a custom property.
  char * name;                         ///< A custom property's name as written (owned); NULL otherwise.
  size_t name_length;
  GMARK_CSS_Wide_Keyword kind;         ///< GMARK_CSS_WIDE_REVERT, GMARK_CSS_WIDE_REVERT_LAYER or GMARK_CSS_WIDE_REVERT_RULE.
} css_roll_request;

typedef struct css_roll_set {
  css_roll_request * v;
  size_t n, cap;
} css_roll_set;

void css_roll_set_free(const GMARK_Allocator * alloc, css_roll_set * set);

typedef struct {
  const GMARK_CSS_Compute_Context * cc;
  const GMARK_CSS_Environment * env;   ///< The environment the values are computed in (the context's, or one in the other color scheme while the initial values are made).
  const GMARK_CSS_Declaration_Block * block;
  const GMARK_CSS_Computed_Style * parent;
  GMARK_CSS_Computed_Style * style;
  GMARK_CSS_Element_Handle element;
  GMARK_CSS_Compute_Result * res;
  unsigned char * done;           ///< Per property: its value is in the style.
  uint32_t * own;                 ///< Per property: the index + 1 of the last declaration of it in the block, or 0.
  uint32_t all_pos;               ///< The index + 1 of the last `all` declaration, or 0.
  int all_state;                  ///< A pending `all`: 0 not yet substituted, 1 invalid at computed-value time, 2 a CSS-wide keyword (all_wide).
  GMARK_CSS_Wide_Keyword all_wide;
  unsigned char * busy;           ///< Per property: its value is being computed (a reference to it from a value it depends on is a cycle).
  css_short_result * shorts;      ///< The shorthands with functions in them that were replaced.
  size_t nshort, capshort;
  struct css_sub * sub;           ///< The substitution state of this element, made when the block holds a custom property or a pending value; else NULL.
  const GMARK_CSS_Element_Interface * iface; ///< The caller's tree for this computation (gmark_css_compute_element()'s, or the context's), or NULL.
  GMARK_CSS_Property_Id current;  ///< The property being computed.
  uint16_t assumed;               ///< The assumed metrics (GMARK_CSS_Assumed_Metric) behind what the value being computed has read so far.
  uint16_t all_assumed;           ///< Those behind what was substituted into a pending `all`.
  uint32_t random_index;          ///< The random functions of the value being computed so far (the key of `auto` has it).
  uint32_t decl_context;          ///< The context of the tree scope whose names the declaration being computed refers to (GMARK_CSS_Declaration_Item::context): what a tree-counting function is a reference of.
  const char * base_url;          ///< The base URL of the declaration being computed (GMARK_CSS_Declaration_Item::base_url), or NULL for the environment's.
  uint32_t element_context;       ///< With no block, the context of the tree the element is in, as css_block_tree_context() says it of a block (a range operand of a style query: css_computed_range_operand()).
  int force_scheme;               ///< While the initial values are probed: 1 makes the used color scheme light, 2 dark, whatever the element and the environment say; else 0.
  bool probing;                   ///< Making the initial values: reads of the style are not traps.
  bool read_only;                 ///< An initial value is being computed for a property of a style that exists (the pipeline's, gmark_css_computed_is_initial()): the algorithms must not write the style.
  bool in_registered;             ///< The value of a registered custom property is being computed: `currentcolor` in it is the element's color, in a mix too (Properties and Values 1).
  bool used_context;              ///< Set when a value was computed from something that varies by element (the initial values' dependence).
  bool quirks;                    ///< The document is in quirks mode: the absolute `font-size` keywords have their quirks table (css_style.h, GMARK_CSS_Style_Options::quirks).
  bool pseudo;                    ///< The style is a pseudo-element's, `element` its originating element (a conditional rule of a function body asks its container query from the element itself).
  bool box_elsewhere;             ///< The pseudo-element's box is not a child of its originating element's box, so a flex or grid originating element does not blockify it (css_style_pseudo_box_is_elsewhere()).
  bool of_pseudo;                 ///< The style is of a pseudo-element of `element`, of whatever kind (`pseudo` is false for the ones whose queries do not start at `element`): what depends on the element's own box is not applied.
  bool query;                     ///< The value of a style query is being computed as the query container's own: what is not declared here is the parent's (the container's), a registered custom property that does not inherit included.
  const struct css_query_parent * query_parent; ///< With `query`: where `inherit()` reads, the container's own parent (NULL: the parent, as for an element).
  const struct css_try * try_env; ///< A try tactic is being executed and the direction of the `env()` names of the accepted properties is switched (css_try_env_name()); NULL: no.
  css_roll_set * roll;            ///< Where a declaration that came to a rolling keyword is recorded (css_compute_style_rolling()); NULL: such a declaration is invalid at computed-value time.
  bool range_invalid;             ///< A calculation of the value being computed was outside the range of a slot that does not clamp (CV_REJECT_RANGE): the value is invalid at computed-value time (compute_value()).
  GMARK_CSS_Status status;
  size_t work;
  const css_set_namespaces * namespaces; ///< Of the declaration being computed (GMARK_CSS_Value_Set::namespaces), or NULL.
} css_state;

/// Record that the declaration of `property` (a longhand; 0 and a name for a custom property) came to the rolling keyword `kind`. False (and the failure set) when memory is short.
bool css_st_roll(css_state * st, GMARK_CSS_Property_Id property, const char * name, size_t name_length, GMARK_CSS_Wide_Keyword kind);

/// Whether the style being computed is changed as CSS Positioned Layout 4, "Top Layer Styling" says: it is a `::backdrop`'s, or its own computed `overlay` is `auto` (the element
/// is *rendered* in the top layer). `display: contents` then computes to `block` and a `position` that is not `absolute` or `fixed` to `absolute`. `overlay` is computed if it was not.
bool css_st_top_layer_styled(css_state * st);

/// gmark_css_compute_style() that records, in `roll`, the properties whose substituted value is a rolling keyword (each as invalid, for this pass) instead of leaving them only invalid.
GMARK_CSS_Status css_compute_style_rolling(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Computed_Style * parent,
    GMARK_CSS_Element_Handle element, css_roll_set * roll, bool pseudo, bool of_pseudo, bool backdrop, bool box_elsewhere, bool quirks, GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result, const struct css_try * try_env);
/// The style of the query container's parent, asked for only when an `inherit()` needs it (the asking is a read of that style, which a report records).
typedef struct css_query_parent {
  const GMARK_CSS_Computed_Style * (*get)(void * user); ///< NULL: there is none, or it was not computed.
  void * user;
} css_query_parent;

/// The style of a declaration block computed as the query container's own, for a style query (Conditional 5: computed "with respect to the query container"): `parent` is the container's style, and
/// a `var()` of a name the block does not declare reads the container's value, whether the property inherits or not, and an `inherit()` reads `query_parent`'s, the container's parent's (as it would in a
/// declaration on the container; NULL: `parent`'s). `of_pseudo`: the container is a pseudo-element of `element`.
GMARK_CSS_Status css_compute_query_style(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Computed_Style * parent,
    const css_query_parent * query_parent, GMARK_CSS_Element_Handle element, bool of_pseudo, bool quirks, GMARK_CSS_Computed_Style ** out, GMARK_CSS_Compute_Result * result);

/// What a box on a first formatted line inherits from (CSS Pseudo-Elements 4, "Inheritance and the ::first-line Pseudo-element"): `parent`, the non-pseudo parent, with the value of
/// every inherited property but `writing-mode`, `direction` and `text-orientation` taken from `line`. Custom properties, every other property, the root and the flow stay `parent`'s.
/// Both styles are of one context. `*out` has one count of the caller's. GMARK_CSS_OK or GMARK_CSS_E_OOM.
GMARK_CSS_Status css_computed_first_line_parent(const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * line, GMARK_CSS_Computed_Style ** out);

/// Whether the sizes of the query container of the element can be had at all (a `container_size` callback, or a resolver that can answer both axes): what a color channel asks first,
/// because a color whose channel cannot be computed is left as written rather than failing the style.
bool css_st_cq_available(css_state * st);

/// Whether the computed `display` (the property `display`; 0: false) of the style has the list-item flag, which is what makes its element have a marker box (CSS Lists 3).
bool css_computed_is_list_item(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id display);

/// Whether the computed `list-style-position` (the property `list-style-position`; 0: false) of the style is `inside`: the style is the one of the originating element of a `::marker`,
/// and CSS Inline 3 makes `initial-letter` apply to the markers that are inside (css_pseudo_apply.c). A NULL style is the initial value, `outside`.
bool css_computed_marker_inside(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id list_style_position);

/// Whether the style computation of these options is of a document in quirks mode: the match context's mode where the caller gave one, else the options' own.
bool css_style_options_quirks(const GMARK_CSS_Style_Options * options);
/// Whether the pseudo-element asked for is a `::backdrop` (NULL: no).
bool css_style_pseudo_is_backdrop(const GMARK_CSS_Selector_List * pseudo);

/// Whether the pseudo-element's box is not a child of its originating element's box (NULL: no): a `::scroll-marker` is a child of the marker group's, and a `::scroll-marker-group` and a
/// `::scroll-button()` are siblings of the scroll container's (CSS Overflow 5).
bool css_style_pseudo_box_is_elsewhere(const GMARK_CSS_Selector_List * pseudo);

/// Replace the candidate at `index` of a candidate set that is not sealed with the CSS-wide keyword `kind` (a rolling one: the cascade then walks back from it as it does from a
/// declaration of that keyword). GMARK_CSS_E_INVALID for an index past the end or a sealed set.
GMARK_CSS_Status css_candidates_roll(GMARK_CSS_Candidates * set, size_t index, GMARK_CSS_Wide_Keyword kind);

/// Fail a computation: sets the result (status, property, name, detail) once. Returns the status.
GMARK_CSS_Status css_st_fail(css_state * st, GMARK_CSS_Status status, const char * name, const char * detail);

/// The mark of a property of a style by its resolved id (0 for an id out of range or a NULL style).
uint16_t css_style_assumed(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id);

/// Set the mark of a property of a style by its resolved id; the table is made when the first mark that is not 0 is set. False when memory is short.
bool css_style_set_assumed(GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id, uint16_t mask);

/// The marks behind what a font metric of the style's font is asked with, other than its size.
uint16_t css_style_font_assumed(const GMARK_CSS_Computed_Style * style);

/// Fold the marks of the properties into a hash of a style's value: unchanged for a style with none. The marks of the custom properties are in their digest.
GMARK_CSS_Status css_style_fold_assumed(const GMARK_CSS_Computed_Style * style, unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH]);

/// The digest (css_digest.h) of the custom properties gmark_css_computed_custom_at() lists, in its order. A name and value are digested once for the styles that share them (css_cmap.h), so a
/// style costs what it declares, not what it inherits. `work` (may be NULL) is increased by what was digested.
GMARK_CSS_Status css_style_custom_digest(const GMARK_CSS_Computed_Style * style, css_digest * out, size_t * work);

/// The union of the marks of those same values.
uint16_t css_style_custom_assumed(const GMARK_CSS_Computed_Style * style);

/// Make css_compute_context::by_name, when the properties of the context are known. False when memory ran out (css_dump.c).
bool css_context_order_names(GMARK_CSS_Compute_Context * cc);

/// What the version of a document's computed style is compared by: a hash of the value (what gmark_css_computed_dump() writes) and the marks of assumed metrics, made in the work of what the
/// style does not share with a style hashed before and a few steps for each property. Only comparable within one process. `customs` and `values` are increased by the custom properties' values and nodes, and by
/// the value sets, that were digested.
GMARK_CSS_Status css_style_version_hash(const GMARK_CSS_Computed_Style * style, unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH], size_t * customs, size_t * values);

/// Whether anything of the style may carry a mark; a style for which this is false has none.
bool css_style_may_be_assumed(const GMARK_CSS_Computed_Style * style);

/// css_st_parent_font_px() without noting what the parent's font size rests on: for a reader that does not yet know whether it will use it.
double css_st_parent_font_px_quiet(const css_state * st);

/// Note that the value being computed rests on the font size of the parent (css_st_parent_font_px() does it; css_st_parent_font_px_quiet() does not).
void css_st_note_parent_font(css_state * st);

/// The computed value of a property of the element, which must be computed already (reading one that is not is an internal error).
const GMARK_CSS_Value_Set * css_st_get(css_state * st, GMARK_CSS_Property_Id id);

/// The color scheme the element uses (CSS Color Adjust 1, 2.3 "To determine the used color scheme"): its computed `color-scheme` and the environment's preference.
GMARK_CSS_Color_Scheme css_st_used_scheme(css_state * st);
/// Whether the used scheme of the style being computed is the user agent default (Color Adjust 1, 2.3: "annotate that this color scheme was defaulted").
bool css_st_scheme_defaulted(css_state * st);
/// The user's preference of the environment: its `color_scheme`.
/// The environment's forced colors mode (none for an environment too short to have the field).
GMARK_INTERNAL_API GMARK_CSS_Forced_Colors css_env_forced_colors(const GMARK_CSS_Environment * env);
GMARK_INTERNAL_API GMARK_CSS_Color_Scheme css_env_scheme_preference(const GMARK_CSS_Environment * env);
/// The used color scheme as a function of the computed `color-scheme` (NULL for none), the preference, and the page's scheme.
GMARK_INTERNAL_API GMARK_CSS_Color_Scheme css_scheme_resolve(const GMARK_CSS_Value * root, GMARK_CSS_Color_Scheme preference, GMARK_CSS_Color_Scheme page, bool page_defaulted, bool * defaulted);
/// What `st`'s element and environment say to the computing of a color (css_color_compute()): the used color scheme, the system colors and their palette. `cx->user` becomes `st`.
void css_st_color_environment(css_state * st, css_color_ctx * cx);
/// A computed value of two keywords, `a b` (css_compute_algo.c).
GMARK_CSS_Status css_algo_emit_keyword_pair(css_state * st, const char * a, const char * b, GMARK_CSS_Value_Set ** out);
/// Whether a computed value has a `url()` anywhere in it.
bool css_value_has_url(const GMARK_CSS_Value * v);
/// A computed value that is one keyword (css_compute_algo.c).
GMARK_CSS_Status css_algo_emit_keyword(css_state * st, const char * word, GMARK_CSS_Value_Set ** out);

/// The offsets alone of a computed `background-position-x` or `-y` (each item an origin keyword and an offset), from the start edge: `right 10px` is `calc(100% - 10px)`, `right 11%` is `89%`.
/// The pairs of offsets are the computed value of the `background-position` shorthand (Backgrounds 4, 2.7). `out` is a new set.
GMARK_CSS_Status css_algo_axis_offsets(const GMARK_CSS_Compute_Context * cc, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out);
/// The root of that value, or NULL.
const GMARK_CSS_Value * css_st_root(css_state * st, GMARK_CSS_Property_Id id);
/// The same for the parent's style (or the initial value when there is no parent).
const GMARK_CSS_Value_Set * css_st_parent_get(css_state * st, GMARK_CSS_Property_Id id);
const GMARK_CSS_Value * css_st_parent_root(css_state * st, GMARK_CSS_Property_Id id);

/// Whether a computed value is the keyword `currentcolor` (as the value of `color`, "the resolved inherited value" is its used value).
bool css_value_is_currentcolor(const GMARK_CSS_Value * v);

/// The used value of the `color` of the parent of the element being computed (its used color; the initial value at the root): what `currentcolor` is in the `color` being computed, and what the
/// keyword computed on this element comes to. NULL when there is none (a context that is still being built).
const GMARK_CSS_Value_Set * css_st_parent_used_color(css_state * st);

/// The used value of the `color` of the style being computed, once `color` is computed here. NULL before.
const GMARK_CSS_Value * css_st_used_color_root(css_state * st);

/// The used value of the `color` of a style, whichever way the style was made (a style that has none of its own reads its computed value).
const GMARK_CSS_Value * css_computed_used_color_root(const GMARK_CSS_Computed_Style * style);

/// Set the used color of a style whose computed `color` was set by other means (a highlight): the computed value of `color` when it is a color, else `fallback`'s (retained).
void css_style_set_used_color(GMARK_CSS_Computed_Style * style, const GMARK_CSS_Value_Set * fallback, uint16_t fallback_assumed);

/// The computed font-size, in px, that `em` stands for in the property being computed: the parent's (or the default) for `font-size` itself,
/// the element's for the others. Marks the computation as element-dependent.
double css_st_em(css_state * st);
/// The font-size of the parent in px (the default font size without a parent).
double css_st_parent_font_px(css_state * st);
/// The px of one relative unit for the property being computed; false (and the failure set) when the environment cannot say.
bool css_st_unit_px(css_state * st, GMARK_CSS_Unit unit, double * px);
/// The size of one unit as `*num / *den` px (`den` is 1, or 100 for a viewport and a container unit): a length of `n` units is css_exact_mul_div(n, num, den).
bool css_st_unit_ratio(css_state * st, GMARK_CSS_Unit unit, double * num, double * den);
/// One relative length unit (not a container query length) in px against a finished style, as a declaration on its element that is not font-affecting reads it: the font-relative units of its own font
/// and line height, the root-relative ones of its root, `vi` and `vb` in its writing mode, in the environment of its context. What the conditions of `@container` ask of the query container.
GMARK_CSS_Status css_computed_unit_px(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Unit unit, double * px, uint16_t * assumed);
/// Whether a unit is of the root element's font or line height (`rem`, `rex`, `rch`, `rcap`, `ric`, `rlh`).
bool css_unit_is_root_relative(GMARK_CSS_Unit unit);

/// Whether the size of the unit depends on the element's writing mode: a unit of its inline or block axis (`vi`, `vb` and their forms, `cqi`, `cqb`). `vmin`, `cqmin` and the like are of both
/// axes and depend on neither.
bool css_unit_reads_flow(GMARK_CSS_Unit unit);
/// Set the flag of this thread that says a root-relative unit was made into a length, and return what it was: what a `style()` query asks to know of the computations it makes.
bool css_root_unit_swap(bool seen);
/// css_sub_range_value() against a finished style, `element` its element and `of_pseudo` whether it is a pseudo-element's: an operand of a `style()` range, computed as the query container's.
/// `decl_context` and `element_context` are what a tree-counting function in it compares (css_state::decl_context, css_state::element_context). `*assumed` receives the font metrics it was made
/// from that nothing measured.
GMARK_CSS_Status css_computed_range_operand(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Element_Handle element, bool of_pseudo, uint32_t decl_context, uint32_t element_context,
    const char * text, size_t length, css_range_operand * op, bool * ok, uint16_t * assumed);
/// The text that `text` computes to against a finished style as a value of the syntax string `syntax`, with `currentcolor` the used color: `*matched` false (and `*out` NULL) when it is no value of
/// the syntax or `syntax` is no syntax string. `*out` is from `alloc`.
GMARK_CSS_Status css_computed_typed_text(const GMARK_CSS_Computed_Style * style, const char * syntax, size_t syntax_length, const char * text, size_t length, const GMARK_Allocator * alloc,
    char ** out, size_t * out_length, bool * matched);
/// css_st_color_environment() against a finished style, for a color of a resolved value: `state` is the caller's room for what `cx` refers to, and lasts as long as `cx` is used.
void css_computed_color_environment(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Element_Handle element, bool of_pseudo, css_state * state, css_color_ctx * cx);
/// The computed value of one declared value of `property`, made against a finished style (`element` its element, `of_pseudo` whether it is a pseudo-element's): what getComputedStyle() needs
/// when a resolved value is text to be read again (`0px` for the width of a border that is not drawn). Only that value is computed; the others are read from the style, and nothing is written to it.
GMARK_CSS_Status css_computed_value_of(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Element_Handle element, bool of_pseudo, GMARK_CSS_Property_Id property, const GMARK_CSS_Value_Set * src,
    GMARK_CSS_Value_Set ** out, GMARK_CSS_Compute_Result * result);
/// The environment's font query for this element (its computed font properties so far), or the root's.
void css_st_font_query(css_state * st, bool root, GMARK_CSS_Font_Query * q);
/// The font the element inherits, as a query: its parent's (noting what that rests on), or at the root the initial font (no family, the default size). `element` is the element.
void css_st_inherited_font_query(css_state * st, GMARK_CSS_Font_Query * q);

/// The inherited value of a property (the parent's set retained; the initial value when there is no parent).
GMARK_CSS_Status css_st_inherit(css_state * st, GMARK_CSS_Property_Id id, GMARK_CSS_Value_Set ** out);

/// Whether a property's keyword value equals `word` (ASCII case-insensitive): the value must be a keyword.
bool css_val_is_keyword(const GMARK_CSS_Value * v, const char * word);

/* ---- the walker over value types (css_compute_value.c) ------------------------------------------------ */

/// Compute a value by its types. `*out` is `src` (retained) when nothing changed, or a new set. `property` is the property whose slot text
/// says whether a calculation is an integer; 0 for none.
GMARK_CSS_Status css_cv_by_type(css_state * st, const GMARK_CSS_Value_Set * src, GMARK_CSS_Property_Id property,
    GMARK_CSS_Value_Set ** out);

/// css_cv_by_type() with options.
#define CV_MATH_NUMBERS_ONLY 0x2u  ///< Only a calculation of numbers or percentages is simplified (the computed value of a property that is "as specified").
#define CV_NUMBERS_TO_PX 0x1u  ///< A number is a length in px (SVG 2: "numbers converted to absolute lengths first").
#define CV_REJECT_RANGE 0x4u   ///< A calculation whose result is outside the range of its slot is not clamped: it makes the value invalid at computed-value time (css_state::range_invalid).
GMARK_CSS_Status css_cv_by_type_ex(css_state * st, const GMARK_CSS_Value_Set * src, GMARK_CSS_Property_Id property, unsigned flags,
    GMARK_CSS_Value_Set ** out);

/// css_cv_by_type() for a value matched by a grammar that is not a property's (a registered custom property's syntax component): its slots are that grammar's.
GMARK_CSS_Status css_cv_by_type_with(css_state * st, const GMARK_CSS_Value_Set * src, const GMARK_CSS_Compiled * compiled, unsigned flags, GMARK_CSS_Value_Set ** out);

/// A canonical absolute number of the unit of a dimension value, for the algorithms: false for a value that is not one.
bool css_cv_length_px(css_state * st, const GMARK_CSS_Value * v, double * px);

/* ---- the algorithms (css_compute_algo.c) ----------------------------------------------------------------- */

/// The computed value of a basic shape property (css_shape_compute.c).
GMARK_CSS_Status css_algo_shape(css_state * st, GMARK_CSS_Property_Id id, const css_pmeta * m, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out);

/// The computed value of one `background-position-*` longhand written as the value of another that shares its slot in the flow (`-x` and `-inline` in a horizontal
/// ltr writing mode): the origin keywords name the same physical sides in the other member's words. `*out` is NULL when the value is not a list of an origin keyword and an offset.
GMARK_CSS_Status css_algo_axis_remap(css_state * st, const GMARK_CSS_Value_Set * set, bool from_logical, bool from_block, bool to_logical, bool to_block,
    GMARK_CSS_Value_Set ** out);

/// Compute a declared value by the property's algorithm. `src` is the specified value's set (VALID), `*out` the computed value (a new set or
/// `src` retained). The parent's and the element's earlier values are read through css_st_get().
GMARK_CSS_Status css_algo_compute(css_state * st, GMARK_CSS_Property_Id id, const css_pmeta * meta, const GMARK_CSS_Value_Set * src,
    GMARK_CSS_Value_Set ** out);

/// Compute a property now if it is not computed yet (the substitution of a registered custom property that needs the element's font). GMARK_CSS_OK; `*cycle` is
/// set when the property is being computed already, so that the value that asks is part of a dependency cycle (nothing was computed).
GMARK_CSS_Status css_st_ensure(css_state * st, GMARK_CSS_Property_Id id, bool * cycle);
/// The effective zoom of the element being computed (CSS Viewport 1), computing `zoom` first if it is not yet: what a length snapped as a border width is snapped in.
double css_st_effective_zoom(css_state * st);

/// Whether a property of this element is computed.
bool css_st_is_done(const css_state * st, GMARK_CSS_Property_Id id);

/// The registry a block was made for.
const GMARK_CSS_Registry * css_block_registry(const GMARK_CSS_Declaration_Block * block);

/* ---- numbers and text -------------------------------------------------------------------------------- */

/// RFC 3986 reference resolution (5.2). Returns 0 when the reference stays as it is (it is absolute, empty or a fragment, or there is no absolute
/// base), 1 with a new NUL-terminated string in `*out` (release with the allocator) and its length, or -1 when memory ran out.
int css_resolve_url(const GMARK_Allocator * alloc, const char * base, size_t base_len, const char * ref, size_t ref_len, char ** out,
    size_t * out_len);

/// The font query of a style at a size (the computed font properties of the style, as far as they are computed).
void css_st_font_query_of(const GMARK_CSS_Computed_Style * style, double size_px, GMARK_CSS_Font_Query * q);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_COMPUTE_INTERNAL_H
