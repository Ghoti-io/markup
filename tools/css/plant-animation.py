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
"""Plant a defect in the animation sampling and show the tests that must see it fail.

    PREFIX=... DEP_PCS=... ARCHIVE=... [PLANT_TIMEOUT=seconds] tools/css/plant-animation.py [name ...]

A gate that has never failed has not been shown to be able to. Each plant is a line of tools/conformance/CSS_ANIMATION_PLANTS: one edit (or the
edits of one defect, as lines of one name) to one file of src/css/ or src/animation/, made in a copy of src/ in a scratch directory (the working tree is never
touched). The edited file is compiled alone and linked ahead of the library's archive into the test programs the plant names, which are run; each
must fail. The **control** is the same procedure with no edit, and all programs must pass.

Columns (tab separated): name, file under src/css/ or src/animation/, the text (exactly once), what replaces it (\\n is a line feed), the programs that must fail
(comma separated, a key of PROGRAMS).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import plant_lists   # noqa: E402

PROGRAMS = {
    "effects": "test_css_animation_effects.cpp", "timing": "test_css_animation_timing.cpp", "interp": "test_css_animation_interp.cpp", "sample": "test_css_animation_sample.cpp",
}


if __name__ == "__main__":
    sys.exit(plant_lists.run(sys.argv, "check-css-animation-plants", "animation plants", plant_lists.load_programs(PROGRAMS, "CSS_ANIMATION_PROGRAMS"), plant_lists.load_plants("CSS_ANIMATION_PLANTS"), directories=("css", "animation")))
