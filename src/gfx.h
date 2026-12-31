#ifndef GFX_H
#define GFX_H

#include "game.h"

/* Packs RGBA into big-endian 0xRRGGBBAA matching both Wii U GX2 UNORM_R8_G8_B8_A8
   and little-endian Linux SDL_PIXELFORMAT_RGBA8888! */
static inline uint32_t pack_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | (uint32_t)a;
}

void gfx_init(void);
void gfx_render_game(const Game *g, uint32_t *fb);
void gfx_render_tv_standby(uint32_t *fb);
void gfx_render_drc_status(const Game *g, uint32_t *fb);
int  gfx_is_fg_solid(LocationId loc, int x, int y);

#endif
