#!/usr/bin/env python3
"""Romaji *input* table test (MoFEP test suite).

Parses romaji_table in the GAS source (default
../mofep.S, override with argv[1]) and pins down:

- the foreign-sound entries added in gas36, output tuned in
  gas37 (va/vi/vu/ve/vo -> katakana ヴ row; fa/fi/fe/fo, she,
  che, je -> hiragana), which were missing from the input
  table while the forced-romaji output side already produced
  those spellings;
- the e-row yoon entries added in gas38 (kye/sye/tye/nye/hye/
  mye/rye/gye/zye/dye/bye/pye -> きぇ/しぇ/ちぇ/にぇ/ひぇ/
  みぇ/りぇ/ぎぇ/じぇ/ぢぇ/びぇ/ぴぇ);
- the jya-row entries added in gas39 (jya/jyi/jyu/jye/jyo ->
  じゃ/じぃ/じゅ/じぇ/じょ);
- the i-row yoon entries added in gas40 (kyi/syi/tyi/nyi/hyi/
  myi/ryi/gyi/zyi/dyi/byi/pyi -> きぃ/しぃ/ちぃ/にぃ/ひぃ/
  みぃ/りぃ/ぎぃ/じぃ/ぢぃ/びぃ/ぴぃ);
- neighbouring pre-existing entries (shi/sha, chi/cha, ji/ja,
  hu/fu, ...) so the additions cannot shadow them;
- no duplicate keys, and no key that is a proper prefix of
  another key (lookup_romaji_table returns on exact match,
  so a prefix key would shadow the longer entry);
- lookup semantics simulated in table order: every proper
  prefix of every key is "in progress", every full key is an
  exact match;
- entry shape: key 1-3 bytes, zero padding to 4 bytes, then
  two SJIS words (second word 0 for single-kana output).

Run via `make test-romaji` (part of `make test`).
"""

import re
import sys

# key -> expected output (SJIS words, second 0 = single kana)
EXPECTED = {
    # gas36 foreign-sound additions, gas37 output tuning:
    # va row katakana (no hiragana vu), the rest hiragana
    "va": (0x8394, 0x8340),  # ヴァ
    "vi": (0x8394, 0x8342),  # ヴィ
    "vu": (0x8394, 0x0000),  # ヴ
    "ve": (0x8394, 0x8346),  # ヴェ
    "vo": (0x8394, 0x8348),  # ヴォ
    "fa": (0x82D3, 0x829F),  # ふぁ
    "fi": (0x82D3, 0x82A1),  # ふぃ
    "fe": (0x82D3, 0x82A5),  # ふぇ
    "fo": (0x82D3, 0x82A7),  # ふぉ
    "she": (0x82B5, 0x82A5),  # しぇ
    "che": (0x82BF, 0x82A5),  # ちぇ
    "je": (0x82B6, 0x82A5),  # じぇ
    # gas38 e-row yoon additions (hiragana)
    "kye": (0x82AB, 0x82A5),  # きぇ
    "sye": (0x82B5, 0x82A5),  # しぇ
    "tye": (0x82BF, 0x82A5),  # ちぇ
    "nye": (0x82C9, 0x82A5),  # にぇ
    "hye": (0x82D0, 0x82A5),  # ひぇ
    "mye": (0x82DD, 0x82A5),  # みぇ
    "rye": (0x82E8, 0x82A5),  # りぇ
    "gye": (0x82AC, 0x82A5),  # ぎぇ
    "zye": (0x82B6, 0x82A5),  # じぇ
    "dye": (0x82C0, 0x82A5),  # ぢぇ
    "bye": (0x82D1, 0x82A5),  # びぇ
    "pye": (0x82D2, 0x82A5),  # ぴぇ
    # gas39 jya-row additions (hiragana)
    "jya": (0x82B6, 0x82E1),  # じゃ
    "jyi": (0x82B6, 0x82A1),  # じぃ
    "jyu": (0x82B6, 0x82E3),  # じゅ
    "jye": (0x82B6, 0x82A5),  # じぇ
    "jyo": (0x82B6, 0x82E5),  # じょ
    # gas40 i-row yoon additions (hiragana)
    "kyi": (0x82AB, 0x82A1),  # きぃ
    "syi": (0x82B5, 0x82A1),  # しぃ
    "tyi": (0x82BF, 0x82A1),  # ちぃ
    "nyi": (0x82C9, 0x82A1),  # にぃ
    "hyi": (0x82D0, 0x82A1),  # ひぃ
    "myi": (0x82DD, 0x82A1),  # みぃ
    "ryi": (0x82E8, 0x82A1),  # りぃ
    "gyi": (0x82AC, 0x82A1),  # ぎぃ
    "zyi": (0x82B6, 0x82A1),  # じぃ
    "dyi": (0x82C0, 0x82A1),  # ぢぃ
    "byi": (0x82D1, 0x82A1),  # びぃ
    "pyi": (0x82D2, 0x82A1),  # ぴぃ
    # neighbours that must keep working (hiragana)
    "shi": (0x82B5, 0x0000),  # し
    "sha": (0x82B5, 0x82E1),  # しゃ
    "shu": (0x82B5, 0x82E3),  # しゅ
    "sho": (0x82B5, 0x82E5),  # しょ
    "chi": (0x82BF, 0x0000),  # ち
    "cha": (0x82BF, 0x82E1),  # ちゃ
    "chu": (0x82BF, 0x82E3),  # ちゅ
    "cho": (0x82BF, 0x82E5),  # ちょ
    "ji": (0x82B6, 0x0000),  # じ
    "ja": (0x82B6, 0x82E1),  # じゃ
    "ju": (0x82B6, 0x82E3),  # じゅ
    "jo": (0x82B6, 0x82E5),  # じょ
    "hu": (0x82D3, 0x0000),  # ふ
    "fu": (0x82D3, 0x0000),  # ふ
    "nn": (0x82F1, 0x0000),  # ん
    "n'": (0x82F1, 0x0000),  # ん
}

