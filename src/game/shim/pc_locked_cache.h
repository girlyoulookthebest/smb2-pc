/* The GameCube's 16 KB locked L1 cache (0xE0000000 on GC) as one host
 * buffer.  0xE0000000 can't be mapped on 32-bit Windows (kernel half), so
 * every user of the region points into pc_locked_cache instead: mathutil's
 * data block and matrix stack, the block allocator of avsystem
 * (g_something_with_locked_cache / fn_80064FE0 / fn_800650C8, locked_cache.c)
 * and avdisp.c's LOCKED_CACHE (decomp, #ifndef __MWERKS__).
 *
 * Layout (GC: init_loched_cache(1), g_init_locked_cache_mtx_stack(0x20, 1),
 * main_loop init g_something_with_locked_cache(1), fn_8006ABF0):
 *   0x0000 mathutil data: mtxA 0x00, mtxB 0x30, (GC: mtxStack 0x90,
 *          mtxStackPtr 0x94, scratch 0x98.., avdisp's material colour
 *          scratch 0x98-0x9F, constants 0x198-0x1BF)
 *   0x01C0 graphics_info (GC only), 0x01E0 current_gx_settings (GC only;
 *          the port's gxcache.c keeps its own static)  -> blocks 0-4 used
 *   0x1400 mathutil matrix stack, 0x20 Mtx           -> blocks 5-6
 *   0x1C00 g_ord_tbl_stuff[0] (main_loop.c)           -> block 7
 *   0x2000 avdisp/memcpy_lc DMA scratch (fn_8006ABF0, all free blocks)
 *   0x3800 skinning DMA buffers (skin_model_vertices) -> blocks 14-15
 * The allocator works in 1 KB blocks; the map starts as the GC's does after
 * the two boot calls (blocks 0-4 and 14-15 reserved, 5-6 the matrix stack). */
#ifndef PC_LOCKED_CACHE_H
#define PC_LOCKED_CACHE_H

#define PC_LC_SIZE       0x4000
#define PC_LC_BLOCK      0x400
#define PC_LC_MATHUTIL   0x0000
#define PC_LC_MTX_STACK  0x1400
#define PC_LC_MTX_DEPTH  0x20
#define PC_LC_SKIN       0x3800

extern unsigned char pc_locked_cache[PC_LC_SIZE];

#endif
