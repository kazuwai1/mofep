/* mofep_dic_rk.c - MoFEP libRK dictionary sizing (mofepc.sys).
 *
 * Replaces mofep_dic.c in the libRK build.  Unlike libanthy,
 * libRK reads dictionary pages on demand from the file, so the
 * dictionary itself is not loaded into memory here.  What this
 * stage does is size the resident arena.  The arena size is a
 * fixed default based on the initial dictionary set
 * (CANNA.CBD 703,590 + LEARN.CLD 27,231 + 384KB margin
 * = 1,126,400 bytes), overridable with /M=<KB> in CONFIG.SYS
 * for larger (or smaller) dictionaries (2026-12-28, Yasue).
 * The /D file is opened here only to check it exists, like
 * the other engines; its size is not used for the arena.
 *
 * /L (learning) and /U (user dictionary) are deliberately not
 * opened or checked here: both are opened lazily at first
 * conversion (mofep_rk.c), so their paths are resolved in the
 * runtime drive-letter layout, which may differ from the
 * CONFIG.SYS layout (2026-12-26/28, Yasue).
 *
 * libRK dictionary pages accumulate without eviction
 * (measured: steady state is dictionary size + ncache/grammar/
 * work area; margin 384KB covers the 5120-entry ncache build).
 * The arena sits at dic_area (right after the init code) and is
 * kept resident via dic_resident_end, declared by
 * c_engine_init() in mofep_rk.c.  DOS _MALLOC is not used during
 * cmd_init (see mofep_dic.c gas6-9 lesson).
 *
 * On failure dic_buf/dic_size stay 0 and the driver remains
 * resident with romaji conversion only.
 */
#include "mofep.h"
#include "mofep_rk.h"

void *dic_buf;
long dic_size;		/* arena size in the libRK build */
void *dic_resident_end;

extern long arena_kb;		/* /M option, 0 = default */

#define RK_ARENA_DEFAULT 1126400L
#define RK_ARENA_MAX (10L * 1024 * 1024)

static char dic_msg_buf[640];

static long dos_open(const char *path, int mode)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.w %[mode],%%sp@-\n\t"
		"move.l %[path],%%sp@-\n\t"
		".word 0xff3d\n\t"	/* DOS _OPEN */
		"addq.l #6,%%sp"
		: "=r" (ret)
		: [path] "r" (path), [mode] "r" ((short)mode)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}
static long dos_close(int handle)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.w %[handle],%%sp@-\n\t"
		".word 0xff3e\n\t"	/* DOS _CLOSE */
		"addq.l #2,%%sp"
		: "=r" (ret)
		: [handle] "r" ((short)handle)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}
static long dos_seek(int handle, long offset, int mode)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.w %[mode],%%sp@-\n\t"
		"move.l %[offset],%%sp@-\n\t"
		"move.w %[handle],%%sp@-\n\t"
		".word 0xff42\n\t"	/* DOS _SEEK */
		"lea.l 8(%%sp),%%sp"
		: "=r" (ret)
		: [handle] "r" ((short)handle), [offset] "r" (offset),
		  [mode] "r" ((short)mode)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}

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


/* file size via open+seek-end, or -1 */
static long file_size(const char *path)
{
	long h, size;
	if (!path || !path[0])
		return 0;
	h = dos_open(path, 0);
	if (h < 0)
		return -1;
	size = dos_seek((int)h, 0, 2);
	dos_close((int)h);
	return size;
}

static const char *dic_fail(const char *reason, const char *path)
{
	char *p = dic_msg_buf;
	if (mofep_verbose)
		while (*p)
			p++;
	p = append_str(p, " DIC load failed: ");
	p = append_str(p, reason);
	if (path && path[0]) {
		p = append_str(p, " path=");
		p = append_str(p, path);
	}
	p = append_str(p, "\r\n");
	*p = '\0';
	return dic_msg_buf;
}

const char *c_load_dic(const char *path, unsigned char *area,
		       const void *drv_base)
{
	long dsize, arena;
	char *p;
	(void)drv_base;

	dic_buf = 0;
	dic_size = 0;
	dic_resident_end = 0;

	if (mofep_verbose) {
		/* banner proposal v3: Engine/Dictionary role lines
		 * before the DIC open line; member count from a
		 * header scan (engine init rescans for mounting) */
		char *q = dic_msg_buf;
		q = append_str(q, " Engine: Canna (libRK)\r\n");
		if (path && path[0]) {
			int nm = rk_scan_members(path);
			q = append_str(q, " Dictionary: ");
			q = append_str(q, path);
			if (nm > 0) {
				q = append_str(q, " (");
				q = append_long(q, nm);
				q = append_str(q, " members)");
			}
			q = append_str(q, "\r\n");
		} else
			q = append_str(q, " Dictionary: none"
				       " (romaji conversion only)\r\n");
		*q = '\0';
		/* printed by the GAS side together with the DIC
		 * line: keep it as a prefix of the return value */
	}
	if (!path || !path[0])
		return dic_fail("no /D option", path);
	dsize = file_size(path);
	if (dsize <= 0)
		return dic_fail("open error", path);

	arena = arena_kb > 0 ? arena_kb * 1024L : RK_ARENA_DEFAULT;
	if (arena > RK_ARENA_MAX)
		return dic_fail("arena too large (/M)", path);

	dic_buf = area;
	dic_size = arena;

	p = dic_msg_buf;
	if (mofep_verbose)
		while (*p)
			p++;
	(void)dsize;
	p = append_str(p, " DIC open DONE (page cache)\r\n");
	*p = '\0';
	return dic_msg_buf;
}
