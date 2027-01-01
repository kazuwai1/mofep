/* mofep.h - shared constants and declarations for MoFEP (formerly myfep).
 *
 * This header is the single place for the values shared between the
 * GAS driver (mofep.S), the C parts, and the host tests:
 *   - key-definition function ids and input states
 *   - c_conv_action() action numbers
 *   - buffer sizes that must agree between GAS and C
 *   - extern declarations for the C entry points and shared state
 *
 * The GAS side cannot include this header; it uses the same numeric
 * values as literals and refers here in comments.  Do not renumber:
 * function ids are the row order of kb_slots[]/kb_func_names[] in
 * mofep_keybind.c, and action numbers are the dispatch contract
 * between mofep.S and c_conv_action() in mofep_conv.c.
 *
 * Repository-split boundary (release_plan.md section 2): this header
 * deliberately does not include <anthy/anthy.h>.  Only
 * mofep_anthy.c and mofep_conv.c talk to libanthy, through its
 * public header and the SJIS bridge (anthy_bridge.h, part of the
 * MoFEP本体).  The dictionary file is loaded at run time (/D);
 * nothing here depends on how it was generated.
 */
#ifndef MOFEP_H
#define MOFEP_H

/* Release version (0.1 start, decided 2026-12-22).  The GAS
 * startup banner in mofep.S spells the same version out in its
 * string (it cannot include this header); keep the two in sync. */
#define MOFEP_VERSION "0.5"

/* ---- key-definition function ids (mofep_keybind.c) ---- */
#define KB_NFUNC 19
#define KB_NSLOT 3	/* max keys per function (tail letter 1..3) */

enum {
	KB_FUNC_TOGGLE_FEP = 0,
	KB_FUNC_CONVERT = 1,
	KB_FUNC_NEXT_CANDIDATE = 2,
	KB_FUNC_PREV_CANDIDATE = 3,
	KB_FUNC_PREV_SEGMENT = 4,
	KB_FUNC_NEXT_SEGMENT = 5,
	KB_FUNC_SHRINK_SEGMENT = 6,
	KB_FUNC_EXTEND_SEGMENT = 7,
	KB_FUNC_COMMIT = 8,
	KB_FUNC_COMMIT_FIRST_SEGMENT = 9,
	KB_FUNC_FORCE_HIRAGANA = 10,
	KB_FUNC_FORCE_KATAKANA = 11,
	KB_FUNC_FORCE_HALFWIDTH = 12,
	KB_FUNC_FORCE_ROMAJI = 13,
	KB_FUNC_LIST_PREV = 14,
	KB_FUNC_LIST_NEXT = 15,
	KB_FUNC_LIST_PREV_PAGE = 16,
	KB_FUNC_LIST_NEXT_PAGE = 17,
	KB_FUNC_CANCEL_CONVERSION = 18
};

/* Input states for c_kb_match(). */
enum {
	KB_STATE_INPUT = 0,	/* romaji/kana input */
	KB_STATE_CONVERTING = 1,/* segment display */
	KB_STATE_LIST = 2	/* candidate-list substate */
};

/* One key-definition slot.  Layout is shared with mofep.S, which
 * scans kb_slots[KB_FUNC_TOGGLE_FEP] directly from the KEYINP hook:
 * 4 bytes {mod, kind, scan, ascii}. */
struct kb_slot {
	unsigned char mod;	/* 0 none, 1 CTRL, 2 SHIFT */
	unsigned char kind;	/* 0 NULL (empty), 1 scan-key definition */
	unsigned char scan;	/* KEYINP scan code */
	unsigned char ascii;	/* expected ascii byte or 0 */
};
extern struct kb_slot kb_slots[KB_NFUNC][KB_NSLOT];

/* ---- c_conv_action() action numbers (mofep_conv.c) ----
 * 0 start, 1/2 next/prev candidate, 3/4 focus prev/next segment,
 * 5/6 resize -1/+1, 7 cancel, 8 commit all (list: decide only),
 * 9 commit first segment, 10/11/12 forced hiragana/katakana/
 * halfkana on the focus segment, 13 redraw, 14/15/16/22 forced
 * conversion in input state (edit transformed in place),
 * 17/18/19/20 list prev/prev-page/next/next-page,
 * 21 forced romaji on the focus segment. */
