#include <coreinit/cache.h>
#include <coreinit/memory.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/surface.h>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <proc_ui/procui.h>
#include <sndcore2/core.h>
#include <sndcore2/device.h>
#include <sndcore2/voice.h>
#include <vpad/input.h>
#include <whb/gfx.h>
#include <whb/proc.h>

#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "game.h"
#include "gfx.h"
#include "synth.h"

/* wut mounts the Wii U SD card at fs:/vol/external01/ */
#define SAVE_ROOT_WIIU "fs:/vol/external01/wiiu"
#define SAVE_ROOT_APPS "fs:/vol/external01/wiiu/apps"
#define SAVE_DIR       "fs:/vol/external01/wiiu/apps/mt_hood_squatch_hunter"
#define SAVE_PATH      "fs:/vol/external01/wiiu/apps/mt_hood_squatch_hunter/save.dat"

/* Hardware-ticked 48 kHz mono LPCM16 ring buffer:
 * AXRegisterAppFrameCallback fires every 3 ms = exact 144 samples @ 48 kHz.
 * 16 slots x 144 samples = 2304 samples (48 ms) with 4-slot (12 ms) lead. */
#define AX_FRAME_SAMPLES   144
#define AUDIO_RING_FRAMES  16
#define AUDIO_BUF_SAMPLES  (AX_FRAME_SAMPLES * AUDIO_RING_FRAMES)
#define SFX_QUEUE_MASK     15

static uint32_t fb_game[FB_W * FB_H];
static uint32_t fb_drc_status[FB_W * FB_H];
static uint32_t fb_tv_standby[FB_W * FB_H];

static GX2Surface tv_stage;
static GX2Surface drc_stage;
static uint32_t *tv_xlut = NULL;
static uint32_t *tv_ylut = NULL;
static uint32_t *drc_xlut = NULL;
static uint32_t *drc_ylut = NULL;

static AXVoice *g_voice = NULL;
static int16_t *g_audio_buf = NULL;
static volatile uint32_t g_write_frame = 0;
static volatile int g_audio_running = 0;
static int g_last_audio_mode = -1; /* -1=unset, 0=DRC only, 1=TV only, 2=muted */

/* Lock-free main-thread -> AX-callback audio control state */
static volatile uint8_t  g_cmd_music = 0;
static volatile uint8_t  g_cmd_muted = 0;
static volatile uint8_t  g_cmd_amb_on = 0;
static volatile uint8_t  g_cmd_amb_loc = 0;
static volatile uint8_t  g_sfx_queue[SFX_QUEUE_MASK + 1];
static volatile uint32_t g_sfx_head = 0;
static volatile uint32_t g_sfx_tail = 0;

static volatile int g_proc_reacquired = 0;

static uint8_t g_drc_rumble_on = 0;
static uint8_t g_wii_rumble_on = 0;
static uint8_t RUMBLE_PATTERN[15] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

static uint32_t on_procui_acquire(void *context) {
    (void)context;
    g_proc_reacquired = 1;
    return 0;
}

/* ============================================================================
 * SD Card Save Persistence (graceful fallback if SD unavailable)
 * ============================================================================ */

static void save_load(SaveData *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(SAVE_PATH, "rb");
    if (!f) return;
    if (fread(out, 1, sizeof(*out), f) != sizeof(*out) || out->magic != SAVE_MAGIC) {
        memset(out, 0, sizeof(*out));
    }
    fclose(f);
}

static void save_store(const SaveData *s) {
    mkdir(SAVE_ROOT_WIIU, 0777);
    mkdir(SAVE_ROOT_APPS, 0777);
    mkdir(SAVE_DIR, 0777);
    FILE *f = fopen(SAVE_PATH, "wb");
    if (!f) return;
    fwrite(s, 1, sizeof(*s), f);
    fclose(f);
}

