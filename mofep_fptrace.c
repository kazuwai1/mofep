/* mofep_fptrace.c - FP call (_KNJCTRL) trace ring, debug only.
 *
 * Compiled only with -DMOFEP_FP_TRACE (make FP_TRACE=1); the
 * Makefile does not even add this file to a normal build.
 * mofep.S calls c_fp_trace_pre()/c_fp_trace_post() around the
 * whole knjctrl_probe dispatch, so every func (#1-#63 and
 * unknown values) is recorded, including the GAS-handled
 * #1-#12/#50 and unsupported calls.  Recording does no screen
 * output and no DOS/IOCS call; it only copies bounded data
 * into a resident ring buffer.  Readout is fpget.x via the
 * #42 magic protocol in mofep_fptrace.h.
 */
#include "mofep_fptrace.h"

extern long knj_fixed;	/* mofep.S */
extern long knj_mode;	/* mofep.S (exported in trace builds) */
extern long work_kmode;	/* mofep.S (exported in trace builds) */

#define FP_TRACE_PENDING 8

struct fp_trace_pending {
	struct fp_trace_record rec;
	unsigned char suppress;	/* #42 magic readout: do not record */
};

static struct fp_trace_record trace_ring[FP_TRACE_CAPACITY];
static struct fp_trace_pending trace_pending[FP_TRACE_PENDING];
static int trace_head;		/* next ring slot to write */
static int trace_stored;	/* records currently in the ring */
static int trace_depth;		/* pending (entered, not exited) */
static int trace_overflow;	/* pending frames beyond the stack */
static unsigned long trace_total;
static unsigned long trace_next_seq = 1;
static unsigned long trace_dropped;

/* Known argument counts from fpcall.txt.  Unknown funcs get
 * all five stack slots recorded raw (the caller may have
 * pushed fewer; the slots are still readable stack memory,
 * which is what an application/ASK mismatch would show). */
static int trace_nargs(long func, int *raw)
{
	*raw = 0;
	switch (func) {
	case 2: case 4: case 6: case 8: case 10: case 12:
	case 28: case 29: case 42: case 50: case 51: case 53:
	case 55:
		return 0;
	case 1: case 3: case 5: case 7: case 9: case 11:
	case 24: case 52: case 54: case 56: case 60: case 61:
		return 1;
	case 13: case 14: case 15: case 16: case 17: case 18:
	case 20: case 21: case 22: case 23: case 32:
	case 33: case 34: case 35: case 36: case 37: case 38:
	case 39: case 40: case 41:
		return 2;
	case 19: case 26: case 27: case 62: case 63:
		return 3;
	case 30: case 31:
		return 4;
	case 25:
		return 5;
	default:
		*raw = 1;
		return FP_TRACE_ARGS;
	}
}

/* Which pointer arguments to capture, and when.  Input strings
 * are taken before the call, output buffers after it, so the
 * log shows what the application passed and what it got back.
 * Unknown funcs capture nothing: their arguments are never
 * dereferenced. */
