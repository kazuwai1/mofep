/* test_keybind.c - host test for the MoFEP/myfep keybind
 * parser and matcher (release_plan.md section 5).
 *
 * The unit under test is included directly with KB_HOST_TEST
 * defined, which drops the Human68k DOS file-loading part:
 *   ../mofep_keybind.c   (single-source, from gas41)
 * When the source is renamed by the single-source refactor,
 * update the #include below; nothing else should need to
 * change unless function ids / scan codes move.
 *
 * Build & run (from this tests/ directory):
 *   gcc -Wall -Wextra -o test_keybind test_keybind.c
 *   ./test_keybind
 * The two sample definition files are then read from
 * ../mofep_default.env and ../mofep_xfless.env.  Explicit
 * paths may be given instead (e.g. from the myfep/ dir):
 *   ./tests/test_keybind mofep_default.env mofep_xfless.env
 * Exit status is 0 iff every check passes.
 *
 * kb_slots is a mutable global that the parser rewrites in
 * place, so the built-in defaults are snapshotted at start-up
 * and restored before every test group.
 *
 * Conventions of c_kb_match(key, sftsns, state):
 *   key    = scan << 8 | ascii   (scan 0 = scan-less byte)
 *   sftsns = bit0 Shift, bit1 Ctrl (both set = never matches)
 *   state  = 0 input, 1 converting, 2 candidate list
 *   return = function id, -1 no definition matches,
 *            -2 matches but not valid in this state
 * All bytes below are ASCII / hex escapes only.
 */

#include <stdio.h>
#include <string.h>

#define KB_HOST_TEST 1
#include "../mofep_keybind.c"

/* Function ids (shared with the GAS dispatch). */
enum {
	F_TOGGLE = 0, F_CONVERT = 1, F_NEXT = 2, F_PREV = 3,
	F_PREV_SEG = 4, F_NEXT_SEG = 5, F_SHRINK = 6,
	F_EXTEND = 7, F_COMMIT = 8, F_COMMIT_FIRST = 9,
	F_FORCE_HIRA = 10, F_FORCE_KATA = 11,
	F_FORCE_HALF = 12, F_FORCE_ROMAJI = 13,
	F_LIST_PREV = 14, F_LIST_NEXT = 15,
	F_LIST_PREV_PAGE = 16, F_LIST_NEXT_PAGE = 17,
	F_CANCEL = 18
};

enum { ST_INPUT = 0, ST_CONV = 1, ST_LIST = 2 };
enum { SFT_NONE = 0, SFT_SHIFT = 1, SFT_CTRL = 2, SFT_BOTH = 3 };

#define KEY(scan, ascii) (((scan) << 8) | (ascii))

static int checks;
static int failures;
static struct kb_slot default_slots[KB_NFUNC][KB_NSLOT];

#define CHECK_EQ(got, want, label) do { \
	long got_ = (long)(got); \
	long want_ = (long)(want); \
	checks++; \
	if (got_ != want_) { \
		failures++; \
		printf("FAIL %s:%d: %s: got %ld want %ld\n", \
		       __FILE__, __LINE__, (label), got_, want_); \
	} \
} while (0)

#define MATCH_EQ(scan, ascii, sft, state, want, label) \
	CHECK_EQ(c_kb_match(KEY(scan, ascii), (sft), (state)), \
		 (want), (label))

static void restore_defaults(void)
{
	memcpy(kb_slots, default_slots, sizeof kb_slots);
}

/* Parse text and check the applied / invalid counts. */
static void parse_expect(const char *text, int want_applied,
			 int want_invalid, const char *label)
{
	int invalid = -999;
	int applied = kb_parse_text(text, (int)strlen(text), &invalid);
	char buf[128];

	snprintf(buf, sizeof buf, "%s: applied", label);
	CHECK_EQ(applied, want_applied, buf);
	snprintf(buf, sizeof buf, "%s: invalid", label);
	CHECK_EQ(invalid, want_invalid, buf);
}

