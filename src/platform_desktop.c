#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "game.h"
#include "gfx.h"
#include "synth.h"

/* Minimal uncompressed 32-bit PNG/BMP writer via BMP + convert or pure stb-free PNG via SDL_SaveBMP?
   Wait: we can write crisp uncompressed PPM/BMP or use a tiny Python one-liner in autotest, OR write raw BMP directly via SDL_SaveBMP!
   Even better: write BMP AND save exact 854x480 2x upscaled PNG via tiny zlib-less? Let's write BMP in C and convert in Makefile/command, OR save PNG directly with SDL_Surface? SDL2 core saves BMP natively! */

static uint32_t fb_logical[FB_W * FB_H];
static uint32_t fb_scaled[854 * 480];

static void upscale_2x(const uint32_t *src, uint32_t *dst) {
    int y, x;
    for (y = 0; y < 240; y++) {
        const uint32_t *srow = &src[y * FB_W];
        uint32_t *d0 = &dst[(y * 2) * 854];
        uint32_t *d1 = &dst[(y * 2 + 1) * 854];
        for (x = 0; x < 427; x++) {
            uint32_t p = srow[x];
            d0[x * 2] = p; d0[x * 2 + 1] = p;
            d1[x * 2] = p; d1[x * 2 + 1] = p;
        }
    }
}

static void save_bmp_854x480(const char *path, const uint32_t *src) {
    upscale_2x(src, fb_scaled);
    /* Write 24-bit uncompressed BMP directly (zero endian confusion!) */
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    int w = 854, h = 480;
    int row_stride = (w * 3 + 3) & ~3;
    uint32_t img_size = (uint32_t)(row_stride * h);
    uint32_t file_size = 54 + img_size;
    uint8_t hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    hdr[2] = file_size & 0xFF; hdr[3] = (file_size >> 8) & 0xFF;
    hdr[4] = (file_size >> 16) & 0xFF; hdr[5] = (file_size >> 24) & 0xFF;
    hdr[10] = 54;
    hdr[14] = 40;
    hdr[18] = w & 0xFF; hdr[19] = (w >> 8) & 0xFF;
    hdr[22] = h & 0xFF; hdr[23] = (h >> 8) & 0xFF;
    hdr[26] = 1;
    hdr[28] = 24;
    fwrite(hdr, 1, 54, f);
    uint8_t row[854 * 3 + 4] = {0};
    int y, x;
    for (y = h - 1; y >= 0; y--) {
        for (x = 0; x < w; x++) {
            uint32_t p = fb_scaled[y * w + x];
            row[x * 3 + 0] = (uint8_t)((p >> 8) & 0xFF);  /* B */
            row[x * 3 + 1] = (uint8_t)((p >> 16) & 0xFF); /* G */
            row[x * 3 + 2] = (uint8_t)((p >> 24) & 0xFF); /* R */
        }
        fwrite(row, 1, (size_t)row_stride, f);
    }
    fclose(f);
}

static void step_n(Game *g, int n) {
    InputFrame in;
    memset(&in, 0, sizeof(in));
    while (n-- > 0) game_step(g, &in);
}

static void tap_at(Game *g, int x, int y) {
    InputFrame in;
    memset(&in, 0, sizeof(in));
    in.x = (int16_t)x;
    in.y = (int16_t)y;
    in.down = 1;
    in.pressed = 1;
    game_step(g, &in);
}

