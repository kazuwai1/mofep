/* mofep_shim_rk.c - file I/O shim for libRK in the MoFEP driver
 * (mofepc.sys build only).
 *
 * libRK expects a ddhome directory tree:
 *   dic/canna/fuzokugo.cbd   grammar dictionary (RkwInitialize)
 *   dic/canna/dics.dir       system dictionary table
 *   dic/canna/main.cbd       main dictionary (synthesized name)
 *   dic/canna/learn.cld      frequency/learning file
 *   dic/user/mofep/dics.dir  user dictionary table
 *   dic/user/mofep/user.ctd  user text dictionary
 * This shim maps those virtual paths to the real /D /U /L files
 * named on the DEVICE= line, and serves the synthesized dics.dir
 * contents (built by mofep_rk.c from the /D member headers) from
 * memory.  Dictionary pages are then read on demand with
 * open/read/lseek in Canna style; the dictionary fd stays open
 * for the life of the driver, so conversion-time DOS calls are
 * read/lseek (plus write on learning sync / user-dic rewrite).
 *
 * NOTE: conversion runs in the CON device input-command context.
 * Whether DOS file calls are safe there (reentrancy) still needs
 * emulator / real-hardware verification.
 *
 * Other paths pass through to DOS unchanged ('/' converted to
 * '\\').  mkdir/chmod/umask are no-ops.  stat/fstat report the
 * real file size and a readable/writable mode.
 */
#include "mofep_rk.h"

typedef unsigned int size_t;
typedef int ssize_t;
#define NULL ((void *)0)

extern size_t strlen(const char *);
extern char *strcpy(char *, const char *);
extern int strcmp(const char *, const char *);
extern int strncmp(const char *, const char *, size_t);
extern void *memcpy(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern int *__errno(void);
#define errno (*__errno())
#define ENOENT 2
#define EINVAL 22

/* newlib fcntl values (libRK is compiled against newlib headers) */
#define O_ACCMODE 3
#define O_WRONLY  1
#define O_RDWR    2
#define O_CREAT   512
#define O_TRUNC   1024
#define O_APPEND  8

/* ---------- DOS calls (Human68k, .word 0xffXX) ---------- */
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
static long dos_create(const char *path, int atr)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.w %[atr],%%sp@-\n\t"
		"move.l %[path],%%sp@-\n\t"
		".word 0xff3c\n\t"	/* DOS _CREATE */
		"addq.l #6,%%sp"
		: "=r" (ret)
		: [path] "r" (path), [atr] "r" ((short)atr)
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
	return ret;
}
static long dos_write(int handle, const void *buf, long len)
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
static long dos_delete(const char *path)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.l %[path],%%sp@-\n\t"
		".word 0xff41\n\t"	/* DOS _DELETE */
		"addq.l #4,%%sp"
		: "=r" (ret)
		: [path] "r" (path)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}
static long dos_rename(const char *oldname, const char *newname)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.l %[newname],%%sp@-\n\t"
		"move.l %[oldname],%%sp@-\n\t"
		".word 0xff56\n\t"	/* DOS _RENAME (0xff86 is _MOVE) */
		"addq.l #8,%%sp"
		: "=r" (ret)
		: [oldname] "r" (oldname), [newname] "r" (newname)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}
static long dos_getdate(void)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (".word 0xff2a"	/* DOS _GETDATE */
		: "=r" (ret) :: "d1", "d2", "a0", "a1", "memory");
	return ret;
}
static long dos_gettime(void)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (".word 0xff2c"	/* DOS _GETTIME */
		: "=r" (ret) :: "d1", "d2", "a0", "a1", "memory");
	return ret;
}

/* ---------- virtual path mapping ---------- */
static const char *vfs_dic_path;	/* /D */
static const char *vfs_user_path;	/* /U */
static const char *vfs_learn_path;	/* /L */
static const char *vfs_sys_dicsdir;	/* synthesized, NUL-term. */
static const char *vfs_user_dicsdir;

