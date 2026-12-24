# MoFEP host tests

Permanent host-side test suite for MoFEP (formerly myfep),
established 2026-12-22 as the safety net for the release
restructuring (see `../docs/release_plan.md` section 5).  The target
code is the single-source mofep.* set (from gas41); these tests run on the build host
(x86-64 Linux, gcc), not on the X68000.

## Run

```sh
cd mofep/tests   # project root's tests/ directory
make test
```

Individual suites: `make test-keybind`, `make test-forced`,
`make test-romaji`, `make test-startup`, `make test-anthy`.
`make clean` removes `build/`.

Paths default to the three-project layout (`../../libanthy-x68k`
for libanthy sources, relative to `tests/`; the SJIS bridge is
`../anthy_bridge.c/.h`, part of MoFEP本体).  When libanthy is a
git submodule of the MoFEP project, pass `ANTHY_DIR=../libanthy`.
The dictionary belongs to the separate dictionary project, so
point `DIC` at the dictionary file when it is not under
`ANTHY_DIR`:

```sh
make test ANTHY_DIR=/path/to/libanthy DIC=/path/to/anthy.dic
```

## Suites

| Suite | Target code | What it pins down |
|---|---|---|
| `test_keybind.c` | `../mofep_keybind.c` (`KB_HOST_TEST`) | definition-file parser and key matching: defaults in all 3 states, slot replacement, `NULL`, tail-letter rule, invalid lines, Ctrl+letter / Ctrl+backslash toggle, Shift+Space converting-only, ESC + Ctrl+G cancel, scan-less bytes (input-state ESC pass-through priority), TOGGLE_FEP restrictions, and the shipped `mofep_default.env` (22 applied / 0 invalid) and `mofep_xfless.env` (23 / 0) |
| `test_forced.c` | `../mofep_conv.c` actions 14/15/16/22 (`CONV_HOST_TEST` only empties `putmes()`) | romaji conversion (yoon, sokuon incl. TCHI, choonpu, n+vowel apostrophe, small vowels), forced hiragana/katakana/halfkana both directions, sequential romaji -> halfwidth, romaji undo (toggle / restore / after halfwidth / not after user edit). libanthy entry points are stubbed and must not be called |
| `test_romaji_table.py` | `romaji_table` in `../mofep.S` | romaji *input* table parsed from the GAS source: gas36 foreign-sound entries with gas37 output tuning (va/vi/vu/ve/vo -> katakana, fa/fi/fe/fo, she, che, je -> hiragana), gas38 e-row yoon entries (kye/sye/tye/nye/hye/mye/rye/gye/zye/dye/bye/pye), gas39 jya-row entries (jya/jyi/jyu/jye/jyo), gas40 i-row yoon entries (kyi/syi/tyi/nyi/hyi/myi/ryi/gyi/zyi/dyi/byi/pyi) and neighbours (shi/sha, chi/cha, ji/ja, hu/fu) pinned, 186 entries, no duplicate keys, no key a proper prefix of another, lookup semantics simulated (proper prefix = in progress, full key = exact) |
| `test_startup_display.py` | `../mofep.S`, `../mofep_dic.c`, `../mofep_keybind.c`, `../mofep_anthy.c`, `../mofep.h` | startup display policy (source-level, since the loaders only run in `cmd_init` on Human68k): normal startup is a blank line, the one-line English banner (`Japanese Front-End Processor MoFEP for X68000 version 0.1.1`, in sync with `MOFEP_VERSION`) plus the ` DIC load *** DONE` line (` DONE` only on successful load, never on failure); `/V` adds the option paths, `DIC=<size>` after ` DONE`, KEYBIND counts and the ANTHY test line; dictionary-load failure, KEYBIND open error / invalid count and libanthy init failure are always shown |
| `test_anthy_dump.c` | libanthy (`anthy-src`, host build) + SJIS bridge + `anthy-1.5m.dic` | full segment/candidate dump for 10 sentences (23 segments, 97 candidates), SJIS hex, compared against `expected_anthy_dump.txt`. Guards the "conversion results unchanged" property of the libanthy speed patches |

## Former known bugs (fixed in gas35)

Found 2026-12-22 while establishing this suite, fixed the
same day in gas35 (`myfep_conv35.c`); the 5 cases are now
ordinary checks in `test_forced`:

1. Halfwidth choonpu `0xb0` was not decoded back to
   fullwidth (halfkana -> hiragana/katakana, romaji of
   halfwidth input).  It now decodes to ku1/ten28.
2. Halfwidth vu (`b3 de`) was not combined back to vu
   `83 94` (the dakuten check tested ten == 5, small u,
   where u is ten 6).

Also fixed in gas41 (2026-12-22): forced hiragana turned
vu (ten 84) into the undefined code `82 f2` (blank); it
now stays katakana, like small ka/ke (ten 85/86), since
JIS X 0208 has no hiragana vu.  Pinned by the vu /
violet / halfkana-vu cases in `test_forced`.

## Updating the anthy expected dump

Only when a conversion-result change is intended and reviewed:

```sh
make update-expected
# then review the diff of expected_anthy_dump.txt before keeping it
```

## Notes for the restructuring

- Single-source rename done 2026-12-22: targets are
  `../mofep_keybind.c`, `../mofep_conv.c`, `../mofep.S`.
- The SJIS bridge moved into MoFEP本体 (`../anthy_bridge.c/.h`);
  libanthy is reached only via `ANTHY_DIR` (public header +
  sources for the host dump test) and the dictionary via `DIC`,
  so the three-way repository split only changes those paths
  (done: defaults now point at the sibling `libanthy-x68k`
  checkout, with `ANTHY_DIR=libanthy` for a submodule layout).
- The anthy dump test isolates itself from the real HOME /
  `anthy-conf` (libanthy reads HOME via `getpwuid()`, so the
  test overrides `HOME`/`CONFFILE`/`ANTHYDIR`/`ZIPDICT` to a
  temporary directory) and never commits, so no learning
  records are written.