static void trace_slots(long func, struct fp_trace_record *rec)
{
	int n = 0;
#define SLOT(a, d) do { \
		if (n < FP_TRACE_SLOTS) { \
			rec->str[n].arg = (a); \
			rec->str[n].dir = (d); \
			n++; \
		} \
	} while (0)
	switch (func) {
	case 13: case 14: case 15: case 16: case 17: case 18:
		SLOT(0, FP_TRACE_DIR_IN);
		SLOT(1, FP_TRACE_DIR_OUT);
		break;
	case 19:
		SLOT(0, FP_TRACE_DIR_IN);
		SLOT(1, FP_TRACE_DIR_OUT);
		SLOT(2, FP_TRACE_DIR_OUT);
		break;
	case 20: case 21: case 22: case 23:
	case 33: case 34: case 35: case 36:
	case 37: case 38: case 39: case 40: case 41:
		SLOT(0, FP_TRACE_DIR_OUT);
		SLOT(1, FP_TRACE_DIR_OUT);
		break;
	case 24:
		SLOT(0, FP_TRACE_DIR_OUT);
		break;
	case 25:
		SLOT(1, FP_TRACE_DIR_OUT);
		SLOT(2, FP_TRACE_DIR_OUT);
		SLOT(3, FP_TRACE_DIR_OUT);
		break;
	case 26:
		SLOT(0, FP_TRACE_DIR_IN);
		SLOT(1, FP_TRACE_DIR_OUT);
		break;
	case 27:
		SLOT(1, FP_TRACE_DIR_OUT);
		break;
	case 30: case 31:
		SLOT(1, FP_TRACE_DIR_IN);
		SLOT(2, FP_TRACE_DIR_IN);
		break;
	case 32:
		SLOT(0, FP_TRACE_DIR_IN);
		SLOT(1, FP_TRACE_DIR_IN);
		break;
	case 52:
		SLOT(0, FP_TRACE_DIR_IN);
		break;
	case 60:
		SLOT(0, FP_TRACE_DIR_BIN_IN);
		break;
	case 62:
		SLOT(0, FP_TRACE_DIR_IN);
		SLOT(1, FP_TRACE_DIR_BIN_OUT);
		break;
	case 63:
		SLOT(0, FP_TRACE_DIR_BIN_IN);
		SLOT(0, FP_TRACE_DIR_BIN_OUT);
		break;
	default:
		break;
	}
#undef SLOT
}

/* Only dereference pointers that can only be RAM: main memory
 * below the VRAM/IO area, or 060turbo-style local (high)
 * memory.  Anything else is recorded as invalid, untouched,
 * so a wild application pointer cannot make the trace itself
 * touch I/O registers or fault. */
static int trace_ptr_ok(unsigned long addr)
{
	if (addr < 0x400)
		return 0;
	if (addr <= 0x00bfffffUL - FP_TRACE_STR_MAX)
		return 1;
	if (addr >= 0x10000000UL &&
	    addr <= 0x1fffffffUL - FP_TRACE_STR_MAX)
		return 1;
	return 0;
}

static void trace_capture(struct fp_trace_record *rec, int slot)
{
	struct fp_trace_str *meta = &rec->str[slot];
	const unsigned char *p;
	int i, binary;

	meta->len = 0;
	meta->flags = 0;
	if (meta->arg < 0)
		return;
	p = (const unsigned char *)rec->args[meta->arg];
	if (!p) {
		meta->flags = FP_TRACE_SF_NULL;
		return;
	}
	if (!trace_ptr_ok((unsigned long)p)) {
		meta->flags = FP_TRACE_SF_INVALID;
		return;
	}
	binary = (meta->dir == FP_TRACE_DIR_BIN_IN ||
		  meta->dir == FP_TRACE_DIR_BIN_OUT);
	for (i = 0; i < FP_TRACE_STR_MAX; i++) {
		if (!binary && p[i] == 0)
			break;
		rec->text[slot][i] = p[i];
	}
	meta->len = (unsigned char)i;
	if (i == FP_TRACE_STR_MAX && !binary)
		meta->flags = FP_TRACE_SF_TRUNC;
}

static void trace_snapshot(struct fp_trace_state *st)
{
	int i;
	unsigned char *b = (unsigned char *)st;
	for (i = 0; i < (int)sizeof *st; i++)
		b[i] = 0;
	fp_trace_get_state(st);
	st->fixed = (signed char)knj_fixed;
	st->kmode = (signed char)work_kmode;
	st->knjmode = (signed char)knj_mode;
}

