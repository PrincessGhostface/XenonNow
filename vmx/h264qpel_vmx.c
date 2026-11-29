/*
 * H.264 luma quarter-pixel motion compensation for 16 and 8 pixel wide blocks with the Xbox 360's VMX128 unit, a
 * drop-in for FFmpeg 1.2's C version (h264qpel_template.c) at 8 bits per sample, bit for bit the same output.
 *
 * VMX128 has no integer multiplies, so the 6-tap filter (1, -5, 20, 20, -5, 1) is shifts and adds:
 * 20x = (x << 4) + (x << 2) and 5x = (x << 2) + x. One pass works on 16 bit lanes; the centre positions (hv) filter
 * the unrounded first pass again in 32 bit lanes, where the sums no longer fit 16 bits.
 *
 * Compiled into avcodec by tools/build_ffmpeg.py; tools/xbmc360-h264-vmx.patch calls ff_h264qpel_init_vmx.
 * C89 for the SDK's compiler: declarations first in each block.
 */
#include <xtl.h>
#include <string.h>
#include "libavutil/common.h"
#include "libavutil/log.h"
#include "libavcodec/h264qpel.h"

/* Nonzero makes ff_h264qpel_init install these functions; XenonNow clears it to compare against C */
int ff_gfn_use_vmx = 1;

typedef __vector4 vec;

#define LOAD16(p) __vor(__lvlx((p), 0), __lvrx((p), 16))

static __forceinline void store16(uint8_t *p, vec v)
{
    if (((size_t)p & 15) == 0) {
        __stvx(v, p, 0);
    } else {
        __stvlx(v, p, 0);
        __stvrx(v, p, 16);
    }
}

/* The first 8 bytes of v. Pictures put blocks on 4 byte boundaries, where two element stores write them straight from
 * the vector register (rotated to p's place in its 16 bytes); copying through memory instead makes the scalar loads
 * wait dozens of cycles for the vector store. Anything else (only the self-test) takes that slow path. */
static __forceinline void store8(uint8_t *p, vec v)
{
    if (((size_t)p & 3) == 0) {
        v = __vperm(v, v, __lvsr(p, 0));
        __stvewx(v, p, 0);
        __stvewx(v, p, 4);
    } else {
        __declspec(align(16)) uint8_t t[16];
        __stvx(v, t, 0);
        memcpy(p, t, 8);
    }
}

/* (a + f) - 5 (b + e) + 20 (c + d) on 16 bit lanes */
static __forceinline vec filter16(vec a, vec b, vec c, vec d, vec e, vec f, vec k2, vec k4)
{
    vec cd = __vadduhm(c, d), be = __vadduhm(b, e), af = __vadduhm(a, f);
    vec twenty = __vadduhm(__vslh(cd, k4), __vslh(cd, k2));
    vec five = __vadduhm(__vslh(be, k2), be);
    return __vadduhm(__vsubuhm(twenty, five), af);
}

/* The same on 32 bit lanes */
static __forceinline vec filter32(vec a, vec b, vec c, vec d, vec e, vec f, vec k2, vec k4)
{
    vec cd = __vadduwm(c, d), be = __vadduwm(b, e), af = __vadduwm(a, f);
    vec twenty = __vadduwm(__vslw(cd, k4), __vslw(cd, k2));
    vec five = __vadduwm(__vslw(be, k2), be);
    return __vadduwm(__vsubuwm(twenty, five), af);
}

/* Bytes to 16 bit lanes: the first and last 8 */
#define HI(x) __vmrghb(zero, (x))
#define LO(x) __vmrglb(zero, (x))

static __forceinline void finish(uint8_t *dst, vec result, int size, int avg)
{
    if (size == 16) {
        if (avg)
            result = __vavgub(LOAD16(dst), result);
        store16(dst, result);
    } else {
        if (avg)
            result = __vavgub(LOAD16(dst), result);
        store8(dst, result);
    }
}

