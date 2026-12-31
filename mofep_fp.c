/* mofep_fp.c - Japanese FP call common layer (stage 1).
 *
 * Implements #13-#29, #33-#42, #51, #54-#56 and #62/#63
 * for all three engines.  Behaviour follows the ASK68K
 * measurements in xeij-fpprobe{,2,3,4,5}-check/RESULT.md;
 * where ASK68K is unsafe or unmeasured (same input/output
 * buffer, NULL pointers, oversized readings, #63 overrun)
 * this layer fails cleanly instead of breaking.
 *
 * Conversion state model (fpprobe5): all segments and their
 * selections are kept until #24.  #25 decides the focus
 * segment's candidate and advances the focus (past the last
 * segment at the end); it does not consume the segment, so
 * #24 still returns the full text and #35 can go back and
 * change a decided candidate.  Learning therefore happens
 * once, at #24 (fp_engine_commit_all), never at #25: a
 * candidate changed after #25 is what gets learned, and
 * there is no double learning.  Entering a segment (#35/
 * #36, or #25 advancing) rebuilds its candidate order with
 * the selected candidate first, the rest in their original
 * order; #22 in the first block resets to the block head.
 */
#include "mofep.h"
#include "mofep_fp.h"
#ifdef MOFEP_FP_TRACE
#include "mofep_fptrace.h"
#endif

#ifndef FP_HOST_TEST
extern long knj_fixed;		/* mofep.S: 1 = keyboard toggle
				 * allowed / engine API denied,
				 * 0 = engine API allowed */
extern char dic_path[128];	/* mofep.S /D path */
#else
long knj_fixed = 1;
char dic_path[128] = "A:\\DIC\\TEST.DIC";
int conv_active;
int conv_list;
int engine_ready = 1;
#endif

/* ---------- small helpers (freestanding) ---------- */
static int slen(const char *s)
{
	int n = 0;
	while (s[n])
		n++;
	return n;
}

static void scopy(char *dst, const char *src, int max)
{
	int i = 0;
	while (src[i] && i < max) {
		dst[i] = src[i];
		i++;
	}
	dst[i] = '\0';
}

static int seq(const char *a, const char *b)
{
	int i = 0;
	while (a[i] && a[i] == b[i])
		i++;
	return a[i] == b[i];
}

static int is_sjis_lead(unsigned char c)
{
	return (c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc);
}

static void sjis_ku_ten(unsigned char c, unsigned char t,
			int *ku, int *ten)
{
	*ku = (c <= 0x9f) ? (c - 0x81) * 2 + 1 : (c - 0xe0) * 2 + 63;
	if (t >= 0x9f) {
		*ku += 1;
		*ten = t - 0x9e;
	} else {
		*ten = t - (t < 0x7f ? 0x3f : 0x40);
	}
}

static int put_sjis(char *dst, int pos, int ku, int ten)
{
	int s1 = (ku <= 62) ? (ku - 1) / 2 + 0x81
			    : (ku - 63) / 2 + 0xe0;
	int s2 = ((ku & 1) == 0) ? ten + 0x9e
				 : ten + (ten < 0x40 ? 0x3f : 0x40);
	dst[pos++] = (char)s1;
	dst[pos++] = (char)s2;
	return pos;
}

/* halfwidth kana table (ten 1..83), same as mofep_conv.c */
static const unsigned char half_of_ten[84] = {
	0,
	0xa7,0xb1,0xa8,0xb2,0xa9,0xb3,0xaa,0xb4,0xab,0xb5,
	0xb6,0,0xb7,0,0xb8,0,0xb9,0,0xba,0,
	0xbb,0,0xbc,0,0xbd,0,0xbe,0,0xbf,0,
	0xc0,0,0xc1,0,0xaf,0xc2,0,0xc3,0,0xc4,
	0,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0,0,0xcb,
	0,0,0xcc,0,0,0xcd,0,0,0xce,0,
	0,0xcf,0xd0,0xd1,0xd2,0xd3,0xac,0xd4,0xad,0xd5,
	0xae,0xd6,0xd7,0xd8,0xd9,0xda,0xdb,0,0xdc,0,
	0,0xa6,0xdd
};

static int is_voiced_ten(int ten)
{
	switch (ten) {
	case 12: case 14: case 16: case 18: case 20:
	case 22: case 24: case 26: case 28: case 30:
	case 32: case 34: case 37: case 39: case 41:
	case 48: case 51: case 54: case 57: case 60:
		return 1;
	}
	return 0;
}

static int is_handaku_ten(int ten)
{
	switch (ten) {
	case 49: case 52: case 55: case 58: case 61:
		return 1;
	}
	return 0;
}

static int ten_of_half(unsigned char c)
{
	int ten;
	for (ten = 1; ten <= 83; ten++)
		if (half_of_ten[ten] == c)
			return ten;
	return 0;
}

/* Decode one halfwidth kana at s (with dakuten combining).
 * Returns bytes consumed, or 0 if not halfwidth kana.
 * ku/ten receive the katakana ku/ten (choonpu: ku1/ten28). */
static int decode_half(const unsigned char *s, int *ku, int *ten)
{
	unsigned char c = s[0];
	if (c == 0xb0) {
		*ku = 1;
		*ten = 28;
		return 1;
	}
	if (c < 0xa1 || c > 0xdf)
		return 0;
	*ten = ten_of_half(c);
	if (!*ten)
		return 0;
	*ku = 5;
	if (s[1] == 0xde && is_voiced_ten(*ten + 1)) {
		(*ten)++;
		return 2;
	}
	if (s[1] == 0xde && *ten == 6) {
		*ten = 84;	/* vu */
		return 2;
	}
	if (s[1] == 0xdf && is_handaku_ten(*ten + 2)) {
		*ten += 2;
		return 2;
	}
	return 1;
}

/* ASCII printable -> fullwidth SJIS.  Returns bytes written. */
static int put_fullwidth_ascii(char *dst, int pos, unsigned char c)
{
	if (c == ' ') {
		dst[pos++] = (char)0x81;
		dst[pos++] = (char)0x40;
		return pos;
	}
	if (c >= '0' && c <= '9')
		return put_sjis(dst, pos, 3, 16 + (c - '0'));
	if (c >= 'A' && c <= 'Z')
		return put_sjis(dst, pos, 3, 33 + (c - 'A'));
	if (c >= 'a' && c <= 'z')
		return put_sjis(dst, pos, 3, 65 + (c - 'a'));
	/* symbols: JIS ku 1 punctuation, common subset */
	{
		static const char sym[] = "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
		static const unsigned char ten[] = {
			10,40,84,80,83,85,38,42,43,86,60,4,61,5,31,7,
			8,67,65,68,9,87,46,32,47,16,18,14,48,35,49,33
		};
		int i;
		for (i = 0; sym[i]; i++) {
			if (sym[i] == c)
				return put_sjis(dst, pos, 1, ten[i]);
		}
	}
	dst[pos++] = (char)c;
	return pos;
}

/* Same-buffer safety: string conversions are specified for
 * separate buffers, but copy the source first when src==dst
 * (or they overlap in the simple equal case) so we never
 * break like ASK68K does on #13. */