/* ---------------------------------------------------------------- */
/* Built-in defaults (no definition file loaded).                   */
/* ---------------------------------------------------------------- */
static void test_defaults(void)
{
	restore_defaults();

	/* Toggle: Ctrl+XF1 in every state; plain XF1 is not it. */
	MATCH_EQ(0x55, 0, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "default Ctrl+XF1 toggle (input)");
	MATCH_EQ(0x55, 0, SFT_CTRL, ST_CONV, F_TOGGLE,
		 "default Ctrl+XF1 toggle (converting)");
	MATCH_EQ(0x55, 0, SFT_CTRL, ST_LIST, F_TOGGLE,
		 "default Ctrl+XF1 toggle (list)");
	MATCH_EQ(0x55, 0, SFT_NONE, ST_INPUT, -2,
		 "default XF1 input: prev-segment invalid here");
	MATCH_EQ(0x55, 0, SFT_NONE, ST_CONV, F_PREV_SEG,
		 "default XF1 converting: prev segment");
	MATCH_EQ(0x55, 0, SFT_SHIFT, ST_CONV, F_SHRINK,
		 "default Shift+XF1: shrink segment");
	MATCH_EQ(0x56, 0, SFT_NONE, ST_CONV, F_NEXT_SEG,
		 "default XF2 converting: next segment");
	MATCH_EQ(0x56, 0, SFT_SHIFT, ST_CONV, F_EXTEND,
		 "default Shift+XF2: extend segment");
	MATCH_EQ(0x56, 0, SFT_NONE, ST_INPUT, -2,
		 "default XF2 input: next-segment invalid here");

	/* Convert / next / prev share XF3 and SPACE by state. */
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "default XF3 input: convert");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_CONV, F_NEXT,
		 "default XF3 converting: next candidate");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_LIST, F_NEXT,
		 "default XF3 list: next candidate");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "default SPACE input: convert");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_CONV, F_NEXT,
		 "default SPACE converting: next candidate");
	MATCH_EQ(0x57, 0, SFT_SHIFT, ST_CONV, F_PREV,
		 "default Shift+XF3: prev candidate");
	MATCH_EQ(0x57, 0, SFT_SHIFT, ST_INPUT, -2,
		 "default Shift+XF3 input: invalid here");

	/* Shift+Space is previous-candidate only: converting and
	 * list match, input must be -2 (discard), never convert. */
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_INPUT, -2,
		 "default Shift+SPACE input: -2 discard");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_CONV, F_PREV,
		 "default Shift+SPACE converting: prev candidate");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_LIST, F_PREV,
		 "default Shift+SPACE list: prev candidate");

	/* Commit / forced conversion. */
	MATCH_EQ(0x59, 0, SFT_NONE, ST_INPUT, F_COMMIT,
		 "default XF5 input: commit");
	MATCH_EQ(0x59, 0, SFT_NONE, ST_CONV, F_COMMIT,
		 "default XF5 converting: commit");
	MATCH_EQ(0x59, 0, SFT_SHIFT, ST_INPUT, -2,
		 "default Shift+XF5 input: commit-first invalid");
	MATCH_EQ(0x59, 0, SFT_SHIFT, ST_CONV, F_COMMIT_FIRST,
		 "default Shift+XF5 converting: commit first");
	MATCH_EQ(0x56, 0, SFT_CTRL, ST_INPUT, F_FORCE_HIRA,
		 "default Ctrl+XF2: force hiragana");
	MATCH_EQ(0x57, 0, SFT_CTRL, ST_INPUT, F_FORCE_KATA,
		 "default Ctrl+XF3: force katakana");
	MATCH_EQ(0x58, 0, SFT_CTRL, ST_CONV, F_FORCE_HALF,
		 "default Ctrl+XF4: force halfwidth");
	MATCH_EQ(0x59, 0, SFT_CTRL, ST_INPUT, F_FORCE_ROMAJI,
		 "default Ctrl+XF5: force romaji");

	/* Candidate-list cursor keys: list state only. */
	MATCH_EQ(0x3b, 0x1d, SFT_NONE, ST_LIST, F_LIST_PREV,
		 "default LEFT list: list prev");
	MATCH_EQ(0x3d, 0x1c, SFT_NONE, ST_LIST, F_LIST_NEXT,
		 "default RIGHT list: list next");
	MATCH_EQ(0x3c, 0x1e, SFT_NONE, ST_LIST, F_LIST_PREV_PAGE,
		 "default UP list: list prev page");
	MATCH_EQ(0x3e, 0x1f, SFT_NONE, ST_LIST, F_LIST_NEXT_PAGE,
		 "default DOWN list: list next page");
	MATCH_EQ(0x3b, 0x1d, SFT_NONE, ST_INPUT, -2,
		 "default LEFT input: list op invalid here");
	MATCH_EQ(0x3d, 0x1c, SFT_NONE, ST_CONV, -2,
		 "default RIGHT converting: list op invalid here");

	/* Cancel: real ESC key (scan $01) in every state. */
	MATCH_EQ(0x01, 0x1b, SFT_NONE, ST_INPUT, F_CANCEL,
		 "default ESC input: cancel (dispatch passes thru)");
	MATCH_EQ(0x01, 0x1b, SFT_NONE, ST_CONV, F_CANCEL,
		 "default ESC converting: cancel");
	MATCH_EQ(0x01, 0x1b, SFT_NONE, ST_LIST, F_CANCEL,
		 "default ESC list: cancel");
	/* Ctrl+G is not bound by default. */
	MATCH_EQ(0x22, 0x07, SFT_CTRL, ST_CONV, -1,
		 "default Ctrl+G unbound");

	/* Unbound keys and exact-modifier rules. */
	MATCH_EQ(0x1e, 'a', SFT_NONE, ST_INPUT, -1,
		 "default plain A unbound");
	MATCH_EQ(0x63, 0, SFT_NONE, ST_INPUT, -1,
		 "default F1 unbound");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, -1,
		 "default OPT2 has no default assignment");
	MATCH_EQ(0x35, 0x20, SFT_CTRL, ST_INPUT, -1,
		 "default Ctrl+SPACE unbound (exact modifier)");
	MATCH_EQ(0x55, 0, SFT_BOTH, ST_INPUT, -1,
		 "Shift+Ctrl+XF1 never matches");
	MATCH_EQ(0x57, 0, SFT_BOTH, ST_CONV, -1,
		 "Shift+Ctrl+XF3 never matches");

	/* Real key events match by scan+modifier; ascii ignored. */
	MATCH_EQ(0x57, 0xff, SFT_NONE, ST_INPUT, F_CONVERT,
		 "XF3 with stray ascii still converts");
	MATCH_EQ(0x35, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "SPACE scan with ascii 0 still converts");

	/* Out-of-range state is treated as input. */
	MATCH_EQ(0x57, 0, SFT_NONE, 99, F_CONVERT,
		 "state 99 treated as input");
	MATCH_EQ(0x57, 0, SFT_NONE, -1, F_CONVERT,
		 "state -1 treated as input");
}

