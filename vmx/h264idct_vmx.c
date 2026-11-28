/*
 * H.264 inverse transforms (the 4x4 and 8x8 IDCT, with their DC-only shortcuts) for 8 bit 4:2:0 pictures with the
 * Xbox 360's VMX128 unit, a drop-in for FFmpeg 1.2's C version (h264idct_template.c).
 *
 * Both passes run in 16 bit lanes, as FFmpeg's own SIMD versions do. The standard requires every intermediate value
 * of a valid stream to fit 16 bits, so the output is bit for bit the same as C for every valid stream. The first pass
 * works on rows, which a halfword merge transposes into columns for the second. Pixels are read with lvlx and written
 * with element stores (stvewx) so nothing goes through memory twice: on Xenon a scalar load of something just stored
 * from a vector register (or the other way round) stalls for dozens of cycles.
 *
 * The 4:2:2 chroma, luma DC and chroma DC transforms stay in C: they're rare or tiny.
 *
 * Compiled into avcodec by tools/build_ffmpeg.py; ff_h264dsp_init_vmx (vmx/h264deblock_vmx.c) calls
 * ff_h264idct_init_vmx. C89 for the SDK's compiler: declarations first in each block.
 */
#include <xtl.h>
#include <string.h>
#include "libavutil/common.h"
#include "libavutil/log.h"
#include "libavcodec/h264dsp.h"

extern int ff_gfn_use_vmx;    /* vmx/h264qpel_vmx.c */

typedef __vector4 vec;

#define ADD(a, b) __vadduhm((a), (b))
#define SUB(a, b) __vsubuhm((a), (b))
#define SRA(a, n) __vsrah((a), (n))
#define HI(x) __vmrghb(zero, (x))

/* libavcodec/h264.h's table of where each 4x4 block's non-zero count sits in non_zero_count_cache */
static const uint8_t scan8[16 * 3 + 3] = {
    4 +  1 * 8, 5 +  1 * 8, 4 +  2 * 8, 5 +  2 * 8,
    6 +  1 * 8, 7 +  1 * 8, 6 +  2 * 8, 7 +  2 * 8,
    4 +  3 * 8, 5 +  3 * 8, 4 +  4 * 8, 5 +  4 * 8,
    6 +  3 * 8, 7 +  3 * 8, 6 +  4 * 8, 7 +  4 * 8,
    4 +  6 * 8, 5 +  6 * 8, 4 +  7 * 8, 5 +  7 * 8,
    6 +  6 * 8, 7 +  6 * 8, 6 +  7 * 8, 7 +  7 * 8,
    4 +  8 * 8, 5 +  8 * 8, 4 +  9 * 8, 5 +  9 * 8,
    6 +  8 * 8, 7 +  8 * 8, 6 +  9 * 8, 7 +  9 * 8,
    4 + 11 * 8, 5 + 11 * 8, 4 + 12 * 8, 5 + 12 * 8,
    6 + 11 * 8, 7 + 11 * 8, 6 + 12 * 8, 7 + 12 * 8,
    4 + 13 * 8, 5 + 13 * 8, 4 + 14 * 8, 5 + 14 * 8,
    6 + 13 * 8, 7 + 13 * 8, 6 + 14 * 8, 7 + 14 * 8,
    0 +  0 * 8, 0 +  5 * 8, 0 + 10 * 8
};

/* 32 in every halfword lane */
static __forceinline vec k32(void)
{
    return __vslh(__vspltish(1), __vspltish(5));
}

/* Adds res (halfwords 0-3) to the 4 pixels at p, clipping to 0-255. p is 4 byte aligned. */
static __forceinline void add_row4(uint8_t *p, vec res, vec zero)
{
    vec s = ADD(HI(__lvlx(p, 0)), res);
    vec b = __vpkshus(s, s);
    __stvewx(__vperm(b, b, __lvsr(p, 0)), p, 0);
}

/* The same for 8 pixels (halfwords 0-7). p is 8 byte aligned, so both words land in one 16 byte line. */
static __forceinline void add_row8(uint8_t *p, vec res, vec zero)
{
    vec s = ADD(HI(__lvlx(p, 0)), res);
    vec b = __vpkshus(s, s);
    b = __vperm(b, b, __lvsr(p, 0));
    __stvewx(b, p, 0);
    __stvewx(b, p, 4);
}

