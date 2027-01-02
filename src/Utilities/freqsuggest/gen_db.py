#!/usr/bin/env python3
"""
Compile freqsuggest.csv into a compact, zero-heap embedded binary header (freq_db.hpp)
suitable for PortaPack Mayhem standalone apps (HackRF One 64 KiB / 88 KiB RAM budget).

Encoding format:
  - Frequencies stored in 125 Hz units (exact for 125 Hz / 6.25 kHz / 12.5 kHz / 25 kHz
    channels up to 536 GHz; covers 3 kHz VLF through 24.25 GHz SHF with <= 62 Hz rounding).
  - Each record in `kFreqDbData[]` (sorted ascending by start_125):
      varint(delta_start_125)   // start_125 - prev_start_125
      varint(span_125)          // end_125 - start_125
      uint8_t mod_id            // index into kModTable
      uint8_t cat_id            // index into kCatTable
      uint8_t reg_id            // index into kRegTable
      uint8_t name_len          // encoded byte length of name
      uint8_t name_bytes[name_len]  // ASCII (<0x80) or dictionary token (0x80..0xFF)
  - Relocation safety: verifies that no 4-byte-aligned word inside kFreqDbData falls in
    PortaPack's standalone relocation range [0xADB10000, 0xADB30000).
"""

import csv
import pathlib
import struct
import sys
from collections import Counter


UNIT_HZ = 125
RELOC_LO = 0xADB10000
RELOC_HI = 0xADB30000


def uleb128(v: int) -> bytes:
    assert v >= 0
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        if v:
            out.append(b | 0x80)
        else:
            out.append(b)
            break
    return bytes(out)


def build_token_dict(names, max_tokens=128):
    """Greedy byte-pair / substring dictionary compression using bytes 0x80..0xFF."""
    # Start with ASCII byte arrays (sanitize any non-ASCII to '?')
    encoded = [bytearray(ord(c) if 32 <= ord(c) < 127 else ord("?") for c in n) for n in names]
    tokens = []  # index i -> raw ASCII bytes

    # Seed with high-value multi-char substrings via greedy savings
    # We run iterative pair merging (BPE) into tokens 0x80..0xFF, but store each
    # token expanded to pure ASCII so the M0 decoder is non-recursive (1 loop, 0 stack!).
    for tok_idx in range(max_tokens):
        pairs = Counter()
        for seq in encoded:
            for i in range(len(seq) - 1):
                pairs[(seq[i], seq[i + 1])] += 1
        if not pairs:
            break
        best_pair, count = pairs.most_common(1)[0]
        # Expand pair to ASCII to check table cost vs savings
        a_bytes = bytes([best_pair[0]]) if best_pair[0] < 0x80 else tokens[best_pair[0] - 0x80]
        b_bytes = bytes([best_pair[1]]) if best_pair[1] < 0x80 else tokens[best_pair[1] - 0x80]
        expanded = a_bytes + b_bytes
        # Savings = count * 1 byte minus (len(expanded) + 2 bytes offset/nul overhead)
        if count <= len(expanded) + 2:
            break

        tok_byte = 0x80 + tok_idx
        tokens.append(expanded)

        # Replace non-overlapping occurrences
        p0, p1 = best_pair
        for seq in encoded:
            i = 0
            out = bytearray()
            n = len(seq)
            while i < n:
                if i + 1 < n and seq[i] == p0 and seq[i + 1] == p1:
                    out.append(tok_byte)
                    i += 2
                else:
                    out.append(seq[i])
                    i += 1
            seq[:] = out

    return tokens, [bytes(s) for s in encoded]


def pack_string_pool(items):
    """Pack list of bytes/strings as NUL-terminated pool + uint16_t offsets."""
    pool = bytearray()
    offsets = []
    for it in items:
        b = it.encode("ascii") if isinstance(it, str) else bytes(it)
        offsets.append(len(pool))
        pool.extend(b)
        pool.append(0)
    return bytes(pool), offsets


def has_reloc_collision(blob: bytes) -> bool:
    for off in range(0, len(blob) - 3, 4):
        w = struct.unpack_from("<I", blob, off)[0]
        if RELOC_LO <= w < RELOC_HI:
            return True
    # Also check unaligned offsets just in case linker places array at odd offset
    for off in range(0, len(blob) - 3):
        w = struct.unpack_from("<I", blob, off)[0]
        if RELOC_LO <= w < RELOC_HI:
            return True
    return False


