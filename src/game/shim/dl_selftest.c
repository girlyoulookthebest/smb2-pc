/* SMB2_DL_SELFTEST=1: GX command processor self-test (main.c runs it at the
 * DOL init point and exits with its result).
 *
 *  1. gx_core's XF/BP/CP unit test (pc_gx_cp_selftest).
 *  2. Every display list of every GMA on the disc (static models: lists 0/1
 *     and the extra lists 2/3, f32 and 16-bit formats, stitched models with
 *     GX_VA_PNMTXIDX) drawn by the decomp's avdisp.c path (vertex descriptor
 *     from vtxAttrs, g_write_to_gfx_fifos, test vertex hook) and by a copy of the old
 *     shim interpreter (parse_disp_list of the removed avdisp_shim.c), both
 *     into gx_core's recording sink; the vertex streams must be bit-identical
 *     (primitive, count, matrix, every vertex float).
 *  3. Every list of every deformable (SKIN / EFFECTIVE) model drawn through
 *     the FIFO strip writers (C versions of write_strips_f32/s16) and through
 *     copies of the old emitters (emit_indexed_f32/s16): identical except
 *     TEX1/TEX2, which the old emitters dropped (docs/avdisp.md D4; counted
 *     separately); and recorded into a display list + replayed == direct.
 * Each list is drawn twice: textured with raw colours, and untextured with
 * a CPU post multiply/add colour (the shim's two colour paths). */
#include "shim.h"
#include "file.h"
#include "gx.h"
#include "pc_gx_cp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pc_swap_gma(void *gmaFileData);
u32 OSGetArenaLo(void);
u32 OSGetArenaHi(void);
s32 DVDOpenDir(char *path, void *dir);
s32 DVDReadDir(void *dir, void *entry);
s32 DVDOpen(char *path, struct DiscFileInfo *fi);
s32 DVDClose(struct DiscFileInfo *fi);
s32 DVDReadPrio(struct DiscFileInfo *fi, void *addr, s32 length, s32 offset, s32 prio);
void load_gx_pos_nrm_mtx(Mtx mtx, int id);
void avdisp_set_post_mult_color(float r, float g, float b, float a);
void avdisp_set_post_add_color(float r, float g, float b, float a);
void GXLoadPosMtxImm(Mtx mtx, int id);
void GXLoadNrmMtxImm(Mtx mtx, int id);
void GXSetCurrentMtx(int id);
void gx_texcoord_n2f32(int n, float s, float t);
/* The "new" side of the comparison: the decomp's avdisp.c FIFO writers
 * (g_write_to_gfx_fifos, write_strips_f32/s16) with the vertex descriptor set
 * as avdisp_draw_*_shape does.  The reference is the old shim interpreter,
 * whose material model was "vertex colour x texture" + a CPU post colour; the
 * test-only vertex hook (pc_gx_set_vtx_hook) gives the new side the same
 * colours so the geometry can be compared bit for bit. */
void g_something_with_GX_vtx_desc(u32 attrs);
void g_write_to_gfx_fifos(void *list, u32 size);
void write_strips_f32(u32 vtxAttrs, u8 *vtxBase, u32 *indices, u32 count);
void write_strips_s16(u32 vtxAttrs, u8 *vtxBase, u16 *indices, u32 count);
void GXBeginDisplayList(void *list, u32 size);
u32 GXEndDisplayList(void);
static u8 post_color_u8(float c, int i);
static void hook_post_color(u8 *c)
{
    int i;
    for (i = 0; i < 4; i++)
        c[i] = post_color_u8((float)c[i], i);
}
static void test_hook_begin(PcGxVtxHook *h, int useVtxColor, const u8 *rgba, int textured,
                            int postInTev)
{
    h->drop_tex = !textured;
    h->use_mat = !useVtxColor;
    memcpy(h->mat_rgba, rgba, 4);
    h->color = postInTev ? 0 : hook_post_color;
    pc_gx_set_vtx_hook(h);
}
static void pc_avdisp_test_list(const u8 *dl, u32 size, u32 vtxAttrs, int useVtxColor,
                                const u8 *rgba, int textured, int postInTev)
{
    PcGxVtxHook h;

    g_something_with_GX_vtx_desc(vtxAttrs);
    test_hook_begin(&h, useVtxColor, rgba, textured, postInTev);
    g_write_to_gfx_fifos((void *)dl, size);
    pc_gx_set_vtx_hook(0);
}
static void pc_avdisp_test_deform(const u8 *stream, u32 entries, const u8 *vtxBase,
                                  u32 vtxAttrs, int fmt16, int useVtxColor,
                                  const u8 *rgba, int textured, int postInTev,
                                  void *rec, u32 recCap)
{
    PcGxVtxHook h;

    g_something_with_GX_vtx_desc(vtxAttrs);
    test_hook_begin(&h, useVtxColor, rgba, textured, postInTev);
    if (rec)
        GXBeginDisplayList(rec, recCap);
    if (fmt16)
        write_strips_s16(vtxAttrs, (u8 *)vtxBase, (u16 *)stream, entries);
    else
        write_strips_f32(vtxAttrs, (u8 *)vtxBase, (u32 *)stream, entries);
    if (rec)
        g_write_to_gfx_fifos(rec, GXEndDisplayList());
    pc_gx_set_vtx_hook(0);
}