# Pinned so accidental deletions/additions are noticed;
# update deliberately when the table grows.
EXPECTED_COUNT = 186


def parse_table(path):
    """Return list of (key, word1, word2) in table order."""
    lines = open(path, encoding="utf-8").read().splitlines()
    start = None
    for i, line in enumerate(lines):
        if line.strip() == "romaji_table:":
            start = i + 1
            break
    if start is None:
        raise SystemExit(f"FAIL: romaji_table: not found in {path}")

    entries = []
    pending_key = None
    for line in lines[start:]:
        stripped = line.strip()
        if re.match(r"\.long\s+0,0\b", stripped):
            if pending_key is not None:
                raise SystemExit(f"FAIL: key {pending_key!r} has no .word")
            return entries
        m = re.match(r'\.ascii\s+"([^"]+)"$', stripped)
        if m:
            if pending_key is not None:
                raise SystemExit(f"FAIL: key {pending_key!r} has no .word")
            pending_key = m.group(1)
            continue
        m = re.match(r"\.byte\s+'(.)',0,0,0$", stripped)
        if m:
            if pending_key is not None:
                raise SystemExit(f"FAIL: key {pending_key!r} has no .word")
            pending_key = m.group(1)
            continue
        if re.match(r"\.byte\s+0x6e,0x27,0,0$", stripped):
            if pending_key is not None:
                raise SystemExit(f"FAIL: key {pending_key!r} has no .word")
            pending_key = "n'"
            continue
        m = re.match(r"\.byte\s+0(,0)?$", stripped)
        if m:
            # zero padding after a 2- or 3-byte .ascii key
            if pending_key is None:
                raise SystemExit("FAIL: padding .byte without a key")
            pad = 2 if m.group(1) else 1
            if len(pending_key) + pad != 4:
                raise SystemExit(
                    f"FAIL: key {pending_key!r} + {pad} pad bytes != 4")
            continue
        m = re.match(
            r"\.word\s+0x([0-9A-Fa-f]{4}),0x([0-9A-Fa-f]{4})\b", stripped)
        if m:
            if pending_key is None:
                raise SystemExit("FAIL: .word without a preceding key")
            entries.append(
                (pending_key, int(m.group(1), 16), int(m.group(2), 16)))
            pending_key = None
            continue
        if stripped == "" or stripped.startswith("/*"):
            continue
        raise SystemExit(f"FAIL: unparsed line in romaji_table: {line!r}")
    raise SystemExit("FAIL: romaji_table terminator (.long 0,0) not found")