/* Horizontal half-pixel positions: CLIP((filter + 16) >> 5) */
static __forceinline void h_lowpass(uint8_t *dst, const uint8_t *src, int dstStride, int srcStride, int size, int avg)
{
    vec zero = __vzero(), k2 = __vspltish(2), k4 = __vspltish(4), k5 = __vspltish(5);
    vec round = __vadduhm(__vspltish(8), __vspltish(8));
    int y;
    for (y = 0; y < size; y++) {
        vec a = LOAD16(src - 2), b = LOAD16(src + 14);
        vec s1 = __vsldoi(a, b, 1), s2 = __vsldoi(a, b, 2), s3 = __vsldoi(a, b, 3), s4 = __vsldoi(a, b, 4);
        vec s5 = __vsldoi(a, b, 5);
        vec hi = filter16(HI(a), HI(s1), HI(s2), HI(s3), HI(s4), HI(s5), k2, k4);
        vec lo = hi;
        hi = __vsrah(__vadduhm(hi, round), k5);
        if (size == 16) {
            lo = filter16(LO(a), LO(s1), LO(s2), LO(s3), LO(s4), LO(s5), k2, k4);
            lo = __vsrah(__vadduhm(lo, round), k5);
        } else {
            lo = hi;
        }
        finish(dst, __vpkshus(hi, lo), size, avg);
        src += srcStride;
        dst += dstStride;
    }
}

/* Vertical half-pixel positions */
static __forceinline void v_lowpass(uint8_t *dst, const uint8_t *src, int dstStride, int srcStride, int size, int avg)
{
    vec zero = __vzero(), k2 = __vspltish(2), k4 = __vspltish(4), k5 = __vspltish(5);
    vec round = __vadduhm(__vspltish(8), __vspltish(8));
    vec r0, r1, r2, r3, r4, r5;
    int y;
    r0 = LOAD16(src - 2 * srcStride);
    r1 = LOAD16(src - srcStride);
    r2 = LOAD16(src);
    r3 = LOAD16(src + srcStride);
    r4 = LOAD16(src + 2 * srcStride);
    for (y = 0; y < size; y++) {
        vec hi, lo;
        r5 = LOAD16(src + (y + 3) * srcStride);
        hi = filter16(HI(r0), HI(r1), HI(r2), HI(r3), HI(r4), HI(r5), k2, k4);
        hi = __vsrah(__vadduhm(hi, round), k5);
        if (size == 16) {
            lo = filter16(LO(r0), LO(r1), LO(r2), LO(r3), LO(r4), LO(r5), k2, k4);
            lo = __vsrah(__vadduhm(lo, round), k5);
        } else {
            lo = hi;
        }
        finish(dst, __vpkshus(hi, lo), size, avg);
        dst += dstStride;
        r0 = r1; r1 = r2; r2 = r3; r3 = r4; r4 = r5;
    }
}

/* Centre positions: the unrounded horizontal filter of size + 5 rows, filtered vertically, CLIP((v + 512) >> 10) */
static __forceinline void hv_lowpass(uint8_t *dst, const uint8_t *src, int dstStride, int srcStride, int size, int avg)
{
    __declspec(align(16)) vec tmp[21][2];    /* 16 bit lanes, columns 0-7 and 8-15 */
    vec zero = __vzero(), k2 = __vspltish(2), k4 = __vspltish(4);
    vec w2 = __vspltisw(2), w4 = __vspltisw(4), w10 = __vspltisw(10);
    vec round = __vslw(__vspltisw(1), __vspltisw(9));
    int y, g, groups = size == 16 ? 2 : 1;
    src -= 2 * srcStride;
    for (y = 0; y < size + 5; y++) {
        vec a = LOAD16(src - 2), b = LOAD16(src + 14);
        vec s1 = __vsldoi(a, b, 1), s2 = __vsldoi(a, b, 2), s3 = __vsldoi(a, b, 3), s4 = __vsldoi(a, b, 4);
        vec s5 = __vsldoi(a, b, 5);
        tmp[y][0] = filter16(HI(a), HI(s1), HI(s2), HI(s3), HI(s4), HI(s5), k2, k4);
        if (size == 16)
            tmp[y][1] = filter16(LO(a), LO(s1), LO(s2), LO(s3), LO(s4), LO(s5), k2, k4);
        src += srcStride;
    }
    for (y = 0; y < size; y++) {
        vec out[2];
        for (g = 0; g < groups; g++) {
            vec t0 = tmp[y][g], t1 = tmp[y + 1][g], t2 = tmp[y + 2][g], t3 = tmp[y + 3][g], t4 = tmp[y + 4][g];
            vec t5 = tmp[y + 5][g];
            vec hi = filter32(__vupkhsh(t0), __vupkhsh(t1), __vupkhsh(t2), __vupkhsh(t3), __vupkhsh(t4),
                              __vupkhsh(t5), w2, w4);
            vec lo = filter32(__vupklsh(t0), __vupklsh(t1), __vupklsh(t2), __vupklsh(t3), __vupklsh(t4),
                              __vupklsh(t5), w2, w4);
            hi = __vsraw(__vadduwm(hi, round), w10);
            lo = __vsraw(__vadduwm(lo, round), w10);
            out[g] = __vpkswss(hi, lo);
        }
        if (groups == 1)
            out[1] = out[0];
        finish(dst, __vpkshus(out[0], out[1]), size, avg);
        dst += dstStride;
    }
}

