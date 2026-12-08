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
 * @brief `MediaList`: the media query list of a style sheet, an `@import` rule and an `@media` rule (CSS Object Model, Media Queries 4).
 *
 * A media list is a **view of its owner**: it holds no list of its own, so it cannot disagree with the sheet or the rule. `mediaText` is the owner's media query list serialized
 * ("serialize a media query list"); setting it replaces the list, and **a text always parses**: a query that is not valid becomes `not all` (Media Queries 4, 3.2), the empty text is
 * the empty list, which matches everything. `appendMedium` and `deleteMedium` compare by serialization. The same list object is returned every time its owner is asked
 * (`sheet.media === sheet.media`); it is reference counted like every object and keeps its owner reachable while it is held.
 *
 * **The text is the text as it was read.** A `<general-enclosed>` that Media Queries 4 keeps unknown (`(a b)`, `foo(x)`) is written as it was written, white space, comments and
 * escapes included, and one that the end of the input closed stays unclosed: `screen and (` reads back as `screen and (`, which is what Chromium and Firefox write. The rule stores the
 * closed text (`screen and ()`), because an unclosed parenthesis in a prelude would take the `{` after it, and keeps the text as read beside it: `mediaText`, `item()`, a rule's
 * `conditionText` and `cssText`, an `@import` rule's `cssText` and `matchMedia().media` write the text as read; `length` counts the queries of the closed text; `appendMedium` and
 * `deleteMedium` compare a medium with the items as they were read (`screen and (` and `screen and ()` are two media); a script's own `matchMedia`-free readers (the style engine,
 * the import request, the event summary) see the closed text, which means the same. Setting the list again, or any other change of the rule's own part, ends the text as read.
 *
 * Setting the text of a sheet's list moves the sheet's version and sends `SHEET_MEDIA_CHANGED`; of a rule's, replaces the rule as a whole (css_cssom_rule.h) and sends `RULE_REPLACED`.
 * A change that leaves the serialization as it was is `UNCHANGED`: no version, no event.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_CSSOM_MEDIA_H
#define GHOTI_IO_GMARK_CSS_CSS_CSSOM_MEDIA_H

#include <ghoti.io/markup/css/css_cssom_core.h>
#include <ghoti.io/markup/css/css_cssom_rule.h>
#include <ghoti.io/markup/css/css_cssom_sheet.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A media list (the struct is private). Reference counted with a plain count: the document's writer thread only. */
typedef struct GMARK_CSSOM_Media_List GMARK_CSSOM_Media_List;

/** @brief Take another external reference. @return The list. */
GMARK_API GMARK_CSSOM_Media_List * gmark_cssom_media_retain(GMARK_CSSOM_Media_List * list);

/** @brief Give one back. NULL is ignored. */
GMARK_API void gmark_cssom_media_release(GMARK_CSSOM_Media_List * list);

/**
 * @brief `media` of a sheet: its list, returned retained, the same object every time. @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_LIMIT_CSSOM; GMARK_CSS_E_OOM.
 *
 * **A sheet that an `@import` rule holds** has one media list with the rule (CSS Object Model: the rule's `media` is the sheet's): this returns the object gmark_cssom_rule_media() of the
 * rule returns, and a change through either is a change of the rule (a new version of the sheet that holds the rule; the rule's `cssText`; the cascade). The media a sheet was made with
 * are set aside while a rule holds it, and a list obtained from the sheet before that reads and changes the rule's list meanwhile. A sheet that
 * gmark_cssom_import_rule_complete() takes away from its rule has its own again (taking a sheet away allocates nothing and cannot fail for want of memory). The check of `origin_clean` that refuses a change of a sheet's list does not apply
 * while a rule holds the sheet: the list is then part of the importing sheet's rule.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_sheet_media(GMARK_CSSOM_Sheet * sheet, GMARK_CSSOM_Media_List ** out);

/** @brief `media` of an `@import` or `@media` rule. @return As gmark_cssom_sheet_media(); GMARK_CSS_E_UNSUPPORTED for another kind. */
GMARK_API GMARK_CSS_Status gmark_cssom_rule_media(GMARK_CSSOM_Rule * rule, GMARK_CSSOM_Media_List ** out);

/** @brief `mediaText`, in a new buffer (gmark_cssom_buffer_free()). */
GMARK_API GMARK_CSS_Status gmark_cssom_media_text(GMARK_CSSOM_Media_List * list, char ** out, size_t * length);

