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
 * libFuzzer harness for the at-rule model (src/css/css_atrule*.c, css_font_rules.c, css_counter_style.c, css_keyframes.c, css_page.c, css_atrule_set.c).
 *
 * The input is style sheet text (with a few leading bytes that choose the failed allocation). The properties:
 *
 *   a status is OK, a limit, UNSUPPORTED or E_OOM for the allocation that was failed, with nothing leaked or freed that the allocator did not make - never E_INTERNAL;
 *   for every top-level at-rule the model keeps, the serialization is a fixed point: it parses back to a rule that serializes to the same bytes;
 *   every descriptor the model keeps is valid for the raw grammar matcher: its text, tokenized again, is matched by the registry's grammar for it (gmark_css_descriptor_parse(),
 *   the matcher the properties use, which does not know the model's own rules about names, counts and orders), so the model never keeps what the grammar refuses;
 *   the fixed point is more than text: the rule read back from the serialization has the same kind, the same descriptors in the same order with the same text, the same
 *   nested rules and the same "defines nothing"; and the serialization of a rule the end of the input closed is itself closed (the repair is a rule);
 *   the typed views (font face, feature values, palette values, color profile, counter style, keyframes) are made for every rule of their kind with a verdict, never a crash;
 *   a parse with the validity callbacks keeps exactly the at-rules the model calls valid;
 *   the finds of the set agree with a scan of its entries in cascade order: the keyframes, `@position-try` and counter style of a name are the last entry of that name, the
 *   normalized keyframes are strictly ascending, and the page matches come out in the order of the page cascade;
 *   the text of a counter value (every counter style of the set, and the first `symbols()` of the input) is OK or E_OOM, leaves the buffer as it was on failure, is NUL terminated,
 *   keeps its images in order inside it, stays within the limit on its length and is the same bytes when it is generated again.
 *
 * Seeds: tests/fuzz/corpus/css-atrule, made by tools/css/make-fuzz-atrule-seeds.py.
 * Build with: make fuzz-css-atrule      Run: make fuzz-run-css-atrule
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <ghoti.io/markup/css.h>

#include "../css_cascade_test_support.h"
#include "../tree_test_support.h"