/* ---------------------------------------------------------------- */
/* Scan-less pending bytes (drain recovery, scan == 0).             */
/* ---------------------------------------------------------------- */
static void test_scanless_defaults(void)
{
	restore_defaults();

	/* Scan-less ESC: definition-expansion head (e.g. ED.X
	 * DEL=ESC $18) must pass through in input state (-1, not
	 * cancel and not -2); while converting it still cancels. */
	MATCH_EQ(0, 0x1b, SFT_NONE, ST_INPUT, -1,
		 "scan-less ESC input: pass-through wins");
	MATCH_EQ(0, 0x1b, SFT_NONE, ST_CONV, F_CANCEL,
		 "scan-less ESC converting: cancel");
	MATCH_EQ(0, 0x1b, SFT_NONE, ST_LIST, F_CANCEL,
		 "scan-less ESC list: cancel");

	/* Scan-less SPACE byte matches the plain SPACE slots
	 * (modifier state at press time is lost). */
	MATCH_EQ(0, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "scan-less SPACE input: convert");
	MATCH_EQ(0, 0x20, SFT_NONE, ST_CONV, F_NEXT,
		 "scan-less SPACE converting: next candidate");

	/* Scan-less cursor bytes $1C-$1F match cursor slots. */
	MATCH_EQ(0, 0x1d, SFT_NONE, ST_LIST, F_LIST_PREV,
		 "scan-less $1D list: list prev");
	MATCH_EQ(0, 0x1c, SFT_NONE, ST_LIST, F_LIST_NEXT,
		 "scan-less $1C list: list next");
	MATCH_EQ(0, 0x1e, SFT_NONE, ST_LIST, F_LIST_PREV_PAGE,
		 "scan-less $1E list: list prev page");
	MATCH_EQ(0, 0x1f, SFT_NONE, ST_LIST, F_LIST_NEXT_PAGE,
		 "scan-less $1F list: list next page");
	MATCH_EQ(0, 0x1d, SFT_NONE, ST_INPUT, -2,
		 "scan-less $1D input: list op invalid here");

	/* Other scan-less bytes match nothing by default:
	 * Ctrl+G byte, ENTER byte (would need CTRL+M), NUL,
	 * a plain letter byte, DEL byte. */
	MATCH_EQ(0, 0x07, SFT_NONE, ST_CONV, -1,
		 "scan-less Ctrl+G byte unbound by default");
	MATCH_EQ(0, 0x0d, SFT_NONE, ST_CONV, -1,
		 "scan-less ENTER byte unbound by default");
	MATCH_EQ(0, 0x00, SFT_NONE, ST_INPUT, -1,
		 "scan-less NUL byte unbound");
	MATCH_EQ(0, 'a', SFT_NONE, ST_INPUT, -1,
		 "scan-less letter byte unbound");
	MATCH_EQ(0, 0x7f, SFT_NONE, ST_CONV, -1,
		 "scan-less DEL byte unbound by default");
}

/* ---------------------------------------------------------------- */
/* Slot-wise replacement, NULL, repeated lines, third slot.         */
/* ---------------------------------------------------------------- */
static void test_slot_replacement(void)
{
	/* Replacing CONVERT slot1 leaves slot2 (SPACE) and the
	 * NEXT_CANDIDATE XF3 slot untouched. */
	restore_defaults();
	parse_expect("CONVERT1 = OPT2\n", 1, 0, "CONVERT1=OPT2");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "OPT2 now converts");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "SPACE slot2 kept after slot1 replacement");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, -2,
		 "XF3 input: only NEXT slot left, invalid here");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_CONV, F_NEXT,
		 "XF3 converting: next candidate slot kept");

	/* NULL clears exactly one slot: Shift+Space stops being
	 * prev-candidate (and stops being -2 in input), while
	 * Shift+XF3 in slot1 keeps working. */
	restore_defaults();
	parse_expect("PREV_CANDIDATE2 = NULL\n", 1, 0,
		     "PREV_CANDIDATE2=NULL");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_CONV, -1,
		 "Shift+SPACE converting after NULL: unbound");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_INPUT, -1,
		 "Shift+SPACE input after NULL: -1, not -2");
	MATCH_EQ(0x57, 0, SFT_SHIFT, ST_CONV, F_PREV,
		 "Shift+XF3 slot1 kept after slot2 NULL");

	/* NULL on the toggle slot removes the toggle entirely. */
	restore_defaults();
	parse_expect("TOGGLE_FEP1 = NULL\n", 1, 0, "TOGGLE_FEP1=NULL");
	MATCH_EQ(0x55, 0, SFT_CTRL, ST_INPUT, -1,
		 "Ctrl+XF1 after toggle NULL: unbound");

	/* NULL is case-insensitive, as are function/key/modifier
	 * names; whitespace around '=' is free. */
	restore_defaults();
	parse_expect("  convert2\t=\tnull  \n"
		     "convert3=ctrl+w\n", 2, 0,
		     "lowercase names / tabs / no spaces");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, -2,
		 "SPACE input: convert slot2 nulled, NEXT invalid");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "XF3 convert slot1 kept");
	MATCH_EQ(0x12, 0x17, SFT_CTRL, ST_INPUT, F_CONVERT,
		 "Ctrl+W (lowercase def) converts via slot3");

	/* Third slot is usable alongside the defaults. */
	restore_defaults();
	parse_expect("CONVERT3 = OPT2\n", 1, 0, "CONVERT3=OPT2");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "OPT2 converts via slot3");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "XF3 still converts via slot1");

	/* Repeated same function+slot: the later line wins. */
	restore_defaults();
	parse_expect("CONVERT1 = OPT2\nCONVERT1 = OPT1\n", 2, 0,
		     "repeated CONVERT1");
	MATCH_EQ(0x72, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "OPT1 converts (later line)");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, -1,
		 "OPT2 no longer converts (earlier line lost)");

	/* Same key on state-exclusive functions / priority:
	 * SPACE as LIST_PREV wins inside the list only. */
	restore_defaults();
	parse_expect("LIST_PREV1 = SPACE\n", 1, 0, "LIST_PREV1=SPACE");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "SPACE input still converts");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_CONV, F_NEXT,
		 "SPACE converting still next candidate");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_LIST, F_LIST_PREV,
		 "SPACE list: list op has priority");
}