#define FP_STR_MAX 2048
static char fp_str_tmp[FP_STR_MAX + 1];
static const char *fp_src_snapshot(const char *src, char *dst)
{
	int i;
	if (src != dst)
		return src;
	for (i = 0; i < FP_STR_MAX && src[i]; i++)
		fp_str_tmp[i] = src[i];
	fp_str_tmp[i] = '\0';
	return fp_str_tmp;
}

/* ---------- #13 halfwidth -> fullwidth ---------- */
static long fp_str13(const char *src, char *dst)
{
	const unsigned char *s;
	int pos = 0, i = 0;
	if (!src || !dst)
		return -1;
	src = fp_src_snapshot(src, dst);
	s = (const unsigned char *)src;
	while (s[i]) {
		unsigned char c = s[i];
		int ku, ten, n;
		if (pos > FP_STR_MAX - 4)
			break;
		if (is_sjis_lead(c)) {
			if (!s[i + 1]) {
				dst[pos] = '\0';
				return i + 1;	/* 1-based position */
			}
			dst[pos++] = (char)c;
			dst[pos++] = (char)s[i + 1];
			i += 2;
			continue;
		}
		n = decode_half(s + i, &ku, &ten);
		if (n) {
			pos = put_sjis(dst, pos, ku, ten);
			i += n;
			continue;
		}
		if (c >= 0x20 && c < 0x7f) {
			pos = put_fullwidth_ascii(dst, pos, c);
			i++;
			continue;
		}
		/* control characters become a fullwidth space
		 * (ASK68K measured: 0x01 -> 81 A1). */
		pos = put_sjis(dst, pos, 2, 3); /* black square */
		i++;
	}
	dst[pos] = '\0';
	return 0;
}

static int fp_ascii_of_ten(int ten)
{
	static const char sym[] = "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
	static const unsigned char tens[] = {
		10,40,84,80,83,85,38,42,43,86,60,4,61,5,31,7,
		8,67,65,68,9,87,46,32,47,16,18,14,48,35,49,33
	};
	int i;
	for (i = 0; sym[i]; i++)
		if (tens[i] == ten)
			return sym[i];
	return 0;
}

/* ---------- #14 fullwidth -> halfwidth ---------- */
static long fp_str14(const char *src, char *dst)
{
	const unsigned char *s;
	int pos = 0, i = 0;
	if (!src || !dst)
		return -1;
	src = fp_src_snapshot(src, dst);
	s = (const unsigned char *)src;
	while (s[i]) {
		unsigned char c = s[i];
		int ku, ten;
		if (pos > FP_STR_MAX - 4)
			break;
		if (!is_sjis_lead(c)) {
			dst[pos++] = (char)c;
			i++;
			continue;
		}
		if (!s[i + 1]) {
			dst[pos] = '\0';
			return i + 1;
		}
		sjis_ku_ten(c, s[i + 1], &ku, &ten);
		if (ku == 3 && ten >= 16 && ten <= 25)
			dst[pos++] = (char)('0' + ten - 16);
		else if (ku == 3 && ten >= 33 && ten <= 58)
			dst[pos++] = (char)('A' + ten - 33);
		else if (ku == 3 && ten >= 65 && ten <= 90)
			dst[pos++] = (char)('a' + ten - 65);
		else if (ku == 1 && ten == 1)
			dst[pos++] = ' ';
		else if (ku == 1 && fp_ascii_of_ten(ten))
			dst[pos++] = (char)fp_ascii_of_ten(ten);
		else if (ku == 1 && ten == 28)
			dst[pos++] = (char)0xb0;
		else if ((ku == 4 || ku == 5) && ten <= 83 &&
			 half_of_ten[ten])
			dst[pos++] = (char)half_of_ten[ten];
		else if ((ku == 4 || ku == 5) && is_voiced_ten(ten)) {
			dst[pos++] = (char)half_of_ten[ten - 1];
			dst[pos++] = (char)0xde;
		} else if ((ku == 4 || ku == 5) && is_handaku_ten(ten)) {
			dst[pos++] = (char)half_of_ten[ten - 2];
			dst[pos++] = (char)0xdf;
		} else if ((ku == 4 || ku == 5) && ten == 84) {
			dst[pos++] = (char)0xb3;
			dst[pos++] = (char)0xde;
		} else {
			/* kanji and everything else passes through */
			dst[pos++] = (char)c;
			dst[pos++] = (char)s[i + 1];
		}
		i += 2;
	}
	dst[pos] = '\0';
	return 0;
}

/* ---------- #17/#18 kana <-> kana ---------- */
/* #17: katakana (ku5 ten1-83) -> hiragana; vu/small ka/ke
 * (ten84-86) pass through unconverted.  #18: hiragana
 * (ku4 ten1-83) -> katakana; everything else stops.
 * Conversion covers only the leading run of target kana;
 * return is the input byte offset of the stop position,
 * or 0 when the whole string converted (and also when the
 * first character is already a stop, with empty output). */
static long fp_str17_18(long func, const char *src, char *dst)
{
	const unsigned char *s;
	int pos = 0, i = 0;
	int from_ku = (func == 17) ? 5 : 4;
	int to_ku = (func == 17) ? 4 : 5;
	if (!src || !dst)
		return -1;
	src = fp_src_snapshot(src, dst);
	s = (const unsigned char *)src;
	while (s[i]) {
		int ku, ten;
		if (!is_sjis_lead(s[i]) || !s[i + 1])
			break;
		sjis_ku_ten(s[i], s[i + 1], &ku, &ten);
		if (ku == from_ku && ten >= 1 && ten <= 83) {
			pos = put_sjis(dst, pos, to_ku, ten);
		} else if (func == 17 && ku == 5 &&
			   ten >= 84 && ten <= 86) {
			dst[pos++] = (char)s[i];
			dst[pos++] = (char)s[i + 1];
		} else {
			break;
		}
		i += 2;
		if (pos > FP_STR_MAX - 4)
			break;
	}
	dst[pos] = '\0';
	if (!s[i])
		return 0;
	return i;
}

