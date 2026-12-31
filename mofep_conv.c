/* mofep_conv.c - MoFEP conversion state (single-source, from gas41;
 * formerly myfep_conv35.c - gas34 + halfwidth choonpu/vu decode fixes (2026-12-22)
 * Halfwidth choonpu 0xb0 now decodes to ku1/ten28, and
 * halfwidth u (ten 6) + dakuten combines to vu (ten 84);
 * the old check tested ten 5 (small u).  See tests/test_forced.c.
 * (gas34/gas33: input-state romaji undo, 2026-12-21)
 * Actions 21 (converting, focus segment) and 22 (input state)
 * romanize kana to fullwidth uppercase romaji (AIUEO style).
 * libanthy has no romaji special candidate, so the converting
 * side keeps a per-segment override string used for display
 * and commit; candidate movement / resize / other forced
 * conversions clear it.  Sequential operation: romaji then
 * halfwidth (action 12/16) halfwidths the romaji string,
 * matching ASK68K (Ctrl+XF5 then Ctrl+XF4).
 * (gas25: commit-state cleanup; gas22: list ENTER decide;
 *  gas21: candidate list)
 * conv_commit_all also clears conv_reading/conv_edit_len so
 * no stale reading remains after commit (gas25; the GAS side
 * clears edit_len/rom_len/pending_flag -- see myfep_gas25.S).
 * (gas22: list ENTER decide; gas21: candidate list)
 * gas22: ENTER/XF5 in the candidate-list substate only decides
 * the focus segment's candidate and returns to segment display
 * (action 8 returns 0, nothing is sent to the application);
 * ENTER/XF5 in segment display commits all segments as before.
 * Shift+ENTER/Shift+XF5 (commit first segment) is unchanged.
 * gas21: candidate-list display.  The 2nd conversion key
 * (XF3/Space/OPT.2, or Shift+XF3/Shift+Space for previous)
 * enters the list substate: candidates of the focus segment
 * are shown horizontally on the system line, selected one
 * reversed, no numbers (ASK68K number display unconfirmed,
 * numeric direct selection not implemented).  LEFT/RIGHT move
 * one candidate (wrapping), UP/DOWN move by BLOCK (page).
 * ESC cancels conversion, XF1/XF2 segment
 * move / Shift+XF1/XF2 resize / Ctrl+XF2-4 forced conversion
 * leave the list substate.
 * (gas17: busy indicator, no-op resize guard;
 *  gas14: special-candidate labels, input-state forced conv.)
 *
 * Two-state model (input / converting) per keybind_design.md.
 * The GAS side does key decoding and calls c_conv_action() on the
 * dedicated 32KB C stack; all libanthy interaction and the
 * converting-state system-line drawing live here.
 *
 * No DOS calls are issued from here (arena malloc only, via shim).
 * Drawing uses IOCS _B_PUTMES ($2F) directly, same as draw_sysline.
 *
 * Actions (shared with myfep_gas12.S):
 *   0 start        edit=kana SJIS in;  ret 1=converting, 0=failed
 *   1 next cand    ret 1
 *   2 prev cand    ret 1
 *   3 focus prev   ret 1 (clamped at first segment)
 *   4 focus next   ret 1 (clamped at last segment)
 *   5 resize -1    ret 1
 *   6 resize +1    ret 1
 *   7 cancel       edit=reading SJIS out; ret edit length
 *   8 commit all   out=committed SJIS; ret out length
 *                  (in list substate: leave list only, ret 0)
 *   9 commit first out=first segment SJIS, edit=remaining reading;
 *                  ret out length (conv_active stays 1 if segments
 *                  remain, conv_edit_len = remaining edit length)
 *  10 forced hiragana (focus segment, NTH_HIRAGANA_CANDIDATE)
 *  11 forced katakana (focus segment, NTH_KATAKANA_CANDIDATE)
 *  12 forced halfkana (focus segment, NTH_HALFKANA_CANDIDATE)
 *  13 draw         draw converting system line; ret 1
 *  14 forced hiragana in input state: edit transformed in place,
 *                  ret new edit length (works without dictionary)
 *  15 forced katakana in input state (same)
 *  16 forced halfkana in input state (same)
 *  21 forced romaji (focus segment, override string)
 *  22 forced romaji in input state: edit transformed in place
 *  17 list LEFT   previous candidate (list substate only)
 *  18 list UP     previous BLOCK (page)
 *  19 list RIGHT  next candidate
 *  20 list DOWN   next BLOCK (page)
 */
#include <anthy/anthy.h>
#include "anthy_bridge.h"
#include "mofep.h"
#include "mofep_fp.h"	/* ACT_* / EDIT_MAX / MAX_SEG / externs */

extern anthy_context_t myfep_ac; /* libanthy type: kept out of mofep.h */

int conv_active;	/* read/cleared directly from GAS side */
int conv_edit_len;	/* remaining edit length after commit-first */

static void conv_draw_busy(void);

static int conv_nseg;
static int conv_focus;
int conv_list;	/* read from GAS side for keybind state */	/* 1 = candidate-list substate (gas21) */
static int conv_cand[MAX_SEG];	/* >=0 candidate, <0 special */
static char conv_reading[EDIT_MAX + 1];	/* SJIS reading (for cancel) */
/* gas32: per-segment romaji override (empty = use candidate).
 * 64 x 256 = 16KB BSS; folded into .data zero-fill like the
 * rest of BSS, so the .sys file grows by that much. */
static char conv_override[MAX_SEG][EDIT_MAX + 1];
/* gas33: input-state romaji undo.  Romanizing edit_buf in
 * place (action 22) used to be one-way: the kana reading was
 * lost, so Ctrl+XF2 could not bring it back (gas32 real
 * hardware report).  Keep the pre-romaji string and the
 * current romanized form; while edit_buf still matches the
 * romanized form exactly, Ctrl+XF2/XF3 restore the reading
 * (then apply hiragana/katakana), Ctrl+XF5 toggles back to
 * the reading, and Ctrl+XF4 halfwidths the romaji while
 * keeping the reading for a later restore.  Any other edit
 * (typing, BS) makes edit_buf differ from the saved form,
 * so the restore simply stops applying instead of eating
 * the user's newer input. */
static char roma_saved_orig[EDIT_MAX + 1];
static char roma_saved_cur[EDIT_MAX + 1];
static int roma_saved_valid;

static void conv_clear_overrides(void)
{
	int i;
	for (i = 0; i < MAX_SEG; i++)
		conv_override[i][0] = '\0';
}

static int slen(const char *s)
{
	int n = 0;
	while (s[n])
		n++;
	return n;
}