/* ---------------------------------------------------------------- */
/* Comments, blank lines, line endings, file terminators.           */
/* ---------------------------------------------------------------- */
static void test_comments_and_endings(void)
{
	restore_defaults();
	parse_expect("# comment line\n"
		     "\n"
		     "   \n"
		     "\t\n"
		     "   # indented comment\n"
		     "#CONVERT1 = OPT2\n",
		     0, 0, "comments and blank lines only");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "commented-out definition not applied");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, -1,
		 "OPT2 still unbound after comments");

	/* CRLF and CR-only line endings. */
	restore_defaults();
	parse_expect("CONVERT1 = OPT2\r\nNEXT_CANDIDATE1 = OPT1\r\n",
		     2, 0, "CRLF endings");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "CRLF: OPT2 converts");
	restore_defaults();
	parse_expect("CONVERT1 = OPT2\rNEXT_CANDIDATE1 = OPT1\r",
		     2, 0, "CR endings");
	MATCH_EQ(0x72, 0, SFT_NONE, ST_CONV, F_NEXT,
		 "CR: OPT1 is next candidate");

	/* No trailing newline on the last line. */
	restore_defaults();
	parse_expect("CONVERT1 = OPT2", 1, 0, "no trailing newline");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "unterminated last line applied");

	/* Ctrl-Z and NUL end the file image; the rest is ignored
	 * (neither applied nor counted invalid). */
	restore_defaults();
	parse_expect("CONVERT1 = OPT2\n\x1a" "CONVERT2 = OPT1\n",
		     1, 0, "Ctrl-Z terminates file");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "line after Ctrl-Z ignored, SPACE kept");
	restore_defaults();
	{
		static const char text[] =
			"CONVERT1 = OPT2\n\0CONVERT2 = OPT1\n";
		int invalid = -999;
		int applied = kb_parse_text(text, (int)sizeof text - 1,
					    &invalid);
		CHECK_EQ(applied, 1, "NUL terminates file: applied");
		CHECK_EQ(invalid, 0, "NUL terminates file: invalid");
	}

	/* Trailing comments are NOT part of the format: anything
	 * after the key token makes the line invalid and the
	 * default is kept. */
	restore_defaults();
	parse_expect("CONVERT1 = OPT2 # trailing\n"
		     "CONVERT1 = OPT2 ; trailing\n",
		     0, 2, "trailing comments invalid");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "trailing-comment lines kept XF3 default");
}

/* ---------------------------------------------------------------- */
/* Tail letter requirement and invalid-line counting.               */
/* ---------------------------------------------------------------- */
static void test_invalid_lines(void)
{
	/* Tail letter 1..3 is required: missing, 0 and 4+ are
	 * invalid and keep the default. */
	restore_defaults();
	parse_expect("CONVERT = OPT2\n"
		     "CONVERT0 = OPT2\n"
		     "CONVERT4 = OPT2\n"
		     "CONVERT10 = OPT2\n",
		     0, 4, "missing/out-of-range tail letter");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "bad-tail lines kept XF3 default");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, -1,
		 "bad-tail lines did not bind OPT2");

	/* Unknown, reserved and future function names are invalid
	 * lines; other lines in the same file still load. */
	restore_defaults();
	parse_expect("BOGUS1 = OPT2\n"
		     "DELETE_BACKWARD1 = BS\n"
		     "REGISTER_WORD1 = CTRL+T\n"
		     "CONVERT1 = OPT2\n",
		     1, 3, "unknown/reserved/future names");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "valid line after invalid ones applied");

	/* Malformed lines of many shapes; defaults survive. */
	restore_defaults();
	parse_expect("CONVERT1 OPT2\n"        /* no '=' */
		     "CONVERT1 =\n"           /* empty value */
		     "= OPT2\n"               /* no function */
		     "!!!\n"                  /* garbage */
		     "CONVERT1 = BOGUSKEY\n"  /* unknown key */
		     "CONVERT1 = A\n"         /* plain letter */
		     "CONVERT1 = SHIFT+A\n"   /* only CTRL+alnum */
		     "CONVERT1 = CTRL+AB\n"   /* two letters */
		     "CONVERT1 = CTRL+\n"     /* dangling modifier */
		     "CONVERT1 = CTRL+NULL\n" /* modifier + NULL */
		     "CONVERT1 = CTRL+SHIFT+XF3\n" /* double mod */
		     "CONVERT1 = SHIFT+CTRL+XF3\n" /* double mod */
		     "CONVERT1 = SPACE SPACE\n",   /* extra token */
		     0, 13, "malformed lines");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "malformed lines kept XF3 default");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "malformed lines kept SPACE default");

	/* Mixed file: applied/invalid counted separately, and an
	 * invalid line does not clear the slot it names. */
	restore_defaults();
	parse_expect("# heading\n"
		     "\n"
		     "CONVERT1 = OPT2\n"
		     "CONVERT2 = BOGUSKEY\n"
		     "NEXT_CANDIDATE3 = OPT1\n",
		     2, 1, "mixed valid/invalid/comment");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "invalid CONVERT2 line kept SPACE default");

	/* SCAN_xx escape hatch and its invalid forms. */
	restore_defaults();
	parse_expect("CONVERT3 = SCAN_72\n", 1, 0, "SCAN_72");
	MATCH_EQ(0x72, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "SCAN_72 (OPT1 scan) converts");
	restore_defaults();
	parse_expect("CONVERT3 = SCAN_0\n"    /* zero scan */
		     "CONVERT3 = SCAN_70\n"   /* SHIFT itself */
		     "CONVERT3 = SCAN_71\n"   /* CTRL itself */
		     "CONVERT3 = SCAN_ZZ\n"   /* not hex */
		     "CONVERT3 = SCAN_123\n"  /* too many digits */
		     "CONVERT3 = SCAN_\n",    /* no digits */
		     0, 6, "invalid SCAN_ forms");

	/* CTRL+digit: definable, matches by scan (ascii is $00
	 * on hardware); a scan-less NUL byte must not match it. */
	restore_defaults();
	parse_expect("CONVERT3 = CTRL+1\n"
		     "NEXT_CANDIDATE3 = CTRL+0\n",
		     2, 0, "CTRL+digit definitions");
	MATCH_EQ(0x02, 0, SFT_CTRL, ST_INPUT, F_CONVERT,
		 "Ctrl+1 (scan $02, ascii $00) converts");
	MATCH_EQ(0x0b, 0, SFT_CTRL, ST_CONV, F_NEXT,
		 "Ctrl+0 (scan $0B, ascii $00) next candidate");
	MATCH_EQ(0, 0, SFT_NONE, ST_INPUT, -1,
		 "scan-less NUL does not match CTRL+digit");
}