void rk_vfs_set_paths(const char *dic, const char *user,
		      const char *learn)
{
	vfs_dic_path = dic;
	vfs_user_path = user;
	vfs_learn_path = learn;
}
void rk_vfs_set_dicsdir(const char *sys_dir, const char *user_dir)
{
	vfs_sys_dicsdir = sys_dir;
	vfs_user_dicsdir = user_dir;
}

/* backup name for the user dictionary: replace extension with BAK
 * (tempdic.c writes #user.ctd then renames over user.ctd) */
static char user_backup_path[160];
static const char *make_user_backup(void)
{
	int i, dot = -1;
	if (!vfs_user_path || !vfs_user_path[0])
		return NULL;
	for (i = 0; vfs_user_path[i] && i < 150; i++) {
		user_backup_path[i] = vfs_user_path[i];
		if (vfs_user_path[i] == '.')
			dot = i;
		if (vfs_user_path[i] == '\\' || vfs_user_path[i] == '/')
			dot = -1;
	}
	user_backup_path[i] = '\0';
	if (dot >= 0)
		strcpy(user_backup_path + dot, ".BAK");
	else
		strcpy(user_backup_path + i, ".BAK");
	return user_backup_path;
}

enum vkind { VK_REAL, VK_MEM, VK_SINK, VK_NONE };
struct vmap {
	enum vkind kind;
	const char *real;	/* VK_REAL */
	const char *mem;	/* VK_MEM */
};

static struct vmap map_path(const char *path)
{
	struct vmap m;
	m.kind = VK_NONE; m.real = NULL; m.mem = NULL;
	if (!path)
		return m;
	if (!strcmp(path, "dic/canna/dics.dir") ||
	    !strcmp(path, "dic/canna/#dics.dir")) {
		m.kind = VK_MEM; m.mem = vfs_sys_dicsdir;
	} else if (!strcmp(path, "dic/user/mofep/dics.dir") ||
		   !strcmp(path, "dic/user/mofep/#dics.dir")) {
		m.kind = VK_MEM; m.mem = vfs_user_dicsdir;
	} else if (!strcmp(path, "dic/canna/fuzokugo.cbd") ||
		   !strcmp(path, "dic/canna/main.cbd")) {
		m.kind = VK_REAL; m.real = vfs_dic_path;
	} else if (!strcmp(path, "dic/canna/learn.cld")) {
		m.kind = VK_REAL; m.real = vfs_learn_path;
	} else if (!strcmp(path, "dic/user/mofep/user.ctd")) {
		m.kind = VK_REAL; m.real = vfs_user_path;
	} else if (!strcmp(path, "dic/user/mofep/#user.ctd")) {
		m.kind = VK_REAL; m.real = make_user_backup();
	} else if (!strncmp(path, "dic/", 4)) {
		/* other virtual-tree files (frqN.cld, usrN.ctd, ...):
		 * not created by this driver; report absence */
		m.kind = VK_NONE;
	} else {
		m.kind = VK_REAL; m.real = path;
	}
	if (m.kind == VK_REAL && (!m.real || !m.real[0]))
		m.kind = VK_NONE;
	if (m.kind == VK_MEM && !m.mem)
		m.kind = VK_NONE;
	return m;
}

/* ---------- fd table ---------- */
#define MAXFD 24
#define FD_BASE 16
struct vfd {
	int used;
	enum vkind kind;
	int dos_handle;		/* VK_REAL */
	const char *mem;	/* VK_MEM */
	long pos;
	long size;
};
static struct vfd vfds[MAXFD];

static struct vfd *fd_get(int fd)
{
	int i = fd - FD_BASE;
	if (i < 0 || i >= MAXFD || !vfds[i].used)
		return NULL;
	return &vfds[i];
}
static int fd_alloc(void)
{
	int i;
	for (i = 0; i < MAXFD; i++)
		if (!vfds[i].used) {
			vfds[i].used = 1;
			return i + FD_BASE;
		}
	return -1;
}

