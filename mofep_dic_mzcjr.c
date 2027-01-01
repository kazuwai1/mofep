/* mofep_dic_mzcjr.c - MoFEP/M (Mzcjr) dictionary file I/O.
 *
 * Unlike MoFEP/A, the main dictionary is NOT loaded into memory.
 * c_load_dic() only records the /D path and the resident area
 * (dic_area, after the init code); mzcjr_init() in
 * mofep_mzcjr.c opens the main dictionary (MZCJR.DIC, M68D
 * format) at installation time and keeps the handle, reading
 * buckets on demand through the DOS callbacks below (header,
 * connection matrix and bucket index stay resident in the work
 * area).  The user dictionary (/U, MUSERDIC.TXT) and learning
 * file (/L, MLEARN.DAT) are opened lazily by libmzcjr at first
 * use, so their paths may use post-drive-rename drive names.
 *
 * No libc: DOS calls are issued directly (.word 0xffXX opcodes,
 * arguments on the stack).  These callbacks run both in cmd_init
 * context and during conversion (KEYINP hook context); the
 * Canna libRK port already proved conversion-time DOS file I/O
 * workable in this driver shape.
 */
#include "mofep.h"

void *dic_buf;		/* resident area base (dic_area) */
long dic_size;		/* unused in mzcjr build (kept for GAS) */
void *dic_resident_end;	/* set by mofep_mzcjr.c */
const char *mzcjr_dic_path;

static char dic_msg_buf[512];

/* --- DOS calls (Human68k, doscall.mac) --- */

static long dos_open_mode(const char *path, int mode)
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

static long dos_create(const char *path)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.w #0x20,%%sp@-\n\t"	/* archive attribute */
		"move.l %[path],%%sp@-\n\t"
		".word 0xff3c\n\t"	/* DOS _CREATE */
		"addq.l #6,%%sp"
		: "=r" (ret)
		: [path] "r" (path)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}

int mzcjr_dos_open(const char *path)
{
	return (int)dos_open_mode(path, 0);	/* read */
}

int mzcjr_dos_open_rw(const char *path, int create)
{
	if (create)
		return (int)dos_create(path);
	return (int)dos_open_mode(path, 2);	/* read/write */
}

int mzcjr_dos_close(int handle)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.w %[handle],%%sp@-\n\t"
		".word 0xff3e\n\t"	/* DOS _CLOSE */
		"addq.l #2,%%sp"
		: "=r" (ret)
		: [handle] "r" ((short)handle)
		: "d1", "d2", "a0", "a1", "memory");
	return (int)ret;
}

long mzcjr_dos_read(int handle, void *buf, long len)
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
	return ret;
}

long mzcjr_dos_write(int handle, const void *buf, long len)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.l %[len],%%sp@-\n\t"
		"move.l %[buf],%%sp@-\n\t"
		"move.w %[handle],%%sp@-\n\t"
		".word 0xff40\n\t"	/* DOS _WRITE */
		"lea.l 10(%%sp),%%sp"
		: "=r" (ret)
		: [handle] "r" ((short)handle), [buf] "r" (buf),
		  [len] "r" (len)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}

long mzcjr_dos_seek(int handle, long offset, int mode)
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

/* Record the /D path and resident area.  The dictionary itself
 * is opened by mzcjr_init() (mofep_mzcjr.c) right after this;
 * failure there is reported on its own line. */
const char *c_load_dic(const char *path, unsigned char *area,
		       const void *drv_base)
{
	char *p = dic_msg_buf;
	const char *s;
	(void)drv_base;
	dic_buf = area;
	dic_size = 0;
	mzcjr_dic_path = path;
	if (mofep_verbose) {
		const char *e = " Engine: mzcjr (libmzcjr)\r\n";
		while (*e)
			*p++ = *e++;
		if (path && path[0]) {
			const char *d = " Dictionary: ";
			long size = -1, segnum = -1;
			int h = mzcjr_dos_open(path);
			if (h >= 0) {
				unsigned char hdr[64];
				if (mzcjr_dos_read(h, hdr, sizeof hdr) ==
				    (long)sizeof hdr)
					/* M68D header: bucket_count BE16 @8 */
					segnum = ((long)hdr[8] << 8) | hdr[9];
				size = mzcjr_dos_seek(h, 0, 2);
				mzcjr_dos_close(h);
			}
			while (*d)
				*p++ = *d++;
			d = path;
			while (*d)
				*p++ = *d++;
			if (size >= 0) {
				char num[16];
				int n = 0;
				long v = size;
				*p++ = ' '; *p++ = '(';
				if (v == 0) num[n++] = '0';
				while (v > 0) { num[n++] = (char)('0' + v % 10); v /= 10; }
				while (n > 0) *p++ = num[--n];
				d = " bytes";
				while (*d) *p++ = *d++;
				if (segnum > 0) {
					d = ", ";
					while (*d) *p++ = *d++;
					n = 0; v = segnum;
					while (v > 0) { num[n++] = (char)('0' + v % 10); v /= 10; }
					while (n > 0) *p++ = num[--n];
					d = " buckets";
					while (*d) *p++ = *d++;
				}
				*p++ = ')';
			}
			*p++ = '\r'; *p++ = '\n';
		} else {
			const char *d =
				" Dictionary: none (romaji conversion only)\r\n";
			while (*d)
				*p++ = *d++;
		}
	}
	if (!path || !path[0]) {
		s = " DIC load failed: no /D option\r\n";
		dic_buf = 0;
	} else {
		s = " DIC open DONE (bucket cache)\r\n";
	}
	while (*s)
		*p++ = *s++;
	*p = '\0';
	return dic_msg_buf;
}