/* ---------------------------------------------------------------- */
/* Ctrl+letter toggle, including CTRL+BACKSLASH (gas39).            */
/* ---------------------------------------------------------------- */
static void test_ctrl_toggle(void)
{
	/* CTRL+BACKSLASH: scan $0E, wire ascii $1C, SFTSNS Ctrl.
	 * This is the XF-less sample's ON/OFF key. */
	restore_defaults();
	parse_expect("TOGGLE_FEP1 = CTRL+BACKSLASH\n", 1, 0,
		     "TOGGLE_FEP1=CTRL+BACKSLASH");
	MATCH_EQ(0x0e, 0x1c, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "Ctrl+BACKSLASH toggle (input)");
	MATCH_EQ(0x0e, 0x1c, SFT_CTRL, ST_CONV, F_TOGGLE,
		 "Ctrl+BACKSLASH toggle (converting)");
	MATCH_EQ(0x0e, 0x1c, SFT_CTRL, ST_LIST, F_TOGGLE,
		 "Ctrl+BACKSLASH toggle (list)");
	MATCH_EQ(0x0e, 0x5c, SFT_NONE, ST_INPUT, -1,
		 "plain BACKSLASH is not the toggle");
	MATCH_EQ(0x0e, 0x5c, SFT_SHIFT, ST_INPUT, -1,
		 "Shift+BACKSLASH is not the toggle");
	MATCH_EQ(0x55, 0, SFT_CTRL, ST_INPUT, -1,
		 "old Ctrl+XF1 toggle replaced");
	/* A scan-less $1C byte is RIGHT (definition expansion),
	 * not Ctrl+BACKSLASH: the toggle slot must not steal it. */
	MATCH_EQ(0, 0x1c, SFT_NONE, ST_LIST, F_LIST_NEXT,
		 "scan-less $1C still list-next, not toggle");
	MATCH_EQ(0, 0x1c, SFT_NONE, ST_INPUT, -2,
		 "scan-less $1C input: list op invalid, not toggle");

	/* CTRL+letter toggle (scan $19 / ascii $0F for O). */
	restore_defaults();
	parse_expect("TOGGLE_FEP1 = CTRL+O\n", 1, 0,
		     "TOGGLE_FEP1=CTRL+O");
	MATCH_EQ(0x19, 0x0f, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "Ctrl+O toggle (input)");
	MATCH_EQ(0x19, 0x0f, SFT_CTRL, ST_CONV, F_TOGGLE,
		 "Ctrl+O toggle (converting)");
	MATCH_EQ(0x19, 'o', SFT_NONE, ST_INPUT, -1,
		 "plain O is not the toggle");
	MATCH_EQ(0, 0x0f, SFT_NONE, ST_INPUT, F_TOGGLE,
		 "scan-less Ctrl+O byte toggles");

	/* CTRL+SPACE toggle (scan $35, ascii $20): plain and
	 * Shift+Space keep their conversion meanings. */
	restore_defaults();
	parse_expect("TOGGLE_FEP1 = CTRL+SPACE\n", 1, 0,
		     "TOGGLE_FEP1=CTRL+SPACE");
	MATCH_EQ(0x35, 0x20, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "Ctrl+SPACE toggle");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "plain SPACE still converts");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_INPUT, -2,
		 "Shift+SPACE input still -2");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_CONV, F_PREV,
		 "Shift+SPACE converting still prev candidate");

	/* Toggle wins over another function on the same key
	 * (no double firing): bind toggle and convert both to
	 * Ctrl+W, the matcher reports the toggle. */
	restore_defaults();
	parse_expect("TOGGLE_FEP1 = CTRL+W\n"
		     "CONVERT3 = CTRL+W\n", 2, 0,
		     "toggle/convert same key");
	MATCH_EQ(0x12, 0x17, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "toggle reported over convert on same key");
}

