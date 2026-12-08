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
 * The driver of the computed-length audit (tools/css/length-audit.py) and of the calculation-tree gate (tools/css/check-length-tree.py).
 * It computes what it is told with the library and prints what the library answered; it knows no reference and judges nothing, so the
 * arithmetic that the answers are compared with is written once, in Python, in exact rational numbers.
 *
 *     length_audit audit      cases on stdin, one per line, answers on stdout
 *     length_audit tree       the registry's properties, probed for the calculation tree, on stdout
 *     length_audit info p...  the registry's percentages and computed-value prose of properties
 *
 * A case of `audit` is seven tab-separated fields: an id; the environment (`key=number` words: vw vh svw svh dvw dvh, font (the size of
 * `medium`), cqw cqh); the declarations of the ancestors from the root down, separated by ` @@ ` (`-` for none); the declarations of the
 * element; the property whose computed value is read; the percentage basis in px (`-` for none). The answer is `id`, a tab, and either
 * `px` and the number as a hexadecimal float (a length that is one number, or a calculation that was resolved against the basis through
 * gmark_css_math_resolve()), `num`, `pct` (the number, its remainder, and the length gmark_css_percentage_resolve() makes of it against the basis, `-` for none) and the same, `tree` (a calculation that is still one: no basis was given), or `err` and what
 * the library said.
 *
 * The answers of `tree` are `property`, a tab, the probe, a tab, and a verdict: `ok`, `collapsed` (the value has no calculation and no
 * percentage though the declared value had one), `wrong` (the calculation resolves to another number than the probe's), `rejected` (the
 * property does not take the probe: it is not in the population of the probe), or `err`. The probes are in this file, listed by `--probes`.
 */

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <ghoti.io/markup/css.h>

namespace {

struct EnvSpec {
  GMARK_CSS_Environment env;
  double cq[2] = {0.0, 0.0};  // width, height
  bool have_cq = false;
};

GMARK_CSS_Status container_cb(void * user, GMARK_CSS_Element_Handle, GMARK_CSS_Container_Axis axis, double * px, bool * found) {
  const EnvSpec * e = static_cast<const EnvSpec *>(user);
  if (e->have_cq) {
    *px = (axis == GMARK_CSS_CONTAINER_WIDTH || axis == GMARK_CSS_CONTAINER_INLINE) ? e->cq[0] : e->cq[1];
    *found = true;
  }
  return GMARK_CSS_OK;
}

std::vector<std::string> split(const std::string & s, char sep) {
  std::vector<std::string> out;
  size_t pos = 0;
  while (true) {
    const size_t at = s.find(sep, pos);
    if (at == std::string::npos) {
      out.push_back(s.substr(pos));
      return out;
    }
    out.push_back(s.substr(pos, at - pos));
    pos = at + 1;
  }
}

std::vector<std::string> split_str(const std::string & s, const std::string & sep) {
  std::vector<std::string> out;
  size_t pos = 0;
  while (true) {
    const size_t at = s.find(sep, pos);
    if (at == std::string::npos) {
      out.push_back(s.substr(pos));
      return out;
    }
    out.push_back(s.substr(pos, at - pos));
    pos = at + sep.size();
  }
}

std::string trim(std::string s) {
  while (!s.empty() && s.front() == ' ') {
    s.erase(s.begin());
  }
  while (!s.empty() && s.back() == ' ') {
    s.pop_back();
  }
  return s;
}

/// A declaration block from `name: value; name: value`. False when a declaration was not taken.
bool fill_block(GMARK_CSS_Declaration_Block * b, const std::string & text, std::string * why) {
  for (const std::string & raw : split(text, ';')) {
    const std::string decl = trim(raw);
    if (decl.empty()) {
      continue;
    }
    const size_t colon = decl.find(':');
    if (colon == std::string::npos) {
      *why = "no colon in " + decl;
      return false;
    }
    const std::string name = trim(decl.substr(0, colon)), value = trim(decl.substr(colon + 1));
    GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
    const GMARK_CSS_Status st = gmark_css_block_add_text(b, name.data(), name.size(), value.data(), value.size(), false, nullptr, &outcome, nullptr);
    if (st != GMARK_CSS_OK || (outcome != GMARK_CSS_PROP_RESULT_VALID && outcome != GMARK_CSS_PROP_RESULT_WIDE && outcome != GMARK_CSS_PROP_RESULT_PENDING)) {
      *why = "rejected " + decl;
      return false;
    }
  }
  return true;
}

struct Style {
  GMARK_CSS_Computed_Style * s = nullptr;
  Style() = default;
  Style(const Style &) = delete;
  Style & operator=(const Style &) = delete;
  ~Style() {
    gmark_css_computed_free(s);
  }
};

const GMARK_CSS_Registry * registry() {
  static GMARK_CSS_Registry * r = [] {
    GMARK_CSS_Registry * made = nullptr;
    if (gmark_css_registry_new(nullptr, &made) != GMARK_CSS_OK) {
      std::fprintf(stderr, "length_audit: no registry\n");
      std::exit(2);
    }
    return made;
  }();
  return r;
}

/// The chain of styles of the ancestors and the element; the last is returned in `out`.
bool compute_chain(const GMARK_CSS_Compute_Context * cc, const std::vector<std::string> & texts, Style & out, std::string * why,
    const GMARK_CSS_Registry * reg = nullptr) {
  std::vector<Style> keep(texts.size());
  const GMARK_CSS_Computed_Style * parent = nullptr;
  for (size_t i = 0; i < texts.size(); i++) {
    GMARK_CSS_Declaration_Block * b = nullptr;
    if (gmark_css_block_new(reg ? reg : registry(), nullptr, &b) != GMARK_CSS_OK) {
      *why = "no block";
      return false;
    }
    const bool ok = texts[i] == "-" || fill_block(b, texts[i], why);
    GMARK_CSS_Compute_Result res;
    memset(&res, 0, sizeof res);
    GMARK_CSS_Status st = GMARK_CSS_E_INVALID;
    if (ok) {
      st = gmark_css_compute_style(cc, b, parent, nullptr, false, &keep[i].s, &res);
    }
    gmark_css_block_free(b);
    if (!ok) {
      return false;
    }
    if (st != GMARK_CSS_OK) {
      *why = std::string(gmark_css_status_string(st)) + " " + res.name + (res.detail ? std::string(" ") + res.detail : "");
      return false;
    }
    parent = keep[i].s;
  }
  out.s = gmark_css_computed_retain(keep.back().s);
  return true;
}

std::string hexd(double v) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%a", v);
  return buf;
}

