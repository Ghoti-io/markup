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
 * The text of a counter value (css_counter_style.h): CSS Counter Styles 3, "generate a counter representation". Nothing here recurses, and no loop runs a number of times that the
 * value or an author's number chooses without the length limit bounding it first.
 */

#include <string.h>

#include <ghoti.io/markup/css/css_counter_style.h>
#include <ghoti.io/unicode/break.h>

#include "css_counter_style_internal.h"

/** The digits of the largest magnitude in the smallest base (2): the most a numeric or alphabetic representation has. */
#define COUNTER_MAX_DIGITS 64
/** The first magnitude the longhand East Asian styles do not represent: 10^16. */
#define COUNTER_LONGHAND_END UINT64_C(10000000000000000)

/* ---- the text ---------------------------------------------------------- */

void gmark_css_counter_text_init(GMARK_CSS_Counter_Text * text, const GMARK_Allocator * allocator) {
  if (text) {
    memset(text, 0, sizeof *text);
    text->allocator = allocator;
  }
}

void gmark_css_counter_text_clear(GMARK_CSS_Counter_Text * text) {
  if (text) {
    text->length = 0;
    text->image_count = 0;
    if (text->data) {
      text->data[0] = '\0';
    }
  }
}

void gmark_css_counter_text_release(GMARK_CSS_Counter_Text * text) {
  if (text) {
    const GMARK_Allocator * a = text->allocator ? text->allocator : gmark_allocator_default();
    gmark_allocator_free(a, text->data);
    gmark_allocator_free(a, text->images);
    gmark_css_counter_text_init(text, text->allocator);
  }
}

/// Room for `more` bytes beyond `length`, and the NUL.
static bool text_reserve(GMARK_CSS_Counter_Text * t, size_t more) {
  if (more >= SIZE_MAX - t->length) {
    return false;
  }
  const size_t need = t->length + more + 1;
  if (need <= t->capacity) {
    return true;
  }
  size_t capacity = t->capacity ? t->capacity : 32;
  while (capacity < need) {
    capacity = capacity > SIZE_MAX / 2 ? need : capacity * 2;
  }
  char * data = gmark_allocator_realloc(t->allocator ? t->allocator : gmark_allocator_default(), t->data, capacity);
  if (!data) {
    return false;
  }
  data[t->length] = '\0';
  t->data = data;
  t->capacity = capacity;
  return true;
}

static bool images_reserve(GMARK_CSS_Counter_Text * t, size_t more) {
  if (more > SIZE_MAX / sizeof *t->images - t->image_count) {
    return false;
  }
  const size_t need = t->image_count + more;
  if (need <= t->image_capacity) {
    return true;
  }
  size_t capacity = t->image_capacity ? t->image_capacity : 4;
  while (capacity < need) {
    capacity = capacity > SIZE_MAX / sizeof *t->images / 2 ? need : capacity * 2;
  }
  GMARK_CSS_Counter_Image * images = gmark_allocator_realloc(t->allocator ? t->allocator : gmark_allocator_default(), t->images, capacity * sizeof *images);
  if (!images) {
    return false;
  }
  t->images = images;
  t->image_capacity = capacity;
  return true;
}

static bool text_put(GMARK_CSS_Counter_Text * t, const char * bytes, size_t length) {
  if (!text_reserve(t, length)) {
    return false;
  }
  if (length) {
    memcpy(t->data + t->length, bytes, length);
    t->length += length;
    t->data[t->length] = '\0';
  }
  return true;
}

static bool text_put_symbol(GMARK_CSS_Counter_Text * t, const GMARK_CSS_Counter_Symbol * s) {
  if (!s->image) {
    return text_put(t, s->text.data, s->text.length);
  }
  if (!images_reserve(t, 1)) {
    return false;
  }
  t->images[t->image_count].offset = t->length;
  t->images[t->image_count].symbol = s;
  t->image_count++;
  return true;
}

