#!/usr/bin/env python3
"""test_startup_display.py - pin the MoFEP startup display policy.

The startup loaders run only inside cmd_init on Human68k (DOS /
IOCS calls), so they cannot be exercised by the host suite.
This checks the source-level contract instead
(docs/release_plan.md section 3):

  normal : blank line + one-line English banner +
           " DIC load *** DONE" (DONE only on successful
           load), no option paths, no KEYBIND/ANTHY details
  /V     : banner + option paths, " DONE DIC=<size> bytes",
           KEYBIND counts, ANTHY test line (former display)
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
header = read("mofep.h")

# Banner: one leading blank line, then the exact one-line
# English form; version in sync with header.
contains(
    gas,
    '"\\r\\nJapanese Front-End Processor MoFEP for X68000 version 0.2.1\\r\\n"',
    "banner with leading newline",
)
contains(header, '#define MOFEP_VERSION "0.2.1"', "version")
not_contains(gas, "MYFEP_ANTHY", "old debug banner")

# /V parsing sets the shared flag; option paths print only under /V.
contains(gas, "mofep_verbose:", "verbose storage")
contains(gas, "move.l\t#1,mofep_verbose.l", "/V sets flag")
check(
    re.search(r"tst\.l\tmofep_verbose\.l\s*\n\s*jeq\tL_psm_done", gas)
    is not None,
    "option paths gated by /V",
)
for opt in ('" /D="', '" /U="', '" /L="', '" /E="', '" /V\\r\\n"'):
    contains(gas, opt, f"verbose option string {opt}")

# Dictionary: stars always; " DONE" appended after the stars
# only on the success path (before the /V size), never on the
# failure path; size only under /V, failure always shown.
contains(dic, 'iocs_print(" DIC load ");', "dic stars prefix")
contains(dic, 'iocs_print("*");', "dic stars")
contains(dic, 'p = append_str(p, " DONE");', "dic DONE on success")
check(
    dic.index('p = append_str(p, " DONE");')
    < dic.index('p = append_str(p, " DIC=");'),
    "dic DONE before /V size",
)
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

# libanthy: test conversion/line only under /V; failures shown;
# no-dictionary skipped line is /V-only (load failure already shown).
contains(anthy, "const char *c_anthy_init(const char *user_path,", "anthy init entry")
not_contains(anthy, "c_anthy_test", "old anthy test entry")
contains(anthy, "if (!mofep_verbose) {", "anthy test gated by /V")
contains(anthy, '" ANTHY test: "', "anthy verbose test line")
contains(anthy, '" ANTHY: anthy_init failed"', "anthy init failure shown")
contains(
    anthy,
    '" ANTHY: create_context failed\\r\\n"',
    "anthy context failure shown",
)
check(
    anthy.index("anthy_ready = 1;") < anthy.index("if (!mofep_verbose)"),
    "anthy_ready set before verbose test gate",
)

print(
    f"test_startup_display: {checks} checks, "
    f"{len(failures)} failures -> {'FAIL' if failures else 'PASS'}"
)
sys.exit(1 if failures else 0)