static void scopy(char *dst, const char *src, int max)
{
	int i = 0;
	while (src[i] && i < max) {
		dst[i] = src[i];
		i++;
	}
	dst[i] = '\0';
}

/* fetch segment i candidate c as SJIS into buf; returns length */
static int seg_sjis(int i, int c, char *buf, int bufsize)
{
	char euc[256];
	if (anthy_get_segment(myfep_ac, i, c, euc, sizeof euc) < 0) {
		buf[0] = '\0';
		return 0;
	}
	anthy_bridge_euc_to_sjis(euc, buf, bufsize);
	return slen(buf);
}

/* gas32: display/commit form of a segment: romaji override
 * if present, else the selected anthy candidate.  Reading
 * fetches (NTH_UNCONVERTED_CANDIDATE) use seg_sjis directly
 * so overrides never pollute the reading. */
static int seg_display_sjis(int i, int c, char *buf, int bufsize)
{
	if (i >= 0 && i < MAX_SEG && conv_override[i][0]) {
		scopy(buf, conv_override[i], bufsize - 1);
		return slen(buf);
	}
	return seg_sjis(i, c, buf, bufsize);
}

static int seg_nr_cand(int i)
{
	struct anthy_segment_stat ss;
	if (anthy_get_segment_stat(myfep_ac, i, &ss) != 0)
		return 0;
	return ss.nr_candidate;
}

static void refresh_stat(void)
{
	struct anthy_conv_stat st;
	anthy_get_stat(myfep_ac, &st);
	conv_nseg = st.nr_segment;
	if (conv_nseg > MAX_SEG)
		conv_nseg = MAX_SEG;
	if (conv_focus >= conv_nseg)
		conv_focus = conv_nseg > 0 ? conv_nseg - 1 : 0;
	if (conv_focus < 0)
		conv_focus = 0;
}

static int conv_start(const char *edit)
{
	char euc[512];
	int i;

	conv_list = 0;
	#ifndef CONV_HOST_TEST
	fp_invalidate_conversion();
	#endif
	if (!engine_ready || !myfep_ac || !edit[0])
		return 0;
	/* gas23 guard: arena bump usage grows roughly 6KB per kana
	 * (32 kana ~247KB, 64 kana ~400KB measured in run68x harness);
	 * with the 512KB arena, refuse readings over 128 SJIS bytes
	 * (64 kana) instead of running the arena dry mid-conversion
	 * (malloc NULL is dereferenced unchecked inside libanthy).
	 * Returning 0 makes Space commit the kana as-is and XF3 a
	 * no-op (legacy fallback), so the user can split the input. */
	if (slen(edit) > 128)
		return 0;
	/* anthy_set_string takes seconds to tens of seconds on a
	 * 68000 for long input; show that we are working so the
	 * user does not queue keys whose Shift/Ctrl state would
	 * be sampled stale after we return (gas17). */
	conv_draw_busy();
	scopy(conv_reading, edit, EDIT_MAX);
	anthy_bridge_sjis_to_euc(conv_reading, euc, sizeof euc);
	{
		long fail_before = shim_arena_fail();
		if (anthy_set_string(myfep_ac, euc) != 0)
			return 0;
		/* If the arena still ran dry, libanthy state may be
		 * inconsistent; do not enter converting state.
		 * (Prevention is the length guard + 512KB arena;
		 * this is only a last-resort check.) */
		if (shim_arena_fail() != fail_before)
			return 0;
	}
	conv_focus = 0;
	conv_clear_overrides();
	for (i = 0; i < MAX_SEG; i++)
		conv_cand[i] = 0;
	refresh_stat();
	if (conv_nseg <= 0)
		return 0;
	conv_active = 1;
	return 1;
}

static int conv_commit_all(char *out)
{
	int i, pos = 0;
	char buf[256];

	for (i = 0; i < conv_nseg; i++) {
		int n = seg_display_sjis(i, conv_cand[i], buf, sizeof buf);
		int j;
		for (j = 0; j < n && pos < EDIT_MAX; j++)
			out[pos++] = buf[j];
	}
	out[pos] = '\0';
	/* learning notification (no-learn build: in-memory only,
	 * history save goes through shim fopen which always fails,
	 * so no DOS call is issued) */
	for (i = 0; i < conv_nseg; i++)
		anthy_commit_segment(myfep_ac, i, conv_cand[i]);
	conv_active = 0;
	conv_list = 0;
	conv_nseg = 0;
	conv_reading[0] = '\0';	/* gas25: no stale reading */
	conv_edit_len = 0;
	return pos;
}

static int conv_commit_first(char *edit, char *out)
{
	int n, i, pos;
	char buf[256];
	char remain[EDIT_MAX + 1];

	if (conv_nseg <= 1)
		return conv_commit_all(out);

	n = seg_display_sjis(0, conv_cand[0], out, EDIT_MAX + 1);
	/* remaining reading = unconverted text of segments 1.. */
	pos = 0;
	for (i = 1; i < conv_nseg; i++) {
		int m = seg_sjis(i, NTH_UNCONVERTED_CANDIDATE,
				 buf, sizeof buf);
		int j;
		for (j = 0; j < m && pos < EDIT_MAX; j++)
			remain[pos++] = buf[j];
	}
	remain[pos] = '\0';
	anthy_commit_segment(myfep_ac, 0, conv_cand[0]);

	/* re-convert the remainder as a fresh string */
	scopy(edit, remain, EDIT_MAX);
	conv_edit_len = slen(edit);
	if (!conv_start(edit)) {
		/* remainder failed to convert: stay in input state
		 * with the remaining kana in edit_buf */
		conv_active = 0;
	}
	return n;
}

/* ---------- system-line drawing (IOCS _B_PUTMES) ---------- */

static void putmes(int attr, int x, const char *str, int width)
{
#ifdef CONV_HOST_TEST
	/* host test build (tests/test_forced.c): no IOCS */
	(void)attr; (void)x; (void)str; (void)width;
#else
	register int d0 __asm__ ("d0") = 0x2f;	/* _B_PUTMES */
	register int d1 __asm__ ("d1") = attr;
	register int d2 __asm__ ("d2") = x;
	register int d3 __asm__ ("d3") = 31;
	register int d4 __asm__ ("d4") = width - 1;
	register const char *a1 __asm__ ("a1") = str;
	/* IOCS may clobber callee-saved registers; preserve them
	 * explicitly or the caller's register allocation breaks
	 * (observed in run68x harness: lengths/pointers corrupted). */
	__asm__ __volatile__ (
		"movem.l %%d3-%%d7/%%a2-%%a6,-(%%sp)\n\t"
		"trap #15\n\t"
		"movem.l (%%sp)+,%%d3-%%d7/%%a2-%%a6"
		: "+r" (d0)
		: "r" (d1), "r" (d2), "r" (d3), "r" (d4), "r" (a1)
		: "a0", "cc", "memory");
#endif
}