GMARK_CSS_Status gmark_css_counter_text_append(GMARK_CSS_Counter_Text * text, const char * bytes, size_t length) {
  if (!text || (!bytes && length)) {
    return GMARK_CSS_E_INVALID;
  }
  return text_put(text, bytes, length) ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
}

/* ---- one attempt: a style and a value ---------------------------------- */

typedef enum {
  COUNTER_MADE,
  COUNTER_FALL_BACK,  ///< The style cannot represent the value (or the representation is over the limit).
  COUNTER_OOM
} counter_outcome;

/// The representation being made: the bytes and images of `out` from `start`, and the code points they are.
typedef struct {
  GMARK_CSS_Counter_Text * out;
  size_t start;
  size_t start_image;
  size_t used;   ///< Code points so far, an image being one.
  size_t limit;  ///< The most `used` may be.
} counter_writer;

/// The code points of a symbol (an image: one), counted no further than past `cap`. The text is UTF-8: every byte that is not a continuation begins one.
static size_t symbol_cost(const GMARK_CSS_Counter_Symbol * s, size_t cap) {
  if (s->image) {
    return 1;
  }
  size_t n = 0;
  for (size_t i = 0; i < s->text.length && n <= cap; i++) {
    n += ((unsigned char)s->text.data[i] & 0xC0) != 0x80;
  }
  return n;
}

/// Append a symbol if it fits.
static counter_outcome put(counter_writer * w, const GMARK_CSS_Counter_Symbol * s) {
  const size_t room = w->limit - w->used;
  const size_t cost = symbol_cost(s, room);
  if (cost > room) {
    return COUNTER_FALL_BACK;
  }
  w->used += cost;
  return text_put_symbol(w->out, s) ? COUNTER_MADE : COUNTER_OOM;
}

static counter_outcome put_string(counter_writer * w, const char * s) {
  const GMARK_CSS_Counter_Symbol symbol = {{s, strlen(s)}, true, false};
  return put(w, &symbol);
}

/// Append a symbol `times` times. Nothing is appended unless all of them fit, so the loop is bounded by the limit.
static counter_outcome put_times(counter_writer * w, const GMARK_CSS_Counter_Symbol * s, uint64_t times) {
  const size_t room = w->limit - w->used;
  const size_t cost = symbol_cost(s, room);
  if (!cost) {
    return COUNTER_MADE;  /* an empty symbol, any number of times */
  }
  if (times > (uint64_t)(room / cost)) {
    return COUNTER_FALL_BACK;
  }
  for (uint64_t i = 0; i < times; i++) {
    const counter_outcome r = put(w, s);
    if (r != COUNTER_MADE) {
      return r;
    }
  }
  return COUNTER_MADE;
}

static void take_back(counter_writer * w) {
  w->out->length = w->start;
  w->out->image_count = w->start_image;
  w->out->data[w->start] = '\0';
  w->used = 0;
}

/// The extended grapheme clusters of the representation so far; an image is one, and the text on each side of it is segmented by itself.
static size_t clusters_of_bytes(const char * text, size_t length) {
  if (!length) {
    return 0;
  }
  GUNI_BreakOptions options;
  memset(&options, 0, sizeof options);
  options.kind = GUNI_BREAK_GRAPHEME;
  GUNI_BreakIter iter;
  guni_break_iter_init(&iter, &options, text, length);
  size_t boundaries = 0, position;
  while (guni_break_iter_next(&iter, &position)) {
    boundaries++;
  }
  return boundaries ? boundaries - 1 : 0;
}

static size_t clusters_of_symbol(const GMARK_CSS_Counter_Symbol * s) {
  return s->image ? 1 : clusters_of_bytes(s->text.data, s->text.length);
}

static size_t clusters_of(const counter_writer * w) {
  const GMARK_CSS_Counter_Text * t = w->out;
  size_t n = 0, from = w->start;
  for (size_t i = w->start_image; i < t->image_count; i++) {
    n += clusters_of_bytes(t->data + from, t->images[i].offset - from) + 1;
    from = t->images[i].offset;
  }
  return n + clusters_of_bytes(t->data + from, t->length - from);
}

/* ---- the algorithms the draft gives in words --------------------------- */

