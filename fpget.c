/*
 * fpget.c - read out the MoFEP FP call trace (debug builds).
 *
 * Usage: fpget.x [clear|noclear] [outfile]
 *   default: noclear, outfile FPLOG.TXT (appended to, so a
 *   previous log is not destroyed; rename it first if a fresh
 *   file is wanted).  "clear" empties the trace ring after a
 *   successful copy, e.g. before starting the application to
 *   be diagnosed.  Run it after leaving SX-WINDOW (or any FP
 *   application); the trace stays in the resident driver.
 *
 * Talks to the driver through _KNJCTRL #42 with a magic first
 * argument (see mofep_fptrace.h).  A normal (non-trace) MoFEP
 * returns 0 there, which fpget reports instead of writing a
 * bogus log.
 */
#include <stdio.h>
#include <string.h>
#include "mofep_fptrace.h"

static struct fp_trace_dump dump;

static long knj5(long fn, long a1, long a2, long a3, long a4, long a5)
{
	long r;
	__asm__ volatile("move.l %6,-(%%sp)\n\tmove.l %5,-(%%sp)\n\t"
		"move.l %4,-(%%sp)\n\tmove.l %3,-(%%sp)\n\t"
		"move.l %2,-(%%sp)\n\tmove.l %1,-(%%sp)\n\t"
		".word 0xff22\n\tlea (24,%%sp),%%sp\n\t"
		"move.l %%d0,%0"
		: "=r"(r)
		: "r"(fn), "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a5)
		: "d0", "memory");
	return r;
}

static const char *func_name(int func)
{
	switch (func) {
	case 1: return "set-mode";
	case 2: return "get-mode";
	case 3: return "set-flash";
	case 4: return "get-flash";
	case 5: return "set-imode";
	case 6: return "get-imode";
	case 7: return "set-fixed";
	case 8: return "get-fixed";
	case 9: return "set-jis";
	case 10: return "get-jis";
	case 11: return "set-learn";
	case 12: return "get-learn";
	case 13: return "str-half-to-full";
	case 14: return "str-full-to-half";
	case 15: return "str-roma-to-katakana";
	case 16: return "str-roma-to-hiragana";
	case 17: return "str-katakana-to-hiragana";
	case 18: return "str-hiragana-to-katakana";
	case 19: return "convert";
	case 20: return "prev-candidate";
	case 21: return "next-candidate";
	case 22: return "prev-block";
	case 23: return "next-block";
	case 24: return "commit-all";
	case 25: return "commit-first";
	case 26: return "accum-add";
	case 27: return "accum-delete";
	case 28: return "dic-open";
	case 29: return "dic-close";
	case 30: return "dic-register";
	case 31: return "dic-delete";
	case 32: return "dic-set-name";
	case 33: return "seg-extend";
	case 34: return "seg-shrink";
	case 35: return "seg-prev";
	case 36: return "seg-next";
	case 37: return "force-katakana";
	case 38: return "force-hiragana";
	case 39: return "force-halfwidth";
	case 40: return "force-fullwidth";
	case 41: return "dic-get-name";
	case 42: return "nop42";
	case 50: return "fp-version";
	case 51: return "dic-version";
	case 52: return "fp-reset";
	case 53: return "realtime-key";
	case 54: return "set-echo";
	case 55: return "get-echo";
	case 56: return "set-echo-fixed";
	case 60: return "accessory-register";
	case 61: return "accessory-delete";
	case 62: return "str-to-mean";
	case 63: return "mean-set-attr";
	default: return "unknown";
	}
}

static int is_sjis_lead(unsigned char c)
{
	return (c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc);
}

static int is_sjis_trail(unsigned char c)
{
	return (c >= 0x40 && c <= 0x7e) || (c >= 0x80 && c <= 0xfc);
}

/* Write the captured bytes as readable SJIS text: valid SJIS
 * pairs and halfwidth kana stay raw, printable ASCII stays
 * raw, everything else is escaped as \xNN.  A hex line is
 * printed alongside, so nothing depends on this rendering. */
static void write_escaped(FILE *fp, const unsigned char *p, int len)
{
	int i = 0;
	fputc('"', fp);
	while (i < len) {
		unsigned char c = p[i];
		if (is_sjis_lead(c) && i + 1 < len &&
		    is_sjis_trail(p[i + 1])) {
			fputc(c, fp);
			fputc(p[i + 1], fp);
			i += 2;
		} else if (c >= 0xa1 && c <= 0xdf) {
			fputc(c, fp);	/* halfwidth kana */
			i++;
		} else if (c >= 0x20 && c < 0x7f && c != '"' &&
			   c != '\\') {
			fputc(c, fp);
			i++;
		} else {
			fprintf(fp, "\\x%02x", c);
			i++;
		}
	}
	fputc('"', fp);
}

static void write_state(FILE *fp, const char *tag,
			const struct fp_trace_state *st)
{
	fprintf(fp, "%s[fixed=%d open=%d active=%d focus=%d "
		"nseg=%d pos=%d kmode=%d knjmode=%d]",
		tag, st->fixed, st->open, st->active, st->focus,
		st->nseg, st->pos, st->kmode, st->knjmode);
}

