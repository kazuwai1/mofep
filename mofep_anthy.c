/* mofep_anthy.c - MoFEP libanthy init (single-source, from gas41;
 * formerly myfep_anthy12.c - libanthy init + test conversion (gas12, from gas11)
 *
 * Called from cmd_init after c_load_dic().  Sets up the malloc arena
 * right after the dictionary buffer (kept resident together with the
 * dictionary via dic_resident_end) and initializes libanthy
 * (driver build: file_dic adopts dic_buf directly).  The /U user
 * dictionary and /L learning record paths are handed to libanthy
 * here; the files themselves are opened lazily on first conversion,
 * never at install time (drive names may change after install).
 * Returns a status line for IOCS _B_PRINT: empty on success
 * normally; under /V one test conversion SJIS "kanji" -> first
 * candidate is run and reported as the ANTHY test line.
 * Failures are always reported.  With no dictionary the load
 * failure was already reported by c_load_dic(), so the skipped
 * line is /V-only.  On any failure dic_resident_end stays 0 and
 * the driver remains resident with dictionary only / romaji
 * only as before.
 */
#include <anthy/anthy.h>
#include "anthy_bridge.h"
#include "mofep.h"	/* ARENA_SIZE / dic_* / shim_* externs */

/* gas23: 256KB -> 512KB.  A 32-kana sentence alone bumps the
 * arena to ~247KB (run68x harness, 2026-12-21), and with commit
 * history to ~260KB, so the old 256KB arena ran out mid-conversion
 * in a real session: malloc returned NULL, libanthy dereferenced
 * it unchecked (memcpy to NULL reproduced in harness), corrupting
 * low memory -- on hardware the conversion hung with TVRAM
 * attribute corruption (vertical blue lines).  512KB covers a
 * 64-kana sentence (~400KB bump) with margin; conv_start also
 * refuses readings over 128 SJIS bytes (64 kana) as a guard. */
/* ARENA_SIZE is in mofep.h. */

static char msg_buf[768];
anthy_context_t myfep_ac; /* shared with mofep_conv.c */
#define ac myfep_ac
int engine_ready;

static char *append_str(char *p, const char *s)
{
	while (*s)
		*p++ = *s++;
	return p;
}
static char *append_long(char *p, long v)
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
/* append_long with thousands separators (banner proposal v3) */
static char *append_long_comma(char *p, long v)
{
	char digits[12];
	int n = 0, i;
	if (v < 0) {
		*p++ = '-';
		v = -v;
	}
	if (v == 0)
		digits[n++] = '0';
	while (v > 0) {
		digits[n++] = (char)('0' + (v % 10));
		v /= 10;
	}
	for (i = n - 1; i >= 0; i--) {
		*p++ = digits[i];
		if (i > 0 && i % 3 == 0)
			*p++ = ',';
	}
	return p;
}


/* banner proposal v3: User dictionary / Learning role lines.
 * /U is reference-only lazy open; /L journal name inserts '2'
 * before the extension (8-char name: last char replaced). */
static char *append_user_learn(char *p, const char *user_path,
			       const char *learn_path)
{
	if (user_path && user_path[0]) {
		p = append_str(p, " User dictionary: ");
		p = append_str(p, user_path);
		p = append_str(p, " (lazy open)\r\n");
	} else
		p = append_str(p, " User dictionary: none\r\n");
	if (learn_path && learn_path[0]) {
		const char *base = learn_path, *dot = 0, *s;
		int namelen;
		for (s = learn_path; *s; s++) {
			if (*s == '\\' || *s == '/') {
				base = s + 1;
				dot = 0;
			} else if (*s == '.')
				dot = s;
		}
		namelen = (int)((dot ? dot : s) - base);
		p = append_str(p, " Learning: ");
		p = append_str(p, learn_path);
		p = append_str(p, " (journal: ");
		if (namelen >= 8) {
			const char *q;
			for (q = learn_path; q < base + 7; q++)
				*p++ = *q;
			*p++ = '2';
			p = append_str(p, dot ? dot : "");
		} else {
			const char *q;
			for (q = learn_path; q < (dot ? dot : s); q++)
				*p++ = *q;
			*p++ = '2';
			p = append_str(p, dot ? dot : "");
		}
		p = append_str(p, ", lazy open)\r\n");
	} else
		p = append_str(p, " Learning: memory only (not saved)\r\n");
	return p;
}