/// "Longhand East Asian Counter Styles", the extended implementation (which is the limited one below 10000). The sign is the style's `negative`.
static counter_outcome longhand(counter_writer * w, const css_counter_longhand * c, uint64_t value) {
  if (!value) {
    return put_string(w, c->digits[0]);
  }
  if (value >= COUNTER_LONGHAND_END) {
    return COUNTER_FALL_BACK;
  }
  unsigned groups[4];
  uint64_t rest = value;
  for (int g = 0; g < 4; g++) {
    groups[g] = (unsigned)(rest % 10000);
    rest /= 10000;
  }
  bool written = false;  /* something precedes */
  bool zero = false;     /* Chinese: a zero is owed before the next digit */
  for (int g = 3; g >= 0; g--) {
    const unsigned group = groups[g];
    if (!group) {
      zero = written;
      continue;
    }
    counter_outcome r = COUNTER_MADE;
    if (written && c->family == CSS_COUNTER_KOREAN) {
      r = put_string(w, " ");
    }
    unsigned scale = 1000;
    bool trailing_zeros = false;
    for (int place = 3; place >= 0 && r == COUNTER_MADE; place--, scale /= 10) {
      const unsigned digit = group / scale % 10;
      if (!digit) {
        /* Chinese: zeros between digits become one zero; the trailing zeros of a group are dropped */
        if (written && c->family == CSS_COUNTER_CHINESE && !trailing_zeros) {
          zero = true;
        }
        continue;
      }
      if (zero && c->family == CSS_COUNTER_CHINESE) {
        r = put_string(w, c->digits[0]);
      }
      zero = false;
      written = true;
      trailing_zeros = group % scale == 0;
      bool drop = false;
      if (digit == 1 && c->informal) {
        if (c->family == CSS_COUNTER_CHINESE) {
          drop = place == 1 && group >= 10 && group <= 19;
        }
        else {
          drop = place > 0 || (c->family == CSS_COUNTER_KOREAN && g == 1 && group == 1);
        }
      }
      if (!drop && r == COUNTER_MADE) {
        r = put_string(w, c->digits[digit]);
      }
      if (place && r == COUNTER_MADE) {
        r = put_string(w, c->markers[place - 1]);
      }
    }
    if (g && r == COUNTER_MADE) {
      r = put_string(w, c->groups[g - 1]);
    }
    if (r != COUNTER_MADE) {
      return r;
    }
  }
  return COUNTER_MADE;
}

/// "Ethiopic Numeric Counter Style": the groups of two digits, the least significant being group 0.
static counter_outcome ethiopic(counter_writer * w, uint64_t value) {
  if (value == 1) {
    return put_string(w, gmark_css_tbl_counter_ethiopic_units[0]);
  }
  unsigned groups[10];
  size_t count = 0;
  for (uint64_t rest = value; rest; rest /= 100) {
    groups[count++] = (unsigned)(rest % 100);
  }
  counter_outcome r = COUNTER_MADE;
  for (size_t i = count; i-- && r == COUNTER_MADE;) {
    const unsigned group = groups[i];
    const bool odd = i % 2 != 0;
    if (group && !(group == 1 && (i == count - 1 || odd))) {
      if (group / 10) {
        r = put_string(w, gmark_css_tbl_counter_ethiopic_tens[group / 10 - 1]);
      }
      if (group % 10 && r == COUNTER_MADE) {
        r = put_string(w, gmark_css_tbl_counter_ethiopic_units[group % 10 - 1]);
      }
    }
    if (r == COUNTER_MADE && odd && group) {
      r = put_string(w, gmark_css_tbl_counter_ethiopic_marks[0]);
    }
    else if (r == COUNTER_MADE && !odd && i) {
      r = put_string(w, gmark_css_tbl_counter_ethiopic_marks[1]);
    }
  }
  return r;
}

/**
 * The disclosure triangle of a flow: `closed` points to the inline end, `open` to the block end. The draft names the three of `horizontal-tb`; U+25B4 completes them. A triangle is
 * upright in `vertical-rl` and `vertical-lr` (UAX 50) and turns with the line in the sideways modes and under `text-orientation: sideways`, so the character is chosen to point the
 * right way as typeset.
 */
