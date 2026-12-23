#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-3.0-only
#
# Copyright (C) 2026 Corey Pennycuff
#
# This file is part of Ghoti.io Markup.
#
# Ghoti.io Markup is free software: you can redistribute it and/or modify it
# under the terms of the GNU Lesser General Public License version 3 as
# published by the Free Software Foundation.
#
# Ghoti.io Markup is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
# or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
# License for more details.
#
# You should have received a copy of the GNU Lesser General Public License
"""Plant a defect in what keeps the work of a deep tree linear (the adapter's walk answers and its order of two elements, the computed layer's kept chain and per-element notes, the scoping roots, what `:host-context()` found, the tree's depth and heights, the ids a shape is referred to by, the targets of a subtree's animations, the flush of many targets and the tracker's entries by element) and show the tests that must see it fail.

    PREFIX=... DEP_PCS=... ARCHIVE=... tools/css/plant-depth.py [name ...]

A gate that has never failed has not been shown to be able to. Each plant is a line of tools/conformance/CSS_DEPTH_PLANTS: one edit (or the edits of one defect, as lines of one name) to one
file under src/, made in a copy of src/ in a scratch directory (the working tree is never touched). The edited file is compiled alone and linked ahead of the library's archive into the
test programs the plant names, which are run; each must fail. The **control** is the same procedure with no edit, and all programs must pass.

Columns (tab separated): name, file under src/, the text (exactly once), what replaces it (\\n is a line feed), the programs that must fail (comma separated, a key of PROGRAMS).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import plant_lists   # noqa: E402

PROGRAMS = {"walks": "test_css_markup_walks.cpp", "computed": "test_cssom_computed_depth.cpp", "tree": "test_tree_depth_memo.cpp",
            "sheet": "test_css_sheet.cpp",
            "version": "test_cssom_computed_version.cpp", "cmap": "test_css_custom_map.cpp", "versionhash": "test_css_version_hash.cpp",
            "svg": "test_cssom_svg_shape.cpp", "anim_world": "test_anim_world.cpp",
            "transition": "test_cssom_transition.cpp"}


if __name__ == "__main__":
    sys.exit(plant_lists.run(sys.argv, "check-css-depth-plants", "depth plants", plant_lists.load_programs(PROGRAMS, "CSS_DEPTH_PROGRAMS"), plant_lists.load_plants("CSS_DEPTH_PLANTS"), directories=("",), limit=120, hang_is_seen=True))
