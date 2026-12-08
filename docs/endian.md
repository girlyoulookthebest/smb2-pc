# Big-endian disc data

The decomp reads file data with native loads, as it did on the big-endian
GameCube CPU. On PC each file format is byte-swapped in place right after it is
loaded and before the game relocates its offsets into pointers. The swaps live
in `src/game/shim/endian_fix.c` (TPL, NaomiLib models, ape skeleton/motion,
stagedefs, replays, dialog and scene tables) and `src/game/shim/endian_gma.c`
(GMA/GCMF models). They are called from `#ifndef __MWERKS__` hooks in the
decomp loaders, or, for loaders that are still asm-only, from the PC loader
implementations.

General rules:

- Only fields the CPU reads as 16/32-bit values are swapped. Strings, byte
  fields and GX display lists stay as they are on disc; the display-list
  interpreter (gx_core's command processor) decodes big-endian like the GX hardware. Texel data in
  TPLs also stays raw and is decoded by the renderer.
- A swap must run exactly once per byte. Where data can be shared (GMA
  archives aliasing models, stagedef arrays that are sub-ranges of other
  arrays) the swap is idempotent: GMA models check the already-native `GCMF`
  magic; the stagedef traversal keeps a bitmap with one bit per 2-byte unit.
- Swaps follow the same traversal as the game's own offset fixup, so every
  offset is still a file offset when it is followed.

## GMA archives

All GMA loads go through the decomp's `src/dol/avload.c` (g_load_raw_gma,
g_load_gma), which calls `pc_swap_gma` / `pc_swap_gma_model` right after the
read and before the offset->pointer fixup (g_init_gma). The exact list of what
is native and what stays big-endian after load is the byte-order contract at
the top of `endian_gma.c`.

Layout (decomp `include/gma.h`):

```
archive   u32 numModels; u32 modelsBaseOff;
          numModels * { u32 modelOff; u32 nameOff }   modelOff 0xFFFFFFFF = null model
          name strings (not swapped)
          GCMF models at modelsBaseOff + modelOff

GCMF      0x40 header: u32 magic "GCMF"; u32 flags; Vec center; f32 radius;
          u16 tevLayerCount, opaqueShapeCount, translucentShapeCount;
          u8 mtxCount, pad; u32 headerSize; @0x24 texObjs (runtime only);
          u8 mtxIndexes[8]
tev layer 0x20 each at +0x40: u32 flags; u16 texIndex; s8 lodBias;
          u8 maxAniso; @0x08 texObj (runtime only); u8 @0x0C/0x0D;
          @0x10 u32 combine modes (swapped); @0x14 imagePtr (runtime only)
matrices  mtxCount * Mtx (12 f32) after the tev layers: STITCHING bone
          matrices, or SKIN bind matrices used by draw_poly(model, NULL)
shapes    at model + headerSize, opaque + translucent of them:
          0x60 header (struct GMAShape) + display lists (not swapped).
          dispListFlags bits 0/1 select dispListSizes[0/1]; bits 2/3 add a
          0x20 block { u8 mtxIndices[8]; u32 sizes[2] } and two more lists.
```

SKIN/EFFECTIVE (deformable) models instead have a 0x20 pre-header of u32
offsets at model + headerSize (@0x1C is overwritten with model->flags at load;
@0x08/@0x0C point at the CPU-read vertex and index data), followed by flat
0x60-stride shape headers without inline display lists (struct
GMADeformHeader). Their payload is read by the CPU and is swapped to native:
f32 models' u32 index streams, f32 vertex words and SKIN source entries;
GCMF_16BIT models' u16 index streams and the 12 s16 of each 0x20-byte vertex
(the RGBA8 colours stay bytes).