/* copy a real path converting '/' to '\\' for DOS */
static char dos_path_buf[192];
static const char *dos_path(const char *path)
{
	int i;
	for (i = 0; path[i] && i < 190; i++)
		dos_path_buf[i] = path[i] == '/' ? '\\' : path[i];
	dos_path_buf[i] = '\0';
	return dos_path_buf;
}

/* Real existence check for the /U file, bypassing the virtual
 * mapping.  The DD scan at engine init must register the user
 * dictionary even when the file is not there yet (install-time
 * drive letters may differ from runtime), so open() below
 * reports a dummy empty file for it, and the wrapper checks
 * the real file before actually mounting. */
static int user_dic_deferred = 1;
void rk_vfs_user_dic_defer(int on) { user_dic_deferred = on; }
static int learn_dic_deferred = 1;
void rk_vfs_learn_dic_defer(int on) { learn_dic_deferred = on; }

static int real_file_exists(const char *path)
{
	long h;
	if (!path || !path[0])
		return 0;
	h = dos_open(dos_path(path), 0);
	if (h < 0)
		return 0;
	dos_close((int)h);
	return 1;
}
int rk_vfs_user_dic_exists(void)
{
	return real_file_exists(vfs_user_path);
}
int rk_vfs_learn_dic_exists(void)
{
	return real_file_exists(vfs_learn_path);
}

int open(const char *path, int flags, ...)
{
	struct vmap m = map_path(path);
	int fd;
	struct vfd *v;
	int acc = flags & O_ACCMODE;

	if (m.kind == VK_NONE) {
		errno = ENOENT;
		return -1;
	}
	fd = fd_alloc();
	if (fd < 0)
		return -1;
	v = fd_get(fd);
	v->kind = m.kind;
	v->pos = 0;
	v->dos_handle = -1;
	v->mem = NULL;
	v->size = 0;

	if (m.kind == VK_MEM) {
		if (acc != 0 && (flags & O_TRUNC)) {
			/* dics.dir rewrite: discard (synthesized
			 * content stays authoritative) */
			v->kind = VK_SINK;
			return fd;
		}
		v->mem = m.mem;
		v->size = (long)strlen(m.mem);
		return fd;
	}
	/* VK_REAL */
	if (learn_dic_deferred && acc == 0 && !(flags & O_CREAT) &&
	    !strcmp(path, "dic/canna/learn.cld")) {
		/* Lazy /L open: same registration dummy as /U
		 * below; do not touch the runtime-drive path
		 * during engine init. */
		v->kind = VK_MEM;
		v->mem = "";
		v->size = 0;
		return fd;
	}
	if (user_dic_deferred && acc == 0 && !(flags & O_CREAT) &&
	    !strcmp(path, "dic/user/mofep/user.ctd")) {
		/* Lazy /U mount: do not touch the real path at all
		 * during engine init (its drive letter is the
		 * runtime one, not the install-time one); report
		 * an empty file so the DD scan registers the
		 * dictionary.  The wrapper clears this and checks
		 * the real file before mounting. */
		v->kind = VK_MEM;
		v->mem = "";
		v->size = 0;
		return fd;
	}
	{
		const char *rp = dos_path(m.real);
		long h;
		if ((flags & O_CREAT) && (flags & O_TRUNC)) {
			h = dos_create(rp, 0x20); /* archive */
		} else if (flags & O_CREAT) {
			h = dos_open(rp, acc);
			if (h < 0)
				h = dos_create(rp, 0x20);
		} else {
			h = dos_open(rp, acc);
		}
		if (h < 0) {
			v->used = 0;
			errno = ENOENT;
			return -1;
		}
		v->dos_handle = (int)h;
		if (flags & O_APPEND)
			dos_seek((int)h, 0, 2);
		return fd;
	}
}

