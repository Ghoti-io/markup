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
 * @brief The SVG shape a computed `url()` refers to, as path data: what a layout needs for `offset-path: url(#p)` (CSS Motion Path 1: "The offset path is the referenced element's
 * equivalent path").
 */

#ifndef GHOTI_IO_GMARK_CSS_SVG_SHAPE_H
#define GHOTI_IO_GMARK_CSS_SVG_SHAPE_H

#include <ghoti.io/markup/css/css_cssom_core.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief What a url() refers to (gmark_cssom_document_svg_shape()). */
typedef struct {
  const void * element; ///< The element the fragment names (the tree's own handle), or NULL when it names none.
  bool is_shape;        ///< It is an SVG shape element: `path`, `rect`, `circle`, `ellipse`, `line`, `polyline` or `polygon`.
  char * path;          ///< Its equivalent path as SVG path data, NUL-terminated, never empty; `"M 0 0"` when there is no shape or the shape has no geometry. Release with
                        ///< gmark_cssom_buffer_free(gmark_cssom_document_allocator(document), path).
  size_t path_length;   ///< The length of `path` in bytes.
} GMARK_CSS_SVG_Shape;

/**
 * @brief The element a `url()` of a computed value refers to and, when it is an SVG shape element, its geometry as path data.
 *
 * **Which element.** `url` is the string of the computed `url()` value. Only a fragment alone (`#p`, white space around it allowed) refers to anything here: the document does not know its own URL,
 * so a caller that does and finds that a longer URL names this document passes the fragment. The fragment is percent-decoded and compared with the `id` of the elements, case-sensitively,
 * in the tree that `element` is in (a shadow tree does not see the document's ids, nor the document a shadow tree's); the first element in tree order with the id is it.
 *
 * **Which geometry.** The computed values of the element's geometry properties (`d`, `x`, `y`, `width`, `height`, `r`, `rx`, `ry`, `cx`, `cy`: from attributes, style sheets and animations
 * alike), and the `points`, `x1`, `y1`, `x2` and `y2` attributes, give the *equivalent path* of SVG 2 ("Basic Shapes"): a `path` element's `d`, up to the first error in it, and for the others
 * moves, lines and arcs from the standard's construction, clockwise. `pathLength` does not change it. A shape that is not rendered (`display: none`, in `defs`) has its path like any other.
 *
 * **Coordinates.** `path` is in the *user space of the shape element*, in CSS px before `zoom`. For `offset-path` that space is the one Motion Path 1 gives it: "The <coord-box> defines the viewport
 * and user coordinate system for the shape element, with the origin (the 0,0 point) at the top left corner, and units being 1px in size": the same space as the data of `path()`. So
 * no transform applies to it: not the element's `transform`, not its ancestors', and not an `svg` ancestor's `viewBox` (Chromium 156 and Firefox 158 agree). A percentage of the geometry is
 * of that viewport, whose size is `viewport_width` by `viewport_height`: pass the size of the coordinate box in the same units, that is, without zoom. Widths, `x` and `rx` are of the
 * width, heights, `y` and `ry` of the height, and `r` of the diagonal over the square root of two (SVG 2, "Units").
 *
 * The answer is a function of the state that gmark_cssom_document_computed_style_document_version() counts, the arguments and the tree. **What it costs.** Where the document is told of changes of
 * the tree (a `tree_version` callback, gmark_cssom_document_tree_changed(), or GMARK_CSSOM_Config::computed_trust_tree_changed), the `id`s of a tree are listed at the first reference into it and
 * kept until the tree changes, so that many references cost the tree once. Where it is not told, each reference walks the tree.
 *
 * @param document The document. @param element The element whose style holds the url() (the tree's own handle). @param url The string of the url(). @param url_length Its length.
 * @param viewport_width The width of the reference viewport, a finite number not below 0. @param viewport_height Its height, likewise.
 * @param out Receives the answer; written only on success. Not NULL.
 * @return GMARK_CSS_OK (also when the url names nothing: `element` is NULL and `path` is `"M 0 0"`); GMARK_CSS_E_INVALID; GMARK_CSS_E_UNSUPPORTED (the document has no element
 *   interface, or the interface cannot walk the tree); GMARK_CSS_E_OOM; any status the tree's callbacks fail with.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_svg_shape(GMARK_CSSOM_Document * document, const void * element, const char * url, size_t url_length, double viewport_width,
    double viewport_height, GMARK_CSS_SVG_Shape * out);

#ifdef __cplusplus
}
#endif

#endif /* GHOTI_IO_GMARK_CSS_SVG_SHAPE_H */