/* ---- recording sink ---- */

typedef struct { u32 *w; size_t n, cap; } Rec;
static Rec *s_rec;

static void rec_put(Rec *r, u32 v)
{
    if (r->n == r->cap) {
        r->cap = r->cap ? r->cap * 2 : 4096;
        r->w = realloc(r->w, r->cap * sizeof(u32));
    }
    r->w[r->n++] = v;
}

static void cap_cb(const PcGxCapDraw *d)
{
    int i;
    if (!s_rec)
        return;
    rec_put(s_rec, (u32)d->prim & 0xF8);   /* the old emitters passed 0x99 */
    rec_put(s_rec, (u32)d->nverts);
    rec_put(s_rec, (u32)d->mtx_idx);
    rec_put(s_rec, (u32)d->has_tc);
    for (i = 0; i < d->nverts * 16; i++) {
        u32 v;
        memcpy(&v, &d->v[i], 4);
        rec_put(s_rec, v);
    }
}

/* ---- the old shim code (avdisp_shim.c before the GX decoder) ---- */

static float s_ref_slot[10][12];
static float s_ref_mult[4] = {1, 1, 1, 1}, s_ref_add[4];
static int s_ref_post_in_tev;

static u16 rd_u16(const u8 *p) { return (u16)((p[0] << 8) | p[1]); }
static s16 rd_s16(const u8 *p) { return (s16)((p[0] << 8) | p[1]); }
static float rd_f32(const u8 *p)
{
    union { u32 u; float f; } v;
    v.u = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
    return v.f;
}
#define POS_S16_SCALE (1.0f / 8192.0f)
#define NRM_S16_SCALE (1.0f / 16384.0f)
#define TEX_S16_SCALE (1.0f / 8192.0f)

struct DrawColor { int useVtxColor; u8 r, g, b, a; };

static u8 post_color_u8(float c, int i)
{
    float v = c * s_ref_mult[i] + s_ref_add[i] * 255.0f;
    if (v <= 0.0f)
        return 0;
    if (v >= 255.0f)
        return 255;
    return (u8)v;
}

static void emit_color(u32 r, u32 g, u32 b, u32 a)
{
    if (s_ref_post_in_tev) {
        GXColor4u8((u8)r, (u8)g, (u8)b, (u8)a);
        return;
    }
    GXColor4u8(post_color_u8((float)r, 0), post_color_u8((float)g, 1),
               post_color_u8((float)b, 2), post_color_u8((float)a, 3));
}

