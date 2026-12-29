/* mofep_rk.h - MoFEP libRK (Canna) wrapper interface.
 *
 * The libRK build (mofepc.sys) replaces mofep_anthy.c/mofep_conv.c
 * with mofep_rk.c/mofep_conv_rk.c.  This header is the boundary
 * between the conversion state machine (mofep_conv_rk.c, derived
 * from mofep_conv.c) and the libRK wrapper (mofep_rk.c).
 * All strings crossing this boundary are SJIS; libRK internal
 * Wchar handling stays inside mofep_rk.c (kana.c USE_SJIS_TEXT_DIC
 * path: RkCvtWide/RkCvtNarrow).  Candidate cache is SJIS-held
 * (decided 2026-12-22, Yasue).
 */
#ifndef MOFEP_RK_H
#define MOFEP_RK_H

/* special candidate indices (negative), mirroring the libanthy
 * NTH_*_CANDIDATE convention used by mofep_conv.c */
#define RK_CAND_UNCONVERTED (-1)
#define RK_CAND_HIRAGANA    (-2)
#define RK_CAND_KATAKANA    (-3)
#define RK_CAND_HALFKANA    (-4)

/* engine_ready is declared in mofep.h (shared with GAS side). */

/* Start conversion of an SJIS kana reading.  Returns 0 on success
 * (candidate cache built), -1 on failure. */
int rk_conv_set_string(const char *sjis_reading);
int rk_conv_nr_segment(void);
int rk_conv_nr_candidate(int seg);
int rk_conv_seg_len(int seg);	/* reading length in kana chars */
/* Fetch segment seg candidate cand as SJIS.  cand may be a
 * RK_CAND_* special.  Returns length, or -1. */
int rk_conv_get_segment(int seg, int cand, char *buf, int bufsize);
/* Resize segment seg by delta kana (-1/+1).  Rebuilds the
 * candidate cache.  Returns new segment count. */
int rk_conv_resize(int seg, int delta);
/* Commit all segments with the given candidate selections
 * (cand[i] < 0 = special/override: not learned).  Learning is
 * applied and synced to the /L file when present. */
void rk_conv_commit_all(const int *cand, int nseg);
/* Commit only the first segment (learning applied), end the
 * conversion; the caller re-converts the remaining reading. */
void rk_conv_commit_first(int cand);
/* Abandon the current conversion without learning. */
void rk_conv_cancel(void);

/* Scan /D member headers; returns member count or -1.
 * Used for the /V Dictionary line; engine init rescans. */
int rk_scan_members(const char *path);

/* Virtual-file layer (mofep_shim_rk.c): libRK sees a ddhome tree
 * "dic/canna/..." + "dic/user/mofep/..."; the shim maps those to
 * the /D /U /L real paths and serves synthesized dics.dir content
 * from memory.  Called by mofep_rk.c during engine init. */
void rk_vfs_set_paths(const char *dic, const char *user,
		      const char *learn);
void rk_vfs_set_dicsdir(const char *sys_dir, const char *user_dir);
int rk_vfs_user_dic_exists(void);
void rk_vfs_user_dic_defer(int on);
int rk_vfs_learn_dic_exists(void);
void rk_vfs_learn_dic_defer(int on);

#endif /* MOFEP_RK_H */