/* ---------- #15/#16 romaji -> kana ---------- */
struct roma_entry {
	const char *in;
	const char *out;	/* hiragana SJIS */
};
static const struct roma_entry roma_table[] = {
	{"a", "\x82\xa0"},
	{"i", "\x82\xa2"},
	{"u", "\x82\xa4"},
	{"e", "\x82\xa6"},
	{"o", "\x82\xa8"},
	{"ka", "\x82\xa9"},
	{"ki", "\x82\xab"},
	{"ku", "\x82\xad"},
	{"ke", "\x82\xaf"},
	{"ko", "\x82\xb1"},
	{"kya", "\x82\xab\x82\xe1"},
	{"kyi", "\x82\xab\x82\xa1"},
	{"kyu", "\x82\xab\x82\xe3"},
	{"kyo", "\x82\xab\x82\xe5"},
	{"kye", "\x82\xab\x82\xa5"},
	{"sa", "\x82\xb3"},
	{"si", "\x82\xb5"},
	{"shi", "\x82\xb5"},
	{"su", "\x82\xb7"},
	{"se", "\x82\xb9"},
	{"so", "\x82\xbb"},
	{"sya", "\x82\xb5\x82\xe1"},
	{"syi", "\x82\xb5\x82\xa1"},
	{"syu", "\x82\xb5\x82\xe3"},
	{"syo", "\x82\xb5\x82\xe5"},
	{"sye", "\x82\xb5\x82\xa5"},
	{"sha", "\x82\xb5\x82\xe1"},
	{"shu", "\x82\xb5\x82\xe3"},
	{"sho", "\x82\xb5\x82\xe5"},
	{"she", "\x82\xb5\x82\xa5"},
	{"ta", "\x82\xbd"},
	{"ti", "\x82\xbf"},
	{"chi", "\x82\xbf"},
	{"tu", "\x82\xc2"},
	{"tsu", "\x82\xc2"},
	{"te", "\x82\xc4"},
	{"to", "\x82\xc6"},
	{"tya", "\x82\xbf\x82\xe1"},
	{"tyi", "\x82\xbf\x82\xa1"},
	{"tyu", "\x82\xbf\x82\xe3"},
	{"tyo", "\x82\xbf\x82\xe5"},
	{"tye", "\x82\xbf\x82\xa5"},
	{"cha", "\x82\xbf\x82\xe1"},
	{"chu", "\x82\xbf\x82\xe3"},
	{"cho", "\x82\xbf\x82\xe5"},
	{"che", "\x82\xbf\x82\xa5"},
	{"na", "\x82\xc8"},
	{"ni", "\x82\xc9"},
	{"nu", "\x82\xca"},
	{"ne", "\x82\xcb"},
	{"no", "\x82\xcc"},
	{"nya", "\x82\xc9\x82\xe1"},
	{"nyi", "\x82\xc9\x82\xa1"},
	{"nyu", "\x82\xc9\x82\xe3"},
	{"nyo", "\x82\xc9\x82\xe5"},
	{"nye", "\x82\xc9\x82\xa5"},
	{"ha", "\x82\xcd"},
	{"hi", "\x82\xd0"},
	{"hu", "\x82\xd3"},
	{"fu", "\x82\xd3"},
	{"fa", "\x82\xd3\x82\x9f"},
	{"fi", "\x82\xd3\x82\xa1"},
	{"fe", "\x82\xd3\x82\xa5"},
	{"fo", "\x82\xd3\x82\xa7"},
	{"he", "\x82\xd6"},
	{"ho", "\x82\xd9"},
	{"hya", "\x82\xd0\x82\xe1"},
	{"hyi", "\x82\xd0\x82\xa1"},
	{"hyu", "\x82\xd0\x82\xe3"},
	{"hyo", "\x82\xd0\x82\xe5"},
	{"hye", "\x82\xd0\x82\xa5"},
	{"ma", "\x82\xdc"},
	{"mi", "\x82\xdd"},
	{"mu", "\x82\xde"},
	{"me", "\x82\xdf"},
	{"mo", "\x82\xe0"},
	{"mya", "\x82\xdd\x82\xe1"},
	{"myi", "\x82\xdd\x82\xa1"},
	{"myu", "\x82\xdd\x82\xe3"},
	{"myo", "\x82\xdd\x82\xe5"},
	{"mye", "\x82\xdd\x82\xa5"},
	{"ya", "\x82\xe2"},
	{"yu", "\x82\xe4"},
	{"yo", "\x82\xe6"},
	{"ra", "\x82\xe7"},
	{"ri", "\x82\xe8"},
	{"ru", "\x82\xe9"},
	{"re", "\x82\xea"},
	{"ro", "\x82\xeb"},
	{"rya", "\x82\xe8\x82\xe1"},
	{"ryi", "\x82\xe8\x82\xa1"},
	{"ryu", "\x82\xe8\x82\xe3"},
	{"ryo", "\x82\xe8\x82\xe5"},
	{"rye", "\x82\xe8\x82\xa5"},
	{"wa", "\x82\xed"},
	{"wi", "\x82\xee"},
	{"we", "\x82\xef"},
	{"wo", "\x82\xf0"},
	{"nn", "\x82\xf1"},
	{"ga", "\x82\xaa"},
	{"gi", "\x82\xac"},
	{"gu", "\x82\xae"},
	{"ge", "\x82\xb0"},
	{"go", "\x82\xb2"},
	{"gya", "\x82\xac\x82\xe1"},
	{"gyi", "\x82\xac\x82\xa1"},
	{"gyu", "\x82\xac\x82\xe3"},
	{"gyo", "\x82\xac\x82\xe5"},
	{"gye", "\x82\xac\x82\xa5"},
	{"za", "\x82\xb4"},
	{"zi", "\x82\xb6"},
	{"ji", "\x82\xb6"},
	{"zu", "\x82\xb8"},
	{"ze", "\x82\xba"},
	{"zo", "\x82\xbc"},
	{"zya", "\x82\xb6\x82\xe1"},
	{"zyi", "\x82\xb6\x82\xa1"},
	{"zyu", "\x82\xb6\x82\xe3"},
	{"zyo", "\x82\xb6\x82\xe5"},
	{"zye", "\x82\xb6\x82\xa5"},
	{"ja", "\x82\xb6\x82\xe1"},
	{"ju", "\x82\xb6\x82\xe3"},
	{"jo", "\x82\xb6\x82\xe5"},
	{"je", "\x82\xb6\x82\xa5"},
	{"jya", "\x82\xb6\x82\xe1"},
	{"jyi", "\x82\xb6\x82\xa1"},
	{"jyu", "\x82\xb6\x82\xe3"},
	{"jye", "\x82\xb6\x82\xa5"},
	{"jyo", "\x82\xb6\x82\xe5"},
	{"da", "\x82\xbe"},
	{"di", "\x82\xc0"},
	{"du", "\x82\xc3"},
	{"de", "\x82\xc5"},
	{"do", "\x82\xc7"},
	{"dya", "\x82\xc0\x82\xe1"},
	{"dyi", "\x82\xc0\x82\xa1"},
	{"dyu", "\x82\xc0\x82\xe3"},
	{"dyo", "\x82\xc0\x82\xe5"},
	{"dye", "\x82\xc0\x82\xa5"},
	{"ba", "\x82\xce"},
	{"bi", "\x82\xd1"},
	{"bu", "\x82\xd4"},
	{"be", "\x82\xd7"},
	{"bo", "\x82\xda"},
	{"bya", "\x82\xd1\x82\xe1"},
	{"byi", "\x82\xd1\x82\xa1"},
	{"byu", "\x82\xd1\x82\xe3"},
	{"byo", "\x82\xd1\x82\xe5"},
	{"bye", "\x82\xd1\x82\xa5"},
	{"pa", "\x82\xcf"},
	{"pi", "\x82\xd2"},
	{"pu", "\x82\xd5"},
	{"pe", "\x82\xd8"},
	{"po", "\x82\xdb"},
	{"pya", "\x82\xd2\x82\xe1"},
	{"pyi", "\x82\xd2\x82\xa1"},
	{"pyu", "\x82\xd2\x82\xe3"},
	{"pyo", "\x82\xd2\x82\xe5"},
	{"pye", "\x82\xd2\x82\xa5"},
	{"va", "\x83\x94\x83\x40"},
	{"vi", "\x83\x94\x83\x42"},
	{"vu", "\x83\x94"},
	{"ve", "\x83\x94\x83\x46"},
	{"vo", "\x83\x94\x83\x48"},
	{"la", "\x82\x9f"},
	{"li", "\x82\xa1"},
	{"lu", "\x82\xa3"},
	{"le", "\x82\xa5"},
	{"lo", "\x82\xa7"},
	{"xa", "\x82\x9f"},
	{"xi", "\x82\xa1"},
	{"xu", "\x82\xa3"},
	{"xe", "\x82\xa5"},
	{"xo", "\x82\xa7"},
	{"ltu", "\x82\xc1"},
	{"xtu", "\x82\xc1"},
	{"lya", "\x82\xe1"},
	{"lyu", "\x82\xe3"},
	{"lyo", "\x82\xe5"},
	{"xya", "\x82\xe1"},
	{"xyu", "\x82\xe3"},
	{"xyo", "\x82\xe5"},
	{"-", "\x81\x5b"},
	{".", "\x81\x42"},
	{",", "\x81\x41"},
	{"qa", "\x82\xad\x82\x9f"}, {"qi", "\x82\xad\x82\xa1"},
	{"qu", "\x82\xad"}, {"qe", "\x82\xad\x82\xa5"},
	{"qo", "\x82\xad\x82\xa7"},
	{"tha", "\x82\xc4\x82\xe1"}, {"thi", "\x82\xc4\x82\xa1"},
	{"thu", "\x82\xc4\x82\xe3"}, {"the", "\x82\xc4\x82\xa5"},
	{"tho", "\x82\xc4\x82\xe5"},
	{"kwa", "\x82\xad\x82\x9f"}, {"kwi", "\x82\xad\x82\xa1"},
	{"kwu", "\x82\xad"}, {"kwe", "\x82\xad\x82\xa5"},
	{"kwo", "\x82\xad\x82\xa7"},
	{"tsa", "\x82\xc2\x82\x9f"}, {"tsi", "\x82\xc2\x82\xa1"},
	{"tse", "\x82\xc2\x82\xa5"}, {"tso", "\x82\xc2\x82\xa7"},
	{0, 0}
};

