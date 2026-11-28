/*
 * H.264 chroma eighth-pixel motion compensation for 8 and 4 pixel wide blocks with the Xbox 360's VMX128 unit, a
 * drop-in for FFmpeg 1.2's C version (h264chroma_template.c) at 8 bits per sample, bit for bit the same output.
 *
 * The C version weighs four samples with A = (8-x)(8-y), B = x(8-y), C = (8-x)y, D = xy. That is the same as a
 * horizontal pass h = 8 s0 + x (s1 - s0) on each row and a vertical one 8 h0 + y (h1 - h0), all of it fitting 16 bit
 * lanes. VMX128 has no integer multiplies, and x and y are 0-7, so x d is (d & m0) + (2d & m1) + (4d & m2) with masks
 * from x's bits.
 *
 * Compiled into avcodec by tools/build_ffmpeg.py; tools/xbmc360-h264-vmx.patch calls ff_h264chroma_init_vmx.
 * C89 for the SDK's compiler: declarations first in each block.
 */
#include <xtl.h>
#include <string.h>
#include "libavutil/common.h"
#include "libavutil/log.h"
#include "libavcodec/h264chroma.h"

extern int ff_gfn_use_vmx;    /* vmx/h264qpel_vmx.c */

typedef __vector4 vec;

#define LOAD16(p) __vor(__lvlx((p), 0), __lvrx((p), 16))
#define HI(x) __vmrghb(zero, (x))

/* Masks for multiplying by a 3 bit factor: lanes all ones where bit 0, 1 or 2 of f is set */
typedef struct Factor {
    vec m0, m1, m2;
} Factor;

/* Built in registers: lvsl of address n gives n in byte 0, so nothing goes through memory (a vector load of something
 * just stored by scalar code waits dozens of cycles on Xenon) */
static __forceinline void factor(Factor *f, int n, vec zero, vec k1, vec k2)
{
    vec v = __vmrghb(zero, __vspltb(__lvsl((void *)(size_t)n, 0), 0));
    vec k4 = __vslh(k1, k2);
    f->m0 = __vcmpequh(__vand(v, k1), k1);
    f->m1 = __vcmpequh(__vand(v, k2), k2);
    f->m2 = __vcmpequh(__vand(v, k4), k4);
}

static __forceinline vec times(vec d, const Factor *f, vec k1, vec k2)
{
    return __vadduhm(__vand(d, f->m0), __vadduhm(__vand(__vslh(d, k1), f->m1), __vand(__vslh(d, k2), f->m2)));
}

/* 8 s0 + x (s1 - s0) for the first 8 samples of a row */
static __forceinline vec hpass(const uint8_t *src, const Factor *fx, vec zero, vec k1, vec k2, vec k3)
{
    vec r = LOAD16(src);
    vec s0 = HI(r), s1 = HI(__vsldoi(r, r, 1));
    return __vadduhm(__vslh(s0, k3), times(__vsubuhm(s1, s0), fx, k1, k2));
}

/* The first w bytes of v. Chroma blocks sit on 4 byte boundaries, where element stores write them straight from the
 * vector register (rotated to dst's place in its 16 bytes); copying through memory makes the scalar loads wait dozens
 * of cycles for the vector store. Anything else (only the self-test) takes that slow path. */
static __forceinline void store(uint8_t *dst, vec v, int w)
{
    if (((size_t)dst & 3) == 0) {
        v = __vperm(v, v, __lvsr(dst, 0));
        __stvewx(v, dst, 0);
        if (w == 8)
            __stvewx(v, dst, 4);
    } else {
        __declspec(align(16)) uint8_t t[16];
        __stvx(v, t, 0);
        if (w == 8)
            memcpy(dst, t, 8);
        else
            memcpy(dst, t, 4);
    }
}

static __forceinline void chroma(uint8_t *dst, uint8_t *src, int stride, int h, int x, int y, int w, int avg)
{
    vec zero = __vzero(), k1 = __vspltish(1), k2 = __vspltish(2), k3 = __vspltish(3), k6 = __vspltish(6);
    vec round = __vslh(k1, __vspltish(5));
    vec h0, h1, out;
    Factor fx, fy;
    int i;
    if (!(x | y)) {
        /* Whole samples, most blocks of a still or slow picture: the weights are 64, 0, 0, 0, so it's a copy */
        for (i = 0; i < h; i++) {
            vec res = LOAD16(src);
            if (avg)
                res = __vavgub(LOAD16(dst), res);
            store(dst, res, w);
            src += stride;
            dst += stride;
        }
        return;
    }
    if (!x || !y) {
        /* One direction: the weights are 8 (8 - f) and 8 f, so (8 s0 + f (s1 - s0) + 4) >> 3, with s1 the next sample
           across or the one below. A pass over one row instead of two, and each row's samples below are the next
           row's own. */
        vec four = __vspltish(4), s0, s1;
        factor(&fx, x | y, zero, k1, k2);
        if (x) {
            for (i = 0; i < h; i++) {
                vec r = LOAD16(src), res;
                s0 = HI(r);
                s1 = HI(__vsldoi(r, r, 1));
                out = __vadduhm(__vslh(s0, k3), times(__vsubuhm(s1, s0), &fx, k1, k2));
                res = __vpkshus(__vsrh(__vadduhm(out, four), k3), zero);
                if (avg)
                    res = __vavgub(LOAD16(dst), res);
                store(dst, res, w);
                src += stride;
                dst += stride;
            }
        } else {
            s0 = HI(LOAD16(src));
            for (i = 0; i < h; i++) {
                vec res;
                src += stride;
                s1 = HI(LOAD16(src));
                out = __vadduhm(__vslh(s0, k3), times(__vsubuhm(s1, s0), &fx, k1, k2));
                res = __vpkshus(__vsrh(__vadduhm(out, four), k3), zero);
                if (avg)
                    res = __vavgub(LOAD16(dst), res);
                store(dst, res, w);
                s0 = s1;
                dst += stride;
            }
        }
        return;
    }
    factor(&fx, x, zero, k1, k2);
    factor(&fy, y, zero, k1, k2);
    h0 = hpass(src, &fx, zero, k1, k2, k3);
    for (i = 0; i < h; i++) {
        vec res;
        src += stride;
        if (y) {
            h1 = hpass(src, &fx, zero, k1, k2, k3);
            out = __vadduhm(__vslh(h0, k3), times(__vsubuhm(h1, h0), &fy, k1, k2));
        } else {
            /* Like the C version, which then reads no row below the block */
            out = __vslh(h0, k3);
            if (i + 1 < h)
                h1 = hpass(src, &fx, zero, k1, k2, k3);
        }
        out = __vsrh(__vadduhm(out, round), k6);
        res = __vpkshus(out, out);
        if (avg)
            res = __vavgub(LOAD16(dst), res);
        store(dst, res, w);
        h0 = h1;
        dst += stride;
    }
}