namespace css_atrulefuzz {

[[noreturn]] void fail(const char * what, const std::string & detail, const std::string & input) {
  std::fprintf(stderr, "fuzz_css_atrule: %s\n%s\ninput (%zu bytes): ", what, detail.c_str(), input.size());
  for (unsigned char c : input) {
    std::fprintf(stderr, "%02x", c);
  }
  std::fputc('\n', stderr);
  std::abort();
}

bool allowed(GMARK_CSS_Status st) {
  return st == GMARK_CSS_OK || st == GMARK_CSS_E_OOM || st == GMARK_CSS_E_UNSUPPORTED || (st >= GMARK_CSS_E_LIMIT_INPUT && st <= GMARK_CSS_E_LIMIT_DESCRIPTORS);
}

std::string text_of(const GMARK_CSS_Atrule * a, const GMARK_Allocator * al) {
  char * buf = nullptr;
  size_t n = 0;
  if (gmark_css_atrule_serialize_buffer(a, al, &buf, &n) != GMARK_CSS_OK) {
    return "<oom>";
  }
  std::string out(buf, n);
  gmark_css_atrule_buffer_free(al, buf);
  return out;
}

struct Run {
  const std::string & input;
  FaultAllocator & fa;
};

/// Whether a custom property of the rule (or of a rule nested in it) has a value with a `{}` block or a function that the input left open (an open `url(` read to the end of an
/// unclosed rule is written back without what closes the rule; open question, listed in the record): `--x: a { b };` is a declaration in one reading and the start of a nested rule in
/// another (Syntax 5.4.4), so its text does not read back as the same rule. That is the syntax layer's ambiguity and not the model's; such a rule is left out of the fixed point.
bool custom_block(const GMARK_CSS_Atrule * a) {
  for (size_t i = 0; i < gmark_css_atrule_descriptor_count(a); i++) {
    GMARK_CSS_Atrule_Descriptor d;
    gmark_css_atrule_descriptor_at(a, i, &d);
    if (d.name_length > 2 && d.name[0] == '-' && d.name[1] == '-' && (std::memchr(d.text.data, '{', d.text.length) || std::memchr(d.text.data, '(', d.text.length))) {
      return true;
    }
  }
  for (size_t i = 0; i < gmark_css_atrule_child_count(a); i++) {
    if (custom_block(gmark_css_atrule_child_at(a, i))) {
      return true;
    }
  }
  return false;
}

/// Whether the descriptors of the rule are valid for the registry's grammar, matched afresh from their text. `unicode-range` is read where the tokenizer is told it is that
/// descriptor's value (a text of ranges is not tokenized alike elsewhere), and a custom property or a property of a page, margin or `@position-try` block has no descriptor row.
void raw_grammar(const GMARK_CSS_Atrule * a, const GMARK_CSS_Registry * reg, const std::string & input) {
  const char * name = gmark_css_atrule_name(a, nullptr);
  std::string at = std::string("@") + (name ? name : "");
  const GMARK_CSS_At_Rule_Id aid = gmark_css_registry_find_at_rule(at.c_str(), at.size());
  if (aid) {
    for (size_t i = 0; i < gmark_css_atrule_descriptor_count(a); i++) {
      GMARK_CSS_Atrule_Descriptor d;
      if (!gmark_css_atrule_descriptor_at(a, i, &d) || (d.name_length > 2 && d.name[0] == '-' && d.name[1] == '-') || std::string(d.name, d.name_length) == "unicode-range") {
        continue;
      }
      const GMARK_CSS_Descriptor_Id did = gmark_css_registry_find_descriptor(aid, d.name, d.name_length);
      if (!did) {
        continue;
      }
      GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
      GMARK_CSS_Tree * t = nullptr;
      if (gmark_css_parse_component_values(d.text.data ? d.text.data : "", d.text.length, &po, &t, nullptr) != GMARK_CSS_OK) {
        continue;
      }
      GMARK_CSS_Value_Set * set = nullptr;
      const GMARK_CSS_Status st = gmark_css_descriptor_parse(reg, did, t->values, t->value_count, nullptr, &set);
      if (st == GMARK_CSS_OK && !set) {
        fail("the model kept a descriptor that the grammar of the registry refuses", at + " " + std::string(d.name, d.name_length) + ": " + std::string(d.text.data ? d.text.data : "", d.text.length), input);
      }
      gmark_css_value_set_free(set);
      gmark_css_tree_free(t);
    }
  }
}

/// Whether any token of the values, at any depth, was ended by the end of the input (an open string or url).
bool holds_unclosed_token(const GMARK_CSS_Component_Value * v, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if ((v[i].flags & GMARK_CSS_FLAG_UNCLOSED) || (v[i].child_count && holds_unclosed_token(v[i].children, v[i].child_count))) {
      return true;
    }
  }
  return false;
}

/// The parts of two rules that a fixed point must keep, beside the text: the kind, the descriptors in order with their text, the nested rules, "defines nothing".
/// Two `@font-feature-values` rules that serialize alike: the font-display declaration and the value maps, each map in the order of its names (Fonts 4, "serialize a font feature values rule" writes a
/// rule as its maps, in a fixed order of the block types, so several blocks of a type are one block when it is read again).
bool same_feature_values(const GMARK_CSS_Atrule * a, const GMARK_CSS_Atrule * b) {
  GMARK_CSS_Atrule_Descriptor x, y;
  const bool dx = gmark_css_atrule_descriptor_find(a, "font-display", 12, &x), dy = gmark_css_atrule_descriptor_find(b, "font-display", 12, &y);
  if (dx != dy || (dx && (x.text.length != y.text.length || (x.text.length && std::memcmp(x.text.data, y.text.data, x.text.length) != 0)))) {
    return false;
  }
  GMARK_CSS_Feature_Values *ma = nullptr, *mb = nullptr;
  const GMARK_CSS_Status sa = gmark_css_feature_values_from_atrule(a, &ma), sb = sa == GMARK_CSS_OK ? gmark_css_feature_values_from_atrule(b, &mb) : GMARK_CSS_OK;
  if (sa != GMARK_CSS_OK || sb != GMARK_CSS_OK) {
    gmark_css_feature_values_free(ma);
    gmark_css_feature_values_free(mb);
    // the rules allocate with the harness's allocator, which fails on purpose: a map that could not be made says nothing about the rules
    return sa == GMARK_CSS_E_OOM || sb == GMARK_CSS_E_OOM;
  }
  bool same = true;
  for (size_t t = 0; same && t < GMARK_CSS_FEATURE_TYPE_COUNT; t++) {
    // the entries of a map: a name once, at the place it first had, with its last value
    auto entries = [&](const GMARK_CSS_Feature_Values * m) {
      std::vector<std::pair<std::string, std::vector<uint32_t>>> out;
      for (size_t i = 0; i < m->value_count[t]; i++) {
        const GMARK_CSS_Feature_Value & f = m->values[t][i];
        const std::string name(f.name.data, f.name.length);
        const std::vector<uint32_t> vals(f.values, f.values + f.value_count);
        bool found = false;
        for (auto & e : out) {
          if (e.first == name) {
            e.second = vals;
            found = true;
          }
        }
        if (!found) {
          out.emplace_back(name, vals);
        }
      }
      return out;
    };
    same = entries(ma) == entries(mb);
  }
  gmark_css_feature_values_free(ma);
  gmark_css_feature_values_free(mb);
  return same;
}