/* One 4 point pass over v[0..3], in place */
static __forceinline void idct4_1d(vec *v, vec one)
{
    vec z0 = ADD(v[0], v[2]);
    vec z1 = SUB(v[0], v[2]);
    vec z2 = SUB(SRA(v[1], one), v[3]);
    vec z3 = ADD(v[1], SRA(v[3], one));
    v[0] = ADD(z0, z3);
    v[1] = ADD(z1, z2);
    v[2] = SUB(z1, z2);
    v[3] = SUB(z0, z3);
}

static void idct_add_vmx(uint8_t *dst, int16_t *block, int stride)
{
    vec zero = __vzero(), one = __vspltish(1);
    vec b01 = __lvx(block, 0), b23 = __lvx(block, 16);
    vec v[4], m0, m1, c01, c23, six = __vspltish(6);
    /* Rows in halfwords 0-3; block[0] += 32 rounds the final >> 6 */
    v[0] = ADD(b01, __vsldoi(k32(), zero, 14));
    v[1] = __vsldoi(b01, b01, 8);
    v[2] = b23;
    v[3] = __vsldoi(b23, b23, 8);
    idct4_1d(v, one);
    /* Transpose: c01 holds columns 0 and 1, c23 columns 2 and 3 */
    m0 = __vmrghh(v[0], v[2]);
    m1 = __vmrghh(v[1], v[3]);
    c01 = __vmrghh(m0, m1);
    c23 = __vmrglh(m0, m1);
    v[0] = c01;
    v[1] = __vsldoi(c01, c01, 8);
    v[2] = c23;
    v[3] = __vsldoi(c23, c23, 8);
    idct4_1d(v, one);
    add_row4(dst, SRA(v[0], six), zero);
    add_row4(dst + stride, SRA(v[1], six), zero);
    add_row4(dst + 2 * stride, SRA(v[2], six), zero);
    add_row4(dst + 3 * stride, SRA(v[3], six), zero);
    __stvx(zero, block, 0);
    __stvx(zero, block, 16);
}

/* One 8 point pass over v[0..7], in place */
static __forceinline void idct8_1d(vec *v, vec one, vec two)
{
    vec a0 = ADD(v[0], v[4]);
    vec a2 = SUB(v[0], v[4]);
    vec a4 = SUB(SRA(v[2], one), v[6]);
    vec a6 = ADD(SRA(v[6], one), v[2]);
    vec b0 = ADD(a0, a6);
    vec b2 = ADD(a2, a4);
    vec b4 = SUB(a2, a4);
    vec b6 = SUB(a0, a6);
    vec a1 = SUB(SUB(SUB(v[5], v[3]), v[7]), SRA(v[7], one));
    vec a3 = SUB(SUB(ADD(v[1], v[7]), v[3]), SRA(v[3], one));
    vec a5 = ADD(ADD(SUB(v[7], v[1]), v[5]), SRA(v[5], one));
    vec a7 = ADD(ADD(ADD(v[3], v[5]), v[1]), SRA(v[1], one));
    vec b1 = ADD(SRA(a7, two), a1);
    vec b3 = ADD(a3, SRA(a5, two));
    vec b5 = SUB(SRA(a3, two), a5);
    vec b7 = SUB(a7, SRA(a1, two));
    v[0] = ADD(b0, b7);
    v[7] = SUB(b0, b7);
    v[1] = ADD(b2, b5);
    v[6] = SUB(b2, b5);
    v[2] = ADD(b4, b3);
    v[5] = SUB(b4, b3);
    v[3] = ADD(b6, b1);
    v[4] = SUB(b6, b1);
}

