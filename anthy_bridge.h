/* SJIS <-> EUC-JP bridge for MoFEP / libanthy (MoFEP本体, MIT side) (EUC-JP build).
 * JIS X 0208 full-width: arithmetic conversion (ku/ten).
 * Half-width kana: SJIS 0xA1-0xDF <-> EUC-JP 0x8E 0xA1-0xDF.
 * ASCII passes through. Unsupported/invalid bytes become '?'.
 * Returns output length (excluding NUL), or -1 if dst too small.
 * dst is always NUL-terminated when dst_size > 0.
 */
#ifndef ANTHY_BRIDGE_H
#define ANTHY_BRIDGE_H
#include <stddef.h>
int anthy_bridge_sjis_to_euc(const char *src, char *dst, size_t dst_size);
int anthy_bridge_euc_to_sjis(const char *src, char *dst, size_t dst_size);
#endif
