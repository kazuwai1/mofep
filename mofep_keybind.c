/* mofep_keybind.c - MoFEP key-definition (single-source, from gas41;
 * formerly myfep_keybind34.c - key-definition file support (gas34, 2026-12-21)
 *
 * gas34: BACKSLASH key name (scan $0E, hardware check:
 * CTRL+BACKSLASH scan=$0E ascii=$1C SFTSNS=$02; CTRL+SPACE
 * scan=$35 ascii=$20) and CANCEL_CONVERSION tabled as
 * function 18 (default slot1=ESC, slot2/3=NULL, so e.g.
 * CANCEL_CONVERSION2 = CTRL+G binds both).  Cancel is valid
 * in every state; the GAS dispatch passes ESC through in
 * input state and discards other cancel keys there, so ESC
 * pass-through survives.  A scan-less ESC byte (definition
 * expansion head, e.g. ED.X DEL=ESC $18) does not match in
 * input state: expansion-byte pass-through wins there.
 *
 *
 * Implements the 2026-12-21 design in keybind_design.md:
 *   FUNCTIONn = KEY     n = tail letter 1..3 (required, max 3 keys
 *                       per function; missing/out-of-range tail =
 *                       line ignored)
 *   # comment           line whose first non-space char is '#'
 *   FUNCTIONn = NULL    clear that slot (explicitly undefined)
 * Slot-wise replacement: a written slot replaces only itself,
 * unwritten slots keep the default below.  Invalid lines are
 * treated as nonexistent (they do not clear the default).
 * Modifiers: CTRL+ or SHIFT+ only, never both; matching is exact
 * (definition modifier must equal the actual Shift/Ctrl state).
 * SHIFT+SPACE is previous-candidate only (converting state);
 * conversion start is SPACE / XF3 by default.  OPT2 has no
 * default assignment (assign CONVERT3 = OPT2 etc. to use it).
 * CTRL+[0-9A-Z] is definable (case-insensitive) for keyboards
 * without XF keys.  SCAN_xx (hex) is an escape hatch.
 *
 * The GAS side does key decoding and calls c_kb_match(); the
 * table layout is shared with the GAS toggle-key check:
 *   kb_slots[func][slot] = { mod, kind, scan, ascii }
 *   mod: 0 none, 1 CTRL, 2 SHIFT
 *   kind: 0 NULL (empty slot), 1 scan-key definition
 *   scan: KEYINP scan code; ascii: expected ascii byte or 0
 * Matching is primarily by scan code (CTRL+digit ascii is
 * $00 on hardware, hardware, 2026-12-21: CTRL+1..9 scan
 * $02..$0A, CTRL+0 scan $0B, all ascii $00 SFTSNS $02, so
 * no drain-recovered byte can masquerade as a digit; and
 * CTRL+letter is told
 * apart from TAB/ENTER/BS/ESC by scan).  Scan-less pending
 * bytes recovered by drain_old_con match by ascii instead:
 * control bytes $01-$1A match CTRL+A..CTRL+Z definitions,
 * $1C-$1F match cursor definitions, $20 matches SPACE.
 *
 * Function ids (shared with mofep.S dispatch; see mofep.h):
 *   0 TOGGLE_FEP   1 CONVERT      2 NEXT_CANDIDATE
 *   3 PREV_CANDIDATE  4 PREV_SEGMENT  5 NEXT_SEGMENT
 *   6 SHRINK_SEGMENT  7 EXTEND_SEGMENT  8 COMMIT
 *   9 COMMIT_FIRST_SEGMENT
 *  10 FORCE_HIRAGANA 11 FORCE_KATAKANA 12 FORCE_HALFWIDTH
 *  13 FORCE_ROMAJI
 *  14 LIST_PREV 15 LIST_NEXT 16 LIST_PREV_PAGE 17 LIST_NEXT_PAGE
 *  18 CANCEL_CONVERSION
 * DELETE_BACKWARD is a reserved name only (BS/DEL stay
 * fixed, per design); lines naming it are counted invalid.
 * Future names (REGISTER_WORD
 * etc.) are likewise invalid lines, so a definition file using
 * them still loads its other lines (forward compatibility).
 *
 * TOGGLE_FEP restrictions (parser-enforced): the toggle key
 * must not be a plain character key and must not be a
 * redefinable key (F1-F10, cursor, HOME, CLR, END, DEL):
 * the KEYINP hook cannot stop the old CON driver from
 * expanding a redefinable key's definition string to the
 * application.  XF keys, OPT1/OPT2, ESC and CTRL+alphanumeric
 * are accepted.  For ascii-producing toggle keys (CTRL+letter
 * etc.) the hook zeroes the ascii byte so the key is not
 * passed to the application (see myfep_gas34.S h_keyinp).
 * CTRL+BACKSLASH / CTRL+SPACE are likewise accepted.
 */

