/*
 * Memory prefetch for FFmpeg 1.2's motion compensation on the Xbox 360. h264.c asks for the reference picture rows a
 * few macroblocks ahead (prefetch_motion), but the generic version does nothing; the in-order Xenon core stalls on
 * every cache miss, so here each row is touched with dcbt.
 *
 * Compiled into avcodec by tools/build_ffmpeg.py; tools/xbmc360-h264-vmx.patch calls ff_videodsp_init_vmx.
 */
#include <xtl.h>
#include "libavcodec/videodsp.h"

extern int ff_gfn_use_vmx;    /* vmx/h264qpel_vmx.c */

static void prefetch_dcbt(uint8_t *mem, ptrdiff_t stride, int h)
{
    do {
        __dcbt(0, mem);
        mem += stride;
    } while (--h);
}

void ff_videodsp_init_vmx(VideoDSPContext *ctx, int bpc)
{
    if (ff_gfn_use_vmx)
        ctx->prefetch = prefetch_dcbt;
}