/* s_multi_tc is taken as 1: the old interpreter then streamed TEX1/TEX2 */
static void ref_parse_disp_list(const u8 *dl, u32 size, u32 vtxAttrs,
                                const struct DrawColor *col, int emitTex)
{
    const u8 *p = dl;
    const u8 *end = dl + size;
    int usePnMtx = (vtxAttrs & 1u) != 0;
    const float *vm = s_ref_slot[0];

    if (usePnMtx) {
        static const Mtx s_id_mtx = {
            { 1.0f, 0.0f, 0.0f, 0.0f },
            { 0.0f, 1.0f, 0.0f, 0.0f },
            { 0.0f, 0.0f, 1.0f, 0.0f },
        };
        GXLoadPosMtxImm((void *)s_id_mtx, 30);
        GXLoadNrmMtxImm((void *)s_id_mtx, 30);
        GXSetCurrentMtx(30);
    }
    while (p < end) {
        u8 op = *p++;
        u32 prim, fmt, count, v, bit;
        int s16fmt;

        if (op == 0)
            continue;
        prim = op & 0xF8;
        fmt = op & 0x07;
        if (prim < 0x80 || prim > 0xB8) {
            fprintf(stderr, "ref: bad GX opcode %02x in display list\n", op);
            return;
        }
        if (p + 2 > end)
            return;
        count = rd_u16(p);
        p += 2;
        s16fmt = (fmt == 1);
        GXBegin((int)prim, (int)fmt, (u16)count);
        for (v = 0; v < count && p < end; v++) {
            for (bit = 0; bit <= 20; bit++) {
                if (!(vtxAttrs & (1u << bit)))
                    continue;
                if (bit == 0) {
                    u32 slot = *p / 3;
                    if (slot < 10)
                        vm = s_ref_slot[slot];
                    p += 1;
                } else if (bit <= 8) {
                    p += 1;
                } else if (bit == 9) {
                    float x, y, z;
                    if (s16fmt) {
                        x = rd_s16(p) * POS_S16_SCALE;
                        y = rd_s16(p + 2) * POS_S16_SCALE;
                        z = rd_s16(p + 4) * POS_S16_SCALE;
                        p += 6;
                    } else {
                        x = rd_f32(p);
                        y = rd_f32(p + 4);
                        z = rd_f32(p + 8);
                        p += 12;
                    }
                    if (usePnMtx) {
                        float tx = vm[0] * x + vm[1] * y + vm[2]  * z + vm[3];
                        float ty = vm[4] * x + vm[5] * y + vm[6]  * z + vm[7];
                        float tz = vm[8] * x + vm[9] * y + vm[10] * z + vm[11];
                        x = tx;
                        y = ty;
                        z = tz;
                    }
                    GXPosition3f32(x, y, z);
                } else if (bit == 10) {
                    float x, y, z;
                    if (s16fmt) {
                        x = rd_s16(p) * NRM_S16_SCALE;
                        y = rd_s16(p + 2) * NRM_S16_SCALE;
                        z = rd_s16(p + 4) * NRM_S16_SCALE;
                        p += 6;
                    } else {
                        x = rd_f32(p);
                        y = rd_f32(p + 4);
                        z = rd_f32(p + 8);
                        p += 12;
                    }
                    if (usePnMtx) {
                        float tx = vm[0] * x + vm[1] * y + vm[2]  * z;
                        float ty = vm[4] * x + vm[5] * y + vm[6]  * z;
                        float tz = vm[8] * x + vm[9] * y + vm[10] * z;
                        x = tx;
                        y = ty;
                        z = tz;
                    }
                    GXNormal3f32(x, y, z);
                } else if (bit == 11) {
                    emit_color(p[0], p[1], p[2], p[3]);
                    p += 4;
                } else if (bit == 12) {
                    p += 4;
                } else {
                    float s, t;
                    int tex16 = s16fmt && bit <= 15;
                    if (tex16) {
                        s = rd_s16(p) * TEX_S16_SCALE;
                        t = rd_s16(p + 2) * TEX_S16_SCALE;
                        p += 4;
                    } else {
                        s = rd_f32(p);
                        t = rd_f32(p + 4);
                        p += 8;
                    }
                    if (bit == 13 && emitTex)
                        GXTexCoord2f32(s, t);
                    else if (emitTex && bit <= 15)
                        gx_texcoord_n2f32((int)bit - 13, s, t);
                }
            }
            if (!col->useVtxColor)
                emit_color(col->r, col->g, col->b, col->a);
        }
        GXEnd();
    }
    if (usePnMtx)
        GXSetCurrentMtx(0);
}

static void ref_emit_indexed_f32(const u32 *w, u32 entries, const u8 *vtxBase,
                                 u32 vtxAttrs, const struct DrawColor *col, int textured)
{
    const u32 *end = w + entries;
    int emitTex = textured && (vtxAttrs & (1u << 13));

    while (w < end) {
        u32 count = *w++;
        u32 v;
        if (count == 0 || count > (u32)(end - w))
            return;
        GXBegin(0x98, 0, (u16)count);
        for (v = 0; v < count; v++) {
            const float *p = (const float *)(vtxBase + *w++);
            GXPosition3f32(p[0], p[1], p[2]);
            GXNormal3f32(p[3], p[4], p[5]);
            if (emitTex)
                GXTexCoord2f32(p[6], p[7]);
            if (col->useVtxColor) {
                const u8 *c = (const u8 *)p + 0x30;
                emit_color(c[0], c[1], c[2], c[3]);
            } else {
                emit_color(col->r, col->g, col->b, col->a);
            }
        }
        GXEnd();
    }
}