static int roma_lower(unsigned char c)
{
	if (c >= 'A' && c <= 'Z')
		return c + 0x20;
	return c;
}

static int roma_is_letter(unsigned char c)
{
	c = (unsigned char)roma_lower(c);
	return c >= 'a' && c <= 'z';
}

/* Match the longest romaji unit at s[0..len).  Returns unit
 * length in bytes, or 0.  *out receives hiragana SJIS. */
static int roma_match(const unsigned char *s, int len,
		      const char **out)
{
	int best = 0, i;
	*out = 0;
	for (i = 0; roma_table[i].in; i++) {
		const char *in = roma_table[i].in;
		int n = slen(in), j;
		if (n > len || n <= best)
			continue;
		for (j = 0; j < n; j++) {
			if (roma_lower(s[j]) != in[j])
				break;
		}
		if (j == n) {
			best = n;
			*out = roma_table[i].out;
		}
	}
	return best;
}

/* Could s[0..len) still become a valid unit with more input,
 * or is it a sokuon/n prefix handled by the caller? */
static int roma_is_prefix(const unsigned char *s, int len)
{
	int i;
	for (i = 0; roma_table[i].in; i++) {
		const char *in = roma_table[i].in;
		int n = slen(in), j;
		if (n <= len)
			continue;
		for (j = 0; j < len; j++) {
			if (roma_lower(s[j]) != in[j])
				break;
		}
		if (j == len)
			return 1;
	}
	return 0;
}

/* Append hiragana SJIS to dst, converting to katakana when
 * mode is 15.  vu/small ka/ke stay katakana in both modes
 * (they have no hiragana form). */
static int roma_put(char *dst, int pos, const char *hira, int mode)
{
	int i;
	for (i = 0; hira[i]; i += 2) {
		int ku, ten;
		sjis_ku_ten((unsigned char)hira[i],
			    (unsigned char)hira[i + 1], &ku, &ten);
		if (mode == 15 && ku == 4)
			ku = 5;
		pos = put_sjis(dst, pos, ku, ten);
	}
	return pos;
}

static int roma_is_sokuon_pair(unsigned char a, unsigned char b)
{
	a = (unsigned char)roma_lower(a);
	b = (unsigned char)roma_lower(b);
	if (a != b)
		return 0;
	switch (a) {
	case 'k': case 's': case 't': case 'c': case 'p':
	case 'g': case 'z': case 'd': case 'b': case 'j':
		return 1;
	}
	return 0;
}

/* #15/#16 measured rules: only the first 512 input bytes are
 * processed.  Conversion proceeds unit by unit; an incomplete
 * or invalid unit stops conversion, the return value is the
 * unit's starting input byte offset, and the output holds
 * the converted prefix WITHOUT a NUL terminator.  A stop in
 * the first unit returns 0 and writes nothing.  Success
 * returns 0 with NUL termination.  Symbols/digits at a unit
 * boundary pass through fullwidth. */
static long fp_str15_16(long func, const char *src, char *dst)
{
	const unsigned char *s;
	int len, i = 0, pos = 0;
	if (!src || !dst)
		return -1;
	src = fp_src_snapshot(src, dst);
	s = (const unsigned char *)src;
	len = slen(src);
	if (len > 512)
		len = 512;
	while (i < len) {
		unsigned char c = s[i];
		int ku, ten, n;
		const char *out;
		if (pos > 1020)
			break;
		/* halfwidth kana input converts directly */
		n = decode_half(s + i, &ku, &ten);
		if (n) {
			if (ku == 5 && ten <= 83)
				pos = put_sjis(dst, pos,
					       func == 15 ? 5 : 4, ten);
			else
				pos = put_sjis(dst, pos, ku, ten);
			i += n;
			continue;
		}
		if (!roma_is_letter(c)) {
			if (c >= 0x20 && c < 0x7f) {
				pos = put_fullwidth_ascii(dst, pos, c);
				i++;
				continue;
			}
			if (is_sjis_lead(c) && i + 1 < len) {
				/* fullwidth input: ASK68K treats
				 * it byte-wise and produces
				 * garbage; pass kana through in
				 * the target script instead. */
				sjis_ku_ten(c, s[i + 1], &ku, &ten);
				if ((ku == 4 || ku == 5) && ten <= 83)
					pos = put_sjis(dst, pos,
						       func == 15 ? 5 : 4,
						       ten);
				else {
					dst[pos++] = (char)c;
					dst[pos++] = (char)s[i + 1];
				}
				i += 2;
				continue;
			}
			break;	/* invalid unit */
		}
		/* n before a consonant (not n/y/vowel) -> n */
		if (roma_lower(c) == 'n' && i + 1 < len &&
		    roma_is_letter(s[i + 1])) {
			int d = roma_lower(s[i + 1]);
			if (d != 'a' && d != 'i' && d != 'u' &&
			    d != 'e' && d != 'o' && d != 'y' &&
			    d != 'n') {
				pos = roma_put(dst, pos, "\x82\xf1",
					       (int)func);
				i++;
				continue;
			}
		}
		if (roma_lower(c) == 'n' &&
		    (i + 1 >= len || s[i + 1] == '\'')) {
			pos = roma_put(dst, pos, "\x82\xf1",
				       (int)func);
			i += (i + 1 < len) ? 2 : 1;
			continue;
		}
		/* sokuon: doubled consonant, unit is the pair
		 * head; the following unit is parsed next. */
		if (i + 1 < len && roma_is_sokuon_pair(c, s[i + 1])) {
			/* only when the rest can form a unit */
			const char *o2;
			if (roma_match(s + i + 1, len - i - 1, &o2) ||
			    roma_is_prefix(s + i + 1, len - i - 1)) {
				pos = roma_put(dst, pos, "\x82\xc1",
					       (int)func);
				i++;
				continue;
			}
		}
		n = roma_match(s + i, len - i, &out);
		if (n) {
			/* A shorter match that is also a prefix of
			 * a longer unit at end of input is still
			 * complete (e.g. "ka" at end).  But "n"
			 * alone is not in the table; handled by
			 * the stop path below. */
			pos = roma_put(dst, pos, out, (int)func);
			i += n;
			continue;
		}
		break;	/* incomplete or invalid unit */
	}
	if (i >= len) {
		dst[pos] = '\0';
		return 0;
	}
	if (i == 0)
		return 0;	/* first unit: write nothing */
	/* converted prefix, deliberately unterminated */
	return i;
}

