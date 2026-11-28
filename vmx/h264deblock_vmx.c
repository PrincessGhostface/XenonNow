/*
 * H.264 deblocking (the in-loop filter) for 8 bit 4:2:0 pictures with the Xbox 360's VMX128 unit, a drop-in for
 * FFmpeg 1.2's C version (h264dsp_template.c), bit for bit the same output.
 *
 * Every edge filters 16 luma or 8 chroma lines at once in 16 bit lanes, choosing per lane with masks where the C
 * version branches. Horizontal edges (the v_ functions) read whole rows; vertical edges (h_) load the rows across
 * the edge, transpose them with byte merges so each column becomes a vector, filter, and transpose back.
 * The MBAFF (interlaced) variants stay in C.
 *
 * Compiled into avcodec by tools/build_ffmpeg.py; tools/xbmc360-h264-vmx.patch calls ff_h264dsp_init_vmx.
 * C89 for the SDK's compiler: declarations first in each block.
 */
#include <xtl.h>
#include <string.h>
#include "libavutil/common.h"
#include "libavutil/log.h"
#include "libavcodec/h264dsp.h"

extern int ff_gfn_use_vmx;    /* vmx/h264qpel_vmx.c */
void ff_h264idct_init_vmx(H264DSPContext *c, const int chroma_format_idc);

typedef __vector4 vec;

#define LOAD16(p) __vor(__lvlx((p), 0), __lvrx((p), 16))
#define HI(x) __vmrghb(zero, (x))
#define LO(x) __vmrglb(zero, (x))

static __forceinline void store16(uint8_t *p, vec v)
{
    if (((size_t)p & 15) == 0) {
        __stvx(v, p, 0);
    } else {
        __stvlx(v, p, 0);
        __stvrx(v, p, 16);
    }
}

static __forceinline void store8(uint8_t *p, vec v)
{
    __declspec(align(16)) uint8_t t[16];
    __stvx(v, t, 0);
    memcpy(p, t, 8);
}

/* alpha and beta in every lane; tc per lane, each of the four tc0 values covering `per` lanes */
typedef struct Params {
    vec alpha, beta, tc[2];
} Params;

static __forceinline void params(Params *p, int alpha, int beta, const int8_t *tc0, int per, int offset)
{
    __declspec(align(16)) short s[4][8];
    int i;
    for (i = 0; i < 8; i++) {
        s[0][i] = (short)alpha;
        s[1][i] = (short)beta;
        if (tc0) {
            s[2][i] = (short)(tc0[i / per] + offset);
            s[3][i] = per == 4 ? (short)(tc0[2 + i / 4] + offset) : 0;
        }
    }
    p->alpha = __lvx(s[0], 0);
    p->beta = __lvx(s[1], 0);
    if (tc0) {
        p->tc[0] = __lvx(s[2], 0);
        p->tc[1] = __lvx(s[3], 0);
    }
}

static __forceinline vec absd(vec a, vec b)
{
    return __vmaxsh(__vsubuhm(a, b), __vsubuhm(b, a));
}

static __forceinline vec clamp(vec x, vec lo, vec hi)
{
    return __vmaxsh(__vminsh(x, hi), lo);
}

/* |p0 - q0| < alpha && |p1 - p0| < beta && |q1 - q0| < beta */
static __forceinline vec edge_mask(vec p1, vec p0, vec q0, vec q1, const Params *pr)
{
    return __vand(__vcmpgtsh(pr->alpha, absd(p0, q0)),
                  __vand(__vcmpgtsh(pr->beta, absd(p1, p0)), __vcmpgtsh(pr->beta, absd(q1, q0))));
}

