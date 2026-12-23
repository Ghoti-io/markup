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
 * The presentational hints of MathML Core (gmark_cssom_document_register_mathml_presentational_hints(), GMARK_CSS_STYLE_MATHML_PRESENTATIONAL_HINTS): the probes of the inventory
 * (tools/css/mathml_hints_inventory.tsv, which tools/css/check-mathml-hints-inventory.py holds to the pinned specification), each run with the hints and without them so that a probe
 * cannot pass on a value that was there anyway; the values each attribute refuses; the place of the hints in the cascade; their separation from HTML's; the registration; and the style
 * computation without a document, every allocation of which can fail.
 *
 * And the `selection` of MathML 4's `maction` and the style of its `mscarries` (gmark_cssom_document_set_mathml_extensions()), which are none of MathML Core's hints.
 *
 * A probe's page may begin `ua:` (the CSS modules user-agent sheet, which holds MathML Core's, is registered in both runs).
 */

#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_synth_tree.h"
#include "../cssom_computed_test_support.h"
#include "../tree_test_support.h"

using namespace cc;

namespace {

/// A document of an HTML page (the parser puts `<math>` and what is in it in the MathML namespace), its MathML hints registered unless `hints` is false.
struct Mathed : Cs {
  explicit Mathed(const std::string & body, bool hints = true, bool ua = false) : Cs("<!DOCTYPE html>" + body) {
    if (ua) {
      EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(d(), GMARK_CSS_HTML_UA_CSS_MODULES, nullptr, nullptr), GMARK_CSS_OK);
    }
    if (hints) {
      EXPECT_EQ(gmark_cssom_document_register_mathml_presentational_hints(d(), nullptr), GMARK_CSS_OK);
    }
  }
};

/// The value of a property of `#x` in a math element of the page whose `#x` carries `attributes`: `<math style="font-size: 10px"><mrow>` around it, `<mn>1</mn>` inside it.
std::string of(const std::string & element, const std::string & attributes, const std::string & property, bool hints = true) {
  Mathed m("<div style='--c: red; color: black'><math style='font-size: 10px'><mrow><" + element + " id=x " + attributes + "><mn>1</mn></" + element + "></mrow></math></div>",
      hints);
  return m.value("#x", property);
}

struct Probe {
  std::string row, property, expected, page;
};

std::vector<Probe> probes() {
  std::vector<Probe> out;
  std::ifstream in("tools/css/mathml_hints_inventory.tsv");
  std::string line;
  while (std::getline(in, line)) {
    if (line.compare(0, 6, "probe\t")) {
      continue;
    }
    std::vector<std::string> f;
    size_t at = 0;
    for (size_t tab = line.find('\t'); tab != std::string::npos; tab = line.find('\t', at)) {
      f.push_back(line.substr(at, tab - at));
      at = tab + 1;
    }
    f.push_back(line.substr(at));
    EXPECT_EQ(f.size(), 5u) << line;
    if (f.size() == 5) {
      out.push_back({f[1], f[2], f[3], f[4]});
    }
  }
  return out;
}

std::string run(const Probe & p, bool hints) {
  std::string page = p.page;
  bool ua = false;
  if (page.compare(0, 3, "ua:") == 0) {
    ua = true;
    page.erase(0, 3);
  }
  Mathed m(page, hints, ua);
  return m.value("#x", p.property);
}

}  // namespace

TEST(MathmlHintsInventory, EveryProbeSaysItsValueWithTheHintsAndAnotherWithout) {
  const std::vector<Probe> all = probes();
  ASSERT_GE(all.size(), 10u) << "the inventory was not read (the test runs from the repository's root)";
  for (const Probe & p : all) {
    EXPECT_EQ(run(p, true), p.expected) << p.row << ": " << p.property << " of " << p.page;
    EXPECT_NE(run(p, false), p.expected) << p.row << " discriminates nothing: " << p.property << " of " << p.page;
  }
}

/* The global attributes, with the values each refuses. Chromium 156 answers each as here; Firefox 158 differs where it reads `mathcolor` as an HTML legacy color, trims `scriptlevel` and
   ignores a calc() `mathsize`, and the specification's text decides. */
