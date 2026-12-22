#include "anthy_bridge.h"

typedef unsigned char u8;

static int
put(char *dst, size_t dst_size, size_t *pos, u8 c)
{
  if (*pos + 1 >= dst_size) return -1;
  dst[(*pos)++] = (char)c;
  return 0;
}

int
anthy_bridge_sjis_to_euc(const char *src, char *dst, size_t dst_size)
{
  size_t pos = 0;
  const u8 *s = (const u8 *)src;
  if (dst_size == 0) return -1;
  while (*s) {
    u8 c = *s;
    if (c < 0x80) {                       /* ASCII */
      if (put(dst, dst_size, &pos, c)) goto overflow;
      s++;
    } else if (c >= 0xa1 && c <= 0xdf) {  /* half-width kana */
      if (put(dst, dst_size, &pos, 0x8e)) goto overflow;
      if (put(dst, dst_size, &pos, c)) goto overflow;
      s++;
    } else if ((c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xea)) {
      u8 t = s[1];
      int ku, ten;
      if (!((t >= 0x40 && t <= 0x7e) || (t >= 0x80 && t <= 0xfc))) {
        if (put(dst, dst_size, &pos, '?')) goto overflow;
        s++;
        continue;
      }
      ku = (c <= 0x9f) ? (c - 0x81) * 2 + 1 : (c - 0xe0) * 2 + 63;
      if (t >= 0x9f) { ku += 1; ten = t - 0x9e; }
      else ten = t - (t < 0x7f ? 0x3f : 0x40);
      if (put(dst, dst_size, &pos, (u8)(0xa0 + ku))) goto overflow;
      if (put(dst, dst_size, &pos, (u8)(0xa0 + ten))) goto overflow;
      s += 2;
    } else {
      if (put(dst, dst_size, &pos, '?')) goto overflow;
      s++;
    }
  }
  dst[pos] = '\0';
  return (int)pos;
overflow:
  dst[pos] = '\0';
  return -1;
}

int
anthy_bridge_euc_to_sjis(const char *src, char *dst, size_t dst_size)
{
  size_t pos = 0;
  const u8 *s = (const u8 *)src;
  if (dst_size == 0) return -1;
  while (*s) {
    u8 c = *s;
    if (c < 0x80) {                       /* ASCII */
      if (put(dst, dst_size, &pos, c)) goto overflow;
      s++;
    } else if (c == 0x8e) {               /* half-width kana */
      u8 t = s[1];
      if (t >= 0xa1 && t <= 0xdf) {
        if (put(dst, dst_size, &pos, t)) goto overflow;
        s += 2;
      } else {
        if (put(dst, dst_size, &pos, '?')) goto overflow;
        s++;
      }
    } else if (c >= 0xa1 && c <= 0xfe) {  /* JIS X 0208 */
      u8 t = s[1];
      int ku, ten, s1, s2;
      if (!(t >= 0xa1 && t <= 0xfe)) {
        if (put(dst, dst_size, &pos, '?')) goto overflow;
        s++;
        continue;
      }
      ku = c - 0xa0; ten = t - 0xa0;
      s1 = (ku <= 62) ? (ku - 1) / 2 + 0x81 : (ku - 63) / 2 + 0xe0;
      if ((ku & 1) == 0) s2 = ten + 0x9e;
      else s2 = ten + (ten < 0x40 ? 0x3f : 0x40);
      if (put(dst, dst_size, &pos, (u8)s1)) goto overflow;
      if (put(dst, dst_size, &pos, (u8)s2)) goto overflow;
      s += 2;
    } else {                              /* 0x8f (X0212) etc: unsupported */
      if (put(dst, dst_size, &pos, '?')) goto overflow;
      s++;
      if (c == 0x8f && s[0] && s[1]) s += 2;
    }
  }
  dst[pos] = '\0';
  return (int)pos;
overflow:
  dst[pos] = '\0';
  return -1;
}
