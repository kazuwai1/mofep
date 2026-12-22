/*
 * test_anthy_dump.c -- libanthy conversion dump regression test (host only).
 *
 * Converts a fixed set of 10 sentences with libanthy (EUC-JP build) via the
 * SJIS bridge and dumps every segment and every candidate
 * (anthy_segment_stat.nr_candidate entries; the negative special-candidate
 * indices are not included).  All Japanese text is printed as lowercase
 * hex of its Shift_JIS byte sequence, so the output does not depend on the
 * terminal/file encoding and can be diffed against
 * expected_anthy_dump.txt.
 *
 * Input sentences are Shift_JIS byte strings written as hex escapes
 * (the Japanese in the comments is for reference only):
 *   0: かんじ
 *   1: きょうはいいてんきですね
 *   2: わたしはがくせいです
 *   3: とうきょうにいきます
 *   4: あしたあめがふるでしょう
 *   5: にほんごのへんかん
 *   6: でんしゃのじかんをしらべる
 *   7: かれはほんをよんでいます
 *   8: さくらのきせつ
 *   9: コンピュータのプログラム
 *
 * Reproducibility: no segment is ever committed, so no learning is
 * recorded.  In addition, an empty temporary directory is created and
 * forced as libanthy's HOME (and CONFFILE/ANTHYDIR/ZIPDICT are pointed
 * inside it, where they do not exist) via anthy_conf_override() before
 * anthy_init(), so a personal dictionary / learning record under the
 * real home directory cannot affect the result.  Note that setting the
 * HOME environment variable alone would NOT be enough: this libanthy
 * build takes HOME from getpwuid() (src-diclib/conf.c), not getenv().
 * The temporary directory is removed on exit.
 *
 * Usage: test_anthy_dump <dictionary-file>
 *   e.g. ./build/test_anthy_dump ../../anthy-x68k/anthy-1.5m.dic
 * Exit status is non-zero if the dictionary argument is missing, if
 * anthy_init() fails, or if any conversion/bridge call fails.
 * The dump goes to stdout; libanthy diagnostics go to stderr.
 *
 * Build (self-contained; run from this tests/ directory, does not reuse
 * the prebuilt host-obj in anthy-x68k/):
 *
 *   ANTHY=../../anthy-x68k
 *   SRC=$ANTHY/anthy-src
 *   mkdir -p build/host-obj
 *   for f in $(find $SRC/src-main $SRC/src-splitter $SRC/src-worddic \
 *                   $SRC/src-ordering $SRC/src-diclib \
 *                   -maxdepth 1 -name '*.c' | sort); do
 *     gcc -O2 -I$SRC -DHAVE_CONFIG_H -c "$f" \
 *         -o "build/host-obj/$(basename ${f%.c}).o" || exit 1
 *   done
 *   ar rcs build/libanthy_host.a \
 *       $(find build/host-obj -maxdepth 1 -name '*.o' | sort)
 *   gcc -O2 -I$SRC -I$ANTHY test_anthy_dump.c $ANTHY/anthy_bridge.c \
 *       -o build/test_anthy_dump build/libanthy_host.a -lm
 *
 * Run / check:
 *
 *   ./build/test_anthy_dump ../../anthy-x68k/anthy-1.5m.dic > /tmp/out.txt
 *   diff -u expected_anthy_dump.txt /tmp/out.txt
 *
 * To regenerate the expected file after an intentional change, redirect
 * stdout over expected_anthy_dump.txt and review the diff before
 * committing it.
 */
#define _XOPEN_SOURCE 700 /* mkdtemp(), nftw() */
#define _DEFAULT_SOURCE 1

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ftw.h>
#include <unistd.h>

#include <anthy/anthy.h>
#include "anthy_bridge.h"