/* Normal luma edge (bS < 4) on 8 lanes; v[0..7] are p3 p2 p1 p0 q0 q1 q2 q3 */
static __forceinline void luma8(vec *v, const Params *pr, vec tc)
{
    vec zero = __vzero(), one = __vspltish(1), k2 = __vspltish(2), k3 = __vspltish(3), k4 = __vspltish(4);
    vec p2 = v[1], p1 = v[2], p0 = v[3], q0 = v[4], q1 = v[5], q2 = v[6];
    vec mask = __vand(edge_mask(p1, p0, q0, q1, pr), __vcmpgtsh(tc, __vspltish(-1)));
    vec ap = __vand(mask, __vcmpgtsh(pr->beta, absd(p2, p0)));
    vec aq = __vand(mask, __vcmpgtsh(pr->beta, absd(q2, q0)));
    vec ntc = __vsubuhm(zero, tc);
    vec avg = __vsrh(__vadduhm(__vadduhm(p0, q0), one), one);
    vec p1n = __vadduhm(p1, clamp(__vsubuhm(__vsrh(__vadduhm(p2, avg), one), p1), ntc, tc));
    vec q1n = __vadduhm(q1, clamp(__vsubuhm(__vsrh(__vadduhm(q2, avg), one), q1), ntc, tc));
    vec tcx = __vsubuhm(__vsubuhm(tc, ap), aq);    /* the masks are -1: tc + 1 for each side that passed */
    vec delta = __vadduhm(__vadduhm(__vslh(__vsubuhm(q0, p0), k2), __vsubuhm(p1, q1)), k4);
    delta = clamp(__vsrah(delta, k3), __vsubuhm(zero, tcx), tcx);
    v[2] = __vsel(p1, p1n, ap);
    v[5] = __vsel(q1, q1n, aq);
    v[3] = __vsel(p0, __vadduhm(p0, delta), mask);    /* the byte packing clips to 0-255 */
    v[4] = __vsel(q0, __vsubuhm(q0, delta), mask);
}

/* Intra luma edge (bS = 4) on 8 lanes */
static __forceinline void luma8_intra(vec *v, const Params *pr)
{
    vec one = __vspltish(1), k2 = __vspltish(2), k3 = __vspltish(3), k4 = __vspltish(4);
    vec p3 = v[0], p2 = v[1], p1 = v[2], p0 = v[3], q0 = v[4], q1 = v[5], q2 = v[6], q3 = v[7];
    vec mask = edge_mask(p1, p0, q0, q1, pr);
    vec strong = __vand(mask, __vcmpgtsh(__vadduhm(__vsrah(pr->alpha, k2), k2), absd(p0, q0)));
    vec ap = __vand(strong, __vcmpgtsh(pr->beta, absd(p2, p0)));
    vec aq = __vand(strong, __vcmpgtsh(pr->beta, absd(q2, q0)));
    vec tp = __vadduhm(__vadduhm(p1, p0), q0), tq = __vadduhm(__vadduhm(p0, q0), q1);
    vec p0s = __vsrh(__vadduhm(__vadduhm(p2, __vslh(tp, one)), __vadduhm(q1, k4)), k3);
    vec p1s = __vsrh(__vadduhm(__vadduhm(p2, tp), k2), k2);
    vec p2s = __vsrh(__vadduhm(__vadduhm(__vslh(p3, one), __vadduhm(__vslh(p2, one), p2)), __vadduhm(tp, k4)), k3);
    vec p0w = __vsrh(__vadduhm(__vadduhm(__vslh(p1, one), p0), __vadduhm(q1, k2)), k2);
    vec q0s = __vsrh(__vadduhm(__vadduhm(q2, __vslh(tq, one)), __vadduhm(p1, k4)), k3);
    vec q1s = __vsrh(__vadduhm(__vadduhm(q2, tq), k2), k2);
    vec q2s = __vsrh(__vadduhm(__vadduhm(__vslh(q3, one), __vadduhm(__vslh(q2, one), q2)), __vadduhm(tq, k4)), k3);
    vec q0w = __vsrh(__vadduhm(__vadduhm(__vslh(q1, one), q0), __vadduhm(p1, k2)), k2);
    v[1] = __vsel(p2, p2s, ap);
    v[2] = __vsel(p1, p1s, ap);
    v[3] = __vsel(p0, __vsel(p0w, p0s, ap), mask);
    v[4] = __vsel(q0, __vsel(q0w, q0s, aq), mask);
    v[5] = __vsel(q1, q1s, aq);
    v[6] = __vsel(q2, q2s, aq);
}

