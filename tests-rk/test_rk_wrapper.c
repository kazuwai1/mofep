/* run68 unit test for the MoFEP libRK wrapper + virtual-file shim.
 * Freestanding (no libc): output via DOS _PRINT, exit via _EXIT.
 * Usage: test_rk_wrapper.x <main.cbd> [learn.cld] [user.ctd] */
#include "mofep.h"
#include "mofep_rk.h"

char dic_path[128];
char user_path[128];
char learn_path[128];
int mofep_verbose = 1;
long arena_kb;
void *dic_buf;
long dic_size;
void *dic_resident_end;

typedef unsigned int size_t;
extern size_t strlen(const char *);
extern char *strcpy(char *, const char *);
extern int strcmp(const char *, const char *);
int RkwGetMountList(int, char *, int);
int RkwDefineDic(int, char *, unsigned short *);
int RkCvtWide(unsigned short *, int, char *, int);

static unsigned char arena[1280 * 1024];
int _stack_size = 64 * 1024;
int _heap_size = 16 * 1024;

static void dos_exit(int code)
{
	__asm__ __volatile__ (
		"move.w %[code],%%sp@-\n\t"
		".word 0xff4c\n\t"	/* DOS _EXIT2 */
		:: [code] "r" ((short)code)
		: "d0", "d1", "d2", "a0", "a1", "memory");
	for (;;)
		;
}
static void dos_print(const char *s)
{
	__asm__ __volatile__ (
		"move.l %[s],%%sp@-\n\t"
		".word 0xff09\n\t"	/* DOS _PRINT */
		"addq.l #4,%%sp"
		:: [s] "r" (s) : "d0", "d1", "d2", "a0", "a1", "memory");
}
static void print_long(long v)
{
	char buf[16];
	int n = 0;
	if (v == 0) {
		dos_print("0");
		return;
	}
	if (v < 0) {
		dos_print("-");
		v = -v;
	}
	while (v > 0) {
		buf[n++] = (char)('0' + (v % 10));
		v /= 10;
	}
	{
		char out[16];
		int i;
		for (i = 0; i < n; i++)
			out[i] = buf[n - 1 - i];
		out[n] = '\0';
		dos_print(out);
	}
}

static void show(const char *reading)
{
	int seg, nseg;
	dos_print("reading: ");
	dos_print(reading);
	dos_print("\r\n");
	if (rk_conv_set_string(reading) != 0) {
		dos_print("  set_string failed\r\n");
		return;
	}
	nseg = rk_conv_nr_segment();
	dos_print("  segments=");
	print_long(nseg);
	dos_print("\r\n");
	for (seg = 0; seg < nseg; seg++) {
		char buf[128];
		int c, nc = rk_conv_nr_candidate(seg);
		rk_conv_get_segment(seg, RK_CAND_UNCONVERTED,
				    buf, sizeof buf);
		dos_print("  seg");
		print_long(seg);
		dos_print(" yomi=");
		dos_print(buf);
		dos_print(" len=");
		print_long(rk_conv_seg_len(seg));
		dos_print(" cand=");
		print_long(nc);
		dos_print(":");
		for (c = 0; c < nc && c < 4; c++) {
			rk_conv_get_segment(seg, c, buf, sizeof buf);
			dos_print(" ");
			dos_print(buf);
		}
		dos_print("\r\n");
	}
}

static int test_main(int argc, char **argv)
{
	static const char kanji_henkan[] =
		"\x82\xa9\x82\xf1\x82\xb6\x82\xd6\x82\xf1\x82\xa9\x82\xf1";
	static const char kyou[] =
		"\x82\xab\x82\xe5\x82\xa4\x82\xcd\x82\xa2\x82\xa2"
		"\x82\xc4\x82\xf1\x82\xab\x82\xc5\x82\xb7\x82\xcb";
	static const char ii[] = "\x82\xa2\x82\xa2";
	static const char yasue[] = "\x82\xe2\x82\xb7\x82\xa6";
	int cand[64];
	int i;

	if (argc < 2) {
		dos_print("usage: test main.cbd [learn.cld] "
			  "[user.ctd]\r\n");
		return 1;
	}
	strcpy(dic_path, argv[1]);
	if (argc > 2)
		strcpy(learn_path, argv[2]);
	if (argc > 3)
		strcpy(user_path, argv[3]);

	/* engine arena: second half (first half unused here) */
	dic_buf = arena + sizeof arena / 2;
	dic_size = sizeof arena / 2;

	dos_print(c_engine_init(user_path, learn_path));
	if (!engine_ready) {
		dos_print("engine not ready\r\n");
		return 1;
	}

	{
		char ml[256];
		int n = RkwGetMountList(0, ml, sizeof ml);
		dos_print("mountlist n=");
		print_long(n);
		dos_print(" ");
		dos_print(ml);
		dos_print("\r\n");
	}
	show(kanji_henkan);
	for (i = 0; i < 64; i++)
		cand[i] = 0;
	rk_conv_commit_all(cand, rk_conv_nr_segment());

	show(kyou);
	dos_print("  resize seg1 -1 -> segments=");
	print_long(rk_conv_resize(1, -1));
	dos_print("\r\n");
	show(kyou);
	rk_conv_cancel();

	if (user_path[0]) {
		show(yasue);
		cand[0] = 0;
		rk_conv_commit_all(cand, rk_conv_nr_segment());
	}

	/* learning: pick the ii candidate, then re-convert */
	show(ii);
	{
		int c, nc = rk_conv_nr_candidate(0);
		char buf[64];
		for (c = 0; c < nc; c++) {
			rk_conv_get_segment(0, c, buf, sizeof buf);
			if (!strcmp(buf, ii))
				break;
		}
		dos_print("  ii candidate index=");
		print_long(c);
		dos_print(" of ");
		print_long(nc);
		dos_print("\r\n");
		cand[0] = c < nc ? c : 0;
		rk_conv_commit_all(cand, 1);
	}
	show(ii);
	cand[0] = 0;
	rk_conv_commit_all(cand, 1);

	dos_print("learn_dic_error=");
	print_long(rk_learn_dic_error);
	dos_print(" user_dic_error=");
	print_long(rk_user_dic_error);
	dos_print(" arena_used=");
	print_long(shim_arena_used());
	dos_print(" fail=");
	print_long(shim_arena_fail());
	dos_print(" abort=");
	print_long(shim_abort_count);
	dos_print("\r\ndone\r\n");
	return 0;
}

/* Human68k .x entry: stack has argc/argv per elf2x68k crt0
 * convention is complex; instead use the DOS command line via
 * the PSP-like argument block run68 provides is also complex.
 * Simpler: this file is linked with the normal crt0 and main()
 * below; no libc functions are called. */
int main(int argc, char **argv)
{
	dos_exit(test_main(argc, argv));
	return 0;
}