static const char *const sentences_sjis[] = {
  /* 0: かんじ */
  "\x82\xa9\x82\xf1\x82\xb6",
  /* 1: きょうはいいてんきですね */
  "\x82\xab\x82\xe5\x82\xa4\x82\xcd\x82\xa2\x82\xa2\x82\xc4\x82\xf1"
  "\x82\xab\x82\xc5\x82\xb7\x82\xcb",
  /* 2: わたしはがくせいです */
  "\x82\xed\x82\xbd\x82\xb5\x82\xcd\x82\xaa\x82\xad\x82\xb9\x82\xa2"
  "\x82\xc5\x82\xb7",
  /* 3: とうきょうにいきます */
  "\x82\xc6\x82\xa4\x82\xab\x82\xe5\x82\xa4\x82\xc9\x82\xa2\x82\xab"
  "\x82\xdc\x82\xb7",
  /* 4: あしたあめがふるでしょう */
  "\x82\xa0\x82\xb5\x82\xbd\x82\xa0\x82\xdf\x82\xaa\x82\xd3\x82\xe9"
  "\x82\xc5\x82\xb5\x82\xe5\x82\xa4",
  /* 5: にほんごのへんかん */
  "\x82\xc9\x82\xd9\x82\xf1\x82\xb2\x82\xcc\x82\xd6\x82\xf1\x82\xa9"
  "\x82\xf1",
  /* 6: でんしゃのじかんをしらべる */
  "\x82\xc5\x82\xf1\x82\xb5\x82\xe1\x82\xcc\x82\xb6\x82\xa9\x82\xf1"
  "\x82\xf0\x82\xb5\x82\xe7\x82\xd7\x82\xe9",
  /* 7: かれはほんをよんでいます */
  "\x82\xa9\x82\xea\x82\xcd\x82\xd9\x82\xf1\x82\xf0\x82\xe6\x82\xf1"
  "\x82\xc5\x82\xa2\x82\xdc\x82\xb7",
  /* 8: さくらのきせつ */
  "\x82\xb3\x82\xad\x82\xe7\x82\xcc\x82\xab\x82\xb9\x82\xc2",
  /* 9: コンピュータのプログラム */
  "\x83\x52\x83\x93\x83\x73\x83\x85\x81\x5b\x83\x5e\x82\xcc\x83\x76"
  "\x83\x8d\x83\x4f\x83\x89\x83\x80",
};

#define NR_SENTENCES (sizeof(sentences_sjis) / sizeof(sentences_sjis[0]))

static void
print_hex(const char *sjis)
{
  const unsigned char *p = (const unsigned char *)sjis;
  while (*p) {
    printf("%02x", *p);
    p++;
  }
}

static int
remove_cb(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
  (void)st;
  (void)type;
  (void)ftw;
  return remove(path);
}

static void
remove_tree(const char *path)
{
  if (path && path[0]) {
    nftw(path, remove_cb, 16, FTW_DEPTH | FTW_PHYS);
  }
}