/* ---------------------------------------------------------------- */
/* ESC + Ctrl+G dual cancel binding, and scan-less cancel bytes.    */
/* ---------------------------------------------------------------- */
static void test_cancel_bindings(void)
{
	restore_defaults();
	parse_expect("CANCEL_CONVERSION2 = CTRL+G\n", 1, 0,
		     "CANCEL_CONVERSION2=CTRL+G");

	/* Real ESC key and real Ctrl+G (scan $22, ascii $07)
	 * both cancel in every state. */
	MATCH_EQ(0x01, 0x1b, SFT_NONE, ST_INPUT, F_CANCEL,
		 "ESC input cancels (dual binding)");
	MATCH_EQ(0x01, 0x1b, SFT_NONE, ST_CONV, F_CANCEL,
		 "ESC converting cancels (dual binding)");
	MATCH_EQ(0x22, 0x07, SFT_CTRL, ST_INPUT, F_CANCEL,
		 "Ctrl+G input cancels");
	MATCH_EQ(0x22, 0x07, SFT_CTRL, ST_CONV, F_CANCEL,
		 "Ctrl+G converting cancels");
	MATCH_EQ(0x22, 0x07, SFT_CTRL, ST_LIST, F_CANCEL,
		 "Ctrl+G list cancels");
	MATCH_EQ(0x22, 'g', SFT_NONE, ST_CONV, -1,
		 "plain G does not cancel");
	MATCH_EQ(0x22, 'G', SFT_SHIFT, ST_CONV, -1,
		 "Shift+G does not cancel");

	/* Scan-less bytes: ESC byte passes through in input
	 * state even with the dual binding, cancels while
	 * converting; the Ctrl+G byte ($07) cancels anywhere. */
	MATCH_EQ(0, 0x1b, SFT_NONE, ST_INPUT, -1,
		 "scan-less ESC input pass-through (dual binding)");
	MATCH_EQ(0, 0x1b, SFT_NONE, ST_CONV, F_CANCEL,
		 "scan-less ESC converting cancels (dual)");
	MATCH_EQ(0, 0x07, SFT_NONE, ST_INPUT, F_CANCEL,
		 "scan-less Ctrl+G byte input cancels");
	MATCH_EQ(0, 0x07, SFT_NONE, ST_CONV, F_CANCEL,
		 "scan-less Ctrl+G byte converting cancels");
	MATCH_EQ(0, 0x07, SFT_NONE, ST_LIST, F_CANCEL,
		 "scan-less Ctrl+G byte list cancels");
}

/* ---------------------------------------------------------------- */
/* TOGGLE_FEP restrictions: no plain character keys, no             */
/* redefinable keys (F1-F10 / cursor / HOME / CLR / END / DEL),     */
/* because the KEYINP hook cannot stop the old CON driver from      */
/* expanding their definition strings to the application.           */
/* ---------------------------------------------------------------- */
static void test_toggle_restrictions(void)
{
	/* All of these must be rejected, leaving Ctrl+XF1. */
	restore_defaults();
	parse_expect("TOGGLE_FEP1 = SPACE\n"
		     "TOGGLE_FEP1 = ENTER\n"
		     "TOGGLE_FEP1 = BS\n"
		     "TOGGLE_FEP1 = BACKSLASH\n"
		     "TOGGLE_FEP1 = F1\n"
		     "TOGGLE_FEP1 = F10\n"
		     "TOGGLE_FEP1 = CTRL+F1\n"
		     "TOGGLE_FEP1 = SHIFT+F6\n"
		     "TOGGLE_FEP1 = LEFT\n"
		     "TOGGLE_FEP1 = RIGHT\n"
		     "TOGGLE_FEP1 = UP\n"
		     "TOGGLE_FEP1 = DOWN\n"
		     "TOGGLE_FEP1 = CTRL+LEFT\n"
		     "TOGGLE_FEP1 = HOME\n"
		     "TOGGLE_FEP1 = END\n"
		     "TOGGLE_FEP1 = CLR\n"
		     "TOGGLE_FEP1 = DEL\n"
		     "TOGGLE_FEP1 = SCAN_35\n"  /* SPACE scan */
		     "TOGGLE_FEP1 = SCAN_63\n"  /* F1 scan */
		     "TOGGLE_FEP1 = SCAN_0E\n", /* BACKSLASH scan */
		     0, 20, "rejected toggle keys");
	MATCH_EQ(0x55, 0, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "rejected toggle lines kept Ctrl+XF1");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "SPACE is convert, not toggle, after rejection");
	MATCH_EQ(0x63, 0, SFT_NONE, ST_INPUT, -1,
		 "F1 is not toggle after rejection");
	MATCH_EQ(0x3b, 0x1d, SFT_NONE, ST_LIST, F_LIST_PREV,
		 "LEFT is list-prev, not toggle, after rejection");

	/* Accepted toggle keys, one at a time from defaults. */
	restore_defaults();
	parse_expect("TOGGLE_FEP1 = XF1\n", 1, 0, "toggle=XF1 plain");
	MATCH_EQ(0x55, 0, SFT_NONE, ST_CONV, F_TOGGLE,
		 "plain XF1 toggles (wins over prev-segment)");

	restore_defaults();
	parse_expect("TOGGLE_FEP1 = OPT2\n", 1, 0, "toggle=OPT2");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, F_TOGGLE,
		 "OPT2 toggles");

	restore_defaults();
	parse_expect("TOGGLE_FEP1 = ESC\n", 1, 0, "toggle=ESC");
	MATCH_EQ(0x01, 0x1b, SFT_NONE, ST_CONV, F_TOGGLE,
		 "ESC toggles (wins over cancel)");

	restore_defaults();
	parse_expect("TOGGLE_FEP1 = SHIFT+SPACE\n", 1, 0,
		     "toggle=SHIFT+SPACE");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_INPUT, F_TOGGLE,
		 "Shift+SPACE toggles when so defined");

	restore_defaults();
	parse_expect("TOGGLE_FEP1 = CTRL+1\n", 1, 0, "toggle=CTRL+1");
	MATCH_EQ(0x02, 0, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "Ctrl+1 toggles");

	/* SCAN_ form: XF/OPT/ESC scans accepted plain, and a
	 * modified SCAN_ is accepted even for the SPACE scan. */
	restore_defaults();
	parse_expect("TOGGLE_FEP1 = SCAN_55\n", 1, 0,
		     "toggle=SCAN_55 (XF1)");
	MATCH_EQ(0x55, 0, SFT_NONE, ST_INPUT, F_TOGGLE,
		 "SCAN_55 toggles");

	restore_defaults();
	parse_expect("TOGGLE_FEP1 = SCAN_01\n", 1, 0,
		     "toggle=SCAN_01 (ESC)");
	MATCH_EQ(0x01, 0x1b, SFT_NONE, ST_INPUT, F_TOGGLE,
		 "SCAN_01 toggles");

	restore_defaults();
	parse_expect("TOGGLE_FEP1 = CTRL+SCAN_35\n", 1, 0,
		     "toggle=CTRL+SCAN_35");
	MATCH_EQ(0x35, 0x20, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "Ctrl+SCAN_35 toggles");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "plain SPACE still converts with Ctrl+SCAN_35");
}