static int run_autotest(void) {
    Game g;
    gfx_init();
    synth_init();

    /* 1. Audio stress test: overlapping SHOT -> HIT -> RELOAD -> DECOY -> LAUGH -> decay to exact 0! */
    static int16_t abuf[4800];
    int peak_active = 0;
    synth_set_music(0);
    synth_set_location(LOC_TRILLIUM, 0);
    SfxId seq[5] = { SFX_SHOT, SFX_HIT, SFX_RELOAD, SFX_DECOY, SFX_LAUGH };
    int s, k;
    for (s = 0; s < 5; s++) {
        synth_play_sfx(seq[s]);
        synth_render_mono(abuf, 2400); /* 50ms overlap! */
        for (k = 0; k < 2400; k++) {
            int v = abuf[k] < 0 ? -abuf[k] : abuf[k];
            if (v > peak_active) peak_active = v;
        }
    }
    /* Render 1.0s after final SFX */
    int tail_peak = 0;
    for (s = 0; s < 10; s++) {
        synth_render_mono(abuf, 4800);
    }
    synth_render_mono(abuf, 4800);
    for (k = 0; k < 4800; k++) {
        int v = abuf[k] < 0 ? -abuf[k] : abuf[k];
        if (v > tail_peak) tail_peak = v;
    }
    printf("AUDIO_CHECK: active_peak=%d tail_peak=%d\n", peak_active, tail_peak);
    if (peak_active < 1000 || tail_peak != 0) {
        fprintf(stderr, "AUDIO_FAIL: stuck note or silence!\n");
        return 1;
    }
    printf("AUDIO_OK (tail_peak=0)\n");

    /* 2. Render all 9 verification screenshots */
    game_init(&g, NULL);
    step_n(&g, 110);
    gfx_render_game(&g, fb_logical);
    save_bmp_854x480("build/shots/wiiu_01_title.bmp", fb_logical);

    /* Location Select */
    tap_at(&g, BTN_TITLE_LOC.x + 20, BTN_TITLE_LOC.y + 10);
    step_n(&g, 8);
    gfx_render_game(&g, fb_logical);
    save_bmp_854x480("build/shots/wiiu_02_loc_select.bmp", fb_logical);

    /* Stage 1: Trillium Lake */
    tap_at(&g, BTN_LOC_CARD[LOC_TRILLIUM].x + 20, BTN_LOC_CARD[LOC_TRILLIUM].y + 20);
    step_n(&g, 12);
    tap_at(&g, 200, 100); /* skip intro */
    step_n(&g, 60);
    gfx_render_game(&g, fb_logical);
    save_bmp_854x480("build/shots/wiiu_03_trillium.bmp", fb_logical);

    /* Stage 2: Timberline Lodge */
    game_init(&g, NULL);
    tap_at(&g, BTN_TITLE_LOC.x + 20, BTN_TITLE_LOC.y + 10);
    step_n(&g, 8);
    tap_at(&g, BTN_LOC_CARD[LOC_TIMBERLINE].x + 20, BTN_LOC_CARD[LOC_TIMBERLINE].y + 20);
    step_n(&g, 12);
    tap_at(&g, 200, 100);
    step_n(&g, 60);
    gfx_render_game(&g, fb_logical);
    save_bmp_854x480("build/shots/wiiu_04_timberline.bmp", fb_logical);

    /* Stage 3: Ramona Falls */
    game_init(&g, NULL);
    tap_at(&g, BTN_TITLE_LOC.x + 20, BTN_TITLE_LOC.y + 10);
    step_n(&g, 8);
    tap_at(&g, BTN_LOC_CARD[LOC_RAMONA].x + 20, BTN_LOC_CARD[LOC_RAMONA].y + 20);
    step_n(&g, 12);
    tap_at(&g, 200, 100);
    step_n(&g, 60);
    gfx_render_game(&g, fb_logical);
    save_bmp_854x480("build/shots/wiiu_05_ramona.bmp", fb_logical);

    /* Stage 4: Lost Lake Camp */
    game_init(&g, NULL);
    tap_at(&g, BTN_TITLE_LOC.x + 20, BTN_TITLE_LOC.y + 10);
    step_n(&g, 8);
    tap_at(&g, BTN_LOC_CARD[LOC_LOSTLAKE].x + 20, BTN_LOC_CARD[LOC_LOSTLAKE].y + 20);
    step_n(&g, 12);
    tap_at(&g, 200, 100);
    step_n(&g, 60);
    gfx_render_game(&g, fb_logical);
    save_bmp_854x480("build/shots/wiiu_06_lostlake.bmp", fb_logical);

    /* Hit + Streak + Score Popup test on Trillium Lake! */
    g.cur_loc = LOC_TRILLIUM;
    g.p[0].streak = 3;
    g.p[0].score = 3500;
    g.hits_arr[0] = 1; g.hits_arr[1] = 1; g.hits_arr[2] = 1;
    g.ents[0].active = 1;
    g.ents[0].kind = ENT_GOLDEN;
    g.ents[0].state = SQ_ROAM;
    g.ents[0].x = 200; g.ents[0].y = 112; g.ents[0].cover_slot = 146;
    g.ents[1].active = 0;
    g.ents[2].active = 1;
    g.ents[2].kind = ENT_HIKER;
    g.ents[2].state = SQ_ROAM;
    g.ents[2].x = 112; g.ents[2].y = 124; g.ents[2].cover_slot = 146;
    g.p[0].touch_debounce = 0;
    tap_at(&g, 214, 126);
    step_n(&g, 4);
    gfx_render_game(&g, fb_logical);
    save_bmp_854x480("build/shots/wiiu_07_hit_streak.bmp", fb_logical);
    printf("HIT_TEST: score=%u streak=%u ammo=%u\n", (unsigned)g.p[0].score, (unsigned)g.p[0].streak, (unsigned)g.p[0].ammo);
    if (g.p[0].score <= 3500 || g.p[0].streak != 4 || g.p[0].ammo != 5) {
        fprintf(stderr, "HIT_TEST_FAIL!\n");
        return 1;
    }

    /* TV Standby Screen */
    gfx_render_tv_standby(fb_logical);
    save_bmp_854x480("build/shots/wiiu_08_tv_standby.bmp", fb_logical);

    /* DRC Wii Remote Mode Status Dashboard */
    g.input_mode = INPUT_WIIMOTE;
    g.p[0].ammo = 4;
    gfx_render_drc_status(&g, fb_logical);
    save_bmp_854x480("build/shots/wiiu_09_drc_wiimote_status.bmp", fb_logical);

    printf("AUTOTEST_OK (9 BMP shots generated)\n");
    return 0;
}