/* display columns of an SJIS string (2-byte=2, 1-byte=1) */
static int disp_cols(const char *s)
{
	int col = 0;
	while (*s) {
		unsigned char c = (unsigned char)*s;
		if ((c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc)) {
			if (!s[1])
				break;
			s += 2;
			col += 2;
		} else {
			s++;
			col++;
		}
	}
	return col;
}

/* ---------- candidate-list display (gas21) ----------
 * Candidates of the focus segment laid out horizontally in the
 * system-line area right of the "[a] " prefix (columns 5..95),
 * separated by one space, selected candidate reversed.  Pages
 * (BLOCKs) are computed greedily from candidate 0, so page
 * boundaries are deterministic regardless of entry point;
 * the page containing the selection is shown.  A candidate
 * wider than the whole area is truncated (without splitting
 * an SJIS pair).  No candidate numbers are shown: whether
 * ASK68K showed numbers is unconfirmed, and numeric direct
 * selection is not implemented in this stage.  A trailing
 * (n/m) indicator is drawn only if it fits after the page. */
#define LIST_X0 5
#define LIST_W 91	/* columns 5..95 */

static int cand_cols(int c)
{
	static char buf[256];
	int cols;
	seg_sjis(conv_focus, c, buf, sizeof buf);
	cols = disp_cols(buf);
	if (cols > LIST_W)
		cols = LIST_W;
	if (cols <= 0)
		cols = 1;
	return cols;
}

/* page [ *start, *end ) containing candidate sel, out of nr */
static void list_page(int nr, int sel, int *start, int *end)
{
	int ps = 0;
	for (;;) {
		int x = 0, i = ps;
		while (i < nr) {
			int w = cand_cols(i);
			int need = w + (i > ps ? 1 : 0);
			if (i > ps && x + need > LIST_W)
				break;
			x += need;
			i++;
		}
		if (sel < i || i >= nr) {
			*start = ps;
			*end = i;
			return;
		}
		ps = i;
	}
}

/* truncate seg to maxcols display columns; returns columns */
static int trunc_cols(char *seg, int maxcols)
{
	int pos = 0, c2 = 0;
	while (seg[pos]) {
		unsigned char c = (unsigned char)seg[pos];
		int w = ((c >= 0x81 && c <= 0x9f) ||
			 (c >= 0xe0 && c <= 0xfc)) ? 2 : 1;
		if (c2 + w > maxcols)
			break;
		pos += w;
		c2 += w;
	}
	seg[pos] = '\0';
	return c2;
}

static void conv_draw_list(void)
{
	static char line[128];
	static char seg[256];
	int nr = seg_nr_cand(conv_focus);
	int sel = conv_cand[conv_focus];
	int ps, pe, x, i;

	for (i = 0; i < 96; i++)
		line[i] = ' ';
	line[96] = '\0';
	putmes(0x03, 0, line, 96);
	scopy(line, "[\x82\xa0] ", sizeof line - 1);
	putmes(0x0b, 0, line, 5);
	if (nr <= 0 || sel < 0)
		return;
	if (sel >= nr)
		sel = nr - 1;
	list_page(nr, sel, &ps, &pe);
	x = LIST_X0;
	for (i = ps; i < pe; i++) {
		int cols;
		if (i > ps) {
			putmes(0x03, x, " ", 1);
			x++;
		}
		seg_sjis(conv_focus, i, seg, sizeof seg);
		cols = disp_cols(seg);
		if (x + cols > 96)
			cols = trunc_cols(seg, 96 - x);
		if (cols > 0)
			putmes(i == sel ? 0x0b : 0x03, x, seg, cols);
		x += cols > 0 ? cols : 1;
	}
	/* trailing (n/m) indicator if it fits */
	if (x + 8 <= 96) {
		char *p = line;
		char digits[8];
		int nd, v;
		*p++ = ' ';
		*p++ = '(';
		v = sel + 1;
		nd = 0;
		while (v > 0) {
			digits[nd++] = (char)('0' + v % 10);
			v /= 10;
		}
		while (nd > 0)
			*p++ = digits[--nd];
		*p++ = '/';
		v = nr;
		nd = 0;
		while (v > 0) {
			digits[nd++] = (char)('0' + v % 10);
			v /= 10;
		}
		while (nd > 0)
			*p++ = digits[--nd];
		*p++ = ')';
		*p = '\0';
		if (x + slen(line) <= 96)
			putmes(0x03, x, line, slen(line));
	}
}

static void conv_draw_segments(void)
{
	static char line[128];
	static char seg[256];
	int x, i;

	/* clear the line first (white, non-reverse) */
	for (i = 0; i < 96; i++)
		line[i] = ' ';
	line[96] = '\0';
	putmes(0x03, 0, line, 96);

	/* "[a] " prefix, reverse like input state */
	scopy(line, "[\x82\xa0] ", sizeof line - 1);
	putmes(0x0b, 0, line, 5);
	x = 5;

	for (i = 0; i < conv_nseg && x < 96; i++) {
		int cols;
		seg_display_sjis(i, conv_cand[i], seg, sizeof seg);
		cols = disp_cols(seg);
		if (x + cols > 96) {
			/* truncate without splitting an SJIS pair */
			int pos = 0, c2 = 0;
			while (seg[pos]) {
				unsigned char c = (unsigned char)seg[pos];
				int w = ((c >= 0x81 && c <= 0x9f) ||
					 (c >= 0xe0 && c <= 0xfc)) ? 2 : 1;
				if (x + c2 + w > 96)
					break;
				pos += w;
				c2 += w;
			}
			seg[pos] = '\0';
			cols = c2;
		}
		if (cols > 0)
			putmes(i == conv_focus ? 0x0b : 0x03, x, seg, cols);
		x += cols;
	}

	/* trailing candidate indicator " (n/m)" for the focus segment.
	 * Special candidates (forced conversion, negative numbers in
	 * anthy.h) are shown as a label instead: gas13 showed e.g.
	 * "(-2/4)" for katakana, which is meaningless to the user. */
	if (conv_nseg > 0 && x < 88) {
		int nr = seg_nr_cand(conv_focus);
		int cur = conv_cand[conv_focus];
		char *p = line;
		char digits[8];
		int nd;
		if (cur < 0) {
			const char *label;
			switch (cur) {
			case NTH_HIRAGANA_CANDIDATE:
				label = " (\x82\xd0\x82\xe7)";	/* (hira) */
				break;
			case NTH_KATAKANA_CANDIDATE:
				label = " (\x83\x4a\x83\x5e)";	/* (kata) */
				break;
			case NTH_HALFKANA_CANDIDATE:
				label = " (\x94\xbc\x8a\x70)";	/* (hankaku) */
				break;
			case -5:
				label = " (\x83\x8d\x81\x5b\x83\x7d)";
				break;	/* (ro-ma) gas32 */
			case -6:
				label = " (\x94\xbc\x8a\x70)";
				break;	/* (hankaku) after romaji */
			default:
				label = " (\x96\xb3\x95\xcf\x8a\xb7)";
				break;	/* (muhenkan) */
			}
			scopy(line, label, sizeof line - 1);
			putmes(0x03, x, line, disp_cols(line));
			return;
		}
		*p++ = ' ';
		*p++ = '(';
		cur += 1;
		nd = 0;
		if (cur == 0)
			digits[nd++] = '0';
		while (cur > 0) {
			digits[nd++] = (char)('0' + cur % 10);
			cur /= 10;
		}
		while (nd > 0)
			*p++ = digits[--nd];
		*p++ = '/';
		nd = 0;
		if (nr == 0)
			digits[nd++] = '0';
		while (nr > 0) {
			digits[nd++] = (char)('0' + nr % 10);
			nr /= 10;
		}
		while (nd > 0)
			*p++ = digits[--nd];
		*p++ = ')';
		*p = '\0';
		putmes(0x03, x, line, slen(line));
	}
}


