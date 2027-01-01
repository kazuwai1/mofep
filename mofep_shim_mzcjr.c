/* mofep_shim_mzcjr.c - MoFEP/M (Mzcjr) minimal libc shim.
 *
 * libmzcjr is freestanding by design: it does no malloc and no
 * stdio, and its only external references are memcpy/memmove/
 * memset/memcmp (mofep_runtime.c), strlen/strcmp (below) and
 * libgcc helpers.  This shim therefore only provides:
 *   - the arena allocator interface mofep_conv.c and the /V
 *     display expect (shim_arena_* / shim_abort_count).  The
 *     arena is a safety net sized ARENA_SIZE (16KB) after the
 *     libmzcjr work buffer; nothing in this build allocates
 *     from it in normal operation.  A simple bump allocator is
 *     enough (free is a no-op).
 *   - strlen/strcmp for libmzcjr.
 *   - identity SJIS<->EUC bridge functions: the shared
 *     mofep_conv.c converts through anthy_bridge_*, but
 *     libmzcjr is Shift_JIS native, so both directions are a
 *     plain copy and anthy_bridge.c is not linked in this
 *     build.  Candidate strings, readings and commits all stay
 *     SJIS end to end.
 */

typedef unsigned int size_t;
#define NULL ((void *)0)

static unsigned char *arena_base, *arena_end, *arena_top;
static long arena_alloc_fail;
long shim_abort_count;

void shim_arena_init(void *base, long size)
{
	arena_base = (unsigned char *)(((unsigned long)base + 7) & ~7UL);
	arena_end = (unsigned char *)base + size;
	arena_top = arena_base;
	arena_alloc_fail = 0;
}
long shim_arena_used(void)
{
	return (long)(arena_top - arena_base);
}
long shim_arena_fail(void)
{
	return arena_alloc_fail;
}

void *malloc(size_t n)
{
	unsigned char *p;
	if (!arena_base) {
		arena_alloc_fail++;
		return NULL;
	}
	if (n == 0)
		n = 8;
	n = (n + 7) & ~(size_t)7;
	if (arena_top + n > arena_end) {
		arena_alloc_fail++;
		return NULL;
	}
	p = arena_top;
	arena_top += n;
	return p;
}
void free(void *p)
{
	(void)p;	/* bump arena: nothing to reclaim */
}
void *calloc(size_t nmemb, size_t n)
{
	size_t total = nmemb * n;
	unsigned char *p;
	size_t i;
	if (nmemb && total / nmemb != n)
		return NULL;
	p = malloc(total);
	if (p)
		for (i = 0; i < total; i++)
			p[i] = 0;
	return p;
}
void *realloc(void *p, size_t n)
{
	void *np = malloc(n);
	size_t i;
	if (!np)
		return NULL;
	if (p)
		for (i = 0; i < n; i++)
			((unsigned char *)np)[i] =
				((unsigned char *)p)[i];
	return np;
}

/* ---------- string functions libmzcjr references ---------- */
size_t strlen(const char *s)
{
	size_t n = 0;
	while (s[n])
		n++;
	return n;
}
int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return (unsigned char)*a - (unsigned char)*b;
}

/* ---------- identity bridge (SJIS native engine) ---------- */
static int bridge_copy(const char *src, char *dst, size_t dst_size)
{
	size_t i = 0;
	if (dst_size == 0)
		return -1;
	while (src[i]) {
		if (i + 1 >= dst_size) {
			dst[i] = '\0';
			return -1;
		}
		dst[i] = src[i];
		i++;
	}
	dst[i] = '\0';
	return (int)i;
}
int anthy_bridge_sjis_to_euc(const char *src, char *dst, size_t dst_size)
{
	return bridge_copy(src, dst, dst_size);
}
int anthy_bridge_euc_to_sjis(const char *src, char *dst, size_t dst_size)
{
	return bridge_copy(src, dst, dst_size);
}