int close(int fd)
{
	struct vfd *v = fd_get(fd);
	if (!v)
		return -1;
	if (v->kind == VK_REAL && v->dos_handle >= 0)
		dos_close(v->dos_handle);
	v->used = 0;
	return 0;
}

ssize_t read(int fd, void *buf, size_t len)
{
	struct vfd *v = fd_get(fd);
	long n;
	if (!v)
		return -1;
	if (v->kind == VK_MEM) {
		long avail = v->size - v->pos;
		if (avail <= 0)
			return 0;
		if ((long)len > avail)
			len = (size_t)avail;
		memcpy(buf, v->mem + v->pos, len);
		v->pos += (long)len;
		return (ssize_t)len;
	}
	if (v->kind != VK_REAL)
		return -1;
	n = dos_read(v->dos_handle, buf, (long)len);
	return n < 0 ? -1 : (ssize_t)n;
}

ssize_t write(int fd, const void *buf, size_t len)
{
	struct vfd *v = fd_get(fd);
	long n;
	if (!v)
		return -1;
	if (v->kind == VK_SINK || v->kind == VK_MEM)
		return (ssize_t)len;	/* discard */
	if (v->kind != VK_REAL)
		return -1;
	n = dos_write(v->dos_handle, buf, (long)len);
	return n < 0 ? -1 : (ssize_t)n;
}

long lseek(int fd, long offset, int whence)
{
	struct vfd *v = fd_get(fd);
	long n;
	if (!v)
		return -1;
	if (v->kind == VK_MEM || v->kind == VK_SINK) {
		long base = whence == 0 ? 0 :
			    whence == 1 ? v->pos : v->size;
		v->pos = base + offset;
		if (v->pos < 0)
			v->pos = 0;
		return v->pos;
	}
	if (v->kind != VK_REAL)
		return -1;
	n = dos_seek(v->dos_handle, offset, whence);
	return n;
}

/* newlib struct stat: size 72, st_mode at 4, st_size at 16
 * (verified against elf2x68k newlib headers) */
static void fill_stat(void *st, long size)
{
	unsigned char *p = (unsigned char *)st;
	memset(p, 0, 72);
	*(unsigned short *)(p + 4) = 0100666; /* S_IFREG|0666 */
	*(long *)(p + 16) = size;
}

static long real_file_size(const char *real)
{
	long h = dos_open(dos_path(real), 0);
	long size;
	if (h < 0)
		return -1;
	size = dos_seek((int)h, 0, 2);
	dos_close((int)h);
	return size;
}

int stat(const char *path, void *st)
{
	struct vmap m = map_path(path);
	long size;
	if (m.kind == VK_MEM) {
		fill_stat(st, (long)strlen(m.mem));
		return 0;
	}
	if (m.kind != VK_REAL)
		return -1;
	size = real_file_size(m.real);
	if (size < 0)
		return -1;
	fill_stat(st, size);
	return 0;
}

int fstat(int fd, void *st)
{
	struct vfd *v = fd_get(fd);
	long cur, size;
	if (!v)
		return -1;
	if (v->kind == VK_MEM || v->kind == VK_SINK) {
		fill_stat(st, v->size);
		return 0;
	}
	if (v->kind != VK_REAL)
		return -1;
	cur = dos_seek(v->dos_handle, 0, 1);
	size = dos_seek(v->dos_handle, 0, 2);
	dos_seek(v->dos_handle, cur, 0);
	if (size < 0)
		return -1;
	fill_stat(st, size);
	return 0;
}

int mkdir(const char *path, int mode)
{
	(void)path; (void)mode;
	return 0;	/* virtual tree always exists */
}
int chmod(const char *path, int mode)
{
	(void)path; (void)mode;
	return 0;
}
int umask(int mask)
{
	(void)mask;
	return 0;
}

