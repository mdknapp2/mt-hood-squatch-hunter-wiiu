#include <coreinit/cache.h>
#include <coreinit/memory.h>
#include <coreinit/time.h>
#include <gx2/display.h>
#include <gx2/draw.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include <gx2/surface.h>
#include <gx2/swap.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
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
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "game.h"
#include "gfx.h"
#include "synth.h"
#include "wiiu_tex_shader.h"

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

/* Fixed 60 Hz simulation step in microseconds */
#define STEP_US            16667LL

typedef struct {
    float x, y;
    uint8_t r, g, b, a;
    float u, v;
} QuadVertex;

static uint32_t fb_game[FB_W * FB_H];
static uint32_t fb_drc_status[FB_W * FB_H];
static uint32_t fb_tv_standby[FB_W * FB_H];

/* Tiny 427x240 (~460 KB) GX2 textures scaled to 1080p/720p TV & 480p DRC on the GPU! */
static WHBGfxShaderGroup g_shader;
static GX2Sampler g_sampler;
static QuadVertex *g_quad_verts = NULL;
static GX2Texture tex_game[2];
static GX2Texture tex_standby;
static GX2Texture tex_drc_status;

static const float IDENTITY_PROJ[16] = {
    1.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 1.0f,
};

static AXVoice *g_voice = NULL;
static int16_t *g_audio_buf = NULL;
static volatile uint32_t g_write_frame = 0;
static volatile int g_audio_running = 0;
static int g_last_audio_mode = -1; /* -1=unset, 0=DRC only, 1=TV only, 2=muted, 3=TV+DRC */

/* Lock-free main-thread -> AX-callback audio control state */
static volatile uint8_t  g_cmd_music = 0;
static volatile uint8_t  g_cmd_muted = 0;
static volatile uint8_t  g_cmd_amb_on = 0;
static volatile uint8_t  g_cmd_amb_loc = 0;
static volatile uint8_t  g_sfx_queue[SFX_QUEUE_MASK + 1];
static volatile uint32_t g_sfx_head = 0;
static volatile uint32_t g_sfx_tail = 0;

static uint8_t g_drc_rumble_on = 0;
static uint8_t g_wii_rumble_on[2] = { 0, 0 };
static uint8_t RUMBLE_PATTERN[15] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

/* ============================================================================
 * SD Card Save Persistence (graceful fallback if SD unavailable)
 * ============================================================================ */