/* Rounded average of two blocks, and of that with dst for avg */
static __forceinline void pixels_l2(uint8_t *dst, const uint8_t *a, const uint8_t *b, int dstStride, int aStride,
                                    int bStride, int size, int avg)
{
    int y;
    for (y = 0; y < size; y++) {
        finish(dst, __vavgub(LOAD16(a), LOAD16(b)), size, avg);
        dst += dstStride;
        a += aStride;
        b += bStride;
    }
}

static __forceinline void pixels(uint8_t *dst, const uint8_t *src, int stride, int size, int avg)
{
    int y;
    for (y = 0; y < size; y++) {
        finish(dst, LOAD16(src), size, avg);
        dst += stride;
        src += stride;
    }
}

/* The 16 positions, as h264qpel_template.c's H264_MC builds them (its copies into "full" only feed the same pixels) */
#define MC(OP, AVG, S)                                                                                          \
static void OP ## S ## _mc00(uint8_t *dst, uint8_t *src, int stride) { pixels(dst, src, stride, S, AVG); }      \
static void OP ## S ## _mc10(uint8_t *dst, uint8_t *src, int stride) {                                       \
    __declspec(align(16)) uint8_t half[S * S + 16];                                                              \
    h_lowpass(half, src, S, stride, S, 0);                                                                  \
    pixels_l2(dst, src, half, stride, stride, S, S, AVG);                                                   \
}                                                                                                           \
static void OP ## S ## _mc20(uint8_t *dst, uint8_t *src, int stride) { h_lowpass(dst, src, stride, stride, S, AVG); } \
static void OP ## S ## _mc30(uint8_t *dst, uint8_t *src, int stride) {                                       \
    __declspec(align(16)) uint8_t half[S * S + 16];                                                              \
    h_lowpass(half, src, S, stride, S, 0);                                                                  \
    pixels_l2(dst, src + 1, half, stride, stride, S, S, AVG);                                               \
}                                                                                                           \
static void OP ## S ## _mc01(uint8_t *dst, uint8_t *src, int stride) {                                       \
    __declspec(align(16)) uint8_t half[S * S + 16];                                                              \
    v_lowpass(half, src, S, stride, S, 0);                                                                  \
    pixels_l2(dst, src, half, stride, stride, S, S, AVG);                                                   \
}                                                                                                           \
static void OP ## S ## _mc02(uint8_t *dst, uint8_t *src, int stride) { v_lowpass(dst, src, stride, stride, S, AVG); } \
static void OP ## S ## _mc03(uint8_t *dst, uint8_t *src, int stride) {                                       \
    __declspec(align(16)) uint8_t half[S * S + 16];                                                              \
    v_lowpass(half, src, S, stride, S, 0);                                                                  \
    pixels_l2(dst, src + stride, half, stride, stride, S, S, AVG);                                          \
}                                                                                                           \
static void OP ## S ## _hv(uint8_t *dst, const uint8_t *hsrc, const uint8_t *vsrc, int stride) {             \
    __declspec(align(16)) uint8_t halfH[S * S + 16];                                                             \
    __declspec(align(16)) uint8_t halfV[S * S + 16];                                                             \
    h_lowpass(halfH, hsrc, S, stride, S, 0);                                                                \
    v_lowpass(halfV, vsrc, S, stride, S, 0);                                                                \
    pixels_l2(dst, halfH, halfV, stride, S, S, S, AVG);                                                     \
}                                                                                                           \
static void OP ## S ## _mc11(uint8_t *dst, uint8_t *src, int stride) { OP ## S ## _hv(dst, src, src, stride); } \
static void OP ## S ## _mc31(uint8_t *dst, uint8_t *src, int stride) { OP ## S ## _hv(dst, src, src + 1, stride); } \
static void OP ## S ## _mc13(uint8_t *dst, uint8_t *src, int stride) { OP ## S ## _hv(dst, src + stride, src, stride); } \
static void OP ## S ## _mc33(uint8_t *dst, uint8_t *src, int stride) {                                       \
    OP ## S ## _hv(dst, src + stride, src + 1, stride);                                                     \
}                                                                                                           \
static void OP ## S ## _mc22(uint8_t *dst, uint8_t *src, int stride) { hv_lowpass(dst, src, stride, stride, S, AVG); } \
static void OP ## S ## _c2(uint8_t *dst, const uint8_t *src, const uint8_t *other, int vertical, int stride) { \
    __declspec(align(16)) uint8_t half[S * S + 16];                                                              \
    __declspec(align(16)) uint8_t halfHV[S * S + 16];                                                            \
    if (vertical)                                                                                           \
        v_lowpass(half, other, S, stride, S, 0);                                                            \
    else                                                                                                    \
        h_lowpass(half, other, S, stride, S, 0);                                                            \
    hv_lowpass(halfHV, src, S, stride, S, 0);                                                               \
    pixels_l2(dst, half, halfHV, stride, S, S, S, AVG);                                                     \
}                                                                                                           \
static void OP ## S ## _mc21(uint8_t *dst, uint8_t *src, int stride) { OP ## S ## _c2(dst, src, src, 0, stride); } \
static void OP ## S ## _mc23(uint8_t *dst, uint8_t *src, int stride) {                                       \
    OP ## S ## _c2(dst, src, src + stride, 0, stride);                                                      \
}                                                                                                           \
static void OP ## S ## _mc12(uint8_t *dst, uint8_t *src, int stride) { OP ## S ## _c2(dst, src, src, 1, stride); } \
static void OP ## S ## _mc32(uint8_t *dst, uint8_t *src, int stride) { OP ## S ## _c2(dst, src, src + 1, 1, stride); }