static void idct8_add_vmx(uint8_t *dst, int16_t *block, int stride)
{
    vec zero = __vzero(), one = __vspltish(1), two = __vspltish(2), six = __vspltish(6);
    vec v[8], a[8], b[8];
    int i;
    for (i = 0; i < 8; i++)
        v[i] = __lvx(block, 16 * i);
    v[0] = ADD(v[0], __vsldoi(k32(), zero, 14));
    idct8_1d(v, one, two);
    /* 8x8 halfword transpose in three rounds of merges */
    a[0] = __vmrghh(v[0], v[4]); a[1] = __vmrglh(v[0], v[4]);
    a[2] = __vmrghh(v[1], v[5]); a[3] = __vmrglh(v[1], v[5]);
    a[4] = __vmrghh(v[2], v[6]); a[5] = __vmrglh(v[2], v[6]);
    a[6] = __vmrghh(v[3], v[7]); a[7] = __vmrglh(v[3], v[7]);
    b[0] = __vmrghh(a[0], a[4]); b[1] = __vmrglh(a[0], a[4]);
    b[2] = __vmrghh(a[1], a[5]); b[3] = __vmrglh(a[1], a[5]);
    b[4] = __vmrghh(a[2], a[6]); b[5] = __vmrglh(a[2], a[6]);
    b[6] = __vmrghh(a[3], a[7]); b[7] = __vmrglh(a[3], a[7]);
    v[0] = __vmrghh(b[0], b[4]); v[1] = __vmrglh(b[0], b[4]);
    v[2] = __vmrghh(b[1], b[5]); v[3] = __vmrglh(b[1], b[5]);
    v[4] = __vmrghh(b[2], b[6]); v[5] = __vmrglh(b[2], b[6]);
    v[6] = __vmrghh(b[3], b[7]); v[7] = __vmrglh(b[3], b[7]);
    idct8_1d(v, one, two);
    for (i = 0; i < 8; i++) {
        add_row8(dst + i * stride, SRA(v[i], six), zero);
        __stvx(zero, block, 16 * i);
    }
}

/* All AC coefficients are 0: (block[0] + 32) >> 6 is added to every pixel. The DC is splat inside the vector unit
 * rather than read as a scalar, to avoid a load-hit-store. */
static __forceinline vec dc_value(int16_t *block)
{
    return SRA(ADD(__vsplth(__lvx(block, 0), 0), k32()), __vspltish(6));
}

static void idct_dc_add_vmx(uint8_t *dst, int16_t *block, int stride)
{
    vec zero = __vzero(), dc = dc_value(block);
    block[0] = 0;
    add_row4(dst, dc, zero);
    add_row4(dst + stride, dc, zero);
    add_row4(dst + 2 * stride, dc, zero);
    add_row4(dst + 3 * stride, dc, zero);
}

static void idct8_dc_add_vmx(uint8_t *dst, int16_t *block, int stride)
{
    vec zero = __vzero(), dc = dc_value(block);
    int i;
    block[0] = 0;
    for (i = 0; i < 8; i++)
        add_row8(dst + i * stride, dc, zero);
}

/* The loops over a macroblock's blocks, the same as C's but calling the VMX versions directly */
static void idct_add16_vmx(uint8_t *dst, const int *block_offset, int16_t *block, int stride,
                           const uint8_t nnzc[15 * 8])
{
    int i;
    for (i = 0; i < 16; i++) {
        int nnz = nnzc[scan8[i]];
        if (nnz) {
            if (nnz == 1 && block[i * 16])
                idct_dc_add_vmx(dst + block_offset[i], block + i * 16, stride);
            else
                idct_add_vmx(dst + block_offset[i], block + i * 16, stride);
        }
    }
}

static void idct_add16intra_vmx(uint8_t *dst, const int *block_offset, int16_t *block, int stride,
                                const uint8_t nnzc[15 * 8])
{
    int i;
    for (i = 0; i < 16; i++) {
        if (nnzc[scan8[i]])
            idct_add_vmx(dst + block_offset[i], block + i * 16, stride);
        else if (block[i * 16])
            idct_dc_add_vmx(dst + block_offset[i], block + i * 16, stride);
    }
}

static void idct8_add4_vmx(uint8_t *dst, const int *block_offset, int16_t *block, int stride,
                           const uint8_t nnzc[15 * 8])
{
    int i;
    for (i = 0; i < 16; i += 4) {
        int nnz = nnzc[scan8[i]];
        if (nnz) {
            if (nnz == 1 && block[i * 16])
                idct8_dc_add_vmx(dst + block_offset[i], block + i * 16, stride);
            else
                idct8_add_vmx(dst + block_offset[i], block + i * 16, stride);
        }
    }
}

static void idct_add8_vmx(uint8_t **dest, const int *block_offset, int16_t *block, int stride,
                          const uint8_t nnzc[15 * 8])
{
    int i, j;
    for (j = 1; j < 3; j++) {
        for (i = j * 16; i < j * 16 + 4; i++) {
            if (nnzc[scan8[i]])
                idct_add_vmx(dest[j - 1] + block_offset[i], block + i * 16, stride);
            else if (block[i * 16])
                idct_dc_add_vmx(dest[j - 1] + block_offset[i], block + i * 16, stride);
        }
    }
}