#define N16(p) (*(const s16 *)(p))   /* native after the load-time swap */
static void ref_emit_indexed_s16(const u8 *stream, u32 entries, const u8 *vtxBase,
                                 u32 vtxAttrs, const struct DrawColor *col, int textured)
{
    const u8 *p = stream;
    const u8 *end = stream + entries * 2;
    int emitTex = textured && (vtxAttrs & (1u << 13));

    while (p < end) {
        u32 count = *(const u16 *)p;
        u32 v;
        p += 2;
        if (count == 0 || count * 2 > (u32)(end - p))
            return;
        GXBegin(0x99, 1, (u16)count);
        for (v = 0; v < count; v++) {
            const u8 *vp = vtxBase + *(const u16 *)p;
            p += 2;
            GXPosition3f32(N16(vp + 0x0) * POS_S16_SCALE,
                           N16(vp + 0x2) * POS_S16_SCALE,
                           N16(vp + 0x4) * POS_S16_SCALE);
            GXNormal3f32(N16(vp + 0x6) * NRM_S16_SCALE,
                         N16(vp + 0x8) * NRM_S16_SCALE,
                         N16(vp + 0xA) * NRM_S16_SCALE);
            if (emitTex)
                GXTexCoord2f32(N16(vp + 0xC) * TEX_S16_SCALE,
                               N16(vp + 0xE) * TEX_S16_SCALE);
            if (col->useVtxColor)
                emit_color(vp[0x18], vp[0x19], vp[0x1A], vp[0x1B]);
            else
                emit_color(col->r, col->g, col->b, col->a);
        }
        GXEnd();
    }
}

/* ---- comparison ---- */

static struct {
    int files, models, smodels, dmodels, shapes, dshapes, lists, dlists;
    long long verts, dverts;
    int mism, dmism, recmism, tex12;
    long long tex12verts;
    int pnmtx_lists, s16_lists, extra_lists, texn_lists;
} S;
static const char *s_file, *s_model;
static int s_shape, s_list;

static void dump_diff(const Rec *a, const Rec *b, const char *what)
{
    size_t i, n = a->n < b->n ? a->n : b->n;
    for (i = 0; i < n && a->w[i] == b->w[i]; i++)
        ;
    fprintf(stderr, "[dl selftest] MISMATCH %s: %s %s shape %d list %d: words %u vs %u, "
            "first difference at word %u (%08x vs %08x)\n", what, s_file, s_model,
            s_shape, s_list, (unsigned)a->n, (unsigned)b->n, (unsigned)i,
            i < a->n ? (unsigned)a->w[i] : 0u, i < b->n ? (unsigned)b->w[i] : 0u);
}

/* compare; mask_tex12: ignore vertex floats 12-15 and count their diffs */
static int rec_cmp(const Rec *a, const Rec *b, int mask_tex12, long long *tex12)
{
    size_t i = 0;
    if (a->n != b->n)
        return 1;
    if (!mask_tex12)
        return memcmp(a->w, b->w, a->n * sizeof(u32)) != 0;
    while (i < a->n) {
        u32 nv = a->w[i + 1], v;
        if (memcmp(&a->w[i], &b->w[i], 4 * sizeof(u32)) != 0)
            return 1;
        i += 4;
        for (v = 0; v < nv; v++, i += 16) {
            if (memcmp(&a->w[i], &b->w[i], 12 * sizeof(u32)) != 0)
                return 1;
            if (memcmp(&a->w[i + 12], &b->w[i + 12], 4 * sizeof(u32)) != 0)
                (*tex12)++;
        }
    }
    return 0;
}

static Rec s_ra, s_rb, s_rc;

static const float s_post_mult[4] = {0.5f, 0.75f, 1.25f, 0.9f};
static const float s_post_add[4] = {0.1f, 0.0f, 0.2f, 0.05f};

