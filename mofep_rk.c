/* mofep_rk.c - MoFEP libRK (Canna) engine wrapper (mofepc.sys).
 *
 * Replaces mofep_anthy.c in the libRK build.  Responsibilities:
 *   - scan the /D dictionary file's member headers and synthesize
 *     dics.dir contents for the virtual ddhome tree served by
 *     mofep_shim_rk.c
 *   - initialize libRK (RkwInitialize + mount) on the arena that
 *     c_load_dic() sized as dictionary-size + margin and declared
 *     resident via dic_resident_end
 *   - conversion wrapper with an SJIS candidate cache, so the
 *     conversion state machine (mofep_conv_rk.c) can fetch
 *     candidates by (segment, index) like it did with libanthy
 *
 * Boundary encoding is SJIS (kana.c USE_SJIS_TEXT_DIC path);
 * libRK internal Wchar never leaves this file.
 */
#include "mofep.h"
#include "mofep_rk.h"

#define CANNA_NEW_WCHAR_AWARE
#define CANNA_WCHAR16
#include <canna/RK.h>

int RkCvtWide(cannawc *, int, char *, int);
int RkCvtNarrow(char *, int, cannawc *, int);

/* from mofep.S option parsing */
extern char dic_path[128];
extern char user_path[128];
extern char learn_path[128];