/* ---------- #62/#63 MEAN (attributed) strings ---------- */
/* Measured format (fpprobe5 W04/W05): #62 writes
 * (attribute, byte) pairs terminated by 00 00 and returns
 * the source byte length.  KIND=0: ASCII/halfwidth-kana
 * attribute 0x00, SJIS lead 0x07, trail 0x08.  KIND!=0 adds
 * the 0x70 base (0x70/0x77/0x78).  #63 changes the base of
 * the first LEN pairs: KIND!=0 sets 0x70, KIND=0 clears it
 * (the +7/+8 SJIS distinction is kept); it returns 0 and,
 * unlike ASK68K, stops at the 00 00 terminator. */
static long fp_str62(const char *src, char *dst, long kind)
{
	const unsigned char *s;
	int base = kind ? 0x70 : 0x00;
	int len, i = 0, pos = 0;
	if (!src || !dst)
		return -1;
	len = slen(src);
	if (src == dst) {
		if (len > FP_STR_MAX)
			return -1;
		src = fp_src_snapshot(src, dst);
	}
	s = (const unsigned char *)src;
	while (i < len) {
		if (is_sjis_lead(s[i]) && i + 1 < len) {
			dst[pos++] = (char)(base | 0x07);
			dst[pos++] = (char)s[i];
			dst[pos++] = (char)(base | 0x08);
			dst[pos++] = (char)s[i + 1];
			i += 2;
		} else {
			dst[pos++] = (char)base;
			dst[pos++] = (char)s[i];
			i++;
		}
	}
	dst[pos++] = 0;
	dst[pos] = 0;
	return len;
}

static long fp_str63(char *mean, long len, long kind)
{
	long i;
	if (!mean)
		return -1;
	for (i = 0; i < len; i++) {
		unsigned char attr = (unsigned char)mean[2 * i];
		if (attr == 0 && mean[2 * i + 1] == 0)
			break;	/* terminator: stop (safe side) */
		mean[2 * i] = (char)(kind ? (attr | 0x70)
					  : (attr & ~0x70));
	}
	return 0;
}

/* ---------- FP conversion state ---------- */
#define FP_MAX_CAND 512
static int fp_open;		/* #28 session open */
static int fp_active;		/* conversion in progress */
static int fp_nseg;
static int fp_focus;		/* focus segment; == fp_nseg after
				 * #25 decided the last segment */
static int fp_pos;		/* virtual candidate index in focus */
static int fp_sel[MAX_SEG];	/* engine cand or FP_CAND_* */
static int fp_order_mode[MAX_SEG]; /* base order: 0 normal,
				      1 forced insert at head,
				      2 reading moved to head */
static int fp_order_cand[MAX_SEG]; /* inserted special / reading idx */
static int fp_head_active[MAX_SEG]; /* entry rebuild in effect */
static int fp_head_cand[MAX_SEG];  /* candidate placed first on
				      entry; the rest follow in
				      base order without it */
static char fp_reading[EDIT_MAX + 1];
static char fp_accum[80];	/* #26/#27 accumulation, max 78 */
static int fp_accum_len;

void fp_invalidate_conversion(void)
{
	fp_active = 0;
	fp_nseg = 0;
	fp_focus = 0;
	fp_pos = 0;
}

#ifdef MOFEP_FP_TRACE
/* State snapshot for the FP trace (mofep_fptrace.c fills the
 * mofep.S fields: fixed/kmode/knjmode). */
void fp_trace_get_state(struct fp_trace_state *st)
{
	st->pos = (short)fp_pos;
	st->open = (signed char)fp_open;
	st->active = (signed char)fp_active;
	st->focus = (signed char)fp_focus;
	st->nseg = (signed char)fp_nseg;
}
#endif

static int fp_engine_usable(void)
{
	return fp_open && knj_fixed == 0 && engine_ready;
}

static int fp_nr_cand_engine(int seg)
{
	int n = fp_engine_nr_candidate(seg);
	if (n < 0)
		n = 0;
	if (n > FP_MAX_CAND)
		n = FP_MAX_CAND;
	return n;
}

static int fp_nr_cand_virtual(int seg)
{
	int n = fp_nr_cand_engine(seg);
	if (fp_order_mode[seg] == 1)
		n++;
	return n;
}


/* Fetch a candidate, converting forced-conversion specials
 * from the segment reading in the common layer.  This keeps
 * #37-#40 identical on all engines (libsj3anthy's halfkana
 * special candidate is garbled, measured in XEiJ). */
static int fp_get(int seg, int cand, char *buf, int bufsize)
{
	static char reading[256];
	int n, i, pos;
	if (cand >= 0 || cand == FP_CAND_UNCONVERTED)
		return fp_engine_get_segment(seg, cand, buf, bufsize);
	n = fp_engine_get_segment(seg, FP_CAND_UNCONVERTED,
				  reading, sizeof reading);
	if (n < 0)
		return -1;
	reading[n] = '\0';
	if (cand == FP_CAND_HALFKANA) {
		fp_str14(reading, buf);
		return slen(buf);
	}
	pos = 0;
	for (i = 0; i + 1 < n && pos + 2 < bufsize; i += 2) {
		int ku, ten;
		if (!is_sjis_lead((unsigned char)reading[i])) {
			buf[pos++] = reading[i];
			i--;
			continue;
		}
		sjis_ku_ten((unsigned char)reading[i],
			    (unsigned char)reading[i + 1], &ku, &ten);
		if (cand == FP_CAND_KATAKANA && ku == 4 && ten <= 83)
			ku = 5;
		else if (cand == FP_CAND_HIRAGANA && ku == 5 && ten <= 83)
			ku = 4;
		pos = put_sjis(buf, pos, ku, ten);
	}
	buf[pos] = '\0';
	return pos;
}