static counter_outcome disclosure(counter_writer * w, bool closed, const GMARK_CSS_Flow * flow) {
  enum { RIGHT, DOWN, LEFT, UP };  /* clockwise */
  static const GMARK_CSS_Counter_Symbol up = {{"\xE2\x96\xB4", 3}, true, false};
  const GMARK_CSS_Counter_Symbol * const toward[4] = {&gmark_css_tbl_counter_disclosure[0], &gmark_css_tbl_counter_disclosure[2], &gmark_css_tbl_counter_disclosure[1], &up};
  const bool rtl = gmark_css_flow_used_direction(flow) == GMARK_CSS_DIRECTION_RTL;
  int target = RIGHT, turned = 0;
  switch (flow->writing_mode) {
  case GMARK_CSS_WRITING_MODE_HORIZONTAL_TB:
    target = closed ? (rtl ? LEFT : RIGHT) : DOWN;
    break;
  case GMARK_CSS_WRITING_MODE_VERTICAL_RL:
  case GMARK_CSS_WRITING_MODE_VERTICAL_LR:
    target = closed ? (rtl ? UP : DOWN) : (flow->writing_mode == GMARK_CSS_WRITING_MODE_VERTICAL_RL ? LEFT : RIGHT);
    turned = flow->text_orientation == GMARK_CSS_TEXT_ORIENTATION_SIDEWAYS ? 1 : 0;
    break;
  case GMARK_CSS_WRITING_MODE_SIDEWAYS_RL:
    target = closed ? (rtl ? UP : DOWN) : LEFT;
    turned = 1;
    break;
  case GMARK_CSS_WRITING_MODE_SIDEWAYS_LR:
    target = closed ? (rtl ? DOWN : UP) : RIGHT;
    turned = -1;
    break;
  }
  return put(w, toward[(target - turned + 4) % 4]);
}

/* ---- the steps of "generate a counter representation" ------------------ */

static bool in_range(const GMARK_CSS_Counter_Style * c, int64_t value) {
  const GMARK_CSS_Counter_Style * from = c;
  if (c->range_auto) {
    switch (c->resolved_system) {
    case GMARK_CSS_COUNTER_ALPHABETIC:
    case GMARK_CSS_COUNTER_SYMBOLIC:
      return value >= 1;
    case GMARK_CSS_COUNTER_ADDITIVE:
      return value >= 0;
    case GMARK_CSS_COUNTER_ALGORITHMIC:
      /* the range of an algorithm is not one of its system: a style that extends one and writes `range: auto` has that of the extended style */
      if (!c->base || c->base->range_auto) {
        return true;
      }
      from = c->base;
      break;
    case GMARK_CSS_COUNTER_CYCLIC:
    case GMARK_CSS_COUNTER_NUMERIC:
    case GMARK_CSS_COUNTER_FIXED:
    case GMARK_CSS_COUNTER_EXTENDS:
      return true;
    }
  }
  for (size_t i = 0; i < from->range_count; i++) {
    const GMARK_CSS_Counter_Range * r = &from->ranges[i];
    if ((r->lower_infinite || value >= r->lower) && (r->upper_infinite || value <= r->upper)) {
      return true;
    }
  }
  return false;
}

static bool uses_negative(GMARK_CSS_Counter_System system) {
  return system == GMARK_CSS_COUNTER_SYMBOLIC || system == GMARK_CSS_COUNTER_ALPHABETIC || system == GMARK_CSS_COUNTER_NUMERIC || system == GMARK_CSS_COUNTER_ADDITIVE
      || system == GMARK_CSS_COUNTER_ALGORITHMIC;
}

