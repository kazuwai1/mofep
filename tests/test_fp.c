/* test_fp.c - host tests for the common FP layer (mofep_fp.c).
 * A tiny fake engine provides two segments so the FP state
 * machine, candidate blocks and string conversion can be
 * tested without libanthy/libRK. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../mofep.h"
#include "../mofep_fp.h"

extern long knj_fixed;
static int failures;
#define CHECK(cond) do { \
	if (!(cond)) { \
		printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

/* ---- fake engine: reading かんじをかんじる -> 2 segments ---- */
static int fake_nseg;
static int fake_base;
static int fake_many;	/* 15 candidates, one segment */
static const char *fake_many_cand[15] = {
	"LONG00", "C01x", "C02x", "C03x", "C04x", "C05x",
	"C06x", "C07x", "C08x", "C09x", "C10x", "C11x",
	"C12x", "C13x", "C14x"
};
#define FAKE_MANY_READING "\x82\xab\x82\xe5\x82\xa4\x82\xcd"
static const char *fake_cand[2][8] = {
	{"\x8a\xbf\x8e\x9a\x82\xf0", "\x8a\xc4\x8e\x96\x82\xf0",
	 "\x82\xa9\x82\xf1\x82\xb6\x82\xf0", 0},
	{"\x8a\xb4\x82\xb6\x82\xe9", "\x82\xa9\x82\xf1\x82\xb6\x82\xe9", 0}
};
static const char *fake_reading[2] = {
	"\x82\xa9\x82\xf1\x82\xb6\x82\xf0",
	"\x82\xa9\x82\xf1\x82\xb6\x82\xe9"
};
static int fake_committed_all;

int fp_engine_set_string(const char *r)
{
	if (!r || !r[0])
		return -1;
	fake_many = strcmp(r, FAKE_MANY_READING) == 0;
	fake_base = (strlen(r) == 8 && r[6] == (char)0x82 && r[7] == (char)0xe9) ? 1 : 0;
	fake_nseg = fake_many ? 1 : (strlen(r) > 8 ? 2 : 1);
	return 0;
}
int fp_engine_nr_segment(void) { return fake_nseg; }
int fp_engine_nr_candidate(int seg)
{
	int n = 0;
	if (seg < 0 || seg >= fake_nseg)
		return 0;
	if (fake_many)
		return 15;
	while (fake_cand[seg + fake_base][n])
		n++;
	return n;
}
int fp_engine_seg_len(int seg)
{
	return (seg >= 0 && seg < fake_nseg) ? 4 : 0;
}
int fp_engine_get_segment(int seg, int cand, char *buf, int bufsize)
{
	const char *src;
	if (seg < 0 || seg >= fake_nseg || bufsize <= 0)
		return -1;
	if (fake_many && cand >= 0 && cand < 15)
		src = fake_many_cand[cand];
	else if (fake_many &&
		 (cand == FP_CAND_UNCONVERTED || cand == FP_CAND_HIRAGANA))
		src = FAKE_MANY_READING;
	else if (cand == FP_CAND_UNCONVERTED || cand == FP_CAND_HIRAGANA)
		src = fake_reading[seg + fake_base];
	else if (cand == FP_CAND_KATAKANA)
		src = "\x83\x4a\x83\x93\x83\x57\x83\x92";
	else if (cand == FP_CAND_HALFKANA)
		src = "\xb6\xdd\xbc\xde\xa6";
	else if (cand >= 0 && cand < fp_engine_nr_candidate(seg))
		src = fake_cand[seg + fake_base][cand];
	else
		return -1;
	strncpy(buf, src, bufsize - 1);
	buf[bufsize - 1] = '\0';
	return (int)strlen(buf);
}
int fp_engine_resize(int seg, int delta)
{
	(void)seg; (void)delta;
	return 0;	/* limit */
}
void fp_engine_commit_all(const int *cand, int nseg)
{
	(void)cand; (void)nseg;
	fake_committed_all++;
	fake_nseg = 0;
}
void fp_engine_cancel(void) { fake_nseg = 0; }