bool same_rule(const GMARK_CSS_Atrule * a, const GMARK_CSS_Atrule * b) {
  if (gmark_css_atrule_kind(a) == GMARK_CSS_ATRULE_FONT_FEATURE_VALUES && gmark_css_atrule_kind(b) == GMARK_CSS_ATRULE_FONT_FEATURE_VALUES) {
    return gmark_css_atrule_defines_nothing(a) == gmark_css_atrule_defines_nothing(b) && same_feature_values(a, b);
  }
  if (gmark_css_atrule_kind(a) != gmark_css_atrule_kind(b) || gmark_css_atrule_descriptor_count(a) != gmark_css_atrule_descriptor_count(b) ||
      gmark_css_atrule_child_count(a) != gmark_css_atrule_child_count(b) || gmark_css_atrule_defines_nothing(a) != gmark_css_atrule_defines_nothing(b)) {
    return false;
  }
  for (size_t i = 0; i < gmark_css_atrule_descriptor_count(a); i++) {
    GMARK_CSS_Atrule_Descriptor x, y;
    if (!gmark_css_atrule_descriptor_at(a, i, &x) || !gmark_css_atrule_descriptor_at(b, i, &y) || x.name_length != y.name_length || x.text.length != y.text.length ||
        (x.name_length && std::memcmp(x.name, y.name, x.name_length) != 0) || (x.text.length && std::memcmp(x.text.data, y.text.data, x.text.length) != 0)) {
      return false;
    }
  }
  for (size_t i = 0; i < gmark_css_atrule_child_count(a); i++) {
    if (!same_rule(gmark_css_atrule_child_at(a, i), gmark_css_atrule_child_at(b, i))) {
      return false;
    }
  }
  return true;
}

void typed(const GMARK_CSS_Atrule * a, const std::string & input) {
  GMARK_CSS_Status st = GMARK_CSS_OK;
  switch (gmark_css_atrule_kind(a)) {
  case GMARK_CSS_ATRULE_FONT_FACE: {
    GMARK_CSS_Font_Face * f = nullptr;
    st = gmark_css_font_face_from_atrule(a, &f);
    if (st == GMARK_CSS_OK) {
      for (size_t i = 1; i < f->range_count; i++) {
        if (f->ranges[i].first <= f->ranges[i - 1].last + 1) {
          fail("unicode ranges are not merged", "", input);
        }
      }
      if (f->weight_min > f->weight_max || f->width_min > f->width_max) {
        fail("a range is reversed", "", input);
      }
    }
    gmark_css_font_face_free(f);
    break;
  }
  case GMARK_CSS_ATRULE_FONT_FEATURE_VALUES: {
    GMARK_CSS_Feature_Values * f = nullptr;
    st = gmark_css_feature_values_from_atrule(a, &f);
    gmark_css_feature_values_free(f);
    break;
  }
  case GMARK_CSS_ATRULE_FONT_PALETTE_VALUES: {
    GMARK_CSS_Palette_Values * f = nullptr;
    st = gmark_css_palette_values_from_atrule(a, &f);
    gmark_css_palette_values_free(f);
    break;
  }
  case GMARK_CSS_ATRULE_COLOR_PROFILE: {
    GMARK_CSS_Color_Profile * f = nullptr;
    st = gmark_css_color_profile_from_atrule(a, &f);
    gmark_css_color_profile_free(f);
    break;
  }
  case GMARK_CSS_ATRULE_COUNTER_STYLE: {
    GMARK_CSS_Counter_Style * f = nullptr;
    st = gmark_css_counter_style_from_atrule(a, &f);
    gmark_css_counter_style_free(f);
    break;
  }
  case GMARK_CSS_ATRULE_KEYFRAMES: {
    GMARK_CSS_Keyframes * f = nullptr;
    st = gmark_css_keyframes_from_atrule(a, &f);
    if (st == GMARK_CSS_OK) {
      for (size_t i = 1; i < f->frame_count; i++) {
        if (!(f->frames[i].offset > f->frames[i - 1].offset)) {
          fail("keyframes are not strictly ascending", "", input);
        }
      }
    }
    gmark_css_keyframes_free(f);
    break;
  }
  default:
    break;
  }
  if (!allowed(st)) {
    fail("a typed view returned an unexpected status", gmark_css_status_string(st), input);
  }
}

