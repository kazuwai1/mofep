/* mofep_fptrace.h - FP call trace shared layout (debug builds).
 *
 * Only compiled into the driver with -DMOFEP_FP_TRACE
 * (make FP_TRACE=1).  fpget.c always includes it: it is the
 * readout program for trace builds and detects a normal build
 * by the absence of the magic acknowledgement on #42.
 *
 * Readout protocol (trace builds only), via DOS _KNJCTRL #42
 * which normally takes no argument and returns 0:
 *   args[0] = MOFEP_FP_TRACE_MAGIC
 *   args[1] = op: 0 query, 1 copy, 2 copy+clear, 3 clear only
 *   args[2] = buffer (struct fp_trace_dump *), may be 0 for op 3
 *   args[3] = buffer size in bytes
 *   args[4] = 0 (reserved)
 * Returns MOFEP_FP_TRACE_ACK on success, -1 on a bad request.
 * A normal build ignores the arguments and returns 0, and a
 * normal application calling #42 with no magic is unaffected
 * in both builds.  The magic call itself is not traced.
 */
#ifndef MOFEP_FPTRACE_H
#define MOFEP_FPTRACE_H

#define MOFEP_FP_TRACE_MAGIC 0x4d465054L	/* 'MFPT' */
#define MOFEP_FP_TRACE_ACK   0x46505431L	/* 'FPT1' */

#define FP_TRACE_CAPACITY 1024	/* ring records; sized so a
				 * candidate-list enumeration
				 * (#20-#23 walked to the end
				 * and back) plus polling calls
				 * cannot push the sequence of
				 * interest out.  Lower it here
				 * if resident memory is tight
				 * (164 bytes/record on m68k). */
#define FP_TRACE_STR_MAX  32	/* bytes captured per string slot */
#define FP_TRACE_SLOTS    3	/* string slots per record */
#define FP_TRACE_ARGS     5	/* argument slots recorded */

/* String slot directions. */
#define FP_TRACE_DIR_NONE    0
#define FP_TRACE_DIR_IN      1	/* input string, captured before */
#define FP_TRACE_DIR_OUT     2	/* output string, captured after */
#define FP_TRACE_DIR_BIN_IN  3	/* binary block, captured before */
#define FP_TRACE_DIR_BIN_OUT 4	/* binary block, captured after */

/* String slot flags. */
#define FP_TRACE_SF_TRUNC   0x01	/* no NUL within 32 bytes */
#define FP_TRACE_SF_NULL    0x02	/* pointer was NULL */
#define FP_TRACE_SF_INVALID 0x04	/* pointer outside safe RAM */

/* Record flags. */
#define FP_TRACE_RF_RAWARGS 0x01	/* unknown func: args are raw
					 * stack slots, count unknown */
#define FP_TRACE_RF_AUX     0x02	/* aux valid (#25 NKOUHO) */

/* Driver/FP state snapshot.  fixed = knj_fixed, kmode =
 * work_kmode, knjmode = knj_mode (mofep.S); open/active/
 * focus/nseg/pos are the mofep_fp.c session state. */
struct fp_trace_state {
	short pos;
	signed char fixed;
	signed char open;
	signed char active;
	signed char focus;
	signed char nseg;
	signed char kmode;
	signed char knjmode;
};

struct fp_trace_str {
	signed char arg;	/* argument index, -1 = unused */
	unsigned char dir;	/* FP_TRACE_DIR_* */
	unsigned char len;	/* bytes captured (<= 32) */
	unsigned char flags;	/* FP_TRACE_SF_* */
};

struct fp_trace_record {
	unsigned long seq;	/* 1-based, assigned at call entry */
	short func;
	signed char nargs;	/* known argument count (<= 5) */
	unsigned char flags;	/* FP_TRACE_RF_* */
	long ret;
	long args[FP_TRACE_ARGS];
	short aux;		/* #25: *(short *)NKOUHO after call */
	short aux_pad;
	struct fp_trace_state pre;
	struct fp_trace_state post;
	struct fp_trace_str str[FP_TRACE_SLOTS];
	unsigned char text[FP_TRACE_SLOTS][FP_TRACE_STR_MAX];
};

/* Dump header, followed by `stored` records, oldest first. */
struct fp_trace_dump {
	unsigned long total;	/* calls traced since boot */
	unsigned long stored;	/* records in this dump */
	unsigned long capacity;
	unsigned long record_size;
	unsigned long first_seq;/* seq of first record, 0 if none */
	unsigned long last_seq;	/* seq of last record, 0 if none */
	unsigned long dropped;	/* calls lost to pending overflow */
	unsigned long next_seq;	/* seq the next call will get */
	struct fp_trace_record records[FP_TRACE_CAPACITY];
};

#ifdef MOFEP_FP_TRACE
/* mofep_fptrace.c entry points called from mofep.S (dedicated
 * C stack) around every _KNJCTRL dispatch, and from
 * c_fp_dispatch() for the #42 magic readout. */
void c_fp_trace_pre(long func, const long *args);
void c_fp_trace_post(long ret);
long fp_trace_magic(const long *args);
/* mofep_fp.c fills open/active/focus/nseg/pos. */
void fp_trace_get_state(struct fp_trace_state *st);
#endif

#endif /* MOFEP_FPTRACE_H */