static void put_mc8(uint8_t *dst, uint8_t *src, int stride, int h, int x, int y) { chroma(dst, src, stride, h, x, y, 8, 0); }
static void put_mc4(uint8_t *dst, uint8_t *src, int stride, int h, int x, int y) { chroma(dst, src, stride, h, x, y, 4, 0); }
static void avg_mc8(uint8_t *dst, uint8_t *src, int stride, int h, int x, int y) { chroma(dst, src, stride, h, x, y, 8, 1); }
static void avg_mc4(uint8_t *dst, uint8_t *src, int stride, int h, int x, int y) { chroma(dst, src, stride, h, x, y, 4, 1); }

void ff_h264chroma_init_vmx(H264ChromaContext *c, int bit_depth)
{
    /* h264.c sets these up with bit depth 0 before it has read the stream's settings, and for 8 bit 4:2:0 never sets
       them up again: like FFmpeg's own SIMD versions, anything up to 8 counts as 8 bits */
    if (bit_depth > 8 || !ff_gfn_use_vmx)
        return;
    c->put_h264_chroma_pixels_tab[0] = put_mc8;
    c->put_h264_chroma_pixels_tab[1] = put_mc4;
    c->avg_h264_chroma_pixels_tab[0] = avg_mc8;
    c->avg_h264_chroma_pixels_tab[1] = avg_mc4;
}

/* Runs the replaced functions and their C originals on random pictures, positions, heights and alignments; returns
 * how many results differed and logs the first few */
int ff_h264chroma_vmx_selftest(void)
{
    static __declspec(align(16)) uint8_t src[64 * 24];
    static __declspec(align(16)) uint8_t dstC[64 * 16], dstV[64 * 16];
    static const int heights[3] = { 2, 4, 8 };
    H264ChromaContext cc, cv;
    uint32_t seed = 54321;
    int saved = ff_gfn_use_vmx, failures = 0, round, i;
    ff_gfn_use_vmx = 0;
    ff_h264chroma_init(&cc, 8);
    ff_gfn_use_vmx = 1;
    ff_h264chroma_init(&cv, 8);
    ff_gfn_use_vmx = saved;
    for (round = 0; round < 300; round++) {
        int tab, size, stride = (round & 1) ? 64 : 32;
        for (i = 0; i < (int)sizeof(src); i++) {
            seed = seed * 1103515245u + 12345u;
            src[i] = (uint8_t)(seed >> 16);
        }
        for (tab = 0; tab < 2; tab++)
            for (size = 0; size < 2; size++) {
                int x, y, h, so, dof;
                seed = seed * 1103515245u + 12345u;
                x = (int)((seed >> 16) & 7);
                y = (int)((seed >> 19) & 7);
                h = heights[(seed >> 22) % 3];
                so = (int)((seed >> 8) % 16);
                dof = (int)((seed >> 4) & 1) * 8;
                for (i = 0; i < (int)sizeof(dstC); i++)
                    dstC[i] = dstV[i] = (uint8_t)(i * 7 + round);
                if (tab) {
                    cc.avg_h264_chroma_pixels_tab[size](dstC + dof, src + so, stride, h, x, y);
                    cv.avg_h264_chroma_pixels_tab[size](dstV + dof, src + so, stride, h, x, y);
                } else {
                    cc.put_h264_chroma_pixels_tab[size](dstC + dof, src + so, stride, h, x, y);
                    cv.put_h264_chroma_pixels_tab[size](dstV + dof, src + so, stride, h, x, y);
                }
                if (memcmp(dstC, dstV, sizeof(dstC))) {
                    if (failures < 5)
                        av_log(NULL, AV_LOG_ERROR, "VMX chroma test: %s mc%d x %d y %d h %d differs from C (stride %d, "
                               "src offset %d, dst offset %d)\n", tab ? "avg" : "put", size ? 4 : 8, x, y, h, stride,
                               so, dof);
                    failures++;
                }
            }
    }
    return failures;
}