static void set_variant(int var)
{
    if (var == 0) {
        avdisp_set_post_mult_color(1, 1, 1, 1);
        avdisp_set_post_add_color(0, 0, 0, 0);
        memcpy(s_ref_mult, (float[4]){1, 1, 1, 1}, sizeof s_ref_mult);
        memset(s_ref_add, 0, sizeof s_ref_add);
    } else {
        avdisp_set_post_mult_color(s_post_mult[0], s_post_mult[1], s_post_mult[2], s_post_mult[3]);
        avdisp_set_post_add_color(s_post_add[0], s_post_add[1], s_post_add[2], s_post_add[3]);
        memcpy(s_ref_mult, s_post_mult, sizeof s_ref_mult);
        memcpy(s_ref_add, s_post_add, sizeof s_ref_add);
    }
    s_ref_post_in_tev = var == 0;
}

static void test_list(const u8 *dl, u32 size, u32 vtxAttrs, const u8 *rgba)
{
    int var;
    struct DrawColor col;

    col.useVtxColor = (vtxAttrs & (1 << 11)) != 0;
    col.r = rgba[0]; col.g = rgba[1]; col.b = rgba[2]; col.a = rgba[3];
    S.lists++;
    if (vtxAttrs & 1)
        S.pnmtx_lists++;
    if (vtxAttrs & (3u << 14))
        S.texn_lists++;
    for (var = 0; var < 2; var++) {
        set_variant(var);
        s_ra.n = s_rb.n = 0;
        s_rec = &s_ra;
        ref_parse_disp_list(dl, size, vtxAttrs, &col, var == 0);
        pc_gx_capture(cap_cb);   /* flush (GXEnd is empty in gx.h) */
        s_rec = &s_rb;
        pc_avdisp_test_list(dl, size, vtxAttrs, col.useVtxColor, rgba, var == 0, var == 0);
        pc_gx_capture(cap_cb);
        s_rec = NULL;
        if (rec_cmp(&s_ra, &s_rb, 0, NULL)) {
            if (S.mism < 20)
                dump_diff(&s_ra, &s_rb, var == 0 ? "display list" : "display list (post colour)");
            S.mism++;
        }
        if (var == 0) {
            size_t i = 0;
            while (i < s_ra.n) {
                S.verts += s_ra.w[i + 1];
                i += 4 + 16 * s_ra.w[i + 1];
            }
        }
    }
}

static void test_deform_list(const u8 *stream, u32 entries, const u8 *vtxBase,
                             u32 vtxAttrs, int fmt16, const u8 *rgba, u8 *recBuf, u32 recCap)
{
    int var;
    struct DrawColor col;

    col.useVtxColor = (vtxAttrs & (1u << (fmt16 ? 12 : 11))) != 0;
    col.r = rgba[0]; col.g = rgba[1]; col.b = rgba[2]; col.a = rgba[3];
    S.dlists++;
    if (fmt16 && entries && *(const u16 *)stream > entries)
        fprintf(stderr, "[dl selftest] %s %s shape %d list %d: 16-bit stream starts with "
                "count %u > %u entries\n", s_file, s_model, s_shape, s_list,
                *(const u16 *)stream, (unsigned)entries);
    if (!fmt16) {
        const u32 *w = (const u32 *)stream, *end = w + entries;
        while (w < end) {
            u32 c = *w++;
            if (c == 0 || c > (u32)(end - w)) {
                fprintf(stderr, "[dl selftest] %s %s shape %d list %d: bad strip count %u "
                        "at entry %u of %u\n", s_file, s_model, s_shape, s_list, (unsigned)c,
                        (unsigned)(w - 1 - (const u32 *)stream), (unsigned)entries);
                {
                    const u32 *q = (const u32 *)stream;
                    unsigned k;
                    for (k = 0; k < 12 && k < entries; k++)
                        fprintf(stderr, " %08x", (unsigned)q[k]);
                    fprintf(stderr, "\n");
                }
                break;
            }
            w += c;
        }
    }
    for (var = 0; var < 2; var++) {
        long long t12 = 0;
        set_variant(var);
        s_ra.n = s_rb.n = s_rc.n = 0;
        s_rec = &s_ra;
        if (fmt16)
            ref_emit_indexed_s16(stream, entries, vtxBase, vtxAttrs, &col, var == 0);
        else
            ref_emit_indexed_f32((const u32 *)stream, entries, vtxBase, vtxAttrs, &col, var == 0);
        pc_gx_capture(cap_cb);
        s_rec = &s_rb;
        pc_avdisp_test_deform(stream, entries, vtxBase, vtxAttrs, fmt16, col.useVtxColor,
                              rgba, var == 0, var == 0, NULL, 0);
        pc_gx_capture(cap_cb);
        s_rec = &s_rc;
        pc_avdisp_test_deform(stream, entries, vtxBase, vtxAttrs, fmt16, col.useVtxColor,
                              rgba, var == 0, var == 0, recBuf, recCap);
        pc_gx_capture(cap_cb);
        s_rec = NULL;
        if (rec_cmp(&s_ra, &s_rb, 1, &t12)) {
            if (S.dmism < 20)
                dump_diff(&s_ra, &s_rb, var == 0 ? "deformable" : "deformable (post colour)");
            S.dmism++;
        }
        if (rec_cmp(&s_rb, &s_rc, 0, NULL)) {
            if (S.recmism < 20)
                dump_diff(&s_rb, &s_rc, "deformable recorded + replayed");
            S.recmism++;
        }
        if (var == 0) {
            size_t i = 0;
            while (i < s_ra.n) {
                S.dverts += s_ra.w[i + 1];
                i += 4 + 16 * s_ra.w[i + 1];
            }
            if (t12) {
                S.tex12++;
                S.tex12verts += t12;
            }
        }
    }
}