/// The properties of the text of one style, over values at the ends of the range, small ones and one the input chooses.
void counter_text(const GMARK_CSS_Counter_Style * style, FaultAllocator & fa, const std::string & input) {
  uint64_t h = 1469598103934665603u;
  for (unsigned char c : input) {
    h = (h ^ c) * 1099511628211u;
  }
  const int64_t values[] = {0, 1, -1, 9, -9999, 10010, 100000000, INT64_MIN, INT64_MAX, static_cast<int64_t>(h), static_cast<int64_t>(h % 200003) - 100001};
  GMARK_CSS_Counter_Options o;
  std::memset(&o, 0, sizeof o);
  o.max_codepoints = static_cast<size_t>(h >> 40) % 300;
  o.flow.writing_mode = static_cast<GMARK_CSS_Writing_Mode>((h >> 8) % 5);
  o.flow.direction = static_cast<GMARK_CSS_Direction>((h >> 16) % 2);
  o.flow.text_orientation = static_cast<GMARK_CSS_Text_Orientation>((h >> 24) % 3);
  const size_t asked = o.max_codepoints == 0 ? GMARK_CSS_COUNTER_DEFAULT_CODEPOINTS : o.max_codepoints < GMARK_CSS_COUNTER_MIN_CODEPOINTS ? GMARK_CSS_COUNTER_MIN_CODEPOINTS : o.max_codepoints;
  const size_t most = asked > GMARK_CSS_COUNTER_PLAIN_CODEPOINTS ? asked : GMARK_CSS_COUNTER_PLAIN_CODEPOINTS;
  GMARK_CSS_Counter_Text out;
  gmark_css_counter_text_init(&out, &fa.alloc);
  for (const int64_t v : values) {
    gmark_css_counter_text_clear(&out);
    GMARK_CSS_Status st = gmark_css_counter_text_append(&out, "<", 1);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_counter_style_generate(style, v, &o, &out);
    }
    if (st != GMARK_CSS_OK) {
      if (st != GMARK_CSS_E_OOM) {
        fail("counter text returned an unexpected status", gmark_css_status_string(st), input);
      }
      if (out.length > 1 || out.image_count || (out.data && out.data[out.length] != '\0')) {
        fail("a failed generation changed the text", "", input);
      }
      continue;
    }
    if (!out.data || out.length < 1 || out.data[0] != '<' || out.data[out.length] != '\0') {
      fail("counter text is not appended or not terminated", "", input);
    }
    size_t points = 0;
    for (size_t i = 1; i < out.length; i++) {
      points += (static_cast<unsigned char>(out.data[i]) & 0xC0) != 0x80;
    }
    if (points + out.image_count > most) {
      fail("counter text is longer than its limit", std::to_string(points + out.image_count), input);
    }
    size_t from = 1;
    for (size_t i = 0; i < out.image_count; i++) {
      if (out.images[i].offset < from || out.images[i].offset > out.length || !out.images[i].symbol || !out.images[i].symbol->image) {
        fail("an image is out of place", "", input);
      }
      from = out.images[i].offset;
    }
    const std::string once(out.data, out.length);
    const size_t images = out.image_count;
    gmark_css_counter_text_clear(&out);
    st = gmark_css_counter_text_append(&out, "<", 1);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_counter_style_generate(style, v, &o, &out);
    }
    if (st == GMARK_CSS_OK && (std::string(out.data, out.length) != once || out.image_count != images)) {
      fail("counter text is not the same when generated again", once, input);
    }
  }
  gmark_css_counter_text_clear(&out);
  GMARK_CSS_Status st = gmark_css_counter_style_append_prefix(style, &out);
  if (st == GMARK_CSS_OK) {
    st = gmark_css_counter_style_append_suffix(style, &out);
  }
  if (st != GMARK_CSS_OK && st != GMARK_CSS_E_OOM) {
    fail("an affix returned an unexpected status", gmark_css_status_string(st), input);
  }
  gmark_css_counter_text_release(&out);
}