/* 16 lines: c[0..7] are p3..q3 as bytes, filtered in two halves of 8 lanes */
static __forceinline void luma16(vec *c, const Params *pr, int intra)
{
    vec zero = __vzero();
    vec hi[8], lo[8];
    int i;
    for (i = 0; i < 8; i++) {
        hi[i] = HI(c[i]);
        lo[i] = LO(c[i]);
    }
    if (intra) {
        luma8_intra(hi, pr);
        luma8_intra(lo, pr);
    } else {
        luma8(hi, pr, pr->tc[0]);
        luma8(lo, pr, pr->tc[1]);
    }
    for (i = 1; i < 7; i++)
        c[i] = __vpkshus(hi[i], lo[i]);
}

/* Chroma edge on 8 lanes; v[0..3] are p1 p0 q0 q1 */
static __forceinline void chroma8(vec *v, const Params *pr, int intra)
{
    vec zero = __vzero(), k2 = __vspltish(2), k3 = __vspltish(3), k4 = __vspltish(4), one = __vspltish(1);
    vec p1 = v[0], p0 = v[1], q0 = v[2], q1 = v[3];
    vec mask = edge_mask(p1, p0, q0, q1, pr);
    if (intra) {
        vec p0n = __vsrh(__vadduhm(__vadduhm(__vslh(p1, one), p0), __vadduhm(q1, k2)), k2);
        vec q0n = __vsrh(__vadduhm(__vadduhm(__vslh(q1, one), q0), __vadduhm(p1, k2)), k2);
        v[1] = __vsel(p0, p0n, mask);
        v[2] = __vsel(q0, q0n, mask);
    } else {
        vec tc = pr->tc[0];
        vec delta = __vadduhm(__vadduhm(__vslh(__vsubuhm(q0, p0), k2), __vsubuhm(p1, q1)), k4);
        mask = __vand(mask, __vcmpgtsh(tc, zero));
        delta = clamp(__vsrah(delta, k3), __vsubuhm(zero, tc), tc);
        v[1] = __vsel(p0, __vadduhm(p0, delta), mask);
        v[2] = __vsel(q0, __vsubuhm(q0, delta), mask);
    }
}

/* Rows r[0..15] (their first 8 bytes) to columns c[0..7] (16 bytes, one per row) */
static __forceinline void transpose_in(const vec *r, vec *c)
{
    vec a[8], b[8], t[8];
    int i, h;
    for (i = 0; i < 8; i++)
        a[i] = __vmrghb(r[i], r[i + 8]);
    for (i = 0; i < 4; i++) {
        b[i] = __vmrghb(a[i], a[i + 4]);
        b[i + 4] = __vmrglb(a[i], a[i + 4]);
    }
    for (h = 0; h < 8; h += 4) {
        t[h + 0] = __vmrghb(b[h + 0], b[h + 2]);
        t[h + 1] = __vmrglb(b[h + 0], b[h + 2]);
        t[h + 2] = __vmrghb(b[h + 1], b[h + 3]);
        t[h + 3] = __vmrglb(b[h + 1], b[h + 3]);
        c[h + 0] = __vmrghb(t[h + 0], t[h + 2]);
        c[h + 1] = __vmrglb(t[h + 0], t[h + 2]);
        c[h + 2] = __vmrghb(t[h + 1], t[h + 3]);
        c[h + 3] = __vmrglb(t[h + 1], t[h + 3]);
    }
}

