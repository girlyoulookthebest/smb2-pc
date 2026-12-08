/* Byte swap and PC loader for GMA model archives (big-endian disc data).
 * pc_swap_gma / pc_swap_gma_model run right after the read (avload.c
 * g_load_gma / g_load_raw_gma), before the offset->pointer fixup in
 * g_init_gma.  Layout: decomp include/gma.h, docs/avdisp.md section 2,
 * docs/endian.md (GMA archives).
 *
 * Byte-order contract after load (what the C renderer -- the decomp's
 * avdisp.c, the shim meanwhile -- and the REL code may assume):
 *   native: archive header and model entry table; GMAModel header
 *     (magic reads as native 'GCMF' = 0x47434D46); GMATevLayer flags,
 *     texIndex and the combine-mode word unk10 (@0x10); the stitching / SKIN
 *     bind matrices after the layers; every GMAShape header (flags,
 *     tevLayerIdxs, vtxAttrs, dispListSizes, origin, blendFactors);
 *     GMAExtraDispLists sizes; for deformable models (SKIN / EFFECTIVE) the
 *     GMADeformHeader, the SKIN bone parent table (s16), and the payload:
 *       f32 models: u32 index streams, f32 vertex words @0x00-0x2F,
 *         SKIN source entries (f32 pos/nrm/weight, u16 matrix slot);
 *       GCMF_16BIT models: u16 index streams, the 12 s16 of each 0x20-byte
 *         vertex @0x00-0x17.
 *   bytes (no order): shape colours (RGBA8), u8 fields, mtxIndices, vertex
 *     colours (RGBA8 @0x30 f32 / @0x18 16-bit), name strings.
 *   big-endian: static display lists (shape + 0x60 and the extra lists):
 *     they go to the GX command parser, which reads them like the hardware.
 * Runtime pointer slots (texObjs, texObj, imagePtr, dlRecordPtr, recorded
 * display lists) are written by the game, not swapped. */
#include "shim.h"
#include "gma.h"  /* struct GMA, GMAModelEntry, TPL */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define BSWAP32(p) (*(u32 *)(p) = __builtin_bswap32(*(u32 *)(p)))
#define BSWAP16(p) (*(u16 *)(p) = __builtin_bswap16(*(u16 *)(p)))

static u32 sw32(void *p)
{
    u32 v = __builtin_bswap32(*(u32 *)(p));
    *(u32 *)p = v;
    return v;
}

#define GCMF_MAGIC_NATIVE 0x47434D46u /* "GCMF" as a host-endian u32 */

/* GMAModel flags GCMF_*: gma.h */

/* Swap one 0x60 GMAShape header in place.  GXColor fields (@0x04/08/0C)
 * and the u8 fields/mtxIndices stay as bytes. */
static void gma_swap_shape_header(u8 *s)
{
    BSWAP32(s + 0x00);          /* flags */
    BSWAP16(s + 0x16);          /* tevLayerIdxs[3] */
    BSWAP16(s + 0x18);
    BSWAP16(s + 0x1A);
    BSWAP32(s + 0x1C);          /* vtxAttrs */
    BSWAP32(s + 0x28);          /* dispListSizes[2] */
    BSWAP32(s + 0x2C);
    BSWAP32(s + 0x30);          /* origin x,y,z */
    BSWAP32(s + 0x34);
    BSWAP32(s + 0x38);
    BSWAP32(s + 0x40);          /* blendFactors */
}

/* Swap a single GCMF model in place (also used for raw .gcm files).
 * Safe to call twice on the same model (archives may alias models):
 * an already-native magic is skipped silently. */