/* ============================================================================
 * Fast Zero-Shader GX2 Staging Surface Blitter (2x fast path + row memcpy!)
 * ============================================================================ */

static int init_stage_surface(GX2Surface *dst, const GX2ColorBuffer *cb, uint32_t **xlut, uint32_t **ylut) {
    uint32_t i;
    memset(dst, 0, sizeof(*dst));
    dst->dim = GX2_SURFACE_DIM_TEXTURE_2D;
    dst->width = cb->surface.width;
    dst->height = cb->surface.height;
    dst->depth = 1;
    dst->mipLevels = 1;
    dst->format = cb->surface.format;
    dst->aa = GX2_AA_MODE1X;
    dst->use = GX2_SURFACE_USE_TEXTURE;
    dst->tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    GX2CalcSurfaceSizeAndAlignment(dst);

    dst->image = memalign(dst->alignment ? dst->alignment : 0x100, dst->imageSize);
    if (!dst->image) return 0;
    memset(dst->image, 0, dst->imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, dst->image, dst->imageSize);

    *xlut = (uint32_t *)malloc(dst->width * sizeof(uint32_t));
    *ylut = (uint32_t *)malloc(dst->height * sizeof(uint32_t));
    if (!*xlut || !*ylut) return 0;

    for (i = 0; i < dst->width; i++)  (*xlut)[i] = (i * FB_W) / dst->width;
    for (i = 0; i < dst->height; i++) (*ylut)[i] = (i * FB_H) / dst->height;
    return 1;
}

/* Specialized exact 2x2 nearest-neighbor blitter for 427x240 -> 854x480 DRC */
static void blit_2x_854x480(GX2Surface *dst, const uint32_t *src) {
    uint32_t *pixels = (uint32_t *)dst->image;
    const uint32_t pitch = dst->pitch;
    const size_t row_bytes = (size_t)dst->width * sizeof(uint32_t);
    uint32_t sy, sx;

    for (sy = 0; sy < FB_H; sy++) {
        const uint32_t *srow = &src[sy * FB_W];
        uint32_t *drow0 = &pixels[(sy * 2) * pitch];
        uint32_t *drow1 = drow0 + pitch;
        uint32_t *dp = drow0;
        for (sx = 0; sx < FB_W; sx++) {
            uint32_t c = srow[sx];
            dp[0] = c;
            dp[1] = c;
            dp += 2;
        }
        memcpy(drow1, drow0, row_bytes);
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, dst->image, dst->imageSize);
}

/* Row-duplicated blitter: scales each of the 240 source rows ONCE, then memcpy's repeats */
static void blit_to_stage(GX2Surface *dst, const uint32_t *src, const uint32_t *xlut, const uint32_t *ylut) {
    if (dst->width == FB_W * 2 && dst->height == FB_H * 2) {
        blit_2x_854x480(dst, src);
        return;
    }

    uint32_t *pixels = (uint32_t *)dst->image;
    const uint32_t pitch = dst->pitch;
    const uint32_t w = dst->width;
    const uint32_t h = dst->height;
    const size_t row_bytes = (size_t)w * sizeof(uint32_t);
    uint32_t y, x;
    uint32_t prev_sy = 0xFFFFFFFFu;
    uint32_t *prev_drow = NULL;

    for (y = 0; y < h; y++) {
        uint32_t sy = ylut[y];
        uint32_t *drow = &pixels[y * pitch];
        if (sy == prev_sy && prev_drow) {
            memcpy(drow, prev_drow, row_bytes);
        } else {
            const uint32_t *srow = &src[sy * FB_W];
            for (x = 0; x < w; x++) {
                drow[x] = srow[xlut[x]];
            }
            prev_sy = sy;
            prev_drow = drow;
        }
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, dst->image, dst->imageSize);
}

/* ============================================================================
 * sndcore2 (AX) 48 kHz Hardware-Ticked Audio + Dynamic TV/DRC Routing
 * ============================================================================ */

