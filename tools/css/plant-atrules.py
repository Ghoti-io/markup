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
"""Plant a defect in the at-rule layer and show the tests that must see it fail.

    PREFIX=... DEP_PCS=... ARCHIVE=... tools/css/plant-atrules.py [name ...]

A gate that has never failed has not been shown to be able to. Each plant is a line of tools/conformance/CSS_ATRULES_PLANTS: one edit (or the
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
    "atrule": "test_css_atrule.cpp", "fonts": "test_css_font_rules.cpp", "sets": "test_css_atrule_sets.cpp", "seeds": "test_css_atrule_fuzz_seeds.cpp",
    "countertext": "test_css_counter_text.cpp",
}
# The same procedure serves another layer that keeps its plants in other files: CSS_PLANTS_NAME=REGISTRY reads CSS_REGISTRY_PLANTS and
# CSS_REGISTRY_PROGRAMS (the registry's list of pinned specifications, `make check-css-registry-plants`) and names itself in what it prints.
LAYER = os.environ.get("CSS_PLANTS_NAME", "ATRULES")


if __name__ == "__main__":
    sys.exit(plant_lists.run(sys.argv, "check-css-%s-plants" % ("registry" if LAYER == "REGISTRY" else "atrule"), "%s plants" % LAYER.lower(),
                             plant_lists.load_programs(PROGRAMS, "CSS_%s_PROGRAMS" % LAYER), plant_lists.load_plants("CSS_%s_PLANTS" % LAYER)))