static long call(long func, long a0, long a1, long a2, long a3, long a4)
{
	long args[5];
	args[0] = a0; args[1] = a1; args[2] = a2;
	args[3] = a3; args[4] = a4;
	return c_fp_dispatch(func, args);
}
#define P(s) ((long)(s))

int main(void)
{
	char dst[1200], kouho[256], kouzoku[256], buf[256];
	short nkouho;
	long r;
	int start, end;
	int lens[12] = {6,6,6,6,6,6,6,6,6,6,6,6};

	/* candidate block model: max 9, sum(len+4)<=70 */
	fp_block_range(lens, 12, 0, &start, &end);
	CHECK(start == 0 && end == 7);	/* 7*10=70 */
	fp_block_range(lens, 12, 7, &start, &end);
	CHECK(start == 7 && end == 12);

	/* #17/#18 */
	memset(dst, 0xA5, sizeof dst);
	r = call(17, P("\x83\x4a\x83\x93\x83\x57"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "\x82\xa9\x82\xf1\x82\xb6") == 0);
	r = call(17, P("\x83\x94\x83\x40"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "\x83\x94\x82\x9f") == 0);
	r = call(18, P("\x82\xa9\x8a\xbf"), P(dst), 0, 0, 0);
	CHECK(r == 2 && strcmp(dst, "\x83\x4a") == 0);
	r = call(18, P("\x8a\xbf"), P(dst), 0, 0, 0);
	CHECK(r == 0 && dst[0] == '\0');

	/* #15/#16 */
	r = call(16, P("kanji"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "\x82\xa9\x82\xf1\x82\xb6") == 0);
	r = call(16, P("kanni"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "\x82\xa9\x82\xf1\x82\xa2") == 0);
	memset(dst, 0xA5, sizeof dst);
	r = call(16, P("kanj"), P(dst), 0, 0, 0);
	CHECK(r == 3);
	CHECK(memcmp(dst, "\x82\xa9\x82\xf1", 4) == 0);
	CHECK((unsigned char)dst[4] == 0xA5);	/* unterminated */
	memset(dst, 0xA5, sizeof dst);
	r = call(16, P("ky"), P(dst), 0, 0, 0);
	CHECK(r == 0 && (unsigned char)dst[0] == 0xA5);
	r = call(15, P("ka@ji"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "\x83\x4a\x81\x97\x83\x57") == 0);
	r = call(13, P("!?"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "\x81\x49\x81\x48") == 0);
	r = call(14, P("\x81\x49\x81\x48"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "!?") == 0);
	r = call(13, P("A\x01" "B"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "\x82\x60\x81\xa1\x82\x61") == 0);

	/* #13/#14 */
	r = call(13, P("AB1"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strlen(dst) == 6);
	r = call(14, P("\x82\x60\x82\x61\x82\x50"), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "AB1") == 0);
	/* same buffer must not break */
	strcpy(dst, "kanji");
	r = call(16, P(dst), P(dst), 0, 0, 0);
	CHECK(r == 0 && strcmp(dst, "\x82\xa9\x82\xf1\x82\xb6") == 0);

	/* #41/#42/#51 */
	r = call(41, P(buf), P(kouho), 0, 0, 0);
	CHECK(r == 0 && strcmp(buf, kouho) == 0 && buf[0]);
	CHECK(call(42, 0, 0, 0, 0, 0) == 0);
	CHECK(call(51, 0, 0, 0, 0, 0) == 300);
	CHECK(call(53, 0, 0, 0, 0, 0) == -1);

	/* engine guard: fixed=1 denies, fixed=0 allows */
	knj_fixed = 1;
	CHECK(call(28, 0, 0, 0, 0, 0) == -1);
	knj_fixed = 0;
	CHECK(call(19, P("\x82\xa9\x82\xf1\x82\xb6\x82\xf0"
			 "\x82\xa9\x82\xf1\x82\xb6\x82\xe9"),
		   P(kouho), P(kouzoku), 0, 0) == -1);
	CHECK(call(28, 0, 0, 0, 0, 0) == 0);
	CHECK(call(28, 0, 0, 0, 0, 0) == 0);	/* double open */

	r = call(19, P("\x82\xa9\x82\xf1\x82\xb6\x82\xf0"
		       "\x82\xa9\x82\xf1\x82\xb6\x82\xe9"),
		 P(kouho), P(kouzoku), 0, 0);
	CHECK(r == 3 && kouho[0] && kouzoku[0]);
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(call(20, P(kouho), P(kouzoku), 0, 0, 0) == 1);
	CHECK(call(20, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK(call(36, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(call(36, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK(call(35, P(kouho), P(kouzoku), 0, 0, 0) == 3);
	CHECK(call(34, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	/* forced katakana inserts at head */
	CHECK(call(37, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	/* #25 invalid NO leaves buffers untouched */
	memset(buf, 0xA5, sizeof buf);
	nkouho = 0x1234;
	r = call(25, 99, P(buf), P(kouho), P(kouzoku), P(&nkouho));
	CHECK(r == 0 && (unsigned char)buf[0] == 0xA5 &&
	      nkouho == 0x1234);
	/* #25 decides the forced candidate, advances the
	 * focus, keeps all segments, and does not commit */
	r = call(25, 1, P(buf), P(kouho), P(kouzoku), P(&nkouho));
	CHECK(r == 8 && nkouho == 2);
	CHECK(strcmp(buf, "\x83\x4a\x83\x93\x83\x57\x83\x92") == 0);
	CHECK(strcmp(kouho, fake_cand[1][0]) == 0 && kouzoku[0] == '\0');
	CHECK(fake_committed_all == 0);
	/* back to the decided segment: forced candidate
	 * first, then the original order */
	CHECK(call(35, P(kouho), P(kouzoku), 0, 0, 0) == 4);
	CHECK(strcmp(kouho, "\x83\x4a\x83\x93\x83\x57\x83\x92") == 0);
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(strcmp(kouho, fake_cand[0][0]) == 0);
	CHECK(call(36, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	/* #24 returns the full text and commits once */
	CHECK(call(24, P(buf), 0, 0, 0, 0) == 0);
	{
		char expect[256];
		strcpy(expect, fake_cand[0][0]);
		strcat(expect, fake_cand[1][0]);
		CHECK(strcmp(buf, expect) == 0);
	}
	CHECK(fake_committed_all == 1);

	/* ---- #22 first-block reset + #35/#36 entry rebuild ---- */
	r = call(19, P("\x82\xa9\x82\xf1\x82\xb6\x82\xf0"
		       "\x82\xa9\x82\xf1\x82\xb6\x82\xe9"),
		 P(kouho), P(kouzoku), 0, 0);
	CHECK(r == 3 && strcmp(kouho, fake_cand[0][0]) == 0);
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 3);
	CHECK(strcmp(kouho, fake_cand[0][2]) == 0);
	/* #22 in the first block resets to the head */
	CHECK(call(22, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK(strcmp(kouho, fake_cand[0][0]) == 0);
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(strcmp(kouho, fake_cand[0][1]) == 0);
	/* round trip: selected candidate first on re-entry */
	CHECK(call(36, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(call(35, P(kouho), P(kouzoku), 0, 0, 0) == 3);
	CHECK(strcmp(kouho, fake_cand[0][1]) == 0);
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(strcmp(kouho, fake_cand[0][0]) == 0);
	CHECK(call(20, P(kouho), P(kouzoku), 0, 0, 0) == 1);
	CHECK(strcmp(kouho, fake_cand[0][1]) == 0);
	CHECK(call(20, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK(strcmp(kouho, fake_cand[0][1]) == 0);
	CHECK(call(24, P(buf), 0, 0, 0, 0) == 0);
	{
		char expect[256];
		strcpy(expect, fake_cand[0][1]);
		strcat(expect, fake_cand[1][0]);
		CHECK(strcmp(buf, expect) == 0);
	}

	/* ---- #25 decide + advance, change after decide,
	 * extra #25 past the end ---- */
	{
		int committed_before = fake_committed_all;
		r = call(19, P("\x82\xa9\x82\xf1\x82\xb6\x82\xf0"
			       "\x82\xa9\x82\xf1\x82\xb6\x82\xe9"),
			 P(kouho), P(kouzoku), 0, 0);
		CHECK(r == 3);
		/* invalid NO: 0, buffers and NK untouched */
		memset(buf, 0xA5, sizeof buf);
		memset(kouho, 0xA5, sizeof kouho);
		nkouho = 0x1234;
		CHECK(call(25, 0, P(buf), P(kouho), P(kouzoku),
			   P(&nkouho)) == 0);
		CHECK((unsigned char)buf[0] == 0xA5 &&
		      (unsigned char)kouho[0] == 0xA5 &&
		      nkouho == 0x1234);
		CHECK(call(25, 4, P(buf), P(kouho), P(kouzoku),
			   P(&nkouho)) == 0);
		CHECK((unsigned char)buf[0] == 0xA5 && nkouho == 0x1234);
		/* decide candidate 2 of segment 1 */
		r = call(25, 2, P(buf), P(kouho), P(kouzoku),
			 P(&nkouho));
		CHECK(r == 8 && nkouho == 2);
		CHECK(strcmp(buf, fake_cand[0][1]) == 0);
		CHECK(strcmp(kouho, fake_cand[1][0]) == 0 &&
		      kouzoku[0] == '\0');
		CHECK(fake_committed_all == committed_before);
		/* focus is segment 2: #20/#21 work there */
		CHECK(call(20, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK(strcmp(kouho, fake_cand[1][0]) == 0);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
		CHECK(strcmp(kouho, fake_cand[1][1]) == 0);
		/* #33 limit after #25: 0, untouched, state kept */
		memset(kouho, 0xA5, sizeof kouho);
		CHECK(call(33, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK((unsigned char)kouho[0] == 0xA5);
		/* back and change the decided candidate */
		CHECK(call(35, P(kouho), P(kouzoku), 0, 0, 0) == 3);
		CHECK(strcmp(kouho, fake_cand[0][1]) == 0);
		CHECK(strcmp(kouzoku, fake_cand[1][1]) == 0);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
		CHECK(strcmp(kouho, fake_cand[0][0]) == 0);
		/* forward again: segment 2 selection first */
		CHECK(call(36, P(kouho), P(kouzoku), 0, 0, 0) == 2);
		CHECK(strcmp(kouho, fake_cand[1][1]) == 0);
		/* decide the last segment */
		r = call(25, 1, P(buf), P(kouho), P(kouzoku),
			 P(&nkouho));
		CHECK(r == 8 && nkouho == 0);
		CHECK(strcmp(buf, fake_cand[1][1]) == 0);
		CHECK(kouho[0] == '\0' && kouzoku[0] == '\0');
		CHECK(fake_committed_all == committed_before);
		/* extra #25: 0 with C/K/Z empty, NK=0 */
		strcpy(buf, "x"); strcpy(kouho, "x");
		strcpy(kouzoku, "x"); nkouho = 9;
		CHECK(call(25, 1, P(buf), P(kouho), P(kouzoku),
			   P(&nkouho)) == 0);
		CHECK(buf[0] == '\0' && kouho[0] == '\0' &&
		      kouzoku[0] == '\0' && nkouho == 0);
		/* candidate calls past the end: 0, unwritten */
		memset(kouho, 0xA5, sizeof kouho);
		CHECK(call(20, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK(call(22, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK(call(23, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK(call(36, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK(call(33, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK((unsigned char)kouho[0] == 0xA5);
		CHECK(call(37, P(kouho), P(kouzoku), 0, 0, 0) == -1);
		CHECK((unsigned char)kouho[0] == 0xA5);
		/* #35 re-enters the last segment */
		CHECK(call(35, P(kouho), P(kouzoku), 0, 0, 0) == 2);
		CHECK(strcmp(kouho, fake_cand[1][1]) == 0);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
		CHECK(strcmp(kouho, fake_cand[1][0]) == 0);
		CHECK(call(20, P(kouho), P(kouzoku), 0, 0, 0) == 1);
		CHECK(strcmp(kouho, fake_cand[1][1]) == 0);
		/* #24: full text with the changed candidate,
		 * exactly one commit */
		CHECK(call(24, P(buf), 0, 0, 0, 0) == 0);
		{
			char expect[256];
			strcpy(expect, fake_cand[0][0]);
			strcat(expect, fake_cand[1][1]);
			CHECK(strcmp(buf, expect) == 0);
		}
		CHECK(fake_committed_all == committed_before + 1);
	}

	/* ---- many candidates: blocks, #22/#23, #25 in
	 * the second block (lens 6,4,...: blocks 8+7) ---- */
	{
		int committed_before = fake_committed_all;
		int i;
		r = call(19, P(FAKE_MANY_READING),
			 P(kouho), P(kouzoku), 0, 0);
		CHECK(r == 15 && strcmp(kouho, "LONG00") == 0);
		CHECK(call(23, P(kouho), P(kouzoku), 0, 0, 0) == 7);
		CHECK(strcmp(kouho, "C08x") == 0);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 3);
		CHECK(strcmp(kouho, "C10x") == 0);
		/* #22 from block 2: previous block head */
		CHECK(call(22, P(kouho), P(kouzoku), 0, 0, 0) == 8);
		CHECK(strcmp(kouho, "LONG00") == 0);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
		CHECK(strcmp(kouho, "C01x") == 0);
		for (i = 0; i < 6; i++)
			r = call(21, P(kouho), P(kouzoku), 0, 0, 0);
		CHECK(r == 8 && strcmp(kouho, "C07x") == 0);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK(strcmp(kouho, "C07x") == 0);
		/* #22 in block 1 after enumeration: reset */
		CHECK(call(22, P(kouho), P(kouzoku), 0, 0, 0) == 0);
		CHECK(strcmp(kouho, "LONG00") == 0);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
		CHECK(strcmp(kouho, "C01x") == 0);
		/* decide NO=2 of block 2 (single segment) */
		CHECK(call(23, P(kouho), P(kouzoku), 0, 0, 0) == 7);
		r = call(25, 2, P(buf), P(kouho), P(kouzoku),
			 P(&nkouho));
		CHECK(r == 8 && nkouho == 0);
		CHECK(strcmp(buf, "C09x") == 0);
		CHECK(kouho[0] == '\0' && kouzoku[0] == '\0');
		CHECK(fake_committed_all == committed_before);
		/* back: decided first, then original order */
		CHECK(call(35, P(kouho), P(kouzoku), 0, 0, 0) == 15);
		CHECK(strcmp(kouho, "C09x") == 0);
		CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
		CHECK(strcmp(kouho, "LONG00") == 0);
		CHECK(call(24, P(buf), 0, 0, 0, 0) == 0);
		CHECK(strcmp(buf, "LONG00") == 0);
		CHECK(fake_committed_all == committed_before + 1);
	}

	/* ---- #38 reading candidate + entry rebuild ---- */
	r = call(19, P("\x82\xa9\x82\xf1\x82\xb6\x82\xf0"
		       "\x82\xa9\x82\xf1\x82\xb6\x82\xe9"),
		 P(kouho), P(kouzoku), 0, 0);
	CHECK(r == 3);
	CHECK(call(38, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK(strcmp(kouho, fake_reading[0]) == 0);
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(strcmp(kouho, fake_cand[0][0]) == 0);
	CHECK(call(36, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(call(35, P(kouho), P(kouzoku), 0, 0, 0) == 3);
	CHECK(strcmp(kouho, fake_cand[0][0]) == 0);
	/* base order is [reading, cand0, cand1]; without
	 * the selected cand0 the next is the reading */
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 2);
	CHECK(strcmp(kouho, fake_reading[0]) == 0);
	CHECK(call(24, P(buf), 0, 0, 0, 0) == 0);
	{
		char expect[256];
		strcpy(expect, fake_reading[0]);
		strcat(expect, fake_cand[1][0]);
		CHECK(strcmp(buf, expect) == 0);
	}

	/* ---- #26 accumulation kept across #25 ---- */
	CHECK(call(26, 0, P(buf), 1, 0, 0) == 0);
	CHECK(call(26, P("\x82\xa9\x82\xf1\x82\xb6\x82\xf0"
			 "\x82\xa9\x82\xf1\x82\xb6\x82\xe9"),
		   P(buf), 1, 0, 0) == 0);
	r = call(19, 0, P(kouho), P(kouzoku), 0, 0);
	CHECK(r == 3 && strcmp(kouho, fake_cand[0][0]) == 0);
	r = call(25, 1, P(buf), P(kouho), P(kouzoku), P(&nkouho));
	CHECK(r == 8 && nkouho == 2);
	/* reconvert from the accumulation */
	r = call(19, 0, P(kouho), P(kouzoku), 0, 0);
	CHECK(r == 3 && strcmp(kouho, fake_cand[0][0]) == 0);
	CHECK(call(24, P(buf), 0, 0, 0, 0) == 0);
	/* #24 cleared the accumulation */
	r = call(19, 0, P(kouho), P(kouzoku), 0, 0);
	CHECK(r == 0 && kouho[0] == '\0' && kouzoku[0] == '\0');

	/* ---- no conversion: #20-#23 return 0 unwritten,
	 * and the session is not poisoned ---- */
	memset(kouho, 0xA5, sizeof kouho);
	memset(kouzoku, 0xA5, sizeof kouzoku);
	CHECK(call(20, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK(call(21, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK(call(22, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK(call(23, P(kouho), P(kouzoku), 0, 0, 0) == 0);
	CHECK((unsigned char)kouho[0] == 0xA5 &&
	      (unsigned char)kouzoku[0] == 0xA5);
	r = call(19, P("\x82\xa9\x82\xf1\x82\xb6\x82\xf0"
		       "\x82\xa9\x82\xf1\x82\xb6\x82\xe9"),
		 P(kouho), P(kouzoku), 0, 0);
	CHECK(r == 3 && kouho[0]);
	CHECK(call(24, P(buf), 0, 0, 0, 0) == 0);

	/* ---- #54/#55/#56, #60/#61 stay unsupported ---- */
	CHECK(call(55, 0, 0, 0, 0, 0) == 0);
	CHECK(call(54, 0, 0, 0, 0, 0) == 0);
	CHECK(call(54, 1, 0, 0, 0, 0) == 2);
	CHECK(call(54, 2, 0, 0, 0, 0) == 2);
	CHECK(call(54, -1, 0, 0, 0, 0) == 2);
	CHECK(call(55, 0, 0, 0, 0, 0) == 0);
	CHECK(call(56, 0, 0, 0, 0, 0) == 0);
	CHECK(call(56, 1, 0, 0, 0, 0) == 2);
	CHECK(call(56, 2, 0, 0, 0, 0) == 2);
	CHECK(call(60, 0, 0, 0, 0, 0) == -1);
	CHECK(call(61, 0, 0, 0, 0, 0) == -1);

	/* ---- #62/#63 MEAN strings ---- */
	{
		static const unsigned char expect0[] = {
			0x00, 'A', 0x00, 'B', 0x00, 'C',
			0x07, 0x8a, 0x08, 0xbf, 0x07, 0x8e, 0x08, 0x9a,
			0x00, 0xb1, 0x00, 0xb2,
			0x00, 'x', 0x00, 'y', 0x00, 'z', 0x00, 0x00
		};
		static const unsigned char expect1[] = {
			0x70, 'A', 0x70, 'B', 0x70, 'C',
			0x77, 0x8a, 0x78, 0xbf, 0x77, 0x8e, 0x78, 0x9a,
			0x70, 0xb1, 0x70, 0xb2,
			0x70, 'x', 0x70, 'y', 0x70, 'z', 0x00, 0x00
		};
		const char *src = "ABC\x8a\xbf\x8e\x9a\xb1\xb2xyz";
		memset(dst, 0xA5, sizeof dst);
		r = call(62, P(src), P(dst), 0, 0, 0);
		CHECK(r == 12 && memcmp(dst, expect0,
					sizeof expect0) == 0);
		CHECK((unsigned char)dst[sizeof expect0] == 0xA5);
		r = call(62, P(src), P(dst), 1, 0, 0);
		CHECK(r == 12 && memcmp(dst, expect1,
					sizeof expect1) == 0);
		r = call(62, P(src), P(dst), 2, 0, 0);
		CHECK(r == 12 && memcmp(dst, expect1,
					sizeof expect1) == 0);
		r = call(62, P(src), P(dst), -1, 0, 0);
		CHECK(r == 12 && memcmp(dst, expect1,
					sizeof expect1) == 0);
		/* empty, NULL guards */
		memset(dst, 0xA5, sizeof dst);
		r = call(62, P(""), P(dst), 0, 0, 0);
		CHECK(r == 0 && dst[0] == 0 && dst[1] == 0 &&
		      (unsigned char)dst[2] == 0xA5);
		CHECK(call(62, 0, P(dst), 0, 0, 0) == -1);
		CHECK(call(62, P(src), 0, 0, 0, 0) == -1);
		/* same buffer */
		strcpy(dst, "AB\x8a\xbf");
		r = call(62, P(dst), P(dst), 0, 0, 0);
		CHECK(r == 4);
		CHECK(memcmp(dst, "\x00" "A\x00" "B\x07\x8a\x08\xbf"
			     "\x00\x00", 10) == 0);
		/* #63: set/clear the 0x70 base per pair */
		memset(dst, 0xA5, sizeof dst);
		r = call(62, P(src), P(dst), 0, 0, 0);
		CHECK(r == 12);
		CHECK(call(63, P(dst), 1, 1, 0, 0) == 0);
		CHECK((unsigned char)dst[0] == 0x70 &&
		      (unsigned char)dst[2] == 0x00);
		CHECK(call(63, P(dst), 2, 1, 0, 0) == 0);
		CHECK((unsigned char)dst[2] == 0x70 &&
		      (unsigned char)dst[4] == 0x00);
		CHECK(call(63, P(dst), 0, 1, 0, 0) == 0);
		CHECK((unsigned char)dst[4] == 0x00);
		CHECK(call(63, P(dst), 5, 1, 0, 0) == 0);
		CHECK(memcmp(dst, expect1, 10) == 0);
		/* overlong LEN stops at the terminator */
		CHECK(call(63, P(dst), 100, 1, 0, 0) == 0);
		CHECK(memcmp(dst, expect1, sizeof expect1) == 0);
		CHECK((unsigned char)dst[sizeof expect1] == 0xA5);
		/* KIND=0 clears the base, keeps +7/+8 */
		CHECK(call(63, P(dst), 12, 0, 0, 0) == 0);
		CHECK(memcmp(dst, expect0, sizeof expect0) == 0);
		CHECK(call(63, P(dst), 3, 2, 0, 0) == 0);
		CHECK((unsigned char)dst[0] == 0x70 &&
		      (unsigned char)dst[4] == 0x70 &&
		      (unsigned char)dst[6] == 0x07);
		CHECK(call(63, 0, 3, 1, 0, 0) == -1);
		CHECK(call(63, P(dst), -5, 1, 0, 0) == 0);
		CHECK((unsigned char)dst[6] == 0x07);
	}

	/* #26/#27 accumulation */
	CHECK(call(26, 0, P(buf), 1, 0, 0) == 0);
	CHECK(call(26, P("\x82\xa9\x82\xf1"), P(buf), 1, 0, 0) == 0);
	CHECK(strcmp(buf, "\x82\xa9\x82\xf1") == 0);
	CHECK(call(27, 3, P(buf), 1, 0, 0) == -1);
	CHECK(call(27, 2, P(buf), 1, 0, 0) == 0);
	CHECK(strcmp(buf, "\x82\xa9") == 0);
	CHECK(call(29, 0, 0, 0, 0, 0) == 0);
	CHECK(call(29, 0, 0, 0, 0, 0) == 0);	/* double close */

	if (failures) {
		printf("test_fp: %d failures\n", failures);
		return 1;
	}
	printf("test_fp: PASS\n");
	return 0;
}
