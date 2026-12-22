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
"""Plant a defect in the evaluation of custom functions and show the tests that must see it fail.

    PREFIX=... DEP_PCS=... ARCHIVE=... tools/css/plant-function.py [name ...]

A gate that has never failed has not been shown to be able to. Each plant is a line of tools/conformance/CSS_FUNCTION_PLANTS: one edit (or the
edits of one defect, as lines of one name) to one file of src/css/, made in a copy of src/ in a scratch directory (the working tree is never
touched). The edited file is compiled alone and linked ahead of the library's archive into the test programs the plant names, which are run; each
must fail. The **control** is the same procedure with no edit, and all programs must pass.

Columns (tab separated): name, file under src/css/, the text (exactly once), what replaces it (\\n is a line feed), the programs that must fail
(comma separated, a key of PROGRAMS).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import plant_lists   # noqa: E402

PROGRAMS = {
    "eval": "test_css_function_eval.cpp", "doc": "test_cssom_function.cpp",
    # the tree-scoped names (a shadow tree finds its own function, then its host's tree's), the mixins' and the tree-counting functions' tree scopes, and `@scope` in a shadow tree
    "scope": "test_cssom_function_scope.cpp", "funcset": "test_css_function_set.cpp", "mixinscope": "test_cssom_mixin_scope.cpp", "sheet": "test_css_sheet.cpp", "atruleset": "test_css_atrule_sets.cpp",
}


if __name__ == "__main__":
    sys.exit(plant_lists.run(sys.argv, "check-css-function-plants", "function plants", plant_lists.load_programs(PROGRAMS, "CSS_FUNCTION_PROGRAMS"), plant_lists.load_plants("CSS_FUNCTION_PLANTS")))