/**
 * @brief The `mediaText` setter: the list becomes the parse of the text. Atomic. A rule that holds the list is replaced as a whole.
 * @return GMARK_CSS_OK (`*outcome`: CHANGED or UNCHANGED); GMARK_CSS_E_REENTRANT; GMARK_CSS_E_SECURITY and GMARK_CSS_E_NOT_ALLOWED for a sheet that may not be modified; the limits;
 *   GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_media_set_text(GMARK_CSSOM_Media_List * list, const char * text, size_t length, GMARK_CSSOM_Outcome * outcome);

/** @brief `length`: how many queries. */
GMARK_API GMARK_CSS_Status gmark_cssom_media_length(GMARK_CSSOM_Media_List * list, size_t * out);

/** @brief `item(index)`: the query as serialized, in a new buffer; `*is_null` true (and an empty string) past the end. */
GMARK_API GMARK_CSS_Status gmark_cssom_media_item(GMARK_CSSOM_Media_List * list, size_t index, char ** out, size_t * length, bool * is_null);

/**
 * @brief `appendMedium(medium)`: parse `medium` as one query; text that is not one valid query (several, or an error) is **ignored** (`IGNORED_INVALID_VALUE`, as the plan has it: the
 *   draft would append `not all`), and a medium whose serialization is already in the list is not added (`UNCHANGED`). The empty string is ignored.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_media_append(GMARK_CSSOM_Media_List * list, const char * medium, size_t length, GMARK_CSSOM_Outcome * outcome);

/** @brief `deleteMedium(medium)`: remove the query whose serialization equals the medium's; GMARK_CSS_E_NOT_FOUND (NotFoundError) if there is none. */
GMARK_API GMARK_CSS_Status gmark_cssom_media_delete(GMARK_CSSOM_Media_List * list, const char * medium, size_t length, GMARK_CSSOM_Outcome * outcome);

/* ---- constructed style sheets ---------------------------------------------------------------------------------------------------------------- */

/**
 * @brief `new CSSStyleSheet(options)`: an empty constructed sheet (`constructed` set, no owner node, no parent). `options->media`, `disabled` and `base_url` are the constructor's
 *   `media`, `disabled` and `baseURL`. The result has one external reference of the caller's.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_sheet_new_constructed(GMARK_CSSOM_Document * document, const GMARK_CSSOM_Sheet_Options * options, GMARK_CSSOM_Sheet ** out);

/**
 * @brief `replaceSync(text)`: parse the text as a style sheet, **drop its `@import` rules** (a diagnostic each: CSSOM warns, it does not throw), make the rest the sheet's rules and
 *   **detach every old rule, the nested ones too** (`parentStyleSheet` and `parentRule` read NULL at once). Atomic.
 * @return GMARK_CSS_OK; GMARK_CSS_E_NOT_ALLOWED (the sheet is not constructed, or is being replaced: `disallow modification`); GMARK_CSS_E_REENTRANT; the limits of a parse; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_sheet_replace_sync(GMARK_CSSOM_Sheet * sheet, const char * text, size_t length, GMARK_CSSOM_Outcome * outcome);

/**
 * @brief The synchronous steps of `replace(text)`: this begins one (the sheet is not constructed, or one is pending, is GMARK_CSS_E_NOT_ALLOWED; else `disallow modification` is set and the
 *   pending count rises), and gmark_cssom_sheet_replace_complete() ends it. The promise, and what runs between the two, are the caller's.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_sheet_replace_begin(GMARK_CSSOM_Sheet * sheet);

/** @brief End a replace begun: the rules are set as gmark_cssom_sheet_replace_sync() sets them, and the flag is cleared whether or not it succeeds (a failed parse leaves the rules as they were). */
GMARK_API GMARK_CSS_Status gmark_cssom_sheet_replace_complete(GMARK_CSSOM_Sheet * sheet, const char * text, size_t length, GMARK_CSSOM_Outcome * outcome);

/** @brief Whether `replace()` is pending (`disallow modification`): `insertRule` and `deleteRule` are then GMARK_CSS_E_NOT_ALLOWED. */
GMARK_API bool gmark_cssom_sheet_replace_pending(const GMARK_CSSOM_Sheet * sheet);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_CSSOM_MEDIA_H