MC(put_qpel, 0, 16)
MC(put_qpel, 0, 8)
MC(avg_qpel, 1, 16)
MC(avg_qpel, 1, 8)

#define SET(TAB, IDX, OP, S)                \
    c->TAB[IDX][ 0] = OP ## S ## _mc00;     \
    c->TAB[IDX][ 1] = OP ## S ## _mc10;     \
    c->TAB[IDX][ 2] = OP ## S ## _mc20;     \
    c->TAB[IDX][ 3] = OP ## S ## _mc30;     \
    c->TAB[IDX][ 4] = OP ## S ## _mc01;     \
    c->TAB[IDX][ 5] = OP ## S ## _mc11;     \
    c->TAB[IDX][ 6] = OP ## S ## _mc21;     \
    c->TAB[IDX][ 7] = OP ## S ## _mc31;     \
    c->TAB[IDX][ 8] = OP ## S ## _mc02;     \
    c->TAB[IDX][ 9] = OP ## S ## _mc12;     \
    c->TAB[IDX][10] = OP ## S ## _mc22;     \
    c->TAB[IDX][11] = OP ## S ## _mc32;     \
    c->TAB[IDX][12] = OP ## S ## _mc03;     \
    c->TAB[IDX][13] = OP ## S ## _mc13;     \
    c->TAB[IDX][14] = OP ## S ## _mc23;     \
    c->TAB[IDX][15] = OP ## S ## _mc33

/* A whole 4:2:0 macroblock from whole samples (h264_mc_template.c, tools/xbmc360-h264-mc-copy.patch): the same as
 * put16_mc00 on luma and the chroma copy on each plane, in one call. Loads go out a few rows ahead of their stores, so
 * the in-order core isn't waiting on each load in turn. */