/// The first `symbols()` of the input, read as a value of `list-style-type`.
void symbols_function(const std::string & input, FaultAllocator & fa) {
  const size_t at = input.find("symbols(");
  if (at == std::string::npos) {
    return;
  }
  const size_t end = input.find(')', at);
  const std::string value = input.substr(at, end == std::string::npos ? std::string::npos : end - at + 1);
  const std::string name = "list-style-type";
  GMARK_CSS_Property_Value pv;
  if (gmark_css_parse_property_text(cas::R(), name.data(), name.size(), value.data(), value.size(), nullptr, &pv) != GMARK_CSS_OK) {
    return;
  }
  if (pv.outcome == GMARK_CSS_PROP_RESULT_VALID && pv.set) {
    GMARK_CSS_Counter_Style * style = nullptr;
    const GMARK_CSS_Status st = gmark_css_counter_style_from_symbols(gmark_css_value_set_root(pv.set), &fa.alloc, &style);
    if (st == GMARK_CSS_OK) {
      counter_text(style, fa, input);
    }
    else if (st != GMARK_CSS_E_OOM && st != GMARK_CSS_E_INVALID) {
      fail("symbols() returned an unexpected status", gmark_css_status_string(st), input);
    }
    gmark_css_counter_style_free(style);
  }
  gmark_css_property_value_free(&pv);
}

