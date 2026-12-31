/* mofep_fp.h - Japanese FP call (DOS _KNJCTRL) common layer.
 *
 * Stage 1 implements #13-#29, #33-#42, #51, #54-#56 and
 * #62/#63 on top of the existing #1-#12/#50 GAS handler.
 * The FP state machine and string conversion are shared by
 * MoFEP/A, /C and /S; engine
 * differences are confined to the fp_engine_* adapter, which is
 * implemented in mofep_conv.c (Anthy/sj3) and mofep_conv_rk.c
 * (Canna).  All strings crossing this boundary are SJIS.
 */
#ifndef MOFEP_FP_H
#define MOFEP_FP_H

/* Special candidate ids used by the common FP layer.  The
 * adapter maps these to each engine's native special ids. */
#define FP_CAND_UNCONVERTED (-1)
#define FP_CAND_HIRAGANA    (-2)
#define FP_CAND_KATAKANA    (-3)
#define FP_CAND_HALFKANA    (-4)

/* Entry point called from mofep.S on the dedicated C stack.
 * args points at the first FP argument (4(a6) in the GAS
 * handler); each argument is one 32-bit stack slot. */
long c_fp_dispatch(long func, const long *args);

/* Called when normal CON-input conversion starts, so a stale
 * FP conversion cannot later commit against a changed engine
 * context.  The open/close session itself is kept. */
void fp_invalidate_conversion(void);

/* ---- engine adapter (mofep_conv.c / mofep_conv_rk.c) ---- */
/* Start conversion of an SJIS reading.  0 on success. */
int fp_engine_set_string(const char *sjis_reading);
int fp_engine_nr_segment(void);
int fp_engine_nr_candidate(int seg);
int fp_engine_seg_len(int seg);	/* reading length in kana chars */
/* Fetch candidate cand (FP_CAND_* or >=0) of segment seg as
 * SJIS.  Returns length, or -1. */
int fp_engine_get_segment(int seg, int cand, char *buf, int bufsize);
/* Resize segment seg by delta kana.  Returns 1 if the segment
 * actually changed, 0 at the limit (state maintained). */
int fp_engine_resize(int seg, int delta);
/* Learning notification / commit at #24 only (#25 never
 * commits).  cand[i] < 0 = special. */
void fp_engine_commit_all(const int *cand, int nseg);
void fp_engine_cancel(void);

/* Candidate-block helper, exposed for host tests: given the
 * candidate byte lengths of one segment, return the block
 * [ *start, *end ) containing pos.  ASK68K measured model:
 * at most 9 candidates and sum(len + 4) <= 70. */
void fp_block_range(const int *lens, int nr, int pos,
		    int *start, int *end);

#endif /* MOFEP_FP_H */