void pc_swap_gma_model(void *modelData)
{
    u8 *m = (u8 *)modelData;
    u32 flags, headerSize, tevCount, shapeCount, i;

    if (*(u32 *)m == GCMF_MAGIC_NATIVE)
        return;                             /* already swapped */
    if (memcmp(m, "GCMF", 4) != 0) {
        fprintf(stderr, "pc_swap_gma: bad GCMF magic %08x\n", *(u32 *)m);
        return;
    }
    BSWAP32(m + 0x00);                      /* magic -> native "GCMF" */
    flags = sw32(m + 0x04);
    BSWAP32(m + 0x08);                      /* boundSphereCenter x,y,z */
    BSWAP32(m + 0x0C);
    BSWAP32(m + 0x10);
    BSWAP32(m + 0x14);                      /* boundSphereRadius */
    BSWAP16(m + 0x18);                      /* tevLayerCount */
    BSWAP16(m + 0x1A);                      /* opaqueShapeCount */
    BSWAP16(m + 0x1C);                      /* translucentShapeCount */
    /* mtxCount/pad @0x1E are u8 */
    headerSize = sw32(m + 0x20);
    /* @0x24 texObjs pointer slot: runtime-only, left alone.
     * @0x28 mtxIndexes[8]: u8s, left alone. */

    tevCount = *(u16 *)(m + 0x18);
    shapeCount = *(u16 *)(m + 0x1A) + *(u16 *)(m + 0x1C);
    if (tevCount > 1000 || shapeCount > 10000 ||
        headerSize < 0x40 || headerSize > (16u << 20)) {
        fprintf(stderr, "pc_swap_gma: suspicious model (tev %u shapes %u "
                "headerSize 0x%x)\n", tevCount, shapeCount, headerSize);
        return;
    }

    /* tev layers */
    for (i = 0; i < tevCount; i++) {
        u8 *lyr = m + 0x40 + i * 0x20;
        BSWAP32(lyr + 0x0);                 /* flags */
        BSWAP16(lyr + 0x4);                 /* texIndex */
        BSWAP32(lyr + 0x10);                /* unk10: combine modes */
        /* @0x6 lodBias / @0x7 maxAniso / @0xC / @0xD are bytes, @0x8 and
         * @0x14 are runtime pointers, rest is filler */
    }

    /* model matrices between the tev layers and the shapes: STITCHING
     * models, and SKIN models whose bind matrices draw_poly(model, NULL)
     * (asm 0x8006977C) uses (e.g. AiAi's hair).  Swap the block whenever
     * mtxCount says it is there and it fits before the shapes. */
    if ((flags & GCMF_STITCHING) ||
        (m[0x1E] != 0 &&
         0x40 + tevCount * 0x20 + (u32)m[0x1E] * 0x30 <= headerSize)) {
        u8 *mtx = m + 0x40 + tevCount * 0x20;
        u32 words = (u32)m[0x1E] * 12;      /* mtxCount * Mtx(3x4 f32) */
        for (i = 0; i < words; i++)
            BSWAP32(mtx + i * 4);
    }

    if (flags & (GCMF_SKIN | GCMF_EFFECTIVE)) {
        /* 0x20 pre-header of u32s, then flat 0x60-stride shape headers,
         * then the CPU-read deformable payload the pre-header points to
         * (offsets relative to the pre-header):
         *   @0x00 vertex count   @0x04 skin source stream offset
         *   @0x08 vertex array offset   @0x0C indexed stream offset
         * See decomp docs/avdisp.md section 2 for the payload layouts (from the GC asm
         * fn_8006A3D8 / fn_8006A498 / g_avdisp_smth_with_transforms). */
        u8 *ph = m + headerSize;
        u8 *sp;
        u32 vtxCount, skinOff, vtxOff, streamOff;
        u32 total, maxOff, j, nVtx;

        for (i = 0; i < 8; i++)
            BSWAP32(ph + i * 4);
        sp = ph + 0x20;
        for (i = 0; i < shapeCount; i++, sp += 0x60)
            gma_swap_shape_header(sp);

        vtxCount  = *(u32 *)(ph + 0x00);
        skinOff   = *(u32 *)(ph + 0x04);
        vtxOff    = *(u32 *)(ph + 0x08);
        streamOff = *(u32 *)(ph + 0x0C);
        if (vtxOff > (16u << 20) || streamOff > (16u << 20) ||
            skinOff > (16u << 20) || vtxCount > (1u << 20)) {
            fprintf(stderr, "pc_swap_gma: suspicious deformable pre-header "
                    "(%u verts, offs %x/%x/%x)\n", vtxCount, skinOff,
                    vtxOff, streamOff);
            return;
        }

        /* bone parent-index table (ref fn_80069964): mtxCount s16s at
         * ph + [ph+0x10]; bg_lava reads it through fn_80069964 */
        if (flags & GCMF_SKIN) {
            u32 parentOff = *(u32 *)(ph + 0x10);

            if (parentOff <= (16u << 20))
                for (i = 0; i < m[0x1E]; i++)
                    BSWAP16(ph + parentOff + i * 2);
        }

        if (flags & GCMF_16BIT) {
            /* 16-bit payload, read by the CPU as native u16/s16
             * (write_strips_s16, fn_800698C0):
             * 1) u16 index streams { count, count x vertex byte offset } */
            total = 0;
            sp = ph + 0x20;
            for (i = 0; i < shapeCount; i++, sp += 0x60) {
                if (sp[0x13] & 0x1)
                    total += *(u32 *)(sp + 0x28);
                if (sp[0x13] & 0x2)
                    total += *(u32 *)(sp + 0x2C);
            }
            if (total > (16u << 20) / 2) {
                fprintf(stderr, "pc_swap_gma: suspicious 16-bit deformable "
                        "stream size %u\n", total);
                return;
            }
            for (j = 0; j < total; j++)
                BSWAP16(ph + streamOff + j * 2);
            maxOff = 0;
            j = 0;
            while (j < total) {
                u32 cnt = *(u16 *)(ph + streamOff + j * 2);
                u32 k;

                j++;
                if (cnt == 0 || cnt > total - j) {
                    fprintf(stderr, "pc_swap_gma: bad 16-bit deformable "
                            "strip count %u\n", cnt);
                    break;
                }
                for (k = 0; k < cnt; k++, j++) {
                    u32 off = *(u16 *)(ph + streamOff + j * 2);

                    if (off > maxOff)
                        maxOff = off;
                }
            }
            /* 2) vertices, stride 0x20 (race2 indexes them << 5): 12 s16
             * (pos @0x00, nrm @0x06, tex0-2 @0x0C/0x10/0x14); RGBA8 @0x18
             * and @0x1C-0x1F are bytes.  Every indexed vertex plus the
             * vtxCount fn_800698C0's users (race2) walk. */
            nVtx = (total != 0) ? maxOff / 0x20 + 1 : 0;
            if (vtxCount > nVtx &&
                (streamOff < vtxOff || vtxOff + vtxCount * 0x20 <= streamOff))
                nVtx = vtxCount;
            for (i = 0; i < nVtx; i++)
                for (j = 0; j < 12; j++)
                    BSWAP16(ph + vtxOff + i * 0x20 + j * 2);
            return;
        }

        /* 1) indexed triangle-strip streams, u32 entries: repeated
         * { count, count x byte offset }; each shape's dispListSizes[i]
         * (just swapped above) is the total entry count of its stream */
        total = 0;
        sp = ph + 0x20;
        for (i = 0; i < shapeCount; i++, sp += 0x60) {
            if (sp[0x13] & 0x1)
                total += *(u32 *)(sp + 0x28);
            if (sp[0x13] & 0x2)
                total += *(u32 *)(sp + 0x2C);
        }
        if (total > (16u << 20) / 4) {
            fprintf(stderr, "pc_swap_gma: suspicious deformable stream "
                    "size %u\n", total);
            return;
        }
        for (j = 0; j < total; j++)
            BSWAP32(ph + streamOff + j * 4);

        /* walk the swapped stream for the highest referenced vertex */
        maxOff = 0;
        j = 0;
        while (j < total) {
            u32 cnt = *(u32 *)(ph + streamOff + j * 4);
            u32 k;

            j++;
            if (cnt == 0 || cnt > total - j) {
                fprintf(stderr, "pc_swap_gma: bad deformable strip count "
                        "%u\n", cnt);
                break;
            }
            for (k = 0; k < cnt; k++, j++) {
                u32 off = *(u32 *)(ph + streamOff + j * 4);

                if (off > maxOff)
                    maxOff = off;
            }
        }

        /* 2) f32 vertex array, stride 0x40: swap the 12 words of
         * pos/nrm/tex0-2 (@0x00-0x2F); @0x30 RGBA8 and @0x34 boneCount
         * are bytes.  Cover every indexed vertex plus (for SKIN) the
         * pre-header count the skinning loop writes. */
        nVtx = (total != 0) ? maxOff / 0x40 + 1 : 0;
        if ((flags & GCMF_SKIN) && vtxCount > nVtx)
            nVtx = vtxCount;
        for (i = 0; i < nVtx; i++)
            for (j = 0; j < 12; j++)
                BSWAP32(ph + vtxOff + i * 0x40 + j * 4);

        /* 3) SKIN source stream: one 0x20 entry per vertex-bone pair
         * (vertex i consumes boneCount_i consecutive entries): bind pos
         * f32x3 @0x00, nrm f32x3 @0x0C, u16 matrix slot @0x18, f32
         * weight @0x1C */
        if (flags & GCMF_SKIN) {
            u32 entries = 0;

            for (i = 0; i < vtxCount; i++)
                entries += ph[vtxOff + i * 0x40 + 0x34];
            for (i = 0; i < entries; i++) {
                u8 *e = ph + skinOff + i * 0x20;

                for (j = 0; j < 6; j++)
                    BSWAP32(e + j * 4);     /* pos + nrm */
                BSWAP16(e + 0x18);          /* bone matrix slot */
                BSWAP32(e + 0x1C);          /* weight */
            }
        }
    } else {
        u8 *sp = m + headerSize;
        for (i = 0; i < shapeCount; i++) {
            u8 *p;
            u32 dlFlags, size0, size1;

            gma_swap_shape_header(sp);
            dlFlags = sp[0x13];
            size0 = *(u32 *)(sp + 0x28);
            size1 = *(u32 *)(sp + 0x2C);
            if (size0 > (16u << 20) || size1 > (16u << 20)) {
                fprintf(stderr, "pc_swap_gma: suspicious dispListSize "
                        "%u/%u\n", size0, size1);
                return;
            }
            p = sp + 0x60;                  /* display lists: not swapped */
            if (dlFlags & 0x1)
                p += size0;
            if (dlFlags & 0x2)
                p += size1;
            if (dlFlags & 0xC) {            /* extra display lists */
                u32 ex0, ex1;
                BSWAP32(p + 0x8);           /* GMAExtraDispLists sizes */
                BSWAP32(p + 0xC);
                ex0 = *(u32 *)(p + 0x8);
                ex1 = *(u32 *)(p + 0xC);
                if (ex0 > (16u << 20) || ex1 > (16u << 20)) {
                    fprintf(stderr, "pc_swap_gma: suspicious extra "
                            "dispListSize %u/%u\n", ex0, ex1);
                    return;
                }
                p += 0x20 + ex0 + ex1;
            }
            sp = p;
        }
    }
}

