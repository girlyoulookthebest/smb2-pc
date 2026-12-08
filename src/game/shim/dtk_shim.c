/* DTK shim: the GameCube DVD audio streaming library (DTK) over the PC
 * "DSP" (audio_dsp.h).
 *
 * On the GameCube, DTK plays .adp files (48 kHz stereo disc ADPCM) straight
 * from the drive through the AI streaming hardware, outside MusyX.  Monkey
 * Baseball is the only linked game that uses it (baseball_28.c: its stadium
 * music, /snd/adp/bbl_*.adp).  The port reads a queued track into memory and
 * the audio worker decodes and mixes it as music (docs/audio.md "DVD audio
 * streams").
 *
 * The state machine follows the DOL's DTK (0x80021958..0x8002236C) with the
 * DVD and AI round trips made synchronous, so state 3 (busy) is never seen:
 *   - AIGetStreamSampleCount counts the samples played since the last
 *     (re)start or resume, as the AI counter does; the game uses it to cut
 *     and loop each track at its own length (lbl_18_data_79238).
 *   - At the end of a file the stream goes silent while the counter keeps
 *     running; the end is noticed at the AI stream interrupt (every 48000
 *     samples) and acted on (repeat mode) at the next one, as on the GC.
 * Everything advances on the MusyX synth tick (dtk_tick from musyx_frame),
 * i.e. in game time, so the game sees the same counts on every run.
 * Track callbacks are not called (the game passes none). */
#include "shim.h"
#include "file.h"
#include "audio_dsp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* dvd_shim.c */
s32 DVDOpen(char *path, struct DiscFileInfo *fi);
s32 DVDClose(struct DiscFileInfo *fi);
s32 DVDReadPrio(struct DiscFileInfo *fi, void *addr, s32 length, s32 offset, s32 prio);

#define DTK_MAX_TRACKS   32
#define DTK_TRIGGER      48000      /* DTKInit's AI stream interrupt period */

enum { DTK_STOP = 0, DTK_RUN = 1, DTK_PAUSE = 2 };
enum { DTK_NOREPEAT = 0, DTK_ALLREPEAT = 1, DTK_REPEAT1 = 2 };

struct DtkTrack
{
    u8 *adp;
    u32 bytes;
    u32 samples;
    char name[32];
};

static struct DtkTrack s_tracks[DTK_MAX_TRACKS];
static int s_ntracks;
static int s_cur = -1;          /* current track (DOL lbl_80198EC0) */
static u32 s_state;             /* lbl_80198ECC */
static u32 s_repeat;            /* lbl_80198ED4 */
static u8 s_volL = 0xFF, s_volR = 0xFF;
static int s_playing;           /* AI stream play state */
static u32 s_count;             /* AI stream sample counter */
static u32 s_trigger;           /* AI stream interrupt at this count */
static u32 s_pos;               /* samples of the current track played */
static int s_ended;             /* end of the track noticed */

static float vol(u8 v) { return v / 255.0f; }

/* (re)start the current track from its beginning (DOL fn_80021974) */
static void start_track(void)
{
    struct DtkTrack *t = &s_tracks[s_cur];

    s_pos = 0;
    s_count = 0;
    s_trigger = DTK_TRIGGER;
    s_ended = 0;
    s_playing = 1;
    s_state = DTK_RUN;
    printf("[dtk] play %s (vol %d/%d)\n", t->name, s_volL, s_volR);
    adsp_dtk_start(t->adp, t->bytes, vol(s_volL), vol(s_volR));
}

static void stop_stream(void)
{
    s_playing = 0;
    adsp_dtk_stop();
}

void DTKInit(void)
{
    s_state = DTK_STOP;
    s_repeat = DTK_NOREPEAT;
    s_volL = s_volR = 0xFF;
    s_cur = -1;
    s_count = 0;
    s_trigger = DTK_TRIGGER;
    s_ended = 0;
    stop_stream();
    /* the DOL just forgets the queue; the port frees it */
    while (s_ntracks > 0)
        adsp_free(s_tracks[--s_ntracks].adp);
}