typedef unsigned int size_t;
extern size_t strlen(const char *);
extern char *strcpy(char *, const char *);
extern char *strcat(char *, const char *);
extern int strcmp(const char *, const char *);
extern int strncmp(const char *, const char *, size_t);
extern void *memcpy(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern int open(const char *, int, ...);
extern int close(int);
typedef int ssize_t;
extern ssize_t read(int, void *, size_t);
extern long lseek(int, long, int);

int engine_ready;

/* ---------- small helpers ---------- */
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


/* ---------- dictionary member scan ---------- */
#define MAX_MEMBER 16
struct member {
	char name[32];		/* e.g. "iroha.mwd" */
	char nick[24];		/* e.g. "iroha" */
	int is_swd;
	int is_mwd;
};
static struct member members[MAX_MEMBER];
static int nmember;
static int main_mwd_index = -1;	/* first .mwd member (learn target) */

static unsigned long bst4(const unsigned char *p)
{
	return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
	       ((unsigned long)p[2] << 8) | (unsigned long)p[3];
}

/* Scan concatenated .cbd members: each header is a tag list
 * (4-byte tag, bst4 length, bst4 offset/value), terminated by a
 * zero tag.  We need DMNM (member name, length>0) and SIZ
 * (member total size, length==0 value).  Tag strings are the
 * HD_TAG_* values from libRK (RKintern.h). */
static int scan_members(const char *path)
{
	int fd;
	long off = 0;
	nmember = 0;
	main_mwd_index = -1;
	fd = open(path, 0);
	if (fd < 0)
		return -1;
	while (nmember < MAX_MEMBER) {
		static unsigned char hdr[1024];
		long n, i;
		long siz = 0;
		char name[32];
		name[0] = '\0';
		if (lseek(fd, off, 0) < 0)
			break;
		n = read(fd, hdr, sizeof hdr);
		if (n < 12)
			break;
		for (i = 0; i + 12 <= n; i += 12) {
			const unsigned char *tag = hdr + i;
			unsigned long len, val;
			if (tag[0] == 0 && tag[1] == 0 &&
			    tag[2] == 0 && tag[3] == 0)
				break;
			len = bst4(tag + 4);
			val = bst4(tag + 8);
			if (!strncmp((const char *)tag, "#SIZ", 4))
				siz = (long)val;
			else if (!strncmp((const char *)tag, "DMNM", 4) &&
				 len > 0 && val + len <= (unsigned long)n) {
				unsigned long j, m = len;
				if (m > sizeof name - 1)
					m = sizeof name - 1;
				for (j = 0; j < m; j++)
					name[j] = (char)hdr[val + j];
				name[m] = '\0';
			}
		}
		if (!name[0] || siz <= 0)
			break;
		{
			struct member *mb = &members[nmember];
			int j, dot = -1;
			strcpy(mb->name, name);
			for (j = 0; name[j]; j++)
				if (name[j] == '.')
					dot = j;
			if (dot < 0)
				break;
			memcpy(mb->nick, name, dot);
			mb->nick[dot] = '\0';
			mb->is_swd = !strcmp(name + dot, ".swd");
			mb->is_mwd = !strcmp(name + dot, ".mwd");
			if (mb->is_mwd && main_mwd_index < 0)
				main_mwd_index = nmember;
			nmember++;
		}
		off += siz;
	}
	close(fd);
	return nmember;
}

int rk_scan_members(const char *path)
{
	return scan_members(path);
}

/* ---------- synthesized dics.dir ---------- */
static char sys_dicsdir[1024];
static char user_dicsdir[256];

static void build_dicsdir(void)
{
	char *p = sys_dicsdir;
	int i;
	for (i = 0; i < nmember; i++) {
		p = append_str(p, "main.cbd(");
		p = append_str(p, members[i].name);
		p = append_str(p, ")\t-");
		p = append_str(p, members[i].nick);
		p = append_str(p, "---\n");
	}
	if (learn_path[0] && main_mwd_index >= 0) {
		p = append_str(p, "learn.cld(");
		p = append_str(p, members[main_mwd_index].name);
		p = append_str(p, ")\t-");
		p = append_str(p, members[main_mwd_index].nick);
		p = append_str(p, "--w-\n");
	}
	*p = '\0';

	p = user_dicsdir;
	if (user_path[0])
		p = append_str(p, "user.ctd(.mwd)\t-user--w-\n");
	*p = '\0';
}

/* ---------- candidate cache (SJIS) ---------- */
#define MAX_CAND_PER_SEG 64
#define CAND_POOL_SIZE 24576
#define YOMI_MAX 40	/* kana chars per segment */

struct seg_cache {
	int nr_cand;
	int yomi_len;		/* kana chars */
	char yomi_sjis[YOMI_MAX * 2 + 1];
	unsigned short cand_off[MAX_CAND_PER_SEG]; /* into cand_pool */
};
static struct seg_cache seg_cache[MAX_SEG];
static char cand_pool[CAND_POOL_SIZE];
static int nr_segment;
static int conv_open;		/* RkwBgnBun without RkwEndBun */

static int build_cache(void)
{
	int seg, pool_used = 0;
	if (nr_segment > MAX_SEG)
		nr_segment = MAX_SEG;
	for (seg = 0; seg < nr_segment; seg++) {
		struct seg_cache *sc = &seg_cache[seg];
		static cannawc list[4096];
		int nlist, pos, cand;
		cannawc yomi[YOMI_MAX + 1];
		int ny;

		RkwGoTo(0, seg);
		ny = RkwGetYomi(0, yomi, YOMI_MAX + 1);
		if (ny < 0)
			ny = 0;
		if (ny > YOMI_MAX)
			ny = YOMI_MAX;
		sc->yomi_len = ny;
		{
			int nb = RkCvtNarrow(sc->yomi_sjis,
					     sizeof sc->yomi_sjis,
					     yomi, ny);
			if (nb < 0)
				nb = 0;
			if (nb >= (int)sizeof sc->yomi_sjis)
				nb = sizeof sc->yomi_sjis - 1;
			sc->yomi_sjis[nb] = '\0';
		}

		sc->nr_cand = 0;
		nlist = RkwGetKanjiList(0, list,
					sizeof list / sizeof list[0]);
		if (nlist < 0)
			nlist = 0;
		pos = 0;
		for (cand = 0; cand < nlist &&
		     cand < MAX_CAND_PER_SEG; cand++) {
			int len = 0, nb;
			char sjis[128];
			while (pos + len < (int)(sizeof list /
			       sizeof list[0]) && list[pos + len])
				len++;
			nb = RkCvtNarrow(sjis, sizeof sjis,
					 list + pos, len);
			if (nb < 0)
				nb = 0;
			if (nb >= (int)sizeof sjis)
				nb = sizeof sjis - 1;
			sjis[nb] = '\0';
			if (pool_used + nb + 1 > CAND_POOL_SIZE)
				break;
			sc->cand_off[sc->nr_cand++] =
				(unsigned short)pool_used;
			memcpy(cand_pool + pool_used, sjis, nb + 1);
			pool_used += nb + 1;
			pos += len + 1;
		}
		if (sc->nr_cand == 0) {
			/* fall back to the reading itself */
			int nb = (int)strlen(sc->yomi_sjis);
			if (pool_used + nb + 1 <= CAND_POOL_SIZE) {
				sc->cand_off[0] =
					(unsigned short)pool_used;
				memcpy(cand_pool + pool_used,
				       sc->yomi_sjis, nb + 1);
				pool_used += nb + 1;
				sc->nr_cand = 1;
			}
		}
	}
	return nr_segment;
}

/* Lazy /U mount: the user dictionary is not opened during
 * cmd_init; it is mounted at the first conversion so the /U
 * path is resolved after any boot-time drive-letter remapping
 * (2026-12-26, Yasue).  On failure conversion continues without
 * it, rk_user_dic_error is set for the system-line note, and
 * mounting is retried on each conversion so preparing the file
 * later recovers without a reboot.  Suppressed until engine
 * init has finished, so the /V boot test conversion does not
 * trigger it. */
static int user_dic_mounted;
static int learn_dic_mounted;
static int engine_init_done;

/* Lazy /L open (2026-12-28, Yasue): the learning file is not
 * opened during cmd_init either; the main dictionary is mounted
 * without learning at install time and the frequency file is
 * attached at the first conversion (libRK patch in context.c),
 * so the /L path is resolved in the runtime drive-letter
 * layout like /U.  On failure conversion continues without
 * learning, rk_learn_dic_error is set for the system-line
 * note, and attaching is retried on each conversion. */
static void ensure_learn_dic(void)
{
	if (!engine_init_done || learn_dic_mounted || !learn_path[0] ||
	    main_mwd_index < 0)
		return;
	if (!rk_vfs_learn_dic_exists()) {
		rk_learn_dic_error = 1;
		return;
	}
	rk_vfs_learn_dic_defer(0);
	if (RkwMountDic(0, members[main_mwd_index].nick, 1) == 0) {
		learn_dic_mounted = 1;
		rk_learn_dic_error = 0;
	} else {
		rk_learn_dic_error = 1;
	}
}

static void ensure_user_dic(void)
{
	if (!engine_init_done || user_dic_mounted || !user_path[0])
		return;
	if (!rk_vfs_user_dic_exists()) {
		rk_user_dic_error = 1;
		return;
	}
	rk_vfs_user_dic_defer(0);
	if (RkwMountDic(0, "user", 1) == 0) {
		user_dic_mounted = 1;
		rk_user_dic_error = 0;
	} else {
		rk_user_dic_error = 1;
	}
}

int rk_conv_set_string(const char *sjis_reading)
{
	static cannawc yomi[EDIT_MAX + 1];
	int ny, nbun;
	if (!engine_ready)
		return -1;
	ensure_learn_dic();
	ensure_user_dic();
	if (conv_open) {
		RkwEndBun(0, 0);
		conv_open = 0;
	}
	ny = RkCvtWide(yomi, EDIT_MAX + 1, (char *)sjis_reading,
		       (int)strlen(sjis_reading));
	if (ny <= 0)
		return -1;
	nbun = RkwBgnBun(0, yomi, ny, 0);
	if (nbun <= 0)
		return -1;
	conv_open = 1;
	nr_segment = nbun;
	build_cache();
	return 0;
}

int rk_conv_nr_segment(void)
{
	return nr_segment;
}

int rk_conv_nr_candidate(int seg)
{
	if (seg < 0 || seg >= nr_segment)
		return 0;
	return seg_cache[seg].nr_cand;
}

int rk_conv_seg_len(int seg)
{
	if (seg < 0 || seg >= nr_segment)
		return 0;
	return seg_cache[seg].yomi_len;
}

int rk_conv_get_segment(int seg, int cand, char *buf, int bufsize)
{
	struct seg_cache *sc;
	const char *src;
	int n;
	if (seg < 0 || seg >= nr_segment || bufsize <= 0)
		return -1;
	sc = &seg_cache[seg];
	if (cand == RK_CAND_UNCONVERTED) {
		src = sc->yomi_sjis;
	} else if (cand == RK_CAND_HIRAGANA ||
		   cand == RK_CAND_KATAKANA ||
		   cand == RK_CAND_HALFKANA) {
		static cannawc yomi[YOMI_MAX + 1];
		static cannawc out[YOMI_MAX + 1];
		int ny = RkCvtWide(yomi, YOMI_MAX + 1, sc->yomi_sjis,
				   (int)strlen(sc->yomi_sjis));
		int no;
		if (ny < 0)
			ny = 0;
		if (cand == RK_CAND_HIRAGANA)
			no = RkwCvtHira(out, YOMI_MAX + 1, yomi, ny);
		else if (cand == RK_CAND_KATAKANA)
			no = RkwCvtKana(out, YOMI_MAX + 1, yomi, ny);
		else
			no = RkwCvtHan(out, YOMI_MAX + 1, yomi, ny);
		if (no < 0)
			no = 0;
		n = RkCvtNarrow(buf, bufsize, out, no);
		if (n < 0)
			n = 0;
		if (n >= bufsize)
			n = bufsize - 1;
		buf[n] = '\0';
		return n;
	} else if (cand >= 0 && cand < sc->nr_cand) {
		src = cand_pool + sc->cand_off[cand];
	} else {
		return -1;
	}
	n = (int)strlen(src);
	if (n >= bufsize)
		n = bufsize - 1;
	memcpy(buf, src, n);
	buf[n] = '\0';
	return n;
}

int rk_conv_resize(int seg, int delta)
{
	int nbun;
	if (!conv_open || seg < 0 || seg >= nr_segment)
		return nr_segment;
	RkwGoTo(0, seg);
	nbun = delta < 0 ? RkwShorten(0) : RkwEnlarge(0);
	if (nbun > 0) {
		nr_segment = nbun;
		build_cache();
	}
	return nr_segment;
}

static void apply_selection(int seg, int cand)
{
	if (cand < 0)
		return;		/* special/override: not learned */
	RkwGoTo(0, seg);
	RkwXfer(0, cand);
}

static void sync_learning(void)
{
	if (learn_dic_mounted && main_mwd_index >= 0)
		RkwSync(0, members[main_mwd_index].nick);
	if (user_dic_mounted)
		RkwSync(0, "user");
}

/* Sync thinning (2026-12-27, Yasue): each commit otherwise
 * rewrites almost the whole learning file (~27KB measured)
 * plus the user dictionary when its word was committed, even
 * for a first-candidate commit that only updates recency.
 * A commit that changed candidate order (some cand > 0) syncs
 * immediately; other commits sync every 10th time.  Learning
 * itself is applied in memory at once either way, so only
 * reset/power-off can lose the unsynced recency updates. */
static int sync_pending;

static void maybe_sync_learning(int rank_changed)
{
	if (!learn_dic_mounted && !user_dic_mounted)
		return;
	sync_pending++;
	if (rank_changed || sync_pending >= 10) {
		sync_learning();
		sync_pending = 0;
	}
}

void rk_conv_commit_all(const int *cand, int nseg)
{
	int i, rank_changed = 0;
	if (!conv_open)
		return;
	for (i = 0; i < nseg && i < nr_segment; i++) {
		apply_selection(i, cand[i]);
		if (cand[i] > 0)
			rank_changed = 1;
	}
	RkwEndBun(0, learn_dic_mounted ? 1 : 0);
	conv_open = 0;
	nr_segment = 0;
	maybe_sync_learning(rank_changed);
}

void rk_conv_commit_first(int cand)
{
	if (!conv_open)
		return;
	apply_selection(0, cand);
	RkwGoTo(0, 0);
	RkwRemoveBun(0, learn_dic_mounted ? 1 : 0);
	RkwEndBun(0, 0);
	conv_open = 0;
	nr_segment = 0;
	maybe_sync_learning(cand > 0);
}

void rk_conv_cancel(void)
{
	if (!conv_open)
		return;
	RkwEndBun(0, 0);
	conv_open = 0;
	nr_segment = 0;
}

/* ---------- engine init ---------- */
static char msg_buf[768];
extern long arena_kb;	/* /M option, 0 = default (mofep.S) */

/* banner proposal v3: User dictionary / Learning role lines.
 * Both are lazy-open and never created if missing; without
 * /L there is no initial frequency data either, so candidate
 * order degrades (unlike Anthy memory-only learning). */
static char *append_user_learn(char *p, const char *up,
			       const char *lp)
{
	if (up && up[0]) {
		p = append_str(p, " User dictionary: ");
		p = append_str(p, up);
		p = append_str(p, " (lazy open, not created if missing)\r\n");
	} else
		p = append_str(p, " User dictionary: none\r\n");
	if (lp && lp[0]) {
		p = append_str(p, " Learning: ");
		p = append_str(p, lp);
		p = append_str(p, " (lazy open, not created if missing)\r\n");
	} else
		p = append_str(p, " Learning: none (learning disabled)\r\n");
	return p;
}

const char *c_engine_init(const char *user_path, const char *learn_path)
{
	/* paths are read from the user_path/learn_path globals
	 * (set by option parsing); arguments kept for a common
	 * signature with the libanthy build */
	(void)user_path; (void)learn_path;
	char *p = msg_buf;
	int i, mounted = 0, user_mounted = -1;

	engine_ready = 0;
	if (!dic_buf || dic_size <= 0) {
		if (mofep_verbose) {
			p = append_user_learn(p, user_path, learn_path);
			p = append_str(p,
				       " RK: no dictionary, skipped\r\n");
		}
		*p = '\0';
		return msg_buf;
	}

	/* arena sized by c_load_dic() (fixed default or /M);
	 * kept resident via dic_resident_end */
	shim_arena_init(dic_buf, dic_size);
	dic_resident_end = (char *)dic_buf + dic_size;

	rk_vfs_set_paths(dic_path, user_path, learn_path);
	if (scan_members(dic_path) <= 0 || main_mwd_index < 0) {
		p = append_str(p, " RK: bad dictionary file\r\n");
		*p = '\0';
		dic_resident_end = 0;
		dic_size = 0;
		return msg_buf;
	}
	build_dicsdir();
	rk_vfs_set_dicsdir(sys_dicsdir, user_dicsdir);

	if (RkwInitialize("dic") < 0) {
		p = append_str(p, " RK: RkwInitialize failed\r\n");
		*p = '\0';
		dic_resident_end = 0;
		dic_size = 0;
		return msg_buf;
	}
	RkwSetDicPath(0, "user/mofep:canna");
	/* Mount the grammar dictionary first: the first mount sets
	 * the context grammar (cx->gram), and text-dictionary
	 * parsing at mount time resolves hinshi codes such as #KJ
	 * against it.  Mounting a word dictionary first leaves a
	 * grammar without hinshi table and user-dictionary entries
	 * are silently skipped (verified on run68). */
	for (i = 0; i < nmember; i++) {
		if (!members[i].is_swd)
			continue;
		if (RkwMountDic(0, members[i].nick, 0) == 0)
			mounted++;
	}
	for (i = 0; i < nmember; i++) {
		if (members[i].is_swd)
			continue;
		/* mode 0: learning (/L) is attached lazily at
		 * first conversion (ensure_learn_dic) */
		if (RkwMountDic(0, members[i].nick, 0) == 0)
			mounted++;
	}
	/* /L and /U are opened lazily at first conversion;
	 * user_mounted stays -1 here meaning "deferred". */
	if (mounted == 0) {
		p = append_str(p, " RK: no dictionary mounted\r\n");
		*p = '\0';
		dic_resident_end = 0;
		dic_size = 0;
		return msg_buf;
	}
	engine_ready = 1;

	if (!mofep_verbose) {
		engine_init_done = 1;
		*p = '\0';
		return msg_buf;
	}
	/* /V test conversion: kanji (hiragana) -> first candidate */
	{
		static const char sjis_in[] = "\x82\xa9\x82\xf1\x82\xb6";
		char out[128];
		int nseg = 0, ncand = 0;
		out[0] = '\0';
		/* engine_init_done is still 0 here, so this test
		 * conversion does not trigger /U /L lazy open */
		if (rk_conv_set_string(sjis_in) == 0 &&
		    rk_conv_nr_segment() > 0) {
			nseg = rk_conv_nr_segment();
			ncand = rk_conv_nr_candidate(0);
			rk_conv_get_segment(0, 0, out, sizeof out);
		}
		rk_conv_cancel();
		(void)user_mounted;
		p = append_user_learn(p, user_path, learn_path);
		p = append_str(p, " Test: ");
		p = append_str(p, sjis_in);
		p = append_str(p, " -> ");
		p = append_str(p, out[0] ? out : "(none)");
		p = append_str(p, " (seg=");
		p = append_long(p, nseg);
		p = append_str(p, ", cand=");
		p = append_long(p, ncand);
		p = append_str(p, ")\r\n");
		p = append_str(p, " Arena: size=");
		p = append_long_comma(p, dic_size);
		p = append_str(p, arena_kb > 0 ?
			       " bytes (option), used at boot=" :
			       " bytes (default), used at boot=");
		p = append_long_comma(p, shim_arena_used());
		p = append_str(p, " bytes, fail=");
		p = append_long(p, shim_arena_fail());
		p = append_str(p, ", abort=");
		p = append_long(p, shim_abort_count);
		p = append_str(p, "\r\n");
		*p = '\0';
		engine_init_done = 1;
		return msg_buf;
	}
}