#include "mofep.h"	/* KB_NFUNC/KB_NSLOT, struct kb_slot, KB_FUNC_* */

/* Default = gas31 assignments minus OPT2, plus CTRL+XF5 romaji.
 * In .data so it is valid before any file is loaded. */
struct kb_slot kb_slots[KB_NFUNC][KB_NSLOT] = {
	/* 0 TOGGLE_FEP: CTRL+XF1 */
	{ {1,1,0x55,0}, {0,0,0,0}, {0,0,0,0} },
	/* 1 CONVERT: XF3, SPACE */
	{ {0,1,0x57,0}, {0,1,0x35,0x20}, {0,0,0,0} },
	/* 2 NEXT_CANDIDATE: XF3, SPACE */
	{ {0,1,0x57,0}, {0,1,0x35,0x20}, {0,0,0,0} },
	/* 3 PREV_CANDIDATE: SHIFT+XF3, SHIFT+SPACE */
	{ {2,1,0x57,0}, {2,1,0x35,0x20}, {0,0,0,0} },
	/* 4 PREV_SEGMENT: XF1 */
	{ {0,1,0x55,0}, {0,0,0,0}, {0,0,0,0} },
	/* 5 NEXT_SEGMENT: XF2 */
	{ {0,1,0x56,0}, {0,0,0,0}, {0,0,0,0} },
	/* 6 SHRINK_SEGMENT: SHIFT+XF1 */
	{ {2,1,0x55,0}, {0,0,0,0}, {0,0,0,0} },
	/* 7 EXTEND_SEGMENT: SHIFT+XF2 */
	{ {2,1,0x56,0}, {0,0,0,0}, {0,0,0,0} },
	/* 8 COMMIT: XF5 (ENTER is fixed) */
	{ {0,1,0x59,0}, {0,0,0,0}, {0,0,0,0} },
	/* 9 COMMIT_FIRST_SEGMENT: SHIFT+XF5 (SHIFT+ENTER fixed) */
	{ {2,1,0x59,0}, {0,0,0,0}, {0,0,0,0} },
	/* 10 FORCE_HIRAGANA: CTRL+XF2 */
	{ {1,1,0x56,0}, {0,0,0,0}, {0,0,0,0} },
	/* 11 FORCE_KATAKANA: CTRL+XF3 */
	{ {1,1,0x57,0}, {0,0,0,0}, {0,0,0,0} },
	/* 12 FORCE_HALFWIDTH: CTRL+XF4 */
	{ {1,1,0x58,0}, {0,0,0,0}, {0,0,0,0} },
	/* 13 FORCE_ROMAJI: CTRL+XF5 */
	{ {1,1,0x59,0}, {0,0,0,0}, {0,0,0,0} },
	/* 14 LIST_PREV: LEFT */
	{ {0,1,0x3b,0x1d}, {0,0,0,0}, {0,0,0,0} },
	/* 15 LIST_NEXT: RIGHT */
	{ {0,1,0x3d,0x1c}, {0,0,0,0}, {0,0,0,0} },
	/* 16 LIST_PREV_PAGE: UP */
	{ {0,1,0x3c,0x1e}, {0,0,0,0}, {0,0,0,0} },
	/* 17 LIST_NEXT_PAGE: DOWN */
	{ {0,1,0x3e,0x1f}, {0,0,0,0}, {0,0,0,0} },
	/* 18 CANCEL_CONVERSION: ESC (gas34) */
	{ {0,1,0x01,0x1b}, {0,0,0,0}, {0,0,0,0} },
};

