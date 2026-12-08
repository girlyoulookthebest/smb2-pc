/* GC locked cache stand-in and avsystem's block allocator over it (DOL
 * avsystem.s init_loched_cache / g_something_with_locked_cache 0x80064E4C /
 * fn_80064FE0 / fn_800650C8).  Layout: pc_locked_cache.h. */
#include <stdint.h>
#include <string.h>
#include "pc_locked_cache.h"

void OSPanic(const char *file, int line, const char *msg, ...);

unsigned char pc_locked_cache[PC_LC_SIZE] __attribute__((aligned(32)));

/* lbl_8018FE70: one byte per 1 KB block; 0 = free, 0xFF / 1 = reserved by
 * init_loched_cache, n..1 = an allocated run of n blocks (first byte n).
 * Initial state = after init_loched_cache(1) (blocks 0-4 0xFF: the cursor
 * test is i * 0x400 <= 0x1000, so block 4 is taken too; 14-15 = 1) and
 * g_init_locked_cache_mtx_stack(0x20, 1) (0x600 bytes -> blocks 5-6). */
static unsigned char s_lcBlocks[16] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 2, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1,
};

_Static_assert(PC_LC_MTX_STACK == 5 * PC_LC_BLOCK, "matrix stack = blocks 5-6");
_Static_assert(PC_LC_MTX_DEPTH * 0x30 <= 2 * PC_LC_BLOCK, "matrix stack fits");

/* 0x80064E4C: first run of `n` free blocks.  Returns a u32 like the DOL
 * (main_loop.c / avdisp.c declare it so); pc_locked_cache is a static of the
 * exe, which is linked below 2 GiB (docs/x64.md). */
uint32_t g_something_with_locked_cache(int n)
{
    uint32_t count = (uint32_t)n;
    unsigned char *ret = NULL;
    int i;

    for (i = 0; i < 16; i++) {
        uint32_t left;
        int j;

        if (s_lcBlocks[i] != 0)
            continue;
        left = count - 1;
        for (j = i + 1; left != 0 && j < 16; j++, left--)
            if (s_lcBlocks[j] != 0)
                break;
        if (left != 0)
            continue;
        ret = pc_locked_cache + i * PC_LC_BLOCK;
        for (j = 0; (uint32_t)j < count; j++)
            s_lcBlocks[i + j] = (unsigned char)(count - j);
        break;
    }
    if (ret == NULL)
        OSPanic("avsystem.c", 155, "cannot allocate locked cache\n");
    return (uint32_t)(uintptr_t)ret;
}

/* 0x80064FE0: free the run that starts at p */
void fn_80064FE0(uint32_t p)
{
    int idx = (int)(p - (uint32_t)(uintptr_t)pc_locked_cache) / PC_LC_BLOCK;
    int n, i;

    if (idx < 0 || idx >= 16)
        return;     /* PC: not a locked-cache address (the DOL would index off the map) */
    n = s_lcBlocks[idx];
    if (n == 0 || n == 0xFF)
        return;
    for (i = 0; i < n && idx + i < 16; i++)
        s_lcBlocks[idx + i] = 0;
}

/* 0x800650C8: number of free blocks */
int fn_800650C8(void)
{
    int i, used = 0;

    for (i = 0; i < 16; i++)
        if (s_lcBlocks[i] != 0)
            used++;
    return 16 - used;
}

/* memcpy_lc.c 0x8006AE24: memset through the locked cache (DMA) on GC */
void g_something_with_locked_cache_2(void *dest, int value, uint32_t size)
{
    memset(dest, value, size);
}