/* Columns c[0..7] back to 16 rows of 8 bytes in rows[] */
static __forceinline void transpose_out(const vec *c, uint8_t *rows)
{
    vec s[8], t[8];
    int i, g;
    for (i = 0; i < 4; i++) {
        s[i] = __vmrghb(c[i], c[i + 4]);
        s[i + 4] = __vmrglb(c[i], c[i + 4]);
    }
    for (g = 0; g < 8; g += 4) {
        t[g + 0] = __vmrghb(s[g + 0], s[g + 2]);
        t[g + 1] = __vmrglb(s[g + 0], s[g + 2]);
        t[g + 2] = __vmrghb(s[g + 1], s[g + 3]);
        t[g + 3] = __vmrglb(s[g + 1], s[g + 3]);
        __stvx(__vmrghb(t[g + 0], t[g + 2]), rows, (g + 0) * 16);
        __stvx(__vmrglb(t[g + 0], t[g + 2]), rows, (g + 1) * 16);
        __stvx(__vmrghb(t[g + 1], t[g + 3]), rows, (g + 2) * 16);
        __stvx(__vmrglb(t[g + 1], t[g + 3]), rows, (g + 3) * 16);
    }
}

static __forceinline int all_negative(const int8_t *tc0)
{
    return tc0[0] < 0 && tc0[1] < 0 && tc0[2] < 0 && tc0[3] < 0;
}

static __forceinline void v_luma(uint8_t *pix, int stride, int alpha, int beta, int8_t *tc0, int intra)
{
    Params pr;
    vec c[8];
    int i;
    params(&pr, alpha, beta, intra ? NULL : tc0, 4, 0);
    for (i = intra ? 0 : 1; i < (intra ? 8 : 7); i++)
        c[i] = LOAD16(pix + (i - 4) * stride);
    if (!intra)
        c[0] = c[7] = __vzero();
    luma16(c, &pr, intra);
    for (i = intra ? 1 : 2; i < (intra ? 7 : 6); i++)
        store16(pix + (i - 4) * stride, c[i]);
}

static __forceinline void h_luma(uint8_t *pix, int stride, int alpha, int beta, int8_t *tc0, int intra)
{
    __declspec(align(16)) uint8_t rows[16 * 8];
    Params pr;
    vec r[16], c[8];
    int i;
    params(&pr, alpha, beta, intra ? NULL : tc0, 4, 0);
    for (i = 0; i < 16; i++)
        r[i] = LOAD16(pix - 4 + i * stride);
    transpose_in(r, c);
    luma16(c, &pr, intra);
    transpose_out(c, rows);
    for (i = 0; i < 16; i++) {
        if (intra)
            memcpy(pix - 3 + i * stride, rows + i * 8 + 1, 6);
        else
            memcpy(pix - 2 + i * stride, rows + i * 8 + 2, 4);
    }
}

static __forceinline void v_chroma(uint8_t *pix, int stride, int alpha, int beta, int8_t *tc0, int intra)
{
    vec zero = __vzero();
    Params pr;
    vec v[4];
    int i;
    params(&pr, alpha, beta, intra ? NULL : tc0, 2, 0);
    for (i = 0; i < 4; i++)
        v[i] = HI(LOAD16(pix + (i - 2) * stride));
    chroma8(v, &pr, intra);
    store8(pix - stride, __vpkshus(v[1], v[1]));
    store8(pix, __vpkshus(v[2], v[2]));
}

static __forceinline void h_chroma(uint8_t *pix, int stride, int alpha, int beta, int8_t *tc0, int intra)
{
    __declspec(align(16)) uint8_t rows[16 * 8];
    vec zero = __vzero();
    Params pr;
    vec r[16], c[8], v[4];
    int i;
    params(&pr, alpha, beta, intra ? NULL : tc0, 2, 0);
    for (i = 0; i < 8; i++) {
        r[i] = LOAD16(pix - 2 + i * stride);
        r[i + 8] = r[i];
    }
    transpose_in(r, c);
    for (i = 0; i < 4; i++)
        v[i] = HI(c[i]);
    chroma8(v, &pr, intra);
    for (i = 0; i < 4; i++)
        c[i] = __vpkshus(v[i], v[i]);
    for (i = 4; i < 8; i++)
        c[i] = zero;
    transpose_out(c, rows);
    for (i = 0; i < 8; i++) {
        pix[-1 + i * stride] = rows[i * 8 + 1];
        pix[i * stride] = rows[i * 8 + 2];
    }
}

