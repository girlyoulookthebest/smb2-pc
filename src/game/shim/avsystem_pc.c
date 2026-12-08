/* avsystem (main.dol 0x80064914-0x80065984, not decompiled yet): the file and
 * heap function-pointer table that the decomp's src/dol/avload.c loads GMA/TPL
 * files through.  Only the table and its setters (asm 0x800658C8-0x80065980)
 * are needed by the port: fn_800694F4 installs the defaults (avload's DVD and
 * OS-heap wrappers), avdisp_wrap.c the REL's file_* and current-heap ones. */
#include "shim.h"

typedef struct DVDFileInfo DVDFileInfo;

DVDFileInfo *(*g_get_some_dvd_info_func_ptr)(void);
int (*g_some_dvd_open_func_ptr)(char *name, DVDFileInfo *info);
u32 (*g_get_dvd_file_size_func_ptr)(DVDFileInfo *info);
int (*g_read_file_with_dvd_prio2_func_ptr)(DVDFileInfo *info, void *buf, u32 size, u32 offset);
int (*g_some_dvd_close_func_ptr)(DVDFileInfo *info);
void (*g_some_empty_function_func_ptr)(DVDFileInfo *info);
void *(*os_alloc_from_heap_func_ptr)(u32 size);
void (*os_free_to_heap_func_ptr)(void *ptr);

/* avload.c */
DVDFileInfo *g_get_some_dvd_file_info(void);
int dvd_open_wrapper(char *name, DVDFileInfo *info);
u32 fn_80066230(DVDFileInfo *info);
int dvd_read_with_prio2(DVDFileInfo *info, void *buf, u32 size, u32 offset);
int dvd_close_wrapper(DVDFileInfo *info);
void fn_8006627C(DVDFileInfo *info);
void *os_alloc_from_heap_wrapper(u32 size);
void os_free_to_heap_wrapper(void *ptr);

/* 0x800658C8: { get file info, open, size, read, close, after-close } */
void g_set_some_func_ptrs2(void **funcs)
{
    g_get_some_dvd_info_func_ptr = (DVDFileInfo *(*)(void))funcs[0];
    g_some_dvd_open_func_ptr = (int (*)(char *, DVDFileInfo *))funcs[1];
    g_get_dvd_file_size_func_ptr = (u32 (*)(DVDFileInfo *))funcs[2];
    g_read_file_with_dvd_prio2_func_ptr = (int (*)(DVDFileInfo *, void *, u32, u32))funcs[3];
    g_some_dvd_close_func_ptr = (int (*)(DVDFileInfo *))funcs[4];
    g_some_empty_function_func_ptr = (void (*)(DVDFileInfo *))funcs[5];
}

/* 0x800658FC */
void g_set_some_dvd_func_ptrs(void)
{
    g_get_some_dvd_info_func_ptr = g_get_some_dvd_file_info;
    g_some_dvd_open_func_ptr = dvd_open_wrapper;
    g_get_dvd_file_size_func_ptr = fn_80066230;
    g_read_file_with_dvd_prio2_func_ptr = dvd_read_with_prio2;
    g_some_dvd_close_func_ptr = dvd_close_wrapper;
    g_some_empty_function_func_ptr = fn_8006627C;
}

/* 0x80065948 / 0x80065958: set, return the previous one */
void *set_alloc_from_heap_func_ptr(void *(*func)(u32))
{
    void *old = (void *)os_alloc_from_heap_func_ptr;

    os_alloc_from_heap_func_ptr = func;
    return old;
}

void *set_free_to_heap_func_ptr(void (*func)(void *))
{
    void *old = (void *)os_free_to_heap_func_ptr;

    os_free_to_heap_func_ptr = func;
    return old;
}

/* 0x80065968 */
void reset_heap_alloc_func_ptrs(void)
{
    os_alloc_from_heap_func_ptr = os_alloc_from_heap_wrapper;
    os_free_to_heap_func_ptr = os_free_to_heap_wrapper;
}

/* 0x80064C68 g_set_gx_vtx_formats (avsystem.s; called by g_init_console_gx
 * 0x80064950 and by gx_start_new_frame 0x800649FC every frame): clear the
 * vertex descriptor, forget gxutil's cached one, and set the game's vertex
 * formats from the table lbl_80143FA0 (main.dol .data, 0x1B0 bytes,
 * GXVtxAttrFmtList entries {attr, cnt, type, frac}, GX_VA_NULL-terminated):
 *   VTXFMT0 (+0x000): f32 POS XYZ, NRM XYZ, CLR0 RGBA8, TEX0-7 ST
 *   VTXFMT1 (+0x0C0): s16 POS frac 13, s16 NRM frac 14, CLR0 RGBA8,
 *                     s16 TEX0-2 frac 13, f32 TEX3-7 (16-bit GMA models)
 *   VTXFMT7 (+0x180): f32 POS XYZ, f32 TEX0 ST */
struct PcVtxAttrFmt { int attr, cnt, type; u8 frac; };   /* GXVtxAttrFmtList */
void GXClearVtxDesc(void);
void GXSetVtxAttrFmtv(int fmt, const struct PcVtxAttrFmt *list);
void g_zero_something(void);   /* gxutil.c */

static const struct PcVtxAttrFmt s_vtxFmt0[] = {   /* 0x80143FA0 */
    {9, 1, 4, 0}, {10, 0, 4, 0}, {11, 1, 5, 0}, {13, 1, 4, 0}, {14, 1, 4, 0},
    {15, 1, 4, 0}, {16, 1, 4, 0}, {17, 1, 4, 0}, {18, 1, 4, 0}, {19, 1, 4, 0},
    {20, 1, 4, 0}, {255, 1, 4, 0},
};
static const struct PcVtxAttrFmt s_vtxFmt1[] = {   /* 0x80144060 */
    {9, 1, 3, 13}, {10, 0, 3, 14}, {11, 1, 5, 0}, {13, 1, 3, 13}, {14, 1, 3, 13},
    {15, 1, 3, 13}, {16, 1, 4, 0}, {17, 1, 4, 0}, {18, 1, 4, 0}, {19, 1, 4, 0},
    {20, 1, 4, 0}, {255, 1, 4, 0},
};
static const struct PcVtxAttrFmt s_vtxFmt7[] = {   /* 0x80144120 */
    {9, 1, 4, 0}, {13, 1, 4, 0}, {255, 1, 4, 0},
};

void g_set_gx_vtx_formats(void)
{
    GXClearVtxDesc();
    g_zero_something();
    GXSetVtxAttrFmtv(0, s_vtxFmt0);
    GXSetVtxAttrFmtv(1, s_vtxFmt1);
    GXSetVtxAttrFmtv(7, s_vtxFmt7);
}