int audit() {
  std::string line;
  while (std::getline(std::cin, line)) {
    if (line.empty()) {
      continue;
    }
    const std::vector<std::string> f = split(line, '\t');
    if (f.size() != 6) {
      std::printf("%s\terr\tbad case\n", f.empty() ? "?" : f[0].c_str());
      continue;
    }
    const std::string & id = f[0];
    EnvSpec spec;
    spec.env = gmark_css_environment_default();
    double lvw = 1280, lvh = 800, svw = 0, svh = 0, dvw = 0, dvh = 0;
    bool s_w = false, s_h = false, d_w = false, d_h = false;
    for (const std::string & kv : split(f[1], ' ')) {
      const size_t eq = kv.find('=');
      if (eq == std::string::npos) {
        continue;
      }
      const std::string k = kv.substr(0, eq);
      const double v = std::strtod(kv.c_str() + eq + 1, nullptr);
      if (k == "vw") lvw = v;
      else if (k == "vh") lvh = v;
      else if (k == "svw") { svw = v; s_w = true; }
      else if (k == "svh") { svh = v; s_h = true; }
      else if (k == "dvw") { dvw = v; d_w = true; }
      else if (k == "dvh") { dvh = v; d_h = true; }
      else if (k == "font") spec.env.default_font_size = v;
      else if (k == "cqw") { spec.cq[0] = v; spec.have_cq = true; }
      else if (k == "cqh") { spec.cq[1] = v; spec.have_cq = true; }
    }
    spec.env.large_viewport = {lvw, lvh};
    spec.env.small_viewport = {s_w ? svw : lvw, s_h ? svh : lvh};
    spec.env.dynamic_viewport = {d_w ? dvw : lvw, d_h ? dvh : lvh};
    spec.env.user = &spec;
    spec.env.container_size = container_cb;
    GMARK_CSS_Compute_Context * cc = nullptr;
    GMARK_CSS_Compute_Result cres;
    memset(&cres, 0, sizeof cres);
    if (gmark_css_compute_context_new(registry(), &spec.env, nullptr, &cc, &cres) != GMARK_CSS_OK) {
      std::printf("%s\terr\tcontext\n", id.c_str());
      continue;
    }
    std::vector<std::string> chain;
    if (f[2] != "-") {
      chain = split_str(f[2], " @@ ");
    }
    chain.push_back(f[3]);
    Style style;
    std::string why;
    if (!compute_chain(cc, chain, style, &why)) {
      std::printf("%s\terr\t%s\n", id.c_str(), why.c_str());
      gmark_css_compute_context_free(cc);
      continue;
    }
    const GMARK_CSS_Property_Id pid = gmark_css_registry_find_property(registry(), f[4].data(), f[4].size());
    const GMARK_CSS_Value * root = pid ? gmark_css_computed_root(style.s, pid) : nullptr;
    if (!root) {
      std::printf("%s\terr\tno value\n", id.c_str());
    }
    else if (root->kind == GMARK_CSS_VAL_DIMENSION && !(root->flags & GMARK_CSS_VFLAG_MATH) && root->unit == GMARK_CSS_UNIT_PX) {
      std::printf("%s\tpx\t%s\n", id.c_str(), hexd(root->number).c_str());
    }
    else if (root->kind == GMARK_CSS_VAL_ZERO) {
      std::printf("%s\tpx\t%s\n", id.c_str(), hexd(0.0).c_str());
    }
    else if (root->kind == GMARK_CSS_VAL_NUMBER && !(root->flags & GMARK_CSS_VFLAG_MATH)) {
      std::printf("%s\tnum\t%s\n", id.c_str(), hexd(root->number).c_str());
    }
    else if (root->kind == GMARK_CSS_VAL_PERCENTAGE && !(root->flags & GMARK_CSS_VFLAG_MATH)) {
      // The percentage is the number and the remainder a fold left (`calc(100% / 9)`); the length layout makes of it is the library's own answer.
      std::string px = "-";
      if (f[5] != "-") {
        double length = 0.0;
        if (!gmark_css_percentage_resolve(root, std::strtod(f[5].c_str(), nullptr), &length)) {
          std::printf("%s\terr\tgmark_css_percentage_resolve refused a percentage\n", id.c_str());
          gmark_css_compute_context_free(cc);
          continue;
        }
        px = hexd(length);
      }
      std::printf("%s\tpct\t%s\t%s\t%s\n", id.c_str(), hexd(root->number).c_str(), hexd(root->number_lo).c_str(), px.c_str());
    }
    else if ((root->flags & GMARK_CSS_VFLAG_MATH) && root->math) {
      if (f[5] == "-") {
        std::printf("%s\ttree\t%s\n", id.c_str(), root->text.data ? root->text.data : "");
      }
      else {
        GMARK_CSS_Math_Env menv;
        memset(&menv, 0, sizeof menv);
        menv.has_percent_basis = true;
        menv.percent_basis = std::strtod(f[5].c_str(), nullptr);
        double value = 0.0;
        bool resolved = false;
        const GMARK_CSS_Status st = gmark_css_math_resolve(root->math, &menv, nullptr, &value, &resolved);
        if (st != GMARK_CSS_OK || !resolved) {
          std::printf("%s\terr\tunresolved %s\n", id.c_str(), root->text.data ? root->text.data : "");
        }
        else {
          // What layout does with a value that is a calculation: the range of the slot, as the library clamps it at computed-value time.
          std::printf("%s\tpx\t%s\n", id.c_str(), hexd(gmark_css_math_clamp(value, root->range_lo, root->range_hi)).c_str());
        }
      }
    }
    else {
      std::printf("%s\terr\tkind %s\n", id.c_str(), gmark_css_val_kind_name(root->kind));
    }
    gmark_css_compute_context_free(cc);
  }
  return 0;
}