static void audio_push_sfx(uint8_t sfx_id) {
    uint32_t head = g_sfx_head;
    if ((head - g_sfx_tail) <= SFX_QUEUE_MASK) {
        g_sfx_queue[head & SFX_QUEUE_MASK] = sfx_id;
        OSMemoryBarrier();
        g_sfx_head = head + 1;
    }
}

static void audio_ax_callback(void) {
    if (!g_audio_running || !g_audio_buf || !g_voice) return;
    if (!AXIsVoiceRunning(g_voice)) return;

    synth_set_music(g_cmd_music);
    synth_set_location((LocationId)g_cmd_amb_loc, g_cmd_amb_on);
    synth_set_muted(g_cmd_muted);

    uint32_t tail = g_sfx_tail;
    while (tail != g_sfx_head) {
        uint8_t id = g_sfx_queue[tail & SFX_QUEUE_MASK];
        tail++;
        g_sfx_tail = tail;
        synth_play_sfx((SfxId)id);
    }

    uint32_t slot = g_write_frame;
    int16_t *dst = &g_audio_buf[slot * AX_FRAME_SAMPLES];
    synth_render_mono(dst, AX_FRAME_SAMPLES);
    DCFlushRange(dst, AX_FRAME_SAMPLES * sizeof(int16_t));

    slot++;
    if (slot >= AUDIO_RING_FRAMES) slot = 0;
    g_write_frame = slot;
}

static void audio_apply_routing(InputMode mode, uint8_t muted) {
    int want = muted ? 2 : (mode == INPUT_WIIMOTE ? 1 : 0);
    if (!g_voice || want == g_last_audio_mode) return;
    g_last_audio_mode = want;

    uint16_t tv_vol  = (want == 1) ? 0x8000 : 0x0000;
    uint16_t drc_vol = (want == 0) ? 0x8000 : 0x0000;

    AXVoiceDeviceMixData tv_mix[6];
    AXVoiceDeviceMixData drc_mix[6];
    memset(tv_mix, 0, sizeof(tv_mix));
    memset(drc_mix, 0, sizeof(drc_mix));
    /* Route mono voice cleanly to both Left (0) and Right (1) speakers */
    tv_mix[0].bus[0].volume = tv_vol;
    tv_mix[1].bus[0].volume = tv_vol;
    drc_mix[0].bus[0].volume = drc_vol;
    drc_mix[1].bus[0].volume = drc_vol;

    AXSetVoiceDeviceMix(g_voice, AX_DEVICE_TYPE_TV, 0, tv_mix);
    AXSetVoiceDeviceMix(g_voice, AX_DEVICE_TYPE_DRC, 0, drc_mix);
}

static void audio_wiiu_init(void) {
    AXInitParams params;
    memset(&params, 0, sizeof(params));
    params.renderer = AX_INIT_RENDERER_48KHZ;
    params.pipeline = AX_INIT_PIPELINE_SINGLE;
    AXInitWithParams(&params);

    g_audio_buf = (int16_t *)memalign(0x100, AUDIO_BUF_SAMPLES * sizeof(int16_t));
    if (!g_audio_buf) return;
    memset(g_audio_buf, 0, AUDIO_BUF_SAMPLES * sizeof(int16_t));
    DCFlushRange(g_audio_buf, AUDIO_BUF_SAMPLES * sizeof(int16_t));

    g_voice = AXAcquireVoice(31, NULL, NULL);
    if (!g_voice) return;

    AXVoiceOffsets offsets;
    memset(&offsets, 0, sizeof(offsets));
    offsets.dataType = AX_VOICE_FORMAT_LPCM16;
    offsets.loopingEnabled = AX_VOICE_LOOP_ENABLED;
    offsets.loopOffset = 0;
    offsets.endOffset = AUDIO_BUF_SAMPLES - 1;
    offsets.currentOffset = 0;
    offsets.data = g_audio_buf;
    AXSetVoiceOffsets(g_voice, &offsets);

    AXVoiceSrc src;
    memset(&src, 0, sizeof(src));
    src.ratio = 0x00010000; /* 1.0x @ 48 kHz */
    AXSetVoiceSrcType(g_voice, AX_VOICE_SRC_TYPE_NONE);
    AXSetVoiceSrc(g_voice, &src);

    AXVoiceVeData ve = { 0x8000, 0 };
    AXSetVoiceVe(g_voice, &ve);

    /* Start writing 4 AX frames (12 ms) ahead of playhead 0 */
    g_write_frame = 4;
    g_sfx_head = 0;
    g_sfx_tail = 0;
    g_last_audio_mode = -1;
    audio_apply_routing(INPUT_TOUCH, 0);

    g_audio_running = 1;
    OSMemoryBarrier();
    AXRegisterAppFrameCallback(audio_ax_callback);
    AXSetVoiceState(g_voice, AX_VOICE_STATE_PLAYING);
}