static void conv_draw(void)
{
	if (conv_list && conv_cand[conv_focus] >= 0)
		conv_draw_list();
	else
		conv_draw_segments();
}

/* Busy indicator shown while a long libanthy operation runs
 * (conversion start, segment resize, commit-first re-conversion).
 * On MC68000 10MHz a long sentence takes 20s+ (gas13 real-machine
 * check), and segment resize re-segments/re-sorts from the focus
 * segment to the end, so it costs about as much as the initial
 * conversion.  Without this, key presses during the wait look
 * unaccepted; worse, XF keys queued in the keyboard buffer are
 * decoded after we return, when _B_SFTSNS no longer reflects the
 * Shift/Ctrl state at press time, so e.g. a queued Ctrl+XF4 is
 * read as plain XF4 (ignored) and Ctrl+XF5 as plain XF5 (commit).
 * The caller redraws the system line after the action, which
 * replaces this indicator. */
static void conv_draw_busy(void)
{
	static char line[128];
	int i;

	for (i = 0; i < 96; i++)
		line[i] = ' ';
	line[96] = '\0';
	putmes(0x03, 0, line, 96);
	/* "[a] henkan-chu..." in SJIS */
	scopy(line, "[\x82\xa0] \x95\xcf\x8a\xb7\x92\x86...",
	      sizeof line - 1);
	putmes(0x0b, 0, line, disp_cols(line));
}

/* ---------- input-state forced conversion (actions 14-16) ----------
 * Transform the kana in edit_buf in place without libanthy, so it
 * also works with no dictionary.  Hiragana (JIS ku 4) and katakana
 * (ku 5) share ten numbers; halfwidth kana are mapped through the
 * table below (ten 1..83, 0 = no single halfwidth form: voiced /
 * handakuten kana decompose to base + 0xDE / 0xDF, and a few
 * (wa-with-dakuten etc.) stay fullwidth).  Halfwidth input is
 * decoded back (with dakuten combining) so sequential forced
 * conversions (half -> hiragana etc.) work like in converting state.
 * Fullwidth non-kana and ASCII pass through unchanged.
 * On overflow (>255 bytes) the buffer is left unchanged.
 */
static const unsigned char half_of_ten[84] = {
	0,
	0xa7,0xb1,0xa8,0xb2,0xa9,0xb3,0xaa,0xb4,0xab,0xb5, /* 1-10 */
	0xb6,0,0xb7,0,0xb8,0,0xb9,0,0xba,0,               /* 11-20 */
	0xbb,0,0xbc,0,0xbd,0,0xbe,0,0xbf,0,               /* 21-30 */
	0xc0,0,0xc1,0,0xaf,0xc2,0,0xc3,0,0xc4,            /* 31-40 */
	0,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0,0,0xcb,         /* 41-50 */
	0,0,0xcc,0,0,0xcd,0,0,0xce,0,                     /* 51-60 */
	0,0xcf,0xd0,0xd1,0xd2,0xd3,0xac,0xd4,0xad,0xd5,   /* 61-70 */
	0xae,0xd6,0xd7,0xd8,0xd9,0xda,0xdb,0,0xdc,0,      /* 71-80 */
	0,0xa6,0xdd                                       /* 81-83 */
};

static int is_voiced_ten(int ten)
{
	switch (ten) {
	case 12: case 14: case 16: case 18: case 20:
	case 22: case 24: case 26: case 28: case 30:
	case 32: case 34: case 37: case 39: case 41:
	case 48: case 51: case 54: case 57: case 60:
		return 1;
	}
	return 0;
}

static int is_handaku_ten(int ten)
{
	switch (ten) {
	case 49: case 52: case 55: case 58: case 61:
		return 1;
	}
	return 0;
}

/* SJIS 2-byte -> ku/ten (same arithmetic as anthy_bridge) */
static void sjis_ku_ten(unsigned char c, unsigned char t, int *ku, int *ten)
{
	*ku = (c <= 0x9f) ? (c - 0x81) * 2 + 1 : (c - 0xe0) * 2 + 63;
	if (t >= 0x9f) {
		*ku += 1;
		*ten = t - 0x9e;
	} else {
		*ten = t - (t < 0x7f ? 0x3f : 0x40);
	}
}

static int put_sjis(char *dst, int pos, int ku, int ten)
{
	int s1 = (ku <= 62) ? (ku - 1) / 2 + 0x81 : (ku - 63) / 2 + 0xe0;
	int s2 = ((ku & 1) == 0) ? ten + 0x9e
				 : ten + (ten < 0x40 ? 0x3f : 0x40);
	dst[pos++] = (char)s1;
	dst[pos++] = (char)s2;
	return pos;
}

/* halfwidth kana byte -> katakana ten, or 0 if none */
static int ten_of_half(unsigned char c)
{
	int ten;
	for (ten = 1; ten <= 83; ten++)
		if (half_of_ten[ten] == c)
			return ten;
	return 0;
}

