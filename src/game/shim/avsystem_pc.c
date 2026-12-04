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