/* ---- the calculation tree ------------------------------------------------------------------------------ */

enum Kind {
  PERCENT,  // the calculation has a percentage, which only layout can resolve: the computed value keeps the calculation
  LENGTH,   // the calculation is lengths only: the computed value is one number in px
  SYMBOL,   // the calculation has a function only layout can resolve (`anchor-size()`, `calc-size()`): the computed value keeps it
};

struct Probe {
  const char * name;
  Kind kind;
  const char * value;  // the declared value
  const char * parent; // the declarations of the parent, or "-"
  const char * own;    // the declarations of the element that go with it (its font-size, its position)
  double basis;        // the percentage basis the calculation is resolved with (PERCENT)
  double expect;       // what the calculation resolves to against `basis` (PERCENT, LENGTH)
  const char * text;   // a word the serialization of a kept calculation holds (SYMBOL)
  bool exact = false;  // the number must be exactly `expect`, not within a rounding of it: a calculation that folds to a number a double cannot hold (PERCENT, LENGTH)
};

// Borders, outlines and rules have no width under a style of `none`: every probe is made of elements that have a style.
const char kStyles[] = "border-style: solid; outline-style: solid; column-rule-style: solid; row-rule-style: solid";

// The parent's `font-size` is 10px, the element's own 20px where the probe sets one, and the root's (the parent here) 10px.
const Probe kProbes[] = {
    {"sum-px", PERCENT, "calc(10% + 5px)", "-", "", 400.0, 45.0, nullptr},
    {"sum-em", PERCENT, "calc(10% + 2em)", "font-size: 10px", "font-size: 20px", 400.0, 80.0, nullptr},
    {"sum-rem", PERCENT, "calc(100% - 3rem)", "font-size: 10px", "font-size: 20px", 200.0, 170.0, nullptr},
    {"min", PERCENT, "min(10%, 50px)", "-", "", 400.0, 40.0, nullptr},
    {"max", PERCENT, "max(10%, 50px)", "-", "", 1000.0, 100.0, nullptr},
    {"clamp", PERCENT, "clamp(10px, 50%, 100px)", "-", "", 150.0, 75.0, nullptr},
    {"product", PERCENT, "calc((10% + 5px) * 2)", "-", "", 400.0, 90.0, nullptr},
    {"nested", PERCENT, "calc(min(10% + 1em, 3 * 20px) - 2px)", "font-size: 10px", "font-size: 20px", 400.0, 58.0, nullptr},
    {"anchor-size", SYMBOL, "calc(anchor-size(--a width) + 5px)", "-", "position: absolute", 0.0, 0.0, "anchor-size(--a width)"},
    {"calc-size", SYMBOL, "calc-size(auto, size + 5px)", "-", "", 0.0, 0.0, "size"},
    {"length", LENGTH, "calc(5px + 2em)", "font-size: 10px", "font-size: 20px", 0.0, 45.0, nullptr},
};

// What a registered custom property is asked besides: a calculation that folds to a number a double cannot hold (a third, an eleventh of a percentage), which must come
// out as the nearest double and not as a number with fewer digits. The probes of the properties of the registry take them as the control of the registered route.
const Probe kPrecisionProbes[] = {
    {"fold-percent", PERCENT, "calc(100% / 11)", "-", "", 1100.0, 100.0, nullptr, true},
    {"fold-length", LENGTH, "calc(1px / 3)", "-", "", 0.0, 1.0 / 3.0, nullptr, true},
};