/* Swap a whole GMA archive in place, right after load and before the
 * offset->pointer fixup in g_init_gma below (avload.c g_load_gma). */
void pc_swap_gma(void *gmaFileData)
{
    u8 *p = (u8 *)gmaFileData;
    u8 *modelsBase;
    u32 numModels, modelsBaseOff, i;

    numModels = __builtin_bswap32(*(u32 *)p);   /* peek before committing */
    if (numModels >= 10000) {
        fprintf(stderr, "pc_swap_gma: suspicious numModels %u (%08x) - "
                "not swapping\n", numModels, *(u32 *)p);
        return;
    }
    BSWAP32(p + 0);                             /* numModels */
    modelsBaseOff = sw32(p + 4);                /* base offset of models */
    if (modelsBaseOff < 8 || modelsBaseOff > (64u << 20)) {
        fprintf(stderr, "pc_swap_gma: suspicious modelsBase offset 0x%x\n",
                modelsBaseOff);
        return;
    }
    modelsBase = p + modelsBaseOff;

    for (i = 0; i < numModels; i++) {           /* entry table */
        BSWAP32(p + 8 + i * 8 + 0);             /* modelOffset */
        BSWAP32(p + 8 + i * 8 + 4);             /* nameOffset */
    }
    /* name blob between the entries and modelsBase: strings, untouched */

    for (i = 0; i < numModels; i++) {
        u32 modelOff = *(u32 *)(p + 8 + i * 8);
        if (modelOff == 0xFFFFFFFFu)            /* null-model sentinel */
            continue;
        pc_swap_gma_model(modelsBase + modelOff);
    }
}

