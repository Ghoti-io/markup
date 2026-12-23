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
"""Plant a defect in a part of the library and show the unit tests that must see it fail.

    PREFIX=... DEP_PCS=... ARCHIVE=... tools/css/plant-html-hints.py [--list NAME] [name ...]

NAME is a list of tools/conformance (the default is CSS_HTML_HINTS_PLANTS, the HTML presentational hints of css_html_hints.h; CSS_COMPUTE_PLANTS is the
computed values of widths, CSS_HTML_UA_PLANTS the user-agent rules of the HTML Standard's Rendering section); NAME_PROGRAMS beside it, where there is one,
says which program each key names.

A gate that has never failed has not been shown to be able to. Each plant is a line of the list: one edit (or the
edits of one defect, as lines of one name) to one file of src/css/, made in a copy of src/ in a scratch directory (the working tree is never
touched). The edited file is compiled alone and linked ahead of the library's archive into the test programs the plant names, which are run; each
must fail. The **control** is the same procedure with no edit, and all programs must pass.

Columns (tab separated): name, file under src/css/, the text (exactly once), what replaces it (\\n is a line feed), the programs that must fail
(comma separated, a key of PROGRAMS or of the list's programs file).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import plant_lists   # noqa: E402

PROGRAMS = {"hints": "test_css_html_hints.cpp", "inventory": "test_css_html_hints_inventory.cpp", "mathml": "test_css_mathml_hints.cpp"}


if __name__ == "__main__":
    args, which = sys.argv, "CSS_HTML_HINTS_PLANTS"
    if len(args) > 2 and args[1] == "--list":
        which, args = args[2], args[:1] + args[3:]
    sys.exit(plant_lists.run(args, "the gate of " + which, which, plant_lists.load_programs(PROGRAMS, which.replace("_PLANTS", "_PROGRAMS")), plant_lists.load_plants(which)))
