#!/usr/bin/env python3
"""test_startup_display.py - pin the MoFEP startup display policy.

The startup loaders run only inside cmd_init on Human68k (DOS /
IOCS calls), so they cannot be exercised by the host suite.
This checks the source-level contract instead
(docs/release_plan.md section 3):

  normal : blank line + one-line English banner (MoFEP/A or
           MoFEP/C) + dictionary line (" DIC load *** DONE"
           Anthy / " DIC open DONE (page cache)" Canna; DONE
           only on success), no option paths or role lines
  /V     : banner + Engine/Dictionary/Keybind/User dictionary/
           Learning/Test/Arena role lines (proposal v3)
  always : dictionary-load failure (never with DONE),
           KEYBIND open error and invalid-line count,
           libanthy init failure

Run from tests/:  python3 test_startup_display.py [mofep-dir]
"""

import re
import sys
from pathlib import Path

ROOT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent.parent

checks = 0
failures = []


def read(name):
    return (ROOT / name).read_text(encoding="utf-8", errors="replace")


def check(cond, label):
    global checks
    checks += 1
    if not cond:
        failures.append(label)
        print(f"FAIL {label}")


def contains(text, needle, label):
    check(needle in text, f"{label}: missing {needle!r}")


def not_contains(text, needle, label):
    check(needle not in text, f"{label}: unexpected {needle!r}")


gas = read("mofep.S")
dic = read("mofep_dic.c")
keybind = read("mofep_keybind.c")
anthy = read("mofep_anthy.c")
rk = read("mofep_rk.c")
dic_rk = read("mofep_dic_rk.c")
header = read("mofep.h")

# Banner: one leading blank line, then the exact one-line
# English form; version in sync with header.
contains(
    gas,
    '"\\r\\nJapanese Front-End Processor MoFEP/A for X68000 version 0.5\\r\\n"',
    "anthy banner with leading newline",
)
contains(
    gas,
    '"\\r\\nJapanese Front-End Processor MoFEP/C for X68000 version 0.5\\r\\n"',
    "canna banner with leading newline",
)
contains(
    gas,
    '"\\r\\nJapanese Front-End Processor MoFEP/S for X68000 version 0.5\\r\\n"',
    "sj3 banner with leading newline",
)
contains(
    gas,
    '"\\r\\nJapanese Front-End Processor MoFEP/M for X68000 version 0.5\\r\\n"',
    "mzcjr banner with leading newline",
)
contains(header, '#define MOFEP_VERSION "0.5"', "version")
not_contains(gas, "MYFEP_ANTHY", "old debug banner")

# /V parsing sets the shared flag; role lines print only under
# /V (from the C startup stages, not as raw option paths).
contains(gas, "mofep_verbose:", "verbose storage")
contains(gas, "move.l\t#1,mofep_verbose.l", "/V sets flag")
for opt in ('" /D="', '" /U="', '" /L="', '" /E="'):
    not_contains(gas, opt, f"raw option string {opt} retired")

# Dictionary: stars always; " DONE" appended after the stars
# only on the success path (before the /V size), never on the
# failure path; size only under /V, failure always shown.
contains(dic, 'iocs_print(" DIC load ");', "dic stars prefix")
contains(dic, 'iocs_print("*");', "dic stars")
contains(dic, 'p = append_str(p, " DONE");', "dic DONE on success")
check(
    dic.index('p = append_str(p, " DONE");')
    < dic.index("append_long_comma(p, size)"),
    "dic DONE before /V size",
)
contains(dic, '" Engine: Anthy (libanthy)\\r\\n"', "anthy Engine line")
contains(dic, '" Dictionary: none"', "anthy Dictionary none line")
check(
    dic.index("if (done != size)") < dic.index('p = append_str(p, " DONE");'),
    "dic DONE only after full read",
)
dic_fail_body = dic[dic.index("static const char *dic_fail"):]
dic_fail_body = dic_fail_body[: dic_fail_body.index("\n}\n")]
not_contains(dic_fail_body, "DONE", "dic failure has no DONE")
contains(dic, "if (mofep_verbose) {", "dic size gated by /V")
contains(dic, '" DIC load failed: "', "dic failure always shown")

# Keybind: clean load silent unless /V; open error / invalid shown.
contains(keybind, "if (mofep_verbose)", "keybind default gated by /V")
contains(
    keybind,
    "if (mofep_verbose || invalid > 0)",
    "keybind counts gated by /V or invalid",
)
contains(keybind, '" KEYBIND: open error ("', "keybind open error shown")
contains(keybind, '" Keybind: built-in default\\r\\n"', "keybind default line")
contains(keybind, '" Keybind: "', "keybind role line")

# libanthy: test conversion/line only under /V; failures shown;
# no-dictionary skipped line is /V-only (load failure already shown).
contains(anthy, "const char *c_engine_init(const char *user_path,", "anthy init entry")
not_contains(anthy, "c_anthy_test", "old anthy test entry")
contains(anthy, "if (!mofep_verbose) {", "anthy test gated by /V")
contains(anthy, '" Test: "', "verbose test line")
contains(anthy, '" Arena: size="', "arena line")
contains(anthy, '" Learning: memory only (not saved)\\r\\n"',
         "anthy learning-unspecified line")
contains(anthy, '" ANTHY: anthy_init failed"', "anthy init failure shown")
contains(
    anthy,
    '" ANTHY: create_context failed\\r\\n"',
    "anthy context failure shown",
)
check(
    anthy.index("engine_ready = 1;") < anthy.index("if (!mofep_verbose)"),
    "engine_ready set before verbose test gate",
)

# libRK/Canna: page-cache DIC line, lazy user/learning lines,
# learning-unspecified means disabled, Test/Arena role lines.
contains(dic_rk, '" Engine: Canna (libRK)\\r\\n"', "canna Engine line")
contains(dic_rk, '" DIC open DONE (page cache)\\r\\n"', "canna DIC line")
contains(rk, '" (lazy open, not created if missing)\\r\\n"',
         "canna lazy not-created line")
contains(rk, '" Learning: none (learning disabled)\\r\\n"',
         "canna learning-unspecified line")
contains(rk, '" Test: "', "canna verbose test line")
contains(rk, '" Arena: size="', "canna arena line")

print(
    f"test_startup_display: {checks} checks, "
    f"{len(failures)} failures -> {'FAIL' if failures else 'PASS'}"
)
sys.exit(1 if failures else 0)