/* g_init_gma / g_init_gma_model_materials are the decomp's src/dol/avdisp.c;
 * the loaders (g_load_gma, g_load_tpl, g_load_raw_gma and the free functions)
 * are src/dol/avload.c, which swaps the file right after the read
 * (pc_swap_gma / pc_swap_tpl / pc_swap_gma_model). */

struct GMA *g_load_gma(char *file, struct TPL *tpl);
struct TPL *g_load_tpl(char *file);

/* asm 0x80006DA8 (load_common_gma_tpl, DOL init): loads init/common.tpl +
 * init/common.gma into init_common_tpl/init_common_gma.  On PC the DOL
 * init chain (main -> g_init_console -> g_some_heap_init) is skipped --
 * main.c jumps straight to the REL _prolog -- so _prolog calls this via an
 * #ifndef __MWERKS__ hook right before g_load_init_common(). */
s32 DVDChangeDir(char *path);

struct GMA *init_common_gma;
struct TPL *init_common_tpl;

void load_common_gma_tpl(void)
{
    DVDChangeDir("/init");
    init_common_tpl = g_load_tpl("common.tpl");
    init_common_gma = g_load_gma("common.gma", init_common_tpl);
    DVDChangeDir("/");
    if (!init_common_gma || !init_common_tpl)
        fprintf(stderr, "load_common_gma_tpl: FAILED (gma=%p tpl=%p)\n",
                (void *)init_common_gma, (void *)init_common_tpl);
}
