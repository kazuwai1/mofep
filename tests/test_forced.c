/* test_forced.c - host tests for the input-state forced
 * conversions of mofep_conv.c (MoFEP test suite):
 *   action 14 forced hiragana, 15 forced katakana,
 *   16 forced halfkana, 22 forced romaji (incl. romaji undo).
 *
 * Build & run (from ~/workspace/coding/myfep):
 *   gcc -Wall -Wextra -DCONV_HOST_TEST \
 *       -I../anthy-x68k/anthy-src -I. \
 *       -o /tmp/test_forced tests/test_forced.c mofep_conv.c
 *   /tmp/test_forced
 *
 * CONV_HOST_TEST only empties putmes() (IOCS _B_PUTMES) in
 * mofep_conv.c; the conversion logic is the production code.
 * libanthy / bridge entry points are stubbed below: the
 * input-state actions must not call them, and the stubs count
 * and report any call (checked at the end).
 *
 * All strings are SJIS byte strings written as \xNN escapes
 * (generated/checked with python3 cp932); the Japanese in the
 * comments is the reading of each case.  Romaji output is
 * fullwidth uppercase (e.g. AIUEO = 82 60 82 68 82 74 82 64
 * 82 6e); the apostrophe in KAN'I is fullwidth (81 66).
 *
 * Fixed in gas35 (2026-12-22; formerly expected failures):
 * (1) Halfwidth choonpu (0xb0) decodes to ku1/ten28, so
 * halfkana -> hiragana/katakana restores 81 5b and
 * romanizing halfwidth input repeats the vowel.
 * (2) Halfwidth vu (b3 de) combines to vu (83 94): the
 * dakuten check tests ten == 6 (u), not ten 5 (small u),
 * in both forced_input_convert and roma_decode.
 *
 * Fixed in gas41 (2026-12-22): forced hiragana keeps vu
 * (ten 84) katakana, like small ka/ke (ten 85/86); it has
 * no hiragana form in JIS X 0208 and used to become the
 * undefined code 82 f2.
 */
#include <stdio.h>
#include <string.h>
#include <anthy/anthy.h>
#include "anthy_bridge.h"

int c_conv_action(int action, char *edit, char *out);

/* ---- stubs: input-state actions must not reach libanthy ---- */
anthy_context_t myfep_ac = 0;
int engine_ready = 0;
static int stub_calls;

static void stub_hit(const char *name)
{
	stub_calls++;
	fprintf(stderr, "STUB CALLED: %s\n", name);
}

long shim_arena_fail(void) { stub_hit("shim_arena_fail"); return 0; }

int anthy_get_segment(anthy_context_t ac, int i, int c, char *buf, int len)
{
	(void)ac; (void)i; (void)c; (void)len;
	stub_hit("anthy_get_segment");
	if (buf) buf[0] = '\0';
	return -1;
}
int anthy_get_segment_stat(anthy_context_t ac, int i,
			   struct anthy_segment_stat *ss)
{
	(void)ac; (void)i; (void)ss;
	stub_hit("anthy_get_segment_stat");
	return -1;
}
int anthy_get_stat(anthy_context_t ac, struct anthy_conv_stat *st)
{
	(void)ac; (void)st;
	stub_hit("anthy_get_stat");
	return -1;
}
int anthy_set_string(anthy_context_t ac, const char *s)
{
	(void)ac; (void)s;
	stub_hit("anthy_set_string");
	return -1;
}
int anthy_commit_segment(anthy_context_t ac, int i, int c)
{
	(void)ac; (void)i; (void)c;
	stub_hit("anthy_commit_segment");
	return -1;
}
void anthy_resize_segment(anthy_context_t ac, int i, int d)
{
	(void)ac; (void)i; (void)d;
	stub_hit("anthy_resize_segment");
}
int anthy_bridge_sjis_to_euc(const char *src, char *dst, size_t dst_size)
{
	(void)src;
	stub_hit("anthy_bridge_sjis_to_euc");
	if (dst && dst_size) dst[0] = '\0';
	return -1;
}
int anthy_bridge_euc_to_sjis(const char *src, char *dst, size_t dst_size)
{
	(void)src;
	stub_hit("anthy_bridge_euc_to_sjis");
	if (dst && dst_size) dst[0] = '\0';
	return -1;
}

/* ---- harness ---- */
static int n_cases, n_asserts, n_fail;

static void dump_hex(const char *label, const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	fprintf(stderr, "  %s (%d bytes):", label, (int)strlen(s));
	while (*p)
		fprintf(stderr, " %02x", *p++);
	fprintf(stderr, "\n");
}

