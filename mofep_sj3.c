/* mofep_anthy.c - MoFEP libanthy init (single-source, from gas41;
 * formerly myfep_anthy12.c - libanthy init + test conversion (gas12, from gas11)
 *
 * Called from cmd_init after c_load_dic().  Sets up the malloc arena
 * right after the dictionary buffer (kept resident together with the
 * dictionary via dic_resident_end) and initializes libanthy
 * (no-learn, driver build: file_dic adopts dic_buf directly).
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
#include "sj3anthy.h"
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

const char *c_engine_init(const char *user_path, const char *learn_path)
{
	char *p = msg_buf;
	char euc_in[64], euc_out[256], sjis_out[256];
	struct anthy_conv_stat st;
	struct anthy_segment_stat ss;
	/* SJIS: kanji (hiragana) */
	static const char sjis_in[] = "\x82\xa9\x82\xf1\x82\xb6";

	engine_ready = 0;
	if (!dic_buf) {
		if (mofep_verbose)
			p = append_str(p,
				       " SJ3: no dictionary, skipped\r\n");
		*p = '\0';
		return msg_buf;
	}

	/* Resident area layout in dic_area: sj3 work + segment
	 * cache + malloc arena.  Main dictionary is opened now
	 * and kept open; /U and /L paths are only remembered
	 * (lazy open at first conversion). */
	{
		extern const char *sj3_dic_path;
		extern int sj3_dos_open(const char *);
		extern int sj3_dos_open_rw(const char *, int);
		extern long sj3_dos_seek(int, long, int);
		extern long sj3_dos_read(int, void *, long);
		extern long sj3_dos_write(int, const void *, long);
		extern int sj3_dos_close(int);
		sj3anthy_config cfg;
		long work = sj3anthy_work_size();
		long cache = 12L * 2048;
		char *area = (char *)dic_buf;
		cfg.dict_path = sj3_dic_path;
		cfg.user_dict_path = user_path[0] ? user_path : 0;
		cfg.study_path = learn_path[0] ? learn_path : 0;
		cfg.cache_buf = area + work;
		cfg.cache_size = cache;
		cfg.work_buf = area;
		cfg.work_size = work;
		cfg.open = sj3_dos_open;
		cfg.open_rw = sj3_dos_open_rw;
		cfg.seek = sj3_dos_seek;
		cfg.read = sj3_dos_read;
		cfg.write = sj3_dos_write;
		cfg.close = sj3_dos_close;
		shim_arena_init(area + work + cache, ARENA_SIZE);
		dic_resident_end = area + work + cache + ARENA_SIZE;
		if (sj3anthy_init(&cfg) != 0) {
			p = append_str(p, " SJ3: sj3anthy_init failed");
			p = append_str(p, ")\r\n Memory: work=");
	p = append_long(p, sj3anthy_work_size());
	p = append_str(p, " cache=");
	p = append_long(p, 12L * 2048);
	p = append_str(p, " arena=");
	p = append_long(p, ARENA_SIZE);
	p = append_str(p, " bytes\r\n Arena: size=");
	p = append_long(p, ARENA_SIZE);
	p = append_str(p, " bytes (default), used at boot=");
			p = append_long(p, shim_arena_used());
			p = append_str(p, "\r\n");
			*p = '\0';
			dic_resident_end = 0;
			return msg_buf;
		}
	}
	if (anthy_init() != 0) {
		p = append_str(p, " SJ3: anthy_init failed");
		p = append_str(p, ")\r\n Memory: work=");
	p = append_long(p, sj3anthy_work_size());
	p = append_str(p, " cache=");
	p = append_long(p, 12L * 2048);
	p = append_str(p, " arena=");
	p = append_long(p, ARENA_SIZE);
	p = append_str(p, " bytes\r\n Arena: size=");
	p = append_long(p, ARENA_SIZE);
	p = append_str(p, " bytes (default), used at boot=");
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
		p = append_str(p, " SJ3: create_context failed\r\n");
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
	p = append_str(p, " User dictionary: ");
	p = append_str(p, user_path[0] ? user_path : "none");
	if (user_path[0])
		p = append_str(p, " (lazy open, created if missing)");
	p = append_str(p, "\r\n Learning: ");
	p = append_str(p, learn_path[0] ? learn_path
				       : "none (learning disabled)");
	if (learn_path[0])
		p = append_str(p, " (lazy open, created if missing)");
	p = append_str(p, "\r\n");
	anthy_bridge_sjis_to_euc(sjis_in, euc_in, sizeof euc_in);
	sj3anthy_suppress_lazy(1);
	anthy_set_string(ac, euc_in);
	sj3anthy_suppress_lazy(0);
	anthy_get_stat(ac, &st);
	ss.nr_candidate = 0;
	sjis_out[0] = '\0';
	if (st.nr_segment > 0) {
		anthy_get_segment_stat(ac, 0, &ss);
		anthy_get_segment(ac, 0, 0, euc_out, sizeof euc_out);
		anthy_bridge_euc_to_sjis(euc_out, sjis_out, sizeof sjis_out);
	}

	p = append_str(p, " Test: ");
	p = append_str(p, sjis_in);
	p = append_str(p, " -> ");
	p = append_str(p, sjis_out[0] ? sjis_out : "(none)");
	p = append_str(p, " (seg=");
	p = append_long(p, st.nr_segment);
	p = append_str(p, ", cand=");
	p = append_long(p, ss.nr_candidate);
	p = append_str(p, ")\r\n Memory: work=");
	p = append_long(p, sj3anthy_work_size());
	p = append_str(p, " cache=");
	p = append_long(p, 12L * 2048);
	p = append_str(p, " arena=");
	p = append_long(p, ARENA_SIZE);
	p = append_str(p, " bytes\r\n Arena: size=");
	p = append_long(p, ARENA_SIZE);
	p = append_str(p, " bytes (default), used at boot=");
	p = append_long(p, shim_arena_used());
	p = append_str(p, " fail=");
	p = append_long(p, shim_arena_fail());
	p = append_str(p, " abort=");
	p = append_long(p, shim_abort_count);
	p = append_str(p, "\r\n");
	*p = '\0';
	return msg_buf;
}