void ff_h264idct_init_vmx(H264DSPContext *c, const int chroma_format_idc)
{
    c->h264_idct_add = idct_add_vmx;
    c->h264_idct8_add = idct8_add_vmx;
    c->h264_idct_dc_add = idct_dc_add_vmx;
    c->h264_idct8_dc_add = idct8_dc_add_vmx;
    c->h264_idct_add16 = idct_add16_vmx;
    c->h264_idct8_add4 = idct8_add4_vmx;
    c->h264_idct_add16intra = idct_add16intra_vmx;
    if (chroma_format_idc <= 1)
        c->h264_idct_add8 = idct_add8_vmx;
}

/* Runs the four transforms and their C originals on random pictures and random sparse coefficients, small enough
 * that every intermediate fits 16 bits as in a valid stream; compares the pixels and that the block was cleared.
 * Returns how many results differed and logs the first few. */
int ff_h264idct_vmx_selftest(void)
{
    static __declspec(align(16)) uint8_t base[64 * 32], picC[64 * 32], picV[64 * 32];
    static __declspec(align(16)) int16_t coef[64], blockC[64], blockV[64];
    static const char *names[4] = { "4x4", "8x8", "4x4 DC", "8x8 DC" };
    H264DSPContext cc, cv;
    uint32_t seed = 4242;
    int saved = ff_gfn_use_vmx, failures = 0, round, i, f;
    ff_gfn_use_vmx = 0;
    ff_h264dsp_init(&cc, 8, 1);
    ff_gfn_use_vmx = 1;
    ff_h264dsp_init(&cv, 8, 1);
    ff_gfn_use_vmx = saved;
    for (round = 0; round < 2000; round++) {
        int stride = (round & 1) ? 64 : 32, x, y, offset, size, density, range;
        for (i = 0; i < (int)sizeof(base); i++) {
            seed = seed * 1103515245u + 12345u;
            base[i] = (uint8_t)(seed >> 16);
        }
        seed = seed * 1103515245u + 12345u;
        f = (int)((seed >> 16) & 3);
        size = (f & 1) ? 64 : 16;
        density = 1 + (int)((seed >> 4) & 7);      /* 1 in density coefficients is non-zero */
        range = (seed >> 8) & 1 ? 300 : 40;         /* 300 keeps the 8x8's intermediates inside 16 bits */
        memset(coef, 0, sizeof(coef));
        for (i = 0; i < size; i++) {
            seed = seed * 1103515245u + 12345u;
            if ((int)((seed >> 20) % (unsigned)density) == 0)
                coef[i] = (int16_t)((int)((seed >> 8) % (unsigned)(2 * range + 1)) - range);
        }
        if (f >= 2) {    /* DC only, which can be larger */
            seed = seed * 1103515245u + 12345u;
            memset(coef, 0, sizeof(coef));
            coef[0] = (int16_t)((int)((seed >> 8) % 8001u) - 4000);
        }
        seed = seed * 1103515245u + 12345u;
        x = (int)((seed >> 16) % (unsigned)((stride - 8) / 4)) * 4;
        if (f & 1)
            x &= ~7;    /* the 8x8s are 8 byte aligned */
        y = (int)((seed >> 8) % 24u);
        offset = y * stride + x;
        memcpy(picC, base, sizeof(base));
        memcpy(picV, base, sizeof(base));
        memcpy(blockC, coef, sizeof(coef));
        memcpy(blockV, coef, sizeof(coef));
        switch (f) {
        case 0: cc.h264_idct_add(picC + offset, blockC, stride);
                cv.h264_idct_add(picV + offset, blockV, stride); break;
        case 1: cc.h264_idct8_add(picC + offset, blockC, stride);
                cv.h264_idct8_add(picV + offset, blockV, stride); break;
        case 2: cc.h264_idct_dc_add(picC + offset, blockC, stride);
                cv.h264_idct_dc_add(picV + offset, blockV, stride); break;
        default: cc.h264_idct8_dc_add(picC + offset, blockC, stride);
                 cv.h264_idct8_dc_add(picV + offset, blockV, stride); break;
        }
        if (memcmp(picC, picV, sizeof(picC)) || memcmp(blockC, blockV, sizeof(blockC))) {
            if (failures < 5) {
                for (i = 0; i < (int)sizeof(picC) && picC[i] == picV[i]; i++)
                    ;
                av_log(NULL, AV_LOG_ERROR, "VMX IDCT test: %s differs from C (stride %d, first pixel at %+d, %s)\n",
                       names[f], stride, i - offset,
                       memcmp(blockC, blockV, sizeof(blockC)) ? "block not cleared the same" : "block cleared");
            }
            failures++;
        }
    }
    return failures;
}
