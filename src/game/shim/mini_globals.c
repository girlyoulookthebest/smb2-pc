/* main_loop REL data/bss that only the minigame RELs reference.  The
 * main_loop TUs that own them in the original don't define these symbols
 * in the decomp, so they live here.  Sizes from config/GM2E8P/main_loop. */
#include "shim.h"
#include "mathutil.h"

void OSReport(const char *fmt, ...);

s8  lbl_1_bss_D4D2C;
s8  lbl_1_bss_D4D2D[3];
u32 lbl_1_bss_D4D30[2];
void (*lbl_1_bss_D4CE0)(void);   /* dogfight draw hook */
void (*lbl_1_bss_D49B8)(void);   /* pilot2 ripple hook (rend_efc_ripple.c) */
__attribute__((aligned(8))) u8 lbl_1_bss_D4A18[0x84];  /* DogfightPlayer[] */

u8 lbl_1_data_65980[4] = { 0x03, 0x05, 0x0A, 0x00 };

const char *lbl_1_data_6592C[17] = {
    "BMD_INIT", "BMD_REPLAY_INIT", "BMD_PREVIEW_INIT", "BMD_PREVIEW",
    "BMD_COUNTDOWN_INIT", "BMD_COUNTDOWN", "BMD_MAIN", "BMD_GOAL_INIT",
    "BMD_GOAL", "BMD_GPX_NEXT_INIT", "BMD_GPX_NEXT", "BMD_TA_GOAL_INIT",
    "BMD_TA_GOAL", "BMD_COMMEND_INIT", "BMD_COMMEND", "BMD_RANKING_INIT",
    "BMD_RANKING",
};

/* fn_80069870 / fn_8006991C / fn_800698C0 (deformable model accessors) are
 * the decomp's src/dol/avdisp.c. */

/* race2 tuning data owned by main_loop */
u16   lbl_1_data_65754 = 0xF300;        /* camera rotX offset */
float lbl_1_data_65778 = 0.92f;         /* 0x3F6B851F */
__attribute__((aligned(8))) u8 lbl_1_bss_D3B88[0x600];  /* Race2DebugCam[0x40] */

/* DOL 0x80064474: decompose MTXA's rotation into Z/Y/X angles */

void g_math_unk14(s16 *rotZ, s16 *rotY, s16 *rotX)
{
    Vec x = { 1.0f, 0.0f, 0.0f }, y = { 0.0f, 1.0f, 0.0f };

    mtxa_push();
    mtxa_tf_vec(&x, &x);
    mtxa_tf_vec(&y, &y);
    *rotZ = math_atan2(x.y, x.x);
    *rotY = -math_atan2(x.z, math_sqrt(x.x * x.x + x.y * x.y));
    mtxa_from_rotate_z(*rotZ);
    mtxa_rotate_y(*rotY);
    mtxa_rigid_inv_tf_vec(&y, &y);
    *rotX = math_atan2(y.z, y.y);
    mtxa_pop();
}

/* DOL 0x80061AF0: resets a DOL-side debug text page (texobj 0x8018EDC0 +
 * 0x35x0x50 char grid) that nothing in the port renders. */
void fn_80061AF0(void)
{
}

void *get_console_reset_callback(void)
{
    return NULL;
}

/* DTK (baseball's stadium music): dtk_shim.c */

/* main_loop .bss 0xD418C: race2 keeps 13 per-phase perf counters here (on GC
 * they run over the next 12 unnamed words), more than a 32-byte stub holds. */
u32 lbl_1_bss_D418C[13];

/* DOL .sdata 0x801988E0 points at fullscreen_texture_buf: the pause menu
 * copies the frame there (take_pausemenu_screenshot) and draws it behind
 * the menu.  Retail size is 0x8C000 (640x448 RGB5A3); the PC render mode
 * copies fbWidth x efbHeight = 640x480. */
static u8 fullscreen_texture_buf[640 * 480 * 2] __attribute__((aligned(32)));
void *lbl_801988E0 = fullscreen_texture_buf;