/* base-order index -> engine candidate id.  The base order
 * is the engine order, with the #37/#39 forced candidate
 * inserted at the head (mode 1) or the #38/#40 reading
 * candidate moved to the head (mode 2). */
static int fp_base_cand(int seg, int vpos)
{
	if (fp_order_mode[seg] == 1) {
		if (vpos == 0)
			return fp_order_cand[seg];
		return vpos - 1;
	}
	if (fp_order_mode[seg] == 2) {
		int r = fp_order_cand[seg];
		if (vpos == 0)
			return r;
		if (vpos <= r)
			return vpos - 1;
		return vpos;
	}
	return vpos;
}

/* virtual index -> engine candidate id, applying the entry
 * rebuild: the candidate selected when the segment was
 * entered comes first, then the base order without it.
 * This generalises modes 1/2 (forced/reading candidate
 * already at the head: the rebuild is the identity while
 * that candidate stays selected) instead of replacing
 * them.  Block ranges are computed over this order. */
static int fp_virtual_cand(int seg, int vpos)
{
	int nr, i, seen;
	if (!fp_head_active[seg])
		return fp_base_cand(seg, vpos);
	if (vpos == 0)
		return fp_head_cand[seg];
	nr = fp_nr_cand_virtual(seg);
	seen = 0;
	for (i = 0; i < nr; i++) {
		int cand = fp_base_cand(seg, i);
		if (cand == fp_head_cand[seg])
			continue;
		if (++seen == vpos)
			return cand;
	}
	return fp_base_cand(seg, vpos);	/* unreachable if head
					 * is in the base order */
}

/* Enter a segment (#35/#36 move, #25 advance, #19 start):
 * rebuild its order with the selected candidate first and
 * put the position on it.  A selection that is not in the
 * candidate list (no candidates: unconverted) leaves the
 * base order alone. */
static void fp_enter_segment(int seg)
{
	int nr = fp_nr_cand_virtual(seg);
	int i;
	fp_focus = seg;
	fp_pos = 0;
	fp_head_active[seg] = 0;
	for (i = 0; i < nr; i++) {
		if (fp_base_cand(seg, i) == fp_sel[seg]) {
			fp_head_active[seg] = 1;
			fp_head_cand[seg] = fp_sel[seg];
			break;
		}
	}
}

static int fp_cand_len(int seg, int vpos)
{
	static char buf[256];
	int n = fp_get(seg, fp_virtual_cand(seg, vpos),
				      buf, sizeof buf);
	return n < 0 ? 0 : n;
}

void fp_block_range(const int *lens, int nr, int pos,
		    int *start, int *end)
{
	int ps = 0;
	if (nr <= 0) {
		*start = *end = 0;
		return;
	}
	if (pos < 0)
		pos = 0;
	if (pos >= nr)
		pos = nr - 1;
	for (;;) {
		int cost = 0, i = ps;
		while (i < nr && i - ps < 9) {
			int c = lens[i] + 4;
			if (i > ps && cost + c > 70)
				break;
			cost += c;
			i++;
		}
		if (pos < i || i >= nr) {
			*start = ps;
			*end = i;
			return;
		}
		ps = i;
	}
}

static void fp_focus_block(int *start, int *end)
{
	static int lens[FP_MAX_CAND + 1];
	int nr = fp_nr_cand_virtual(fp_focus);
	int i;
	for (i = 0; i < nr; i++)
		lens[i] = fp_cand_len(fp_focus, i);
	fp_block_range(lens, nr, fp_pos, start, end);
}

/* Write KOUHO (focus candidate) and KOUZOKU (following
 * segments' selected candidates concatenated). */
static void fp_write_kouho(char *kouho, char *kouzoku)
{
	static char buf[256];
	int i, pos = 0;
	if (fp_focus >= fp_nseg) {
		/* past the last segment (all decided by #25) */
		if (kouho)
			kouho[0] = '\0';
		if (kouzoku)
			kouzoku[0] = '\0';
		return;
	}
	if (kouho) {
		int n = fp_get(fp_focus,
					      fp_sel[fp_focus],
					      buf, sizeof buf);
		if (n < 0)
			n = 0;
		buf[n] = '\0';
		scopy(kouho, buf, 1024);
	}
	if (kouzoku) {
		for (i = fp_focus + 1; i < fp_nseg; i++) {
			int n = fp_get(i, fp_sel[i],
						      buf, sizeof buf);
			int j;
			if (n < 0)
				continue;
			for (j = 0; j < n && pos < 1024; j++)
				kouzoku[pos++] = buf[j];
		}
		kouzoku[pos] = '\0';
	}
}

static void fp_reset_selections(int from)
{
	int i;
	for (i = from; i < MAX_SEG; i++) {
		fp_sel[i] = 0;
		fp_order_mode[i] = 0;
		fp_order_cand[i] = 0;
		fp_head_active[i] = 0;
		fp_head_cand[i] = 0;
	}
}

static int fp_start_conversion(const char *reading)
{
	int i;
	if (!reading || !reading[0]) {
		fp_invalidate_conversion();
		return 0;
	}
	if (slen(reading) > 128)
		return -1;
	/* FP conversion shares the engine context with normal
	 * CON-input conversion: drop the normal state so it
	 * cannot later commit against this conversion. */
	conv_active = 0;
	conv_list = 0;
	scopy(fp_reading, reading, EDIT_MAX);
	if (fp_engine_set_string(fp_reading) != 0) {
		fp_invalidate_conversion();
		return -1;
	}
	fp_nseg = fp_engine_nr_segment();
	if (fp_nseg > MAX_SEG)
		fp_nseg = MAX_SEG;
	if (fp_nseg <= 0) {
		fp_invalidate_conversion();
		return -1;
	}
	fp_reset_selections(0);
	for (i = 0; i < fp_nseg; i++) {
		if (fp_nr_cand_engine(i) <= 0)
			fp_sel[i] = FP_CAND_UNCONVERTED;
	}
	fp_active = 1;
	fp_enter_segment(0);
	return fp_nr_cand_virtual(0);
}

static void fp_refresh_nseg(void)
{
	fp_nseg = fp_engine_nr_segment();
	if (fp_nseg > MAX_SEG)
		fp_nseg = MAX_SEG;
	if (fp_focus > fp_nseg)
		fp_focus = fp_nseg;	/* past-the-end is valid */
	if (fp_focus < 0)
		fp_focus = 0;
}

/* Sequential (#26 MODE=0) intermediate display, approximate:
 * punctuation converts everything before it at once; without
 * punctuation the leading segments are shown converted once
 * roughly two segments of reading remain behind them. */