/* No 16-bit deformable model is on the disc: also draw every f32 deformable
 * list converted to the 16-bit layout (s16 vertices of 0x20
 * bytes, pos/tex frac 13, nrm frac 14, colour @0x18, u16 stream; native
 * byte order as endian_gma.c leaves the 16-bit payload).  CLR0
 * (bit 11) is cleared: write_strips_s16 never writes it (it sends the
 * colour for bit 12, GX_VA_CLR1, which VTXFMT1 does not describe), so a
 * 16-bit deformable shape with either colour bit would not decode on GC. */
static int s_syn_lists, s_syn_skipped;
static long long s_syn_verts;

static s16 q16(float v, float scale)
{
    float x = v * scale;
    if (x > 32767.0f) x = 32767.0f;
    if (x < -32768.0f) x = -32768.0f;
    return (s16)(x < 0 ? x - 0.5f : x + 0.5f);
}

static void put16(u8 *p, u32 v) { *(u16 *)p = (u16)v; }   /* native, as loaded */

static void test_deform_list(const u8 *stream, u32 entries, const u8 *vtxBase,
                             u32 vtxAttrs, int fmt16, const u8 *rgba, u8 *recBuf, u32 recCap);

static void test_syn16(const u32 *w, u32 entries, const u8 *vtxBase, u32 vtxAttrs,
                       const u8 *rgba, u8 *recBuf, u32 recCap)
{
    u8 *st = malloc(entries * 2 + 2), *vb = malloc(2048 * 0x20);
    u32 i = 0;

    memset(vb, 0, 2048 * 0x20);
    while (i < entries) {
        u32 c = w[i], k;
        if (c == 0 || c > entries - i - 1)
            break;
        put16(st + 2 * i, c);
        for (k = 1; k <= c; k++) {
            u32 vi = w[i + k] / 0x40, j;
            const float *f = (const float *)(vtxBase + w[i + k]);
            u8 *d = vb + vi * 0x20;
            if (vi >= 2048 || (w[i + k] & 0x3F)) {
                s_syn_skipped++;
                goto out;
            }
            put16(st + 2 * (i + k), vi * 0x20);
            for (j = 0; j < 3; j++) put16(d + 2 * j, (u16)q16(f[j], 8192.0f));
            for (j = 0; j < 3; j++) put16(d + 6 + 2 * j, (u16)q16(f[3 + j], 16384.0f));
            for (j = 0; j < 6; j++) put16(d + 0xC + 2 * j, (u16)q16(f[6 + j], 8192.0f));
            memcpy(d + 0x18, (const u8 *)f + 0x30, 4);
        }
        i += c + 1;
    }
    s_syn_lists++;
    test_deform_list(st, i, vb, vtxAttrs & ~(1u << 11), 1, rgba, recBuf, recCap);
out:
    free(st);
    free(vb);
}

/* ---- vtxAttrs census ---- */

#define NCENSUS 64
static struct { u32 attrs; int kind; int n; } s_census[NCENSUS];
static void census(u32 attrs, int kind)
{
    int i;
    for (i = 0; i < NCENSUS && s_census[i].n; i++)
        if (s_census[i].attrs == attrs && s_census[i].kind == kind) {
            s_census[i].n++;
            return;
        }
    if (i < NCENSUS) {
        s_census[i].attrs = attrs;
        s_census[i].kind = kind;
        s_census[i].n = 1;
    }
}