// A length inside a function of a value: the arguments of these are lengths and percentages of the property's own grammar, and `@` is the calculation.
struct Form {
  const char * property;
  const char * form;
  bool percent;  // the arguments take a percentage; else only a length
};

const Form kForms[] = {
    {"transform", "translate(@, @)", true},
    {"transform", "translateX(@)", true},
    {"transform", "translate3d(@, @, @)", false},
    {"clip-path", "inset(@)", true},
    {"clip-path", "circle(@ at @ @)", true},
    {"shape-outside", "inset(@ @ @ @)", true},
    {"grid-template-columns", "repeat(2, @)", true},
    {"grid-template-columns", "minmax(@, 1fr)", true},
    {"grid-template-columns", "fit-content(@)", true},
    {"grid-template-rows", "repeat(2, @)", true},
    {"grid-auto-columns", "minmax(@, @)", true},
    {"object-position", "@ @", true},
    {"box-shadow-offset", "@ @", false},
    {"text-underline-offset", "@", true},
    {"filter", "blur(@)", false},
    {"filter", "drop-shadow(@ @ @)", false},
    {"offset-path", "inset(@)", true},
    {"mask-position", "@ @", true},
    {"object-view-box", "inset(@)", true},
    {"shape-inside", "inset(@ @ @ @)", true},
    {"text-overflow", "fade(@)", true},
    // an image holds lengths and percentages in a gradient's color stops and in its position, which the box it is painted in resolves
    {"content", "linear-gradient(red @, blue)", true},
    {"list-style-image", "linear-gradient(red @, blue)", true},
    {"mask-image", "linear-gradient(red @, blue)", true},
    {"mask-border-source", "linear-gradient(red @, blue)", true},
    {"shape-inside", "linear-gradient(red @, blue)", true},
};

void walk(const GMARK_CSS_Value * v, std::vector<const GMARK_CSS_Value *> & maths, std::vector<const GMARK_CSS_Value *> & numbers, size_t & percentages,
    std::vector<const GMARK_CSS_Value *> * percent_values = nullptr) {
  if (!v) {
    return;
  }
  if ((v->flags & GMARK_CSS_VFLAG_MATH) && v->math) {
    maths.push_back(v);
  }
  else if (v->kind == GMARK_CSS_VAL_PERCENTAGE) {
    percentages++;
    if (percent_values) {
      percent_values->push_back(v);
    }
  }
  else if (v->kind == GMARK_CSS_VAL_DIMENSION && v->unit == GMARK_CSS_UNIT_PX) {
    numbers.push_back(v);
  }
  for (size_t i = 0; i < v->child_count; i++) {
    walk(&v->children[i], maths, numbers, percentages, percent_values);
  }
}

bool close_to(double a, double b) {
  return std::fabs(a - b) <= 1e-9 * (1.0 + std::fabs(b));
}

/// Whether a number is the one the probe means: within a rounding of it, or exactly it where the probe says it must be (a calculation that folds to a number a double cannot hold).
bool same_as(double a, const Probe & p) {
  return p.exact ? a == p.expect : close_to(a, p.expect);
}

/// What the computed value of one property is, against the probe: "ok", or "collapsed" / "wrong" and what was seen.
std::string judge(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id pid, const Probe & p) {
  const GMARK_CSS_Value * root = gmark_css_computed_root(style, pid);
  std::vector<const GMARK_CSS_Value *> maths, numbers, percent_values;
  size_t percentages = 0;
  walk(root, maths, numbers, percentages, &percent_values);
  if (p.kind == LENGTH) {
    for (const GMARK_CSS_Value * n : numbers) {
      if (same_as(n->number, p)) {
        return "ok";
      }
    }
    char buf[128];
    std::snprintf(buf, sizeof buf, "expected %.17g px as a number; %zu calculations, %zu numbers", p.expect, maths.size(), numbers.size());
    return std::string("wrong\t") + buf;
  }
  if (maths.empty() && p.kind == PERCENT && !percent_values.empty()) {
    // a calculation that folded to one percentage is that percentage, kept as a percentage: layout resolves it against the basis (gmark_css_percentage_resolve())
    std::string got;
    for (const GMARK_CSS_Value * pv : percent_values) {
      double px = 0.0;
      if (gmark_css_percentage_resolve(pv, p.basis, &px) && same_as(px, p)) {
        return "ok";
      }
      char buf[64];
      std::snprintf(buf, sizeof buf, "%s%.17g", got.empty() ? "" : ",", px);
      got += buf;
    }
    char buf[96];
    std::snprintf(buf, sizeof buf, "expected %.17g, got ", p.expect);
    return std::string("wrong\t") + buf + got;
  }
  if (maths.empty()) {
    return std::string("collapsed\t") + (root ? gmark_css_val_kind_name(root->kind) : "no value");
  }
  std::string seen;
  for (const GMARK_CSS_Value * m : maths) {
    if (p.kind == SYMBOL) {
      if (m->math->has_symbols && m->text.data && std::strstr(m->text.data, p.text)) {
        return "ok";
      }
      seen += std::string(seen.empty() ? "" : ", ") + (m->text.data ? m->text.data : "");
      continue;
    }
    GMARK_CSS_Math_Env menv;
    memset(&menv, 0, sizeof menv);
    menv.has_percent_basis = true;
    menv.percent_basis = p.basis;
    double v = 0.0;
    bool resolved = false;
    if (gmark_css_math_resolve(m->math, &menv, nullptr, &v, &resolved) == GMARK_CSS_OK && resolved) {
      if (same_as(v, p)) {
        return "ok";
      }
      char buf[64];
      std::snprintf(buf, sizeof buf, "%s%.17g", seen.empty() ? "" : ",", v);
      seen += buf;
    }
    else {
      seen += std::string(seen.empty() ? "" : ", ") + (m->text.data ? m->text.data : "?");
    }
  }
  char buf[96];
  std::snprintf(buf, sizeof buf, "expected %.17g, got ", p.expect);
  return std::string("wrong\t") + (p.kind == SYMBOL ? "no calculation holding " + std::string(p.text) + ", got " : std::string(buf)) + seen;
}

