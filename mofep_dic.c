/* mofep_dic.c - MoFEP dictionary loading (single-source, from gas41;
 * formerly myfep_dic34.c - gas33 (unchanged in gas34) + compact load display (2026-12-21)
 * The S0-S6 stage lines scrolled the KEYBIND applied/invalid
 * counts (and other startup info) off the screen (gas32 real
 * hardware report).  Loading prints one line: " DIC load "
 * followed by one '*' per 64KB chunk read (Yasue's suggestion),
 * so the growing stars show that the long load is progressing.
 * On success " DONE" follows the stars; under /V the
 * DIC=<size> result follows after that on the same line.
 * Failures never print DONE; they always print the
 * reason/code/path on their own line.
 */
/* myfep_dic11.c - gas10 + 64KB reads (cause was memory overlap, not chunk size).
 * dic_resident_end is set by myfep_anthy.c (dic + arena) on success. */
/* myfep_dic10.c - dictionary loading, resident-end buffer (2026-12-20)
 * gas9 result on XM6: S4b end=$0018f344, S5 done=73728 (8KB
 * chunks), then illegal instruction SR=$2000 PC=$000313F0.
 * Arithmetic: size=1504052=$16f334, so the _MALLOC buffer was
 * buf=end-size=$00020010.  buf+65536=$30010, buf+73728=$32010,
 * and PC=$313F0 lies INSIDE the dictionary buffer (offset 70368,
 * already overwritten by dictionary data).  Conclusion: during
 * cmd_init the driver image is not yet registered in the DOS
 * memory-block chain, so _MALLOC handed out a block starting at
 * $20010 that overlaps the driver itself (loaded around $30000);
 * reading the dictionary overwrote our own code/stack area and
 * execution eventually jumped into dictionary bytes.  Chunk size
 * and register saving were innocent.
 *
 * gas10 fix: do not _MALLOC during cmd_init.  The dictionary is
 * read into dic_area, immediately after the init code at the end
 * of the driver image, and cmd_init declares the resident end as
 * dic_buf+dic_size in the request header (14(a5)), the classic
 * device-driver way to keep extra memory.  On failure the normal
 * __resident_end is declared and the area is released.
 * S0 prints the driver base address so the overlap with the old
 * _MALLOC buffer ($20010..$18f344) can be confirmed on hardware.
 * File I/O itself (OPEN/SEEK/READ/CLOSE in cmd_init) is unchanged
 * from gas9: one variable at a time.
 */
/* myfep_dic9.c - dictionary loading, 8KB reads, no movem save (2026-12-20)
 * gas8 result on XM6: S1..S4 shown, crash before first S5.
 * NOTE: gas8 S5 was throttled to every 128KB, so the crash
 * point is only known to be <128KB cumulative, NOT necessarily
 * the first _READ; it may be the same 64KB cumulative point as
 * gas7.  Disassembly check: gas8 movem save/restore
 * (d1-d7/a0-a6 incl. a6=fp, a7 not included), argument stack
 * layout and sp cleanup are all correct.
 * gas9 changes vs gas8 (one variable back + pinpoint):
 *   - revert movem register save to gas7 wrappers
 *     (clobber d1,d2,a0,a1), eliminating that suspect
 *   - keep 8KB _READ chunks
 *   - S5 after EVERY chunk, so last done= value is visible
 *   - S4b line prints buf+size (end address)
 *
 * Bisection build for the gas6 install error on XM6
 * (error $000A, SR=$2004, PC=$00036840, after the /D line,
 * before the DIC= line).  Same loading logic as myfep_dic.c,
 * plus IOCS _B_PRINT stage lines (removed in gas33, see top).
 * Original header follows.
 *
 * myfep_dic.c - dictionary loading stage 1 (2026-12-20)
 *
 * Called from cmd_init (myfep_gas6.S) on the dedicated C stack,
 * after /D option parsing and the startup message.
 *
 * Loads the whole dictionary file named by /D into memory obtained
 * with DOS _MALLOC, and keeps the buffer address/size in the resident
 * globals dic_buf/dic_size for the next stage (libanthy hand-off).
 * libanthy is not linked yet.
 *
 * On any failure (/D not given, open error, empty file, out of
 * memory, short read) it returns an error line and leaves
 * dic_buf=0/dic_size=0; the driver stays resident with romaji
 * conversion only.  Driver installation itself never fails here.
 *
 * No libc: DOS calls are issued directly (.word 0xffXX opcodes,
 * arguments on the stack, same convention as dos_inline.h).
 * See GAS_README.md.
 */

/* Resident work area: dictionary buffer for the next stage.
 * .bss, zeroed by cmd_init before the call. */
#include "mofep.h"	/* dic_* / c_load_dic declarations */

void *dic_buf;
long dic_size;
void *dic_resident_end;

static char dic_msg_buf[512];
static const char *dic_fail_path;

/* --- DOS calls (Human68k, doscall.mac) --- */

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
	return ret;	/* handle, or negative error code */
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