static void v_luma_normal(uint8_t *pix, int stride, int alpha, int beta, int8_t *tc0)
{
    if (!all_negative(tc0))
        v_luma(pix, stride, alpha, beta, tc0, 0);
}
static void h_luma_normal(uint8_t *pix, int stride, int alpha, int beta, int8_t *tc0)
{
    if (!all_negative(tc0))
        h_luma(pix, stride, alpha, beta, tc0, 0);
}
static void v_luma_intra(uint8_t *pix, int stride, int alpha, int beta) { v_luma(pix, stride, alpha, beta, NULL, 1); }
static void h_luma_intra(uint8_t *pix, int stride, int alpha, int beta) { h_luma(pix, stride, alpha, beta, NULL, 1); }
static void v_chroma_normal(uint8_t *pix, int stride, int alpha, int beta, int8_t *tc0)
{
    if (tc0[0] > 0 || tc0[1] > 0 || tc0[2] > 0 || tc0[3] > 0)
        v_chroma(pix, stride, alpha, beta, tc0, 0);
}
static void h_chroma_normal(uint8_t *pix, int stride, int alpha, int beta, int8_t *tc0)
{
    if (tc0[0] > 0 || tc0[1] > 0 || tc0[2] > 0 || tc0[3] > 0)
        h_chroma(pix, stride, alpha, beta, tc0, 0);
}
static void v_chroma_intra(uint8_t *pix, int stride, int alpha, int beta) { v_chroma(pix, stride, alpha, beta, NULL, 1); }
static void h_chroma_intra(uint8_t *pix, int stride, int alpha, int beta) { h_chroma(pix, stride, alpha, beta, NULL, 1); }

void ff_h264dsp_init_vmx(H264DSPContext *c, const int bit_depth, const int chroma_format_idc)
{
    if (bit_depth != 8 || !ff_gfn_use_vmx)
        return;
    ff_h264idct_init_vmx(c, chroma_format_idc);    /* vmx/h264idct_vmx.c */
    c->h264_v_loop_filter_luma = v_luma_normal;
    c->h264_h_loop_filter_luma = h_luma_normal;
    c->h264_v_loop_filter_luma_intra = v_luma_intra;
    c->h264_h_loop_filter_luma_intra = h_luma_intra;
    c->h264_v_loop_filter_chroma = v_chroma_normal;
    c->h264_v_loop_filter_chroma_intra = v_chroma_intra;
    if (chroma_format_idc <= 1) {
        c->h264_h_loop_filter_chroma = h_chroma_normal;
        c->h264_h_loop_filter_chroma_intra = h_chroma_intra;
    }
}

/* Runs the replaced filters and their C originals on random smooth pictures with steps at the edge, random alpha,
 * beta and tc0; returns how many results differed and logs the first few */