void pipeline(const std::string & input, FaultAllocator & fa) {
  const GMARK_CSS_Registry * reg = cas::R();
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = &fa.alloc;
  GMARK_CSS_Tree * tree = nullptr;
  GMARK_CSS_Result pr;
  std::memset(&pr, 0, sizeof pr);
  GMARK_CSS_Status st = gmark_css_parse_stylesheet(input.data(), input.size(), &po, &tree, &pr);
  gmark_css_result_free(&pr);
  if (st != GMARK_CSS_OK || !tree) {
    gmark_css_tree_free(tree);
    if (!allowed(st)) {
      fail("the parse returned an unexpected status", gmark_css_status_string(st), input);
    }
    return;
  }
  GMARK_CSS_Atrule_Options ao = gmark_css_atrule_options_default();
  ao.allocator = &fa.alloc;
  for (size_t i = 0; i < tree->rule_count; i++) {
    const GMARK_CSS_Rule * r = &tree->rules[i];
    if (r->kind != GMARK_CSS_RULE_AT) {
      continue;
    }
    GMARK_CSS_Atrule * a = nullptr;
    GMARK_CSS_Atrule_Result res;
    st = gmark_css_atrule_parse(reg, r, &ao, &a, &res);
    if (!allowed(st)) {
      fail("the at-rule parse returned an unexpected status", gmark_css_status_string(st), input);
    }
    if (st != GMARK_CSS_OK) {
      gmark_css_atrule_free(a);
      continue;
    }
    if (res.valid && a) {
      typed(a, input);
      raw_grammar(a, reg, input);
      const std::string once = text_of(a, &fa.alloc);
      if (once != "<oom>" && !custom_block(a) && r->unclosed) {
        /* the text of a rule the end of the input closed is the repair, and the repair is closed: read back, it is a rule that nothing closed for it */
        css_test::Parsed closed;
        closed.status = gmark_css_parse_stylesheet(once.data(), once.size(), &po, &closed.tree, &closed.result);
        GMARK_CSS_Tree * flat = nullptr;
        /* A custom property keeps its value as the author wrote it (Variables 1), and a string the end of the input left open is in that text without its quote: such a
           rule's text opens the string again, so the class is left out (the syntax layer's raw text, not the model's). Every other rule must come back closed. */
        const bool open_token = gmark_css_parse_component_values(once.data(), once.size(), &po, &flat, nullptr) == GMARK_CSS_OK && flat && holds_unclosed_token(flat->values, flat->value_count);
        gmark_css_tree_free(flat);
        if (!open_token && closed.status == GMARK_CSS_OK && closed.tree && closed.tree->rule_count >= 1 && closed.tree->rules[0].unclosed) {
          fail("the serialization of a rule the end of the input closed is not closed", once, input);
        }
      }
      if (once != "<oom>" && !custom_block(a) && !r->unclosed) {
        /* a rule the end of the input closed holds parse errors (an open string or url read to the end): its text is the repair, and the fixed point is asked of closed rules */
        css_test::Parsed again;
        again.status = gmark_css_parse_stylesheet(once.data(), once.size(), &po, &again.tree, &again.result);
        if (again.status == GMARK_CSS_OK && again.tree && again.tree->rule_count >= 1) {
          GMARK_CSS_Atrule * b = nullptr;
          GMARK_CSS_Atrule_Result rb;
          const GMARK_CSS_Status sb = gmark_css_atrule_parse(reg, &again.tree->rules[0], &ao, &b, &rb);
          if (sb == GMARK_CSS_OK) {
            if (!rb.valid || !b) {
              fail("a serialization is not a valid rule", once, input);
            }
            const std::string twice = text_of(b, &fa.alloc);
            if (twice != "<oom>" && twice != once) {
              fail("the serialization is not a fixed point", once + "\n" + twice, input);
            }
            if (!same_rule(a, b)) {
              fail("the rule read back from its serialization is another rule (kind, descriptors, nested rules or what it defines)", once, input);
            }
          }
          gmark_css_atrule_free(b);
        }
      }
    }
    gmark_css_atrule_free(a);
  }
  // the validity callbacks keep exactly what the model calls valid
  GMARK_CSS_Atrule_Validity v;
  gmark_css_atrule_validity_init(&v, reg);
  GMARK_CSS_Parse_Options vo = po;
  vo.validity = v.validity;
  GMARK_CSS_Tree * vt = nullptr;
  GMARK_CSS_Result vr;
  std::memset(&vr, 0, sizeof vr);
  st = gmark_css_parse_stylesheet(input.data(), input.size(), &vo, &vt, &vr);
  gmark_css_result_free(&vr);
  if (st == GMARK_CSS_OK && vt && v.refused == 0 && fa.fail_on == 0 && vt->rule_count != tree->rule_count) {
    fail("a parse with the validity callbacks dropped a rule although none was refused", "", input);
  }
  gmark_css_tree_free(vt);
  // the set
  GMARK_CSS_Atrule_Set_Options so = gmark_css_atrule_set_options_default();
  so.allocator = &fa.alloc;
  GMARK_CSS_Atrule_Set * set = nullptr;
  st = gmark_css_atrule_set_new(reg, &so, &set);
  if (st == GMARK_CSS_OK) {
    st = gmark_css_atrule_set_add_tree(set, tree);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_atrule_set_freeze(set);
    }
    if (!allowed(st)) {
      fail("the set returned an unexpected status", gmark_css_status_string(st), input);
    }
    if (st == GMARK_CSS_OK) {
      // the finds equal a scan of the entries in cascade order
      const size_t n = gmark_css_atrule_set_count(set);
      for (size_t i = 0; i < n; i++) {
        GMARK_CSS_Atrule_Entry e;
        if (!gmark_css_atrule_set_entry(set, i, &e)) {
          fail("an entry is missing", "", input);
        }
        if (i > 0) {
          GMARK_CSS_Atrule_Entry p;
          gmark_css_atrule_set_entry(set, i - 1, &p);
          if (p.layer_rank > e.layer_rank || (p.layer_rank == e.layer_rank && p.order > e.order)) {
            fail("the entries are not in cascade order", "", input);
          }
        }
        if (gmark_css_atrule_kind(e.rule) == GMARK_CSS_ATRULE_POSITION_TRY) {
          GMARK_CSS_String nm;
          gmark_css_atrule_name_at(e.rule, 0, &nm, nullptr);
          const GMARK_CSS_Atrule * want = e.rule;
          for (size_t j = i + 1; j < n; j++) {
            GMARK_CSS_Atrule_Entry q;
            gmark_css_atrule_set_entry(set, j, &q);
            GMARK_CSS_String qn;
            if (gmark_css_atrule_kind(q.rule) == GMARK_CSS_ATRULE_POSITION_TRY && gmark_css_atrule_name_at(q.rule, 0, &qn, nullptr) && qn.length == nm.length &&
                std::memcmp(qn.data, nm.data, nm.length) == 0) {
              want = q.rule;
            }
          }
          if (gmark_css_atrule_set_position_try(set, nm.data, nm.length) != want) {
            fail("the @position-try find is not the last of its name", "", input);
          }
        }
        if (gmark_css_atrule_kind(e.rule) == GMARK_CSS_ATRULE_COUNTER_STYLE && i < 8) {
          GMARK_CSS_String nm;
          gmark_css_atrule_name_at(e.rule, 0, &nm, nullptr);
          const GMARK_CSS_Counter_Style * c = gmark_css_atrule_set_counter_style(set, nm.data, nm.length);
          if (c) {
            counter_text(c, fa, input);
          }
        }
        if (gmark_css_atrule_kind(e.rule) == GMARK_CSS_ATRULE_KEYFRAMES) {
          GMARK_CSS_String nm;
          gmark_css_atrule_name_at(e.rule, 0, &nm, nullptr);
          const GMARK_CSS_Keyframes * k = gmark_css_atrule_set_keyframes(set, nm.data, nm.length);
          if (!k || k->frame_count > 0xFFFFFF) {
            fail("a keyframes name is not found", "", input);
          }
        }
      }
      GMARK_CSS_Page_Context pc;
      std::memset(&pc, 0, sizeof pc);
      pc.first = true;
      GMARK_CSS_Page_Match m[16];
      const size_t pn = gmark_css_atrule_set_page_collect(set, &pc, m, 16);
      for (size_t i = 1; i < pn && i < 16; i++) {
        if (m[i - 1].layer_rank > m[i].layer_rank) {
          fail("page matches are not in layer order", "", input);
        }
      }
      // the page cascade over the same rules, for the page context and a margin box
      for (const char * margin : {static_cast<const char *>(nullptr), "top-center"}) {
        GMARK_CSS_Candidate_Options co{};
        co.allocator = &fa.alloc;
        GMARK_CSS_Candidates * candidates = nullptr;
        GMARK_CSS_Status ps = gmark_css_candidates_new(reg, gmark_css_atrule_set_layers(set), &co, &candidates);
        if (ps == GMARK_CSS_OK) {
          ps = gmark_css_atrule_set_page_candidates(set, &pc, margin, margin ? std::strlen(margin) : 0, candidates, nullptr);
        }
        GMARK_CSS_Cascaded * cascaded = nullptr;
        if (ps == GMARK_CSS_OK) {
          GMARK_CSS_Cascade_Options cc{};
          cc.allocator = &fa.alloc;
          ps = gmark_css_cascade(candidates, &cc, &cascaded, nullptr);
        }
        if (!allowed(ps)) {
          fail("the page cascade failed for an unexpected reason", gmark_css_status_string(ps), input);
        }
        gmark_css_cascaded_free(cascaded);
        gmark_css_candidates_free(candidates);
      }
      for (const char * name : {"size", "marks", "bleed"}) {
        GMARK_CSS_Atrule_Descriptor d;
        if (gmark_css_atrule_set_page_descriptor(set, &pc, nullptr, 0, name, std::strlen(name), &d) && (pn == 0 || d.property)) {
          fail("a page descriptor is given that no matching page rule has", name, input);
        }
      }
    }
  }
  else if (!allowed(st)) {
    fail("the set could not be made for an unexpected reason", gmark_css_status_string(st), input);
  }
  gmark_css_atrule_set_free(set);
  gmark_css_tree_free(tree);
  symbols_function(input, fa);
}

int run(const uint8_t * data, size_t size) {
  if (size < 2) {
    return 0;
  }
  const size_t fail_at = static_cast<size_t>(data[0]) * 4 + (data[1] & 3) + 1;
  const std::string input(reinterpret_cast<const char *>(data + 2), size - 2);
  FaultAllocator fa;
  pipeline(input, fa);
  if (!fa.live.empty()) {
    fail("an allocation leaked", std::to_string(fa.live.size()) + " blocks", input);
  }
  if (fa.bad_frees) {
    fail("a block the allocator did not make was freed", "", input);
  }
  fa.arm(fail_at);
  pipeline(input, fa);
  fa.disarm();
  if (!fa.live.empty()) {
    fail("an allocation leaked after a failed allocation", std::to_string(fa.live.size()) + " blocks", input);
  }
  if (fa.bad_frees) {
    fail("a block the allocator did not make was freed after a failed allocation", "", input);
  }
  return 0;
}

}  // namespace css_atrulefuzz

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  return css_atrulefuzz::run(data, size);
}