/* ---- models (native layout after pc_swap_gma; see avdisp_shim.c) ---- */

#define RD32(p) (*(const u32 *)(p))
#define RD16(p) (*(const u16 *)(p))

static void test_model(u8 *m, u8 *recBuf, u32 recCap)
{
    u32 flags = RD32(m + 4), hs = RD32(m + 0x20);
    u32 nshapes = (u32)RD16(m + 0x1A) + RD16(m + 0x1C), i;

    if (RD32(m) != 0x47434D46u)
        return;
    S.models++;
    if (flags & 0x18) {
        u8 *ph = m + hs;
        const u8 *vtxBase = ph + RD32(ph + 8);
        const u8 *stream = ph + RD32(ph + 0xC);
        int fmt16 = (flags & 1) != 0;   /* GCMF_16BIT (ph+0x1C is set by g_init_gma_model_materials) */
        u8 *sp = ph + 0x20;

        S.dmodels++;
        for (i = 0; i < nshapes; i++, sp += 0x60) {
            u32 attrs = RD32(sp + 0x1C), idx;
            u8 rgba[4] = { sp[4], sp[5], sp[6], sp[0x11] };
            S.dshapes++;
            s_shape = (int)i;
            census(attrs, fmt16 ? 3 : 2);
            for (idx = 0; idx < 2; idx++) {
                u32 entries = RD32(sp + 0x28 + 4 * idx);
                if (!(sp[0x13] & (1u << idx)))
                    continue;
                s_list = (int)idx;
                test_deform_list(stream, entries, vtxBase, attrs, fmt16, rgba, recBuf, recCap);
                if (!fmt16) {
                    long long dv = S.dverts;
                    int dl = S.dlists;
                    test_syn16((const u32 *)stream, entries, vtxBase, attrs, rgba, recBuf, recCap);
                    s_syn_verts += S.dverts - dv;   /* counted separately */
                    S.dverts = dv;
                    S.dlists = dl;
                }
                stream += entries * (fmt16 ? 2 : 4);
            }
        }
        return;
    }
    S.smodels++;
    {
        u8 *sp = m + hs;
        for (i = 0; i < nshapes; i++) {
            u32 attrs = RD32(sp + 0x1C);
            u8 dlf = sp[0x13];
            u8 rgba[4] = { sp[4], sp[5], sp[6], sp[0x11] };
            u8 *p = sp + 0x60;
            S.shapes++;
            s_shape = (int)i;
            census(attrs, (flags & 1) ? 1 : 0);
            if (dlf & 1) {
                s_list = 0;
                if (flags & 1) S.s16_lists++;
                test_list(p, RD32(sp + 0x28), attrs, rgba);
                p += RD32(sp + 0x28);
            }
            if (dlf & 2) {
                s_list = 1;
                if (flags & 1) S.s16_lists++;
                test_list(p, RD32(sp + 0x2C), attrs, rgba);
                p += RD32(sp + 0x2C);
            }
            if (dlf & 0xC) {
                u32 x0 = RD32(p + 8), x1 = RD32(p + 0xC);
                u8 *xdl = p + 0x20;
                S.extra_lists += 2;
                if (flags & 1) S.s16_lists += 2;
                s_list = 2;
                test_list(xdl, x0, attrs, rgba);
                s_list = 3;
                test_list(xdl + x0, x1, attrs, rgba);
                p = xdl + x0 + x1;
            }
            sp = p;
        }
    }
}

static void test_gma(const char *path, u8 *buf, u32 cap)
{
    struct DiscFileInfo fi;
    u32 len, n, i, base, done[4096], ndone = 0;
    u8 *rec;

#ifdef _WIN32
    {   /* stubs_manual.c watchdog: no frames while the test runs */
        extern volatile long g_shim_frame_pulse;
        g_shim_frame_pulse++;
    }
#endif
    if (!DVDOpen((char *)path, &fi))
        return;
    len = fi.length;
    if (len + 0x80000 + 64 > cap) {
        fprintf(stderr, "[dl selftest] %s: too big (%u)\n", path, (unsigned)len);
        DVDClose(&fi);
        return;
    }
    DVDReadPrio(&fi, buf, (s32)len, 0, 2);
    DVDClose(&fi);
    pc_swap_gma(buf);
    S.files++;
    s_file = path;
    rec = buf + ((len + 63) & ~31u);
    n = RD32(buf);
    base = RD32(buf + 4);
    for (i = 0; i < n; i++) {
        u32 off = RD32(buf + 8 + i * 8), k;
        if (off == 0xFFFFFFFFu)
            continue;
        for (k = 0; k < ndone && done[k] != off; k++)
            ;
        if (k < ndone)
            continue;               /* aliased model */
        if (ndone < 4096)
            done[ndone++] = off;
        s_model = (const char *)buf + 8 + n * 8 + RD32(buf + 8 + i * 8 + 4);
        test_model(buf + base + off, rec, 0x80000);
    }
}

