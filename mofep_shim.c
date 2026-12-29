/* mofep_shim.c - MoFEP minimal libc shim (single-source, from gas41) for libanthy in device driver (gas11, allocator gas16)
 *
 * libanthy (x68k-obj-driver/libanthy.a, no-learn) was compiled against
 * newlib headers; instead of linking newlib (stdio/malloc need syscall
 * layer, _sbrk etc.), provide exactly the symbols it references:
 *   - malloc/calloc/realloc/free: arena allocator.  The arena is set
 *     up by c_engine_init() right after the dictionary buffer and is
 *     kept resident via the resident-end declaration (cmd_init cannot
 *     use DOS _MALLOC: gas6-9 lesson).  No DOS calls during conversion.
 *   - string/memory functions, qsort/bsearch, atoi
 *   - sprintf/snprintf/sscanf: mini implementations covering the
 *     formats libanthy actually uses (%s %d %x %05d %08x %[^..] ...)
 *   - printf/fprintf/vfprintf/puts/putchar/fputc: no-op (debug/log
 *     output discarded; anthy_log goes to stderr and is dropped)
 *   - fopen/fclose/fread/fwrite/fgets/fgetc/fseek/ftell/stat etc.:
 *     minimal DOS-backed implementation for the user dictionary
 *     (/U, read-only scan) and learning record (/L base + journal
 *     append).  Files are opened lazily by libanthy on first
 *     conversion, never at driver install time.  fprintf/fputc
 *     write only to shim files; other streams (stderr) are dropped.
 *   - getenv: NULL, time: 0, abort/exit: record + return (never hang
 *     the boot; shim_abort_count is reported in the /V startup line)
 *   - _ctype_ table and _impure_ptr for newlib ctype/stderr macros
 * pow/sqrt/exp and double helpers come from libm/libgcc.
 */

typedef unsigned int size_t;
typedef int ssize_t;
#define NULL ((void *)0)

/* size-class free-list arena allocator (gas16) */
struct blk { size_t size; struct blk *next; };
#define HDR ((sizeof(struct blk) + 7) & ~(size_t)7)
static const unsigned short classes[] = {
 16,32,48,64,80,96,128,160,192,256,320,384,512,640,768,
 1024,1280,1536,2048,2560,3072,4096
};
#define NCLASS (sizeof(classes)/sizeof(classes[0]))
static unsigned char *arena_base, *arena_end, *arena_top;
static struct blk *bins[NCLASS];
static struct blk *large_list;
static long arena_alloc_fail;
long shim_abort_count;
void shim_arena_init(void *base, long size){
 arena_base=(unsigned char*)(((unsigned long)base+7)&~7UL);
 arena_end=(unsigned char*)base+size; arena_top=arena_base;
 arena_alloc_fail=0; large_list=NULL;
 for(unsigned i=0;i<NCLASS;i++) bins[i]=NULL;
}
long shim_arena_used(void){return (long)(arena_top-arena_base);}
long shim_arena_fail(void){return arena_alloc_fail;}
static int class_of(size_t n){
 /* gas17: 96B以下は16B刻みクラスへ直接引く (malloc/freeのたびに走る) */
 if(n<=96) return n<=16?0:(int)((n+15)/16)-1;
 for(unsigned i=6;i<NCLASS;i++)if(n<=classes[i])return i;
 return -1;
}
#ifdef MOFEP_RK_TEST
/* Emergency arena for allocations before shim_arena_init()
 * (crt0 argv handling in the run68 wrapper test).  Not compiled
 * into the driver: nothing may allocate before c_engine_init()
 * there, and the buffer would only waste resident memory. */