/* ---- registered custom properties ----------------------------------------------------------------------- */

/// A registry that registers `--x` with a syntax, by the caller (`CSS.registerProperty()`) or by an `@property` rule, and a context that computes with it.
struct CustomWorld {
  GMARK_CSS_Registry * reg = nullptr;
  GMARK_CSS_Tree * sheet = nullptr;
  GMARK_CSS_At_Property_Set * rules = nullptr;
  GMARK_CSS_Compute_Context * cc = nullptr;
  EnvSpec spec;
  CustomWorld() = default;
  CustomWorld(const CustomWorld &) = delete;
  CustomWorld & operator=(const CustomWorld &) = delete;
  ~CustomWorld() {
    gmark_css_compute_context_free(cc);
    gmark_css_at_property_set_free(rules);
    gmark_css_tree_free(sheet);
    gmark_css_registry_free(reg);
  }
  bool build(const std::string & syntax, bool by_rule, std::string * why) {
    GMARK_CSS_Compute_Options options = gmark_css_compute_options_default();
    if (by_rule) {
      if (gmark_css_registry_new(nullptr, &reg) != GMARK_CSS_OK || gmark_css_at_property_set_new(reg, nullptr, &rules) != GMARK_CSS_OK) {
        *why = "no registry for the rule";
        return false;
      }
      const std::string css = "@property --x { syntax: \"" + syntax + "\"; inherits: true }";
      GMARK_CSS_At_Property_Result res;
      memset(&res, 0, sizeof res);
      if (gmark_css_parse_stylesheet(css.data(), css.size(), nullptr, &sheet, nullptr) != GMARK_CSS_OK || gmark_css_at_property_collect(rules, sheet, &res) != GMARK_CSS_OK ||
          gmark_css_at_property_count(rules) != 1) {
        *why = "the @property rule was not taken";
        return false;
      }
      options.property_rules = rules;
    }
    else {
      GMARK_CSS_Registry_Builder * builder = nullptr;
      GMARK_CSS_Custom_Def def;
      memset(&def, 0, sizeof def);
      def.name = "--x";
      def.syntax = syntax.c_str();
      def.inherits = true;
      if (gmark_css_registry_builder_new(nullptr, &builder) != GMARK_CSS_OK || gmark_css_registry_register_custom(builder, &def, nullptr) != GMARK_CSS_OK ||
          gmark_css_registry_freeze(builder, &reg, nullptr) != GMARK_CSS_OK) {
        gmark_css_registry_builder_free(builder);
        *why = "the registration was refused";
        return false;
      }
    }
    spec.env = gmark_css_environment_default();
    spec.env.user = &spec;
    GMARK_CSS_Compute_Result cres;
    memset(&cres, 0, sizeof cres);
    if (gmark_css_compute_context_new(reg, &spec.env, &options, &cc, &cres) != GMARK_CSS_OK) {
      *why = "no context";
      return false;
    }
    return true;
  }
};