static const char *const kb_func_names[KB_NFUNC] = {
	"TOGGLE_FEP", "CONVERT", "NEXT_CANDIDATE", "PREV_CANDIDATE",
	"PREV_SEGMENT", "NEXT_SEGMENT", "SHRINK_SEGMENT",
	"EXTEND_SEGMENT", "COMMIT", "COMMIT_FIRST_SEGMENT",
	"FORCE_HIRAGANA", "FORCE_KATAKANA", "FORCE_HALFWIDTH",
	"FORCE_ROMAJI", "LIST_PREV", "LIST_NEXT",
	"LIST_PREV_PAGE", "LIST_NEXT_PAGE", "CANCEL_CONVERSION",
};

/* Which functions are valid in each state.  The same key may be
 * assigned to several functions when their states are exclusive
 * (design decision 2026-12-21); where states overlap, the
 * priority order in c_kb_match() decides (list operations win
 * inside the list, candidate movement wins over forced
 * conversion, etc.).  State: 0 input, 1 converting (segment
 * display), 2 candidate list. */
static const unsigned char kb_valid[3][KB_NFUNC] = {
	/* input: convert, commit, forced conversion, cancel
	 * (cancel valid everywhere so input-state ESC reaches
	 * the dispatch pass-through instead of -2 discard) */
	{ 0,1,0,0, 0,0,0,0, 1,0, 1,1,1,1, 0,0,0,0, 1 },
	/* converting: everything except convert/list */
	{ 0,0,1,1, 1,1,1,1, 1,1, 1,1,1,1, 0,0,0,0, 1 },
	/* list: list ops plus converting ops */
	{ 0,0,1,1, 1,1,1,1, 1,1, 1,1,1,1, 1,1,1,1, 1 },
};

/* Priority order for overlapping assignments, per state. */
static const unsigned char kb_prio[3][KB_NFUNC] = {
	{ 1,8,10,11,12,13,18, 0,2,3,4,5,6,7,9,14,15,16,17 },
	{ 2,3,4,5,6,7,9,8,18,10,11,12,13, 0,1,14,15,16,17 },
	{ 14,15,16,17,2,3,4,5,6,7,9,8,18,10,11,12,13, 0,1 },
};

/* Does slot s match this key event?  key = scan<<8 | ascii,
 * mod = 0/1/2 actual modifier (3 = both, never matches). */
static int kb_slot_match(const struct kb_slot *s, int key, int mod,
			 int state)
{
	int scan = (key >> 8) & 0xff;
	int ascii = key & 0xff;

	if (!s->kind)
		return 0;
	if (scan) {
		/* Real key event: exact modifier + scan match.
		 * Ascii is not compared (SHIFT+SPACE and SPACE
		 * share ascii $20; CTRL+digit ascii is $00),
		 * the modifier decides. */
		return s->mod == mod && s->scan == scan;
	}
	/* Scan-less pending byte (drain recovery): the modifier
	 * state at press time is lost, so match by ascii.
	 * Control bytes imply CTRL+letter. */
	if (!ascii)
		return 0;
	/* gas34: a scan-less ESC byte is most likely the head
	 * of a definition expansion (ED.X DEL=ESC $18), not
	 * the ESC key.  In input state it must pass through
	 * intact (gas31), so ESC definitions do not match
	 * here; while converting it still cancels.  A real
	 * ESC key press carries scan $01 and matches above. */
	if (ascii == 0x1b && state == 0 && s->mod == 0 &&
	    s->ascii == 0x1b)
		return 0;
	if (ascii >= 0x01 && ascii <= 0x1a) {
		/* CTRL+A..CTRL+Z; BS/ENTER/TAB bytes are fixed
		 * keys handled before dispatch in the GAS loops,
		 * but a CTRL+H/M/I definition still matches here
		 * when the GAS side routes it to dispatch. */
		return s->mod == 1 && s->ascii == ascii;
	}
	if (ascii >= 0x1c && ascii <= 0x1f)
		return s->mod == 0 && s->ascii == ascii;
	return s->mod == 0 && s->ascii == ascii;
}