static void audio_wiiu_shutdown(void) {
    g_audio_running = 0;
    OSMemoryBarrier();
    AXDeregisterAppFrameCallback(audio_ax_callback);
    if (g_voice) {
        AXSetVoiceState(g_voice, AX_VOICE_STATE_STOPPED);
        AXFreeVoice(g_voice);
        g_voice = NULL;
    }
    if (g_audio_buf) {
        free(g_audio_buf);
        g_audio_buf = NULL;
    }
    AXQuit();
}

/* Quick hash of DRC status dashboard fields so we only re-render it when it changes */
static uint32_t drc_status_hash(const Game *g) {
    uint32_t h = 2166136261u;
    int i;
    h = (h ^ (uint32_t)g->round_num) * 16777619u;
    h = (h ^ (uint32_t)g->cur_loc) * 16777619u;
    h = (h ^ (uint32_t)g->ammo) * 16777619u;
    h = (h ^ (uint32_t)(g->reload_timer > 0 ? 1u : 0u)) * 16777619u;
    h = (h ^ (uint32_t)(g->ammo == 0 ? (((g->frame & 10u) < 5u) ? 1u : 0u) : 0u)) * 16777619u;
    h = (h ^ g->score) * 16777619u;
    h = (h ^ (uint32_t)game_streak_mult(g->streak)) * 16777619u;
    for (i = 0; i < 10; i++) {
        h = (h ^ (uint32_t)g->hits_arr[i]) * 16777619u;
    }
    return h;
}

/* ============================================================================
 * Main Loop
 * ============================================================================ */