/// The probes through a registered custom property: `--x: <probe>` computed under a registration of `<length>` or `<length-percentage>` (by the caller and by an `@property`
/// rule), the computed value of `--x` read as text, and that text declared as `margin-left` and judged as the probe is for a property of the registry. A computed value that
/// has lost the percentage or the layout-time size of the declaration reads back as a number, and is `collapsed`; a value the syntax does not take is `rejected`.
void custom_probes() {
  struct Syntax {
    const char * text;
    bool percent;  // a percentage is a value of the syntax
  };
  const Syntax syntaxes[] = {{"<length>", false}, {"<length-percentage>", true}};
  const GMARK_CSS_Property_Id pid = gmark_css_registry_find_property(registry(), "margin-left", 11);
  EnvSpec spec;
  spec.env = gmark_css_environment_default();
  spec.env.user = &spec;
  GMARK_CSS_Compute_Context * plain = nullptr;
  GMARK_CSS_Compute_Result cres;
  memset(&cres, 0, sizeof cres);
  if (gmark_css_compute_context_new(registry(), &spec.env, nullptr, &plain, &cres) != GMARK_CSS_OK) {
    std::printf("--x\t-\terr\tno context\n");
    return;
  }
  std::vector<const Probe *> probes;
  for (const Probe & p : kProbes) {
    probes.push_back(&p);
  }
  for (const Probe & p : kPrecisionProbes) {
    probes.push_back(&p);
  }
  // The control: the same precision probes declared on `margin-left` itself, where the calculation is not text in between.
  for (const Probe & p : kPrecisionProbes) {
    Style style;
    std::string why;
    if (!compute_chain(plain, {std::string(kStyles) + "; margin-left: " + p.value}, style, &why)) {
      std::printf("margin-left(control)\t%s\terr\t%s\n", p.name, why.c_str());
      continue;
    }
    std::printf("margin-left(control)\t%s\t%s\n", p.name, judge(style.s, pid, p).c_str());
  }
  for (const Syntax & syn : syntaxes) {
    for (int route = 0; route < 4; route++) {
      const int by_rule = route & 1;
      const bool inherited = route >= 2;
      const std::string name = std::string("--x(") + syn.text + (by_rule ? ", @property" : ", registered") + (inherited ? ", inherited)" : ")");
      CustomWorld world;
      std::string why;
      if (!world.build(syn.text, by_rule != 0, &why)) {
        std::printf("%s\t-\terr\t%s\n", name.c_str(), why.c_str());
        continue;
      }
      for (const Probe * pp : probes) {
        const Probe & p = *pp;
        // An inherited value is the computed value of the parent's: `em` is the parent's, so a probe that holds one is not asked.
        if (inherited && std::strstr(p.value, "em")) {
          continue;
        }
        std::vector<std::string> chain;
        if (inherited) {
          chain.push_back(std::string(kStyles) + "; --x: " + p.value);
          chain.push_back("-");
        }
        else {
          if (std::strcmp(p.parent, "-") != 0) {
            chain.push_back(p.parent);
          }
          std::string own = kStyles;
          if (p.own[0]) {
            own += std::string("; ") + p.own;
          }
          own += std::string("; --x: ") + p.value;
          chain.push_back(own);
        }
        Style style;
        if (!compute_chain(world.cc, chain, style, &why, world.reg)) {
          std::printf("%s\t%s\terr\t%s\n", name.c_str(), p.name, why.c_str());
          continue;
        }
        const GMARK_CSS_Custom_Value * value = nullptr;
        if (!gmark_css_computed_custom_find(style.s, "--x", 3, &value)) {
          // the declaration is not a value of the syntax: the property is invalid at computed-value time and is the guaranteed-invalid value. A percentage is not a
          // `<length>`; `anchor-size()` and `calc-size()` are not a value of any syntax (the size is the box's, which a custom property has none of: they are read through
          // `var()` of an unregistered property, probed with the registry's properties above).
          const bool expected = (p.kind == PERCENT && !syn.percent) || p.kind == SYMBOL;
          std::printf("%s\t%s\t%s\n", name.c_str(), p.name, expected ? "rejected" : "collapsed\tthe value of the syntax was dropped");
          continue;
        }
        char * text = nullptr;
        size_t length = 0;
        if (gmark_css_custom_value_text(value, nullptr, &text, &length) != GMARK_CSS_OK) {
          std::printf("%s\t%s\terr\tno text\n", name.c_str(), p.name);
          continue;
        }
        const std::string computed(text, length);
        gmark_css_serialize_buffer_free(nullptr, text);
        // the value `--x` computed to, declared where layout reads it: in the element of the probe
        std::vector<std::string> again;
        if (!inherited && std::strcmp(p.parent, "-") != 0) {
          again.push_back(p.parent);
        }
        std::string own2 = kStyles;
        if (!inherited && p.own[0]) {
          own2 += std::string("; ") + p.own;
        }
        own2 += "; margin-left: " + computed;
        again.push_back(own2);
        Style read;
        if (!compute_chain(plain, again, read, &why)) {
          std::printf("%s\t%s\terr\tthe computed value `%s` is not a value of margin-left (%s)\n", name.c_str(), p.name, computed.c_str(), why.c_str());
          continue;
        }
        const std::string verdict = judge(read.s, pid, p);
        std::printf("%s\t%s\t%s%s\n", name.c_str(), p.name, verdict.c_str(), verdict == "ok" ? "" : (std::string("\t`") + computed + "`").c_str());
      }
    }
  }
  gmark_css_compute_context_free(plain);
}

