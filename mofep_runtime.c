/* mofep_runtime.c - MoFEP minimal runtime (single-source, from gas41) for -nostdlib C code (2026-12-19)
 *
 * gcc may emit calls to memcpy/memset/memmove/memcmp even with
 * -ffreestanding.  Provide implementations here instead of
 * linking libc.  32-bit multiply/divide helpers (__mulsi3, __divsi3,
 * ...) come from libgcc (-lgcc), which is compiler runtime only.
 * No malloc/printf/file I/O: those need a design of their own
 * (see GAS_README.md, dictionary loading stage).
 * gas17: word-wise copy/fill when alignment allows.
 */

typedef unsigned int size_t;

/* libRK build: nonzero while the /U user dictionary or /L
 * learning file could not be
 * opened at first use (lazy mount, mofep_rk.c).  draw_sysline in
 * mofep.S appends an error note while this is set.  Always 0 in
 * the libanthy build. */
long rk_user_dic_error;
long rk_learn_dic_error;

void *memcpy(void *dst, const void *src, size_t n)
{
	unsigned char *d = (unsigned char *)dst;
	const unsigned char *s = (const unsigned char *)src;

	if ((((unsigned long)d | (unsigned long)s) & 3) == 0) {
		while (n >= 4) {
			*(unsigned int *)d = *(const unsigned int *)s;
			d += 4; s += 4; n -= 4;
		}
	} else if ((((unsigned long)d | (unsigned long)s) & 1) == 0) {
		while (n >= 2) {
			*(unsigned short *)d = *(const unsigned short *)s;
			d += 2; s += 2; n -= 2;
		}
	}
	while (n--)
		*d++ = *s++;
	return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
	unsigned char *d = (unsigned char *)dst;
	const unsigned char *s = (const unsigned char *)src;

	if (d < s) {
		return memcpy(dst, src, n);
	} else if (d > s) {
		d += n;
		s += n;
		if ((((unsigned long)d | (unsigned long)s) & 3) == 0) {
			while (n >= 4) {
				d -= 4; s -= 4; n -= 4;
				*(unsigned int *)d =
					*(const unsigned int *)s;
			}
		}
		while (n--)
			*--d = *--s;
	}
	return dst;
}

void *memset(void *dst, int c, size_t n)
{
	unsigned char *d = (unsigned char *)dst;
	unsigned char v = (unsigned char)c;

	if (((unsigned long)d & 3) == 0 && n >= 4) {
		unsigned int w = v | (v << 8) | (v << 16) |
			((unsigned int)v << 24);
		while (n >= 4) {
			*(unsigned int *)d = w;
			d += 4; n -= 4;
		}
	}
	while (n--)
		*d++ = v;
	return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const unsigned char *p = (const unsigned char *)a;
	const unsigned char *q = (const unsigned char *)b;

	while (n--) {
		if (*p != *q)
			return (int)*p - (int)*q;
		p++;
		q++;
	}
	return 0;
}