int
main(int argc, char **argv)
{
  char tmp_home[256];
  char path_buf[512];
  const char *tmpdir;
  anthy_context_t ac = NULL;
  int initialized = 0;
  int status = 1;
  size_t i;

  if (argc != 2) {
    fprintf(stderr, "usage: %s <dictionary-file>\n", argv[0]);
    return 2;
  }

  /* Empty temporary HOME so personal dictionary / learning data of the
   * real user cannot leak into the result (see header comment). */
  tmpdir = getenv("TMPDIR");
  if (!tmpdir || !tmpdir[0]) {
    tmpdir = "/tmp";
  }
  if (snprintf(tmp_home, sizeof(tmp_home),
               "%s/test_anthy_dump_home.XXXXXX", tmpdir)
        >= (int)sizeof(tmp_home)
      || !mkdtemp(tmp_home)) {
    fprintf(stderr, "test_anthy_dump: cannot create temporary HOME\n");
    return 1;
  }

  /* CONFFILE first: overriding it triggers conf init, which then reads
   * that (nonexistent) file instead of ./anthy-conf in the cwd. */
  snprintf(path_buf, sizeof(path_buf), "%s/anthy-conf", tmp_home);
  anthy_conf_override("CONFFILE", path_buf);
  anthy_conf_override("HOME", tmp_home);
  snprintf(path_buf, sizeof(path_buf), "%s/anthy-dir/", tmp_home);
  anthy_conf_override("ANTHYDIR", path_buf);
  snprintf(path_buf, sizeof(path_buf), "%s/zipcode.t", tmp_home);
  anthy_conf_override("ZIPDICT", path_buf);
  anthy_conf_override("DIC_FILE", argv[1]);

  if (anthy_init()) {
    fprintf(stderr, "test_anthy_dump: anthy_init failed (DIC_FILE=%s)\n",
            argv[1]);
    goto done;
  }
  initialized = 1;

  ac = anthy_create_context();
  if (!ac) {
    fprintf(stderr, "test_anthy_dump: anthy_create_context failed\n");
    goto done;
  }
  anthy_context_set_encoding(ac, ANTHY_EUC_JP_ENCODING);

  printf("test_anthy_dump v1 sentences=%d\n", (int)NR_SENTENCES);

  for (i = 0; i < NR_SENTENCES; i++) {
    char euc_in[512];
    struct anthy_conv_stat st;
    int seg;

    if (anthy_bridge_sjis_to_euc(sentences_sjis[i], euc_in, sizeof(euc_in))
        < 0) {
      fprintf(stderr, "test_anthy_dump: sjis_to_euc overflow, sentence %d\n",
              (int)i);
      goto done;
    }
    if (anthy_set_string(ac, euc_in) < 0) {
      fprintf(stderr, "test_anthy_dump: anthy_set_string failed, "
                      "sentence %d\n", (int)i);
      goto done;
    }
    if (anthy_get_stat(ac, &st) < 0) {
      fprintf(stderr, "test_anthy_dump: anthy_get_stat failed, "
                      "sentence %d\n", (int)i);
      goto done;
    }

    printf("sentence=%d input_sjis=", (int)i);
    print_hex(sentences_sjis[i]);
    printf(" segments=%d\n", st.nr_segment);

    for (seg = 0; seg < st.nr_segment; seg++) {
      struct anthy_segment_stat ss;
      int cand;

      if (anthy_get_segment_stat(ac, seg, &ss) < 0) {
        fprintf(stderr, "test_anthy_dump: anthy_get_segment_stat failed, "
                        "sentence %d segment %d\n", (int)i, seg);
        goto done;
      }
      printf("segment=%d.%d seg_len=%d candidates=%d\n",
             (int)i, seg, ss.seg_len, ss.nr_candidate);

      for (cand = 0; cand < ss.nr_candidate; cand++) {
        char euc_out[1024];
        char sjis_out[1024];

        if (anthy_get_segment(ac, seg, cand, euc_out, sizeof(euc_out)) < 0) {
          fprintf(stderr, "test_anthy_dump: anthy_get_segment failed, "
                          "sentence %d segment %d candidate %d\n",
                  (int)i, seg, cand);
          goto done;
        }
        if (anthy_bridge_euc_to_sjis(euc_out, sjis_out, sizeof(sjis_out))
            < 0) {
          fprintf(stderr, "test_anthy_dump: euc_to_sjis overflow, "
                          "sentence %d segment %d candidate %d\n",
                  (int)i, seg, cand);
          goto done;
        }
        printf("candidate=%d.%d.%d sjis=", (int)i, seg, cand);
        print_hex(sjis_out);
        printf("\n");
      }
    }
    /* Deliberately no anthy_commit_segment(): nothing is learned. */
  }

  if (fflush(stdout) != 0 || ferror(stdout)) {
    fprintf(stderr, "test_anthy_dump: writing stdout failed\n");
    goto done;
  }
  status = 0;

done:
  if (ac) {
    anthy_release_context(ac);
  }
  if (initialized) {
    anthy_quit();
  }
  remove_tree(tmp_home);
  return status;
}