int main(int argc, char **argv) {
    (void)argc; (void)argv;

    WHBProcInit();
    WHBGfxInit();
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, on_procui_acquire, NULL, 50);

    KPADInit();
    WPADEnableURCC(TRUE);

    gfx_init();
    synth_init();
    audio_wiiu_init();

    GX2ColorBuffer *tv_cb  = WHBGfxGetTVColourBuffer();
    GX2ColorBuffer *drc_cb = WHBGfxGetDRCColourBuffer();

    if (!init_stage_surface(&tv_stage, tv_cb, &tv_xlut, &tv_ylut) ||
        !init_stage_surface(&drc_stage, drc_cb, &drc_xlut, &drc_ylut)) {
        audio_wiiu_shutdown();
        KPADShutdown();
        WHBGfxShutdown();
        WHBProcShutdown();
        return 1;
    }

    /* Pre-render static quiet TV standby screen once */
    gfx_render_tv_standby(fb_tv_standby);
    blit_to_stage(&tv_stage, fb_tv_standby, tv_xlut, tv_ylut);

    SaveData loaded;
    save_load(&loaded);
    Game g;
    game_init(&g, &loaded);

    uint8_t prev_touch = 0;
    float prev_wii_x = 0.0f, prev_wii_y = 0.0f;
    InputMode last_mode = INPUT_TOUCH;
    int tv_stage_dirty = 0;
    int tv_cb_dirty = 1;
    int drc_cb_dirty = 1;
    uint32_t last_drc_hash = 0;
    int drc_hash_valid = 0;

    while (WHBProcIsRunning()) {
        InputFrame in;
        memset(&in, 0, sizeof(in));

        if (g_proc_reacquired) {
            g_proc_reacquired = 0;
            tv_cb_dirty = 1;
            drc_cb_dirty = 1;
        }

        /* 1. Read Wii U GamePad (VPAD) with official calibration to 854x480 */
        VPADStatus vpad;
        memset(&vpad, 0, sizeof(vpad));
        VPADReadError vpad_err = VPAD_READ_SUCCESS;
        if (VPADRead(VPAD_CHAN_0, &vpad, 1, &vpad_err) > 0 && vpad_err == VPAD_READ_SUCCESS) {
            if (vpad.tpNormal.touched) {
                VPADTouchData tp;
                memset(&tp, 0, sizeof(tp));
                VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_854X480, &tp, &vpad.tpNormal);
                if (tp.validity == VPAD_VALID) {
                    int lx = (int)tp.x / 2;
                    int ly = (int)tp.y / 2;
                    if (lx < 0) lx = 0;
                    if (lx >= FB_W) lx = FB_W - 1;
                    if (ly < 0) ly = 0;
                    if (ly >= FB_H) ly = FB_H - 1;
                    in.x = (int16_t)lx;
                    in.y = (int16_t)ly;
                    in.down = 1;
                    if (!prev_touch) in.pressed = 1;
                    prev_touch = 1;
                }
            } else {
                prev_touch = 0;
            }
            if (vpad.trigger & (VPAD_BUTTON_ZL | VPAD_BUTTON_ZR)) in.reload_pressed = 1;
            if (vpad.trigger & VPAD_BUTTON_PLUS) in.pause_pressed = 1;
        }

        /* 2. Read Wii Remote (KPAD) IR pointer + B (fire) / A (reload) / + (pause) */
        KPADStatus kpad;
        memset(&kpad, 0, sizeof(kpad));
        KPADError kpad_err = KPAD_ERROR_OK;
        if (KPADReadEx(WPAD_CHAN_0, &kpad, 1, &kpad_err) > 0 && kpad_err == KPAD_ERROR_OK) {
            if (kpad.posValid > 0) {
                int wx = (int)((kpad.pos.x * 0.5f + 0.5f) * (float)FB_W);
                int wy = (int)((kpad.pos.y * 0.5f + 0.5f) * (float)FB_H);
                if (wx < 0) wx = 0;
                if (wx >= FB_W) wx = FB_W - 1;
                if (wy < 0) wy = 0;
                if (wy >= FB_H) wy = FB_H - 1;
                in.wii_x = (int16_t)wx;
                in.wii_y = (int16_t)wy;
                in.wii_valid = 1;
                if (fabsf(kpad.pos.x - prev_wii_x) > 0.03f || fabsf(kpad.pos.y - prev_wii_y) > 0.03f) {
                    in.wii_activity = 1;
                    prev_wii_x = kpad.pos.x;
                    prev_wii_y = kpad.pos.y;
                }
            }
            if (kpad.trigger != 0) in.wii_activity = 1;
            if (kpad.trigger & WPAD_BUTTON_B) in.wii_fire = 1;
            if (kpad.trigger & WPAD_BUTTON_A) in.wii_reload = 1;
            if (kpad.trigger & WPAD_BUTTON_PLUS) in.wii_pause = 1;
        }

        /* 3. Step game engine & feed lock-free audio state to AX callback */
        game_step(&g, &in);
        g_cmd_music = g.music_track;
        g_cmd_amb_loc = (uint8_t)g.cur_loc;
        g_cmd_amb_on = (g.state == ST_WAVE_PLAY) ? 1 : 0;
        g_cmd_muted = g.muted;
        uint8_t sfx_id;
        while ((sfx_id = game_pop_sfx(&g)) != SFX_NONE) {
            audio_push_sfx(sfx_id);
        }
        audio_apply_routing(g.input_mode, g.muted);

        /* 4. Rumble motors (always stopped promptly on expiry!) */
        if (g.rumble_drc > 0 && !g_drc_rumble_on) {
            VPADControlMotor(VPAD_CHAN_0, RUMBLE_PATTERN, 120);
            g_drc_rumble_on = 1;
        } else if (g.rumble_drc == 0 && g_drc_rumble_on) {
            VPADStopMotor(VPAD_CHAN_0);
            g_drc_rumble_on = 0;
        }
        if (g.rumble_wii > 0 && !g_wii_rumble_on) {
            WPADControlMotor(WPAD_CHAN_0, TRUE);
            g_wii_rumble_on = 1;
        } else if (g.rumble_wii == 0 && g_wii_rumble_on) {
            WPADControlMotor(WPAD_CHAN_0, FALSE);
            g_wii_rumble_on = 0;
        }

        /* 5. Persist high score if updated */
        if (g.save_dirty) {
            save_store(&g.save);
            g.save_dirty = 0;
        }

        /* 6. Dual-screen rendering with dirty tracking */
        if (g.input_mode != last_mode) {
            last_mode = g.input_mode;
            tv_stage_dirty = 1;
            tv_cb_dirty = 1;
            drc_cb_dirty = 1;
            drc_hash_valid = 0;
        }
        if (g.input_mode == INPUT_TOUCH) {
            gfx_render_game(&g, fb_game);
            blit_to_stage(&drc_stage, fb_game, drc_xlut, drc_ylut);
            drc_cb_dirty = 1;
            if (tv_stage_dirty) {
                blit_to_stage(&tv_stage, fb_tv_standby, tv_xlut, tv_ylut);
                tv_stage_dirty = 0;
                tv_cb_dirty = 1;
            }
        } else {
            gfx_render_game(&g, fb_game);
            blit_to_stage(&tv_stage, fb_game, tv_xlut, tv_ylut);
            tv_cb_dirty = 1;
            uint32_t h = drc_status_hash(&g);
            if (!drc_hash_valid || h != last_drc_hash) {
                gfx_render_drc_status(&g, fb_drc_status);
                blit_to_stage(&drc_stage, fb_drc_status, drc_xlut, drc_ylut);
                last_drc_hash = h;
                drc_hash_valid = 1;
                drc_cb_dirty = 1;
            }
        }

        /* Copy only dirty staging surfaces to MEM1 color buffers, present both cleanly */
        WHBGfxBeginRender();
        WHBGfxBeginRenderTV();
        if (tv_cb_dirty) {
            GX2CopySurface(&tv_stage, 0, 0, &tv_cb->surface, 0, 0);
            tv_cb_dirty = 0;
        }
        WHBGfxFinishRenderTV();
        WHBGfxBeginRenderDRC();
        if (drc_cb_dirty) {
            GX2CopySurface(&drc_stage, 0, 0, &drc_cb->surface, 0, 0);
            drc_cb_dirty = 0;
        }
        WHBGfxFinishRenderDRC();
        WHBGfxFinishRender();
    }

    /* Clean shutdown: stop motors immediately so nothing stays stuck vibrating! */
    VPADStopMotor(VPAD_CHAN_0);
    WPADControlMotor(WPAD_CHAN_0, FALSE);
    audio_wiiu_shutdown();
    if (tv_stage.image) free(tv_stage.image);
    if (drc_stage.image) free(drc_stage.image);
    free(tv_xlut); free(tv_ylut);
    free(drc_xlut); free(drc_ylut);
    KPADShutdown();
    WHBGfxShutdown();
    WHBProcShutdown();
    return 0;
}