/// The initial representation: the system's, of `magnitude` for a system that has a negative sign.
static counter_outcome initial(counter_writer * w, const GMARK_CSS_Counter_Style * c, int64_t value, uint64_t magnitude, const GMARK_CSS_Flow * flow) {
  const GMARK_CSS_Counter_Style * s = c->base ? c->base : c;
  if (c->algorithm == GMARK_CSS_COUNTER_ALGORITHM_DISCLOSURE_OPEN || c->algorithm == GMARK_CSS_COUNTER_ALGORITHM_DISCLOSURE_CLOSED) {
    return disclosure(w, c->algorithm == GMARK_CSS_COUNTER_ALGORITHM_DISCLOSURE_CLOSED, flow);
  }
  const uint64_t n = s->symbol_count;
  switch (c->resolved_system) {
  case GMARK_CSS_COUNTER_CYCLIC: {
    if (!n) {
      return COUNTER_FALL_BACK;
    }
    /* the symbol of index (value - 1) modulo n, without forming value - 1 */
    int64_t r = value % (int64_t)n;
    if (r < 0) {
      r += (int64_t)n;
    }
    return put(w, &s->symbols[((uint64_t)r + n - 1) % n]);
  }
  case GMARK_CSS_COUNTER_FIXED: {
    if (value < c->fixed_first || (uint64_t)value - (uint64_t)c->fixed_first >= n) {
      return COUNTER_FALL_BACK;
    }
    return put(w, &s->symbols[(uint64_t)value - (uint64_t)c->fixed_first]);
  }
  case GMARK_CSS_COUNTER_SYMBOLIC: {
    if (!n || !magnitude) {
      return COUNTER_FALL_BACK;
    }
    return put_times(w, &s->symbols[(magnitude - 1) % n], (magnitude - 1) / n + 1);
  }
  case GMARK_CSS_COUNTER_ALPHABETIC:
  case GMARK_CSS_COUNTER_NUMERIC: {
    const bool alphabetic = c->resolved_system == GMARK_CSS_COUNTER_ALPHABETIC;
    if (n < 2 || (alphabetic && !magnitude)) {
      return COUNTER_FALL_BACK;
    }
    if (!magnitude) {
      return put(w, &s->symbols[0]);
    }
    size_t digits[COUNTER_MAX_DIGITS];
    size_t count = 0;
    for (uint64_t rest = magnitude; rest; rest /= n) {
      if (alphabetic) {
        rest--;
      }
      digits[count++] = (size_t)(rest % n);
    }
    while (count) {
      const counter_outcome r = put(w, &s->symbols[digits[--count]]);
      if (r != COUNTER_MADE) {
        return r;
      }
    }
    return COUNTER_MADE;
  }
  case GMARK_CSS_COUNTER_ADDITIVE: {
    if (!magnitude) {
      for (size_t i = 0; i < s->additive_count; i++) {
        if (!s->additive[i].weight) {
          return put(w, &s->additive[i].symbol);
        }
      }
      return COUNTER_FALL_BACK;
    }
    uint64_t rest = magnitude;
    for (size_t i = 0; i < s->additive_count && rest; i++) {
      const int64_t weight = s->additive[i].weight;
      if (weight <= 0 || (uint64_t)weight > rest) {
        continue;
      }
      const counter_outcome r = put_times(w, &s->additive[i].symbol, rest / (uint64_t)weight);
      if (r != COUNTER_MADE) {
        return r;
      }
      rest %= (uint64_t)weight;
    }
    return rest ? COUNTER_FALL_BACK : COUNTER_MADE;
  }
  case GMARK_CSS_COUNTER_ALGORITHMIC: {
    if (c->algorithm == GMARK_CSS_COUNTER_ALGORITHM_ETHIOPIC_NUMERIC) {
      return magnitude ? ethiopic(w, magnitude) : COUNTER_FALL_BACK;
    }
    for (size_t i = 0; i < CSS_COUNTER_LONGHAND_COUNT; i++) {
      if (gmark_css_tbl_counter_longhand[i].algorithm == c->algorithm) {
        return longhand(w, &gmark_css_tbl_counter_longhand[i], magnitude);
      }
    }
    return COUNTER_FALL_BACK;
  }
  case GMARK_CSS_COUNTER_EXTENDS:
    break;
  }
  return COUNTER_FALL_BACK;
}