static unsigned char emergency_arena[32768];
#endif
void *malloc(size_t n){
 struct blk *b; int ci;
 if(!arena_base){
#ifdef MOFEP_RK_TEST
   shim_arena_init(emergency_arena, sizeof emergency_arena);
#else
   arena_alloc_fail++; return NULL;
#endif
 }
 if(n==0)n=8;
 ci=class_of(n);
 if(ci>=0){
   if(bins[ci]){b=bins[ci];bins[ci]=b->next;return (unsigned char*)b+HDR;}
   n=classes[ci];
 } else {
   /* large: first-fit in large free list */
   struct blk **pp=&large_list;
   while(*pp){ if((*pp)->size>=n){b=*pp;*pp=b->next;return (unsigned char*)b+HDR;} pp=&(*pp)->next; }
   n=(n+7)&~(size_t)7;
 }
 if(arena_top+HDR+n>arena_end){
   /* bump exhausted: try splitting a larger free block */
   for(unsigned i=(ci>=0?ci+1:0);i<NCLASS;i++){
     if(bins[i] && classes[i]>=n+HDR+16){
       b=bins[i];bins[i]=b->next;
       struct blk *rem=(struct blk*)((unsigned char*)b+HDR+n);
       rem->size=b->size-n-HDR; rem->next=NULL;
       /* put remainder in its bin if exact class, else large list */
       int ri=class_of(rem->size);
       if(ri>=0 && classes[ri]==rem->size){rem->next=bins[ri];bins[ri]=rem;}
       else {rem->next=large_list;large_list=rem;}
       b->size=n; return (unsigned char*)b+HDR;
     }
   }
   arena_alloc_fail++; return NULL;
 }
 b=(struct blk*)arena_top; arena_top+=HDR+n;
 b->size=n; b->next=NULL;
 return (unsigned char*)b+HDR;
}
void free(void *p){
 struct blk *b; int ci;
 if(!p||!arena_base)return;
 b=(struct blk*)((unsigned char*)p-HDR);
 ci=class_of(b->size);
 if(ci>=0 && classes[ci]==b->size){b->next=bins[ci];bins[ci]=b;}
 else {b->next=large_list;large_list=b;}
}
void *calloc(size_t nmemb,size_t n){
 size_t total=nmemb*n; unsigned char *p;
 if(nmemb && total/nmemb!=n)return NULL;
 p=malloc(total);
 if(p){size_t i=0; while(i+4<=total){*(unsigned int*)(p+i)=0;i+=4;} while(i<total)p[i++]=0;}
 return p;
}
void *realloc(void *p,size_t n){
 struct blk *b; void *np; size_t copy;
 if(!p)return malloc(n);
 if(n==0){free(p);return NULL;}
 b=(struct blk*)((unsigned char*)p-HDR);
 if(b->size>=n)return p;
 /* gas17: 成長時は最低2倍確保して再コピー回数を減らす */
 np=malloc(n > b->size*2 ? n : b->size*2); if(!np)return NULL;
 copy=b->size<n?b->size:n;
 {size_t i=0;while(i+4<=copy){*(unsigned int*)((unsigned char*)np+i)=*(unsigned int*)((unsigned char*)p+i);i+=4;}while(i<copy){((unsigned char*)np)[i]=((unsigned char*)p)[i];i++;}}
 free(p); return np;
}

/* ---------- string / memory (memcpy etc. in myfep_runtime.c) ---------- */
size_t strlen(const char *s)
{
	size_t n = 0;
	while (s[n])
		n++;
	return n;
}
char *strcpy(char *d, const char *s)
{
	char *r = d;
	while ((*d++ = *s++))
		;
	return r;
}
char *strncpy(char *d, const char *s, size_t n)
{
	size_t i;
	for (i = 0; i < n && s[i]; i++)
		d[i] = s[i];
	for (; i < n; i++)
		d[i] = 0;
	return d;
}
char *strcat(char *d, const char *s)
{
	strcpy(d + strlen(d), s);
	return d;
}
int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n)
{
	size_t i;
	for (i = 0; i < n; i++) {
		if (a[i] != b[i] || !a[i])
			return (unsigned char)a[i] - (unsigned char)b[i];
	}
	return 0;
}
char *strchr(const char *s, int c)
{
	for (;; s++) {
		if (*s == (char)c)
			return (char *)s;
		if (!*s)
			return NULL;
	}
}
char *strdup(const char *s)
{
	size_t n = strlen(s) + 1;
	char *p = malloc(n);
	size_t i;
	if (p)
		for (i = 0; i < n; i++)
			p[i] = s[i];
	return p;
}
int atoi(const char *s)
{
	int sign = 1, v = 0;
	while (*s == ' ' || *s == '\t' || *s == '\n')
		s++;
	if (*s == '-') {
		sign = -1;
		s++;
	} else if (*s == '+')
		s++;
	while (*s >= '0' && *s <= '9')
		v = v * 10 + (*s++ - '0');
	return sign * v;
}

