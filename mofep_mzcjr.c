/* mofep_mzcjr.c - MoFEP/M (Mzcjr) engine init.
 *
 * Called from cmd_init after c_load_dic().  Sets up the resident
 * area in dic_area as libmzcjr work buffer (mzcjr_work_size(),
 * 141,400 bytes with the default configuration: connection
 * matrix, bucket index, 32KB bucket cache, user-dictionary and
 * learning tables, conversion workspace) followed by the small
 * malloc arena the shim provides for safety (libmzcjr itself
 * does not malloc; ARENA_SIZE is 16KB in this build, as in the
 * sj3 build).  dic_resident_end keeps work + arena resident.
 *
 * The main dictionary (/D, MZCJR.DIC) is opened here at
 * installation time and kept open.  The user dictionary
 * (/U, MUSERDIC.TXT) and learning file (/L, MLEARN.DAT) paths
 * are only remembered; libmzcjr opens them lazily at first
 * conversion, so they may use post-drive-rename drive names.
 * The /V test conversion runs with lazy opening suppressed so
 * it never touches those paths at installation time.
 *
 * Strings are Shift_JIS throughout: libmzcjr is SJIS-native, so
 * unlike the sj3 build no EUC-JP bridge conversion happens
 * (mofep_shim_mzcjr.c provides identity bridge functions for
 * the shared mofep_conv.c).
 *
 * Returns a status line for IOCS _B_PRINT: empty on success
 * normally; under /V the User dictionary / Learning / Test /
 * Memory lines are reported.  Failures are always reported and
 * leave dic_resident_end = 0 (romaji-only residence).
 */
#include <anthy/anthy.h>
#include "mzcjr.h"
#include "mofep.h"	/* ARENA_SIZE / dic_* / shim_* externs */

static char msg_buf[1024];
anthy_context_t myfep_ac; /* shared with mofep_conv.c */
#define ac myfep_ac
int engine_ready;

extern const char *mzcjr_dic_path;
extern int mzcjr_dos_open(const char *);
extern int mzcjr_dos_open_rw(const char *, int);
extern long mzcjr_dos_seek(int, long, int);
extern long mzcjr_dos_read(int, void *, long);
extern long mzcjr_dos_write(int, const void *, long);
extern int mzcjr_dos_close(int);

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

/* Memory / Arena lines shared by the failure and /V paths.
 * The 32KB bucket cache is inside the work buffer, not separate
 * resident memory, and is shown as such. */
static char *append_memory(char *p)
{
	p = append_str(p, " Memory: work=");
	p = append_long(p, mzcjr_work_size());
	p = append_str(p, " (incl. cache=");
	p = append_long(p, 32L * 1024);
	p = append_str(p, ") arena=");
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
	return p;
}

/* Lazy-open state note for the /U and /L lines.  At installation
 * time the state is normally PENDING; FAILED can only appear if
 * a lazy open was already attempted, and is shown explicitly
 * instead of continuing silently. */
static char *append_lazy_state(char *p, int state)
{
	if (state == MZCJR_LAZY_OPEN_FAILED)
		return append_str(p, " (lazy open FAILED)");
	if (state == MZCJR_LAZY_LOADED)
		return append_str(p, " (loaded)");
	return append_str(p, " (lazy open, created if missing)");
}

const char *c_engine_init(const char *user_path, const char *learn_path)
{
	char *p = msg_buf;
	char sjis_out[256];
	struct anthy_conv_stat st;
	struct anthy_segment_stat ss;
	mzcjr_stats_t stats;
	/* SJIS: kanji (hiragana) */
	static const char sjis_in[] = "\x82\xa9\x82\xf1\x82\xb6";

	engine_ready = 0;
	if (!dic_buf) {
		if (mofep_verbose)
			p = append_str(p,
				       " MZCJR: no dictionary, skipped\r\n");
		*p = '\0';
		return msg_buf;
	}

	{
		mzcjr_config cfg;
		long work = mzcjr_work_size();
		char *area = (char *)dic_buf;
		cfg.dict_path = mzcjr_dic_path;
		cfg.user_dict_path = user_path[0] ? user_path : 0;
		cfg.study_path = learn_path[0] ? learn_path : 0;
		cfg.work_buf = area;
		cfg.work_size = work;
		cfg.open = mzcjr_dos_open;
		cfg.open_rw = mzcjr_dos_open_rw;
		cfg.seek = mzcjr_dos_seek;
		cfg.read = mzcjr_dos_read;
		cfg.write = mzcjr_dos_write;
		cfg.close = mzcjr_dos_close;
		shim_arena_init(area + work, ARENA_SIZE);
		dic_resident_end = area + work + ARENA_SIZE;
		if (mzcjr_init(&cfg) != 0) {
			p = append_str(p, " MZCJR: mzcjr_init failed\r\n");
			p = append_memory(p);
			*p = '\0';
			dic_resident_end = 0;
			return msg_buf;
		}
	}
	if (anthy_init() != 0) {
		p = append_str(p, " MZCJR: anthy_init failed\r\n");
		p = append_memory(p);
		*p = '\0';
		dic_resident_end = 0;
		return msg_buf;
	}
	ac = anthy_create_context();
	if (!ac) {
		p = append_str(p, " MZCJR: create_context failed\r\n");
		*p = '\0';
		dic_resident_end = 0;
		return msg_buf;
	}
	anthy_context_set_encoding(ac, ANTHY_SJIS_ENCODING);
	engine_ready = 1;
	if (!mofep_verbose) {
		/* Normal startup: no test conversion, no line. */
		*p = '\0';
		return msg_buf;
	}

	/* Test conversion first (lazy opening suppressed), so the
	 * state lines below reflect the post-test state. */
	mzcjr_suppress_lazy(1);
	anthy_set_string(ac, sjis_in);
	mzcjr_suppress_lazy(0);
	anthy_get_stat(ac, &st);
	ss.nr_candidate = 0;
	sjis_out[0] = '\0';
	if (st.nr_segment > 0) {
		anthy_get_segment_stat(ac, 0, &ss);
		anthy_get_segment(ac, 0, 0, sjis_out, sizeof sjis_out);
	}
	mzcjr_stats(&stats);

	p = append_str(p, " User dictionary: ");
	p = append_str(p, user_path[0] ? user_path : "none");
	if (user_path[0]) {
		p = append_lazy_state(p, stats.user_dict_state);
		if (stats.user_dict_truncated)
			p = append_str(p, " (truncated: table full)");
	}
	p = append_str(p, "\r\n Learning: ");
	p = append_str(p, learn_path[0] ? learn_path
					: "none (learning disabled)");
	if (learn_path[0])
		p = append_lazy_state(p, stats.study_state);
	p = append_str(p, "\r\n Test: ");
	p = append_str(p, sjis_in);
	p = append_str(p, " -> ");
	p = append_str(p, sjis_out[0] ? sjis_out : "(none)");
	p = append_str(p, " (seg=");
	p = append_long(p, st.nr_segment);
	p = append_str(p, ", cand=");
	p = append_long(p, ss.nr_candidate);
	p = append_str(p, ")\r\n");
	p = append_memory(p);
	*p = '\0';
	return msg_buf;
}