/* ---------------------------------------------------------------- */
/* The shipped sample definition files.                             */
/* ---------------------------------------------------------------- */
static int load_env(const char *path, int want_applied,
		    int want_invalid, const char *label)
{
	static char buf[16384];
	FILE *fp;
	size_t n;
	int invalid = -999;
	int applied;
	char msg[160];

	restore_defaults();
	fp = fopen(path, "rb");
	checks++;
	if (!fp) {
		failures++;
		printf("FAIL: %s: cannot open %s\n", label, path);
		return 0;
	}
	n = fread(buf, 1, sizeof buf, fp);
	fclose(fp);
	checks++;
	if (n == sizeof buf) {
		failures++;
		printf("FAIL: %s: %s larger than test buffer\n",
		       label, path);
		return 0;
	}
	applied = kb_parse_text(buf, (int)n, &invalid);
	snprintf(msg, sizeof msg, "%s (%s): applied", label, path);
	CHECK_EQ(applied, want_applied, msg);
	snprintf(msg, sizeof msg, "%s (%s): invalid", label, path);
	CHECK_EQ(invalid, want_invalid, msg);
	printf("%s: %s -> %d applied, %d invalid\n",
	       label, path, applied, invalid);
	return 1;
}

static void test_default_env(const char *path)
{
	if (!load_env(path, 22, 0, "mofep_default.env"))
		return;

	/* The file reproduces the built-in defaults exactly. */
	MATCH_EQ(0x55, 0, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "default.env Ctrl+XF1 toggle");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, F_CONVERT,
		 "default.env XF3 convert");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_CONV, F_NEXT,
		 "default.env SPACE next candidate");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_INPUT, -2,
		 "default.env Shift+SPACE input -2");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_CONV, F_PREV,
		 "default.env Shift+SPACE prev candidate");
	MATCH_EQ(0x59, 0, SFT_CTRL, ST_INPUT, F_FORCE_ROMAJI,
		 "default.env Ctrl+XF5 force romaji");
	MATCH_EQ(0x3d, 0x1c, SFT_NONE, ST_LIST, F_LIST_NEXT,
		 "default.env RIGHT list next");
	MATCH_EQ(0x01, 0x1b, SFT_NONE, ST_CONV, F_CANCEL,
		 "default.env ESC cancel");
	MATCH_EQ(0, 0x1b, SFT_NONE, ST_INPUT, -1,
		 "default.env scan-less ESC input pass-through");
	MATCH_EQ(0x73, 0, SFT_NONE, ST_INPUT, -1,
		 "default.env OPT2 still unbound");
}