/* mode: 0 hiragana, 1 katakana, 2 halfkana.  Returns new length. */
static int forced_input_convert(char *edit, int mode)
{
	static char tmp[EDIT_MAX + 1];
	const unsigned char *s = (const unsigned char *)edit;
	int pos = 0;

	while (*s) {
		unsigned char c = *s;
		int ku = 0, ten = 0;

		if (c == 0xb0) {
			/* halfwidth choonpu: decode to fullwidth
			 * choonpu (ku 1, ten 28); mode 2 maps it
			 * back to 0xb0 below */
			ku = 1;
			ten = 28;
			s++;
		} else if (c >= 0xa1 && c <= 0xdf) {
			/* halfwidth kana: decode to katakana ku/ten,
			 * combining a following dakuten/handakuten */
			ten = ten_of_half(c);
			if (ten) {
				ku = 5;
				s++;
				if (*s == 0xde && is_voiced_ten(ten + 1)) {
					ten++;
					s++;
				} else if (*s == 0xde && ten == 6) {
					ten = 84;	/* vu */
					s++;
				} else if (*s == 0xdf &&
					   is_handaku_ten(ten + 2)) {
					ten += 2;
					s++;
				}
			}
		} else if ((c >= 0x81 && c <= 0x9f) ||
			   (c >= 0xe0 && c <= 0xfc)) {
			if (!s[1])
				break;
			sjis_ku_ten(c, s[1], &ku, &ten);
			s += 2;
		} else {
			/* ASCII / other single byte: pass through */
			if (pos >= EDIT_MAX)
				return slen(edit);
			tmp[pos++] = (char)c;
			s++;
			continue;
		}

		if (!ku) {
			/* unmapped halfwidth (punctuation, stray
			 * dakuten): pass through as-is, except
			 * halfkana mode keeps it too */
			if (pos >= EDIT_MAX)
				return slen(edit);
			tmp[pos++] = (char)c;
			s++;
			continue;
		}

		if (mode == 2) {
			/* gas32: fullwidth alnum -> halfwidth, so
			 * romaji (fullwidth) then halfwidth gives
			 * halfwidth romaji (ASK68K sequential) */
			if (ku == 3 && ((ten >= 16 && ten <= 25) ||
					(ten >= 33 && ten <= 58) ||
					(ten >= 65 && ten <= 90))) {
				if (pos >= EDIT_MAX)
					return slen(edit);
				tmp[pos++] = (char)(ten <= 25
					? '0' + ten - 16
					: ten <= 58 ? 'A' + ten - 33
						    : 'a' + ten - 65);
			} else if (ku == 1 && ten == 1) {
				if (pos >= EDIT_MAX)
					return slen(edit);
				tmp[pos++] = ' ';
			} else if (ku == 1 && ten == 39) {
				if (pos >= EDIT_MAX)
					return slen(edit);
				tmp[pos++] = '\'';
			/* to halfkana */
			} else
			if (ku == 1 && ten == 28) {	/* choonpu */
				if (pos >= EDIT_MAX)
					return slen(edit);
				tmp[pos++] = (char)0xb0;
			} else if ((ku == 4 || ku == 5) && ten <= 83 &&
				   half_of_ten[ten]) {
				if (pos >= EDIT_MAX)
					return slen(edit);
				tmp[pos++] = (char)half_of_ten[ten];
			} else if ((ku == 4 || ku == 5) &&
				   is_voiced_ten(ten)) {
				if (pos + 1 >= EDIT_MAX)
					return slen(edit);
				tmp[pos++] = (char)half_of_ten[ten - 1];
				tmp[pos++] = (char)0xde;
			} else if ((ku == 4 || ku == 5) &&
				   is_handaku_ten(ten)) {
				if (pos + 1 >= EDIT_MAX)
					return slen(edit);
				tmp[pos++] = (char)half_of_ten[ten - 2];
				tmp[pos++] = (char)0xdf;
			} else if ((ku == 4 || ku == 5) && ten == 84) {	/* vu */
				if (pos + 1 >= EDIT_MAX)
					return slen(edit);
				tmp[pos++] = (char)0xb3;
				tmp[pos++] = (char)0xde;
			} else {
				if (pos + 1 >= EDIT_MAX)
					return slen(edit);
				pos = put_sjis(tmp, pos, ku, ten);
			}
		} else {
			/* to hiragana (ku 4) / katakana (ku 5) */
			if ((ku == 4 || ku == 5) && ten <= 86) {
				/* ten 84-86 (vu, small ka/ke) have no
				 * hiragana form in JIS X 0208; keep
				 * katakana (ku 5) even in hiragana
				 * mode.  Forcing ten 84 to ku 4 would
				 * produce the undefined code 82 f2. */
				if (mode == 0 && ten <= 83)
					ku = 4;
				else
					ku = 5;
			}
			if (pos + 1 >= EDIT_MAX)
				return slen(edit);
			pos = put_sjis(tmp, pos, ku, ten);
		}
	}
	tmp[pos] = '\0';
	scopy(edit, tmp, EDIT_MAX);
	return pos;
}

/* ---------- forced romaji conversion (gas32, actions 21/22) ----------
 * Kana (hiragana/katakana/halfwidth) -> fullwidth uppercase
 * romaji, Hepburn style (SHI/CHI/TSU/FU/JI).  Yoon and
 * small-vowel combos, sokuon (double consonant, TCHI for
 * small-tsu + chi), choonpu (repeat previous vowel) and
 * n before a vowel/y (N') are handled.  Kanji and other
 * fullwidth characters pass through; ASCII letters become
 * fullwidth uppercase.  Returns new length, or -1 on
 * overflow (buffer left unchanged). */
static const char *const ten_romaji[87] = {
	0,
	"A","A","I","I","U","U","E","E","O","O",		/* 1-10 */
	"KA","GA","KI","GI","KU","GU","KE","GE","KO","GO",	/* 11-20 */
	"SA","ZA","SHI","JI","SU","ZU","SE","ZE","SO","ZO",	/* 21-30 */
	"TA","DA","CHI","DI",0,"TSU","DU","TE","DE","TO",	/* 31-40 */
	"DO","NA","NI","NU","NE","NO",				/* 41-46 */
	"HA","BA","PA","HI","BI","PI","FU","BU","PU",		/* 47-55 */
	"HE","BE","PE","HO","BO","PO",				/* 56-61 */
	"MA","MI","MU","ME","MO",				/* 62-66 */
	"YA","YA","YU","YU","YO","YO",				/* 67-72 */
	"RA","RI","RU","RE","RO",				/* 73-77 */
	"WA","WA","WI","WE","WO","N","VU","KA","KE"		/* 78-86 */
};

struct roma_token {
	unsigned char ku;	/* 0 = single byte in ascii */
	unsigned char ten;
	unsigned char ascii;
	unsigned char sjis1, sjis2;	/* original bytes if ku>0 */
};