int unlink(const char *path)
{
	struct vmap m = map_path(path);
	if (m.kind == VK_MEM || m.kind == VK_SINK)
		return 0;
	if (m.kind != VK_REAL)
		return -1;
	return dos_delete(dos_path(m.real)) < 0 ? -1 : 0;
}

int rename(const char *oldpath, const char *newpath)
{
	struct vmap mo = map_path(oldpath);
	struct vmap mn = map_path(newpath);
	char oldbuf[192];
	long r;
	if (mo.kind == VK_MEM || mn.kind == VK_MEM)
		return 0;	/* dics.dir rewrite: discard */
	if (mo.kind != VK_REAL || mn.kind != VK_REAL)
		return -1;
	strcpy(oldbuf, dos_path(mo.real));
	dos_delete(dos_path(mn.real));	/* DOS rename needs absent dst */
	r = dos_rename(oldbuf, dos_path(mn.real));
	if (r >= 0)
		return 0;
	/* Fallback: copy + delete.  run68's _RENAME does not
	 * convert backslashes in paths, so it fails there even
	 * though the same call is correct on Human68k; the copy
	 * path also covers cross-directory cases. */
	{
		static unsigned char buf[1024];
		char newbuf[192];
		long in, out, n;
		strcpy(newbuf, dos_path(mn.real));
		in = dos_open(oldbuf, 0);
		if (in < 0)
			return -1;
		out = dos_create(newbuf, 0x20);
		if (out < 0) {
			dos_close((int)in);
			return -1;
		}
		while ((n = dos_read((int)in, buf, sizeof buf)) > 0) {
			if (dos_write((int)out, buf, n) != n) {
				dos_close((int)in);
				dos_close((int)out);
				return -1;
			}
		}
		dos_close((int)in);
		dos_close((int)out);
		if (n < 0)
			return -1;
		dos_delete(oldbuf);
		return 0;
	}
}

/* ---------- stdio subset over the fd layer ---------- */
struct rk_file {
	int fd;
	int used;
};
static struct rk_file rk_files[8];

void *fopen(const char *name, const char *mode)
{
	int flags = 0;
	int i, fd;
	if (!mode)
		return NULL;
	if (mode[0] == 'r')
		flags = (mode[1] == '+') ? O_RDWR : 0;
	else if (mode[0] == 'w')
		flags = ((mode[1] == '+') ? O_RDWR : O_WRONLY) |
			O_CREAT | O_TRUNC;
	else if (mode[0] == 'a')
		flags = ((mode[1] == '+') ? O_RDWR : O_WRONLY) |
			O_CREAT | O_APPEND;
	else
		return NULL;
	fd = open(name, flags);
	if (fd < 0)
		return NULL;
	for (i = 0; i < 8; i++) {
		if (!rk_files[i].used) {
			rk_files[i].used = 1;
			rk_files[i].fd = fd;
			return &rk_files[i];
		}
	}
	close(fd);
	return NULL;
}

int fclose(void *fp)
{
	struct rk_file *f = (struct rk_file *)fp;
	if (!f || !f->used)
		return -1;
	close(f->fd);
	f->used = 0;
	return 0;
}

int fflush(void *fp)
{
	(void)fp;
	return 0;
}

char *fgets(char *buf, int n, void *fp)
{
	struct rk_file *f = (struct rk_file *)fp;
	int i = 0;
	if (!f || !f->used || n <= 1)
		return NULL;
	while (i < n - 1) {
		char c;
		ssize_t r = read(f->fd, &c, 1);
		if (r <= 0)
			break;
		buf[i++] = c;
		if (c == '\n') {
			/* text-mode semantics: strip CR of CRLF.
			 * libRK text-dictionary parsing silently
			 * skips entries whose candidate ends in CR
			 * (verified on run68). */
			if (i >= 2 && buf[i - 2] == '\r') {
				buf[i - 2] = '\n';
				i--;
			}
			break;
		}
	}
	if (i == 0)
		return NULL;
	buf[i] = '\0';
	return buf;
}

