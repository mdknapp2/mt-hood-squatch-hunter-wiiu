#include <coreinit/cache.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/surface.h>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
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

#define SAVE_DIR  "sd:/wiiu/apps/mt_hood_squatch_hunter"
#define SAVE_PATH "sd:/wiiu/apps/mt_hood_squatch_hunter/save.dat"

/* Double-buffered 48 kHz mono LPCM16 ring buffer (2 x 2048 samples = ~42.6 ms per half) */
#define AUDIO_HALF_SAMPLES 2048
#define AUDIO_BUF_SAMPLES  (AUDIO_HALF_SAMPLES * 2)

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
static int g_last_half = 0;
static int g_last_audio_mode = -1; /* -1=unset, 0=DRC only, 1=TV only, 2=muted */

static uint8_t g_drc_rumble_on = 0;
static uint8_t g_wii_rumble_on = 0;
static const uint8_t RUMBLE_PATTERN[1] = { 0xFF };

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
    mkdir("sd:/wiiu", 0777);
    mkdir("sd:/wiiu/apps", 0777);
    mkdir(SAVE_DIR, 0777);
    FILE *f = fopen(SAVE_PATH, "wb");
    if (!f) return;
    fwrite(s, 1, sizeof(*s), f);
    fclose(f);
}

/* ============================================================================
 * Zero-Shader GX2 Staging Surface Blitter (respects surface.pitch!)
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

static void blit_to_stage(GX2Surface *dst, const uint32_t *src, const uint32_t *xlut, const uint32_t *ylut) {
    uint32_t *pixels = (uint32_t *)dst->image;
    uint32_t pitch = dst->pitch;
    uint32_t w = dst->width;
    uint32_t h = dst->height;
    uint32_t y, x;
    for (y = 0; y < h; y++) {
        const uint32_t *srow = &src[ylut[y] * FB_W];
        uint32_t *drow = &pixels[y * pitch];
        for (x = 0; x < w; x++) {
            drow[x] = srow[xlut[x]];
        }
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, dst->image, dst->imageSize);
}

/* ============================================================================
 * sndcore2 (AX) 48 kHz Mono Streaming Audio + Dynamic TV/DRC Routing
 * ============================================================================ */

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

    g_audio_buf = (int16_t *)memalign(64, AUDIO_BUF_SAMPLES * sizeof(int16_t));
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

    g_last_half = 0;
    g_last_audio_mode = -1;
    audio_apply_routing(INPUT_TOUCH, 0);
    AXSetVoiceState(g_voice, AX_VOICE_STATE_PLAYING);
}

static void audio_wiiu_pump(void) {
    if (!g_voice || !g_audio_buf) return;
    AXVoiceOffsets cur;
    memset(&cur, 0, sizeof(cur));
    AXGetVoiceOffsets(g_voice, &cur);
    int cur_half = (cur.currentOffset >= AUDIO_HALF_SAMPLES) ? 1 : 0;
    if (cur_half != g_last_half) {
        int16_t *fill_ptr = &g_audio_buf[g_last_half * AUDIO_HALF_SAMPLES];
        synth_render_mono(fill_ptr, AUDIO_HALF_SAMPLES);
        DCFlushRange(fill_ptr, AUDIO_HALF_SAMPLES * sizeof(int16_t));
        g_last_half = cur_half;
    }
}

static void audio_wiiu_shutdown(void) {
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

/* ============================================================================
 * Main Loop
 * ============================================================================ */

int main(int argc, char **argv) {
    (void)argc; (void)argv;

    WHBProcInit();
    WHBGfxInit();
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
    int tv_dirty = 1;

    while (WHBProcIsRunning()) {
        InputFrame in;
        memset(&in, 0, sizeof(in));

        /* 1. Read Wii U GamePad (VPAD) with official calibration to 854x480 */
        VPADStatus vpad;
        VPADReadError vpad_err = VPAD_READ_SUCCESS;
        if (VPADRead(VPAD_CHAN_0, &vpad, 1, &vpad_err) > 0 && vpad_err == VPAD_READ_SUCCESS) {
            if (vpad.tpNormal.touched) {
                VPADTouchData tp;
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

        /* 3. Step game engine & audio */
        game_step(&g, &in);
        synth_set_music(g.music_track);
        synth_set_location(g.cur_loc, g.state == ST_WAVE_PLAY);
        synth_set_muted(g.muted);
        uint8_t sfx_id;
        while ((sfx_id = game_pop_sfx(&g)) != SFX_NONE) {
            synth_play_sfx((SfxId)sfx_id);
        }
        audio_apply_routing(g.input_mode, g.muted);
        audio_wiiu_pump();

        /* 4. Rumble motors (always stopped promptly on expiry!) */
        if (g.rumble_drc > 0 && !g_drc_rumble_on) {
            VPADControlMotor(VPAD_CHAN_0, RUMBLE_PATTERN, 1);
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

        /* 6. Dual-screen rendering (Touch -> GamePad active / TV standby; Wii Remote -> TV active / DRC status) */
        if (g.input_mode != last_mode) {
            last_mode = g.input_mode;
            tv_dirty = 1;
        }
        if (g.input_mode == INPUT_TOUCH) {
            gfx_render_game(&g, fb_game);
            blit_to_stage(&drc_stage, fb_game, drc_xlut, drc_ylut);
            if (tv_dirty) {
                blit_to_stage(&tv_stage, fb_tv_standby, tv_xlut, tv_ylut);
                tv_dirty = 0;
            }
        } else {
            gfx_render_game(&g, fb_game);
            blit_to_stage(&tv_stage, fb_game, tv_xlut, tv_ylut);
            gfx_render_drc_status(&g, fb_drc_status);
            blit_to_stage(&drc_stage, fb_drc_status, drc_xlut, drc_ylut);
        }

        /* Always copy both surfaces every frame so Aroma Home Menu resume stays clean */
        WHBGfxBeginRender();
        WHBGfxBeginRenderTV();
        GX2CopySurface(&tv_stage, 0, 0, &tv_cb->surface, 0, 0);
        WHBGfxFinishRenderTV();
        WHBGfxBeginRenderDRC();
        GX2CopySurface(&drc_stage, 0, 0, &drc_cb->surface, 0, 0);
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