/* Decode SJIS/halfwidth/ASCII into tokens.  Returns count. */
static int roma_decode(const char *edit, struct roma_token *tok, int max)
{
	const unsigned char *s = (const unsigned char *)edit;
	int n = 0;

	while (*s && n < max) {
		unsigned char c = *s;
		tok[n].ku = 0;
		tok[n].ten = 0;
		tok[n].ascii = 0;
		tok[n].sjis1 = c;
		tok[n].sjis2 = 0;
		if (c == 0xb0) {
			/* halfwidth choonpu -> ku 1, ten 28, so
			 * romanize repeats the previous vowel */
			tok[n].ku = 1;
			tok[n].ten = 28;
			s++;
			n++;
		} else if (c >= 0xa1 && c <= 0xdf) {
			int ten = ten_of_half(c);
			if (ten) {
				tok[n].ku = 5;
				tok[n].ten = (unsigned char)ten;
				s++;
				if (*s == 0xde && is_voiced_ten(ten + 1)) {
					tok[n].ten++;
					s++;
				} else if (*s == 0xde && ten == 6) {
					tok[n].ten = 84;	/* vu */
					s++;
				} else if (*s == 0xdf &&
					   is_handaku_ten(ten + 2)) {
					tok[n].ten += 2;
					s++;
				}
				n++;
				continue;
			}
			tok[n].ascii = c;
			s++;
			n++;
		} else if ((c >= 0x81 && c <= 0x9f) ||
			   (c >= 0xe0 && c <= 0xfc)) {
			int ku, ten;
			if (!s[1])
				break;
			sjis_ku_ten(c, s[1], &ku, &ten);
			tok[n].ku = (unsigned char)ku;
			tok[n].ten = (unsigned char)ten;
			tok[n].sjis2 = s[1];
			s += 2;
			n++;
		} else {
			tok[n].ascii = c;
			s++;
			n++;
		}
	}
	return n;
}

static int roma_is_kana(const struct roma_token *t)
{
	return (t->ku == 4 || t->ku == 5) && t->ten >= 1 && t->ten <= 86;
}

/* Romaji for the syllable at tok[i] (kana only), into buf
 * (ASCII, NUL-terminated).  Returns tokens consumed (1 or 2
 * with a following small ya/yu/yo or small vowel), or 0 if
 * tok[i] is sokuon / not kana. */
static int roma_syllable(const struct roma_token *tok, int n, int i,
			 char *buf)
{
	const char *base;
	int len, j;

	if (i >= n || !roma_is_kana(&tok[i]) || tok[i].ten == 35)
		return 0;
	base = ten_romaji[tok[i].ten];
	if (!base)
		return 0;
	len = slen(base);
	for (j = 0; j < len; j++)
		buf[j] = base[j];
	buf[len] = '\0';

	if (i + 1 < n && roma_is_kana(&tok[i + 1])) {
		int t2 = tok[i + 1].ten;
		/* yoon: small ya/yu/yo after an i-ending syllable */
		if ((t2 == 67 || t2 == 69 || t2 == 71) &&
		    len >= 2 && buf[len - 1] == 'I') {
			char yv = t2 == 67 ? 'A' : t2 == 69 ? 'U' : 'O';
			if (len >= 3 && buf[len - 2] == 'H') {
				/* SHI->SHA, CHI->CHA */
				buf[len - 1] = yv;
			} else if (len == 2 && buf[0] == 'J') {
				/* JI->JA */
				buf[1] = yv;
			} else {
				buf[len - 1] = 'Y';
				buf[len] = yv;
				buf[len + 1] = '\0';
			}
			return 2;
		}
		/* small vowel combo: FU+A=FA, TE+I=TI, etc. */
		if ((t2 == 1 || t2 == 3 || t2 == 5 || t2 == 7 ||
		     t2 == 9) && len >= 2) {
			char v = "AIUEO"[(t2 - 1) / 2];
			if (len >= 3 && buf[len - 2] == 'H')
				buf[len - 1] = v;	/* SHI+E=SHE */
			else if (len == 2 && buf[0] == 'J')
				buf[1] = v;		/* JI+E=JE */
			else
				buf[len - 1] = v;
			return 2;
		}
	}
	return 1;
}

static int romanize_edit(char *edit)
{
	static char tmp[EDIT_MAX + 1];
	static struct roma_token tok[EDIT_MAX];
	char syl[8];
	int n = roma_decode(edit, tok, EDIT_MAX);
	int pos = 0, i = 0;
	int last_vowel = 0;	/* ASCII vowel of previous syllable */

#define ROMA_PUT2(b1, b2) do { \
		if (pos + 1 >= EDIT_MAX) return -1; \
		tmp[pos++] = (char)(b1); tmp[pos++] = (char)(b2); \
	} while (0)
#define ROMA_PUT1(b) do { \
		if (pos >= EDIT_MAX) return -1; \
		tmp[pos++] = (char)(b); \
	} while (0)
	/* fullwidth uppercase letter for ASCII A-Z */
#define ROMA_LETTER(c) ROMA_PUT2(0x82, 0x60 + ((c) - 'A'))

	while (i < n) {
		struct roma_token *t = &tok[i];
		int used, j, len;

		if (roma_is_kana(t) && t->ten == 35) {
			/* sokuon: double next consonant */
			used = roma_syllable(tok, n, i + 1, syl);
			if (used && syl[0] != 'A' && syl[0] != 'I' &&
			    syl[0] != 'U' && syl[0] != 'E' &&
			    syl[0] != 'O' && syl[0] != 'N') {
				if (syl[0] == 'C' && syl[1] == 'H')
					ROMA_LETTER('T');	/* TCHI */
				else
					ROMA_LETTER(syl[0]);
			}
			i++;
			continue;
		}
		if (t->ku == 1 && t->ten == 28) {
			/* choonpu: repeat previous vowel */
			if (last_vowel)
				ROMA_LETTER(last_vowel);
			else
				ROMA_PUT2(0x81, 0x5b);	/* choonpu */
			i++;
			continue;
		}
		used = roma_syllable(tok, n, i, syl);
		if (used) {
			len = slen(syl);
			for (j = 0; j < len; j++)
				ROMA_LETTER(syl[j]);
			/* n before vowel/y: N' */
			if (t->ten == 83 && i + 1 < n &&
			    roma_is_kana(&tok[i + 1])) {
				int t2 = tok[i + 1].ten;
				if ((t2 >= 1 && t2 <= 10) ||
				    t2 == 67 || t2 == 68 || t2 == 69 ||
				    t2 == 70 || t2 == 71 || t2 == 72)
					ROMA_PUT2(0x81, 0x66);	/* ' */
			}
			last_vowel = 0;
			for (j = len - 1; j >= 0; j--) {
				char c = syl[j];
				if (c == 'A' || c == 'I' || c == 'U' ||
				    c == 'E' || c == 'O') {
					last_vowel = c;
					break;
				}
			}
			i += used;
			continue;
		}
		/* non-kana: pass through, ASCII letters/digits
		 * become fullwidth uppercase/digits */
		if (t->ku) {
			ROMA_PUT2(t->sjis1, t->sjis2);
			last_vowel = 0;
		} else if (t->ascii >= 'a' && t->ascii <= 'z') {
			ROMA_LETTER(t->ascii - 0x20);
			last_vowel = 0;
		} else if (t->ascii >= 'A' && t->ascii <= 'Z') {
			ROMA_LETTER(t->ascii);
			last_vowel = 0;
		} else if (t->ascii >= '0' && t->ascii <= '9') {
			ROMA_PUT2(0x82, 0x4f + (t->ascii - '0'));
			last_vowel = 0;
		} else if (t->ascii == ' ') {
			ROMA_PUT2(0x81, 0x40);	/* fullwidth space */
			last_vowel = 0;
		} else {
			ROMA_PUT1(t->ascii);
			last_vowel = 0;
		}
		i++;
	}
	tmp[pos] = '\0';
	scopy(edit, tmp, EDIT_MAX);
	return pos;