int fgetc(void *fp)
{
	struct rk_file *f = (struct rk_file *)fp;
	unsigned char c;
	if (!f || !f->used)
		return -1;
	return read(f->fd, &c, 1) == 1 ? c : -1;
}

size_t fread(void *p, size_t s, size_t n, void *fp)
{
	struct rk_file *f = (struct rk_file *)fp;
	ssize_t r;
	if (!f || !f->used || s == 0)
		return 0;
	r = read(f->fd, p, s * n);
	return r <= 0 ? 0 : (size_t)r / s;
}

size_t fwrite(const void *p, size_t s, size_t n, void *fp)
{
	struct rk_file *f = (struct rk_file *)fp;
	ssize_t r;
	if (!f || !f->used || s == 0)
		return 0;
	r = write(f->fd, p, s * n);
	return r <= 0 ? 0 : (size_t)r / s;
}

int fseek(void *fp, long off, int whence)
{
	struct rk_file *f = (struct rk_file *)fp;
	if (!f || !f->used)
		return -1;
	return lseek(f->fd, off, whence) < 0 ? -1 : 0;
}

long ftell(void *fp)
{
	struct rk_file *f = (struct rk_file *)fp;
	if (!f || !f->used)
		return -1;
	return lseek(f->fd, 0, 1);
}

int fileno(void *fp)
{
	struct rk_file *f = (struct rk_file *)fp;
	return (f && f->used) ? f->fd : -1;
}

int fputs(const char *s, void *fp)
{
	struct rk_file *f = (struct rk_file *)fp;
	if (!f || !f->used)
		return -1;	/* stderr etc.: discard */
	return write(f->fd, s, strlen(s)) < 0 ? -1 : 0;
}

/* fputc is provided by mofep_shim.c as a no-op; libRK uses it only
 * for log/debug output, so that is fine. */

/* ---------- misc libc bits libRK references ---------- */
char *strrchr(const char *s, int c)
{
	const char *last = NULL;
	for (; *s; s++)
		if (*s == (char)c)
			last = s;
	if (c == 0)
		return (char *)s;
	return (char *)last;
}

char *stpcpy(char *dst, const char *src)
{
	while ((*dst = *src) != '\0') {
		dst++;
		src++;
	}
	return dst;
}

/* days since epoch for a civil date (Howard Hinnant's algorithm) */
static long days_from_civil(int y, int m, int d)
{
	y -= m <= 2;
	{
		long era = (y >= 0 ? y : y - 399) / 400;
		long yoe = y - era * 400;
		long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
		long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
		return era * 146097 + doe - 719468;
	}
}

long time(long *t)
{
	/* DOS _GETDATE: bits: year(1980+)-7, month-4, day-5 in low word
	 * DOS _GETTIME: hour-5, min-6, sec/2-5 in low word.
	 * JST assumed; exactness only matters for header timestamps. */
	long date = dos_getdate() & 0xffff;
	long tm = dos_gettime() & 0xffff;
	int year = 1980 + (int)(date >> 9);
	int mon = (int)((date >> 5) & 0xf);
	int day = (int)(date & 0x1f);
	int hour = (int)(tm >> 11);
	int min = (int)((tm >> 5) & 0x3f);
	int sec = (int)(tm & 0x1f) * 2;
	long v;
	if (mon < 1 || mon > 12 || day < 1 || day > 31)
		v = 0;
	else
		v = days_from_civil(year, mon, day) * 86400L +
		    hour * 3600L + min * 60L + sec - 9L * 3600L;
	if (t)
		*t = v;
	return v;
}

char *ctime(const long *t)
{
	/* libRK embeds this in dics.dir / user-dic headers; a fixed
	 * format string is sufficient (real date not critical). */
	static char buf[32];
	(void)t;
	strcpy(buf, "Thu Jan  1 00:00:00 1970\n");
	return buf;
}