/* c_kb_match(key, sftsns, state) -> function id, or
 *   -1: no definition matches this key at all
 *   -2: a definition matches but is not valid in this state
 *       (caller discards the key, e.g. SHIFT+SPACE in input
 *       state must not fall through to conversion start)
 * TOGGLE_FEP (0) is reported in every state; the GAS loops
 * consume it without executing another function (no double
 * firing when the same key is also assigned elsewhere). */
int c_kb_match(int key, int sftsns, int state)
{
	int mod, i, matched_invalid = 0;

	if (state < 0 || state > 2)
		state = 0;
	/* exact modifier: both Shift+Ctrl = no match (design) */
	mod = ((sftsns & 1) ? 2 : 0) + ((sftsns & 2) ? 1 : 0);
	if (mod == 3)
		return -1;

	/* toggle first, any state */
	for (i = 0; i < KB_NSLOT; i++)
		if (kb_slot_match(&kb_slots[0][i], key, mod, state))
			return 0;

	for (i = 0; i < KB_NFUNC; i++) {
		int f = kb_prio[state][i];
		int j;
		if (f == 0)
			continue;
		for (j = 0; j < KB_NSLOT; j++) {
			if (!kb_slot_match(&kb_slots[f][j], key, mod, state))
				continue;
			if (kb_valid[state][f])
				return f;
			matched_invalid = 1;
		}
	}
	return matched_invalid ? -2 : -1;
}

/* ---------- definition-file parser ---------- */

static int kb_upper(int c)
{
	if (c >= 'a' && c <= 'z')
		return c - 0x20;
	return c;
}

static int kb_is_space(int c)
{
	return c == ' ' || c == '\t';
}

/* Compare token [p,p+len) with a NUL-terminated name,
 * case-insensitive. */
static int kb_token_eq(const char *p, int len, const char *name)
{
	int i;
	for (i = 0; i < len; i++) {
		if (!name[i] || kb_upper((unsigned char)p[i]) != name[i])
			return 0;
	}
	return name[len] == '\0';
}

struct kb_key_name {
	const char *name;
	unsigned char scan;
	unsigned char ascii;
	unsigned char redefinable;	/* _FNCKEY expansion key */
};

/* Scan codes: XF1-5 $55-$59, OPT.1 $72, OPT.2 $73, SPACE $35,
 * ENTER $1D, ESC $01, BS $0F, DEL $37, cursor $3B-$3E and
 * F1-F10 $63-$6C are confirmed (hardware / XEiJ
 * table).  BACKSLASH (yen key) scan $0E confirmed by
 * hardware, 2026-12-21 (CTRL+BACKSLASH ascii $1C,
 * CTRL+SPACE scan $35 ascii $20).  HOME $36 and CLR $3F
 * likewise; END is mapped to
 * the UNDO key $41 (X68000 has no END key; unconfirmed on
 * hardware, and END has no default assignment). */