static void audio_cb(void *userdata, Uint8 *stream, int len) {
    (void)userdata;
    synth_render_mono((int16_t *)stream, len / (int)sizeof(int16_t));
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--autotest") == 0) {
        return run_autotest();
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("Mt. Hood 'Squatch Hunter (Wii U Desktop Harness)",
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 854, 480, 0);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STREAMING, FB_W, FB_H);

    SDL_AudioSpec want = {0}, have = {0};
    want.freq = SYNTH_RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = audio_cb;
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (dev) SDL_PauseAudioDevice(dev, 0);

    gfx_init();
    synth_init();
    Game g;
    game_init(&g, NULL);
    int running = 1;
    int mouse_down = 0;

    while (running) {
        InputFrame in;
        memset(&in, 0, sizeof(in));
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = 0;
            else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                mouse_down = 1;
                in.pressed = 1;
                in.x = (int16_t)(ev.button.x / 2);
                in.y = (int16_t)(ev.button.y / 2);
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                mouse_down = 0;
            } else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                if (ev.key.keysym.sym == SDLK_ESCAPE) running = 0;
                if (ev.key.keysym.sym == SDLK_r || ev.key.keysym.sym == SDLK_q || ev.key.keysym.sym == SDLK_e) {
                    in.reload_pressed = 1;
                    in.wii[0].reload = 1;
                }
                if (ev.key.keysym.sym == SDLK_p) { in.pause_pressed = 1; in.wii[0].pause = 1; }
                if (ev.key.keysym.sym == SDLK_TAB) in.wii[0].activity = 1;
            }
        }
        int mx, my;
        SDL_GetMouseState(&mx, &my);
        in.x = (int16_t)(mx / 2);
        in.y = (int16_t)(my / 2);
        in.down = (uint8_t)mouse_down;

        game_step(&g, &in);
        synth_set_music(g.music_track);
        synth_set_location(g.cur_loc, g.state == ST_WAVE_PLAY);
        synth_set_muted(g.muted);
        uint8_t sfx_id;
        while ((sfx_id = game_pop_sfx(&g)) != SFX_NONE) synth_play_sfx((SfxId)sfx_id);

        if (g.input_mode == INPUT_TOUCH) gfx_render_game(&g, fb_logical);
        else gfx_render_drc_status(&g, fb_logical);

        SDL_UpdateTexture(tex, NULL, fb_logical, FB_W * (int)sizeof(uint32_t));
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
    }

    if (dev) SDL_CloseAudioDevice(dev);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
