/* XenonNow: the Xbox 360 SDK has no intrin.h. libopus's celt/ecintrin.h only needs _BitScanReverse from it, which on
 * PowerPC is the count-leading-zeros instruction. Only used through tools\build_opus.py. */
#ifndef XENONNOW_OPUS_INTRIN_H
#define XENONNOW_OPUS_INTRIN_H
#include <ppcintrinsics.h>

static __inline unsigned char xenonnow_BitScanReverse(unsigned long *index, unsigned long mask) {
  *index = 31 - _CountLeadingZeros((long)mask);
  return mask != 0;
}
#define _BitScanReverse xenonnow_BitScanReverse
#endif
