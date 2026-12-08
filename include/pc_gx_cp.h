/* GX command processor of the PC renderer (src/render/gx_core.c, "GX command
 * processor" block): vertex descriptor / attribute format / array state,
 * GXCallDisplayList, display list recording and the typed write-gather FIFO
 * sinks that stand in for stores to 0xCC008000.  docs/d3d12.md section 2.
 *
 * FIFO sink contract (what C versions of the game's direct FIFO writers use):
 *  - one call per hardware store, with the store's width and the value as
 *    the CPU holds it (native byte order): pc_gx_fifo_u8(0x10),
 *    pc_gx_fifo_u32(header), pc_gx_fifo_f32(m[0][0]) ...  The sink turns it
 *    into the big-endian bytes the GC FIFO carries, so a 32-bit store of an
 *    RGBA8 colour is pc_gx_fifo_u32(r << 24 | g << 16 | b << 8 | a) and two
 *    s16 components stored as one word are pc_gx_fifo_u32(s0 << 16 | (u16)s1).
 *  - the byte stream is decoded exactly like a display list: 0x08 CP, 0x10 XF,
 *    0x20-0x38 indexed XF, 0x40 call display list (u32 address, u32 size),
 *    0x48, 0x61 BP, 0x80-0xBF draws (u16 count, then the vertices in the
 *    layout of the CURRENT vertex descriptor and the format's VAT).
 *  - between GXBeginDisplayList and GXEndDisplayList the bytes are appended
 *    to the list instead (GC byte order), as is a GXCallDisplayList.
 *  - addresses (0x40, CP array bases) are host addresses; GC RAM is mapped at
 *    0x80000000, so GC and host addresses agree (x64: must be below 4 GiB). */
#ifndef PC_GX_CP_H
#define PC_GX_CP_H

#include <stdint.h>

void pc_gx_fifo_u8(uint8_t v);
void pc_gx_fifo_s8(int8_t v);
void pc_gx_fifo_u16(uint16_t v);
void pc_gx_fifo_s16(int16_t v);
void pc_gx_fifo_u32(uint32_t v);
void pc_gx_fifo_f32(float v);

/* TEST-ONLY hook (dl_selftest.c): reproduces the removed avdisp shim's
 * material model so its old interpreter can be compared bit for bit with the
 * command processor (the original avdisp.c does the material colour with
 * lighting channels / TEV and never sets it).  While set, the vertices of
 * GXCallDisplayList and FIFO draws get:
 *  - no texture coordinates if drop_tex (the shim's untextured shapes),
 *  - mat_rgba as their colour when the vertex format has no CLR0 and
 *    use_mat is set,
 *  - their colour (CLR0 or mat_rgba) passed through color() if non-NULL
 *    (the shim's CPU post multiply/add colour).
 * Immediate-mode (GXPosition3f32 ...) vertices are never affected. */
typedef struct PcGxVtxHook {
    int drop_tex;
    int use_mat;
    uint8_t mat_rgba[4];
    void (*color)(uint8_t rgba[4]);
} PcGxVtxHook;
void pc_gx_set_vtx_hook(const PcGxVtxHook *hook);   /* NULL = off */

/* Self-tests: while a capture callback is set, every batch the core would
 * draw is handed to it instead of the GPU (16 floats per vertex: pos 0-2,
 * nrm 3-5, colour 6-9, tex0 10-11, tex1 12-13, tex2 14-15). */
typedef struct PcGxCapDraw {
    int prim;           /* GX primitive opcode (0x80 .. 0xB8) */
    int nverts;
    int mtx_idx;        /* current position matrix id */
    int has_tc;         /* TEX0 was streamed */
    const float *v;
} PcGxCapDraw;
void pc_gx_capture(void (*cb)(const PcGxCapDraw *d));
int pc_gx_cp_selftest(void);   /* XF/BP/CP decoding unit test; 0 = pass */

/* Run at every gx_start_new_frame (the DOL's gx_start_new_frame calls
 * g_set_gx_vtx_formats there); set by main.c. */
extern void (*pc_gx_frame_start_hook)(void);

#endif