const char *c_engine_init(const char *user_path, const char *learn_path)
{
	char *p = msg_buf;
	char euc_in[64], euc_out[256], sjis_out[256];
	struct anthy_conv_stat st;
	struct anthy_segment_stat ss;
	/* SJIS: kanji (hiragana) */
	static const char sjis_in[] = "\x82\xa9\x82\xf1\x82\xb6";

	engine_ready = 0;
	if (!dic_buf || dic_size <= 0) {
		if (mofep_verbose) {
			p = append_user_learn(p, user_path, learn_path);
			p = append_str(p,
				       " ANTHY: no dictionary, skipped\r\n");
		}
		*p = '\0';
		return msg_buf;
	}

	/* arena right after dictionary; resident end covers both */
	shim_arena_init((char *)dic_buf + dic_size, ARENA_SIZE);

	/* /U /L paths: remembered by libanthy, opened lazily later.
 * Must be set after the arena exists (strdup) and before
 * anthy_init()/create_context (personality setup reads them).
 * Empty string disables each. */
	anthy_x68k_set_paths(user_path, learn_path);
	dic_resident_end = (char *)dic_buf + dic_size + ARENA_SIZE;

	if (anthy_init() != 0) {
		p = append_str(p, " ANTHY: anthy_init failed");
		p = append_str(p, " arena_used=");
		p = append_long(p, shim_arena_used());
		p = append_str(p, " fail=");
		p = append_long(p, shim_arena_fail());
		p = append_str(p, " abort=");
		p = append_long(p, shim_abort_count);
		p = append_str(p, "\r\n");
		*p = '\0';
		return msg_buf;
	}
	ac = anthy_create_context();
	if (!ac) {
		p = append_str(p, " ANTHY: create_context failed\r\n");
		*p = '\0';
		return msg_buf;
	}
	anthy_context_set_encoding(ac, ANTHY_EUC_JP_ENCODING);
	engine_ready = 1;
	if (!mofep_verbose) {
		/* Normal startup: no test conversion, no line. */
		*p = '\0';
		return msg_buf;
	}
	/* The test conversion runs at install time, when the
	 * drive letters in the /U and /L paths may not mean the
	 * runtime drives yet.  Suppress the lazy open of both
	 * files (and any journal append) so it stays pending
	 * until the first real conversion, like the Canna
	 * build's engine_init_done guard. */
	anthy_x68k_set_lazy_suppress(1);
	anthy_bridge_sjis_to_euc(sjis_in, euc_in, sizeof euc_in);
	anthy_set_string(ac, euc_in);
	anthy_x68k_set_lazy_suppress(0);
	anthy_get_stat(ac, &st);
	ss.nr_candidate = 0;
	sjis_out[0] = '\0';
	if (st.nr_segment > 0) {
		anthy_get_segment_stat(ac, 0, &ss);
		anthy_get_segment(ac, 0, 0, euc_out, sizeof euc_out);
		anthy_bridge_euc_to_sjis(euc_out, sjis_out, sizeof sjis_out);
	}

	p = append_user_learn(p, user_path, learn_path);
	p = append_str(p, " Test: ");
	p = append_str(p, sjis_in);
	p = append_str(p, " -> ");
	p = append_str(p, sjis_out[0] ? sjis_out : "(none)");
	p = append_str(p, " (seg=");
	p = append_long(p, st.nr_segment);
	p = append_str(p, ", cand=");
	p = append_long(p, ss.nr_candidate);
	p = append_str(p, ")\r\n");
	p = append_str(p, " Arena: size=");
	p = append_long_comma(p, ARENA_SIZE);
	p = append_str(p, " bytes (default), used at boot=");
	p = append_long_comma(p, shim_arena_used());
	p = append_str(p, " bytes, fail=");
	p = append_long(p, shim_arena_fail());
	p = append_str(p, ", abort=");
	p = append_long(p, shim_abort_count);
	p = append_str(p, "\r\n");
	*p = '\0';
	return msg_buf;
}
