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
 * @file encoding_core.h
 * @brief The Encoding Standard's encodings, labels and statuses.
 *
 * This module implements the WHATWG Encoding Standard
 * (https://encoding.spec.whatwg.org/): the table of encodings and the labels
 * that name them, and (in encoding_decode.h and encoding_encode.h) the
 * standard's decoders and encoders. It is the layer HTML's encoding sniffing,
 * forms and serialization are defined against, and it stands alone: nothing in
 * it reads a locale or calls `iconv`.
 *
 * **What this release reads and writes.** UTF-8, UTF-16LE, UTF-16BE, the
 * `replacement` encoding, `x-user-defined` and all 28 single-byte encodings
 * (`ibm866`, the ISO-8859 family, `koi8-r`, `koi8-u`, `macintosh`,
 * `windows-874`, `windows-1250` to `windows-1258`, `x-mac-cyrillic`, and
 * `ISO-8859-8-I`), and **the seven multi-byte legacy encodings** (`gbk`,
 * `gb18030`, `Big5`, `EUC-JP`, `ISO-2022-JP`, `Shift_JIS` and `EUC-KR`), each
 * as the standard defines it (which is not always what iconv, Python or ICU do:
 * see the manual's page for the Encoding module). Every encoding of the standard
 * has a decoder and all but `replacement` and the two UTF-16 encodings an
 * encoder, so GMARK_ENCODING_E_UNSUPPORTED is no longer returned; it stays in
 * the enum for the callers and programs that name it.
 */

#ifndef GHOTI_IO_GMARK_ENCODING_ENCODING_CORE_H
#define GHOTI_IO_GMARK_ENCODING_ENCODING_CORE_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @enum GMARK_Encoding
 * @brief The standard's 40 encodings, in the order of its table.
 *
 * `GMARK_ENCODING_NONE` (0) is not an encoding: it is what an unknown label
 * resolves to, and the value of a zeroed field. The numeric values of the others
 * are not part of the interface (the order follows the standard's table, which
 * a revision of the standard may extend); `GMARK_ENCODING_COUNT` is one more
 * than the largest, so that it can size an array indexed by encoding.
 */
typedef enum {
  GMARK_ENCODING_NONE = 0, ///< Not an encoding (an unknown label).

  GMARK_ENCODING_UTF_8,        ///< UTF-8. The only encoding new formats are to use.

  GMARK_ENCODING_IBM866,       ///< ibm866 (DOS Cyrillic).
  GMARK_ENCODING_ISO_8859_2,   ///< ISO-8859-2 (Latin 2).
  GMARK_ENCODING_ISO_8859_3,   ///< ISO-8859-3 (Latin 3); seven bytes map to nothing.
  GMARK_ENCODING_ISO_8859_4,   ///< ISO-8859-4 (Latin 4).
  GMARK_ENCODING_ISO_8859_5,   ///< ISO-8859-5 (Cyrillic).
  GMARK_ENCODING_ISO_8859_6,   ///< ISO-8859-6 (Arabic); the "-e" and "-i" labels are this too.
  GMARK_ENCODING_ISO_8859_7,   ///< ISO-8859-7 (Greek).
  GMARK_ENCODING_ISO_8859_8,   ///< ISO-8859-8 (Hebrew, visual order).
  GMARK_ENCODING_ISO_8859_8_I, ///< ISO-8859-8-I (Hebrew, logical order); the same bytes as ISO-8859-8.
  GMARK_ENCODING_ISO_8859_10,  ///< ISO-8859-10 (Latin 6).
  GMARK_ENCODING_ISO_8859_13,  ///< ISO-8859-13 (Baltic).
  GMARK_ENCODING_ISO_8859_14,  ///< ISO-8859-14 (Celtic).
  GMARK_ENCODING_ISO_8859_15,  ///< ISO-8859-15 (Latin 9).
  GMARK_ENCODING_ISO_8859_16,  ///< ISO-8859-16 (Latin 10).
  GMARK_ENCODING_KOI8_R,       ///< KOI8-R.
  GMARK_ENCODING_KOI8_U,       ///< KOI8-U.
  GMARK_ENCODING_MACINTOSH,    ///< macintosh (Mac OS Roman).
  GMARK_ENCODING_WINDOWS_874,  ///< windows-874 (Thai).
  GMARK_ENCODING_WINDOWS_1250, ///< windows-1250 (Central European).
  GMARK_ENCODING_WINDOWS_1251, ///< windows-1251 (Cyrillic).
  GMARK_ENCODING_WINDOWS_1252, ///< windows-1252, which the labels `latin1`, `iso-8859-1` and `ascii` also name.
  GMARK_ENCODING_WINDOWS_1253, ///< windows-1253 (Greek).
  GMARK_ENCODING_WINDOWS_1254, ///< windows-1254 (Turkish).
  GMARK_ENCODING_WINDOWS_1255, ///< windows-1255 (Hebrew).
  GMARK_ENCODING_WINDOWS_1256, ///< windows-1256 (Arabic).
  GMARK_ENCODING_WINDOWS_1257, ///< windows-1257 (Baltic).
  GMARK_ENCODING_WINDOWS_1258, ///< windows-1258 (Vietnamese).
  GMARK_ENCODING_X_MAC_CYRILLIC, ///< x-mac-cyrillic.

  GMARK_ENCODING_GBK,          ///< GBK (its decoder is gb18030's; its encoder writes no four-byte form).
  GMARK_ENCODING_GB18030,      ///< gb18030.
  GMARK_ENCODING_BIG5,         ///< Big5 (with the Hong Kong supplementary characters).
  GMARK_ENCODING_EUC_JP,       ///< EUC-JP (JIS X 0208, half-width katakana, and JIS X 0212 for the decoder).
  GMARK_ENCODING_ISO_2022_JP,  ///< ISO-2022-JP, the stateful one: ASCII, Roman, katakana (decoder) and JIS X 0208 by escape sequences.
  GMARK_ENCODING_SHIFT_JIS,    ///< Shift_JIS (the Windows-31J extensions, and the end-user-defined area as private use).
  GMARK_ENCODING_EUC_KR,       ///< EUC-KR (the Unified Hangul Code, Windows code page 949).

  GMARK_ENCODING_REPLACEMENT,  ///< replacement: what `hz-gb-2312`, `iso-2022-kr` and the like decode as (one U+FFFD).
  GMARK_ENCODING_UTF_16BE,     ///< UTF-16BE. A decoder only.
  GMARK_ENCODING_UTF_16LE,     ///< UTF-16LE, which the label `utf-16` also names. A decoder only.
  GMARK_ENCODING_X_USER_DEFINED, ///< x-user-defined: 0x80 to 0xFF are U+F780 to U+F7FF.

  GMARK_ENCODING_COUNT         ///< One more than the largest encoding; not an encoding.
} GMARK_Encoding;

/**
 * @enum GMARK_Encoding_Status
 * @brief What the decoders and encoders report.
 *
 * A damaged input is not a failure in the standard's default mode (it becomes
 * U+FFFD, or a numeric character reference, and is counted); it is
 * GMARK_ENCODING_E_MALFORMED or GMARK_ENCODING_E_UNENCODABLE only in the
 * fatal modes.
 */
typedef enum {
  GMARK_ENCODING_OK = 0,      ///< Success.
  GMARK_ENCODING_E_INVALID,   ///< An argument was unusable (NULL data with a length, NULL sink or
                              ///< output, an encoding that is `GMARK_ENCODING_NONE` or out of range).
  GMARK_ENCODING_E_OOM,       ///< Out of memory. Nothing is leaked.
  GMARK_ENCODING_E_OPTIONS,   ///< An option value out of range (an error mode that is none of the enum).
  GMARK_ENCODING_E_UNSUPPORTED, ///< The encoding is one of the standard's but this release has no codec for it. Every encoding of the
                              ///< standard has a decoder now, so no function returns this (see gmark_encoding_is_supported()).
  GMARK_ENCODING_E_NO_ENCODER,  ///< The encoding has no encoder: `replacement`, UTF-16BE and UTF-16LE.
                              ///< The standard encodes for these as UTF-8; see gmark_encoding_output_encoding().
  GMARK_ENCODING_E_MALFORMED, ///< Fatal mode: the input is not well-formed in the encoding (for a decoder),
                              ///< or not well-formed UTF-8 (for an encoder).
  GMARK_ENCODING_E_UNENCODABLE, ///< Fatal mode: a code point the encoding cannot represent.
  GMARK_ENCODING_E_LIMIT_OUTPUT, ///< More than `max_output_bytes` of output. The sink has received a
                              ///< prefix of it, never more than the limit.
  GMARK_ENCODING_E_WRITE,     ///< The sink refused output (its function returned false).
  GMARK_ENCODING_E_INTERNAL   ///< A defect of this library: a codec asked for more than the drivers can give it. Never content; please report it.
} GMARK_Encoding_Status;

/**
 * @brief Where output goes: a function called with each chunk.
 *
 * Chunks are of up to a few kilobytes, cut only between code points (a
 * decoder's chunk is whole UTF-8 sequences; an encoder's, whole encoded
 * characters). The bytes are not terminated and are valid only for the call.
 *
 * @param user  The sink's `user`.
 * @param bytes The chunk; not NUL-terminated.
 * @param len   Its length, more than 0.
 * @return true to continue; false to stop, which the call reports as
 *   GMARK_ENCODING_E_WRITE (the sink then receives nothing more).
 */
typedef bool (*GMARK_Encoding_Write_Function)(void * user, const char * bytes, size_t len);

/**
 * @struct GMARK_Encoding_Sink
 * @brief Where decoded or encoded bytes go.
 */
typedef struct {
  GMARK_Encoding_Write_Function write; ///< Called for each chunk. Not NULL.
  void * user;                         ///< Passed back unchanged.
} GMARK_Encoding_Sink;

/**
 * @brief The most bytes of UTF-8 that a sink (gmark_decoder_decode(), gmark_decoder_decode_mapped()) is given in one call.
 *
 * A caller that keeps something for each byte of a chunk (a source map in another form) can size it with this.
 */
#define GMARK_ENCODING_MAX_CHUNK 4096

/**
 * @struct GMARK_Encoding_Source_Map
 * @brief Where the code points of a decoded chunk came from.
 *
 * Given to a mapped sink (gmark_decoder_decode_mapped()) with each chunk of UTF-8, as two arrays with **one entry for
 * every byte of the chunk**. All the bytes of a code point share their entry. `offsets[i]` is the offset, from the start of
 * the stream (the first byte after the last flush or failure, a byte order mark included), of the first byte of the input that
 * the code point was decoded from: for an ill-formed sequence the first byte of the replaced subpart, for an ISO-2022-JP
 * character the first byte of its own bytes (not the escape sequence that selected the mode). `replaced[i]` is non-zero when the
 * code point is the U+FFFD that stands for ill-formed input (the decoder's replacement mode), and zero for every other code
 * point, a U+FFFD that the input spelled included. `widths[i]` is how many bytes of the input the code point was decoded from, so that
 * `offsets[i] + widths[i]` is the offset just after it: for an ill-formed sequence the bytes of the replaced subpart, for an ISO-2022-JP
 * character its own bytes (not the escape sequences before it), and 15 at most. The place after a code point is not always the place
 * where the next one begins, because shift sequences and the like lie between them, and a reader that is cut anywhere has to know the
 * one before it knows the other. All three arrays are valid only for the call.
 */
typedef struct {
  const size_t * offsets;          ///< One per byte of the chunk.
  const unsigned char * replaced;  ///< One per byte of the chunk.
  const unsigned char * widths;    ///< One per byte of the chunk: the bytes of the input that the code point was decoded from.
} GMARK_Encoding_Source_Map;

/**
 * @brief Where a decoder's output goes when the caller also wants to know where it came from.
 *
 * As GMARK_Encoding_Write_Function, with the chunk's GMARK_Encoding_Source_Map. The chunks are cut as for the plain sink: only
 * between code points, of up to a few kilobytes.
 *
 * @return true to continue; false to stop (GMARK_ENCODING_E_WRITE).
 */
typedef bool (*GMARK_Encoding_Mapped_Write_Function)(
    void * user, const char * bytes, size_t len, const GMARK_Encoding_Source_Map * map);

/**
 * @struct GMARK_Encoding_Mapped_Sink
 * @brief A sink that receives the source map of each chunk.
 */
typedef struct {
  GMARK_Encoding_Mapped_Write_Function write; ///< Called for each chunk. Not NULL.
  void * user;                                ///< Passed back unchanged.
} GMARK_Encoding_Mapped_Sink;

/**
 * @brief A static, human-readable name for a status.
 *
 * Every status has a name of its own, and no two are alike.
 *
 * @param status Any value; an unknown one returns "unknown status".
 * @return A string that is never freed.
 */
GMARK_API const char * gmark_encoding_status_string(GMARK_Encoding_Status status);

/**
 * @brief The encoding a label names (the standard's "get an encoding").
 *
 * Leading and trailing ASCII white space (U+0009, U+000A, U+000C, U+000D and
 * U+0020, not U+000B and not the Unicode spaces) is removed, and the rest is
 * matched against the standard's table of 228 labels without regard to ASCII
 * case. Nothing else is accepted: not an IANA name that is not on the list,
 * not a label with an embedded NUL, not the empty string.
 *
 * **A label for `replacement` returns GMARK_ENCODING_REPLACEMENT.** The Encoding
 * API's `TextDecoder` refuses that (it throws), but the standard's algorithm
 * resolves it, and HTML needs it to: a `<meta charset=hz-gb-2312>` is an
 * ordinary, resolvable label whose decoder yields one U+FFFD.
 *
 * @param label The label; not necessarily NUL-terminated. NULL is an unknown label.
 * @param len   Its length in bytes.
 * @return The encoding, or GMARK_ENCODING_NONE for an unknown label.
 */
GMARK_API GMARK_Encoding gmark_encoding_for_label(const char * label, size_t len);

/**
 * @brief The standard's name for an encoding.
 *
 * "UTF-8", "windows-1252", "Shift_JIS", "gb18030", "x-user-defined" and so on:
 * the spelling of the table in section 4.2. Lowercasing it (ASCII) gives the
 * label `TextDecoder.encoding` reports.
 *
 * @param encoding Any value.
 * @return A string that is never freed, or NULL for GMARK_ENCODING_NONE and for a value that is
 *   not an encoding.
 */
GMARK_API const char * gmark_encoding_name(GMARK_Encoding encoding);

/**
 * @brief Whether bytes 0x00 to 0x7F always mean U+0000 to U+007F.
 *
 * False for UTF-16BE, UTF-16LE, ISO-2022-JP and `replacement`; true for
 * every other encoding, `x-user-defined` included. (ISO-2022-JP maps the bytes
 * of its ASCII state that way but not in its other states, which an escape
 * sequence switches into; HTML's definition excludes it for that reason.)
 *
 * @param encoding Any value; false for anything that is not an encoding.
 */
GMARK_API bool gmark_encoding_is_ascii_compatible(GMARK_Encoding encoding);

/**
 * @brief The encoding to encode with when the standard says "get an output encoding".
 *
 * `replacement`, UTF-16BE and UTF-16LE have no encoder and encode as UTF-8
 * (URL parsing and form submission use this); every other encoding is its own.
 *
 * @param encoding Any value.
 * @return The output encoding, or GMARK_ENCODING_NONE for anything that is not an encoding.
 */
GMARK_API GMARK_Encoding gmark_encoding_output_encoding(GMARK_Encoding encoding);

/**
 * @brief Whether this release has a decoder for the encoding.
 *
 * True for every encoding of the standard (the multi-byte legacy encodings
 * GBK, gb18030, Big5, EUC-JP, ISO-2022-JP, Shift_JIS and EUC-KR have decoders and
 * encoders since the stage that added them). An encoder exists for all of them
 * but `replacement`, UTF-16BE and UTF-16LE.
 *
 * @param encoding Any value; false for anything that is not an encoding.
 */
GMARK_API bool gmark_encoding_is_supported(GMARK_Encoding encoding);

/**
 * @brief Whether this release has an encoder for the encoding.
 *
 * False for `replacement`, UTF-16BE and UTF-16LE (the standard gives them none: encode with gmark_encoding_output_encoding(), which is UTF-8) and for
 * anything that is not an encoding. gmark_encoder_new() says the same with GMARK_ENCODING_E_NO_ENCODER.
 *
 * @param encoding Any value.
 */
GMARK_API bool gmark_encoding_has_encoder(GMARK_Encoding encoding);

/**
 * @brief How many labels the table holds (228 for the standard as pinned).
 */
GMARK_API size_t gmark_encoding_label_count(void);

/**
 * @brief One label of the table, in ascending byte order.
 *
 * For listing the table (and for testing it): the labels are lowercase ASCII.
 *
 * @param index    0 to gmark_encoding_label_count() - 1.
 * @param label    Receives a pointer to the label, which is static and is **not**
 *                 NUL-terminated (use `len`). May be NULL.
 * @param len      Receives the label's length. May be NULL.
 * @param encoding Receives the encoding the label names. May be NULL.
 * @return false (and writes nothing) if `index` is out of range.
 */
GMARK_API bool gmark_encoding_label_at(
    size_t index, const char ** label, size_t * len, GMARK_Encoding * encoding);

/**
 * @brief Release a buffer from gmark_encoding_decode_buffer() or gmark_encoding_encode_buffer().
 *
 * The buffer is released with the allocator it was made with, which it carries in a header of its own.
 * (Do not pass it to free(), and do not use the memory before it.)
 *
 * @param buffer The buffer. NULL is ignored.
 */
GMARK_API void gmark_encoding_buffer_free(char * buffer);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_ENCODING_ENCODING_CORE_H