static void test_xfless_env(const char *path)
{
	if (!load_env(path, 23, 0, "mofep_xfless.env"))
		return;

	/* ON/OFF is Ctrl+BACKSLASH; no XF key is needed or live. */
	MATCH_EQ(0x0e, 0x1c, SFT_CTRL, ST_INPUT, F_TOGGLE,
		 "xfless Ctrl+BACKSLASH toggle");
	MATCH_EQ(0x0e, 0x1c, SFT_CTRL, ST_CONV, F_TOGGLE,
		 "xfless Ctrl+BACKSLASH toggle (converting)");
	MATCH_EQ(0x55, 0, SFT_CTRL, ST_INPUT, -1,
		 "xfless Ctrl+XF1 dead");
	MATCH_EQ(0x57, 0, SFT_NONE, ST_INPUT, -1,
		 "xfless XF3 dead");
	MATCH_EQ(0x59, 0, SFT_NONE, ST_CONV, -1,
		 "xfless XF5 dead (COMMIT1=NULL)");
	MATCH_EQ(0x59, 0, SFT_CTRL, ST_INPUT, -1,
		 "xfless Ctrl+XF5 dead");

	/* Convert / candidate movement. */
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_INPUT, F_CONVERT,
		 "xfless SPACE convert");
	MATCH_EQ(0x12, 0x17, SFT_CTRL, ST_INPUT, F_CONVERT,
		 "xfless Ctrl+W convert");
	MATCH_EQ(0x35, 0x20, SFT_NONE, ST_CONV, F_NEXT,
		 "xfless SPACE next candidate");
	MATCH_EQ(0x2f, 0x0e, SFT_CTRL, ST_CONV, F_NEXT,
		 "xfless Ctrl+N next candidate");
	MATCH_EQ(0x2f, 0x0e, SFT_CTRL, ST_INPUT, -2,
		 "xfless Ctrl+N input: next invalid here");
	MATCH_EQ(0x1a, 0x10, SFT_CTRL, ST_CONV, F_PREV,
		 "xfless Ctrl+P prev candidate");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_INPUT, -2,
		 "xfless Shift+SPACE input -2");
	MATCH_EQ(0x35, 0x20, SFT_SHIFT, ST_CONV, F_PREV,
		 "xfless Shift+SPACE prev candidate");

	/* Segment movement / resize. */
	MATCH_EQ(0x2e, 0x02, SFT_CTRL, ST_CONV, F_PREV_SEG,
		 "xfless Ctrl+B prev segment");
	MATCH_EQ(0x21, 0x06, SFT_CTRL, ST_CONV, F_NEXT_SEG,
		 "xfless Ctrl+F next segment");
	MATCH_EQ(0x3b, 0, SFT_SHIFT, ST_CONV, F_SHRINK,
		 "xfless Shift+LEFT shrink");
	MATCH_EQ(0x3b, 0, SFT_SHIFT, ST_LIST, F_SHRINK,
		 "xfless Shift+LEFT shrink in list");
	MATCH_EQ(0x3d, 0, SFT_SHIFT, ST_CONV, F_EXTEND,
		 "xfless Shift+RIGHT extend");

	/* Commit-first on Ctrl+J (ENTER commit itself is fixed
	 * in the GAS side, outside this table). */
	MATCH_EQ(0x24, 0x0a, SFT_CTRL, ST_CONV, F_COMMIT_FIRST,
		 "xfless Ctrl+J commit first segment");
	MATCH_EQ(0x24, 0x0a, SFT_CTRL, ST_INPUT, -2,
		 "xfless Ctrl+J input: invalid here");
	MATCH_EQ(0, 0x0a, SFT_NONE, ST_CONV, F_COMMIT_FIRST,
		 "xfless scan-less Ctrl+J byte commit first");

	/* Cancel on both ESC and Ctrl+G, real and scan-less. */
	MATCH_EQ(0x01, 0x1b, SFT_NONE, ST_CONV, F_CANCEL,
		 "xfless ESC cancel");
	MATCH_EQ(0x22, 0x07, SFT_CTRL, ST_CONV, F_CANCEL,
		 "xfless Ctrl+G cancel");
	MATCH_EQ(0, 0x1b, SFT_NONE, ST_INPUT, -1,
		 "xfless scan-less ESC input pass-through");
	MATCH_EQ(0, 0x07, SFT_NONE, ST_INPUT, F_CANCEL,
		 "xfless scan-less Ctrl+G byte input cancel");

	/* Forced conversion on F6-F9 (scans $68-$6B). */
	MATCH_EQ(0x68, 0, SFT_NONE, ST_INPUT, F_FORCE_HIRA,
		 "xfless F6 force hiragana");
	MATCH_EQ(0x69, 0, SFT_NONE, ST_INPUT, F_FORCE_KATA,
		 "xfless F7 force katakana");
	MATCH_EQ(0x6a, 0, SFT_NONE, ST_INPUT, F_FORCE_HALF,
		 "xfless F8 force halfwidth");
	MATCH_EQ(0x6b, 0, SFT_NONE, ST_INPUT, F_FORCE_ROMAJI,
		 "xfless F9 force romaji");

	/* Candidate list on cursor keys. */
	MATCH_EQ(0x3b, 0x1d, SFT_NONE, ST_LIST, F_LIST_PREV,
		 "xfless LEFT list prev");
	MATCH_EQ(0x3d, 0x1c, SFT_NONE, ST_LIST, F_LIST_NEXT,
		 "xfless RIGHT list next");
	MATCH_EQ(0x3c, 0x1e, SFT_NONE, ST_LIST, F_LIST_PREV_PAGE,
		 "xfless UP list prev page");
	MATCH_EQ(0x3e, 0x1f, SFT_NONE, ST_LIST, F_LIST_NEXT_PAGE,
		 "xfless DOWN list next page");
	MATCH_EQ(0x3b, 0x1d, SFT_NONE, ST_INPUT, -2,
		 "xfless LEFT input: list op invalid here");
}

int main(int argc, char **argv)
{
	const char *default_env = "../mofep_default.env";
	const char *xfless_env = "../mofep_xfless.env";

	if (argc >= 3) {
		default_env = argv[1];
		xfless_env = argv[2];
	} else if (argc == 2) {
		fprintf(stderr,
			"usage: %s [default.env xfless.env]\n", argv[0]);
		return 2;
	}

	/* Snapshot the built-in defaults before any parsing. */
	memcpy(default_slots, kb_slots, sizeof default_slots);

	test_defaults();
	test_scanless_defaults();
	test_slot_replacement();
	test_comments_and_endings();
	test_invalid_lines();
	test_ctrl_toggle();
	test_cancel_bindings();
	test_toggle_restrictions();
	test_default_env(default_env);
	test_xfless_env(xfless_env);

	restore_defaults();
	printf("test_keybind: %d checks, %d failures -> %s\n",
	       checks, failures, failures ? "FAIL" : "PASS");
	return failures ? 1 : 0;
}