static void fp_write_retbuf(char *retbuf, long mode)
{
	int i;
	if (!retbuf)
		return;
	if (mode == 1 || fp_accum_len == 0) {
		scopy(retbuf, fp_accum, 1024);
		return;
	}
	/* MODE=0: convert a copy through the engine.  This
	 * disturbs any FP conversion state, which matches the
	 * single-context model; #19 BUF=0 re-converts. */
	{
		static char save_reading[EDIT_MAX + 1];
		int was_active = fp_active;
		int nseg, convert_upto, pos = 0;
		scopy(save_reading, fp_reading, EDIT_MAX);
		if (fp_engine_set_string(fp_accum) != 0) {
			scopy(retbuf, fp_accum, 1024);
			return;
		}
		nseg = fp_engine_nr_segment();
		if (nseg > MAX_SEG)
			nseg = MAX_SEG;
		/* find punctuation position in reading bytes */
		convert_upto = 0;
		for (i = 0; i + 1 < fp_accum_len; i += 2) {
			unsigned char c = (unsigned char)fp_accum[i];
			unsigned char d = (unsigned char)fp_accum[i + 1];
			if (c == 0x81 && (d == 0x41 || d == 0x42 ||
					  d == 0x49 || d == 0x48 ||
					  d == 0x45)) {
				convert_upto = nseg; /* 、。！？・ */
				break;
			}
		}
		if (!convert_upto && nseg > 2)
			convert_upto = nseg - 2;
		for (i = 0; i < nseg; i++) {
			static char buf[256];
			int cand = (i < convert_upto) ? 0
						      : FP_CAND_UNCONVERTED;
			int n = fp_get(i, cand,
						      buf, sizeof buf);
			int j;
			if (n < 0)
				continue;
			for (j = 0; j < n && pos < 1024; j++)
				retbuf[pos++] = buf[j];
		}
		retbuf[pos] = '\0';
		/* restore previous FP conversion if there was one */
		if (was_active && save_reading[0]) {
			if (fp_engine_set_string(save_reading) == 0)
				fp_refresh_nseg();
			else
				fp_invalidate_conversion();
		} else {
			fp_invalidate_conversion();
		}
	}
}