static const struct kb_key_name kb_key_names[] = {
	{ "XF1", 0x55, 0, 0 }, { "XF2", 0x56, 0, 0 },
	{ "XF3", 0x57, 0, 0 }, { "XF4", 0x58, 0, 0 },
	{ "XF5", 0x59, 0, 0 },
	{ "F1", 0x63, 0, 1 }, { "F2", 0x64, 0, 1 },
	{ "F3", 0x65, 0, 1 }, { "F4", 0x66, 0, 1 },
	{ "F5", 0x67, 0, 1 }, { "F6", 0x68, 0, 1 },
	{ "F7", 0x69, 0, 1 }, { "F8", 0x6a, 0, 1 },
	{ "F9", 0x6b, 0, 1 }, { "F10", 0x6c, 0, 1 },
	{ "SPACE", 0x35, 0x20, 0 },
	{ "ESC", 0x01, 0x1b, 0 },
	{ "ENTER", 0x1d, 0x0d, 0 },
	{ "BS", 0x0f, 0x08, 0 },
	{ "DEL", 0x37, 0x7f, 1 },
	{ "LEFT", 0x3b, 0x1d, 1 }, { "UP", 0x3c, 0x1e, 1 },
	{ "RIGHT", 0x3d, 0x1c, 1 }, { "DOWN", 0x3e, 0x1f, 1 },
	{ "HOME", 0x36, 0, 1 },
	{ "END", 0x41, 0, 1 },
	{ "CLR", 0x3f, 0, 1 },
	{ "OPT1", 0x72, 0, 0 }, { "OPT2", 0x73, 0, 0 },
	/* gas34: yen/backslash key.  ascii is the plain-key
	 * byte, so plain BACKSLASH is rejected for TOGGLE_FEP
	 * like SPACE; CTRL+BACKSLASH (ascii $1C on the wire)
	 * matches by scan, and a scan-less $1C byte does not
	 * match it (mod mismatch), keeping definition-
	 * expansion bytes (RIGHT=$1C) ahead of it. */
	{ "BACKSLASH", 0x0e, 0x5c, 0 },
};

/* Letter/digit scan codes (for CTRL+alphanumeric). */
static int kb_alnum_scan(int c)
{
	static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
	static const unsigned char lscan[26] = {
		0x1e,0x2e,0x2c,0x20,0x13,0x21,0x22,0x23,0x18,0x24,
		0x25,0x26,0x30,0x2f,0x19,0x1a,0x11,0x14,0x1f,0x15,
		0x17,0x2d,0x12,0x2b,0x16,0x2a
	};
	int i;
	c = kb_upper(c);
	if (c >= '1' && c <= '9')
		return 0x02 + (c - '1');
	if (c == '0')
		return 0x0b;
	for (i = 0; i < 26; i++)
		if (letters[i] == c)
			return lscan[i];
	return 0;
}