static long dos_read(int handle, void *buf, long len)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.l %[len],%%sp@-\n\t"
		"move.l %[buf],%%sp@-\n\t"
		"move.w %[handle],%%sp@-\n\t"
		".word 0xff3f\n\t"	/* DOS _READ */
		"lea.l 10(%%sp),%%sp"
		: "=r" (ret)
		: [handle] "r" ((short)handle), [buf] "r" (buf),
		  [len] "r" (len)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;	/* bytes read, or negative error code */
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
	return ret;	/* new file position, or negative error code */
}



/* --- message building (no libc) --- */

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



/* --- load progress (gas33: one line, '*' per 64KB) --- */

static int dic_progress;	/* " DIC load ***" printed, no CRLF yet */

static void iocs_print(const char *msg)
{
	register const char *a1 __asm__ ("a1") = msg;
	/* preserve callee-saved regs: IOCS may clobber them */
	__asm__ __volatile__ (
		"movem.l %%d3-%%d7/%%a2-%%a6,-(%%sp)\n\t"
		"moveq.l #0x21,%%d0\n\t"	/* IOCS _B_PRINT */
		"trap #15\n\t"
		"movem.l (%%sp)+,%%d3-%%d7/%%a2-%%a6"
		:
		: "r" (a1)
		: "d0", "d1", "d2", "a0", "cc", "memory");
}

static const char *dic_fail(const char *reason, long code, int show_code)
{
	char *p = dic_msg_buf;

	if (dic_progress) {
		p = append_str(p, "\r\n");
		dic_progress = 0;
	}
	p = append_str(p, " DIC load failed: ");
	p = append_str(p, reason);
	if (show_code) {
		p = append_str(p, " (");
		p = append_long(p, code);
		p = append_str(p, ")");
	}
	if (dic_fail_path && dic_fail_path[0]) {
		p = append_str(p, " path=");
		p = append_str(p, dic_fail_path);
	}
	p = append_str(p, "\r\n");
	*p = '\0';
	return dic_msg_buf;
}

/* Load the dictionary at path.  Returns a NUL-terminated ASCII
 * status line for IOCS _B_PRINT on the GAS side, appended after
 * the " DIC load ***" progress printed here.
 * Success: dic_buf/dic_size set; line is " DONE" + CRLF
 * normally, or " DONE DIC=<size> bytes" + CRLF under /V.
 * Failure: dic_buf=0, dic_size=0, line explains the reason
 * (always shown, /V or not). */
const char *c_load_dic(const char *path, unsigned char *area,
		       const void *drv_base)
{
	long handle;
	long size;
	long done;
	unsigned char *buf;
	char *p;

	dic_buf = 0;
	dic_size = 0;
	dic_fail_path = path;
	dic_progress = 0;
	(void)drv_base;	/* was S0 overlap check; settled in gas10 */

	if (mofep_verbose) {
		/* banner proposal v3: Engine/Dictionary role lines
		 * before the DIC load line */
		char *q = dic_msg_buf;
		q = append_str(q, " Engine: Anthy (libanthy)\r\n");
		if (path && path[0]) {
			q = append_str(q, " Dictionary: ");
			q = append_str(q, path);
			q = append_str(q, "\r\n");
		} else
			q = append_str(q, " Dictionary: none"
				       " (romaji conversion only)\r\n");
		*q = '\0';
		iocs_print(dic_msg_buf);
	}

	if (!path || !path[0])
		return dic_fail("no /D option", 0, 0);

	handle = dos_open(path, 0);	/* mode 0 = read */
	if (handle < 0)
		return dic_fail("open error", handle, 1);

	size = dos_seek((int)handle, 0, 2);	/* seek to end = size */
	if (size <= 0) {
		dos_close((int)handle);
		return dic_fail("empty file or seek error", size, 1);
	}
	if (dos_seek((int)handle, 0, 0) < 0) {	/* back to head */
		dos_close((int)handle);
		return dic_fail("seek error", 0, 0);
	}

	if (size > 4L * 1024 * 1024) {
		dos_close((int)handle);
		return dic_fail("dictionary too large", size, 1);
	}
	buf = area;	/* after init code; kept via resident-end decl */

	iocs_print(" DIC load ");
	dic_progress = 1;
	done = 0;
	while (done < size) {
		long chunk = size - done;
		long n;
		if (chunk > 65536)
			chunk = 65536;
		n = dos_read((int)handle, buf + done, chunk);
		if (n <= 0)
			break;
		done += n;
		iocs_print("*");	/* one per 64KB chunk */
	}
	dos_close((int)handle);

	if (done != size)
		return dic_fail("read error, bytes read", done, 1);

	dic_buf = buf;
	dic_size = size;

	p = dic_msg_buf;
	dic_progress = 0;
	p = append_str(p, " DONE");
	if (mofep_verbose) {
		p = append_str(p, " (");
		p = append_long_comma(p, size);
		p = append_str(p, " bytes)");
	}
	p = append_str(p, "\r\n");
	*p = '\0';
	return dic_msg_buf;
}