/* ---------- dispatch ---------- */
long c_fp_dispatch(long func, const long *args)
{
	char *a0 = (char *)args[0];
	char *a1 = (char *)args[1];
	char *a2 = (char *)args[2];
	char *a3 = (char *)args[3];
	char *a4 = (char *)args[4];

	switch (func) {
	case 13:
		return fp_str13(a0, a1);
	case 14:
		return fp_str14(a0, a1);
	case 15:
	case 16:
		return fp_str15_16(func, a0, a1);
	case 17:
	case 18:
		return fp_str17_18(func, a0, a1);
	case 42:
#if defined(MOFEP_FP_TRACE) && !defined(FP_HOST_TEST)
		/* Trace readout (fpget.x) hides behind a magic
		 * first argument; a plain #42 still returns 0. */
		if (args[0] == MOFEP_FP_TRACE_MAGIC)
			return fp_trace_magic(args);
#endif
		return 0;
	case 51:
		return 300;	/* ASK68K measured dictionary version */
	case 41:
		if (!a0 || !a1)
			return -1;
		scopy(a0, dic_path, 127);
		scopy(a1, dic_path, 127);
		return 0;
	case 28:
		if (knj_fixed != 0 || !engine_ready)
			return -1;
		fp_open = 1;
		return 0;
	case 29:
		if (knj_fixed != 0)
			return -1;
		fp_open = 0;
		fp_invalidate_conversion();
		fp_accum_len = 0;
		fp_accum[0] = '\0';
		return 0;
	case 54:
		/* Echo mode setting.  MoFEP only has the system
		 * line display, so MODE=0 succeeds and MODE=1
		 * (echo) honestly fails instead of pretending
		 * support; other values are mode errors (2),
		 * as measured on ASK68K. */
		return args[0] == 0 ? 0 : 2;
	case 55:
		return 0;	/* system line mode */
	case 56:
		/* Echo mode fix setting: MODE=0 (fix) matches
		 * the current state (echo cannot be enabled),
		 * MODE=1 (unfix) cannot be honoured.  ASK68K
		 * accepts both; the failure return mirrors
		 * #54 MODE=1 above. */
		return args[0] == 0 ? 0 : 2;
	case 62:
		return fp_str62(a0, a1, args[2]);
	case 63:
		return fp_str63(a0, args[1], args[2]);
	default:
		break;
	}

	/* engine functions #19-#27, #33-#40 */
	if (!((func >= 19 && func <= 27) ||
	      (func >= 33 && func <= 40)))
		return -1;
	if (func >= 20 && func <= 23 && !fp_active) {
		/* No conversion: ASK68K returns 0 without
		 * writing the buffers (fpprobe5 U00/Z01), even
		 * before prep.  Unlike ASK68K this does not
		 * poison the session: a following #19 works. */
		if (!a0 || !a1)
			return -1;
		return 0;
	}
	if (!fp_engine_usable())
		return -1;

	switch (func) {
	case 19: {
		const char *reading = a0 ? a0 : fp_accum;
		int r;
		if (!a1 || !a2)
			return -1;
		if (!reading[0]) {
			fp_invalidate_conversion();
			a1[0] = '\0';
			a2[0] = '\0';
			return 0;
		}
		r = fp_start_conversion(reading);
		if (r < 0)
			return -1;
		fp_write_kouho(a1, a2);
		return r;
	}
	case 20:
	case 21: {
		int start, end;
		if (!fp_active || !a0 || !a1)
			return -1;
		if (fp_focus >= fp_nseg)
			return 0;	/* all decided: unwritten */
		fp_focus_block(&start, &end);
		if (func == 21) {
			if (fp_pos + 1 >= end) {
				fp_write_kouho(a0, a1);
				return 0;
			}
			fp_pos++;
		} else {
			if (fp_pos <= start) {
				fp_write_kouho(a0, a1);
				return 0;
			}
			fp_pos--;
		}
		fp_sel[fp_focus] = fp_virtual_cand(fp_focus, fp_pos);
		fp_write_kouho(a0, a1);
		return fp_pos - start + 1;
	}
	case 22:
	case 23: {
		int start, end, nr;
		if (!fp_active || !a0 || !a1)
			return -1;
		if (fp_focus >= fp_nseg)
			return 0;	/* all decided: unwritten */
		nr = fp_nr_cand_virtual(fp_focus);
		fp_focus_block(&start, &end);
		if (func == 23) {
			if (end >= nr) {
				fp_write_kouho(a0, a1);
				return 0;
			}
			fp_pos = end;
		} else if (start <= 0) {
			/* First block: ASK68K resets to the
			 * block head (return 0, K = head
			 * candidate, position at the head), so
			 * a following #21 yields candidate 2
			 * (fpprobe5 M01/M08). */
			fp_pos = 0;
			fp_sel[fp_focus] =
				fp_virtual_cand(fp_focus, fp_pos);
			fp_write_kouho(a0, a1);
			return 0;
		} else {
			int s2, e2;
			{
				static int lens[FP_MAX_CAND + 1];
				int i;
				for (i = 0; i < nr; i++)
					lens[i] = fp_cand_len(fp_focus, i);
				fp_block_range(lens, nr, start - 1,
					       &s2, &e2);
			}
			fp_pos = s2;
			start = s2;
			end = e2;
		}
		fp_sel[fp_focus] = fp_virtual_cand(fp_focus, fp_pos);
		fp_write_kouho(a0, a1);
		if (func == 23) {
			int s3, e3;
			fp_focus_block(&s3, &e3);
			return e3 - s3;
		}
		return end - start;
	}
	case 24: {
		static char buf[256];
		int i, pos = 0;
		if (!fp_active || !a0)
			return -1;
		for (i = 0; i < fp_nseg; i++) {
			int n = fp_get(i, fp_sel[i],
						      buf, sizeof buf);
			int j;
			if (n < 0)
				continue;
			for (j = 0; j < n && pos < 1024; j++)
				a0[pos++] = buf[j];
		}
		a0[pos] = '\0';
		/* Learning happens here, once, with the final
		 * selections (including any changed after a
		 * #25 decision); #25 itself never commits. */
		fp_engine_commit_all(fp_sel, fp_nseg);
		fp_invalidate_conversion();
		fp_accum_len = 0;
		fp_accum[0] = '\0';
		return 0;
	}
	case 25: {
		/* Decide the focus segment's candidate NO
		 * (1-based within the current block) and advance
		 * the focus; all segments/selections are kept
		 * (fpprobe5 M06-M10/V08).  C = decided candidate,
		 * K/Z = next segment's selection and what
		 * follows it, NK = its candidate total; after
		 * the last segment K = Z = "" and NK = 0, and a
		 * further #25 returns 0 with C/K/Z empty.
		 * No learning here: #24 commits once.  The #26
		 * accumulation is kept until #24 as well. */
		long no = args[0];
		int start, end, cand, read_len, n;
		static char buf[256];
		if (!fp_active || !a1 || !a2 || !a3 || !a4)
			return -1;
		if (fp_focus >= fp_nseg) {
			a1[0] = '\0';
			a2[0] = '\0';
			a3[0] = '\0';
			*(short *)a4 = 0;
			return 0;
		}
		fp_focus_block(&start, &end);
		if (no < 1 || no > end - start)
			return 0;	/* buffers untouched */
		cand = fp_virtual_cand(fp_focus, start + (int)no - 1);
		fp_sel[fp_focus] = cand;
		n = fp_get(fp_focus, FP_CAND_UNCONVERTED,
				  buf, sizeof buf);
		read_len = n < 0 ? 0 : n;
		n = fp_get(fp_focus, cand, buf, sizeof buf);
		if (n < 0)
			n = 0;
		buf[n] = '\0';
		scopy(a1, buf, 1024);
		if (fp_focus + 1 < fp_nseg) {
			fp_enter_segment(fp_focus + 1);
			fp_write_kouho(a2, a3);
			*(short *)a4 =
				(short)fp_nr_cand_virtual(fp_focus);
		} else {
			fp_focus = fp_nseg;	/* past the end */
			fp_pos = 0;
			a2[0] = '\0';
			a3[0] = '\0';
			*(short *)a4 = 0;
		}
		return read_len;
	}
	case 26: {
		long mode = args[2];
		if (!a1)
			return -1;
		if (!a0) {
			fp_accum_len = 0;
			fp_accum[0] = '\0';
			return 0;	/* RETBUF untouched (measured) */
		}
		{
			int add = slen(a0);
			int i;
			if (fp_accum_len + add > 78)
				return -1;	/* keep accumulation */
			for (i = 0; i < add; i++)
				fp_accum[fp_accum_len++] = a0[i];
			fp_accum[fp_accum_len] = '\0';
		}
		fp_write_retbuf(a1, mode);
		return 0;
	}
	case 27: {
		long n = args[0];
		long mode = args[2];
		if (!a1)
			return -1;
		if (n < 0 || (n & 1) || n > fp_accum_len)
			return -1;	/* keep accumulation */
		fp_accum_len -= (int)n;
		fp_accum[fp_accum_len] = '\0';
		fp_write_retbuf(a1, mode);
		return 0;
	}
	case 33:
	case 34: {
		int delta = (func == 33) ? 1 : -1;
		if (!fp_active || !a0 || !a1)
			return -1;
		if (fp_focus >= fp_nseg)
			return 0;	/* all decided: limit-like,
					 * buffers untouched */
		if (!fp_engine_resize(fp_focus, delta))
			return 0;	/* limit: buffers untouched */
		fp_refresh_nseg();
		fp_reset_selections(fp_focus);
		fp_pos = 0;
		fp_sel[fp_focus] = fp_nr_cand_engine(fp_focus) > 0
					 ? 0 : FP_CAND_UNCONVERTED;
		fp_write_kouho(a0, a1);
		return fp_nr_cand_virtual(fp_focus);
	}
	case 35:
	case 36:
		if (!fp_active || !a0 || !a1)
			return -1;
		if (func == 35 && fp_focus <= 0)
			return 0;	/* boundary: unwritten */
		if (func == 36 && fp_focus >= fp_nseg - 1)
			return 0;	/* boundary: unwritten */
		/* Entering rebuilds the order with the
		 * selected candidate first (fpprobe5
		 * M04/M05); from past-the-end, #35 re-enters
		 * the last segment (M07). */
		fp_enter_segment(fp_focus + ((func == 36) ? 1 : -1));
		fp_write_kouho(a0, a1);
		return fp_nr_cand_virtual(fp_focus);
	case 37:
	case 38:
	case 39:
	case 40: {
		static char reading[256];
		static char candbuf[256];
		int i, nr, ridx = -1;
		if (!fp_active || !a0 || !a1)
			return -1;
		if (fp_focus >= fp_nseg)
			return -1;	/* all decided: no segment
					 * to force, unwritten */
		/* The forced/reading candidate becomes the
		 * new base-order head; any entry rebuild is
		 * superseded (it is re-applied on re-entry). */
		fp_head_active[fp_focus] = 0;
		if (func == 37 || func == 39) {
			/* forced candidate inserted at head */
			fp_order_mode[fp_focus] = 1;
			fp_order_cand[fp_focus] =
				(func == 37) ? FP_CAND_KATAKANA
					     : FP_CAND_HALFKANA;
			fp_sel[fp_focus] = fp_order_cand[fp_focus];
			fp_pos = 0;
		} else {
			/* reading candidate moved to head */
			int n = fp_get(
					fp_focus, FP_CAND_UNCONVERTED,
					reading, sizeof reading);
			if (n < 0)
				n = 0;
			reading[n] = '\0';
			nr = fp_nr_cand_engine(fp_focus);
			for (i = 0; i < nr; i++) {
				int m = fp_get(
						fp_focus, i,
						candbuf, sizeof candbuf);
				if (m < 0)
					continue;
				candbuf[m] = '\0';
				if (seq(candbuf, reading)) {
					ridx = i;
					break;
				}
			}
			if (ridx >= 0) {
				fp_order_mode[fp_focus] = 2;
				fp_order_cand[fp_focus] = ridx;
				fp_sel[fp_focus] = ridx;
			} else {
				fp_order_mode[fp_focus] = 1;
				fp_order_cand[fp_focus] =
					FP_CAND_UNCONVERTED;
				fp_sel[fp_focus] = FP_CAND_UNCONVERTED;
			}
			fp_pos = 0;
		}
		fp_write_kouho(a0, a1);
		return 0;
	}
	default:
		return -1;
	}
}