u32 DTKQueueTrack(char *name, void *track, u32 mask, void *cb)
{
    struct DiscFileInfo fi;
    struct DtkTrack *t;
    u32 len;
    (void)track; (void)mask; (void)cb;

    if (s_ntracks >= DTK_MAX_TRACKS || !DVDOpen(name, &fi))
        return 1;
    len = fi.length & ~31u;
    t = &s_tracks[s_ntracks];
    t->adp = malloc(len ? len : 32);
    if (!t->adp || (len && DVDReadPrio(&fi, t->adp, (s32)len, 0, 2) != (s32)len)) {
        free(t->adp);
        t->adp = NULL;
        DVDClose(&fi);
        return 1;
    }
    DVDClose(&fi);
    t->bytes = len;
    t->samples = len / 32 * 28;
    snprintf(t->name, sizeof(t->name), "%s", strrchr(name, '/') ? strrchr(name, '/') + 1 : name);
    s_ntracks++;
    if (s_cur < 0) {
        s_cur = s_ntracks - 1;
        if (s_ntracks == 1 && s_state == DTK_RUN)
            start_track();
    }
    return 0;
}

void DTKFlushTracks(void (*cb)(void))
{
    stop_stream();
    while (s_ntracks > 0)
        adsp_free(s_tracks[--s_ntracks].adp);
    s_cur = -1;
    s_state = DTK_STOP;
    if (cb)
        cb();
}

/* DTKSetRepeatMode */
void g_DTK_set_something(u32 mode)
{
    s_repeat = mode;
}

u32 DTKSetState(u32 state)
{
    if (state == s_state)
        return 0;
    if (state != DTK_RUN)
        printf("[dtk] state %u -> %u\n", s_state, state);
    switch (state) {
    case DTK_STOP:
        if (s_cur >= 0) {
            stop_stream();
            s_state = DTK_STOP;
        }
        break;
    case DTK_RUN:
        if (s_state == DTK_PAUSE) {
            /* resume where it was; the DOL resets the counter here too */
            s_count = 0;
            s_trigger = DTK_TRIGGER;
            s_playing = 1;
            s_state = DTK_RUN;
            adsp_dtk_set(vol(s_volL), vol(s_volR), 0);
        } else if (s_cur >= 0) {
            start_track();
        } else {
            s_state = DTK_RUN;
        }
        break;
    case DTK_PAUSE:
        s_playing = 0;
        adsp_dtk_set(0.0f, 0.0f, 1);
        if (s_state == DTK_RUN)
            s_state = DTK_PAUSE;
        break;
    default:   /* 4: prepare paused - unused by the game */
        break;
    }
    return 0;
}

static u32 change_track(int to)
{
    u32 was = s_state;

    if (s_cur < 0)
        return 0;
    if (was == DTK_RUN) {
        stop_stream();
        s_state = DTK_STOP;
    }
    if (to >= 0 && to < s_ntracks)
        s_cur = to;
    if (was == DTK_RUN)
        DTKSetState(DTK_RUN);
    return 0;
}

u32 DTKNextTrack(void) { return change_track(s_cur + 1); }
u32 DTKPrevTrack(void) { return change_track(s_cur - 1); }

/* DTKGetState */
u32 g_DTK_get_something1(void)
{
    return s_state;
}

/* DTKGetCurrentTrack: the game only tests it for non-NULL */
u32 g_GTK_get_something2(void)
{
    return s_cur >= 0;
}

void DTKSetVolume(u8 l, u8 r)
{
    s_volL = l;
    s_volR = r;
    if (s_state == DTK_RUN)
        adsp_dtk_set(vol(l), vol(r), 0);
}

u32 AIGetStreamSampleCount(void)
{
    return s_count;
}

/* end of the current file, acted on at an AI interrupt (DOL fn_80021A70) */
static void track_ended(void)
{
    s_ended = 0;
    switch (s_repeat) {
    case DTK_NOREPEAT:
    case DTK_ALLREPEAT:
        if (s_cur + 1 < s_ntracks) {
            s_cur++;
        } else if (s_repeat == DTK_NOREPEAT) {
            s_cur = s_ntracks > 0 ? 0 : -1;
            stop_stream();
            s_state = DTK_STOP;
            return;
        } else {
            s_cur = 0;
        }
        start_track();
        break;
    case DTK_REPEAT1:
    default:
        start_track();
        break;
    }
}

/* one MusyX synth tick (ADSP_TICK_FRAMES samples at 48 kHz) */
void dtk_tick(void)
{
    if (!s_playing || s_cur < 0)
        return;
    s_pos += ADSP_TICK_FRAMES;
    s_count += ADSP_TICK_FRAMES;
    if (s_count >= s_trigger) {
        s_trigger += DTK_TRIGGER;
        if (s_ended)
            track_ended();
        else if (s_pos >= s_tracks[s_cur].samples)
            s_ended = 1;
    }
}