/* ---------- qsort / bsearch ---------- */
static void swap_bytes(unsigned char *a, unsigned char *b, size_t n)
{
	/* gas17: ワード単位スワップ */
	if (((unsigned long)a & 3) == 0 && ((unsigned long)b & 3) == 0) {
		while (n >= 4) {
			unsigned int t = *(unsigned int *)a;
			*(unsigned int *)a = *(unsigned int *)b;
			*(unsigned int *)b = t;
			a += 4; b += 4; n -= 4;
		}
	}
	while (n--) {
		unsigned char t = *a;
		*a++ = *b;
		*b++ = t;
	}
}
/* gas17: 挿入ソートのみだったqsortをクイックソート化。
 * 比較関数は候補比較等で重いため比較回数を減らす。
 * 小さい区間は挿入ソート、ピボットは中央要素。 */
static void qsort_rec(unsigned char *b, size_t nmemb, size_t size,
		      int (*cmp)(const void *, const void *))
{
	while (nmemb > 16) {
		unsigned char *pivot = b + (nmemb / 2) * size;
		size_t i = 0, j = nmemb - 1;
		swap_bytes(pivot, b + (nmemb - 1) * size, size);
		pivot = b + (nmemb - 1) * size;
		for (;;) {
			while (i < j && cmp(b + i * size, pivot) < 0)
				i++;
			while (i < j && cmp(b + j * size, pivot) > 0)
				j--;
			if (i >= j)
				break;
			swap_bytes(b + i * size, b + j * size, size);
			i++;
			if (j > 0)
				j--;
		}
		/* i = ピボットの入る位置の候補。確定させる */
		{
			size_t k = i;
			while (k < nmemb - 1 && cmp(b + k * size, pivot) < 0)
				k++;
			swap_bytes(b + k * size, pivot, size);
			/* 小さい側を再帰、大きい側をループ */
			if (k < nmemb / 2) {
				qsort_rec(b, k, size, cmp);
				b = b + (k + 1) * size;
				nmemb = nmemb - k - 1;
			} else {
				qsort_rec(b + (k + 1) * size,
					  nmemb - k - 1, size, cmp);
				nmemb = k;
			}
		}
	}
	{
		size_t i, j;
		for (i = 1; i < nmemb; i++)
			for (j = i; j > 0 &&
			     cmp(b + (j - 1) * size, b + j * size) > 0; j--)
				swap_bytes(b + (j - 1) * size,
					   b + j * size, size);
	}
}
void qsort(void *base, size_t nmemb, size_t size,
	   int (*cmp)(const void *, const void *))
{
	if (nmemb < 2 || size == 0)
		return;
	qsort_rec((unsigned char *)base, nmemb, size, cmp);
}
void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
	      int (*cmp)(const void *, const void *))
{
	const unsigned char *b = base;
	size_t lo = 0, hi = nmemb;
	while (lo < hi) {
		size_t mid = (lo + hi) / 2;
		int c = cmp(key, b + mid * size);
		if (c == 0)
			return (void *)(b + mid * size);
		if (c < 0)
			hi = mid;
		else
			lo = mid + 1;
	}
	return NULL;
}

/* ---------- mini printf family ---------- */
typedef __builtin_va_list va_list;
#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_arg(ap, type) __builtin_va_arg(ap, type)
#define va_end(ap) __builtin_va_end(ap)

struct out {
	char *buf;
	size_t size;	/* 0 = count only */
	size_t len;
};
static void out_ch(struct out *o, char c)
{
	if (o->size && o->len + 1 < o->size)
		o->buf[o->len] = c;
	o->len++;
}
static void out_str(struct out *o, const char *s, int width, int left)
{
	int n = 0, i;
	if (!s)
		s = "(null)";
	while (s[n])
		n++;
	if (!left)
		for (i = n; i < width; i++)
			out_ch(o, ' ');
	for (i = 0; i < n; i++)
		out_ch(o, s[i]);
	if (left)
		for (i = n; i < width; i++)
			out_ch(o, ' ');
}
static void out_num(struct out *o, unsigned long v, int base, int upper,
		    int width, int zero, int left, int sign)
{
	char digits[16];
	int n = 0, i, total;
	if (v == 0)
		digits[n++] = '0';
	while (v) {
		int d = v % base;
		digits[n++] = (char)(d < 10 ? '0' + d :
				     (upper ? 'A' : 'a') + d - 10);
		v /= base;
	}
	total = n + (sign ? 1 : 0);
	if (!left && !zero)
		for (i = total; i < width; i++)
			out_ch(o, ' ');
	if (sign)
		out_ch(o, '-');
	if (!left && zero)
		for (i = total; i < width; i++)
			out_ch(o, '0');
	for (i = n - 1; i >= 0; i--)
		out_ch(o, digits[i]);
	if (left)
		for (i = total; i < width; i++)
			out_ch(o, ' ');
}