static int kb_hexval(int c)
{
	c = kb_upper(c);
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

/* Parse one line [p,end).  Returns 1 if a definition was
 * applied, 0 for blank/comment, -1 for an invalid line. */
static int kb_parse_line(const char *p, const char *end)
{
	const char *q;
	int func = -1, slot = -1, mod = 0, i;
	struct kb_slot newslot;

	while (p < end && kb_is_space((unsigned char)*p))
		p++;
	if (p >= end)
		return 0;		/* blank */
	if (*p == '#')
		return 0;		/* comment to end of line */

	/* function name token: [A-Za-z0-9_]+ */
	q = p;
	while (q < end) {
		int c = (unsigned char)*q;
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		    (c >= '0' && c <= '9') || c == '_')
			q++;
		else
			break;
	}
	if (q == p)
		return -1;
	/* tail letter 1..3 is required (design): last char of
	 * the token must be '1'..'3', the rest a function name */
	if (q - p < 2 || q[-1] < '1' || q[-1] > '3')
		return -1;
	slot = q[-1] - '1';
	for (i = 0; i < KB_NFUNC; i++) {
		if (kb_token_eq(p, (int)(q - p) - 1, kb_func_names[i])) {
			func = i;
			break;
		}
	}
	if (func < 0)
		return -1;	/* unknown / reserved / future name */
	p = q;
	while (p < end && kb_is_space((unsigned char)*p))
		p++;
	if (p >= end || *p != '=')
		return -1;
	p++;
	while (p < end && kb_is_space((unsigned char)*p))
		p++;
	if (p >= end)
		return -1;

	/* key token: rest of line, trailing spaces allowed,
	 * anything else (incl. ';' comments) is invalid */
	q = end;
	while (q > p && kb_is_space((unsigned char)q[-1]))
		q--;
	if (q == p)
		return -1;

	newslot.mod = 0;
	newslot.kind = 0;
	newslot.scan = 0;
	newslot.ascii = 0;

	if (kb_token_eq(p, (int)(q - p), "NULL")) {
		kb_slots[func][slot] = newslot;
		return 1;
	}

	/* optional single modifier */
	if (q - p > 5 && kb_token_eq(p, 4, "CTRL") && p[4] == '+') {
		mod = 1;
		p += 5;
	} else if (q - p > 6 && kb_token_eq(p, 5, "SHIFT") &&
		   p[5] == '+') {
		mod = 2;
		p += 6;
	}
	if (p >= q)
		return -1;
	/* CTRL+SHIFT+ / SHIFT+CTRL+ / CTRL+NULL etc. invalid */
	if (kb_token_eq(p, (int)(q - p), "NULL"))
		return -1;

	/* CTRL+single alphanumeric */
	if (mod == 1 && q - p == 1) {
		int scan = kb_alnum_scan((unsigned char)*p);
		int c = kb_upper((unsigned char)*p);
		if (!scan)
			return -1;
		newslot.mod = 1;
		newslot.kind = 1;
		newslot.scan = (unsigned char)scan;
		/* ascii: CTRL+A..Z = $01..$1A; CTRL+digit ascii
		 * is $00 (hardware), match by scan */
		newslot.ascii = (c >= 'A' && c <= 'Z')
			? (unsigned char)(c - 'A' + 1) : 0;
		kb_slots[func][slot] = newslot;
		return 1;
	}

	/* SCAN_xx escape hatch (hex, 1-2 digits) */
	if (q - p >= 6 && kb_token_eq(p, 5, "SCAN_")) {
		int v = 0, n = 0;
		const char *r;
		for (r = p + 5; r < q; r++) {
			int h = kb_hexval((unsigned char)*r);
			if (h < 0 || ++n > 2)
				return -1;
			v = v * 16 + h;
		}
		if (v == 0 || v == 0x70 || v == 0x71)
			return -1;	/* SHIFT/CTRL themselves */
		newslot.mod = (unsigned char)mod;
		newslot.kind = 1;
		newslot.scan = (unsigned char)v;
		newslot.ascii = 0;
		/* toggle restriction applies to SCAN_ too:
		 * plain (unmodified) scan keys are not accepted
		 * for TOGGLE_FEP unless they are XF/OPT/ESC */
		if (func == 0 && mod == 0 &&
		    !(v >= 0x55 && v <= 0x59) && v != 0x72 &&
		    v != 0x73 && v != 0x01)
			return -1;
		kb_slots[func][slot] = newslot;
		return 1;
	}

	/* named special key */
	for (i = 0; i < (int)(sizeof kb_key_names /
			      sizeof kb_key_names[0]); i++) {
		if (!kb_token_eq(p, (int)(q - p), kb_key_names[i].name))
			continue;
		/* TOGGLE_FEP: no plain character keys, no
		 * redefinable keys (old CON would expand their
		 * definition to the application; the hook
		 * cannot stop that) */
		if (func == 0) {
			if (kb_key_names[i].redefinable)
				return -1;
			if (mod == 0 && kb_key_names[i].ascii &&
			    kb_key_names[i].scan != 0x01)
				return -1;	/* SPACE/ENTER/BS plain */
		}
		newslot.mod = (unsigned char)mod;
		newslot.kind = 1;
		newslot.scan = kb_key_names[i].scan;
		newslot.ascii = kb_key_names[i].ascii;
		kb_slots[func][slot] = newslot;
		return 1;
	}
	return -1;
}

/* Parse a whole definition file image.  Lines end at LF, CR
 * or CRLF; a Ctrl-Z ($1A, ENV1.ASK style) or NUL ends the
 * file.  Returns applied count; *invalid gets invalid count.
 * Repeated same function+slot: later line wins. */
int kb_parse_text(const char *buf, int len, int *invalid)
{
	int applied = 0, bad = 0, i = 0;

	while (i < len) {
		int start = i, r;
		if (buf[i] == 0x1a || buf[i] == '\0')
			break;
		while (i < len && buf[i] != '\n' && buf[i] != '\r' &&
		       buf[i] != 0x1a && buf[i] != '\0')
			i++;
		r = kb_parse_line(buf + start, buf + i);
		if (r > 0)
			applied++;
		else if (r < 0)
			bad++;
		/* skip line terminators (CR, LF, CRLF) */
		while (i < len && (buf[i] == '\n' || buf[i] == '\r'))
			i++;
	}
	if (invalid)
		*invalid = bad;
	return applied;
}