/**
 * Pad and wrap in the negative sign: the representation so far gets a head (the sign's prefix, then the pads) and a tail (the sign's suffix).
 */
static counter_outcome pad_and_sign(counter_writer * w, const GMARK_CSS_Counter_Style * c, bool negative, size_t pad_limit) {
  uint64_t pads = 0;
  size_t pad_cost = 0;
  if (c->pad_length) {
    size_t length = clusters_of(w);
    if (negative) {
      length += clusters_of_symbol(&c->negative_prefix) + clusters_of_symbol(&c->negative_suffix);
    }
    if (c->pad_length > length) {
      pads = c->pad_length - length;
      pad_cost = symbol_cost(&c->pad_symbol, pad_limit);
    }
  }
  const bool lengthened = pads && pad_cost;
  if (lengthened) {
    /* the whole representation is now one that an author's number lengthens */
    if (w->used > pad_limit) {
      return COUNTER_FALL_BACK;
    }
    w->limit = pad_limit;
  }
  else {
    pads = 0;
  }
  if (!negative && !pads) {
    return COUNTER_MADE;
  }
  /* the head is written after the representation, measured, and rotated in front of it */
  GMARK_CSS_Counter_Text * t = w->out;
  const size_t body_end = t->length, body_images_end = t->image_count;
  counter_outcome r = negative ? put(w, &c->negative_prefix) : COUNTER_MADE;
  if (r == COUNTER_MADE && pads) {
    r = put_times(w, &c->pad_symbol, pads);
  }
  if (r != COUNTER_MADE) {
    return r;
  }
  const size_t body = body_end - w->start, head = t->length - body_end;
  const size_t body_images = body_images_end - w->start_image, head_images = t->image_count - body_images_end;
  if (head && body) {
    if (!text_reserve(t, body)) {
      return COUNTER_OOM;
    }
    char * at = t->data + w->start;
    memcpy(t->data + t->length, at, body);      /* body head body */
    memmove(at, at + body, head + body);        /* head body */
    t->data[t->length] = '\0';
  }
  if (head_images || body_images) {
    if (!images_reserve(t, body_images)) {
      return COUNTER_OOM;
    }
    GMARK_CSS_Counter_Image * at = t->images + w->start_image;
    if (head_images && body_images) {
      memcpy(t->images + t->image_count, at, body_images * sizeof *at);
      memmove(at, at + body_images, (head_images + body_images) * sizeof *at);
    }
    for (size_t i = 0; i < head_images; i++) {
      at[i].offset -= body;
    }
    for (size_t i = 0; i < body_images; i++) {
      at[head_images + i].offset += head;
    }
  }
  return negative ? put(w, &c->negative_suffix) : COUNTER_MADE;
}

static counter_outcome attempt(counter_writer * w, const GMARK_CSS_Counter_Style * c, int64_t value, const GMARK_CSS_Flow * flow, size_t repeated_limit) {
  if (!in_range(c, value)) {
    return COUNTER_FALL_BACK;
  }
  const bool negative = value < 0 && uses_negative(c->resolved_system);
  const uint64_t magnitude = negative ? 0u - (uint64_t)value : (uint64_t)value;
  const bool repeats = c->resolved_system == GMARK_CSS_COUNTER_SYMBOLIC || c->resolved_system == GMARK_CSS_COUNTER_ADDITIVE;
  w->limit = repeats || repeated_limit > GMARK_CSS_COUNTER_PLAIN_CODEPOINTS ? repeated_limit : GMARK_CSS_COUNTER_PLAIN_CODEPOINTS;
  w->used = 0;
  counter_outcome r = initial(w, c, value, magnitude, flow);
  if (r == COUNTER_MADE && c->algorithm == GMARK_CSS_COUNTER_ALGORITHM_NKO_ORDINAL) {
    /* U+0307 after a final digit of value 1, else U+0323 */
    const GMARK_CSS_Counter_Style * s = c->base ? c->base : c;
    r = put_string(w, s->symbol_count && magnitude % s->symbol_count == 1 ? "\xCC\x87" : "\xCC\xA3");
  }
  if (r == COUNTER_MADE) {
    r = pad_and_sign(w, c, negative, repeated_limit);
  }
  return r;
}