enum {
	ACT_START = 0,
	ACT_NEXT_CANDIDATE = 1,
	ACT_PREV_CANDIDATE = 2,
	ACT_FOCUS_PREV = 3,
	ACT_FOCUS_NEXT = 4,
	ACT_RESIZE_SHRINK = 5,
	ACT_RESIZE_EXTEND = 6,
	ACT_CANCEL = 7,
	ACT_COMMIT_ALL = 8,
	ACT_COMMIT_FIRST = 9,
	ACT_FORCE_HIRAGANA = 10,
	ACT_FORCE_KATAKANA = 11,
	ACT_FORCE_HALFWIDTH = 12,
	ACT_REDRAW = 13,
	ACT_INPUT_HIRAGANA = 14,
	ACT_INPUT_KATAKANA = 15,
	ACT_INPUT_HALFWIDTH = 16,
	ACT_LIST_PREV = 17,
	ACT_LIST_PREV_PAGE = 18,
	ACT_LIST_NEXT = 19,
	ACT_LIST_NEXT_PAGE = 20,
	ACT_FORCE_ROMAJI = 21,
	ACT_INPUT_ROMAJI = 22
};

/* ---- buffer sizes ----
 * EDIT_MAX is the C-side view of the GAS edit_buf/out_buf, which
 * are 256 bytes each in mofep.S (255 chars + NUL).  Keep in sync. */
#define EDIT_MAX 255
#define MAX_SEG 64	/* max conversion segments (mofep_conv.c) */
#ifdef MOFEP_ENGINE_SJ3
#define ARENA_SIZE (16L * 1024) /* sj3 core malloc arena (mofep_sj3.c) */
#elif defined(MOFEP_ENGINE_MZCJR)
#define ARENA_SIZE (16L * 1024) /* shim safety arena; libmzcjr work
				   buffer is separate (mofep_mzcjr.c) */
#else
#define ARENA_SIZE (512L * 1024) /* libanthy malloc arena (mofep_anthy.c) */
#endif

/* ---- shared state ---- */
extern int conv_active;	/* converting state; read/cleared from GAS */
extern int conv_list;	/* candidate-list substate; read from GAS */
extern int conv_edit_len; /* remaining edit length after commit-first */
extern int engine_ready;	/* engine initialised (mofep_anthy.c / mofep_rk.c) */
extern long rk_user_dic_error;	/* /U lazy-mount failure (libRK) */
extern long rk_learn_dic_error;	/* /L lazy-open failure (libRK) */
/* anthy_context_t myfep_ac is declared in mofep_anthy.c /
 * mofep_conv.c after <anthy/anthy.h>, to keep libanthy types out
 * of this header (see boundary note above). */

extern void *dic_buf;		/* dictionary image (mofep_dic.c) */
extern long dic_size;
extern void *dic_resident_end;	/* dic + arena end, set by mofep_anthy.c */
extern int mofep_verbose;	/* /V startup detail; set by mofep.S
				 * option parsing, read by the C
				 * startup loaders.  Normal startup
				 * shows only the banner and the
				 * dictionary-load stars + DONE;
				 * failures
				 * are always reported. */

/* ---- C entry points called from mofep.S (dedicated C stack) ---- */
const char *c_load_dic(const char *path, unsigned char *area,
		       const void *drv_base);
const char *c_engine_init(const char *user_path,
			 const char *learn_path);
			/* engine init; /U /L paths (may be empty);
			 * test line only under /V */
const char *c_load_keybind(const char *path);
int c_kb_match(int key, int sftsns, int state);
int kb_parse_text(const char *buf, int len, int *invalid);
int c_conv_action(int action, char *edit, char *out);

/* ---- shim (mofep_shim.c): arena allocator for libanthy ---- */
void shim_arena_init(void *base, long size);
long shim_arena_used(void);
long shim_arena_fail(void);
extern long shim_abort_count;

#endif /* MOFEP_H */