def format_c_bytes(data: bytes, indent="    ", per_line=16) -> str:
    lines = []
    for i in range(0, len(data), per_line):
        chunk = data[i:i + per_line]
        lines.append(indent + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
    return "\n".join(lines)


def format_c_u16(vals, indent="    ", per_line=12) -> str:
    lines = []
    for i in range(0, len(vals), per_line):
        chunk = vals[i:i + per_line]
        lines.append(indent + ", ".join(str(v) for v in chunk) + ",")
    return "\n".join(lines)


def main():
    here = pathlib.Path(__file__).resolve().parent
    csv_path = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else here / "freqsuggest.csv"
    out_path = pathlib.Path(sys.argv[2]) if len(sys.argv) > 2 else here / "freq_db.hpp"

    rows = []
    with csv_path.open("r", encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        for r in reader:
            s_hz = int(r["start_hz"])
            e_hz = int(r["end_hz"])
            s_u = s_hz // UNIT_HZ
            e_u = (e_hz + UNIT_HZ - 1) // UNIT_HZ
            if e_u < s_u:
                e_u = s_u
            rows.append((s_u, e_u, r["modulation"], r["category"], r["region"], r["name"]))

    # Ensure sorted by start_125
    rows.sort(key=lambda r: (r[0], -(r[1] - r[0]), r[3], r[5]))

    mods = sorted({r[2] for r in rows})
    cats = sorted({r[3] for r in rows})
    regs = sorted({r[4] for r in rows})
    assert len(mods) <= 255 and len(cats) <= 255 and len(regs) <= 255

    mod_idx = {v: i for i, v in enumerate(mods)}
    cat_idx = {v: i for i, v in enumerate(cats)}
    reg_idx = {v: i for i, v in enumerate(regs)}

    tokens, enc_names = build_token_dict([r[5] for r in rows], max_tokens=128)

    # Verify lossless round-trip of every single name!
    for idx, (r, enc) in enumerate(zip(rows, enc_names)):
        dec = bytearray()
        for b in enc:
            if b >= 0x80:
                dec.extend(tokens[b - 0x80])
            else:
                dec.append(b)
        expected = "".join(c if 32 <= ord(c) < 127 else "?" for c in r[5]).encode("ascii")
        assert bytes(dec) == expected, f"Roundtrip mismatch at row {idx}: {dec!r} != {expected!r}"

    # Build packed record stream
    stream = bytearray()
    prev_s = 0
    for (s_u, e_u, mod, cat, reg, _name), enc in zip(rows, enc_names):
        delta_s = s_u - prev_s
        span = e_u - s_u
        prev_s = s_u
        assert len(enc) <= 255
        stream.extend(uleb128(delta_s))
        stream.extend(uleb128(span))
        stream.append(mod_idx[mod])
        stream.append(cat_idx[cat])
        stream.append(reg_idx[reg])
        stream.append(len(enc))
        stream.extend(enc)

    mod_pool, mod_off = pack_string_pool(mods)
    cat_pool, cat_off = pack_string_pool(cats)
    reg_pool, reg_off = pack_string_pool(regs)
    tok_pool, tok_off = pack_string_pool(tokens)

    # Find a 1-byte XOR mask for stream so NO 4-byte sequence (aligned or unaligned)
    # falls inside PortaPack's standalone relocation window [0xADB10000, 0xADB30000).
    xor_mask = None
    masked_stream = None
    for cand in range(256):
        test_blob = bytes(b ^ cand for b in stream)
        if not has_reloc_collision(test_blob):
            xor_mask = cand
            masked_stream = test_blob
            break
    assert xor_mask is not None, "Failed to find relocation-safe XOR mask!"

    for label, blob in [
        ("mod_pool", mod_pool),
        ("cat_pool", cat_pool),
        ("reg_pool", reg_pool),
        ("tok_pool", tok_pool),
    ]:
        assert not has_reloc_collision(blob), f"Relocation range collision in {label}!"

    total_bytes = (
        len(stream)
        + len(mod_pool) + len(mod_off) * 2
        + len(cat_pool) + len(cat_off) * 2
        + len(reg_pool) + len(reg_off) * 2
        + len(tok_pool) + len(tok_off) * 2
    )

    header = f"""// Auto-generated from {csv_path.name} by gen_db.py — do not edit manually.
// Records: {len(rows)}, Encoded payload: {total_bytes} bytes (unit = {UNIT_HZ} Hz).
#pragma once

#include <cstdint>
#include <cstddef>

namespace freqdb {{

static constexpr uint32_t kUnitHz = {UNIT_HZ}U;
static constexpr uint8_t kXorMask = 0x{xor_mask:02X}U;
static constexpr uint16_t kRecordCount = {len(rows)}U;
static constexpr uint8_t kModCount = {len(mods)}U;
static constexpr uint8_t kCatCount = {len(cats)}U;
static constexpr uint8_t kRegCount = {len(regs)}U;
static constexpr uint8_t kTokenCount = {len(tokens)}U;

alignas(4) static constexpr uint8_t kModPool[] = {{
{format_c_bytes(mod_pool)}
}};
static constexpr uint16_t kModOff[{len(mod_off)}] = {{
{format_c_u16(mod_off)}
}};

alignas(4) static constexpr uint8_t kCatPool[] = {{
{format_c_bytes(cat_pool)}
}};
static constexpr uint16_t kCatOff[{len(cat_off)}] = {{
{format_c_u16(cat_off)}
}};

alignas(4) static constexpr uint8_t kRegPool[] = {{
{format_c_bytes(reg_pool)}
}};
static constexpr uint16_t kRegOff[{len(reg_off)}] = {{
{format_c_u16(reg_off)}
}};

alignas(4) static constexpr uint8_t kTokPool[] = {{
{format_c_bytes(tok_pool)}
}};
static constexpr uint16_t kTokOff[{len(tok_off)}] = {{
{format_c_u16(tok_off)}
}};

alignas(4) static constexpr uint8_t kFreqDbStream[{len(masked_stream)}] = {{
{format_c_bytes(masked_stream)}
}};

inline const char* mod_name(uint8_t id) {{
    return (id < kModCount) ? reinterpret_cast<const char*>(kModPool + kModOff[id]) : "?";
}}

inline const char* cat_name(uint8_t id) {{
    return (id < kCatCount) ? reinterpret_cast<const char*>(kCatPool + kCatOff[id]) : "?";
}}

inline const char* reg_name(uint8_t id) {{
    return (id < kRegCount) ? reinterpret_cast<const char*>(kRegPool + kRegOff[id]) : "?";
}}

inline uint32_t read_uleb128(const uint8_t*& p) {{
    uint32_t v = 0;
    uint32_t shift = 0;
    for (;;) {{
        uint8_t b = static_cast<uint8_t>(*p++ ^ kXorMask);
        v |= static_cast<uint32_t>(b & 0x7FU) << shift;
        if ((b & 0x80U) == 0U) break;
        shift += 7U;
    }}
    return v;
}}

inline size_t decode_name(const uint8_t* enc, uint8_t enc_len, char* dst, size_t dst_cap) {{
    if (dst_cap == 0U) return 0U;
    size_t pos = 0U;
    const size_t max_pos = dst_cap - 1U;
    for (uint8_t i = 0U; i < enc_len && pos < max_pos; ++i) {{
        const uint8_t b = static_cast<uint8_t>(enc[i] ^ kXorMask);
        if (b >= 0x80U) {{
            const uint8_t tid = static_cast<uint8_t>(b - 0x80U);
            if (tid < kTokenCount) {{
                const char* t = reinterpret_cast<const char*>(kTokPool + kTokOff[tid]);
                while (*t && pos < max_pos) {{
                    dst[pos++] = *t++;
                }}
            }}
        }} else {{
            dst[pos++] = static_cast<char>(b);
        }}
    }}
    dst[pos] = '\\0';
    return pos;
}}

struct Match {{
    uint64_t start_hz;
    uint64_t end_hz;
    uint8_t mod_id;
    uint8_t cat_id;
    uint8_t reg_id;
    uint8_t name_len;
    const uint8_t* name_ptr;
}};

// Find all records covering query_hz (start_hz <= query_hz <= end_hz).
// Stops early once start_hz > query_hz. Returns total matches (up to max_out stored).
inline size_t find_matches(uint64_t query_hz, Match* out, size_t max_out, size_t* total_found = nullptr) {{
    const uint32_t q_u = static_cast<uint32_t>(query_hz / kUnitHz);
    const uint8_t* p = kFreqDbStream;
    uint32_t cur_s = 0U;
    size_t stored = 0U;
    size_t total = 0U;

    for (uint16_t i = 0U; i < kRecordCount; ++i) {{
        const uint32_t delta_s = read_uleb128(p);
        const uint32_t span = read_uleb128(p);
        cur_s += delta_s;

        const uint8_t mod_id = static_cast<uint8_t>(*p++ ^ kXorMask);
        const uint8_t cat_id = static_cast<uint8_t>(*p++ ^ kXorMask);
        const uint8_t reg_id = static_cast<uint8_t>(*p++ ^ kXorMask);
        const uint8_t name_len = static_cast<uint8_t>(*p++ ^ kXorMask);
        const uint8_t* name_ptr = p;
        p += name_len;

        if (cur_s > q_u) {{
            break;
        }}
        const uint32_t cur_e = cur_s + span;
        if (q_u <= cur_e) {{
            ++total;
            if (stored < max_out) {{
                out[stored++] = {{
                    static_cast<uint64_t>(cur_s) * kUnitHz,
                    static_cast<uint64_t>(cur_e) * kUnitHz,
                    mod_id,
                    cat_id,
                    reg_id,
                    name_len,
                    name_ptr,
                }};
            }}
        }}
    }}

    if (total_found) *total_found = total;
    return stored;
}}

}}  // namespace freqdb
"""

    out_path.write_text(header, encoding="utf-8")
    print(f"Generated {out_path}")
    print(f"  Records      : {len(rows)}")
    print(f"  Stream bytes : {len(stream)} B")
    print(f"  Tables bytes : {total_bytes - len(stream)} B (mods={len(mods)}, cats={len(cats)}, regs={len(regs)}, tokens={len(tokens)})")
    print(f"  TOTAL DB     : {total_bytes} B (compressed from {csv_path.stat().st_size} B CSV -> {100.0*total_bytes/csv_path.stat().st_size:.1f}%)")
    print(f"  Reloc check  : PASSED (xor_mask=0x{xor_mask:02X}, 0 collisions in [0xADB10000, 0xADB30000))")


if __name__ == "__main__":
    main()