static void save_load(SaveData *out) {
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(SAVE_PATH, "rb");
    if (!f) return;
    size_t n = fread(out, 1, sizeof(*out), f);
    fclose(f);
    if (n == sizeof(*out) && out->magic == SAVE_MAGIC) {
        return;
    }
    if (n >= 16 && out->magic == SAVE_MAGIC_V1) {
        out->hi_blitz = 0;
        out->flags = 0;
        return;
    }
    memset(out, 0, sizeof(*out));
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
 * GPU-Accelerated GX2 Textured-Quad Renderer (427x240 -> 1080p/720p/480p!)
 * ============================================================================ */

static int init_fb_texture(GX2Texture *tex) {
    memset(tex, 0, sizeof(*tex));
    tex->surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    tex->surface.width = FB_W;
    tex->surface.height = FB_H;
    tex->surface.depth = 1;
    tex->surface.mipLevels = 1;
    tex->surface.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    tex->surface.aa = GX2_AA_MODE1X;
    tex->surface.use = GX2_SURFACE_USE_TEXTURE;
    tex->surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    GX2CalcSurfaceSizeAndAlignment(&tex->surface);

    tex->surface.image = memalign(tex->surface.alignment ? tex->surface.alignment : 0x100,
                                  tex->surface.imageSize);
    if (!tex->surface.image) return 0;
    memset(tex->surface.image, 0, tex->surface.imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, tex->surface.image, tex->surface.imageSize);

    tex->viewFirstMip = 0;
    tex->viewNumMips = 1;
    tex->viewFirstSlice = 0;
    tex->viewNumSlices = 1;
    tex->compMap = ((uint32_t)GX2_SQ_SEL_R << 24) |
                   ((uint32_t)GX2_SQ_SEL_G << 16) |
                   ((uint32_t)GX2_SQ_SEL_B << 8)  |
                   ((uint32_t)GX2_SQ_SEL_A);
    GX2InitTextureRegs(tex);
    return 1;
}

static void upload_fb_texture(GX2Texture *tex, const uint32_t *src) {
    uint32_t *dst = (uint32_t *)tex->surface.image;
    const uint32_t pitch = tex->surface.pitch;
    const size_t row_bytes = (size_t)FB_W * sizeof(uint32_t);
    uint32_t y;
    for (y = 0; y < FB_H; y++) {
        memcpy(&dst[y * pitch], &src[y * FB_W], row_bytes);
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, tex->surface.image, tex->surface.imageSize);
}

static int gpu_quad_init(void) {
    memset(&g_shader, 0, sizeof(g_shader));
    if (!WHBGfxLoadGFDShaderGroup(&g_shader, 0, WIIU_TEX_SHADER_GSH)) return 0;
    WHBGfxInitShaderAttribute(&g_shader, "a_position", 0, offsetof(QuadVertex, x), GX2_ATTRIB_FORMAT_FLOAT_32_32);
    WHBGfxInitShaderAttribute(&g_shader, "a_color",    0, offsetof(QuadVertex, r), GX2_ATTRIB_FORMAT_UNORM_8_8_8_8);
    WHBGfxInitShaderAttribute(&g_shader, "a_texcoord", 0, offsetof(QuadVertex, u), GX2_ATTRIB_FORMAT_FLOAT_32_32);
    if (!WHBGfxInitFetchShader(&g_shader)) return 0;

    GX2InitSampler(&g_sampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_POINT);

    g_quad_verts = (QuadVertex *)memalign(GX2_VERTEX_BUFFER_ALIGNMENT, sizeof(QuadVertex) * 4);
    if (!g_quad_verts) return 0;

    /* Fullscreen NDC triangle strip: top-left, top-right, bottom-left, bottom-right */
    g_quad_verts[0] = (QuadVertex){ -1.0f,  1.0f, 255, 255, 255, 255, 0.0f, 0.0f };
    g_quad_verts[1] = (QuadVertex){  1.0f,  1.0f, 255, 255, 255, 255, 1.0f, 0.0f };
    g_quad_verts[2] = (QuadVertex){ -1.0f, -1.0f, 255, 255, 255, 255, 0.0f, 1.0f };
    g_quad_verts[3] = (QuadVertex){  1.0f, -1.0f, 255, 255, 255, 255, 1.0f, 1.0f };
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, g_quad_verts, sizeof(QuadVertex) * 4);

    if (!init_fb_texture(&tex_game[0]) ||
        !init_fb_texture(&tex_game[1]) ||
        !init_fb_texture(&tex_standby) ||
        !init_fb_texture(&tex_drc_status)) {
        return 0;
    }
    return 1;
}

static void draw_fullscreen_tex(const GX2Texture *tex) {
    GX2SetFetchShader(&g_shader.fetchShader);
    GX2SetVertexShader(g_shader.vertexShader);
    GX2SetPixelShader(g_shader.pixelShader);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0x00, FALSE, TRUE);
    GX2SetVertexUniformReg(g_shader.vertexShader->uniformVars[0].offset, 16, (const uint32_t *)IDENTITY_PROJ);

    uint32_t loc = g_shader.pixelShader->samplerVars[0].location;
    GX2SetPixelTexture(tex, loc);
    GX2SetPixelSampler(&g_sampler, loc);
    GX2SetAttribBuffer(0, sizeof(QuadVertex) * 4, sizeof(QuadVertex), g_quad_verts);
    GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_STRIP, 4, 0, 1);
}