static const char *dir_name(int dir)
{
	switch (dir) {
	case FP_TRACE_DIR_IN: return "in";
	case FP_TRACE_DIR_OUT: return "out";
	case FP_TRACE_DIR_BIN_IN: return "bin-in";
	case FP_TRACE_DIR_BIN_OUT: return "bin-out";
	default: return "?";
	}
}

static void write_record(FILE *fp, const struct fp_trace_record *rec)
{
	int i;
	fprintf(fp, "#%lu func=%d %s ret=%ld (0x%lx)%s\n",
		rec->seq, rec->func, func_name(rec->func),
		rec->ret, (unsigned long)rec->ret,
		(rec->flags & FP_TRACE_RF_RAWARGS) ?
			" raw-args" : "");
	fprintf(fp, "  args:");
	if (rec->nargs == 0)
		fprintf(fp, " (none)");
	for (i = 0; i < rec->nargs && i < FP_TRACE_ARGS; i++)
		fprintf(fp, " a%d=%ld(0x%lx)", i, rec->args[i],
			(unsigned long)rec->args[i]);
	fprintf(fp, "\n  ");
	write_state(fp, "pre ", &rec->pre);
	fprintf(fp, "\n  ");
	write_state(fp, "post", &rec->post);
	fprintf(fp, "\n");
	if (rec->flags & FP_TRACE_RF_AUX)
		fprintf(fp, "  aux NKOUHO=%d\n", rec->aux);
	for (i = 0; i < FP_TRACE_SLOTS; i++) {
		const struct fp_trace_str *m = &rec->str[i];
		int j;
		if (m->arg < 0)
			continue;
		fprintf(fp, "  str a%d %s len=%d%s%s%s ",
			m->arg, dir_name(m->dir), m->len,
			(m->flags & FP_TRACE_SF_TRUNC) ? " trunc" : "",
			(m->flags & FP_TRACE_SF_NULL) ? " NULL" : "",
			(m->flags & FP_TRACE_SF_INVALID) ?
				" INVALID-PTR" : "");
		write_escaped(fp, rec->text[i], m->len);
		fprintf(fp, "\n    hex:");
		for (j = 0; j < m->len; j++)
			fprintf(fp, " %02x", rec->text[i][j]);
		fprintf(fp, "\n");
	}
}

int main(int argc, char **argv)
{
	const char *outfile = "FPLOG.TXT";
	int clear = 0;
	int i;
	long r;
	FILE *fp;

	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "clear") == 0)
			clear = 1;
		else if (strcmp(argv[i], "noclear") == 0 ||
			 strcmp(argv[i], "no-clear") == 0)
			clear = 0;
		else if (strcmp(argv[i], "-h") == 0 ||
			 strcmp(argv[i], "help") == 0) {
			printf("usage: fpget.x [clear|noclear] "
			       "[outfile]\n"
			       "  default noclear, FPLOG.TXT "
			       "(append)\n");
			return 0;
		} else
			outfile = argv[i];
	}

	r = knj5(42, MOFEP_FP_TRACE_MAGIC, 0,
		 (long)&dump, (long)sizeof dump, 0);
	if (r != MOFEP_FP_TRACE_ACK) {
		printf("fpget: no FP trace driver "
		       "(#42 magic -> %ld, want %ld).\n"
		       "Is a 0.4+fpdebug MoFEP installed?\n",
		       r, MOFEP_FP_TRACE_ACK);
		return 1;
	}
	printf("fpget: total=%lu stored=%lu capacity=%lu "
	       "seq=%lu..%lu dropped=%lu\n",
	       dump.total, dump.stored, dump.capacity,
	       dump.first_seq, dump.last_seq, dump.dropped);

	r = knj5(42, MOFEP_FP_TRACE_MAGIC, clear ? 2 : 1,
		 (long)&dump, (long)sizeof dump, 0);
	if (r != MOFEP_FP_TRACE_ACK) {
		printf("fpget: copy failed (#42 -> %ld)\n", r);
		return 1;
	}

	fp = fopen(outfile, "a");
	if (!fp) {
		printf("fpget: cannot open %s\n", outfile);
		return 1;
	}
	fprintf(fp, "==== fpget: total=%lu stored=%lu capacity=%lu "
		"seq=%lu..%lu dropped=%lu next_seq=%lu clear=%s "
		"====\n",
		dump.total, dump.stored, dump.capacity,
		dump.first_seq, dump.last_seq, dump.dropped,
		dump.next_seq, clear ? "yes" : "no");
	for (i = 0; i < (int)dump.stored; i++)
		write_record(fp, &dump.records[i]);
	fprintf(fp, "==== fpget end: %lu records ====\n",
		dump.stored);
	fclose(fp);
	printf("fpget: wrote %lu records to %s%s\n",
	       dump.stored, outfile,
	       clear ? " (ring cleared)" : " (ring kept)");
	return 0;
}