static int mini_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
	struct out o;
	o.buf = buf;
	o.size = size;
	o.len = 0;
	while (*fmt) {
		int width = 0, zero = 0, left = 0, lng = 0;
		if (*fmt != '%') {
			out_ch(&o, *fmt++);
			continue;
		}
		fmt++;
		if (*fmt == '%') {
			out_ch(&o, '%');
			fmt++;
			continue;
		}
		while (*fmt == '-' || *fmt == '0' || *fmt == '+' ||
		       *fmt == ' ' || *fmt == '#') {
			if (*fmt == '-')
				left = 1;
			if (*fmt == '0')
				zero = 1;
			fmt++;
		}
		while (*fmt >= '0' && *fmt <= '9')
			width = width * 10 + (*fmt++ - '0');
		if (*fmt == '.') {	/* precision: skip (debug only) */
			fmt++;
			while (*fmt >= '0' && *fmt <= '9')
				fmt++;
		}
		while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z') {
			if (*fmt == 'l')
				lng++;
			fmt++;
		}
		switch (*fmt) {
		case 's':
			out_str(&o, va_arg(ap, const char *), width, left);
			break;
		case 'c':
			out_ch(&o, (char)va_arg(ap, int));
			break;
		case 'd':
		case 'i': {
			long v = lng ? va_arg(ap, long) : va_arg(ap, int);
			out_num(&o, v < 0 ? (unsigned long)-v :
				(unsigned long)v, 10, 0, width, zero, left,
				v < 0);
			break;
		}
		case 'u':
			out_num(&o, lng ? va_arg(ap, unsigned long) :
				va_arg(ap, unsigned int), 10, 0, width, zero,
				left, 0);
			break;
		case 'x':
		case 'X':
		case 'p':
			out_num(&o, lng || *fmt == 'p' ?
				va_arg(ap, unsigned long) :
				va_arg(ap, unsigned int), 16, *fmt == 'X',
				width, zero, left, 0);
			break;
		case 'f':
		case 'g':
		case 'e':
			(void)va_arg(ap, double);
			out_str(&o, "0.0", width, left);
			break;
		default:
			out_ch(&o, '?');
			break;
		}
		if (*fmt)
			fmt++;
	}
	if (size)
		buf[o.len < size ? o.len : size - 1] = '\0';
	return (int)o.len;
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
	return mini_vsnprintf(buf, size, fmt, ap);
}
int snprintf(char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	int r;
	va_start(ap, fmt);
	r = mini_vsnprintf(buf, size, fmt, ap);
	va_end(ap);
	return r;
}
int sprintf(char *buf, const char *fmt, ...)
{
	va_list ap;
	int r;
	va_start(ap, fmt);
	r = mini_vsnprintf(buf, 0x7fffffff, fmt, ap);
	va_end(ap);
	return r;
}
/* fprintf/fputc are defined after the file implementation below;
 * printf/puts/putchar stay no-op (debug output discarded). */
int printf(const char *fmt, ...)
{
	(void)fmt;
	return 0;
}
int puts(const char *s)
{
	(void)s;
	return 0;
}
int putchar(int c)
{
	return c;
}