static const GMARK_CSS_Counter_Style * decimal_style(void) {
  return gmark_css_counter_style_predefined("decimal", 7);
}

/// The style to use for one that was given: `decimal` for none, or for a rule that defines nothing.
static const GMARK_CSS_Counter_Style * usable(const GMARK_CSS_Counter_Style * style) {
  return style && style->valid ? style : decimal_style();
}

static const GMARK_CSS_Counter_Style * fallback_of(const GMARK_CSS_Counter_Style * c) {
  const GMARK_CSS_Counter_Style * next = c->fallback_style;
  if (!next && c->fallback.data) {
    next = gmark_css_counter_style_predefined(c->fallback.data, c->fallback.length);
  }
  return usable(next);
}

static bool unresolved(const GMARK_CSS_Counter_Style * c) {
  return c->resolved_system == GMARK_CSS_COUNTER_EXTENDS;
}

GMARK_CSS_Status gmark_css_counter_style_generate(const GMARK_CSS_Counter_Style * style, int64_t value, const GMARK_CSS_Counter_Options * options, GMARK_CSS_Counter_Text * out) {
  if (!out || (style && style->valid && unresolved(style))) {
    return GMARK_CSS_E_INVALID;
  }
  static const GMARK_CSS_Counter_Options defaults;
  const GMARK_CSS_Counter_Options * o = options ? options : &defaults;
  size_t limit = o->max_codepoints ? o->max_codepoints : GMARK_CSS_COUNTER_DEFAULT_CODEPOINTS;
  if (limit < GMARK_CSS_COUNTER_MIN_CODEPOINTS) {
    limit = GMARK_CSS_COUNTER_MIN_CODEPOINTS;
  }
  if (!text_reserve(out, 0)) {
    return GMARK_CSS_E_OOM;
  }
  counter_writer w = {out, out->length, out->image_count, 0, 0};
  /* Follow `fallback` until a style represents the value. A style gives one answer for one value, so a loop may be walked more than once before it is seen (Brent's method). */
  const GMARK_CSS_Counter_Style * c = usable(style);
  const GMARK_CSS_Counter_Style * mark = c;
  size_t steps = 0, power = 1;
  for (;;) {
    const counter_outcome r = unresolved(c) ? COUNTER_FALL_BACK : attempt(&w, c, value, &o->flow, limit);
    if (r == COUNTER_MADE) {
      return GMARK_CSS_OK;
    }
    take_back(&w);
    if (r == COUNTER_OOM) {
      return GMARK_CSS_E_OOM;
    }
    const GMARK_CSS_Counter_Style * next = fallback_of(c);
    if (next == mark || next == c) {
      next = decimal_style();  /* "If a loop in the specified fallbacks is detected, the decimal style must be used instead" */
    }
    else if (++steps == power) {
      mark = next;
      power *= 2;
      steps = 0;
    }
    c = next;
  }
}

static GMARK_CSS_Status append_affix(const GMARK_CSS_Counter_Style * style, bool suffix, GMARK_CSS_Counter_Text * out) {
  if (!out || (style && style->valid && unresolved(style))) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Counter_Style * c = usable(style);
  const GMARK_CSS_Counter_Symbol * s = suffix ? &c->suffix : &c->prefix;
  if (!text_reserve(out, 0)) {
    return GMARK_CSS_E_OOM;
  }
  return !s->text.data || text_put_symbol(out, s) ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
}

GMARK_CSS_Status gmark_css_counter_style_append_prefix(const GMARK_CSS_Counter_Style * style, GMARK_CSS_Counter_Text * out) {
  return append_affix(style, false, out);
}

GMARK_CSS_Status gmark_css_counter_style_append_suffix(const GMARK_CSS_Counter_Style * style, GMARK_CSS_Counter_Text * out) {
  return append_affix(style, true, out);
}