void c_fp_trace_pre(long func, const long *args)
{
	struct fp_trace_pending *pend;
	struct fp_trace_record *rec;
	int i, raw;

	if (trace_depth >= FP_TRACE_PENDING) {
		trace_overflow++;
		trace_dropped++;
		return;
	}
	pend = &trace_pending[trace_depth++];
	rec = &pend->rec;
	for (i = 0; i < (int)sizeof *rec; i++)
		((unsigned char *)rec)[i] = 0;
	pend->suppress =
		(func == 42 && args[0] == MOFEP_FP_TRACE_MAGIC);
	if (pend->suppress)
		return;
	rec->seq = trace_next_seq++;
	trace_total++;
	rec->func = (short)func;
	rec->nargs = (signed char)trace_nargs(func, &raw);
	if (raw)
		rec->flags |= FP_TRACE_RF_RAWARGS;
	for (i = 0; i < FP_TRACE_ARGS; i++)
		rec->args[i] = (i < rec->nargs) ? args[i] : 0;
	for (i = 0; i < FP_TRACE_SLOTS; i++)
		rec->str[i].arg = -1;
	trace_slots(func, rec);
	trace_snapshot(&rec->pre);
	for (i = 0; i < FP_TRACE_SLOTS; i++) {
		if (rec->str[i].dir == FP_TRACE_DIR_IN ||
		    rec->str[i].dir == FP_TRACE_DIR_BIN_IN)
			trace_capture(rec, i);
	}
}

void c_fp_trace_post(long ret)
{
	struct fp_trace_pending *pend;
	struct fp_trace_record *rec;
	int i;

	if (trace_overflow > 0) {
		trace_overflow--;
		return;
	}
	if (trace_depth <= 0)
		return;
	pend = &trace_pending[--trace_depth];
	if (pend->suppress)
		return;
	rec = &pend->rec;
	rec->ret = ret;
	for (i = 0; i < FP_TRACE_SLOTS; i++) {
		if (rec->str[i].dir == FP_TRACE_DIR_OUT ||
		    rec->str[i].dir == FP_TRACE_DIR_BIN_OUT)
			trace_capture(rec, i);
	}
	if (rec->func == 25 && rec->args[4] &&
	    trace_ptr_ok((unsigned long)rec->args[4])) {
		rec->aux = *(const short *)rec->args[4];
		rec->flags |= FP_TRACE_RF_AUX;
	}
	trace_snapshot(&rec->post);
	trace_ring[trace_head] = *rec;
	trace_head = (trace_head + 1) % FP_TRACE_CAPACITY;
	if (trace_stored < FP_TRACE_CAPACITY)
		trace_stored++;
}

static void trace_fill_header(struct fp_trace_dump *dump)
{
	int first = (trace_head - trace_stored + FP_TRACE_CAPACITY) %
		FP_TRACE_CAPACITY;
	dump->total = trace_total;
	dump->stored = (unsigned long)trace_stored;
	dump->capacity = FP_TRACE_CAPACITY;
	dump->record_size = sizeof(struct fp_trace_record);
	dump->first_seq = trace_stored ? trace_ring[first].seq : 0;
	dump->last_seq = trace_stored ?
		trace_ring[(trace_head - 1 + FP_TRACE_CAPACITY) %
			   FP_TRACE_CAPACITY].seq : 0;
	dump->dropped = trace_dropped;
	dump->next_seq = trace_next_seq;
}

long fp_trace_magic(const long *args)
{
	long op = args[1];
	struct fp_trace_dump *dump = (struct fp_trace_dump *)args[2];
	long bufsize = args[3];
	int i, first;

	if (op == 3) {		/* clear only */
		trace_head = 0;
		trace_stored = 0;
		return MOFEP_FP_TRACE_ACK;
	}
	if (op < 0 || op > 2 || !dump ||
	    !trace_ptr_ok((unsigned long)dump) ||
	    bufsize < (long)(sizeof *dump -
			     sizeof dump->records))
		return -1;
	trace_fill_header(dump);
	if (op == 0)		/* query */
		return MOFEP_FP_TRACE_ACK;
	if (bufsize < (long)(sizeof *dump - sizeof dump->records +
			     trace_stored *
			     sizeof(struct fp_trace_record)))
		return -1;
	first = (trace_head - trace_stored + FP_TRACE_CAPACITY) %
		FP_TRACE_CAPACITY;
	for (i = 0; i < trace_stored; i++)
		dump->records[i] =
			trace_ring[(first + i) % FP_TRACE_CAPACITY];
	if (op == 2) {		/* copy + clear */
		trace_head = 0;
		trace_stored = 0;
	}
	return MOFEP_FP_TRACE_ACK;
}
