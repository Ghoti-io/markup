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
 * Logical properties (css_logical.h): the abstract-to-physical table of Writing Modes 4, 6.4, in every writing mode and direction; the 128
 * properties of the pin in their 20 groups, each understood; the map of every member in every flow; and the sharers of a slot.
 */

#include <map>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_compute_test_support.h"

using namespace cmp;

namespace {

GMARK_CSS_Flow flow(GMARK_CSS_Writing_Mode wm, GMARK_CSS_Direction d = GMARK_CSS_DIRECTION_LTR,
    GMARK_CSS_Text_Orientation to = GMARK_CSS_TEXT_ORIENTATION_MIXED) {
  GMARK_CSS_Flow f;
  f.writing_mode = wm;
  f.direction = d;
  f.text_orientation = to;
  return f;
}

std::string phys(const std::string & property, const GMARK_CSS_Flow & f) {
  GMARK_CSS_Property_Id out = 0;
  if (gmark_css_logical_map(R(), find(R(), property), &f, &out) != GMARK_CSS_OK) {
    return "<error>";
  }
  GMARK_CSS_Property_Info i;
  std::memset(&i, 0, sizeof i);
  gmark_css_registry_property_info(R(), out, &i);
  return i.name;
}

TEST(CssLogical, TheTableOfWritingModesMapsEveryFlowRelativeSideToAPhysicalOne) {
  struct Row {
    GMARK_CSS_Writing_Mode wm;
    const char * block_start;
    const char * block_end;
    const char * inline_start_ltr;
    const char * inline_start_rtl;
  };
  const Row rows[] = {
    {GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, "top", "bottom", "left", "right"},
    {GMARK_CSS_WRITING_MODE_VERTICAL_RL, "right", "left", "top", "bottom"},
    {GMARK_CSS_WRITING_MODE_SIDEWAYS_RL, "right", "left", "top", "bottom"},
    {GMARK_CSS_WRITING_MODE_VERTICAL_LR, "left", "right", "top", "bottom"},
    {GMARK_CSS_WRITING_MODE_SIDEWAYS_LR, "left", "right", "bottom", "top"},
  };
  auto opposite = [](const std::string & s) -> std::string {
    return s == "top" ? "bottom" : s == "bottom" ? "top" : s == "left" ? "right" : "left";
  };
  for (const Row & r : rows) {
    const GMARK_CSS_Flow ltr = flow(r.wm, GMARK_CSS_DIRECTION_LTR);
    const GMARK_CSS_Flow rtl = flow(r.wm, GMARK_CSS_DIRECTION_RTL);
    const std::string mode = gmark_css_writing_mode_name(r.wm);
    EXPECT_EQ(phys("margin-block-start", ltr), std::string("margin-") + r.block_start) << mode;
    EXPECT_EQ(phys("margin-block-end", ltr), std::string("margin-") + r.block_end) << mode;
    EXPECT_EQ(phys("margin-block-start", rtl), std::string("margin-") + r.block_start) << mode << ": the block side does not depend on the direction";
    EXPECT_EQ(phys("margin-inline-start", ltr), std::string("margin-") + r.inline_start_ltr) << mode << " ltr";
    EXPECT_EQ(phys("margin-inline-end", ltr), std::string("margin-") + opposite(r.inline_start_ltr)) << mode << " ltr";
    EXPECT_EQ(phys("margin-inline-start", rtl), std::string("margin-") + r.inline_start_rtl) << mode << " rtl";
    EXPECT_EQ(phys("margin-inline-end", rtl), std::string("margin-") + opposite(r.inline_start_rtl)) << mode << " rtl";
  }
}

TEST(CssLogical, SizesAreHeightAndWidthByTheBlockAxis) {
  EXPECT_EQ(phys("block-size", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "height");
  EXPECT_EQ(phys("inline-size", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "width");
  for (auto wm : {GMARK_CSS_WRITING_MODE_VERTICAL_RL, GMARK_CSS_WRITING_MODE_VERTICAL_LR, GMARK_CSS_WRITING_MODE_SIDEWAYS_RL, GMARK_CSS_WRITING_MODE_SIDEWAYS_LR}) {
    EXPECT_EQ(phys("block-size", flow(wm)), "width") << gmark_css_writing_mode_name(wm);
    EXPECT_EQ(phys("inline-size", flow(wm)), "height") << gmark_css_writing_mode_name(wm);
    EXPECT_EQ(phys("max-inline-size", flow(wm)), "max-height");
    EXPECT_EQ(phys("min-block-size", flow(wm)), "min-width");
  }
  EXPECT_EQ(phys("overflow-block", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "overflow-y");
  EXPECT_EQ(phys("overflow-inline", flow(GMARK_CSS_WRITING_MODE_VERTICAL_RL)), "overflow-y");
  EXPECT_EQ(phys("contain-intrinsic-inline-size", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "contain-intrinsic-width");
  EXPECT_EQ(phys("background-position-block", flow(GMARK_CSS_WRITING_MODE_VERTICAL_LR)), "background-position-x");
  EXPECT_EQ(phys("overscroll-behavior-inline", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "overscroll-behavior-x");
}

TEST(CssLogical, ACornerIsNamedByItsBlockSideAndItsInlineSide) {
  // start-start is the block-start, inline-start corner: top left in horizontal-tb ltr, top right in rtl
  EXPECT_EQ(phys("border-start-start-radius", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "border-top-left-radius");
  EXPECT_EQ(phys("border-start-start-radius", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_RTL)), "border-top-right-radius");
  EXPECT_EQ(phys("border-end-end-radius", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "border-bottom-right-radius");
  EXPECT_EQ(phys("border-start-end-radius", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "border-top-right-radius");
  EXPECT_EQ(phys("border-end-start-radius", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "border-bottom-left-radius");
  // vertical-rl ltr: block-start is right, inline-start is top: start-start is the top right corner
  EXPECT_EQ(phys("border-start-start-radius", flow(GMARK_CSS_WRITING_MODE_VERTICAL_RL)), "border-top-right-radius");
  EXPECT_EQ(phys("border-end-start-radius", flow(GMARK_CSS_WRITING_MODE_VERTICAL_RL)), "border-top-left-radius");
  // sideways-lr ltr: block-start is left, inline-start is bottom
  EXPECT_EQ(phys("border-start-start-radius", flow(GMARK_CSS_WRITING_MODE_SIDEWAYS_LR)), "border-bottom-left-radius");
  EXPECT_EQ(phys("corner-end-end-shape", flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB)), "corner-bottom-right-shape");
}

TEST(CssLogical, UprightForcesTheUsedDirectionToLtrInAVerticalModeOnly) {
  const GMARK_CSS_Flow rtl_upright_v = flow(GMARK_CSS_WRITING_MODE_VERTICAL_RL, GMARK_CSS_DIRECTION_RTL, GMARK_CSS_TEXT_ORIENTATION_UPRIGHT);
  EXPECT_EQ(gmark_css_flow_used_direction(&rtl_upright_v), GMARK_CSS_DIRECTION_LTR);
  EXPECT_EQ(phys("margin-inline-start", rtl_upright_v), "margin-top") << "the used direction is ltr: inline-start is the top";
  const GMARK_CSS_Flow rtl_mixed_v = flow(GMARK_CSS_WRITING_MODE_VERTICAL_RL, GMARK_CSS_DIRECTION_RTL, GMARK_CSS_TEXT_ORIENTATION_MIXED);
  EXPECT_EQ(gmark_css_flow_used_direction(&rtl_mixed_v), GMARK_CSS_DIRECTION_RTL);
  EXPECT_EQ(phys("margin-inline-start", rtl_mixed_v), "margin-bottom");
  const GMARK_CSS_Flow rtl_upright_h = flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_RTL, GMARK_CSS_TEXT_ORIENTATION_UPRIGHT);
  EXPECT_EQ(gmark_css_flow_used_direction(&rtl_upright_h), GMARK_CSS_DIRECTION_RTL) << "text-orientation has no effect in a horizontal mode";
  const GMARK_CSS_Flow rtl_upright_s = flow(GMARK_CSS_WRITING_MODE_SIDEWAYS_RL, GMARK_CSS_DIRECTION_RTL, GMARK_CSS_TEXT_ORIENTATION_UPRIGHT);
  EXPECT_EQ(gmark_css_flow_used_direction(&rtl_upright_s), GMARK_CSS_DIRECTION_RTL) << "a sideways mode typesets horizontally";
  EXPECT_EQ(gmark_css_flow_used_direction(nullptr), GMARK_CSS_DIRECTION_LTR);
}

TEST(CssLogical, ThePinHas128PropertiesIn20GroupsAndEveryOneIsUnderstood) {
  size_t members = 0;
  std::set<std::string> groups;
  const size_t n = gmark_css_registry_property_count(R());
  for (size_t id = 1; id <= n; id++) {
    GMARK_CSS_Property_Info info;
    ASSERT_TRUE(gmark_css_registry_property_info(R(), static_cast<GMARK_CSS_Property_Id>(id), &info));
    if (!info.logical_group) {
      continue;
    }
    members++;
    groups.insert(info.logical_group);
    GMARK_CSS_Logical_Member m;
    ASSERT_EQ(gmark_css_logical_member(R(), static_cast<GMARK_CSS_Property_Id>(id), &m), GMARK_CSS_OK) << info.name;
    EXPECT_NE(m.kind, GMARK_CSS_LOGICAL_NONE) << info.name;
    EXPECT_STREQ(m.group, info.logical_group);
  }
  EXPECT_EQ(members, 128u);
  EXPECT_EQ(groups.size(), 20u);
}

TEST(CssLogical, EveryMemberOfEveryGroupMapsToAPhysicalOneInEveryFlowAndTheSlotsAreCovered) {
  const GMARK_CSS_Writing_Mode modes[] = {GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_WRITING_MODE_VERTICAL_RL,
      GMARK_CSS_WRITING_MODE_VERTICAL_LR, GMARK_CSS_WRITING_MODE_SIDEWAYS_RL, GMARK_CSS_WRITING_MODE_SIDEWAYS_LR};
  const size_t n = gmark_css_registry_property_count(R());
  for (auto wm : modes) {
    for (auto d : {GMARK_CSS_DIRECTION_LTR, GMARK_CSS_DIRECTION_RTL}) {
      for (auto to : {GMARK_CSS_TEXT_ORIENTATION_MIXED, GMARK_CSS_TEXT_ORIENTATION_UPRIGHT}) {
        const GMARK_CSS_Flow f = flow(wm, d, to);
        std::map<std::string, std::set<size_t>> slots_seen;
        std::map<std::string, size_t> expected;
        for (size_t id = 1; id <= n; id++) {
          GMARK_CSS_Property_Info info;
          gmark_css_registry_property_info(R(), static_cast<GMARK_CSS_Property_Id>(id), &info);
          if (!info.logical_group) {
            continue;
          }
          GMARK_CSS_Property_Id p = 0;
          ASSERT_EQ(gmark_css_logical_map(R(), static_cast<GMARK_CSS_Property_Id>(id), &f, &p), GMARK_CSS_OK) << info.name;
          GMARK_CSS_Logical_Member pm;
          ASSERT_EQ(gmark_css_logical_member(R(), p, &pm), GMARK_CSS_OK);
          EXPECT_FALSE(pm.logical) << info.name << " maps to " << p << ", which is not physical";
          GMARK_CSS_Logical_Kind kind;
          size_t slot = 99;
          ASSERT_EQ(gmark_css_logical_slot(R(), static_cast<GMARK_CSS_Property_Id>(id), &f, &kind, &slot), GMARK_CSS_OK);
          size_t pslot = 98;
          ASSERT_EQ(gmark_css_logical_slot(R(), p, &f, nullptr, &pslot), GMARK_CSS_OK);
          EXPECT_EQ(slot, pslot) << info.name;
          slots_seen[info.logical_group].insert(slot);
          expected[info.logical_group] = kind == GMARK_CSS_LOGICAL_AXES ? 2 : 4;
        }
        for (auto & kv : slots_seen) {
          EXPECT_EQ(kv.second.size(), expected[kv.first]) << kv.first << " in " << gmark_css_writing_mode_name(wm);
        }
      }
    }
  }
}

TEST(CssLogical, ThePropertiesThatShareASlotAreThePhysicalOneAndTheFlowRelativeOnesThatMapToIt) {
  const GMARK_CSS_Flow f = flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB);
  std::set<std::string> names;
  size_t count = 0;
  ASSERT_EQ(gmark_css_logical_sharers(R(), find(R(), "margin-left"), &f, 0, &count, nullptr), GMARK_CSS_OK);
  for (size_t i = 0; i < count; i++) {
    GMARK_CSS_Property_Id p = 0;
    ASSERT_EQ(gmark_css_logical_sharers(R(), find(R(), "margin-left"), &f, i, nullptr, &p), GMARK_CSS_OK);
    GMARK_CSS_Property_Info info;
    gmark_css_registry_property_info(R(), p, &info);
    names.insert(info.name);
  }
  EXPECT_EQ(names, (std::set<std::string>{"margin-left", "margin-inline-start"}));
  const GMARK_CSS_Flow rtl = flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_RTL);
  ASSERT_EQ(gmark_css_logical_sharers(R(), find(R(), "margin-left"), &rtl, 0, &count, nullptr), GMARK_CSS_OK);
  names.clear();
  for (size_t i = 0; i < count; i++) {
    GMARK_CSS_Property_Id p = 0;
    gmark_css_logical_sharers(R(), find(R(), "margin-left"), &rtl, i, nullptr, &p);
    GMARK_CSS_Property_Info info;
    gmark_css_registry_property_info(R(), p, &info);
    names.insert(info.name);
  }
  EXPECT_EQ(names, (std::set<std::string>{"margin-left", "margin-inline-end"}));
  // an index past the count gives none
  GMARK_CSS_Property_Id p = 7;
  ASSERT_EQ(gmark_css_logical_sharers(R(), find(R(), "margin-left"), &rtl, 5, nullptr, &p), GMARK_CSS_OK);
  EXPECT_EQ(p, GMARK_CSS_PROPERTY_NONE);
}

TEST(CssLogical, APropertyInNoGroupIsRefusedAndAnAliasIsItsTarget) {
  const GMARK_CSS_Flow f = flow(GMARK_CSS_WRITING_MODE_HORIZONTAL_TB);
  GMARK_CSS_Property_Id p = 0;
  EXPECT_EQ(gmark_css_logical_map(R(), find(R(), "color"), &f, &p), GMARK_CSS_E_INVALID);
  GMARK_CSS_Logical_Member m;
  EXPECT_EQ(gmark_css_logical_member(R(), find(R(), "color"), &m), GMARK_CSS_OK);
  EXPECT_EQ(m.kind, GMARK_CSS_LOGICAL_NONE);
  EXPECT_EQ(m.group, nullptr);
  EXPECT_EQ(gmark_css_logical_map(R(), 0, &f, &p), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_logical_map(nullptr, find(R(), "margin-left"), &f, &p), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_logical_map(R(), find(R(), "margin-left"), nullptr, &p), GMARK_CSS_E_INVALID);
  EXPECT_EQ(phys("margin-left", f), "margin-left") << "a physical member maps to itself";
}

} // namespace