#ifndef KB_HOST_TEST
/* ---------- file loading at cmd_init (DOS calls) ---------- */

static char kb_file_buf[8192];
static char kb_msg_buf[320];

static long kb_dos_open(const char *path)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"clr.w %%sp@-\n\t"
		"move.l %[path],%%sp@-\n\t"
		".word 0xff3d\n\t"	/* DOS _OPEN, mode 0 */
		"addq.l #6,%%sp"
		: "=r" (ret)
		: [path] "r" (path)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}

static long kb_dos_read(int handle, void *buf, long len)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.l %[len],%%sp@-\n\t"
		"move.l %[buf],%%sp@-\n\t"
		"move.w %[handle],%%sp@-\n\t"
		".word 0xff3f\n\t"	/* DOS _READ */
		"lea.l 10(%%sp),%%sp"
		: "=r" (ret)
		: [handle] "r" ((short)handle), [buf] "r" (buf),
		  [len] "r" (len)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}

static void kb_dos_close(int handle)
{
	__asm__ __volatile__ (
		"move.w %[handle],%%sp@-\n\t"
		".word 0xff3e\n\t"	/* DOS _CLOSE */
		"addq.l #2,%%sp"
		:
		: [handle] "r" ((short)handle)
		: "d0", "d1", "d2", "a0", "a1", "memory");
}

static char *kb_append_str(char *p, const char *s)
{
	while (*s)
		*p++ = *s++;
	return p;
}

static char *kb_append_int(char *p, int v)
{
	char digits[12];
	int n = 0;
	if (v == 0) {
		*p++ = '0';
		return p;
	}
	if (v < 0) {
		*p++ = '-';
		v = -v;
	}
	while (v > 0) {
		digits[n++] = (char)('0' + (v % 10));
		v /= 10;
	}
	while (n > 0)
		*p++ = digits[--n];
	return p;
}

/* c_load_keybind(path): read the /E definition file and apply
 * it slot-wise over the defaults.  No /E: default assignments.
 * Open/read failure: defaults kept, installation continues.
 * Returns a status line for IOCS _B_PRINT on the GAS side:
 * empty on a clean load (default, or applied with no invalid
 * lines) unless /V; the open-error line and any invalid-line
 * count are always reported. */
const char *c_load_keybind(const char *path)
{
	char *p = kb_msg_buf;
	long handle, n, done = 0;
	int invalid = 0, applied;

	if (!path || !path[0]) {
		if (mofep_verbose)
			p = kb_append_str(p, " Keybind: built-in default\r\n");
		*p = '\0';
		return kb_msg_buf;
	}
	handle = kb_dos_open(path);
	if (handle < 0) {
		p = kb_append_str(p, " KEYBIND: open error (");
		p = kb_append_int(p, (int)handle);
		p = kb_append_str(p, ") path=");
		p = kb_append_str(p, path);
		p = kb_append_str(p, " default kept\r\n");
		*p = '\0';
		return kb_msg_buf;
	}
	while (done < (long)sizeof kb_file_buf) {
		n = kb_dos_read((int)handle, kb_file_buf + done,
				(long)sizeof kb_file_buf - done);
		if (n <= 0)
			break;
		done += n;
	}
	kb_dos_close((int)handle);
	applied = kb_parse_text(kb_file_buf, (int)done, &invalid);
	if (mofep_verbose || invalid > 0) {
		p = kb_append_str(p, " Keybind: ");
		p = kb_append_str(p, path);
		p = kb_append_str(p, " (");
		p = kb_append_int(p, applied);
		p = kb_append_str(p, " applied, ");
		p = kb_append_int(p, invalid);
		p = kb_append_str(p, " invalid)\r\n");
	}
	*p = '\0';
	return kb_msg_buf;
}
#endif /* !KB_HOST_TEST */