/* Clear the romaji-undo state (roma_saved_* in conv41) between
 * independent cases: an action-14 call whose edit_buf differs
 * from the saved romanized form drops the saved state.  The
 * dummy can never equal a saved form (fullwidth romaji, or
 * halfwidth uppercase romaji), so this always clears it. */
static void reset_undo(void)
{
	char dummy[16] = "zZ9reset!";
	char out[16];
	c_conv_action(14, dummy, out);
}

static void expect(const char *name, int action, const char *edit,
		   int ret, const char *expected)
{
	n_asserts++;
	if (ret == (int)strlen(expected) && strcmp(edit, expected) == 0)
		return;
	n_fail++;
	fprintf(stderr, "FAIL %s (action %d): ret=%d, expected ret=%d\n",
		name, action, ret, (int)strlen(expected));
	dump_hex("got     ", edit);
	dump_hex("expected", expected);
}

/* one action on a fresh edit_buf */
static void check1(const char *name, int action, const char *input,
		   const char *expected)
{
	char edit[512], out[512];
	int ret;
	n_cases++;
	reset_undo();
	strcpy(edit, input);
	ret = c_conv_action(action, edit, out);
	expect(name, action, edit, ret, expected);
}

struct step { int action; const char *expected; };

/* chained actions on one edit_buf; action 0 simulates a user
 * edit on the GAS side (typing / backspace): edit_buf is
 * replaced by the expected string, no c_conv_action call. */
static void check_seq(const char *name, const char *input,
		      const struct step *steps, int nsteps)
{
	char edit[512], out[512];
	int i;
	n_cases++;
	reset_undo();
	strcpy(edit, input);
	for (i = 0; i < nsteps; i++) {
		if (steps[i].action == 0) {
			strcpy(edit, steps[i].expected);
			continue;
		}
		expect(name, steps[i].action, edit,
		       c_conv_action(steps[i].action, edit, out),
		       steps[i].expected);
	}
}

#define SEQ(name, input, ...) do { \
	static const struct step steps[] = { __VA_ARGS__ }; \
	check_seq(name, input, steps, \
		  (int)(sizeof steps / sizeof steps[0])); \
} while (0)