static void gpu_quad_shutdown(void) {
    GX2DrawDone();
    if (tex_game[0].surface.image)    free(tex_game[0].surface.image);
    if (tex_game[1].surface.image)    free(tex_game[1].surface.image);
    if (tex_standby.surface.image)    free(tex_standby.surface.image);
    if (tex_drc_status.surface.image) free(tex_drc_status.surface.image);
    if (g_quad_verts) free(g_quad_verts);
    WHBGfxFreeShaderGroup(&g_shader);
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

static void audio_apply_routing_raw(int want) {
    if (!g_voice || want == g_last_audio_mode) return;
    g_last_audio_mode = want;

    uint16_t tv_vol  = (want == 1 || want == 3) ? 0x8000 : 0x0000;
    uint16_t drc_vol = (want == 0) ? 0x8000 : (want == 3 ? 0x5000 : 0x0000);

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

static void audio_apply_routing(const Game *g) {
    int want;
    if (g->muted) {
        want = 2;
    } else if (g->num_players == 2) {
        want = (g->p2_setup == P2_SETUP_GAMEPAD_WIIMOTE) ? 3 : 1;
    } else {
        want = (g->input_mode == INPUT_WIIMOTE) ? 1 : 0;
    }
    audio_apply_routing_raw(want);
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
    audio_apply_routing_raw(0);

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
    int i, pid;
    h = (h ^ (uint32_t)g->num_players) * 16777619u;
    h = (h ^ (uint32_t)g->p2_setup) * 16777619u;
    h = (h ^ (uint32_t)g->mode) * 16777619u;
    h = (h ^ (uint32_t)g->round_num) * 16777619u;
    h = (h ^ (uint32_t)g->cur_loc) * 16777619u;
    for (pid = 0; pid < 2; pid++) {
        const PlayerState *pl = &g->p[pid];
        h = (h ^ (uint32_t)pl->ammo) * 16777619u;
        h = (h ^ (uint32_t)(pl->reload_timer > 0 ? 1u : 0u)) * 16777619u;
        h = (h ^ (uint32_t)(pl->ammo == 0 ? (((g->frame & 10u) < 5u) ? 1u : 0u) : 0u)) * 16777619u;
        h = (h ^ pl->score) * 16777619u;
        h = (h ^ (uint32_t)game_streak_mult(pl->streak)) * 16777619u;
        h = (h ^ (uint32_t)pl->hits) * 16777619u;
    }
    h = (h ^ (uint32_t)g->state) * 16777619u;
    h = (h ^ (uint32_t)g->bonus_stage_id) * 16777619u;
    h = (h ^ (uint32_t)((g->bonus_timer + 59) / 60)) * 16777619u;
    h = (h ^ (uint32_t)g->bonus_saved) * 16777619u;
    h = (h ^ (uint32_t)g->bonus_missed) * 16777619u;
    h = (h ^ (uint32_t)((g->blitz_timer + 59) / 60)) * 16777619u;
    h = (h ^ (uint32_t)g->boss.hp) * 16777619u;
    h = (h ^ (uint32_t)g->player_hp) * 16777619u;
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
    KPADInit();
    WPADEnableURCC(TRUE);

    gfx_init();
    synth_init();
    audio_wiiu_init();

    if (!gpu_quad_init()) {
        audio_wiiu_shutdown();
        KPADShutdown();
        WHBGfxShutdown();
        WHBProcShutdown();
        return 1;
    }

    /* Upload static quiet TV standby screen once (427x240) */
    gfx_render_tv_standby(fb_tv_standby);
    upload_fb_texture(&tex_standby, fb_tv_standby);

    SaveData loaded;
    save_load(&loaded);
    Game g;
    game_init(&g, &loaded);

    uint8_t prev_touch = 0;
    float prev_wii_x[2] = { 0.0f, 0.0f };
    float prev_wii_y[2] = { 0.0f, 0.0f };
    int game_slot = 0;
    uint32_t last_drc_hash = 0;
    int drc_hash_valid = 0;

    /* Real-time 60 Hz fixed-timestep clock */
    OSTime last_time = OSGetSystemTime();
    int64_t accum_us = STEP_US;
    g.fps = 0;

    while (WHBProcIsRunning()) {
        OSTime now = OSGetSystemTime();
        int64_t dt_us = OSTicksToMicroseconds(now - last_time);
        last_time = now;
        if (dt_us < 0 || dt_us > 100000) dt_us = STEP_US;
        accum_us += dt_us;

        InputFrame in;
        memset(&in, 0, sizeof(in));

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

        /* 2. Read Wii Remotes 1 & 2 (WPAD_CHAN_0, WPAD_CHAN_1) */
        for (int ch = 0; ch < 2; ch++) {
            WPADChan wch = (ch == 0) ? WPAD_CHAN_0 : WPAD_CHAN_1;
            WPADExtensionType ext;
            WPADError perr = WPADProbe(wch, &ext);
            if (perr == WPAD_ERROR_NONE) {
                in.wii[ch].connected = 1;
            }
            KPADStatus kpad;
            memset(&kpad, 0, sizeof(kpad));
            KPADError kpad_err = KPAD_ERROR_OK;
            if (KPADReadEx(wch, &kpad, 1, &kpad_err) > 0 && kpad_err == KPAD_ERROR_OK) {
                in.wii[ch].connected = 1;
                if (kpad.posValid > 0) {
                    int wx = (int)((kpad.pos.x * 0.5f + 0.5f) * (float)FB_W);
                    int wy = (int)((kpad.pos.y * 0.5f + 0.5f) * (float)FB_H);
                    if (wx < 0) wx = 0;
                    if (wx >= FB_W) wx = FB_W - 1;
                    if (wy < 0) wy = 0;
                    if (wy >= FB_H) wy = FB_H - 1;
                    in.wii[ch].x = (int16_t)wx;
                    in.wii[ch].y = (int16_t)wy;
                    in.wii[ch].valid = 1;
                    if (fabsf(kpad.pos.x - prev_wii_x[ch]) > 0.03f ||
                        fabsf(kpad.pos.y - prev_wii_y[ch]) > 0.03f) {
                        in.wii[ch].activity = 1;
                        prev_wii_x[ch] = kpad.pos.x;
                        prev_wii_y[ch] = kpad.pos.y;
                    }
                }
                if (kpad.trigger != 0) in.wii[ch].activity = 1;
                if (kpad.trigger & WPAD_BUTTON_B) in.wii[ch].fire = 1;
                if (kpad.trigger & WPAD_BUTTON_A) in.wii[ch].reload = 1;
                if (kpad.trigger & WPAD_BUTTON_PLUS) in.wii[ch].pause = 1;
            }
        }

        /* 3. Step game engine at exact real-time 60 Hz (max 4 substeps/frame) */
        int steps = 0;
        while (accum_us >= STEP_US && steps < 4) {
            game_step(&g, &in);
            in.pressed = 0;
            in.reload_pressed = 0;
            in.pause_pressed = 0;
            in.wii[0].fire = 0; in.wii[0].reload = 0; in.wii[0].pause = 0; in.wii[0].activity = 0;
            in.wii[1].fire = 0; in.wii[1].reload = 0; in.wii[1].pause = 0; in.wii[1].activity = 0;
            accum_us -= STEP_US;
            steps++;
        }
        if (steps == 0) {
            game_step(&g, &in);
            if (accum_us > 0) accum_us = 0;
        }

        g_cmd_music = g.music_track;
        g_cmd_amb_loc = (uint8_t)g.cur_loc;
        g_cmd_amb_on = (g.state == ST_CUTSCENE || g.state == ST_WAVE_PLAY || g.state == ST_BONUS_PLAY || g.state == ST_BOSS_INTRO || g.state == ST_BOSS_PLAY) ? 1 : 0;
        g_cmd_muted = g.muted;
        uint8_t sfx_id;
        while ((sfx_id = game_pop_sfx(&g)) != SFX_NONE) {
            audio_push_sfx(sfx_id);
        }
        audio_apply_routing(&g);

        /* 4. Independent rumble motors (GamePad + Wii Remote 1 + Wii Remote 2) */
        if (g.rumble_drc > 0 && !g_drc_rumble_on) {
            VPADControlMotor(VPAD_CHAN_0, RUMBLE_PATTERN, 120);
            g_drc_rumble_on = 1;
        } else if (g.rumble_drc == 0 && g_drc_rumble_on) {
            VPADStopMotor(VPAD_CHAN_0);
            g_drc_rumble_on = 0;
        }
        for (int ch = 0; ch < 2; ch++) {
            WPADChan wch = (ch == 0) ? WPAD_CHAN_0 : WPAD_CHAN_1;
            if (g.rumble_wii[ch] > 0 && !g_wii_rumble_on[ch]) {
                WPADControlMotor(wch, TRUE);
                g_wii_rumble_on[ch] = 1;
            } else if (g.rumble_wii[ch] == 0 && g_wii_rumble_on[ch]) {
                WPADControlMotor(wch, FALSE);
                g_wii_rumble_on[ch] = 0;
            }
        }

        /* 5. Persist high score / boss unlock if updated */
        if (g.save_dirty) {
            save_store(&g.save);
            g.save_dirty = 0;
        }

        /* 6. Render 427x240 logical frame and upload tiny ~460 KB texture to GPU */
        game_slot ^= 1;
        gfx_render_game(&g, fb_game);
        upload_fb_texture(&tex_game[game_slot], fb_game);

        const GX2Texture *tv_tex;
        const GX2Texture *drc_tex;
        if (g.num_players == 2) {
            tv_tex = &tex_game[game_slot];
            int in_menu = (g.state == ST_TITLE || g.state == ST_LOC_SELECT || g.state == ST_STORY || g.state == ST_CUTSCENE);
            if (in_menu || g.p2_setup == P2_SETUP_GAMEPAD_WIIMOTE) {
                drc_tex = &tex_game[game_slot];
            } else {
                uint32_t h = drc_status_hash(&g);
                if (!drc_hash_valid || h != last_drc_hash) {
                    gfx_render_drc_status(&g, fb_drc_status);
                    upload_fb_texture(&tex_drc_status, fb_drc_status);
                    last_drc_hash = h;
                    drc_hash_valid = 1;
                }
                drc_tex = &tex_drc_status;
            }
        } else if (g.input_mode == INPUT_TOUCH) {
            tv_tex = &tex_standby;
            drc_tex = &tex_game[game_slot];
        } else {
            tv_tex = &tex_game[game_slot];
            uint32_t h = drc_status_hash(&g);
            if (!drc_hash_valid || h != last_drc_hash) {
                gfx_render_drc_status(&g, fb_drc_status);
                upload_fb_texture(&tex_drc_status, fb_drc_status);
                last_drc_hash = h;
                drc_hash_valid = 1;
            }
            drc_tex = &tex_drc_status;
        }

        /* 7. Hardware GPU nearest-neighbor quad draw to TV (1080p/720p) & DRC (480p) */
        WHBGfxBeginRenderTV();
        draw_fullscreen_tex(tv_tex);
        WHBGfxFinishRenderTV();

        WHBGfxBeginRenderDRC();
        draw_fullscreen_tex(drc_tex);
        WHBGfxFinishRenderDRC();

        GX2SwapScanBuffers();
        GX2Flush();
        GX2SetTVEnable(TRUE);
        GX2SetDRCEnable(TRUE);
        GX2WaitForFlip();
    }

    /* Clean shutdown: stop all motors immediately so nothing stays stuck vibrating! */
    VPADStopMotor(VPAD_CHAN_0);
    WPADControlMotor(WPAD_CHAN_0, FALSE);
    WPADControlMotor(WPAD_CHAN_1, FALSE);
    audio_wiiu_shutdown();
    gpu_quad_shutdown();
    KPADShutdown();
    WHBGfxShutdown();
    WHBProcShutdown();
    return 0;
}