int ff_h264deblock_vmx_selftest(void)
{
    static __declspec(align(16)) uint8_t base[64 * 32], picC[64 * 32], picV[64 * 32];
    static const char *names[8] = { "v luma", "h luma", "v luma intra", "h luma intra", "v chroma", "h chroma",
                                    "v chroma intra", "h chroma intra" };
    H264DSPContext cc, cv;
    uint32_t seed = 777;
    int saved = ff_gfn_use_vmx, failures = 0, round, i, f;
    ff_gfn_use_vmx = 0;
    ff_h264dsp_init(&cc, 8, 1);
    ff_gfn_use_vmx = 1;
    ff_h264dsp_init(&cv, 8, 1);
    ff_gfn_use_vmx = saved;
    for (round = 0; round < 400; round++) {
        int stride = (round & 1) ? 64 : 32, value, spread;
        seed = seed * 1103515245u + 12345u;
        value = (int)((seed >> 16) & 255);
        spread = 1 + (int)((seed >> 8) & 15);
        for (i = 0; i < (int)sizeof(base); i++) {
            /* A gentle random walk, with a step every 4 columns and rows so the strong filters trigger too */
            seed = seed * 1103515245u + 12345u;
            value += (int)((seed >> 16) % (unsigned)(2 * spread + 1)) - spread;
            if ((i & 3) == 0 && ((seed >> 4) & 3) == 0)
                value += (int)((seed >> 6) & 31) - 16;
            value = av_clip_uint8(value);
            base[i] = (uint8_t)value;
        }
        for (f = 0; f < 8; f++) {
            int8_t tc0[4];
            int alpha, beta, x, y, offset;
            seed = seed * 1103515245u + 12345u;
            alpha = (int)((seed >> 16) & 255);
            beta = (int)((seed >> 8) % 19);
            for (i = 0; i < 4; i++) {
                seed = seed * 1103515245u + 12345u;
                tc0[i] = (int8_t)((int)((seed >> 16) % 15) - 1);
            }
            x = 4 + (int)((seed >> 4) & 3) * 4;    /* align 4 */
            if (f == 0 || f == 2)
                x = 16;                            /* align 16 */
            else if (f == 4 || f == 6)
                x = 8 + (int)((seed >> 6) & 1) * 8;    /* align 8 */
            y = 4 + (int)((seed >> 7) & 7);
            offset = y * stride + x;
            memcpy(picC, base, sizeof(base));
            memcpy(picV, base, sizeof(base));
            switch (f) {
            case 0: cc.h264_v_loop_filter_luma(picC + offset, stride, alpha, beta, tc0);
                    cv.h264_v_loop_filter_luma(picV + offset, stride, alpha, beta, tc0); break;
            case 1: cc.h264_h_loop_filter_luma(picC + offset, stride, alpha, beta, tc0);
                    cv.h264_h_loop_filter_luma(picV + offset, stride, alpha, beta, tc0); break;
            case 2: cc.h264_v_loop_filter_luma_intra(picC + offset, stride, alpha, beta);
                    cv.h264_v_loop_filter_luma_intra(picV + offset, stride, alpha, beta); break;
            case 3: cc.h264_h_loop_filter_luma_intra(picC + offset, stride, alpha, beta);
                    cv.h264_h_loop_filter_luma_intra(picV + offset, stride, alpha, beta); break;
            case 4: cc.h264_v_loop_filter_chroma(picC + offset, stride, alpha, beta, tc0);
                    cv.h264_v_loop_filter_chroma(picV + offset, stride, alpha, beta, tc0); break;
            case 5: cc.h264_h_loop_filter_chroma(picC + offset, stride, alpha, beta, tc0);
                    cv.h264_h_loop_filter_chroma(picV + offset, stride, alpha, beta, tc0); break;
            case 6: cc.h264_v_loop_filter_chroma_intra(picC + offset, stride, alpha, beta);
                    cv.h264_v_loop_filter_chroma_intra(picV + offset, stride, alpha, beta); break;
            default: cc.h264_h_loop_filter_chroma_intra(picC + offset, stride, alpha, beta);
                     cv.h264_h_loop_filter_chroma_intra(picV + offset, stride, alpha, beta); break;
            }
            if (memcmp(picC, picV, sizeof(picC))) {
                if (failures < 5) {
                    for (i = 0; picC[i] == picV[i]; i++)
                        ;
                    av_log(NULL, AV_LOG_ERROR, "VMX deblock test: %s differs from C (alpha %d beta %d tc0 %d %d %d %d, "
                           "stride %d, first at %+d)\n", names[f], alpha, beta, tc0[0], tc0[1], tc0[2], tc0[3], stride,
                           i - offset);
                }
                failures++;
            }
        }
    }
    return failures;
}
