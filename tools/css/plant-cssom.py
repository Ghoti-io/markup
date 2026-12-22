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
"""Plant a defect in the CSSOM layer and show the tests that must see it fail.

    PREFIX=... DEP_PCS=... ARCHIVE=... tools/css/plant-atrules.py [name ...]

A gate that has never failed has not been shown to be able to. Each plant is a line of tools/conformance/CSS_CSSOM_PLANTS: one edit (or the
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
    "block": "test_css_block_edit.cpp", "decl": "test_cssom_decl.cpp", "inline": "test_cssom_inline.cpp", "lifetime": "test_cssom_lifetime.cpp", "util": "test_cssom_util.cpp",
    "oom": "test_cssom_decl_oom.cpp", "cost": "test_cssom_cost.cpp", "seeds": "test_cssom_fuzz_seeds.cpp",
    "rules": "test_cssom_rules.cpp", "sheet": "test_cssom_sheet.cpp", "rulesoom": "test_cssom_rules_oom.cpp", "rulescost": "test_cssom_rules_cost.cpp", "treeretain": "test_css_tree_retain.cpp",
    "insert": "test_cssom_insert.cpp", "order": "test_cssom_order.cpp", "serialize": "test_cssom_serialize.cpp", "insertoom": "test_cssom_insert_oom.cpp", "insertcost": "test_cssom_insert_cost.cpp",
    "setters": "test_cssom_setters.cpp", "settersoom": "test_cssom_setters_oom.cpp", "setterscost": "test_cssom_setters_cost.cpp", "media": "test_cssom_media.cpp", "sheetseeds": "test_cssom_sheet_fuzz_seeds.cpp",
    "compilerules": "test_css_sheet_compile_rules.cpp", "snapshot": "test_cssom_snapshot.cpp", "snapshotoom": "test_cssom_snapshot_oom.cpp", "snapshotcost": "test_cssom_snapshot_cost.cpp",
    "markupgen": "test_tree_generation.cpp", "indexretain": "test_css_rule_index_retain.cpp",
    "document": "test_cssom_document.cpp", "imports": "test_cssom_imports.cpp", "mediaquery": "test_cssom_media_query.cpp", "documentoom": "test_cssom_document_oom.cpp",
    "documentcost": "test_cssom_document_cost.cpp", "multidoc": "test_cssom_multidoc.cpp", "threads": "test_cssom_threads.cpp", "wptdocument": "test_cssom_wpt_document.cpp",
    "events": "test_cssom_events.cpp", "eventsoom": "test_cssom_events_oom.cpp", "markup": "test_cssom_markup.cpp", "markupoom": "test_cssom_markup_oom.cpp", "documentseeds": "test_cssom_document_fuzz_seeds.cpp",
    "featuremap": "test_cssom_feature_map.cpp",
}


if __name__ == "__main__":
    sys.exit(plant_lists.run(sys.argv, "check-cssom-plants", "CSSOM plants", plant_lists.load_programs(PROGRAMS, "CSS_CSSOM_PROGRAMS"), plant_lists.load_plants("CSS_CSSOM_PLANTS"), hang_is_seen=True))