int main(void)
{
	/* あいうえお -> ＡＩＵＥＯ */
	check1("romaji aiueo", 22, "\x82\xa0\x82\xa2\x82\xa4\x82\xa6\x82\xa8", "\x82`\x82" "h\x82" "t\x82" "d\x82" "n");
	/* かんじ -> ＫＡＮＪＩ */
	check1("romaji kanji", 22, "\x82\xa9\x82\xf1\x82\xb6", "\x82" "j\x82`\x82" "m\x82" "i\x82" "h");
	/* きょう -> ＫＹＯＵ */
	check1("romaji kyou (yoon)", 22, "\x82\xab\x82\xe5\x82\xa4", "\x82" "j\x82" "x\x82" "n\x82" "t");
	/* でんしゃ -> ＤＥＮＳＨＡ */
	check1("romaji densha (yoon)", 22, "\x82\xc5\x82\xf1\x82\xb5\x82\xe1", "\x82" "c\x82" "d\x82" "m\x82" "r\x82" "g\x82`");
	/* ちょっと -> ＣＨＯＴＴＯ */
	check1("romaji chotto (sokuon+yoon)", 22, "\x82\xbf\x82\xe5\x82\xc1\x82\xc6", "\x82" "b\x82" "g\x82" "n\x82" "s\x82" "s\x82" "n");
	/* がっこう -> ＧＡＫＫＯＵ */
	check1("romaji gakkou (sokuon)", 22, "\x82\xaa\x82\xc1\x82\xb1\x82\xa4", "\x82" "f\x82`\x82" "j\x82" "j\x82" "n\x82" "t");
	/* ずっと -> ＺＵＴＴＯ */
	check1("romaji zutto (sokuon)", 22, "\x82\xb8\x82\xc1\x82\xc6", "\x82" "y\x82" "t\x82" "s\x82" "s\x82" "n");
	/* まっちゃ -> ＭＡＴＣＨＡ */
	check1("romaji matcha (sokuon+chi)", 22, "\x82\xdc\x82\xc1\x82\xbf\x82\xe1", "\x82" "l\x82`\x82" "s\x82" "b\x82" "g\x82`");
	/* パーティー -> ＰＡＡＴＩＩ */
	check1("romaji paatii (choonpu)", 22, "\x83" "p\x81[\x83" "e\x83" "B\x81[", "\x82" "o\x82`\x82`\x82" "s\x82" "h\x82" "h");
	/* てぃー -> ＴＩＩ */
	check1("romaji tii (small i + choonpu)", 22, "\x82\xc4\x82\xa1\x81[", "\x82" "s\x82" "h\x82" "h");
	/* らーめん -> ＲＡＡＭＥＮ */
	check1("romaji raamen (choonpu)", 22, "\x82\xe7\x81[\x82\xdf\x82\xf1", "\x82" "q\x82`\x82`\x82" "l\x82" "d\x82" "m");
	/* かんい -> ＫＡＮ’Ｉ */
	check1("romaji kan'i (n + vowel)", 22, "\x82\xa9\x82\xf1\x82\xa2", "\x82" "j\x82`\x82" "m\x81" "f\x82" "h");
	/* かんよう -> ＫＡＮ’ＹＯＵ */
	check1("romaji kan'you (n + y)", 22, "\x82\xa9\x82\xf1\x82\xe6\x82\xa4", "\x82" "j\x82`\x82" "m\x81" "f\x82" "x\x82" "n\x82" "t");
	/* かんな -> ＫＡＮＮＡ */
	check1("romaji kanna (n + n, no apostrophe)", 22, "\x82\xa9\x82\xf1\x82\xc8", "\x82" "j\x82`\x82" "m\x82" "m\x82`");
	/* ほん -> ＨＯＮ */
	check1("romaji hon (final n)", 22, "\x82\xd9\x82\xf1", "\x82" "g\x82" "n\x82" "m");
	/* しんぶん -> ＳＨＩＮＢＵＮ */
	check1("romaji shinbun (n + b)", 22, "\x82\xb5\x82\xf1\x82\xd4\x82\xf1", "\x82" "r\x82" "g\x82" "h\x82" "m\x82" "a\x82" "t\x82" "m");
	/* を -> ＷＯ */
	check1("romaji wo", 22, "\x82\xf0", "\x82" "v\x82" "n");
	/* ふぁ -> ＦＡ */
	check1("romaji fa (small vowel)", 22, "\x82\xd3\x82\x9f", "\x82" "e\x82`");
	/* しぇ -> ＳＨＥ */
	check1("romaji she (small vowel)", 22, "\x82\xb5\x82\xa5", "\x82" "r\x82" "g\x82" "d");
	/* じぇ -> ＪＥ */
	check1("romaji je (small vowel)", 22, "\x82\xb6\x82\xa5", "\x82" "i\x82" "d");
	/* チェ -> ＣＨＥ */
	check1("romaji che (small vowel)", 22, "\x83`\x83" "F", "\x82" "b\x82" "g\x82" "d");
	/* ツァ -> ＴＳＡ */
	check1("romaji tsa (small vowel)", 22, "\x83" "c\x83@", "\x82" "s\x82" "r\x82`");
	/* ヴァ -> ＶＡ */
	check1("romaji va (vu + small a)", 22, "\x83\x94\x83@", "\x82" "u\x82`");
	/* アイウエオ -> ＡＩＵＥＯ */
	check1("romaji katakana input", 22, "\x83" "A\x83" "C\x83" "E\x83" "G\x83" "I", "\x82`\x82" "h\x82" "t\x82" "d\x82" "n");
	/* ｶﾝｼﾞ -> ＫＡＮＪＩ */
	check1("romaji halfwidth input", 22, "\xb6\xdd\xbc\xde", "\x82" "j\x82`\x82" "m\x82" "i\x82" "h");
	/* カタカナ -> かたかな */
	check1("katakana -> hiragana", 14, "\x83" "J\x83^\x83" "J\x83" "i", "\x82\xa9\x82\xbd\x82\xa9\x82\xc8");
	/* ひらがな -> ヒラガナ */
	check1("hiragana -> katakana", 15, "\x82\xd0\x82\xe7\x82\xaa\x82\xc8", "\x83" "q\x83\x89\x83" "K\x83" "i");
	/* かたかな -> ｶﾀｶﾅ */
	check1("hiragana -> halfkana", 16, "\x82\xa9\x82\xbd\x82\xa9\x82\xc8", "\xb6\xc0\xb6\xc5");
	/* がっこう -> ｶﾞｯｺｳ */
	check1("voiced -> halfkana (dakuten split)", 16, "\x82\xaa\x82\xc1\x82\xb1\x82\xa4", "\xb6\xde\xaf\xba\xb3");
	/* パーティー -> ﾊﾟｰﾃｨｰ */
	check1("paatii -> halfkana (handakuten split)", 16, "\x83" "p\x81[\x83" "e\x83" "B\x81[", "\xca\xdf\xb0\xc3\xa8\xb0");
	/* ラーメン -> ﾗｰﾒﾝ */
	check1("choonpu -> halfkana", 16, "\x83\x89\x81[\x83\x81\x83\x93", "\xd7\xb0\xd2\xdd");
	/* ヴ -> ｳﾞ */
	check1("vu -> halfkana", 16, "\x83\x94", "\xb3\xde");
	/* ｶﾀｶﾅ -> かたかな */
	check1("halfkana -> hiragana", 14, "\xb6\xc0\xb6\xc5", "\x82\xa9\x82\xbd\x82\xa9\x82\xc8");
	/* ｶﾞｯｺｳ -> がっこう */
	check1("halfkana dakuten -> hiragana", 14, "\xb6\xde\xaf\xba\xb3", "\x82\xaa\x82\xc1\x82\xb1\x82\xa4");
	/* ｶﾞｯｺｳ -> ガッコウ */
	check1("halfkana dakuten -> katakana", 15, "\xb6\xde\xaf\xba\xb3", "\x83" "K\x83" "b\x83" "R\x83" "E");
	/* ﾊﾟﾃｨ -> パティ */
	check1("halfkana handakuten -> katakana", 15, "\xca\xdf\xc3\xa8", "\x83" "p\x83" "e\x83" "B");
	/* ｳﾞ -> ヴ */
	check1("halfkana vu -> katakana", 15, "\xb3\xde", "\x83\x94");
	/* 漢字あ -> 漢字ア */
	check1("kanji passes through (katakana)", 15, "\x8a\xbf\x8e\x9a\x82\xa0", "\x8a\xbf\x8e\x9a\x83" "A");
	/* abcあ -> abcア */
	check1("ascii passes through (katakana)", 15, "abc\x82\xa0", "abc\x83" "A");
	/* ＡＢＣ１２３ -> ABC123 */
	check1("fullwidth alnum -> halfwidth", 16, "\x82`\x82" "a\x82" "b\x82" "P\x82" "Q\x82" "R", "ABC123");
	/* ヵヶ -> ヵヶ */
	check1("small ka/ke stay katakana in hiragana mode", 14, "\x83\x95\x83\x96", "\x83\x95\x83\x96");
	/* ヴ -> ヴ (gas41: no hiragana form, stays katakana) */
	check1("vu stays katakana in hiragana mode", 14, "\x83\x94", "\x83\x94");
	/* ヴァイオレット -> ヴぁいおれっと */
	check1("violet katakana -> hiragana keeps vu", 14, "\x83\x94\x83\x40\x83\x43\x83\x49\x83\x8c\x83\x62\x83\x67", "\x83\x94\x82\x9f\x82\xa2\x82\xa8\x82\xea\x82\xc1\x82\xc6");
	/* ｳﾞ -> ヴ */
	check1("halfkana vu -> hiragana mode keeps vu", 14, "\xb3\xde", "\x83\x94");
	/* ﾗｰﾒﾝ -> らーめん */
	check1("halfkana choonpu -> hiragana", 14, "\xd7\xb0\xd2\xdd", "\x82\xe7\x81[\x82\xdf\x82\xf1");
	/* ﾗｰﾒﾝ -> ＲＡＡＭＥＮ */
	check1("romaji halfwidth choonpu input", 22, "\xd7\xb0\xd2\xdd", "\x82" "q\x82`\x82`\x82" "l\x82" "d\x82" "m");
	/* ｳﾞ -> ＶＵ */
	check1("romaji halfwidth vu input", 22, "\xb3\xde", "\x82" "u\x82" "t");

	/* かんじ : 22:ＫＡＮＪＩ -> 16:KANJI */
	SEQ("romaji then halfwidth (sequential)", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {16, "KANJI"});
	/* かんい : 22:ＫＡＮ’Ｉ -> 16:KAN'I */
	SEQ("romaji then halfwidth, apostrophe", "\x82\xa9\x82\xf1\x82\xa2", {22, "\x82" "j\x82`\x82" "m\x81" "f\x82" "h"}, {16, "KAN'I"});
	/* かんじ : 22:ＫＡＮＪＩ -> 22:かんじ */
	SEQ("romaji undo 22->22", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {22, "\x82\xa9\x82\xf1\x82\xb6"});
	/* カンジ : 22:ＫＡＮＪＩ -> 14:かんじ */
	SEQ("romaji undo 22->14 (hiragana)", "\x83" "J\x83\x93\x83" "W", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {14, "\x82\xa9\x82\xf1\x82\xb6"});
	/* かんじ : 22:ＫＡＮＪＩ -> 15:カンジ */
	SEQ("romaji undo 22->15 (katakana)", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {15, "\x83" "J\x83\x93\x83" "W"});
	/* かんじ : 22:ＫＡＮＪＩ -> 16:KANJI -> 14:かんじ */
	SEQ("romaji undo 22->16->14", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {16, "KANJI"}, {14, "\x82\xa9\x82\xf1\x82\xb6"});
	/* かんじ : 22:ＫＡＮＪＩ -> 16:KANJI -> 15:カンジ */
	SEQ("romaji undo 22->16->15", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {16, "KANJI"}, {15, "\x83" "J\x83\x93\x83" "W"});
	/* かんじ : 22:ＫＡＮＪＩ -> 16:KANJI -> 22:かんじ */
	SEQ("romaji undo 22->16->22", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {16, "KANJI"}, {22, "\x82\xa9\x82\xf1\x82\xb6"});
	/* かんじ : 22:ＫＡＮＪＩ -> 22:かんじ -> 22:ＫＡＮＪＩ -> 22:かんじ */
	SEQ("romaji re-romanize after undo", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {22, "\x82\xa9\x82\xf1\x82\xb6"}, {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {22, "\x82\xa9\x82\xf1\x82\xb6"});
	/* かんじ : 22:ＫＡＮＪＩ -> edit:ＫＡＮＪＩあ -> 14:ＫＡＮＪＩあ -> 22:ＫＡＮＪＩＡ */
	SEQ("edit after romaji: undo does not apply", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {0, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h\x82\xa0"}, {14, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h\x82\xa0"}, {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h\x82`"});
	/* かんじ : 22:ＫＡＮＪＩ -> edit:ＫＡＮＪ -> 14:ＫＡＮＪ */
	SEQ("backspace after romaji: undo does not apply", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {0, "\x82" "j\x82`\x82" "m\x82" "i"}, {14, "\x82" "j\x82`\x82" "m\x82" "i"});
	/* かんじ : 22:ＫＡＮＪＩ -> 16:KANJI -> edit:KANJIx -> 14:KANJIx */
	SEQ("edit after romaji+halfwidth: undo does not apply", "\x82\xa9\x82\xf1\x82\xb6", {22, "\x82" "j\x82`\x82" "m\x82" "i\x82" "h"}, {16, "KANJI"}, {0, "KANJIx"}, {14, "KANJIx"});
	/* ガッコウ : 16:ｶﾞｯｺｳ -> 14:がっこう -> 15:ガッコウ -> 16:ｶﾞｯｺｳ -> 15:ガッコウ */
	SEQ("halfkana round trip", "\x83" "K\x83" "b\x83" "R\x83" "E", {16, "\xb6\xde\xaf\xba\xb3"}, {14, "\x82\xaa\x82\xc1\x82\xb1\x82\xa4"}, {15, "\x83" "K\x83" "b\x83" "R\x83" "E"}, {16, "\xb6\xde\xaf\xba\xb3"}, {15, "\x83" "K\x83" "b\x83" "R\x83" "E"});
	/* パーティー : 16:ﾊﾟｰﾃｨｰ -> 15:パーティー */
	check1("paatii halfkana -> katakana (choonpu)", 15, "\xca\xdf\xb0\xc3\xa8\xb0", "\x83" "p\x81[\x83" "e\x83" "B\x81[");
	/* かたかな : 15:カタカナ -> 14:かたかな */
	SEQ("katakana/hiragana sequential", "\x82\xa9\x82\xbd\x82\xa9\x82\xc8", {15, "\x83" "J\x83^\x83" "J\x83" "i"}, {14, "\x82\xa9\x82\xbd\x82\xa9\x82\xc8"});

	/* the input-state actions must not touch libanthy */
	n_cases++;
	n_asserts++;
	if (stub_calls != 0) {
		n_fail++;
		fprintf(stderr, "FAIL libanthy/bridge stubs called "
			"%d time(s)\n", stub_calls);
	}

	printf("test_forced: %d cases, %d assertions, %d failure(s) "
	       "-> %s\n",
	       n_cases, n_asserts, n_fail,
	       n_fail ? "FAIL" : "PASS");
	return n_fail ? 1 : 0;
}