#undef ROMA_PUT2
#undef ROMA_PUT1
#undef ROMA_LETTER
}


/* gas33: input-state forced conversions (actions 14-16, 22)
 * with romaji undo; see roma_saved_* above. */
static int seq_equal(const char *a, const char *b)
{
	int i = 0;
	while (a[i] && a[i] == b[i])
		i++;
	return a[i] == b[i];
}

static int forced_input_action(int action, char *edit)
{
	if (roma_saved_valid && seq_equal(edit, roma_saved_cur)) {
		if (action == ACT_INPUT_ROMAJI) {
			/* Ctrl+XF5 again: toggle back to kana */
			scopy(edit, roma_saved_orig, EDIT_MAX);
			roma_saved_valid = 0;
			return slen(edit);
		}
		if (action == ACT_INPUT_HALFWIDTH) {
			/* romaji -> halfwidth romaji, reading
			 * kept so Ctrl+XF2 can still restore */
			int r = forced_input_convert(edit, 2);
			scopy(roma_saved_cur, edit, EDIT_MAX);
			return r;
		}
		/* Ctrl+XF2/XF3: restore the reading, then apply
		 * hiragana/katakana to it */
		scopy(edit, roma_saved_orig, EDIT_MAX);
		roma_saved_valid = 0;
		return forced_input_convert(edit, action == ACT_INPUT_HIRAGANA ? 0 : 1);
	}
	roma_saved_valid = 0;
	if (action == ACT_INPUT_ROMAJI) {
		int r;
		scopy(roma_saved_orig, edit, EDIT_MAX);
		r = romanize_edit(edit);
		if (r < 0)
			return slen(edit);	/* overflow: unchanged */
		scopy(roma_saved_cur, edit, EDIT_MAX);
		roma_saved_valid = 1;
		return r;
	}
	return forced_input_convert(edit,
				    action == ACT_INPUT_HIRAGANA ? 0 :
				    action == ACT_INPUT_KATAKANA ? 1 : 2);
}