void ff_gfn_copy_mb420(uint8_t *dst_y, const uint8_t *src_y, int linesize, uint8_t *dst_cb, const uint8_t *src_cb,
                       uint8_t *dst_cr, const uint8_t *src_cr, int uvlinesize)
{
    int y;
    for (y = 0; y < 16; y += 4) {
        vec a = LOAD16(src_y), b = LOAD16(src_y + linesize);
        vec c = LOAD16(src_y + 2 * linesize), d = LOAD16(src_y + 3 * linesize);
        store16(dst_y, a);
        store16(dst_y + linesize, b);
        store16(dst_y + 2 * linesize, c);
        store16(dst_y + 3 * linesize, d);
        src_y += 4 * linesize;
        dst_y += 4 * linesize;
    }
    for (y = 0; y < 8; y += 2) {
        vec a = LOAD16(src_cb), b = LOAD16(src_cb + uvlinesize);
        vec c = LOAD16(src_cr), d = LOAD16(src_cr + uvlinesize);
        store8(dst_cb, a);
        store8(dst_cb + uvlinesize, b);
        store8(dst_cr, c);
        store8(dst_cr + uvlinesize, d);
        src_cb += 2 * uvlinesize;
        dst_cb += 2 * uvlinesize;
        src_cr += 2 * uvlinesize;
        dst_cr += 2 * uvlinesize;
    }
}

void ff_h264qpel_init_vmx(H264QpelContext *c, int bit_depth)
{
    if (bit_depth != 8 || !ff_gfn_use_vmx)
        return;
    SET(put_h264_qpel_pixels_tab, 0, put_qpel, 16);
    SET(put_h264_qpel_pixels_tab, 1, put_qpel, 8);
    SET(avg_h264_qpel_pixels_tab, 0, avg_qpel, 16);
    SET(avg_h264_qpel_pixels_tab, 1, avg_qpel, 8);
}

/* Runs every replaced function and its C original on random pictures, strides and alignments; returns how many
 * results differed and logs the first few */
int ff_h264qpel_vmx_selftest(void)
{
    static __declspec(align(16)) uint8_t src[96 * 48];
    static __declspec(align(16)) uint8_t dstC[96 * 40], dstV[96 * 40];
    H264QpelContext cc, cv;
    uint32_t seed = 12345;
    int saved = ff_gfn_use_vmx, failures = 0, round, i;
    ff_gfn_use_vmx = 0;
    ff_h264qpel_init(&cc, 8);
    ff_gfn_use_vmx = 1;
    ff_h264qpel_init(&cv, 8);
    ff_gfn_use_vmx = saved;
    for (round = 0; round < 200; round++) {
        int tab, size, mc, stride = (round & 1) ? 96 : 48;
        for (i = 0; i < (int)sizeof(src); i++) {
            seed = seed * 1103515245u + 12345u;
            src[i] = (uint8_t)(seed >> 16);
        }
        for (tab = 0; tab < 2; tab++)
            for (size = 0; size < 2; size++)
                for (mc = 0; mc < 16; mc++) {
                    int n = size ? 8 : 16, so, dof, y;
                    uint8_t *s;
                    seed = seed * 1103515245u + 12345u;
                    so = 2 * stride + 2 + (int)((seed >> 16) % 13);
                    dof = (int)((seed >> 8) % 16);
                    s = src + so;
                    for (i = 0; i < (int)sizeof(dstC); i++)
                        dstC[i] = dstV[i] = (uint8_t)(i * 7 + round);
                    if (tab) {
                        cc.avg_h264_qpel_pixels_tab[size][mc](dstC + dof, s, stride);
                        cv.avg_h264_qpel_pixels_tab[size][mc](dstV + dof, s, stride);
                    } else {
                        cc.put_h264_qpel_pixels_tab[size][mc](dstC + dof, s, stride);
                        cv.put_h264_qpel_pixels_tab[size][mc](dstV + dof, s, stride);
                    }
                    if (memcmp(dstC, dstV, sizeof(dstC))) {
                        if (failures < 5) {
                            for (y = 0; y < n && !memcmp(dstC + dof + y * stride, dstV + dof + y * stride, n); y++)
                                ;
                            av_log(NULL, AV_LOG_ERROR, "VMX qpel test: %s %dx%d mc%d%d differs from C (row %d, "
                                   "stride %d, dst offset %d)\n", tab ? "avg" : "put", n, n, mc & 3, mc >> 2, y,
                                   stride, dof);
                        }
                        failures++;
                    }
                }
    }
    return failures;
}