TEST(MathmlHints, TheGlobalAttributesAndWhatTheyRefuse) {
  // dir: "an ASCII case-insensitive match to ltr or rtl", the whole value
  EXPECT_EQ(of("mrow", "dir=rtl", "direction"), "rtl");
  EXPECT_EQ(of("mrow", "dir=RtL", "direction"), "rtl");
  EXPECT_EQ(of("mrow", "dir=auto", "direction"), "ltr");
  EXPECT_EQ(of("mrow", "dir=' rtl'", "direction"), "ltr");
  // mathcolor, mathbackground: a <color>, the attribute's own text
  EXPECT_EQ(of("mrow", "mathcolor=red", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(of("mrow", "mathcolor='var(--c)'", "color"), "rgb(0, 0, 0)") << "a substitution function is no <color>";
  EXPECT_EQ(of("mrow", "mathcolor=f00", "color"), "rgb(0, 0, 0)") << "not the HTML legacy color parsing";
  EXPECT_EQ(of("mrow", "mathbackground='rgb(1 2 3)'", "background-color"), "rgb(1, 2, 3)");
  EXPECT_EQ(of("mrow", "mathbackground=initial", "background-color"), "rgba(0, 0, 0, 0)") << "a CSS-wide keyword is no <color>";
  // mathsize: a <length-percentage>
  EXPECT_EQ(of("mrow", "mathsize=150%", "font-size"), "15px");
  EXPECT_EQ(of("mrow", "mathsize=2em", "font-size"), "20px");
  EXPECT_EQ(of("mrow", "mathsize='calc(10px + 1em)'", "font-size"), "20px");
  for (const char * no : {"small", "larger", "math", "big", "15", "-5px", "inherit", "fit-content(1px)"}) {
    EXPECT_EQ(of("mrow", std::string("mathsize='") + no + "'", "font-size"), "10px") << no;
  }
  // displaystyle: true is normal, false is compact
  EXPECT_EQ(of("mrow", "displaystyle=true", "math-style"), "normal");
  EXPECT_EQ(of("mrow", "displaystyle=TRUE", "math-style"), "normal");
  {
    Mathed m("<math><mrow displaystyle=false><mrow id=x displaystyle=yes></mrow><mrow id=y displaystyle=true></mrow></mrow></math>");
    EXPECT_EQ(m.value("#x", "math-style"), "compact") << "no hint: inherited";
    EXPECT_EQ(m.value("#y", "math-style"), "normal");
  }
  // scriptlevel: +U add(U), -U add(-U), U
  EXPECT_EQ(of("mrow", "scriptlevel=+2", "math-depth"), "2");
  EXPECT_EQ(of("mrow", "scriptlevel=-1", "math-depth"), "-1");
  EXPECT_EQ(of("mrow", "scriptlevel=02", "math-depth"), "2");
  for (const char * no : {"+ 1", "1.5", " 2", "--1", "1e1", "+", "", "a"}) {
    EXPECT_EQ(of("mrow", std::string("scriptlevel='") + no + "'", "math-depth"), "0") << "'" << no << "'";
  }
  {
    Mathed m("<math style='font-size: 10px'><mrow scriptlevel=3><mrow id=x scriptlevel=+2><mn>1</mn></mrow><mrow id=y scriptlevel=-1></mrow></mrow></math>");
    EXPECT_EQ(m.value("#x", "math-depth"), "5") << "add() is of the inherited depth";
    EXPECT_EQ(m.value("#y", "math-depth"), "2");
  }
  // without the registration, none
  EXPECT_EQ(of("mrow", "dir=rtl mathcolor=red mathsize=2em displaystyle=true scriptlevel=2", "direction", false), "ltr");
  EXPECT_EQ(of("mrow", "dir=rtl mathcolor=red mathsize=2em displaystyle=true scriptlevel=2", "color", false), "rgb(0, 0, 0)");
  EXPECT_EQ(of("mrow", "dir=rtl mathcolor=red mathsize=2em displaystyle=true scriptlevel=2", "math-depth", false), "0");
}

/* The attributes of one element: `mathvariant` of `mi`, the `width` of `mspace` and `mpadded`, and the `height` and `depth` of `mspace`, "present, valid and not a percentage". */
TEST(MathmlHints, TheAttributesOfOneElement) {
  {
    Mathed m("<math><mi id=x mathvariant=normal>x</mi><mi id=y mathvariant=bold>x</mi><mn id=z mathvariant=normal>1</mn></math>", true, true);
    EXPECT_EQ(m.value("#x", "text-transform"), "none");
    EXPECT_EQ(m.value("#y", "text-transform"), "math-auto") << "\"Otherwise it has no effects\" (Firefox 158 answers none)";
    EXPECT_EQ(m.value("#z", "text-transform"), "none");
  }
  {
    // a user sheet is below the hints, so the mn of a user rule shows that mathvariant of an mn is no hint
    Mathed m("<math><mn id=x mathvariant=normal>1</mn><mi id=y mathvariant=normal>x</mi></math>");
    GMARK_CSS_Tree * tree = nullptr;
    GMARK_CSS_Sheet * sheet = nullptr;
    const std::string css = "@namespace url(http://www.w3.org/1998/Math/MathML); mn, mi { text-transform: uppercase }";
    ASSERT_EQ(gmark_css_parse_stylesheet(css.data(), css.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
    ASSERT_EQ(gmark_css_sheet_compile(tree, R(), nullptr, &sheet, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(gmark_cssom_document_register_sheet(m.d(), GMARK_CSS_ORIGIN_USER, sheet, nullptr), GMARK_CSS_OK);
    gmark_css_sheet_free(sheet);
    gmark_css_tree_free(tree);
    EXPECT_EQ(m.value("#x", "text-transform"), "uppercase");
    EXPECT_EQ(m.value("#y", "text-transform"), "none") << "the hint is above the user origin";
  }
  EXPECT_EQ(of("mspace", "width=2em", "width"), "20px");
  for (const char * no : {"10%", "calc(10% + 5px)", "fit-content(1px)", "auto", "-5px", "10"}) {
    EXPECT_EQ(of("mspace", std::string("width='") + no + "'", "width"), "auto") << no;
    EXPECT_EQ(of("mpadded", std::string("width='") + no + "'", "width"), "auto") << no;
  }
  EXPECT_EQ(of("mpadded", "width=7px", "width"), "7px");
  EXPECT_EQ(of("mspace", "height=5px depth=3px", "height"), "8px");
  EXPECT_EQ(of("mspace", "height=1em depth=3px", "height"), "13px");
  EXPECT_EQ(of("mspace", "height=5px", "height"), "5px");
  EXPECT_EQ(of("mspace", "depth=3px", "height"), "3px");
  EXPECT_EQ(of("mspace", "height=10% depth=3px", "height"), "3px");
  EXPECT_EQ(of("mspace", "height=5px depth=small", "height"), "5px");
  EXPECT_EQ(of("mspace", "height=-5px depth=3px", "height"), "0px") << "calc(-5px + 3px) is a valid height, whose -2px is clamped to the range of height";
  /* a math function in width, height and depth is invalid in both browsers, though it is a <length-percentage>; of mathsize one of them takes it, as the text does */
  for (const char * no : {"calc(10px)", "calc(5px + 5px)", "CALC(10px)", "min(10px, 20px)", "clamp(1px, 10px, 20px)", "abs(-10px)", "hypot(6px, 8px)"}) {
    const std::string v = std::string("'") + no + "'";
    EXPECT_EQ(of("mspace", "width=" + v, "width"), "auto") << no;
    EXPECT_EQ(of("mpadded", "width=" + v, "width"), "auto") << no;
    EXPECT_EQ(of("mspace", "height=" + v, "height"), "auto") << no;
    EXPECT_EQ(of("mspace", "depth=" + v, "height"), "auto") << no;
    EXPECT_EQ(of("mspace", "height=" + v + " depth=6px", "height"), "6px") << no << ": as absent";
    EXPECT_EQ(of("mspace", "height=4px depth=" + v, "height"), "4px") << no << ": as absent";
    EXPECT_EQ(of("mrow", "mathsize=" + v, "font-size"), "10px") << no;
  }
  EXPECT_EQ(of("mrow", "mathsize='calc(1em + 7px)'", "font-size"), "17px");
  EXPECT_EQ(of("mpadded", "height=5px depth=3px", "height"), "auto") << "mpadded's height is layout's (its requested height), no hint";
  EXPECT_EQ(of("mrow", "width=5px height=5px", "width"), "auto") << "an mrow's width is no hint";
}

/* "presentational hint": the author presentational hint origin, which every author declaration beats; and the HTML hints and the MathML hints are separate opt-ins. */
TEST(MathmlHints, TheyAreHintsOfTheirOwnOptIn) {
  {
    Mathed m("<style>#y { direction: ltr }</style><math><mrow id=x dir=rtl></mrow><mrow id=y dir=rtl></mrow></math><p id=z dir=rtl mathcolor=red></p>");
    EXPECT_EQ(m.value("#x", "direction"), "rtl");
    EXPECT_EQ(m.value("#y", "direction"), "ltr") << "an author rule beats the hint";
    EXPECT_NE(m.value("#z", "color"), "rgb(255, 0, 0)") << "an HTML element's mathcolor is no hint";
    EXPECT_EQ(m.value("#z", "direction"), "ltr") << "nor its dir (HTML's dir is a rule of its user-agent sheet, which is not registered here)";
  }
  {
    Mathed m("<math><mspace id=x width=12px></mspace></math><table id=y width=30><tbody><tr><td>x</td></tr></tbody></table>", false);
    EXPECT_EQ(gmark_cssom_document_register_html_presentational_hints(m.d(), nullptr, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(m.value("#y", "width"), "30px");
    EXPECT_EQ(m.value("#x", "width"), "auto") << "the HTML hints carry none of MathML's";
    EXPECT_EQ(gmark_cssom_document_register_mathml_presentational_hints(m.d(), nullptr), GMARK_CSS_OK);
    EXPECT_EQ(m.value("#x", "width"), "12px");
    EXPECT_EQ(gmark_cssom_document_register_mathml_presentational_hints(m.d(), nullptr), GMARK_CSS_E_INVALID_STATE);
    GMARK_CSSOM_Outcome out{};
    EXPECT_EQ(gmark_cssom_document_unregister_mathml_presentational_hints(m.d(), &out), GMARK_CSS_OK);
    EXPECT_EQ(out.kind, GMARK_CSSOM_CHANGED);
    EXPECT_EQ(m.value("#x", "width"), "auto");
    EXPECT_EQ(m.value("#y", "width"), "30px");
    EXPECT_EQ(gmark_cssom_document_unregister_mathml_presentational_hints(m.d(), nullptr), GMARK_CSS_E_NOT_FOUND);
  }
  {
    Mathed m("<math><mspace id=x width=12px></mspace></math>");
    EXPECT_EQ(m.value("#x", "width"), "12px");
    EXPECT_EQ(gmark_tree_element_set_attribute(m.el("#x"), nullptr, nullptr, "width", "3px", 3), GMARK_TREE_OK);
    EXPECT_EQ(m.value("#x", "width"), "3px") << "a changed attribute is read again";
  }
  EXPECT_EQ(gmark_cssom_document_register_mathml_presentational_hints(nullptr, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_unregister_mathml_presentational_hints(nullptr, nullptr), GMARK_CSS_E_INVALID);
}

namespace {

const char * const MATHML = "http://www.w3.org/1998/Math/MathML";

/// A synthetic tree of MathML elements with every hinted attribute, for the computation without a document.
struct MathTree {
  synth::Tree t;
  int math, mrow, mi, mspace, mpadded;
  MathTree() {
    math = t.add(0, "math");
    mrow = t.add(math, "mrow");
    mi = t.add(mrow, "mi");
    mspace = t.add(mrow, "mspace");
    mpadded = t.add(mrow, "mpadded");
    for (synth::El & e : t.e) {
      e.ns = MATHML;
    }
    t.e[mrow].attrs = {{"dir", "rtl"}, {"mathcolor", "red"}, {"mathbackground", "notacolor"}, {"mathsize", "2em"}, {"displaystyle", "false"}, {"scriptlevel", "+1"}};
    t.e[mi].attrs = {{"mathvariant", "normal"}};
    t.e[mspace].attrs = {{"width", "3px"}, {"height", "1px"}, {"depth", "2px"}};
    t.e[mpadded].attrs = {{"width", "4px"}};
  }
};

}  // namespace

/* Without a document: the source bit of the style options, and the diagnostic of a hint whose value the property refuses. */
TEST(MathmlHints, TheStyleComputationReadsThemWhenAsked) {
  MathTree mt;
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.elements = &mt.t.table;
  GMARK_CSS_Compute_Context * cc = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &co, &cc, nullptr), GMARK_CSS_OK);
  const auto value = [&](const GMARK_CSS_Computed_Style * s, const char * property) {
    char * text = nullptr;
    size_t n = 0;
    const GMARK_CSS_Value * root = gmark_css_computed_root(s, gmark_css_registry_find_property(R(), property, std::strlen(property)));
    if (!root || gmark_css_serialize_value_buffer(root, nullptr, &text, &n) != GMARK_CSS_OK) {
      return std::string("<none>");
    }
    std::string v(text, n);
    gmark_css_serialize_buffer_free(nullptr, text);
    return v;
  };
  for (bool asked : {false, true}) {
    GMARK_CSS_Style_Options so = gmark_css_style_options_default();
    if (asked) {
      so.sources |= GMARK_CSS_STYLE_MATHML_PRESENTATIONAL_HINTS;
    }
    GMARK_CSS_Computed_Style * style = nullptr;
    ASSERT_EQ(gmark_css_style_compute(cc, synth::Tree::H(mt.mrow), nullptr, nullptr, 0, &so, &style, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(value(style, "direction"), asked ? "rtl" : "ltr");
    EXPECT_EQ(value(style, "math-style"), asked ? "compact" : "normal");
    EXPECT_EQ(value(style, "math-depth"), asked ? "1" : "0");
    EXPECT_EQ(value(style, "font-size"), asked ? "32px" : "16px");
    EXPECT_EQ(gmark_css_computed_diagnostic_total(style), asked ? 1u : 0u);
    GMARK_CSS_Style_Diagnostic d{};
    if (asked && gmark_css_computed_diagnostic(style, 0, &d)) {
      EXPECT_EQ(d.source, GMARK_CSS_STYLE_SOURCE_MATHML_HINT);
      EXPECT_EQ(d.kind, GMARK_CSS_STYLE_DIAG_INVALID_VALUE);
      EXPECT_EQ(std::string(d.name.data, d.name.length), "mathbackground");
    }
    gmark_css_computed_free(style);
    style = nullptr;
    ASSERT_EQ(gmark_css_style_compute(cc, synth::Tree::H(mt.mspace), nullptr, nullptr, 0, &so, &style, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(value(style, "width"), asked ? "3px" : "auto");
    EXPECT_EQ(value(style, "height"), asked ? "3px" : "auto");
    gmark_css_computed_free(style);
  }
  gmark_css_compute_context_free(cc);
}

TEST(MathmlHints, EveryAllocationOfAStyleWithHintsCanFail) {
  MathTree mt;
  FaultAllocator fa;
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.elements = &mt.t.table;
  co.allocator = &fa.alloc;
  GMARK_CSS_Compute_Context * cc = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &co, &cc, nullptr), GMARK_CSS_OK);
  for (int element : {mt.mrow, mt.mi, mt.mspace, mt.mpadded}) {
    size_t failures = 0;
    for (size_t n = 1; n < 100000; n++) {
      GMARK_CSS_Style_Options so = gmark_css_style_options_default();
      so.sources |= GMARK_CSS_STYLE_MATHML_PRESENTATIONAL_HINTS;
      GMARK_CSS_Computed_Style * style = nullptr;
      const size_t before = fa.live.size();
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_css_style_compute(cc, synth::Tree::H(element), nullptr, nullptr, 0, &so, &style, nullptr);
      const bool failed = fa.failed;
      fa.disarm();
      if (st == GMARK_CSS_OK) {
        gmark_css_computed_free(style);
      }
      else {
        EXPECT_EQ(st, GMARK_CSS_E_OOM) << element << " allocation " << n;
        EXPECT_EQ(style, nullptr);
        failures++;
      }
      EXPECT_LE(fa.live.size(), before) << element << " allocation " << n;
      if (!failed) {
        break;
      }
    }
    EXPECT_GT(failures, 3u) << element;
  }
  gmark_css_compute_context_free(cc);
  EXPECT_EQ(fa.live.size(), 0u);
  EXPECT_EQ(fa.bad_frees, 0u);
}

/* ---- the selection of maction ---- */

namespace {

/// The `display` of the children `#a`, `#b` and `#c` of an `maction` with `attributes`, Core's user-agent sheet being there and the selection asked for unless `on` is false.
std::string shown(const std::string & attributes, bool on = true, const std::string & style = "", const std::string & b = "<mrow id=b></mrow>") {
  Mathed m("<style>" + style + "</style><math><maction id=m " + attributes + "><mi id=a>x</mi>" + b + "<mn id=c>1</mn></maction></math>", false, true);
  if (on) {
    EXPECT_EQ(gmark_cssom_document_set_mathml_extensions(m.d(), GMARK_CSS_STYLE_MATHML_ACTION_SELECTION, nullptr), GMARK_CSS_OK);
  }
  return m.value("#a", "display") + ", " + m.value("#b", "display") + ", " + m.value("#c", "display");
}

const char * const FIRST = "block math, none, none";

}  // namespace

TEST(MathmlSelection, TheSelectedChildIsShownAndNoOther) {
  EXPECT_EQ(shown(""), FIRST);
  EXPECT_EQ(shown("selection=1"), FIRST);
  EXPECT_EQ(shown("selection=2"), "none, block math, none");
  EXPECT_EQ(shown("selection=3 actiontype=toggle"), "none, none, block math");
  EXPECT_EQ(shown("selection=002"), "none, block math, none") << "leading zeros are digits";
  for (const char * no : {"0", "00", "4", "99999999999999999999999999", "18446744073709551618", "-2", "+2", "2.0", " 2", "2 ", "", "x", "2x"}) {
    EXPECT_EQ(shown(std::string("selection='") + no + "'"), FIRST) << no;
  }
  EXPECT_EQ(shown("selection=2", false), FIRST) << "MathML Core: not asked for";
}

TEST(MathmlSelection, TheSelectedChildHasTheDisplayOfItsElement) {
  EXPECT_EQ(shown("selection=2", true, "", "<mtable id=b></mtable>"), "none, inline-table, none");
  EXPECT_EQ(shown("selection=2", true, "", "<mtr id=b></mtr>"), "none, table-row, none");
  EXPECT_EQ(shown("selection=2", true, "", "<mtd id=b></mtd>"), "none, table-cell, none");
  EXPECT_EQ(shown("selection=2", true, "", "<math id=b></math>"), "none, math, none");
  EXPECT_EQ(shown("selection=2", true, "", "<math id=b display=BLOCK></math>"), "none, block math, none");
  /* the same elements, where no maction hides them */
  Mathed m("<math><mtable id=a></mtable><mtr id=b></mtr><mtd id=c></mtd><math id=d></math><math id=e display=block></math><mrow id=f></mrow></math>", false, true);
  EXPECT_EQ(m.value("#a", "display"), "inline-table");
  EXPECT_EQ(m.value("#b", "display"), "table-row");
  EXPECT_EQ(m.value("#c", "display"), "table-cell");
  EXPECT_EQ(m.value("#d", "display"), "math");
  EXPECT_EQ(m.value("#e", "display"), "block math");
  EXPECT_EQ(m.value("#f", "display"), "block math");
}

TEST(MathmlSelection, AnAuthorStillDecides) {
  EXPECT_EQ(shown("selection=2", true, "#b { display: none }"), "none, none, none");
  EXPECT_EQ(shown("selection=2", true, "#a { display: inline math }"), "math, block math, none");
  EXPECT_EQ(shown("selection=2", true, "#b { display: revert }"), "none, none, none") << "to the user-agent sheet, which hides it";
}

TEST(MathmlSelection, OnlyChildrenOfAnActionOfMathmlAreTold) {
  Mathed m("<math><mrow selection=2><mi id=a>x</mi><mi id=b>y</mi></mrow><maction selection=2><mrow id=c><mi id=d>x</mi></mrow><mrow id=e><mi id=f>x</mi><mi id=g>y</mi></mrow></maction></math>"
           "<maction selection=2><span id=h></span><span id=i style='display: block'></span></maction>", false, true);
  EXPECT_EQ(gmark_cssom_document_set_mathml_extensions(m.d(), GMARK_CSS_STYLE_MATHML_ACTION_SELECTION, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#a", "display"), "block math");
  EXPECT_EQ(m.value("#b", "display"), "block math");
  EXPECT_EQ(m.value("#c", "display"), "none");
  EXPECT_EQ(m.value("#d", "display"), "block math") << "a grandchild is told nothing";
  EXPECT_EQ(m.value("#e", "display"), "block math");
  EXPECT_EQ(m.value("#f", "display"), "block math");
  EXPECT_EQ(m.value("#g", "display"), "block math");
  EXPECT_EQ(m.value("#h", "display"), "inline") << "an maction of HTML is none";
}

TEST(MathmlSelection, AChangeIsSeenAndTheOptInIsItsOwn) {
  Mathed m("<math><maction id=m selection=2><mi id=a dir=rtl>x</mi><mi id=b>y</mi></maction></math>", false, true);
  const auto both = [&] { return m.value("#a", "display") + ", " + m.value("#b", "display"); };
  EXPECT_EQ(both(), "block math, none");
  GMARK_CSSOM_Outcome out{};
  EXPECT_EQ(gmark_cssom_document_set_mathml_extensions(m.d(), GMARK_CSS_STYLE_MATHML_ACTION_SELECTION, &out), GMARK_CSS_OK);
  EXPECT_EQ(out.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(gmark_cssom_document_set_mathml_extensions(m.d(), 0x1000u, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(both(), "none, block math");
  EXPECT_EQ(m.value("#a", "direction"), "ltr") << "Core's hints are not registered with it";
  EXPECT_EQ(gmark_tree_element_set_attribute(m.el("#m"), nullptr, nullptr, "selection", "1", 1), GMARK_TREE_OK);
  EXPECT_EQ(both(), "block math, none") << "a changed attribute of the parent is read again";
  EXPECT_EQ(gmark_tree_element_set_attribute(m.el("#m"), nullptr, nullptr, "selection", "2", 1), GMARK_TREE_OK);
  EXPECT_EQ(both(), "none, block math");
  EXPECT_EQ(gmark_cssom_document_set_mathml_extensions(m.d(), 0, &out), GMARK_CSS_OK);
  EXPECT_EQ(both(), "block math, none");
  EXPECT_EQ(gmark_cssom_document_set_mathml_extensions(m.d(), 0, &out), GMARK_CSS_OK);
  EXPECT_EQ(out.kind, GMARK_CSSOM_UNCHANGED) << "nothing to change";
  EXPECT_EQ(gmark_cssom_document_set_mathml_extensions(nullptr, 0, nullptr), GMARK_CSS_E_INVALID);
}

/* Without a document, where every allocation of it can fail and a callback it needs may be absent. */
TEST(MathmlSelection, TheStyleComputationReadsItWhenAsked) {
  synth::Tree t;
  const int math = t.add(0, "math"), action = t.add(math, "maction"), a = t.add(action, "mi"), b = t.add(action, "math"), c = t.add(action, "mi");
  for (synth::El & e : t.e) {
    e.ns = MATHML;
  }
  t.e[action].attrs = {{"selection", "2"}};
  t.e[b].attrs = {{"display", "block"}};
  t.table.sibling_index = [](void * u, GMARK_CSS_Element_Handle h) {
    const synth::Tree * tree = static_cast<synth::Tree *>(u);
    size_t n = 1;
    for (GMARK_CSS_Element_Handle p = tree->table.previous_sibling(u, h); p; p = tree->table.previous_sibling(u, p)) {
      n++;
    }
    return n;
  };
  t.table.sibling_count = [](void * u, GMARK_CSS_Element_Handle h) {
    const synth::Tree * tree = static_cast<synth::Tree *>(u);
    size_t n = tree->table.sibling_index(u, h);
    for (GMARK_CSS_Element_Handle p = tree->table.next_sibling(u, h); p; p = tree->table.next_sibling(u, p)) {
      n++;
    }
    return n;
  };
  FaultAllocator fa;
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.elements = &t.table;
  co.allocator = &fa.alloc;
  GMARK_CSS_Compute_Context * cc = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &co, &cc, nullptr), GMARK_CSS_OK);
  const GMARK_CSS_Property_Id display = gmark_css_registry_find_property(R(), "display", 7);
  /* (Where nothing is given it is `block`: each is computed without a parent's style, as a root element.) */
  const struct { int element; const char * value; } wanted[] = {{a, "none"}, {b, "block math"}, {c, "block"}, {action, "block"}};
  for (const auto & w : wanted) {
    GMARK_CSS_Style_Options so = gmark_css_style_options_default();
    so.sources |= GMARK_CSS_STYLE_MATHML_ACTION_SELECTION;
    for (size_t n = 1; n < 100000; n++) {
      GMARK_CSS_Computed_Style * style = nullptr;
      const size_t before = fa.live.size();
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_css_style_compute(cc, synth::Tree::H(w.element), nullptr, nullptr, 0, &so, &style, nullptr);
      const bool failed = fa.failed;
      fa.disarm();
      if (failed) {
        EXPECT_EQ(st, GMARK_CSS_E_OOM) << w.element << " allocation " << n;
        EXPECT_LE(fa.live.size(), before) << w.element << " allocation " << n;
        continue;
      }
      ASSERT_EQ(st, GMARK_CSS_OK);
      char * text = nullptr;
      size_t length = 0;
      ASSERT_EQ(gmark_css_serialize_value_buffer(gmark_css_computed_root(style, display), nullptr, &text, &length), GMARK_CSS_OK);
      EXPECT_EQ(std::string(text, length), w.value) << w.element;
      gmark_css_serialize_buffer_free(nullptr, text);
      gmark_css_computed_free(style);
      break;
    }
  }
  gmark_css_compute_context_free(cc);
  EXPECT_EQ(fa.live.size(), 0u);
  for (auto absent : {&GMARK_CSS_Element_Interface::sibling_index, &GMARK_CSS_Element_Interface::sibling_count}) {
    GMARK_CSS_Element_Interface less = t.table;
    less.*absent = nullptr;
    co.elements = &less;
    co.allocator = nullptr;
    ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &co, &cc, nullptr), GMARK_CSS_OK);
    GMARK_CSS_Style_Options so = gmark_css_style_options_default();
    so.sources |= GMARK_CSS_STYLE_MATHML_ACTION_SELECTION;
    GMARK_CSS_Computed_Style * style = nullptr;
    const int e = absent == &GMARK_CSS_Element_Interface::sibling_index ? b : a;
    EXPECT_EQ(gmark_css_style_compute(cc, synth::Tree::H(e), nullptr, nullptr, 0, &so, &style, nullptr), GMARK_CSS_E_UNSUPPORTED);
    gmark_css_computed_free(style);
    gmark_css_compute_context_free(cc);
  }
}

/* ---- the carries of elementary math ---- */

namespace {

/// `math-style, math-depth, font-size` of an `mscarries` with `attributes` in text of 20px at `math-depth` 1.
std::string carries(const std::string & attributes, unsigned extensions = GMARK_CSS_STYLE_MATHML_CARRIES, const std::string & element = "mscarries") {
  Mathed m("<math style='font-size: 20px; math-depth: 1; math-style: normal'><" + element + " id=x " + attributes + "></" + element + "></math>", true, true);
  EXPECT_EQ(gmark_cssom_document_set_mathml_extensions(m.d(), extensions, nullptr), GMARK_CSS_OK);
  return m.value("#x", "math-style") + ", " + m.value("#x", "math-depth") + ", " + m.value("#x", "font-size");
}

}  // namespace

TEST(MathmlCarries, AreSmallerWhereTheyAreAskedFor) {
  EXPECT_EQ(carries(""), "compact, 2, 12px");
  EXPECT_EQ(carries("", 0), "normal, 1, 20px") << "MathML Core";
  EXPECT_EQ(carries("", GMARK_CSS_STYLE_MATHML_ACTION_SELECTION), "normal, 1, 20px");
  EXPECT_EQ(carries("", GMARK_CSS_STYLE_MATHML_CARRIES, "mscarry"), "normal, 1, 20px");
  for (const auto & [value, size] : std::vector<std::pair<std::string, std::string>>{{"0.5", "10px"}, {".25", "5px"}, {"2.", "40px"}, {"1", "20px"}, {"007", "140px"}}) {
    EXPECT_EQ(carries("scriptsizemultiplier=" + value), "compact, 2, " + size) << value;
  }
  for (const char * no : {"", ".", "-1", "+1", "1e1", "50%", "1.2.3", " 1", "x", "1) + (1"}) {
    EXPECT_EQ(carries(std::string("scriptsizemultiplier='") + no + "'"), "compact, 2, 12px") << no;
  }
}

TEST(MathmlCarries, TheAttributesOfTheElementWin) {
  EXPECT_EQ(carries("displaystyle=true"), "normal, 2, 12px");
  EXPECT_EQ(carries("scriptlevel=5"), "compact, 5, 12px");
  EXPECT_EQ(carries("mathsize=30px"), "compact, 2, 30px");
  EXPECT_EQ(carries("style='font-size: 9px'"), "compact, 2, 9px");
}

TEST(MathmlCarries, EveryAllocationCanFail) {
  synth::Tree t;
  const int x = t.add(t.add(0, "math"), "mscarries");
  for (synth::El & e : t.e) {
    e.ns = MATHML;
  }
  t.e[x].attrs = {{"scriptsizemultiplier", "0.5"}};
  FaultAllocator fa;
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.elements = &t.table;
  co.allocator = &fa.alloc;
  GMARK_CSS_Compute_Context * cc = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &co, &cc, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Style_Options so = gmark_css_style_options_default();
  so.sources |= GMARK_CSS_STYLE_MATHML_CARRIES;
  size_t failures = 0;
  for (bool failed = true; failed;) {
    GMARK_CSS_Computed_Style * style = nullptr;
    fa.arm(++failures);
    const GMARK_CSS_Status st = gmark_css_style_compute(cc, synth::Tree::H(x), nullptr, nullptr, 0, &so, &style, nullptr);
    failed = fa.failed;
    fa.disarm();
    EXPECT_EQ(st, failed ? GMARK_CSS_E_OOM : GMARK_CSS_OK) << failures;
    gmark_css_computed_free(style);
  }
  EXPECT_GT(failures, 3u);
  gmark_css_compute_context_free(cc);
  EXPECT_EQ(fa.live.size(), 0u);
}