int tree(int argc, char ** argv) {
  std::vector<std::string> names;
  bool have_list = false;
  for (int i = 2; i < argc; i++) {
    if (std::strcmp(argv[i], "--list") == 0 && i + 1 < argc) {
      FILE * fp = std::fopen(argv[++i], "r");
      if (!fp) {
        std::fprintf(stderr, "length_audit: cannot read %s\n", argv[i]);
        return 2;
      }
      char buf[512];
      while (std::fgets(buf, sizeof buf, fp)) {
        std::string s = trim(buf);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) {
          s.pop_back();
        }
        if (!s.empty() && s[0] != '#') {
          names.push_back(s);
        }
      }
      std::fclose(fp);
      have_list = true;
    }
  }
  if (!have_list) {
    const size_t n = gmark_css_registry_property_count(registry());
    for (size_t i = 1; i <= n; i++) {
      GMARK_CSS_Property_Info info;
      if (!gmark_css_registry_property_info(registry(), (GMARK_CSS_Property_Id)i, &info) || !info.grammar || info.alias_of || info.name[0] == '-') {
        continue;
      }
      names.push_back(info.name);
    }
  }
  EnvSpec spec;
  spec.env = gmark_css_environment_default();
  spec.env.user = &spec;
  GMARK_CSS_Compute_Context * cc = nullptr;
  GMARK_CSS_Compute_Result cres;
  memset(&cres, 0, sizeof cres);
  if (gmark_css_compute_context_new(registry(), &spec.env, nullptr, &cc, &cres) != GMARK_CSS_OK) {
    std::fprintf(stderr, "length_audit: no context\n");
    return 2;
  }
  for (const std::string & name : names) {
    const GMARK_CSS_Property_Id pid = gmark_css_registry_find_property(registry(), name.data(), name.size());
    GMARK_CSS_Property_Info info;
    if (!pid || !gmark_css_registry_property_info(registry(), pid, &info)) {
      std::printf("%s\t-\tunknown\n", name.c_str());
      continue;
    }
    // A property with a percentage probe it takes is probed with those and with the others it takes; one that takes only the length is probed with that.
    bool takes_percent = false;
    std::vector<const Probe *> taken;
    for (const Probe & p : kProbes) {
      GMARK_CSS_Declaration_Block * probe_block = nullptr;
      gmark_css_block_new(registry(), nullptr, &probe_block);
      GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
      const std::string value = p.value;
      const GMARK_CSS_Status ps = gmark_css_block_add_text(probe_block, name.data(), name.size(), value.data(), value.size(), false, nullptr, &outcome, nullptr);
      gmark_css_block_free(probe_block);
      const bool accepted = ps == GMARK_CSS_OK && (outcome == GMARK_CSS_PROP_RESULT_VALID || outcome == GMARK_CSS_PROP_RESULT_WIDE);
      if (!accepted) {
        std::printf("%s\t%s\trejected\n", name.c_str(), p.name);
        continue;
      }
      if (p.kind != LENGTH) {
        takes_percent = true;
      }
      taken.push_back(&p);
    }
    for (const Probe * pp : taken) {
      for (int route = 0; route < 3; route++) {
      const Probe & p = *pp;
      if (p.kind == LENGTH && takes_percent) {
        continue;  // a property that takes a percentage is held to the tree probes
      }
      // The routes a value takes to a computed value: written in the declaration, through a `var()`, and inherited from the parent.
      if (route == 2 && (info.longhand_count != 0 || info.inherited != GMARK_CSS_INHERIT_YES || p.kind != PERCENT || std::strstr(p.value, "em"))) {
        continue;
      }
      const std::string label = std::string(p.name) + (route == 1 ? "+var" : route == 2 ? "+inherit" : "");
      // `em` of `font-size` is the parent's: it has no size of its own to set.
      std::vector<std::string> chain;
      std::string own = kStyles;
      if (route == 2) {
        chain.push_back(std::string(std::strcmp(p.parent, "-") != 0 ? p.parent : kStyles) + "; " + name + ": " + p.value);
        chain.push_back("-");
      }
      else {
        if (std::strcmp(p.parent, "-") != 0) {
          chain.push_back(p.parent);
        }
        if (!(name == "font-size" && std::strncmp(p.own, "font-size", 9) == 0) && p.own[0]) {
          own += std::string("; ") + p.own;
        }
        own += route == 1 ? std::string("; --p: ") + p.value + "; " + name + ": var(--p)" : "; " + name + ": " + p.value;
        chain.push_back(own);
      }
      Style style;
      std::string why;
      if (!compute_chain(cc, chain, style, &why)) {
        std::printf("%s\t%s\terr\t%s\n", name.c_str(), label.c_str(), why.c_str());
        continue;
      }
      if (info.longhand_count == 0) {
        std::printf("%s\t%s\t%s\n", name.c_str(), label.c_str(), judge(style.s, pid, p).c_str());
        continue;
      }
      // A shorthand: each longhand it set must carry the value as a longhand does. The ones it left at their initial value are not looked at.
      Style initial;
      std::vector<std::string> blank = chain;
      blank.back() = std::string(kStyles) + (p.own[0] ? std::string("; ") + p.own : "");
      compute_chain(cc, blank, initial, &why);
      size_t carried = 0;
      std::string verdict = "ok";
      // The longhands, a shorthand of shorthands taken down to the properties that have a value.
      std::vector<GMARK_CSS_Property_Id> longhands;
      std::vector<GMARK_CSS_Property_Id> todo = {pid};
      while (!todo.empty()) {
        const GMARK_CSS_Property_Id sh = todo.back();
        todo.pop_back();
        GMARK_CSS_Property_Info si;
        if (!gmark_css_registry_property_info(registry(), sh, &si)) {
          continue;
        }
        for (size_t k = 0; k < si.longhand_count; k++) {
          const GMARK_CSS_Property_Id lp = gmark_css_registry_longhand(registry(), sh, k);
          GMARK_CSS_Property_Info li;
          if (!lp || !gmark_css_registry_property_info(registry(), lp, &li)) {
            continue;
          }
          (li.longhand_count ? todo : longhands).push_back(lp);
        }
      }
      for (const GMARK_CSS_Property_Id lp : longhands) {
        GMARK_CSS_Property_Info li;
        if (!gmark_css_registry_property_info(registry(), lp, &li)) {
          continue;
        }
        const GMARK_CSS_Value * now = gmark_css_computed_root(style.s, lp);
        if (!now) {
          continue;
        }
        const GMARK_CSS_Value * before = initial.s ? gmark_css_computed_root(initial.s, lp) : nullptr;
        std::vector<const GMARK_CSS_Value *> m1, n1, m2, n2;
        size_t p1 = 0, p2 = 0;
        walk(now, m1, n1, p1);
        walk(before, m2, n2, p2);
        const bool changed = !before || m1.size() != m2.size() || p1 != p2 || n1.size() != n2.size() || now->kind != before->kind ||
            (!n1.empty() && !n2.empty() && n1[0]->number != n2[0]->number);
        if (!changed) {
          continue;
        }
        const std::string v = judge(style.s, lp, p);
        if (v == "ok") {
          carried++;
        }
        else if (verdict == "ok") {
          verdict = v.substr(0, v.find('\t')) + "\t" + li.name + ": " + (v.find('\t') == std::string::npos ? "" : v.substr(v.find('\t') + 1));
        }
      }
      if (carried == 0 && verdict == "ok") {
        verdict = "collapsed\tno longhand carries it";
      }
      std::printf("%s\t%s\t%s\n", name.c_str(), label.c_str(), verdict.c_str());
      }
    }
  }
  // The forms: each is probed with the calculations that fit it, and the answer is the property's, with the form in its name.
  for (const Form & fm : kForms) {
    if (have_list) {
      bool listed = false;
      for (const std::string & n : names) {
        listed = listed || n == fm.property;
      }
      if (!listed) {
        continue;
      }
    }
    const GMARK_CSS_Property_Id pid = gmark_css_registry_find_property(registry(), fm.property, std::strlen(fm.property));
    if (!pid) {
      continue;
    }
    for (const Probe & p : kProbes) {
      if (fm.percent ? p.kind != PERCENT : p.kind != LENGTH) {
        continue;
      }
      std::string value = fm.form;
      for (size_t at; (at = value.find('@')) != std::string::npos;) {
        value.replace(at, 1, p.value);
      }
      std::vector<std::string> chain;
      if (std::strcmp(p.parent, "-") != 0) {
        chain.push_back(p.parent);
      }
      std::string own = kStyles;
      if (p.own[0]) {
        own += std::string("; ") + p.own;
      }
      own += std::string("; ") + fm.property + ": " + value;
      chain.push_back(own);
      Style style;
      std::string why;
      const std::string label = std::string(p.name) + "[" + fm.form + "]";
      GMARK_CSS_Declaration_Block * probe_block = nullptr;
      gmark_css_block_new(registry(), nullptr, &probe_block);
      GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
      const GMARK_CSS_Status ps = gmark_css_block_add_text(probe_block, fm.property, std::strlen(fm.property), value.data(), value.size(), false, nullptr, &outcome, nullptr);
      gmark_css_block_free(probe_block);
      if (ps != GMARK_CSS_OK || (outcome != GMARK_CSS_PROP_RESULT_VALID && outcome != GMARK_CSS_PROP_RESULT_WIDE)) {
        std::printf("%s\t%s\trejected\n", fm.property, label.c_str());
        continue;
      }
      if (!compute_chain(cc, chain, style, &why)) {
        std::printf("%s\t%s\terr\t%s\n", fm.property, label.c_str(), why.c_str());
        continue;
      }
      std::printf("%s\t%s\t%s\n", fm.property, label.c_str(), judge(style.s, pid, p).c_str());
    }
  }
  custom_probes();
  gmark_css_compute_context_free(cc);
  return 0;
}

}  // namespace