int c_conv_action(int action, char *edit, char *out)
{
	int nr, i;

	switch (action) {
	case ACT_START:
		return conv_start(edit);
	case ACT_INPUT_HIRAGANA:	/* input-state forced hiragana */
	case ACT_INPUT_KATAKANA:	/* input-state forced katakana */
	case ACT_INPUT_HALFWIDTH:	/* input-state forced halfkana */
	case ACT_INPUT_ROMAJI:	/* input-state forced romaji (gas32) */
		return forced_input_action(action, edit);
	case ACT_REDRAW:
		if (conv_active)
			conv_draw();
		return conv_active;
	}
	if (!conv_active)
		return 0;

	switch (action) {
	case ACT_NEXT_CANDIDATE:	/* next candidate; 2nd conversion key enters list */
		nr = seg_nr_cand(conv_focus);
		if (nr > 0) {
			conv_override[conv_focus][0] = '\0';
			conv_list = 1;
			if (conv_cand[conv_focus] < 0)
				conv_cand[conv_focus] = 0;
			else
				conv_cand[conv_focus] =
					(conv_cand[conv_focus] + 1) % nr;
		}
		return 1;
	case ACT_PREV_CANDIDATE:	/* previous candidate; also enters list */
		nr = seg_nr_cand(conv_focus);
		if (nr > 0) {
			conv_override[conv_focus][0] = '\0';
			conv_list = 1;
			if (conv_cand[conv_focus] <= 0)
				conv_cand[conv_focus] = nr - 1;
			else
				conv_cand[conv_focus]--;
		}
		return 1;
	case ACT_FOCUS_PREV:	/* focus previous segment (leaves list) */
		conv_list = 0;
		if (conv_focus > 0)
			conv_focus--;
		return 1;
	case ACT_FOCUS_NEXT:	/* focus next segment (leaves list) */
		conv_list = 0;
		if (conv_focus < conv_nseg - 1)
			conv_focus++;
		return 1;
	case ACT_RESIZE_SHRINK:	/* resize shorter (leaves list) */
	case ACT_RESIZE_EXTEND:	/* resize longer (leaves list) */
		/* No-op guard (gas17): anthy itself returns early
		 * when the focus segment cannot shrink (length 1)
		 * or grow (last segment), but we used to reset all
		 * candidate selections to the first candidate
		 * anyway, so a mistaken Shift+XF1/XF2 silently
		 * lost the user's candidate choices. */
		if (action == ACT_RESIZE_EXTEND && conv_focus >= conv_nseg - 1)
			return 1;
		if (action == ACT_RESIZE_SHRINK) {
			struct anthy_segment_stat ss;
			if (anthy_get_segment_stat(myfep_ac, conv_focus,
						   &ss) == 0 &&
			    ss.seg_len <= 1)
				return 1;
		}
		conv_list = 0;
		conv_clear_overrides();
		conv_draw_busy();
		anthy_resize_segment(myfep_ac, conv_focus,
				     action == ACT_RESIZE_SHRINK ? -1 : 1);
		for (i = 0; i < MAX_SEG; i++)
			conv_cand[i] = 0;
		refresh_stat();
		return 1;
	case ACT_CANCEL:	/* cancel: back to kana input (also from list) */
		conv_clear_overrides();
		scopy(edit, conv_reading, EDIT_MAX);
		conv_active = 0;
		conv_list = 0;
		conv_nseg = 0;
		return slen(edit);
	case ACT_COMMIT_ALL:	/* commit all; in the candidate-list substate
			 * ENTER/XF5 only decides the focus segment's
			 * candidate and returns to segment display
			 * (gas22, Yasue: sending the whole string to
			 * the application from the list feels wrong).
			 * Returning 0 makes both GAS paths loop back
			 * and redraw the segment display; nothing is
			 * sent to the application.  ENTER/XF5 in
			 * segment display commits all as before. */
		if (conv_list) {
			conv_list = 0;
			return 0;
		}
		return conv_commit_all(out);
	case ACT_COMMIT_FIRST:	/* commit first segment only */
		return conv_commit_first(edit, out);
	case ACT_FORCE_HIRAGANA:	/* forced conversion leaves list (special
			 * candidate is not part of the list) */
	case ACT_FORCE_KATAKANA:
	case ACT_FORCE_HALFWIDTH:
		conv_list = 0;
		if (conv_override[conv_focus][0] && action == ACT_FORCE_HALFWIDTH) {
			/* romaji then halfwidth: halfwidth the
			 * romaji override itself (ASK68K
			 * sequential conversion, gas32) */
			forced_input_convert(conv_override[conv_focus], 2);
			conv_cand[conv_focus] = -6;
			return 1;
		}
		conv_override[conv_focus][0] = '\0';
		conv_cand[conv_focus] =
			action == ACT_FORCE_HIRAGANA ? NTH_HIRAGANA_CANDIDATE :
			action == ACT_FORCE_KATAKANA ? NTH_KATAKANA_CANDIDATE :
				       NTH_HALFKANA_CANDIDATE;
		return 1;
	case ACT_FORCE_ROMAJI:	/* forced romaji, focus segment (gas32):
			 * romanize the segment reading into the
			 * override string (libanthy has no romaji
			 * special candidate) */
		{
			char buf[EDIT_MAX + 1];
			conv_list = 0;
			seg_sjis(conv_focus, NTH_UNCONVERTED_CANDIDATE,
				 buf, sizeof buf);
			if (romanize_edit(buf) >= 0) {
				scopy(conv_override[conv_focus], buf,
				      EDIT_MAX);
				conv_cand[conv_focus] = -5;
			}
			return 1;
		}
	case ACT_LIST_PREV:	/* list LEFT: previous candidate, wrapping */
	case ACT_LIST_NEXT:	/* list RIGHT: next candidate, wrapping */
		if (!conv_list)
			return 1;
		nr = seg_nr_cand(conv_focus);
		if (nr > 0) {
			int sel = conv_cand[conv_focus];
			if (sel < 0)
				sel = 0;
			else if (action == ACT_LIST_PREV)
				sel = sel > 0 ? sel - 1 : nr - 1;
			else
				sel = (sel + 1) % nr;
			conv_cand[conv_focus] = sel;
		}
		return 1;
	case ACT_LIST_PREV_PAGE:	/* list UP: previous BLOCK */
	case ACT_LIST_NEXT_PAGE:	/* list DOWN: next BLOCK */
		if (!conv_list)
			return 1;
		nr = seg_nr_cand(conv_focus);
		if (nr > 0) {
			int sel = conv_cand[conv_focus];
			int ps, pe;
			if (sel < 0 || sel >= nr)
				sel = 0;
			list_page(nr, sel, &ps, &pe);
			if (action == ACT_LIST_NEXT_PAGE) {
				/* first candidate of next page,
				 * wrapping to the first page */
				sel = pe < nr ? pe : 0;
			} else if (ps > 0) {
				int s2, e2;
				list_page(nr, ps - 1, &s2, &e2);
				sel = s2;
			} else {
				/* wrap to first candidate of
				 * the last page */
				int s2, e2;
				list_page(nr, nr - 1, &s2, &e2);
				sel = s2;
			}
			conv_cand[conv_focus] = sel;
		}
		return 1;
	}
	return 0;
}

/* ---------- FP engine adapter (mofep_fp.c) ---------- */

static int fp_map_cand(int cand)
{
	switch (cand) {
	case FP_CAND_UNCONVERTED: return NTH_UNCONVERTED_CANDIDATE;
	case FP_CAND_HIRAGANA:    return NTH_HIRAGANA_CANDIDATE;
	case FP_CAND_KATAKANA:    return NTH_KATAKANA_CANDIDATE;
	case FP_CAND_HALFKANA:    return NTH_HALFKANA_CANDIDATE;
	default:                  return cand;
	}
}

int fp_engine_set_string(const char *sjis_reading)
{
	char euc[512];
	long fail_before;
	if (!engine_ready || !myfep_ac || !sjis_reading ||
	    !sjis_reading[0] || slen(sjis_reading) > 128)
		return -1;
	anthy_bridge_sjis_to_euc(sjis_reading, euc, sizeof euc);
	fail_before = shim_arena_fail();
	if (anthy_set_string(myfep_ac, euc) != 0)
		return -1;
	if (shim_arena_fail() != fail_before)
		return -1;
	return 0;
}

int fp_engine_nr_segment(void)
{
	struct anthy_conv_stat st;
	if (!engine_ready || !myfep_ac)
		return 0;
	anthy_get_stat(myfep_ac, &st);
	return st.nr_segment;
}

int fp_engine_nr_candidate(int seg)
{
	return seg_nr_cand(seg);
}

int fp_engine_seg_len(int seg)
{
	struct anthy_segment_stat ss;
	if (!engine_ready || !myfep_ac ||
	    anthy_get_segment_stat(myfep_ac, seg, &ss) != 0)
		return 0;
	return ss.seg_len;
}

int fp_engine_get_segment(int seg, int cand, char *buf, int bufsize)
{
	if (!engine_ready || !myfep_ac || !buf || bufsize <= 0)
		return -1;
	return seg_sjis(seg, fp_map_cand(cand), buf, bufsize);
}

int fp_engine_resize(int seg, int delta)
{
	int before_len, before_nseg;
	if (!engine_ready || !myfep_ac)
		return 0;
	before_len = fp_engine_seg_len(seg);
	before_nseg = fp_engine_nr_segment();
	if (delta < 0 && before_len <= 1)
		return 0;
	if (delta > 0 && seg >= before_nseg - 1)
		return 0;
	anthy_resize_segment(myfep_ac, seg, delta);
	return fp_engine_seg_len(seg) != before_len ||
	       fp_engine_nr_segment() != before_nseg;
}

void fp_engine_commit_all(const int *cand, int nseg)
{
	int i;
	if (!engine_ready || !myfep_ac)
		return;
	for (i = 0; i < nseg; i++)
		anthy_commit_segment(myfep_ac, i, fp_map_cand(cand[i]));
}

void fp_engine_cancel(void)
{
	/* libanthy context is replaced by the next set_string */
}