/* ---------- mini sscanf (%s %d %x %[^..] only) ---------- */
static int is_space(int c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
int sscanf(const char *str, const char *fmt, ...)
{
	va_list ap;
	int assigned = 0;
	va_start(ap, fmt);
	while (*fmt) {
		if (is_space((unsigned char)*fmt)) {
			while (is_space((unsigned char)*str))
				str++;
			fmt++;
			continue;
		}
		if (*fmt != '%') {
			if (*str != *fmt)
				break;
			str++;
			fmt++;
			continue;
		}
		fmt++;
		while (*fmt >= '0' && *fmt <= '9')
			fmt++;	/* width ignored */
		if (*fmt == 's' || *fmt == '[') {
			char *dst = va_arg(ap, char *);
			int negate = 0;
			char stop = 0;
			if (*fmt == '[') {
				fmt++;
				if (*fmt == '^') {
					negate = 1;
					fmt++;
				}
				stop = *fmt;	/* single char class */
				while (*fmt && *fmt != ']')
					fmt++;
			} else {
				while (is_space((unsigned char)*str))
					str++;
			}
			if (!*str)
				break;
			while (*str && (negate ? *str != stop :
					!is_space((unsigned char)*str)))
				*dst++ = *str++;
			*dst = '\0';
			assigned++;
		} else if (*fmt == 'd' || *fmt == 'i' || *fmt == 'u' ||
			   *fmt == 'x' || *fmt == 'X') {
			int *dst = va_arg(ap, int *);
			int base = (*fmt == 'x' || *fmt == 'X') ? 16 : 10;
			int sign = 1, any = 0;
			long v = 0;
			while (is_space((unsigned char)*str))
				str++;
			if (*str == '-') {
				sign = -1;
				str++;
			} else if (*str == '+')
				str++;
			for (;;) {
				int d;
				if (*str >= '0' && *str <= '9')
					d = *str - '0';
				else if (*str >= 'a' && *str <= 'f')
					d = *str - 'a' + 10;
				else if (*str >= 'A' && *str <= 'F')
					d = *str - 'A' + 10;
				else
					break;
				if (d >= base)
					break;
				v = v * base + d;
				str++;
				any = 1;
			}
			if (!any)
				break;
			*dst = (int)(sign * v);
			assigned++;
		} else {
			break;
		}
		if (*fmt)
			fmt++;
	}
	va_end(ap);
	return assigned;
}

/* In the libRK build (MOFEP_ENGINE_RK) the file layer is
 * implemented in mofep_shim_rk.c (virtual ddhome tree over
 * DOS calls); the DOS-backed implementation below is for
 * the libanthy build (/U scan, /L record). */
#ifndef MOFEP_ENGINE_RK
/* ---------- file IO (DOS-backed, for /U and /L) ---------- */
/* Minimal FILE: newlib's feof()/ferror() macros read the short
 * _flags at offset 12 (__SEOF=0x20, __SERR=0x40) and _file at
 * offset 14; keep that layout.  At most a few files are open at
 * once (user dic scan, record base/journal), pool of 6. */
struct shim_file {
	char pad[12];
	short flags;		/* offset 12: newlib _flags */
	short fd;		/* offset 14: newlib _file (DOS handle) */
	int used;
	int append;
};
#define SHIM_NFILE 6
static struct shim_file shim_files[SHIM_NFILE];

static int shim_is_file(void *fp)
{
	struct shim_file *f = fp;
	return f && f >= shim_files && f < shim_files + SHIM_NFILE
		&& f->used;
}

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
static long dos_create(const char *path)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"clr.w %%sp@-\n\t"	/* ATR=0 (archive) */
		"move.l %[path],%%sp@-\n\t"
		".word 0xff3c\n\t"	/* DOS _CREATE */
		"addq.l #6,%%sp"
		: "=r" (ret)
		: [path] "r" (path)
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
static long dos_rw(int handle, void *buf, long len, int write_p)
{
	register long ret __asm__ ("d0");
	if (write_p) {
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
	} else {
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
	}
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
	return ret;	/* new position, or negative error */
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
static long dos_rename(const char *old_path, const char *new_path)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"move.l %[new],%%sp@-\n\t"
		"move.l %[old],%%sp@-\n\t"
		".word 0xff86\n\t"	/* DOS _RENAME */
		"addq.l #8,%%sp"
		: "=r" (ret)
		: [old] "r" (old_path), [new] "r" (new_path)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;
}
static long dos_filedate(int handle)
{
	register long ret __asm__ ("d0");
	__asm__ __volatile__ (
		"clr.l %%sp@-\n\t"	/* DATETIME=0: get */
		"move.w %[handle],%%sp@-\n\t"
		".word 0xff87\n\t"	/* DOS _FILEDATE */
		"addq.l #6,%%sp"
		: "=r" (ret)
		: [handle] "r" ((short)handle)
		: "d1", "d2", "a0", "a1", "memory");
	return ret;	/* packed date/time (opaque mtime token) */
}

void *fopen(const char *name, const char *mode)
{
	struct shim_file *f = NULL;
	long h;
	int i, append = 0, write_p = 0, plus = 0;
	if (!name || !name[0] || !mode)
		return NULL;
	for (i = 0; mode[i]; i++) {
		if (mode[i] == 'a') { append = 1; write_p = 1; }
		if (mode[i] == 'w') write_p = 1;
		if (mode[i] == '+') plus = 1;
	}
	for (i = 0; i < SHIM_NFILE; i++) {
		if (!shim_files[i].used) { f = &shim_files[i]; break; }
	}
	if (!f)
		return NULL;
	if (append) {
		h = dos_open(name, 2);	/* read/write */
		if (h < 0)
			h = dos_create(name);
		if (h >= 0)
			dos_seek((int)h, 0, 2);	/* to end */
	} else if (write_p) {
		h = dos_create(name);	/* truncate/create */
	} else {
		h = dos_open(name, plus ? 2 : 0);
	}
	if (h < 0)
		return NULL;
	f->flags = 0;
	f->fd = (short)h;
	f->used = 1;
	f->append = append;
	return f;
}
int fclose(void *fp)
{
	struct shim_file *f = fp;
	if (!shim_is_file(fp))
		return 0;
	dos_close(f->fd);
	f->used = 0;
	f->fd = -1;
	return 0;
}
size_t fread(void *p, size_t s, size_t n, void *fp)
{
	struct shim_file *f = fp;
	long want = (long)(s * n), got;
	if (!shim_is_file(fp) || want <= 0)
		return 0;
	got = dos_rw(f->fd, p, want, 0);
	if (got < 0) {
		f->flags |= 0x40;	/* __SERR */
		return 0;
	}
	if (got < want)
		f->flags |= 0x20;	/* __SEOF */
	return s ? (size_t)(got / (long)s) : 0;
}
size_t fwrite(const void *p, size_t s, size_t n, void *fp)
{
	struct shim_file *f = fp;
	long want = (long)(s * n), put;
	if (!shim_is_file(fp) || want <= 0)
		return 0;
	if (f->append)
		dos_seek(f->fd, 0, 2);
	put = dos_rw(f->fd, (void *)p, want, 1);
	if (put < 0) {
		f->flags |= 0x40;
		return 0;
	}
	return s ? (size_t)(put / (long)s) : 0;
}
int fseek(void *fp, long off, int whence)
{
	struct shim_file *f = fp;
	if (!shim_is_file(fp))
		return -1;
	if (dos_seek(f->fd, off, whence) < 0)
		return -1;
	f->flags &= ~0x20;	/* clear __SEOF */
	return 0;
}
long ftell(void *fp)
{
	struct shim_file *f = fp;
	if (!shim_is_file(fp))
		return -1;
	return dos_seek(f->fd, 0, 1);
}
int fgetc(void *fp)
{
	unsigned char c;
	if (!shim_is_file(fp))
		return -1;
	if (fread(&c, 1, 1, fp) != 1)
		return -1;
	return c;
}
char *fgets(char *buf, int n, void *fp)
{
	int i = 0, c;
	if (!shim_is_file(fp) || n <= 1)
		return NULL;
	while (i < n - 1) {
		c = fgetc(fp);
		if (c < 0)
			break;
		buf[i++] = (char)c;
		if (c == '\n')
			break;
	}
	if (i == 0)
		return NULL;
	buf[i] = '\0';
	return buf;
}
int fputc(int c, void *fp)
{
	unsigned char ch = (unsigned char)c;
	if (!shim_is_file(fp))
		return c;	/* stderr etc.: discard */
	if (fwrite(&ch, 1, 1, fp) != 1)
		return -1;
	return c;
}
int vfprintf(void *fp, const char *fmt, va_list ap)
{
	char buf[1024];
	int r;
	if (!shim_is_file(fp))
		return 0;	/* stderr etc.: discard */
	r = mini_vsnprintf(buf, sizeof buf, fmt, ap);
	if (r > 0)
		fwrite(buf, 1, (size_t)(r < (int)sizeof buf
					? r : (int)sizeof buf - 1), fp);
	return r;
}
int fprintf(void *fp, const char *fmt, ...)
{
	va_list ap;
	int r;
	va_start(ap, fmt);
	r = vfprintf(fp, fmt, ap);
	va_end(ap);
	return r;
}
void *fdopen(int fd, const char *mode) { (void)fd; (void)mode; return NULL; }
int fileno(void *fp)
{
	struct shim_file *f = fp;
	return shim_is_file(fp) ? f->fd : -1;
}
int close(int fd) { return dos_close(fd) < 0 ? -1 : 0; }
/* newlib struct stat (m68k): sizeof 72, st_mode at 4 (int),
 * st_size at 16 (long), st_mtime at 32 (long).  Only those
 * fields are used by libanthy.  mtime is the packed Human68k
 * date/time, used only as a change token. */
static void fill_stat(void *st, long size, long mtime)
{
	unsigned char *p = st;
	int i;
	for (i = 0; i < 72; i++)
		p[i] = 0;
	*(int *)(p + 4) = 0x8000 | 0644;	/* S_IFREG */
	*(long *)(p + 16) = size;
	*(long *)(p + 32) = mtime;
}
int fstat(int fd, void *st)
{
	long pos = dos_seek(fd, 0, 1);
	long size = dos_seek(fd, 0, 2);
	if (size < 0)
		return -1;
	dos_seek(fd, pos < 0 ? 0 : pos, 0);
	fill_stat(st, size, dos_filedate(fd));
	return 0;
}
int stat(const char *path, void *st)
{
	long h, size, mtime;
	if (!path || !path[0])
		return -1;
	h = dos_open(path, 0);
	if (h < 0)
		return -1;
	size = dos_seek((int)h, 0, 2);
	mtime = dos_filedate((int)h);
	dos_close((int)h);
	if (size < 0)
		return -1;
	fill_stat(st, size, mtime);
	return 0;
}
int rename(const char *a, const char *b)
{
	if (!a || !b)
		return -1;
	dos_delete(b);	/* _RENAME fails if destination exists */
	return dos_rename(a, b) < 0 ? -1 : 0;
}
int unlink(const char *path)
{
	if (!path)
		return -1;
	return dos_delete(path) < 0 ? -1 : 0;
}
int mkstemp(char *tmpl) { (void)tmpl; return -1; }
char *getenv(const char *name) { (void)name; return NULL; }
long time(long *t)
{
	if (t)
		*t = 0;
	return 0;
}
#else /* MOFEP_ENGINE_RK: debug output discarded */
int vfprintf(void *fp, const char *fmt, va_list ap)
{
	(void)fp; (void)fmt; (void)ap;
	return 0;
}
int fprintf(void *fp, const char *fmt, ...)
{
	(void)fp; (void)fmt;
	return 0;
}
int fputc(int c, void *fp)
{
	(void)fp;
	return c;
}
#endif /* !MOFEP_ENGINE_RK */
void abort(void)
{
	shim_abort_count++;
	/* do not hang boot; caller continues (count reported) */
}
void exit(int code)
{
	(void)code;
	shim_abort_count++;
}
void __assert_func(const char *file, int line, const char *func,
		   const char *expr)
{
	(void)file; (void)line; (void)func; (void)expr;
	shim_abort_count++;
}

/* newlib ctype table: _ctype_[c+1], flags _U=1 _L=2 _N=4 _S=8 _P=16
 * _C=32 _X=64 _B=128 (newlib ctype.h) */
/* NOTE: newlib declares _ctype_ as an ARRAY (extern const char
 * _ctype_[]), not a pointer.  Defining it as a pointer variable
 * makes ctype macros read the pointer value bytes as the table
 * (layout-dependent garbage; broke conversion quality in gas11:
 * long-sentence segmentation collapsed to 1-kana segments).
 * It must be the array itself. */
const unsigned char _ctype_[257] = {
	0,
	32,32,32,32,32,32,32,32,32,  /* 00-08 */
	32|8,32|8,32|8,32|8,32|8,    /* 09-0d \t\n\v\f\r */
	32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32, /* 0e-1f */
	8|128,16,16,16,16,16,16,16,16,16,16,16,16,16,16,16, /* 20-2f */
	4,4,4,4,4,4,4,4,4,4,          /* 30-39 */
	16,16,16,16,16,16,16,         /* 3a-40 */
	1|64,1|64,1|64,1|64,1|64,1|64, /* 41-46 A-F */
	1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, /* 47-5a */
	16,16,16,16,16,16,            /* 5b-60 */
	2|64,2|64,2|64,2|64,2|64,2|64, /* 61-66 a-f */
	2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2, /* 67-7a */
	16,16,16,16,32,               /* 7b-7f */
	/* 80-ff: zero (EUC/SJIS bytes are not ASCII classes) */
};

/* newlib reent pointer; stderr macro reads fields, but our
 * fprintf/vfprintf ignore the stream, so zeroed storage suffices. */
static unsigned char impure_storage[1024];
void *_impure_ptr = impure_storage;
static int shim_errno;
int *__errno(void) { return &shim_errno; }