struct DirShim { u32 entryNum, location, next; };
struct DirEntShim { u32 entryNum; s32 isDir; char *name; };

static void walk(const char *dir, u8 *buf, u32 cap)
{
    struct DirShim d;
    struct DirEntShim e;
    char path[512];

    if (!DVDOpenDir((char *)dir, &d))
        return;
    while (DVDReadDir(&d, &e)) {
        size_t l;
        snprintf(path, sizeof path, "%s/%s", strcmp(dir, "/") ? dir : "", e.name);
        if (e.isDir) {
            walk(path, buf, cap);
            continue;
        }
        l = strlen(path);
        if (l > 4 && (strcmp(path + l - 4, ".gma") == 0 || strcmp(path + l - 4, ".GMA") == 0)) {
            static char s_path[512];
            strcpy(s_path, path);
            test_gma(s_path, buf, cap);
        }
    }
}

int pc_dl_selftest(void)
{
    u32 lo = (OSGetArenaLo() + 31) & ~31u, hi = OSGetArenaHi() & ~31u;
    int rc, k, i;

    rc = pc_gx_cp_selftest();
    pc_gx_capture(cap_cb);
    /* matrix slots 0..9 (load_gx_pos_nrm_mtx loads GX and the shim's shadow) */
    for (k = 0; k < 10; k++) {
        Mtx m;
        float c = 1.0f - 0.03f * k, s = 0.2f + 0.05f * k;
        memset(m, 0, sizeof m);
        m[0][0] = c * 1.5f; m[0][1] = -s; m[0][3] = 3.0f * k - 4.0f;
        m[1][0] = s; m[1][1] = c; m[1][2] = 0.25f; m[1][3] = -2.0f * k;
        m[2][1] = -0.125f; m[2][2] = 0.75f + 0.1f * k; m[2][3] = 10.0f + k;
        load_gx_pos_nrm_mtx(m, k);
        for (i = 0; i < 12; i++)
            s_ref_slot[k][i] = m[i / 4][i % 4];
    }
    walk("/", (u8 *)(uptr)lo, hi - lo);
    pc_gx_capture(NULL);
    set_variant(0);

    printf("[dl selftest] files %d, models %d (static %d, deformable %d)\n",
           S.files, S.models, S.smodels, S.dmodels);
    printf("[dl selftest] static: shapes %d, display lists %d (16-bit %d, extra %d, "
           "PNMTXIDX %d, TEX1/TEX2 %d), vertices %lld, x2 colour paths: mismatches %d\n",
           S.shapes, S.lists, S.s16_lists, S.extra_lists, S.pnmtx_lists, S.texn_lists,
           S.verts, S.mism);
    printf("[dl selftest] deformable: shapes %d, lists %d, vertices %lld, x2: mismatches %d "
           "(TEX1/TEX2 not counted), record+replay mismatches %d; lists with TEX1/TEX2 "
           "now streamed (D4) %d (%lld vertices)\n",
           S.dshapes, S.dlists, S.dverts, S.dmism, S.recmism, S.tex12, S.tex12verts);
    printf("[dl selftest] deformable converted to 16-bit: lists %d (%d skipped), vertices %lld "
           "(mismatches included above)\n", s_syn_lists, s_syn_skipped, s_syn_verts);
    printf("[dl selftest] vtxAttrs census (kind 0 static f32, 1 static 16-bit, "
           "2 deformable f32, 3 deformable 16-bit):\n");
    for (i = 0; i < NCENSUS && s_census[i].n; i++)
        printf("  kind %d attrs %06x: %d shapes\n", s_census[i].kind,
               (unsigned)s_census[i].attrs, s_census[i].n);
    rc |= S.mism != 0 || S.dmism != 0 || S.recmism != 0 || S.files == 0;
    printf("[dl selftest] %s\n", rc ? "FAIL" : "PASS");
    fflush(stdout);
    return rc;
}