int main(int argc, char ** argv) {
  if (argc >= 2 && std::strcmp(argv[1], "audit") == 0) {
    return audit();
  }
  if (argc >= 2 && std::strcmp(argv[1], "tree") == 0) {
    return tree(argc, argv);
  }
  if (argc >= 3 && std::strcmp(argv[1], "info") == 0) {
    // the registry's own words for the computed value and the percentage basis of a property: what an exemption of the tree gate is justified by
    for (int i = 2; i < argc; i++) {
      const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(registry(), argv[i], std::strlen(argv[i]));
      GMARK_CSS_Property_Info info;
      if (!id || !gmark_css_registry_property_info(registry(), id, &info)) {
        std::printf("%s\t-\t-\t-\t-\n", argv[i]);
        continue;
      }
      GMARK_CSS_Property_Info target = info;
      if (info.alias_of) {
        gmark_css_registry_property_info(registry(), info.alias_of, &target);
      }
      std::printf("%s\t%s\t%s\t%s\t%s\n", argv[i], info.percentages ? info.percentages : "-", info.computed_value ? info.computed_value : "-", target.name,
          target.grammar ? target.grammar : "-");
    }
    return 0;
  }
  if (argc >= 2 && std::strcmp(argv[1], "--probes") == 0) {
    for (const Probe & p : kProbes) {
      std::printf("%s\t%s\t%s\t%s\n", p.name, p.value, p.parent, p.own);
    }
    return 0;
  }
  std::fprintf(stderr, "usage: length_audit audit | tree [--list file] | info property... | --probes\n");
  return 2;
}
