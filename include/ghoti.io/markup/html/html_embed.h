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
 * @file html_embed.h
 * @brief What a document says of being embedded in another.
 */

#ifndef GHOTI_IO_GMARK_HTML_EMBED_H
#define GHOTI_IO_GMARK_HTML_EMBED_H

#include <stdbool.h>

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Whether `document`, as parsed, opts in to being sized by its content in an `iframe` of a page of origin
 * `container_origin` (CSS Sizing 4, "Responsively-sized iframes": its "responsive embedded sizing flag").
 *
 * The opt-in is a `meta` element named `responsive-embedded-sizing` (ASCII case-insensitive), met before the `body`, whose
 * `content` is `allow-origins=` followed by a space-separated CSP ancestor source list (`*`, `'self'`, a scheme such as
 * `https:`, or a host with an optional scheme and port, whose first label may be a wildcard) that matches the embedder's origin, as the HTML Standard's
 * proposed text has it (whatwg/html pull 12444) and Chromium does. An invalid one does not keep a later one from opting in.
 *
 * The answer is of the tree as it is, which for a tree no script has touched is the parser's. A caller that runs scripts
 * asks once, when the parser opens the `body`: the flag does not change after.
 *
 * @param document The embedded document; NULL answers false.
 * @param container_origin The ASCII serialization of the embedding document's origin (`https://example.com:8443`). An
 *   opaque one (`"null"`, or NULL) is matched by nothing.
 * @param document_origin The embedded document's own, which `'self'`, `*` and a source without a scheme are read
 *   against; NULL or `"null"` for an opaque one.
 */
GMARK_API bool gmark_html_responsive_embedded_sizing(
    const GMARK_Tree_Document * document, const char * container_origin, const char * document_origin);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_HTML_EMBED_H