def lookup(entries, text):
    """Simulate lookup_romaji_table: 1=exact, 0=in progress, -1=no match.

    Table order matters: the first exact match returns at once;
    a longer key sharing the input as prefix only sets the
    in-progress flag.
    """
    in_progress = False
    for key, _w1, _w2 in entries:
        if key == text:
            return 1
        if key.startswith(text):
            in_progress = True
    return 0 if in_progress else -1


def sjis_ok(word):
    hi, lo = word >> 8, word & 0xFF
    return (0x81 <= hi <= 0x9F or 0xE0 <= hi <= 0xFC) and \
        (0x40 <= lo <= 0x7E or 0x80 <= lo <= 0xFC)


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "../mofep.S"
    entries = parse_table(path)
    failures = []

    def check(cond, msg):
        if not cond:
            failures.append(msg)

    check(len(entries) == EXPECTED_COUNT,
          f"entry count {len(entries)} != {EXPECTED_COUNT}")

    keys = [k for k, _w1, _w2 in entries]
    check(len(set(keys)) == len(keys),
          f"duplicate keys: "
          f"{sorted(k for k in set(keys) if keys.count(k) > 1)}")

    table = dict((k, (w1, w2)) for k, w1, w2 in entries)
    for key, want in EXPECTED.items():
        got = table.get(key)
        check(got == want, f"{key!r}: got {got}, want {want}")

    for key, w1, w2 in entries:
        check(1 <= len(key) <= 3, f"{key!r}: bad key length")
        check(key == key.lower(), f"{key!r}: key not lowercase")
        check(sjis_ok(w1), f"{key!r}: word1 0x{w1:04X} not SJIS")
        check(w2 == 0 or sjis_ok(w2),
              f"{key!r}: word2 0x{w2:04X} not SJIS/0")
        # output must decode as SJIS text
        raw = w1.to_bytes(2, "big") + \
            (w2.to_bytes(2, "big") if w2 else b"")
        try:
            raw.decode("shift_jis")
        except UnicodeDecodeError:
            failures.append(f"{key!r}: output {raw.hex()} not decodable")

    # No key may be a proper prefix of another (exact-match
    # return would shadow the longer entry), and lookup
    # simulation must agree for every key and proper prefix.
    for key in keys:
        for other in keys:
            if other != key and other.startswith(key):
                failures.append(
                    f"{key!r} is a proper prefix of {other!r}")
        check(lookup(entries, key) == 1,
              f"lookup({key!r}) != exact")
        for i in range(1, len(key)):
            prefix = key[:i]
            check(lookup(entries, prefix) == 0,
                  f"lookup({prefix!r}) != in-progress")

    # Spot-check the gas36/37/38/39/40 typing paths end to end.
    for text, want in [("v", 0), ("va", 1), ("vu", 1),
                       ("f", 0), ("fa", 1), ("fu", 1),
                       ("sh", 0), ("she", 1), ("shi", 1),
                       ("ch", 0), ("che", 1), ("chi", 1),
                       ("j", 0), ("je", 1), ("ji", 1),
                       ("jy", 0), ("jya", 1), ("jyi", 1),
                       ("jyu", 1), ("jye", 1), ("jyo", 1),
                       ("ja", 1), ("ju", 1), ("jo", 1),
                       ("ky", 0), ("kyi", 1), ("kye", 1), ("kyo", 1),
                       ("sy", 0), ("syi", 1), ("sye", 1),
                       ("ty", 0), ("tyi", 1), ("tye", 1),
                       ("ny", 0), ("nyi", 1), ("nye", 1), ("nyo", 1),
                       ("hy", 0), ("hyi", 1), ("hye", 1),
                       ("my", 0), ("myi", 1), ("mye", 1),
                       ("ry", 0), ("ryi", 1), ("rye", 1),
                       ("gy", 0), ("gyi", 1), ("gye", 1),
                       ("zy", 0), ("zyi", 1), ("zye", 1),
                       ("dy", 0), ("dyi", 1), ("dye", 1),
                       ("by", 0), ("byi", 1), ("bye", 1),
                       ("py", 0), ("pyi", 1), ("pye", 1), ("pyo", 1)]:
        check(lookup(entries, text) == want,
              f"lookup({text!r}) != {want}")

    if failures:
        for msg in failures:
            print(f"FAIL: {msg}")
        print(f"test_romaji_table: {len(failures)} failure(s) -> FAIL")
        return 1
    print(f"test_romaji_table: {len(entries)} entries, "
          f"{len(EXPECTED)} pinned mappings, no duplicates -> PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
