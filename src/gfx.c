#include "gfx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Pre-rendered caches for all 4 locations + title backdrop (tiny: ~400 KB each, 2 MB total on Wii U 2 GB RAM) */
static uint32_t bg_cache[NUM_LOCATIONS][FB_W * FB_H];
static uint32_t fg_layer[NUM_LOCATIONS][FB_W * FB_H]; /* alpha > 0 = opaque foreground cover */
static int      fg_min_y[NUM_LOCATIONS];
static uint32_t title_bg[FB_W * FB_H];
static uint32_t tv_standby_bg[FB_W * FB_H];
static uint8_t  gfx_ready = 0;

/* ============================================================================
 * Pixel Primitives
 * ============================================================================ */

static inline uint32_t lerp_rgb(uint32_t c0, uint32_t c1, float t) {
    if (t <= 0.0f) return c0;
    if (t >= 1.0f) return c1;
    int r0 = (int)((c0 >> 24) & 0xFF), g0 = (int)((c0 >> 16) & 0xFF), b0 = (int)((c0 >> 8) & 0xFF);
    int r1 = (int)((c1 >> 24) & 0xFF), g1 = (int)((c1 >> 16) & 0xFF), b1 = (int)((c1 >> 8) & 0xFF);
    uint8_t r = (uint8_t)(r0 + (r1 - r0) * t);
    uint8_t g = (uint8_t)(g0 + (g1 - g0) * t);
    uint8_t b = (uint8_t)(b0 + (b1 - b0) * t);
    return pack_rgba(r, g, b, 255);
}

static inline uint32_t blend_alpha(uint32_t dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    uint32_t dr = (dst >> 24) & 0xFFu;
    uint32_t dg = (dst >> 16) & 0xFFu;
    uint32_t db = (dst >> 8) & 0xFFu;
    uint32_t ia = 256u - (uint32_t)a;
    uint8_t or_ = (uint8_t)(((uint32_t)r * a + dr * ia) >> 8);
    uint8_t og_ = (uint8_t)(((uint32_t)g * a + dg * ia) >> 8);
    uint8_t ob_ = (uint8_t)(((uint32_t)b * a + db * ia) >> 8);
    return pack_rgba(or_, og_, ob_, 255);
}

static inline void put_px(uint32_t *fb, int x, int y, uint32_t c) {
    if ((unsigned)x < FB_W && (unsigned)y < FB_H) {
        fb[y * FB_W + x] = c;
    }
}

static inline void put_px_blend(uint32_t *fb, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if ((unsigned)x < FB_W && (unsigned)y < FB_H) {
        uint32_t *p = &fb[y * FB_W + x];
        *p = blend_alpha(*p, r, g, b, a);
    }
}

static void fill_rect(uint32_t *fb, int x, int y, int w, int h, uint32_t c) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w) > FB_W ? FB_W : (x + w);
    int y1 = (y + h) > FB_H ? FB_H : (y + h);
    int iy, ix;
    for (iy = y0; iy < y1; iy++) {
        uint32_t *row = &fb[iy * FB_W];
        for (ix = x0; ix < x1; ix++) row[ix] = c;
    }
}

static void fill_rect_blend(uint32_t *fb, int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w) > FB_W ? FB_W : (x + w);
    int y1 = (y + h) > FB_H ? FB_H : (y + h);
    int iy, ix;
    for (iy = y0; iy < y1; iy++) {
        uint32_t *row = &fb[iy * FB_W];
        for (ix = x0; ix < x1; ix++) row[ix] = blend_alpha(row[ix], r, g, b, a);
    }
}

static void draw_rect_outline(uint32_t *fb, int x, int y, int w, int h, uint32_t c) {
    fill_rect(fb, x, y, w, 1, c);
    fill_rect(fb, x, y + h - 1, w, 1, c);
    fill_rect(fb, x, y, 1, h, c);
    fill_rect(fb, x + w - 1, y, 1, h, c);
}

static void draw_circle_outline(uint32_t *fb, int cx, int cy, int r, uint32_t c) {
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        put_px(fb, cx + x, cy + y, c);
        put_px(fb, cx + y, cy + x, c);
        put_px(fb, cx - y, cy + x, c);
        put_px(fb, cx - x, cy + y, c);
        put_px(fb, cx - x, cy - y, c);
        put_px(fb, cx - y, cy - x, c);
        put_px(fb, cx + y, cy - x, c);
        put_px(fb, cx + x, cy - y, c);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x + 1); }
    }
}

static uint32_t hash2(int x, int y) {
    uint32_t n = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return n ^ (n >> 16);
}

/* ============================================================================
 * Crisp 5x7 Bitmap Font
 * ============================================================================ */

static const uint8_t *glyph_5x7(char ch) {
    static const uint8_t G_SPACE[7] = {0,0,0,0,0,0,0};
    static const uint8_t G_0[7] = {0x0E,0x13,0x15,0x15,0x19,0x11,0x0E};
    static const uint8_t G_1[7] = {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E};
    static const uint8_t G_2[7] = {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F};
    static const uint8_t G_3[7] = {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E};
    static const uint8_t G_4[7] = {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02};
    static const uint8_t G_5[7] = {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E};
    static const uint8_t G_6[7] = {0x0E,0x10,0x1E,0x11,0x11,0x11,0x0E};
    static const uint8_t G_7[7] = {0x1F,0x01,0x02,0x04,0x08,0x08,0x08};
    static const uint8_t G_8[7] = {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E};
    static const uint8_t G_9[7] = {0x0E,0x11,0x11,0x0F,0x01,0x01,0x0E};
    static const uint8_t G_A[7] = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11};
    static const uint8_t G_B[7] = {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E};
    static const uint8_t G_C[7] = {0x0F,0x10,0x10,0x10,0x10,0x10,0x0F};
    static const uint8_t G_D[7] = {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E};
    static const uint8_t G_E[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F};
    static const uint8_t G_F[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10};
    static const uint8_t G_G[7] = {0x0F,0x10,0x10,0x17,0x11,0x11,0x0E};
    static const uint8_t G_H[7] = {0x11,0x11,0x11,0x1F,0x11,0x11,0x11};
    static const uint8_t G_I[7] = {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E};
    static const uint8_t G_J[7] = {0x07,0x02,0x02,0x02,0x12,0x12,0x0C};
    static const uint8_t G_K[7] = {0x11,0x12,0x14,0x18,0x14,0x12,0x11};
    static const uint8_t G_L[7] = {0x10,0x10,0x10,0x10,0x10,0x10,0x1F};
    static const uint8_t G_M[7] = {0x11,0x1B,0x15,0x15,0x11,0x11,0x11};
    static const uint8_t G_N[7] = {0x11,0x19,0x15,0x13,0x11,0x11,0x11};
    static const uint8_t G_O[7] = {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E};
    static const uint8_t G_P[7] = {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10};
    static const uint8_t G_Q[7] = {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D};
    static const uint8_t G_R[7] = {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11};
    static const uint8_t G_S[7] = {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E};
    static const uint8_t G_T[7] = {0x1F,0x04,0x04,0x04,0x04,0x04,0x04};
    static const uint8_t G_U[7] = {0x11,0x11,0x11,0x11,0x11,0x11,0x0E};
    static const uint8_t G_V[7] = {0x11,0x11,0x11,0x11,0x11,0x0A,0x04};
    static const uint8_t G_W[7] = {0x11,0x11,0x11,0x15,0x15,0x1B,0x11};
    static const uint8_t G_X[7] = {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11};
    static const uint8_t G_Y[7] = {0x11,0x11,0x0A,0x04,0x04,0x04,0x04};
    static const uint8_t G_Z[7] = {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F};
    static const uint8_t G_APO[7]  = {0x04,0x04,0x08,0x00,0x00,0x00,0x00};
    static const uint8_t G_DOT[7]  = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
    static const uint8_t G_COL[7]  = {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00};
    static const uint8_t G_DASH[7] = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00};
    static const uint8_t G_PLUS[7] = {0x00,0x04,0x04,0x1F,0x04,0x04,0x00};
    static const uint8_t G_EXCL[7] = {0x04,0x04,0x04,0x04,0x04,0x00,0x04};
    static const uint8_t G_SLSH[7]  = {0x01,0x02,0x02,0x04,0x08,0x08,0x10};
    static const uint8_t G_EQ[7]    = {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00};
    static const uint8_t G_COMMA[7] = {0x00,0x00,0x00,0x00,0x0C,0x04,0x08};
    static const uint8_t G_QMARK[7] = {0x0E,0x11,0x01,0x06,0x04,0x00,0x04};
    static const uint8_t G_AMP[7]   = {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D};

    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    switch (ch) {
        case '0': return G_0; case '1': return G_1; case '2': return G_2; case '3': return G_3;
        case '4': return G_4; case '5': return G_5; case '6': return G_6; case '7': return G_7;
        case '8': return G_8; case '9': return G_9;
        case 'A': return G_A; case 'B': return G_B; case 'C': return G_C; case 'D': return G_D;
        case 'E': return G_E; case 'F': return G_F; case 'G': return G_G; case 'H': return G_H;
        case 'I': return G_I; case 'J': return G_J; case 'K': return G_K; case 'L': return G_L;
        case 'M': return G_M; case 'N': return G_N; case 'O': return G_O; case 'P': return G_P;
        case 'Q': return G_Q; case 'R': return G_R; case 'S': return G_S; case 'T': return G_T;
        case 'U': return G_U; case 'V': return G_V; case 'W': return G_W; case 'X': return G_X;
        case 'Y': return G_Y; case 'Z': return G_Z;
        case '\'': return G_APO; case '.': return G_DOT; case ':': return G_COL;
        case '-': return G_DASH; case '+': return G_PLUS; case '!': return G_EXCL;
        case '/': return G_SLSH; case '=': return G_EQ;
        case ',': return G_COMMA; case '?': return G_QMARK; case '&': return G_AMP;
        default: return G_SPACE;
    }
}

static int text_width(const char *s, int scale) {
    int n = (int)strlen(s);
    if (n <= 0) return 0;
    return n * 6 * scale - scale;
}

static void draw_text(uint32_t *fb, int x, int y, const char *s, uint32_t col, int scale, uint32_t shadow) {
    int cx = x;
    const char *p;
    if (shadow) {
        for (p = s; *p; p++) {
            const uint8_t *g = glyph_5x7(*p);
            int ry, rx;
            for (ry = 0; ry < 7; ry++) {
                for (rx = 0; rx < 5; rx++) {
                    if (g[ry] & (1 << (4 - rx))) {
                        fill_rect(fb, cx + rx * scale + 1, y + ry * scale + 1, scale, scale, shadow);
                    }
                }
            }
            cx += 6 * scale;
        }
    }
    cx = x;
    for (p = s; *p; p++) {
        const uint8_t *g = glyph_5x7(*p);
        int ry, rx;
        for (ry = 0; ry < 7; ry++) {
            for (rx = 0; rx < 5; rx++) {
                if (g[ry] & (1 << (4 - rx))) {
                    fill_rect(fb, cx + rx * scale, y + ry * scale, scale, scale, col);
                }
            }
        }
        cx += 6 * scale;
    }
}

static void draw_text_center(uint32_t *fb, int cx, int y, const char *s, uint32_t col, int scale, uint32_t shadow) {
    draw_text(fb, cx - text_width(s, scale) / 2, y, s, col, scale, shadow);
}

/* ============================================================================
 * 16-bit Scenic Drawing Helpers
 * ============================================================================ */

static void draw_sky_grad(uint32_t *fb, int y0, int y1, uint32_t c_top, uint32_t c_bot) {
    int y;
    int h = y1 - y0;
    if (h <= 0) return;
    for (y = y0; y < y1; y++) {
        uint32_t c = lerp_rgb(c_top, c_bot, (float)(y - y0) / (float)h);
        fill_rect(fb, 0, y, FB_W, 1, c);
    }
}

static void draw_cloud(uint32_t *fb, int cx, int cy, int w, uint32_t c_top, uint32_t c_mid, uint32_t c_bot) {
    int dx, dy;
    for (dx = -w; dx <= w; dx++) {
        float t = (float)(dx + w) / (float)(2 * w);
        int h = (int)(4.0f + 7.0f * sinf(t * 3.14159f) + 2.5f * sinf(t * 9.42f));
        for (dy = 0; dy < h; dy++) {
            int y = cy - dy;
            uint32_t c = (dy < 2) ? c_bot : ((dy < h - 2) ? c_mid : c_top);
            put_px(fb, cx + dx, y, c);
        }
    }
}

static void draw_mt_hood_16bit(uint32_t *fb, int cx, int peak_y, int base_y, int wl, int wr,
                               uint32_t snow_lit, uint32_t snow_shd, uint32_t rock_lit, uint32_t rock_shd) {
    int y;
    int h = base_y - peak_y;
    if (h <= 0) return;
    for (y = peak_y; y < base_y; y++) {
        float t = (float)(y - peak_y) / (float)h;
        float lx_f = (float)wl * powf(t, 1.05f);
        float rx_f = (float)wr * powf(t, 1.02f);
        /* Iconic Illumination Rock shoulder on west flank + Steel Cliff bump */
        if (t > 0.28f && t < 0.56f) lx_f += 8.0f * sinf((t - 0.28f) / 0.28f * 3.14159f);
        if (t > 0.44f && t < 0.72f) rx_f += 5.0f * sinf((t - 0.44f) / 0.28f * 3.14159f);
        int lx = cx - (int)lx_f;
        int rx = cx + (int)rx_f;
        int ridge_x = cx - (int)(t * 16.0f) + (int)(sinf(t * 9.0f) * 3.0f);
        int x;
        for (x = lx; x <= rx; x++) {
            float nx = (float)(x - cx) / (float)(wl > 0 ? wl : 1);
            /* Organic jagged alpine snowline that depends on both x and y! */
            float snow_lim = 0.60f + 0.14f * sinf((float)x * 0.11f) + 0.08f * cosf((float)x * 0.27f + (float)y * 0.09f);
            float ridge_noise = sinf((float)(x - ridge_x) * 0.28f + t * 5.2f) * 0.5f +
                                cosf((float)x * 0.19f - (float)y * 0.14f) * 0.5f;
            uint32_t hval = hash2(x, y);
            float dither = ((float)(hval & 15) / 15.0f) * 0.04f;
            if (x < ridge_x) {
                /* Shaded west glacial flank */
                float w_snow = snow_lim - 0.05f + 0.06f * ridge_noise;
                if (t + dither < w_snow) {
                    if (t < 0.26f || ridge_noise > 0.30f) {
                        put_px(fb, x, y, lerp_rgb(snow_shd, snow_lit, 0.32f));
                    } else {
                        put_px(fb, x, y, lerp_rgb(snow_shd, rock_shd, (ridge_noise < -0.35f) ? 0.35f : 0.08f));
                    }
                } else {
                    put_px(fb, x, y, (ridge_noise > 0.15f) ? lerp_rgb(rock_shd, snow_shd, 0.22f) : rock_shd);
                }
            } else {
                /* Sunlit south/east snowy face with natural rocky chutes */
                float chute = sinf((nx * 14.0f) - t * 6.5f) * cosf(nx * 6.0f + t * 3.0f);
                if (t + dither < snow_lim) {
                    if (t > 0.24f && chute > 0.58f) {
                        put_px(fb, x, y, lerp_rgb(snow_shd, rock_lit, 0.45f));
                    } else if (t > 0.42f && chute > 0.38f) {
                        put_px(fb, x, y, snow_shd);
                    } else {
                        put_px(fb, x, y, (hval & 15) == 0 ? snow_shd : snow_lit);
                    }
                } else {
                    if (chute < -0.35f && t < snow_lim + 0.16f) {
                        put_px(fb, x, y, snow_shd); /* Snow fingers extending down gullies! */
                    } else {
                        put_px(fb, x, y, (chute > 0.12f) ? rock_lit : lerp_rgb(rock_lit, rock_shd, 0.48f));
                    }
                }
            }
        }
    }
}

static void draw_pine_16bit(uint32_t *fb, int cx, int top_y, int bot_y, int half_w,
                            uint32_t c_dark, uint32_t c_mid, uint32_t c_hi, uint32_t c_snow) {
    int h = bot_y - top_y;
    int y;
    if (h <= 2) return;
    int trunk_w = half_w / 6;
    if (trunk_w < 1) trunk_w = 1;
    fill_rect(fb, cx - trunk_w, bot_y - h / 8, trunk_w * 2 + 1, h / 8 + 2, pack_rgba(62, 40, 26, 255));
    int tier_h = h / 7;
    if (tier_h < 5) tier_h = 5;
    for (y = top_y; y < bot_y; y++) {
        float t = (float)(y - top_y) / (float)h;
        int ty = (y - top_y) % tier_h;
        float bough = 0.58f + 0.48f * ((float)ty / (float)tier_h);
        int w = (int)(half_w * (0.12f + 0.88f * t) * bough);
        if (w < 1) w = 1;
        int x;
        for (x = cx - w; x <= cx + w; x++) {
            uint32_t c;
            if (c_snow && ty <= 1 && x > cx - w / 3) {
                c = c_snow;
            } else if (x > cx + w - 3) {
                c = c_hi;
            } else if (x < cx - w / 3) {
                c = c_dark;
            } else {
                c = ((hash2(x, y) & 3) == 0) ? c_dark : c_mid;
            }
            put_px(fb, x, y, c);
        }
    }
}

static void draw_fg_bushes(uint32_t *fg, int base_y, uint32_t c_dark, uint32_t c_mid, uint32_t c_hi, uint32_t c_tip) {
    int x, y;
    for (x = 0; x < FB_W; x++) {
        float wave = 7.0f * fabsf(sinf((float)x * 0.095f)) + 4.0f * fabsf(sinf((float)x * 0.23f));
        int top = base_y - (int)wave;
        for (y = top; y < HUD_Y; y++) {
            if (y < 0) continue;
            int dy = y - top;
            uint32_t hv = hash2(x, y);
            uint32_t c;
            if (dy == 0) c = c_tip;
            else if (dy < 4) c = (hv & 3) == 0 ? c_tip : c_hi;
            else if (dy < 12) c = (hv & 3) == 0 ? c_dark : c_mid;
            else c = (hv & 5) == 0 ? c_mid : c_dark;
            put_px(fg, x, y, c);
        }
    }
}

static void draw_fg_boulder(uint32_t *fg, int cx, int base_y, int rx, int ry,
                            uint32_t c_dark, uint32_t c_mid, uint32_t c_hi) {
    int x, y;
    for (y = base_y - ry; y < base_y + ry / 3 && y < HUD_Y; y++) {
        float ny = (float)(y - base_y + ry * 0.2f) / (float)ry;
        if (ny * ny >= 1.0f) continue;
        int hw = (int)(rx * sqrtf(1.0f - ny * ny));
        for (x = cx - hw; x <= cx + hw; x++) {
            if (x < 0 || x >= FB_W) continue;
            float nx = (float)(x - cx) / (float)(rx > 0 ? rx : 1);
            uint32_t c = (ny < -0.35f && nx > -0.25f) ? c_hi : (nx < -0.15f ? c_dark : c_mid);
            if ((hash2(x, y) & 7) == 0) c = lerp_rgb(c, c_dark, 0.25f);
            put_px(fg, x, y, c);
        }
    }
}

/* ============================================================================
 * Build the 4 Signature Mt. Hood 16-bit Widescreen Locations + Title/TV
 * ============================================================================ */

static void build_trillium(uint32_t *bg, uint32_t *fg) {
    int x, y;
    /* Dawn Mist alpenglow sky */
    draw_sky_grad(bg, 0, 118, pack_rgba(58, 96, 168, 255), pack_rgba(244, 174, 134, 255));
    draw_cloud(bg, 72, 34, 34, pack_rgba(255, 244, 232, 255), pack_rgba(248, 198, 172, 255), pack_rgba(196, 146, 152, 255));
    draw_cloud(bg, 346, 28, 42, pack_rgba(255, 244, 232, 255), pack_rgba(248, 198, 172, 255), pack_rgba(196, 146, 152, 255));
    draw_cloud(bg, 148, 48, 24, pack_rgba(255, 236, 224, 255), pack_rgba(236, 178, 160, 255), pack_rgba(186, 136, 146, 255));

    /* Distant blue Cascade foothills */
    for (x = 0; x < FB_W; x++) {
        int hy = 104 - (int)(10.0f * sinf(x * 0.014f) + 5.0f * cosf(x * 0.033f));
        fill_rect(bg, x, hy, 1, 116 - hy, pack_rgba(62, 82, 122, 255));
    }

    /* Iconic Mt. Hood centered with dawn alpenglow snow */
    draw_mt_hood_16bit(bg, 214, 16, 114, 108, 116,
                       pack_rgba(255, 242, 232, 255), pack_rgba(138, 156, 202, 255),
                       pack_rgba(142, 108, 112, 255), pack_rgba(68, 66, 94, 255));

    /* Midground pine shoreline */
    for (x = 4; x < FB_W; x += 14) {
        int h = 24 + (int)(hash2(x, 3) % 14);
        draw_pine_16bit(bg, x, 118 - h, 120, 10,
                        pack_rgba(18, 52, 34, 255), pack_rgba(32, 82, 50, 255), pack_rgba(58, 118, 68, 255), 0);
    }

    /* Shimmering Trillium Lake surface with upside-down Mt. Hood reflection! */
    for (y = 118; y < 176; y++) {
        float t = (float)(y - 118) / 56.0f;
        uint32_t wcol = lerp_rgb(pack_rgba(74, 112, 168, 255), pack_rgba(24, 52, 98, 255), t);
        for (x = 0; x < FB_W; x++) {
            uint32_t c = wcol;
            int ry = 114 - (y - 118) * 14 / 10;
            if (ry >= 16 && ry < 114) {
                /* Rippled mirror sample */
                int rx = x + (int)(2.5f * sinf((float)y * 0.65f));
                if ((unsigned)rx < FB_W) {
                    c = lerp_rgb(bg[ry * FB_W + rx], wcol, 0.42f + 0.25f * t);
                }
            }
            if ((y % 4) == 0 && ((x + y * 3) % 29) < 8) c = lerp_rgb(c, pack_rgba(255, 224, 198, 255), 0.35f);
            put_px(bg, x, y, c);
        }
    }

    /* Towering framing Douglas firs left & right */
    draw_pine_16bit(bg, 14, 34, 168, 24, pack_rgba(14, 42, 28, 255), pack_rgba(26, 72, 42, 255), pack_rgba(52, 108, 62, 255), 0);
    draw_pine_16bit(bg, 412, 38, 168, 24, pack_rgba(14, 42, 28, 255), pack_rgba(26, 72, 42, 255), pack_rgba(52, 108, 62, 255), 0);

    /* Weathered wooden fishing dock on left bank */
    for (x = 0; x < 96; x++) {
        uint32_t plank = (x % 8 == 0) ? pack_rgba(74, 48, 30, 255) : pack_rgba(148, 104, 68, 255);
        fill_rect(bg, x, 148, 1, 7, plank);
        put_px(bg, x, 148, pack_rgba(216, 174, 128, 255));
        put_px(bg, x, 155, pack_rgba(62, 40, 24, 255));
    }
    for (x = 12; x <= 84; x += 36) {
        fill_rect(bg, x, 138, 8, 38, pack_rgba(88, 58, 36, 255));
        fill_rect(bg, x + 2, 138, 4, 38, pack_rgba(134, 92, 58, 255));
        fill_rect(bg, x, 138, 8, 2, pack_rgba(202, 160, 114, 255));
    }

    /* Foreground lush shoreline bushes + cattails (true peek-a-boo cover!) */
    memset(fg, 0, FB_W * FB_H * sizeof(uint32_t));
    draw_fg_bushes(fg, 168, pack_rgba(16, 52, 28, 255), pack_rgba(32, 92, 44, 255),
                   pack_rgba(68, 142, 62, 255), pack_rgba(128, 188, 84, 255));
    /* Cattails on right foreground */
    for (x = 326; x <= 394; x += 17) {
        fill_rect(fg, x, 138, 2, 34, pack_rgba(44, 98, 46, 255));
        fill_rect(fg, x - 1, 140, 4, 11, pack_rgba(102, 58, 32, 255));
        put_px(fg, x, 141, pack_rgba(154, 96, 56, 255));
    }
}

static void build_timberline(uint32_t *bg, uint32_t *fg) {
    int x, y;
    /* Crisp high-altitude alpine blue sky all the way down behind pines (zero black band!) */
    draw_sky_grad(bg, 0, HUD_Y, pack_rgba(42, 108, 206, 255), pack_rgba(162, 216, 252, 255));
    draw_cloud(bg, 60, 32, 30, pack_rgba(255, 255, 255, 255), pack_rgba(224, 238, 252, 255), pack_rgba(170, 202, 234, 255));
    draw_cloud(bg, 146, 52, 22, pack_rgba(255, 255, 255, 255), pack_rgba(224, 238, 252, 255), pack_rgba(170, 202, 234, 255));

    /* FULL UNOBSTRUCTED snowy Mt. Hood sweeping seamlessly down behind Timberline pines! */
    draw_mt_hood_16bit(bg, 286, 12, 152, 156, 160,
                       pack_rgba(255, 255, 255, 255), pack_rgba(158, 198, 236, 255),
                       pack_rgba(128, 134, 156, 255), pack_rgba(72, 86, 116, 255));

    /* Soft distant alpine snow ridge behind pine trunks */
    for (x = 0; x < FB_W; x++) {
        int hy = 152 - (int)(5.0f * sinf(x * 0.018f));
        fill_rect(bg, x, hy, 1, HUD_Y - hy, pack_rgba(196, 220, 244, 255));
    }

    /* Soft rolling snow-dusted alpine treeline spanning right of lodge (ZERO white cutout box!) */
    for (x = 172; x < FB_W; x += 15) {
        int h = 34 + (int)(hash2(x, 11) % 18);
        draw_pine_16bit(bg, x, 174 - h, 178, 12,
                        pack_rgba(18, 52, 38, 255), pack_rgba(34, 88, 58, 255),
                        pack_rgba(62, 128, 82, 255), pack_rgba(232, 246, 255, 255));
    }
    /* Larger layered evergreens framing far right & far left */
    draw_pine_16bit(bg, 16, 92, 178, 22, pack_rgba(14, 44, 34, 255), pack_rgba(28, 78, 52, 255),
                    pack_rgba(58, 118, 78, 255), pack_rgba(236, 248, 255, 255));
    draw_pine_16bit(bg, 386, 102, 178, 20, pack_rgba(14, 44, 34, 255), pack_rgba(28, 78, 52, 255),
                    pack_rgba(58, 118, 78, 255), pack_rgba(236, 248, 255, 255));
    draw_pine_16bit(bg, 414, 86, 178, 24, pack_rgba(12, 38, 30, 255), pack_rgba(26, 72, 48, 255),
                    pack_rgba(54, 112, 74, 255), pack_rgba(238, 248, 255, 255));

    /* Historic TIMBERLINE LODGE nestled seamlessly on left-center (cols 28..184, flush on foreground ridge!) */
    int lx = 28, lw = 156;
    fill_rect(bg, lx + 64, 92, 28, 32, pack_rgba(88, 82, 80, 255));
    for (y = 94; y < 122; y += 5) {
        for (x = lx + 66; x < lx + 90; x += 8) {
            fill_rect(bg, x + (((y / 5) & 1) ? 3 : 0), y, 5, 3, pack_rgba(126, 118, 114, 255));
        }
    }
    for (y = 104; y < 136; y++) {
        int dy = y - 104;
        int hw = 14 + (dy * 42) / 32;
        int cx = lx + 78;
        uint32_t rc = ((dy % 4) == 0) ? pack_rgba(74, 42, 28, 255) : pack_rgba(118, 66, 38, 255);
        fill_rect(bg, cx - hw, y, hw * 2, 1, rc);
        fill_rect(bg, cx - hw, y, 3, 1, pack_rgba(238, 246, 255, 255));
        fill_rect(bg, cx + hw - 3, y, 3, 1, pack_rgba(238, 246, 255, 255));
    }
    fill_rect(bg, lx, 126, lw, 10, pack_rgba(98, 54, 32, 255));
    fill_rect(bg, lx - 2, 126, lw + 4, 3, pack_rgba(242, 250, 255, 255));
    fill_rect(bg, lx + 2, 136, lw - 4, 42, pack_rgba(138, 82, 46, 255));
    for (y = 138; y < 176; y += 5) {
        fill_rect(bg, lx + 2, y, lw - 4, 1, pack_rgba(96, 54, 30, 255));
    }
    for (x = lx + 12; x <= lx + lw - 24; x += 20) {
        if (x >= lx + 64 && x <= lx + 86) continue;
        fill_rect(bg, x, 143, 12, 11, pack_rgba(62, 34, 20, 255));
        fill_rect(bg, x + 1, 144, 10, 9, pack_rgba(255, 206, 88, 255));
        fill_rect(bg, x + 5, 144, 2, 9, pack_rgba(62, 34, 20, 255));
        fill_rect(bg, x + 1, 148, 10, 1, pack_rgba(62, 34, 20, 255));
    }
    for (x = lx + 64; x <= lx + 82; x += 14) {
        fill_rect(bg, x, 141, 9, 9, pack_rgba(62, 34, 20, 255));
        fill_rect(bg, x + 1, 142, 7, 7, pack_rgba(255, 214, 104, 255));
    }
    fill_rect(bg, lx + 64, 155, 28, 23, pack_rgba(78, 72, 70, 255));
    fill_rect(bg, lx + 68, 158, 20, 20, pack_rgba(248, 198, 92, 255));
    fill_rect(bg, lx + 77, 158, 2, 20, pack_rgba(78, 48, 26, 255));

    memset(fg, 0, FB_W * FB_H * sizeof(uint32_t));
    draw_fg_bushes(fg, 170, pack_rgba(20, 56, 40, 255), pack_rgba(38, 96, 62, 255),
                   pack_rgba(84, 144, 96, 255), pack_rgba(238, 248, 255, 255));
    draw_fg_boulder(fg, 250, 170, 20, 12, pack_rgba(92, 108, 132, 255), pack_rgba(148, 170, 196, 255), pack_rgba(244, 250, 255, 255));
}

static void build_ramona(uint32_t *bg, uint32_t *fg) {
    int x, y;
    draw_sky_grad(bg, 0, 160, pack_rgba(18, 66, 64, 255), pack_rgba(38, 108, 88, 255));

    /* Columnar basalt cliffs with natural moss patches & organic stepped top */
    for (y = 8; y < 168; y++) {
        int edge_w = (int)(10.0f * sinf((float)y * 0.08f));
        for (x = 58 + edge_w; x < 369 - edge_w; x++) {
            int col = x % 14;
            uint32_t hv = hash2(x, y);
            uint32_t c;
            if (col == 0) c = pack_rgba(28, 34, 38, 255);
            else if (col <= 2) c = pack_rgba(78, 88, 92, 255);
            else c = pack_rgba(52, 58, 64, 255);
            if (((hv & 15) < 4) || sinf((float)x * 0.09f + (float)y * 0.14f) > 0.52f) {
                c = lerp_rgb(c, pack_rgba(44, 96, 48, 255), 0.55f); /* Lush Oregon moss! */
            }
            put_px(bg, x, y, c);
        }
    }

    /* Iconic Stepped RAMONA FALLS organic fan cascade! */
    for (y = 12; y < 156; y++) {
        float t = (float)(y - 12) / 144.0f;
        int ledge_y = (y - 12) % 24;
        float flare = 24.0f + 96.0f * powf(t, 0.92f) + 7.0f * sinf(t * 18.8f);
        int hw = (int)flare;
        for (x = 214 - hw; x <= 214 + hw; x++) {
            float nx = (float)(x - 214) / (float)(hw > 0 ? hw : 1);
            float streak = sinf(nx * 28.0f + sinf((float)y * 0.11f) * 0.9f);
            uint32_t hv = hash2(x, y >> 1);
            uint32_t c;
            if (fabsf(nx) > 0.93f) {
                c = lerp_rgb(pack_rgba(68, 152, 198, 255), pack_rgba(52, 62, 68, 255), 0.4f);
            } else if (ledge_y < 3 && (hv & 3) != 0) {
                c = pack_rgba(242, 252, 255, 255); /* Foamy cascade crest */
            } else if (streak > 0.35f) {
                c = pack_rgba(218, 246, 255, 255);
            } else if (streak > -0.15f) {
                c = pack_rgba(128, 204, 232, 255);
            } else {
                c = pack_rgba(56, 138, 184, 255);
            }
            put_px(bg, x, y, c);
        }
    }

    /* Misty creek pool at base of falls */
    for (y = 154; y < 178; y++) {
        float t = (float)(y - 154) / 24.0f;
        uint32_t wc = lerp_rgb(pack_rgba(182, 236, 248, 255), pack_rgba(44, 114, 148, 255), t);
        for (x = 64; x < 363; x++) {
            uint32_t c = ((y < 158 && ((hash2(x >> 2, y) & 3) != 0)) || ((hash2(x >> 1, y) & 15) == 0))
                         ? pack_rgba(238, 252, 255, 255) : wc;
            put_px(bg, x, y, c);
        }
    }

    /* Towering Douglas firs framing canyon (drawn AFTER cliffs to hide side edges organically!) */
    draw_pine_16bit(bg, 18, 4, 178, 28, pack_rgba(10, 38, 26, 255), pack_rgba(22, 68, 42, 255), pack_rgba(48, 118, 62, 255), 0);
    draw_pine_16bit(bg, 56, 16, 178, 26, pack_rgba(12, 42, 28, 255), pack_rgba(26, 78, 46, 255), pack_rgba(54, 126, 68, 255), 0);
    draw_pine_16bit(bg, 370, 14, 178, 26, pack_rgba(12, 42, 28, 255), pack_rgba(26, 78, 46, 255), pack_rgba(54, 126, 68, 255), 0);
    draw_pine_16bit(bg, 408, 2, 178, 28, pack_rgba(10, 38, 26, 255), pack_rgba(22, 68, 42, 255), pack_rgba(48, 118, 62, 255), 0);

    /* Giant Pacific Northwest mossy ferns & boulders */
    memset(fg, 0, FB_W * FB_H * sizeof(uint32_t));
    draw_fg_bushes(fg, 168, pack_rgba(14, 48, 26, 255), pack_rgba(28, 92, 42, 255),
                   pack_rgba(62, 148, 58, 255), pack_rgba(122, 196, 82, 255));
    draw_fg_boulder(fg, 96, 170, 24, 14, pack_rgba(44, 52, 54, 255), pack_rgba(78, 86, 88, 255), pack_rgba(88, 134, 68, 255));
    draw_fg_boulder(fg, 330, 170, 24, 14, pack_rgba(44, 52, 54, 255), pack_rgba(78, 86, 88, 255), pack_rgba(88, 134, 68, 255));
}

static void build_lostlake(uint32_t *bg, uint32_t *fg) {
    int x, y, i;
    /* Starry deep twilight indigo sky with naturally scattered stars */
    draw_sky_grad(bg, 0, 128, pack_rgba(10, 16, 48, 255), pack_rgba(36, 56, 118, 255));
    for (i = 0; i < 38; i++) {
        int sx = 8 + (int)(hash2(i, 71) % (FB_W - 16));
        int sy = 6 + (int)(hash2(i, 113) % 72);
        put_px(bg, sx, sy, pack_rgba(255, 250, 232, 255));
        if ((i % 7) == 0) {
            put_px(bg, sx + 1, sy, pack_rgba(196, 212, 255, 255));
            put_px(bg, sx, sy + 1, pack_rgba(196, 212, 255, 255));
        }
    }
    /* Glowing crescent moon */
    for (y = -11; y <= 11; y++) {
        for (x = -11; x <= 11; x++) {
            int d1 = x * x + y * y;
            int d2 = (x - 5) * (x - 5) + (y + 2) * (y + 2);
            if (d1 <= 96 && d2 > 76) {
                put_px(bg, 344 + x, 36 + y, pack_rgba(255, 246, 206, 255));
            }
        }
    }

    draw_mt_hood_16bit(bg, 214, 26, 124, 112, 118,
                       pack_rgba(182, 208, 242, 255), pack_rgba(44, 66, 116, 255),
                       pack_rgba(54, 68, 102, 255), pack_rgba(22, 32, 58, 255));

    for (x = 4; x < FB_W; x += 14) {
        int h = 24 + (int)(hash2(x, 23) % 14);
        draw_pine_16bit(bg, x, 126 - h, 130, 10,
                        pack_rgba(8, 18, 26, 255), pack_rgba(14, 34, 34, 255), pack_rgba(26, 56, 48, 255), 0);
    }

    for (y = 128; y < 148; y++) {
        for (x = 0; x < FB_W; x++) {
            uint32_t c = lerp_rgb(pack_rgba(20, 34, 78, 255), pack_rgba(10, 18, 42, 255), (float)(y - 128) / 20.0f);
            if (x >= 186 && x <= 246 && (y % 3) == 0 && (int)(hash2(x >> 2, y) & 3) != 0) {
                c = pack_rgba(204, 220, 246, 255);
            }
            put_px(bg, x, y, c);
        }
    }

    for (y = 148; y < 180; y++) {
        for (x = 0; x < FB_W; x++) {
            float dx = (float)(x - 274) / 96.0f;
            float dy = (float)(y - 160) / 30.0f;
            float dist = sqrtf(dx * dx + dy * dy);
            float dx2 = (float)(x - 116) / 68.0f;
            float d2 = sqrtf(dx2 * dx2 + dy * dy);
            uint32_t g = pack_rgba(26, 22, 24, 255);
            if (dist < 1.0f) g = lerp_rgb(pack_rgba(164, 82, 34, 255), g, dist);
            if (d2 < 1.0f) g = lerp_rgb(pack_rgba(148, 92, 36, 255), g, d2);
            if ((hash2(x, y) & 7) == 0) g = lerp_rgb(g, pack_rgba(12, 10, 14, 255), 0.35f);
            put_px(bg, x, y, g);
        }
    }

    for (y = 122; y < 166; y++) {
        int dy = y - 122;
        int hw = 2 + (dy * 34) / 44;
        int cx = 116;
        for (x = cx - hw; x <= cx + hw; x++) {
            uint32_t c;
            if (x == cx - hw || x == cx + hw) c = pack_rgba(92, 42, 20, 255);
            else if (dy > 16 && abs(x - cx) < (dy - 14) / 2) c = pack_rgba(92, 28, 16, 255);
            else c = lerp_rgb(pack_rgba(255, 226, 114, 255), pack_rgba(218, 118, 42, 255), (float)abs(x - cx) / (float)(hw > 0 ? hw : 1));
            put_px(bg, x, y, c);
        }
    }

    for (x = 252; x <= 296; x += 7) {
        fill_rect(bg, x, 158, 6, 6, pack_rgba(88, 82, 80, 255));
        fill_rect(bg, x + 1, 159, 4, 3, pack_rgba(136, 126, 122, 255));
    }
    fill_rect(bg, 258, 156, 32, 4, pack_rgba(255, 198, 72, 255));

    draw_pine_16bit(bg, 16, 48, 178, 22, pack_rgba(6, 14, 22, 255), pack_rgba(12, 28, 28, 255), pack_rgba(24, 52, 44, 255), 0);
    draw_pine_16bit(bg, 410, 44, 178, 22, pack_rgba(6, 14, 22, 255), pack_rgba(12, 28, 28, 255), pack_rgba(24, 52, 44, 255), 0);

    memset(fg, 0, FB_W * FB_H * sizeof(uint32_t));
    draw_fg_bushes(fg, 170, pack_rgba(8, 16, 18, 255), pack_rgba(16, 36, 26, 255),
                   pack_rgba(32, 62, 38, 255), pack_rgba(56, 86, 48, 255));
}

static void build_summit(uint32_t *bg, uint32_t *fg) {
    int x, y;
    /* Dramatic storm-slate alpine blizzard sky */
    draw_sky_grad(bg, 0, 128, pack_rgba(18, 28, 52, 255), pack_rgba(74, 102, 138, 255));
    /* Swirling blizzard cloud bands */
    for (y = 14; y < 84; y += 16) {
        fill_rect_blend(bg, 0, y, FB_W, 7, 186, 210, 236, 48);
    }
    /* Massive up-close Mt. Hood glacier summit & cornice */
    draw_mt_hood_16bit(bg, 214, 16, 152, 188, 196,
                       pack_rgba(232, 244, 255, 255), pack_rgba(92, 128, 174, 255),
                       pack_rgba(72, 86, 112, 255), pack_rgba(32, 42, 64, 255));
    /* Wind-scoured alpine snowfield */
    for (y = 128; y < HUD_Y; y++) {
        float t = (float)(y - 128) / (float)(HUD_Y - 128);
        uint32_t base = lerp_rgb(pack_rgba(192, 216, 242, 255), pack_rgba(136, 168, 206, 255), t);
        for (x = 0; x < FB_W; x++) {
            int drift = (int)(3.0f * sinf((float)x * 0.04f + (float)y * 0.09f));
            uint32_t c = ((x + y + drift) & 7) == 0 ? pack_rgba(226, 240, 255, 255) : base;
            put_px(bg, x, y, c);
        }
    }
    /* Jagged dark basalt crags framing left & right of the summit ridge */
    for (x = 0; x < 72; x++) {
        int top = 112 + x / 2 + (int)(hash2(x / 6, 17) % 10);
        fill_rect(bg, x, top, 1, HUD_Y - top, pack_rgba(44, 54, 74, 255));
        fill_rect(bg, x, top, 1, 3, pack_rgba(224, 238, 252, 255));
    }
    for (x = FB_W - 72; x < FB_W; x++) {
        int dx = FB_W - 1 - x;
        int top = 110 + dx / 2 + (int)(hash2(x / 6, 29) % 10);
        fill_rect(bg, x, top, 1, HUD_Y - top, pack_rgba(44, 54, 74, 255));
        fill_rect(bg, x, top, 1, 3, pack_rgba(224, 238, 252, 255));
    }

    /* Foreground snowdrift & basalt boulder ridge cover (boss can duck behind!) */
    memset(fg, 0, FB_W * FB_H * sizeof(uint32_t));
    for (x = 0; x < FB_W; x++) {
        int ridge = 166 + (int)(6.0f * sinf((float)x * 0.032f)) + (int)(hash2(x / 5, 73) % 5);
        for (y = ridge; y < HUD_Y; y++) {
            uint32_t c;
            if (y < ridge + 3) c = pack_rgba(242, 250, 255, 255);
            else if (y < ridge + 10) c = pack_rgba(182, 208, 236, 255);
            else c = ((x + y) & 3) ? pack_rgba(98, 126, 164, 255) : pack_rgba(64, 82, 114, 255);
            put_px(fg, x, y, c);
        }
    }
}

static void build_charlies(uint32_t *bg, uint32_t *fg) {
    int x, y, i;
    /* Cozy Government Camp tavern: warm knotty-pine walls + panoramic snowy Mt. Hood window */
    draw_sky_grad(bg, 0, HUD_Y, pack_rgba(58, 34, 20, 255), pack_rgba(38, 22, 14, 255));

    /* Vertical knotty-pine planks */
    for (x = 0; x < FB_W; x += 18) {
        fill_rect(bg, x, 0, 1, HUD_Y, pack_rgba(34, 18, 10, 255));
        if ((x & 31) == 0) {
            fill_rect(bg, x + 5, 68, 3, 2, pack_rgba(44, 24, 14, 255));
        }
    }

    /* Big lodge window looking out at snowy Mt. Hood night sky! */
    fill_rect(bg, 94, 24, 239, 96, pack_rgba(12, 22, 52, 255));
    draw_sky_grad(bg, 24, 118, pack_rgba(12, 20, 52, 255), pack_rgba(42, 66, 108, 255));
    /* Restore warm side walls outside the window (draw_sky_grad paints full width) */
    for (y = 24; y < 118; y++) {
        uint32_t wcol = lerp_rgb(pack_rgba(58, 34, 20, 255), pack_rgba(44, 25, 15, 255), (float)y / 140.0f);
        fill_rect(bg, 0, y, 94, 1, wcol);
        fill_rect(bg, 333, y, FB_W - 333, 1, wcol);
        for (x = 0; x < 94; x += 18) put_px(bg, x, y, pack_rgba(32, 18, 10, 255));
        for (x = 342; x < FB_W; x += 18) put_px(bg, x, y, pack_rgba(32, 18, 10, 255));
    }
    /* Twinkling winter stars inside window */
    for (i = 0; i < 18; i++) {
        int sx = 104 + (int)(hash2(i, 19) % 218);
        int sy = 30 + (int)(hash2(i, 43) % 44);
        put_px(bg, sx, sy, pack_rgba(255, 248, 220, 255));
    }
    /* Snow-capped Mt. Hood silhouetted in the window */
    draw_mt_hood_16bit(bg, 214, 42, 118, 92, 104,
                       pack_rgba(222, 236, 255, 255), pack_rgba(88, 114, 158, 255),
                       pack_rgba(56, 68, 98, 255), pack_rgba(26, 34, 58, 255));
    /* Window snow ledge & wooden mullions */
    fill_rect(bg, 94, 112, 239, 6, pack_rgba(220, 236, 252, 255));
    fill_rect(bg, 212, 24, 3, 96, pack_rgba(68, 40, 22, 255));
    fill_rect(bg, 152, 24, 2, 96, pack_rgba(68, 40, 22, 255));
    fill_rect(bg, 274, 24, 2, 96, pack_rgba(68, 40, 22, 255));
    draw_rect_outline(bg, 92, 22, 243, 98, pack_rgba(92, 56, 30, 255));
    draw_rect_outline(bg, 94, 24, 239, 94, pack_rgba(32, 18, 10, 255));

    /* Glowing neon "CHARLIE'S" sign centered over the window! */
    fill_rect(bg, 146, 8, 135, 24, pack_rgba(18, 14, 22, 255));
    draw_rect_outline(bg, 146, 8, 135, 24, pack_rgba(255, 168, 52, 255));
    draw_rect_outline(bg, 148, 10, 131, 20, pack_rgba(232, 58, 52, 255));
    draw_text_center(bg, 214, 11, "CHARLIE'S", pack_rgba(255, 232, 108, 255), 1, pack_rgba(180, 40, 28, 255));
    draw_text_center(bg, 214, 21, "GOVT. CAMP", pack_rgba(255, 128, 92, 255), 1, 0);

    /* Left & right tavern shelves packed with colorful bottles & wooden kegs */
    for (int side = 0; side < 2; side++) {
        int bx = side ? 344 : 12;
        fill_rect(bg, bx, 68, 72, 4, pack_rgba(98, 60, 32, 255));
        fill_rect(bg, bx, 96, 72, 4, pack_rgba(98, 60, 32, 255));
        fill_rect(bg, bx, 124, 72, 4, pack_rgba(98, 60, 32, 255));
        for (i = 0; i < 6; i++) {
            uint32_t bc = (i % 3 == 0) ? pack_rgba(222, 152, 44, 255)
                        : (i % 3 == 1 ? pack_rgba(68, 158, 86, 255) : pack_rgba(196, 62, 56, 255));
            int bh = 12 + (int)(hash2(i + side * 7, 11) % 5);
            int px = bx + 6 + i * 11;
            fill_rect(bg, px, 68 - bh, 6, bh, bc);
            fill_rect(bg, px + 2, 68 - bh - 3, 2, 3, bc);
            fill_rect(bg, px + 1, 68 - bh + 4, 4, 4, pack_rgba(248, 232, 192, 255));

            fill_rect(bg, px, 96 - 13, 6, 13, bc);
            fill_rect(bg, px + 2, 96 - 16, 2, 3, bc);
        }
        /* Classic oak beer barrel at lower shelf */
        fill_rect(bg, bx + 18, 102, 36, 22, pack_rgba(118, 72, 38, 255));
        fill_rect(bg, bx + 18, 106, 36, 2, pack_rgba(58, 64, 74, 255));
        fill_rect(bg, bx + 18, 117, 36, 2, pack_rgba(58, 64, 74, 255));
        fill_rect(bg, bx + 34, 111, 4, 4, pack_rgba(236, 194, 72, 255));
    }

    /* Warm hanging string-light cord across top of taproom */
    for (x = 0; x < FB_W; x++) {
        int cy = 34 + (int)(6.0f * sinf((float)x * 0.025f));
        put_px(bg, x, cy, pack_rgba(28, 18, 12, 255));
    }

    /* Warm vintage ski-poster / plaque accents positioned cleanly BELOW the top-right II/SFX buttons */
    fill_rect(bg, 12, 29, 72, 15, pack_rgba(24, 52, 40, 255));
    draw_rect_outline(bg, 12, 29, 72, 15, pack_rgba(222, 178, 76, 255));
    draw_text_center(bg, 48, 33, "COLD DRAFT", pack_rgba(255, 232, 142, 255), 1, 0);

    fill_rect(bg, 344, 29, 72, 15, pack_rgba(62, 26, 28, 255));
    draw_rect_outline(bg, 344, 29, 72, 15, pack_rgba(222, 178, 76, 255));
    draw_text_center(bg, 380, 33, "NO YETIS!", pack_rgba(255, 168, 138, 255), 1, 0);

    /* Foreground oak taproom bar counter (Squatch bandits & Charlie stand behind it!) */
    memset(fg, 0, FB_W * FB_H * sizeof(uint32_t));
    /* Polished oak bar top lip */
    fill_rect(fg, 0, 146, FB_W, 8, pack_rgba(168, 108, 52, 255));
    fill_rect(fg, 0, 146, FB_W, 2, pack_rgba(218, 158, 86, 255));
    fill_rect(fg, 0, 153, FB_W, 2, pack_rgba(74, 42, 18, 255));
    /* Panelled bar front */
    for (y = 155; y < HUD_Y; y++) {
        uint32_t c = lerp_rgb(pack_rgba(98, 58, 28, 255), pack_rgba(52, 30, 16, 255), (float)(y - 155) / 37.0f);
        fill_rect(fg, 0, y, FB_W, 1, c);
    }
    for (x = 12; x < FB_W - 12; x += 48) {
        draw_rect_outline(fg, x, 160, 40, 26, pack_rgba(44, 24, 12, 255));
        draw_rect_outline(fg, x + 1, 161, 38, 24, pack_rgba(138, 86, 44, 255));
    }
    /* Gleaming brass beer tap towers on left & right ends of the bar */
    for (int side = 0; side < 2; side++) {
        int tx = side ? 378 : 26;
        fill_rect(fg, tx, 124, 22, 22, pack_rgba(218, 178, 62, 255));
        fill_rect(fg, tx + 2, 124, 4, 22, pack_rgba(255, 232, 132, 255));
        draw_rect_outline(fg, tx, 124, 22, 22, pack_rgba(88, 62, 18, 255));
        /* Two tap handles */
        fill_rect(fg, tx + 4, 114, 4, 10, pack_rgba(196, 48, 42, 255));
        fill_rect(fg, tx + 14, 114, 4, 10, pack_rgba(44, 138, 72, 255));
        fill_rect(fg, tx + 3, 128, 6, 4, pack_rgba(44, 48, 56, 255));
        fill_rect(fg, tx + 13, 128, 6, 4, pack_rgba(44, 48, 56, 255));
    }
    /* Coasters & bar rail accent */
    fill_rect(fg, 148, 147, 14, 2, pack_rgba(242, 232, 206, 255));
    fill_rect(fg, 268, 147, 14, 2, pack_rgba(242, 232, 206, 255));
}

static void build_resort(uint32_t *bg, uint32_t *fg) {
    int x, y, i;
    /* Crisp Oregon morning sky over the Mt. Hood Oregon Resort golf course in Welches */
    draw_sky_grad(bg, 0, 118, pack_rgba(52, 118, 198, 255), pack_rgba(244, 212, 166, 255));
    draw_cloud(bg, 90, 44, 28, pack_rgba(255, 252, 246, 255), pack_rgba(242, 234, 224, 255), pack_rgba(204, 198, 208, 255));
    draw_cloud(bg, 192, 34, 20, pack_rgba(255, 252, 246, 255), pack_rgba(242, 234, 224, 255), pack_rgba(204, 198, 208, 255));
    draw_cloud(bg, 376, 52, 24, pack_rgba(255, 252, 246, 255), pack_rgba(242, 234, 224, 255), pack_rgba(204, 198, 208, 255));

    /* Towering Mt. Hood right-of-center */
    draw_mt_hood_16bit(bg, 268, 22, 120, 132, 144,
                       pack_rgba(255, 248, 236, 255), pack_rgba(126, 158, 202, 255),
                       pack_rgba(104, 96, 112, 255), pack_rgba(54, 62, 84, 255));

    /* Distant lush Welches Douglas fir treeline along the foothills */
    for (x = 4; x < FB_W; x += 13) {
        int h = 18 + (int)(hash2(x, 23) % 14);
        draw_pine_16bit(bg, x, 118 - h, 122, 9,
                        pack_rgba(18, 56, 36, 255), pack_rgba(30, 86, 50, 255), pack_rgba(54, 126, 68, 255), 0);
    }

    /* Striped sunlit emerald golf fairway */
    for (y = 118; y < HUD_Y; y++) {
        float t = (float)(y - 118) / (float)(HUD_Y - 118);
        uint32_t light = lerp_rgb(pack_rgba(74, 174, 72, 255), pack_rgba(44, 130, 52, 255), t);
        uint32_t dark  = lerp_rgb(pack_rgba(56, 146, 58, 255), pack_rgba(34, 108, 44, 255), t);
        for (x = 0; x < FB_W; x++) {
            /* Gentle angled mower stripes */
            int stripe = ((x + (y - 118) / 2) / 24) & 1;
            uint32_t c = stripe ? light : dark;
            if (((x * 7 + y * 13) & 31) == 0) c = pack_rgba(116, 206, 88, 255);
            put_px(bg, x, y, c);
        }
    }

    /* Charming timber-and-stone Mt. Hood Oregon Resort Clubhouse (left side) */
    fill_rect(bg, 24, 94, 92, 30, pack_rgba(146, 104, 62, 255)); /* cedar siding */
    fill_rect(bg, 24, 116, 92, 8, pack_rgba(124, 126, 132, 255)); /* stone foundation */
    draw_rect_outline(bg, 24, 94, 92, 30, pack_rgba(54, 34, 18, 255));
    /* Pitched shingled gable roof */
    for (y = 76; y < 94; y++) {
        int half = 34 + (y - 76) * 2;
        int rx0 = 70 - half;
        int rx1 = 70 + half;
        if (rx0 < 14) rx0 = 14;
        if (rx1 > 126) rx1 = 126;
        uint32_t rc = (y & 2) ? pack_rgba(84, 52, 34, 255) : pack_rgba(106, 66, 42, 255);
        fill_rect(bg, rx0, y, rx1 - rx0, 1, rc);
    }
    fill_rect(bg, 64, 72, 12, 6, pack_rgba(112, 106, 104, 255)); /* stone chimney */
    /* Warm glowing clubhouse windows & entry porch */
    for (i = 0; i < 4; i++) {
        int wx = 32 + i * 21;
        fill_rect(bg, wx, 100, 12, 10, pack_rgba(255, 224, 132, 255));
        draw_rect_outline(bg, wx, 100, 12, 10, pack_rgba(68, 42, 22, 255));
        fill_rect(bg, wx + 5, 100, 2, 10, pack_rgba(68, 42, 22, 255));
    }
    fill_rect(bg, 62, 110, 16, 14, pack_rgba(88, 52, 28, 255));

    /* Sunlit cream sand bunker (left-center) */
    for (y = 136; y < 154; y++) {
        float dy = (float)(y - 145) / 9.0f;
        int hw = (int)(38.0f * sqrtf(1.0f - dy * dy));
        if (hw <= 0) continue;
        uint32_t lip = (y < 139) ? pack_rgba(164, 146, 106, 255) : pack_rgba(242, 226, 174, 255);
        fill_rect(bg, 152 - hw, y, hw * 2, 1, lip);
        if (y > 140) fill_rect(bg, 152 - hw + 3, y, (hw - 3) * 2, 1, pack_rgba(248, 236, 194, 255));
    }

    /* Manicured putting green (right-center) + cup + tall white flagstick */
    for (y = 130; y < 152; y++) {
        float dy = (float)(y - 141) / 11.0f;
        int hw = (int)(66.0f * sqrtf(1.0f - dy * dy));
        if (hw <= 0) continue;
        fill_rect(bg, 294 - hw, y, hw * 2, 1, pack_rgba(104, 212, 92, 255));
        if (y == 130 || y == 151) fill_rect(bg, 294 - hw, y, hw * 2, 1, pack_rgba(52, 142, 58, 255));
    }
    fill_rect(bg, 291, 139, 6, 3, pack_rgba(24, 48, 28, 255)); /* cup hole */
    fill_rect(bg, 293, 94, 2, 46, pack_rgba(248, 250, 252, 255)); /* flagstick */
    fill_rect(bg, 293, 94, 1, 46, pack_rgba(182, 196, 212, 255));

    /* Framing tall Oregon Douglas firs on far edges */
    draw_pine_16bit(bg, 10, 62, 146, 20, pack_rgba(14, 44, 28, 255), pack_rgba(24, 72, 44, 255), pack_rgba(44, 112, 60, 255), 0);
    draw_pine_16bit(bg, 412, 56, 148, 22, pack_rgba(14, 44, 28, 255), pack_rgba(24, 72, 44, 255), pack_rgba(44, 112, 60, 255), 0);

    /* Foreground cover: fairway hedgerow shrubs, ornamental pines & golf bag */
    memset(fg, 0, FB_W * FB_H * sizeof(uint32_t));
    for (x = 0; x < FB_W; x++) {
        int wave = (int)(5.0f * sinf((float)x * 0.08f)) + (int)(hash2(x / 6, 51) % 5);
        int top = 166 + wave;
        if (x < 34 || x > FB_W - 34) top -= 10;
        for (y = top; y < HUD_Y; y++) {
            uint32_t c;
            if (y < top + 4) c = ((x + y) & 1) ? pack_rgba(84, 168, 72, 255) : pack_rgba(58, 134, 54, 255);
            else if (y < top + 12) c = ((x + y) & 3) ? pack_rgba(38, 104, 46, 255) : pack_rgba(28, 78, 36, 255);
            else c = pack_rgba(20, 58, 28, 255);
            put_px(fg, x, y, c);
        }
    }
    /* Crisp white-and-red golf bag leaning near the left cart rail */
    fill_rect(fg, 74, 144, 16, 28, pack_rgba(214, 44, 42, 255));
    fill_rect(fg, 76, 146, 12, 8, pack_rgba(248, 248, 244, 255));
    draw_rect_outline(fg, 74, 144, 16, 28, pack_rgba(32, 22, 20, 255));
    /* Two tiny iron clubheads peeking out */
    fill_rect(fg, 77, 137, 2, 7, pack_rgba(202, 214, 226, 255));
    fill_rect(fg, 83, 135, 2, 9, pack_rgba(202, 214, 226, 255));
    fill_rect(fg, 86, 139, 2, 5, pack_rgba(232, 194, 72, 255));
    /* Wooden tee-box marker sign on right */
    fill_rect(fg, 344, 152, 26, 12, pack_rgba(244, 238, 220, 255));
    draw_rect_outline(fg, 344, 152, 26, 12, pack_rgba(74, 48, 26, 255));
    draw_text_center(fg, 357, 155, "18", pack_rgba(28, 86, 46, 255), 1, 0);
    fill_rect(fg, 355, 164, 4, 8, pack_rgba(92, 60, 34, 255));
}

static void build_pub26(uint32_t *bg, uint32_t *fg) {
    int x, y, i;
    /* Pub 26 in Welches: Sunset Highway 26 covered cedar patio overlooking Mt. Hood! */
    draw_sky_grad(bg, 0, 124, pack_rgba(68, 42, 98, 255), pack_rgba(242, 138, 72, 255));
    /* Shadowed timber patio deck/interior behind the bar counter */
    draw_sky_grad(bg, 124, HUD_Y, pack_rgba(46, 32, 26, 255), pack_rgba(26, 18, 14, 255));
    /* Subtle golden sunset cloud bands */
    fill_rect_blend(bg, 86, 46, 118, 5, 255, 212, 132, 90);
    fill_rect_blend(bg, 240, 58, 102, 4, 255, 196, 128, 80);

    /* Distant glowing Mt. Hood silhouette behind Welches firs */
    draw_mt_hood_16bit(bg, 214, 38, 124, 118, 124,
                       pack_rgba(255, 224, 196, 255), pack_rgba(148, 102, 138, 255),
                       pack_rgba(98, 66, 86, 255), pack_rgba(44, 34, 58, 255));
    for (x = 74; x < 354; x += 14) {
        int h = 16 + (int)(hash2(x, 61) % 12);
        draw_pine_16bit(bg, x, 122 - h, 128, 9,
                        pack_rgba(18, 34, 28, 255), pack_rgba(26, 52, 38, 255), pack_rgba(44, 76, 50, 255), 0);
    }

    /* Warm covered cedar patio rafters across top */
    fill_rect(bg, 0, 0, FB_W, 18, pack_rgba(52, 30, 18, 255));
    fill_rect(bg, 0, 17, FB_W, 4, pack_rgba(84, 48, 26, 255));

    /* Side warm brick pub pillars framing the wide patio opening */
    for (int side = 0; side < 2; side++) {
        int bx0 = side ? 336 : 0;
        int bw = side ? (FB_W - 336) : 91;
        for (y = 18; y < HUD_Y; y++) {
            int row = y / 8;
            for (x = bx0; x < bx0 + bw; x++) {
                int ox = (row & 1) ? 8 : 0;
                int mortar = ((y % 8) == 0) || (((x + ox) % 16) == 0);
                uint32_t c = mortar ? pack_rgba(52, 36, 30, 255)
                                    : (((x + y) & 7) == 0 ? pack_rgba(128, 64, 44, 255) : pack_rgba(104, 50, 36, 255));
                put_px(bg, x, y, c);
            }
        }
        /* Thick timber arch posts */
        int px = side ? 330 : 85;
        fill_rect(bg, px, 18, 12, HUD_Y - 18, pack_rgba(92, 54, 28, 255));
        fill_rect(bg, px + 2, 18, 3, HUD_Y - 18, pack_rgba(126, 78, 42, 255));
        draw_rect_outline(bg, px, 18, 12, HUD_Y - 18, pack_rgba(38, 20, 10, 255));

        /* Craft tap shelves & amber growlers inside the brick walls */
        int sx = side ? 346 : 12;
        fill_rect(bg, sx, 70, 68, 4, pack_rgba(108, 66, 34, 255));
        fill_rect(bg, sx, 100, 68, 4, pack_rgba(108, 66, 34, 255));
        for (i = 0; i < 4; i++) {
            int gx = sx + 6 + i * 16;
            uint32_t gc = (i & 1) ? pack_rgba(166, 92, 34, 255) : pack_rgba(68, 138, 74, 255);
            fill_rect(bg, gx, 54, 9, 16, gc);
            fill_rect(bg, gx + 2, 50, 5, 4, gc);
            fill_rect(bg, gx + 2, 58, 5, 5, pack_rgba(246, 228, 182, 255));
            fill_rect(bg, gx, 86, 8, 14, pack_rgba(218, 152, 42, 255));
            fill_rect(bg, gx + 2, 82, 4, 4, pack_rgba(244, 232, 204, 255));
        }
    }

    /* Cozy string-light cord hanging across patio arch */
    for (x = 92; x < 336; x++) {
        int cy = 34 + (int)(5.0f * sinf((float)(x - 92) * 0.028f));
        put_px(bg, x, cy, pack_rgba(28, 18, 12, 255));
    }

    /* Bold cedar-and-gold "PUB 26" marquee with mini Highway 26 route shield */
    fill_rect(bg, 142, 6, 143, 25, pack_rgba(24, 42, 30, 255));
    draw_rect_outline(bg, 142, 6, 143, 25, pack_rgba(238, 192, 86, 255));
    draw_rect_outline(bg, 144, 8, 139, 21, pack_rgba(72, 142, 82, 255));
    /* Mini US-26 white shield */
    fill_rect(bg, 150, 11, 18, 15, pack_rgba(248, 250, 252, 255));
    draw_rect_outline(bg, 150, 11, 18, 15, pack_rgba(22, 28, 36, 255));
    draw_text_center(bg, 159, 15, "26", pack_rgba(20, 24, 34, 255), 1, 0);
    draw_text(bg, 178, 10, "PUB 26", pack_rgba(255, 232, 118, 255), 1, pack_rgba(18, 24, 18, 255));
    draw_text(bg, 178, 20, "WELCHES, OR", pack_rgba(168, 236, 172, 255), 1, 0);

    /* Side chalkboard plaques cleanly below the top-right II/SFX buttons */
    fill_rect(bg, 10, 29, 72, 15, pack_rgba(22, 32, 28, 255));
    draw_rect_outline(bg, 10, 29, 72, 15, pack_rgba(222, 178, 76, 255));
    draw_text_center(bg, 46, 33, "HWY 26 IPA", pack_rgba(255, 228, 138, 255), 1, 0);

    fill_rect(bg, 344, 29, 72, 15, pack_rgba(44, 26, 24, 255));
    draw_rect_outline(bg, 344, 29, 72, 15, pack_rgba(222, 178, 76, 255));
    draw_text_center(bg, 380, 33, "PUB GRUB!", pack_rgba(255, 198, 112, 255), 1, 0);

    /* Foreground cover: rustic Welches live-edge cedar patio bar counter */
    memset(fg, 0, FB_W * FB_H * sizeof(uint32_t));
    fill_rect(fg, 0, 146, FB_W, 9, pack_rgba(148, 92, 46, 255));
    fill_rect(fg, 0, 146, FB_W, 2, pack_rgba(212, 148, 82, 255));
    fill_rect(fg, 0, 154, FB_W, 2, pack_rgba(64, 36, 16, 255));
    /* Slatted cedar vertical tongue-and-groove bar front */
    for (x = 0; x < FB_W; x += 12) {
        fill_rect(fg, x, 156, 11, HUD_Y - 156, ((x / 12) & 1) ? pack_rgba(88, 52, 26, 255) : pack_rgba(74, 44, 22, 255));
        fill_rect(fg, x + 11, 156, 1, HUD_Y - 156, pack_rgba(38, 20, 10, 255));
    }
    /* Horizontal dark iron foot/bar trim */
    fill_rect(fg, 0, 178, FB_W, 3, pack_rgba(42, 46, 54, 255));
    /* Gleaming copper craft tap towers on both ends */
    for (int side = 0; side < 2; side++) {
        int tx = side ? 378 : 26;
        fill_rect(fg, tx, 124, 22, 22, pack_rgba(196, 122, 62, 255));
        fill_rect(fg, tx + 2, 124, 4, 22, pack_rgba(242, 184, 118, 255));
        draw_rect_outline(fg, tx, 124, 22, 22, pack_rgba(72, 38, 16, 255));
        fill_rect(fg, tx + 4, 114, 4, 10, pack_rgba(34, 128, 72, 255));
        fill_rect(fg, tx + 14, 114, 4, 10, pack_rgba(218, 168, 42, 255));
    }
    /* Wooden beer-flight paddles on the cedar rail */
    fill_rect(fg, 146, 147, 22, 2, pack_rgba(212, 164, 96, 255));
    fill_rect(fg, 258, 147, 22, 2, pack_rgba(212, 164, 96, 255));
}

static void build_title_bg(uint32_t *bg) {
    int x, i;
    draw_sky_grad(bg, 0, 156, pack_rgba(16, 26, 64, 255), pack_rgba(222, 128, 88, 255));
    for (i = 0; i < 28; i++) {
        int sx = 10 + (int)(hash2(i, 37) % (FB_W - 20));
        int sy = 48 + (int)(hash2(i, 89) % 48);
        put_px(bg, sx, sy, pack_rgba(255, 250, 232, 255));
    }
    draw_mt_hood_16bit(bg, 214, 56, 156, 134, 142,
                       pack_rgba(255, 240, 224, 255), pack_rgba(104, 130, 184, 255),
                       pack_rgba(122, 88, 96, 255), pack_rgba(52, 46, 74, 255));
    for (x = 6; x < FB_W; x += 15) {
        int h = 20 + (int)(hash2(x, 41) % 14);
        draw_pine_16bit(bg, x, 160 - h, 164, 11,
                        pack_rgba(14, 42, 28, 255), pack_rgba(24, 68, 42, 255), pack_rgba(44, 102, 58, 255), 0);
    }
    draw_pine_16bit(bg, 18, 94, 168, 22, pack_rgba(12, 34, 24, 255), pack_rgba(20, 58, 36, 255), pack_rgba(38, 90, 50, 255), 0);
    draw_pine_16bit(bg, 408, 92, 168, 22, pack_rgba(12, 34, 24, 255), pack_rgba(20, 58, 36, 255), pack_rgba(38, 90, 50, 255), 0);
    draw_sky_grad(bg, 156, FB_H, pack_rgba(16, 40, 28, 255), pack_rgba(8, 20, 16, 255));
}

static void build_tv_standby(uint32_t *bg) {
    draw_sky_grad(bg, 0, FB_H, pack_rgba(8, 12, 22, 255), pack_rgba(16, 22, 36, 255));
    draw_mt_hood_16bit(bg, 214, 46, 134, 96, 102,
                       pack_rgba(116, 142, 178, 255), pack_rgba(34, 48, 76, 255),
                       pack_rgba(44, 54, 74, 255), pack_rgba(20, 26, 42, 255));
    draw_pine_16bit(bg, 96, 102, 138, 16, pack_rgba(14, 24, 34, 255), pack_rgba(20, 34, 46, 255), pack_rgba(30, 48, 62, 255), 0);
    draw_pine_16bit(bg, 330, 102, 138, 16, pack_rgba(14, 24, 34, 255), pack_rgba(20, 34, 46, 255), pack_rgba(30, 48, 62, 255), 0);
    draw_text_center(bg, 214, 150, "MT. HOOD 'SQUATCH HUNTER", pack_rgba(242, 198, 96, 255), 2, pack_rgba(0, 0, 0, 255));
    draw_text_center(bg, 214, 178, "PLAY ON WII U GAMEPAD", pack_rgba(226, 232, 244, 255), 1, 0);
    draw_text_center(bg, 214, 194, "OR POINT A WII REMOTE AT THE TV", pack_rgba(140, 156, 184, 255), 1, 0);
}

void gfx_init(void) {
    int loc, y, x;
    if (gfx_ready) return;
    build_resort(bg_cache[LOC_RESORT], fg_layer[LOC_RESORT]);
    build_trillium(bg_cache[LOC_TRILLIUM], fg_layer[LOC_TRILLIUM]);
    build_timberline(bg_cache[LOC_TIMBERLINE], fg_layer[LOC_TIMBERLINE]);
    build_ramona(bg_cache[LOC_RAMONA], fg_layer[LOC_RAMONA]);
    build_lostlake(bg_cache[LOC_LOSTLAKE], fg_layer[LOC_LOSTLAKE]);
    build_summit(bg_cache[LOC_SUMMIT], fg_layer[LOC_SUMMIT]);
    build_charlies(bg_cache[LOC_CHARLIES], fg_layer[LOC_CHARLIES]);
    build_pub26(bg_cache[LOC_PUB26], fg_layer[LOC_PUB26]);
    for (loc = 0; loc < NUM_LOCATIONS; loc++) {
        int min_y = HUD_Y;
        for (y = 0; y < HUD_Y && min_y == HUD_Y; y++) {
            const uint32_t *row = &fg_layer[loc][y * FB_W];
            for (x = 0; x < FB_W; x++) {
                if (row[x] & 0xFFu) { min_y = y; break; }
            }
        }
        fg_min_y[loc] = min_y;
    }
    build_title_bg(title_bg);
    build_tv_standby(tv_standby_bg);
    gfx_ready = 1;
}

int gfx_is_fg_solid(LocationId loc, int x, int y) {
    if (!gfx_ready) gfx_init();
    if ((unsigned)loc >= NUM_LOCATIONS) return 0;
    if ((unsigned)x >= FB_W || (unsigned)y >= FB_H) return 0;
    return (fg_layer[loc][y * FB_W + x] & 0xFFu) > 0;
}

/* ============================================================================
 * 16-bit Multi-Color Sprite Drawers (28x38 logical px via 2x crisp pixel stamps)
 * ============================================================================ */

static void draw_grid_sprite(uint32_t *fb, int x, int y, const char *const *rows, int nrows, int ncols,
                             int scale, int flip_h, const uint32_t pal[8]) {
    int ry, rx;
    for (ry = 0; ry < nrows; ry++) {
        const char *row = rows[ry];
        for (rx = 0; rx < ncols; rx++) {
            int sx = flip_h ? (ncols - 1 - rx) : rx;
            char ch = row[sx];
            if (ch >= '1' && ch <= '7') {
                fill_rect(fb, x + rx * scale, y + ry * scale, scale, scale, pal[ch - '0']);
            }
        }
    }
}

static void draw_squatch_sprite(uint32_t *fb, int x, int y, uint8_t kind, uint8_t state,
                                uint8_t anim, uint8_t flip_h, uint8_t flash_hit) {
    static const char *const WALK1[19] = {
        ".....1111.....",
        "....122221....",
        "...12233221...",
        "...12111121...",
        "...12141421...",
        "...12444421...",
        "...12244221...",
        "..1122332211..",
        ".122222222221.",
        ".122122221221.",
        "1221.1221.1221",
        "1441.1221..141",
        "111..1221..111",
        "....122221....",
        "...12211221...",
        "..1221..1221..",
        ".1221....1221.",
        ".1221....1221.",
        "11111....11111",
    };
    static const char *const WALK2[19] = {
        ".....1111.....",
        "....122221....",
        "...12233221...",
        "...12111121...",
        "...12141421...",
        "...12444421...",
        "...12244221...",
        "..1122332211..",
        "..1222222221..",
        "..1212222121..",
        "...11222211...",
        "...14222241...",
        "...11122111...",
        "....122221....",
        "....121121....",
        "....121121....",
        "...12211221...",
        "...12211221...",
        "...111..111...",
    };
    static const char *const LOOK[19] = {
        "....111111....",
        "...12222221...",
        "..122333221...",
        "..121111121...",
        "..121411421...",
        "..124444421...",
        "..122411421...",
        ".11222222211..",
        "1222122221221.",
        "1221.1221.121.",
        "1441.1221.141.",
        "111..1221.111.",
        "....122221....",
        "...12211221...",
        "...121..121...",
        "...121..121...",
        "...121..121...",
        "..1221..1221..",
        "..1111..1111..",
    };
    static const char *const HIT[19] = {
        "111........111",
        "141..1111..141",
        "121.122221.121",
        ".121214142121.",
        ".121244442121.",
        "..1224114221..",
        "..1222222221..",
        "...12233221...",
        "...12222221...",
        "...12222221...",
        "...12222221...",
        "...12222221...",
        "..1222222221..",
        "..1221111221..",
        ".1221....1221.",
        ".121......121.",
        "1221......1221",
        "1221......1221",
        "1111......1111",
    };
    static const char *const LAUGH1[19] = {
        "..........1111",
        ".........14441",
        "...1111..14221",
        "..122221.1221.",
        ".12233221121..",
        ".1214142121...",
        ".1244442221...",
        ".124114221....",
        ".112222211....",
        "1222222221....",
        "1211222221....",
        "1411222221....",
        "111.122221....",
        "....122221....",
        "....122221....",
        "....122221....",
        "....122221....",
        "....122221....",
        "....111111....",
    };
    static const char *const LAUGH2[19] = {
        "........1111..",
        ".......14441..",
        "...111114221..",
        "..122222221...",
        ".122332221....",
        ".121111221....",
        ".124444221....",
        ".124414221....",
        ".112222211....",
        "1222222221....",
        "1211222221....",
        "1411222221....",
        "111.122221....",
        "....122221....",
        "....122221....",
        "....122221....",
        "....122221....",
        "....122221....",
        "....111111....",
    };

    uint32_t pal[8] = {0};
    if (flash_hit) {
        pal[1] = pal[2] = pal[3] = pal[4] = pack_rgba(255, 255, 255, 255);
    } else if (kind == ENT_SILVERBACK) {
        pal[1] = pack_rgba(32, 36, 46, 255);
        pal[2] = pack_rgba(98, 108, 126, 255);
        pal[3] = pack_rgba(164, 178, 200, 255);
        pal[4] = pack_rgba(218, 206, 198, 255);
    } else if (kind == ENT_GOLDEN) {
        pal[1] = pack_rgba(104, 62, 12, 255);
        pal[2] = pack_rgba(232, 174, 34, 255);
        pal[3] = pack_rgba(255, 236, 114, 255);
        pal[4] = pack_rgba(255, 250, 224, 255);
    } else {
        pal[1] = pack_rgba(44, 22, 12, 255);
        pal[2] = pack_rgba(116, 64, 34, 255);
        pal[3] = pack_rgba(154, 92, 52, 255);
        pal[4] = pack_rgba(226, 182, 138, 255);
    }

    const char *const *art = WALK1;
    if (state == SQ_LOOK) art = LOOK;
    else if (state == SQ_HIT || state == SQ_FALL) art = HIT;
    else if (state == 99) art = (anim & 8) ? LAUGH1 : LAUGH2;
    else art = (anim & 8) ? WALK1 : WALK2;

    draw_grid_sprite(fb, x, y, art, 19, 14, 2, flip_h, pal);
}

static void draw_decoy_sprite(uint32_t *fb, int x, int y, uint8_t kind, uint8_t anim, uint8_t flip_h) {
    /* Friendly Oregon Hiker (green hat, bright yellow jacket, red backpack!) */
    static const char *const HIKER[19] = {
        "....111111....",
        "...12222221...",
        "..1111111111..",
        "....133331....",
        "....131311....",
        "....133331....",
        ".5514444441...",
        "555144444411..",
        "5551444444131.",
        "555144444411..",
        ".5514444441...",
        "...16666661...",
        "...16666661...",
        "...16611661...",
        "...161..161...",
        "...161..161...",
        "...161..161...",
        "..1111..1111..",
        "..1111..1111..",
    };
    /* Cute Mt. Hood Black Bear */
    static const char *const BEAR[19] = {
        "..111....111..",
        ".122111111221.",
        ".122222222221.",
        "..1222222221..",
        "..1213223121..",
        "..1224444221..",
        "..1224114221..",
        "..1222222221..",
        ".122222222221.",
        "12222222222221",
        "12222222222221",
        "12212222221221",
        "12212222221221",
        ".11.122221.11.",
        "....122221....",
        "....121121....",
        "...12211221...",
        "...111..111...",
        "..............",
    };
    uint32_t pal[8] = {0};
    if (kind == ENT_HIKER) {
        pal[1] = pack_rgba(24, 24, 28, 255);
        pal[2] = pack_rgba(44, 134, 62, 255);  /* Oregon forest green hat */
        pal[3] = pack_rgba(242, 198, 158, 255);
        pal[4] = pack_rgba(246, 206, 52, 255); /* Bright hi-vis yellow jacket */
        pal[5] = pack_rgba(218, 52, 48, 255);  /* Red backpack */
        pal[6] = pack_rgba(52, 82, 128, 255);  /* Jeans */
        (void)anim;
        draw_grid_sprite(fb, x, y, HIKER, 19, 14, 2, flip_h, pal);
    } else {
        pal[1] = pack_rgba(14, 14, 18, 255);
        pal[2] = pack_rgba(42, 42, 50, 255);
        pal[3] = pack_rgba(248, 248, 248, 255);
        pal[4] = pack_rgba(196, 154, 114, 255);
        draw_grid_sprite(fb, x, y, BEAR, 19, 14, 2, flip_h, pal);
    }
}

static void draw_ranger_popup(uint32_t *fb, int x, int y) {
    static const char *const RANGER[16] = {
        "....111111....",
        "...12222221...",
        "..1222222221..",
        ".111111111111.",
        "12222222222221",
        "11111111111111",
        "...13333331...",
        "...13133131...",
        "...13333331.11",
        "...13111131131",
        "...14444441131",
        "..155444455131",
        ".155555555551.",
        ".155556655551.",
        ".155555555551.",
        ".155555555551.",
    };
    uint32_t pal[8] = {0};
    pal[1] = pack_rgba(22, 22, 24, 255);
    pal[2] = pack_rgba(196, 168, 116, 255); /* Campaign hat */
    pal[3] = pack_rgba(242, 200, 156, 255);
    pal[4] = pack_rgba(218, 48, 44, 255);   /* Red bandana */
    pal[5] = pack_rgba(44, 96, 56, 255);    /* Ranger green uniform */
    pal[6] = pack_rgba(248, 206, 62, 255);  /* Gold badge */
    draw_grid_sprite(fb, x, y, RANGER, 16, 14, 2, 0, pal);
}

static void draw_crosshair(uint32_t *fb, int cx, int cy, int player_idx) {
    uint32_t out = pack_rgba(18, 18, 22, 255);
    uint32_t hi  = pack_rgba(255, 255, 255, 255);
    uint32_t acc = (player_idx == 1) ? pack_rgba(56, 212, 255, 255) : pack_rgba(255, 84, 54, 255);
    draw_circle_outline(fb, cx, cy, 8, out);
    draw_circle_outline(fb, cx, cy, 7, hi);
    fill_rect(fb, cx - 12, cy - 1, 7, 3, out);
    fill_rect(fb, cx + 6, cy - 1, 7, 3, out);
    fill_rect(fb, cx - 1, cy - 12, 3, 7, out);
    fill_rect(fb, cx - 1, cy + 6, 3, 7, out);
    fill_rect(fb, cx - 11, cy, 6, 1, acc);
    fill_rect(fb, cx + 6, cy, 6, 1, acc);
    fill_rect(fb, cx, cy - 11, 1, 6, acc);
    fill_rect(fb, cx, cy + 6, 1, 6, acc);
    fill_rect(fb, cx - 1, cy - 1, 3, 3, acc);
    put_px(fb, cx, cy, hi);
}

static void draw_shell_icon(uint32_t *fb, int x, int y, int full, int scale) {
    int w = 4 * scale;
    int h = 9 * scale;
    if (!full) {
        fill_rect_blend(fb, x, y, w, h, 38, 44, 56, 180);
        draw_rect_outline(fb, x, y, w, h, pack_rgba(78, 86, 102, 255));
        return;
    }
    fill_rect(fb, x + scale / 2, y, w - scale, 2 * scale, pack_rgba(252, 224, 128, 255));
    fill_rect(fb, x, y + 2 * scale, w, 5 * scale, pack_rgba(218, 62, 48, 255));
    fill_rect(fb, x, y + 7 * scale, w, 2 * scale, pack_rgba(232, 184, 62, 255));
    fill_rect(fb, x, y + 2 * scale, scale, 5 * scale, pack_rgba(255, 134, 114, 255));
    draw_rect_outline(fb, x, y, w, h, pack_rgba(24, 18, 18, 255));
}

static void draw_shell_compact(uint32_t *fb, int x, int y, int full, int player_idx) {
    int w = 10, h = 12;
    if (!full) {
        fill_rect(fb, x, y, w, h, pack_rgba(30, 36, 48, 255));
        draw_rect_outline(fb, x, y, w, h, pack_rgba(70, 80, 96, 255));
        return;
    }
    uint32_t body = (player_idx == 1) ? pack_rgba(44, 164, 218, 255) : pack_rgba(218, 62, 48, 255);
    uint32_t hi   = (player_idx == 1) ? pack_rgba(128, 226, 255, 255) : pack_rgba(255, 134, 114, 255);
    fill_rect(fb, x + 1, y, w - 2, 3, pack_rgba(252, 224, 128, 255));
    fill_rect(fb, x, y + 3, w, 6, body);
    fill_rect(fb, x + 1, y + 3, 2, 6, hi);
    fill_rect(fb, x, y + 9, w, 3, pack_rgba(232, 184, 62, 255));
    draw_rect_outline(fb, x, y, w, h, pack_rgba(20, 16, 18, 255));
}

static void draw_button(uint32_t *fb, Rect r, const char *label, int hover, uint32_t fill, uint32_t border) {
    uint32_t f = hover ? lerp_rgb(fill, pack_rgba(255, 255, 255, 255), 0.22f) : fill;
    uint32_t b = hover ? pack_rgba(255, 240, 148, 255) : border;
    fill_rect(fb, r.x + 2, r.y + 2, r.w, r.h, pack_rgba(0, 0, 0, 255));
    fill_rect(fb, r.x, r.y, r.w, r.h, f);
    draw_rect_outline(fb, r.x, r.y, r.w, r.h, b);
    draw_rect_outline(fb, r.x + 1, r.y + 1, r.w - 2, r.h - 2, pack_rgba(32, 20, 12, 255));
    draw_text_center(fb, r.x + r.w / 2, r.y + (r.h - 7) / 2, label,
                     pack_rgba(255, 248, 232, 255), 1, pack_rgba(16, 12, 8, 255));
}

/* ============================================================================
 * v2 Boss Finale Sprites: Giant Alpha 'Squatch (44x56), Snowballs & Hearts
 * ============================================================================ */

static void draw_heart_icon(uint32_t *fb, int x, int y, int full) {
    static const char *const HEART[8] = {
        ".11..11.",
        "12211221",
        "12322221",
        "12222221",
        ".122221.",
        "..1221..",
        "...11...",
        "........",
    };
    uint32_t pal[8] = {0};
    pal[1] = pack_rgba(32, 12, 16, 255);
    pal[2] = full ? pack_rgba(232, 48, 56, 255) : pack_rgba(52, 58, 72, 255);
    pal[3] = full ? pack_rgba(255, 164, 172, 255) : pack_rgba(74, 82, 98, 255);
    draw_grid_sprite(fb, x, y, HEART, 8, 8, 2, 0, pal);
}

static void draw_boss_sprite(uint32_t *fb, const Boss *b) {
    static const char *const BOSS_WALK[19] = {
        "....111111....",
        "...12233221...",
        "..1223333221..",
        "..1211111121..",
        "..1215115121..",
        "..1244444421..",
        "..1224114221..",
        ".112233332211.",
        "12222233222221",
        "12212222221221",
        "12211222211221",
        "1441.1221.1441",
        "111..1221..111",
        "...11222211...",
        "..1221111221..",
        ".1221....1221.",
        ".1221....1221.",
        "1221......1221",
        "1111......1111",
    };
    static const char *const BOSS_THROW[19] = {
        "111..1111..111",
        "141.123321.141",
        "12112233221121",
        ".121111111121.",
        "..1215115121..",
        "..1244114421..",
        "..1224444221..",
        "..1122332211..",
        "...12222221...",
        "...12222221...",
        "...12222221...",
        "...12222221...",
        "...12222221...",
        "..1221111221..",
        ".1221....1221.",
        ".121......121.",
        "1221......1221",
        "1221......1221",
        "1111......1111",
    };

    uint32_t pal[8] = {0};
    if (b->flash > 0 && (b->flash & 2)) {
        pal[1] = pal[2] = pal[3] = pal[4] = pal[5] = pack_rgba(255, 255, 255, 255);
    } else if (b->enraged) {
        pal[1] = pack_rgba(38, 16, 24, 255);
        pal[2] = pack_rgba(92, 98, 122, 255);
        pal[3] = pack_rgba(210, 224, 246, 255);
        pal[4] = pack_rgba(232, 186, 172, 255);
        pal[5] = pack_rgba(255, 54, 42, 255);  /* Blazing crimson eyes when enraged! */
    } else {
        pal[1] = pack_rgba(22, 28, 42, 255);
        pal[2] = pack_rgba(86, 102, 128, 255);
        pal[3] = pack_rgba(196, 218, 244, 255); /* Frosted alpine silverback mane */
        pal[4] = pack_rgba(214, 198, 188, 255);
        pal[5] = pack_rgba(255, 198, 48, 255);  /* Glowing amber eyes */
    }

    const char *const *art = (b->state == BOSS_ST_WINDUP || b->state == BOSS_ST_STUN) ? BOSS_THROW : BOSS_WALK;
    /* 14x19 grid at scale 3 = 42x57 giant imposing Boss! */
    draw_grid_sprite(fb, b->x + 1, b->y, art, 19, 14, 3, b->dir, pal);

    /* Snowball held overhead during windup telegraph! */
    if (b->state == BOSS_ST_WINDUP) {
        int sx = b->x + 22;
        int sy = b->y - 6;
        fill_rect(fb, sx - 6, sy - 6, 12, 12, pack_rgba(212, 236, 255, 255));
        fill_rect(fb, sx - 4, sy - 4, 8, 8, pack_rgba(255, 255, 255, 255));
        draw_circle_outline(fb, sx, sy, 6, pack_rgba(72, 112, 158, 255));
    }
}

static void draw_snowball(uint32_t *fb, const Snowball *sb) {
    int cx = (int)sb->x;
    int cy = (int)sb->y;
    int r = 5 + (int)(sb->z * 13.0f);
    int dy, dx;
    uint32_t rim = (sb->z > 0.65f) ? pack_rgba(255, 86, 72, 255) : pack_rgba(68, 108, 156, 255);
    uint32_t shd = pack_rgba(164, 206, 242, 255);
    uint32_t mid = pack_rgba(228, 244, 255, 255);
    uint32_t hi  = pack_rgba(255, 255, 255, 255);

    for (dy = -r; dy <= r; dy++) {
        for (dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 > r * r) continue;
            uint32_t c;
            if (d2 > (r - 1) * (r - 1)) c = rim;
            else if (dx + dy < -r / 3) c = hi;
            else if (dx + dy > r / 2) c = shd;
            else c = mid;
            put_px(fb, cx + dx, cy + dy, c);
        }
    }
}

static void draw_bonus_target(uint32_t *fb, const BonusTarget *b, uint32_t frame) {
    int x = b->x;
    int y = b->y;
    int dx, dy;

    switch ((BonusKind)b->kind) {
        case BONUS_PINECONE: {
            /* 18x18 Golden Pine Cone with pine-needle tuft & twinkling gleam */
            uint32_t out = pack_rgba(74, 42, 14, 255);
            uint32_t mid = pack_rgba(232, 168, 42, 255);
            uint32_t drk = pack_rgba(168, 98, 24, 255);
            uint32_t hi  = pack_rgba(255, 232, 112, 255);
            uint32_t leaf = pack_rgba(44, 142, 62, 255);

            /* Pine needle tuft at top */
            fill_rect(fb, x + 7, y, 4, 3, leaf);
            put_px(fb, x + 5, y + 1, leaf);
            put_px(fb, x + 12, y + 1, leaf);
            put_px(fb, x + 8, y + 2, out);
            put_px(fb, x + 9, y + 2, out);

            /* Faceted diamond cone body */
            for (dy = 3; dy < 17; dy++) {
                int half = (dy <= 9) ? (dy - 1) : (17 - dy + 1);
                if (half > 7) half = 7;
                if (half < 1) half = 1;
                for (dx = -half; dx <= half; dx++) {
                    int px = x + 9 + dx;
                    int py = y + dy;
                    uint32_t c;
                    if (dx == -half || dx == half || dy == 3 || dy == 16) c = out;
                    else if (dx < -1 && dy < 10) c = hi;
                    else if (((dx + dy) & 3) == 0) c = drk;
                    else c = mid;
                    put_px(fb, px, py, c);
                }
            }
            if ((frame & 8u) < 4u) {
                put_px(fb, x + 6, y + 7, pack_rgba(255, 255, 255, 255));
                put_px(fb, x + 7, y + 6, pack_rgba(255, 255, 255, 255));
            }
            break;
        }

        case BONUS_AMMO: {
            /* 20x24 Parachuting Ranger Ammo Drop */
            uint32_t out    = pack_rgba(18, 22, 28, 255);
            uint32_t orange = pack_rgba(232, 92, 34, 255);
            uint32_t cream  = pack_rgba(248, 232, 192, 255);
            uint32_t olive  = pack_rgba(74, 110, 56, 255);
            uint32_t ol_hi  = pack_rgba(104, 148, 76, 255);
            uint32_t gold   = pack_rgba(246, 206, 68, 255);

            /* Curved parachute canopy */
            for (dy = 0; dy <= 7; dy++) {
                int half = (dy < 3) ? (5 + dy * 2) : 9;
                if (half > 9) half = 9;
                for (dx = -half; dx <= half; dx++) {
                    uint32_t c;
                    if (dy == 0 || dx == -half || dx == half || dy == 7) c = out;
                    else if (dx >= -3 && dx <= 3) c = cream;
                    else c = orange;
                    put_px(fb, x + 10 + dx, y + dy, c);
                }
            }
            /* Shroud cords */
            for (dy = 8; dy < 13; dy++) {
                int off = 8 - (dy - 8);
                put_px(fb, x + 10 - off, y + dy, out);
                put_px(fb, x + 10 + off, y + dy, out);
            }
            /* Olive-drab metal ammo crate */
            fill_rect(fb, x + 3, y + 13, 14, 10, olive);
            fill_rect(fb, x + 4, y + 14, 12, 2, ol_hi);
            draw_rect_outline(fb, x + 3, y + 13, 14, 10, out);
            fill_rect(fb, x + 8, y + 13, 4, 2, gold); /* latch */
            /* Brass shell glyph */
            fill_rect(fb, x + 9, y + 16, 2, 5, gold);
            fill_rect(fb, x + 9, y + 16, 2, 2, pack_rgba(218, 56, 48, 255));
            break;
        }

        case BONUS_MEDKIT: {
            /* 20x24 Parachuting Rescue First-Aid Kit */
            uint32_t out   = pack_rgba(18, 22, 28, 255);
            uint32_t white = pack_rgba(248, 250, 252, 255);
            uint32_t red   = pack_rgba(226, 48, 56, 255);
            uint32_t pulse = ((frame & 16u) < 8u) ? pack_rgba(255, 112, 118, 255) : red;

            /* Rescue parachute canopy */
            for (dy = 0; dy <= 7; dy++) {
                int half = (dy < 3) ? (5 + dy * 2) : 9;
                if (half > 9) half = 9;
                for (dx = -half; dx <= half; dx++) {
                    uint32_t c;
                    if (dy == 0 || dx == -half || dx == half || dy == 7) c = out;
                    else if (dx >= -3 && dx <= 3) c = red;
                    else c = white;
                    put_px(fb, x + 10 + dx, y + dy, c);
                }
            }
            /* Shroud cords */
            for (dy = 8; dy < 13; dy++) {
                int off = 8 - (dy - 8);
                put_px(fb, x + 10 - off, y + dy, out);
                put_px(fb, x + 10 + off, y + dy, out);
            }
            /* White first-aid box with bright red cross */
            fill_rect(fb, x + 3, y + 13, 14, 10, white);
            draw_rect_outline(fb, x + 3, y + 13, 14, 10, out);
            fill_rect(fb, x + 9, y + 15, 2, 6, pulse);
            fill_rect(fb, x + 7, y + 17, 6, 2, pulse);
            break;
        }

        case BONUS_CLOCK: {
            /* 18x20 Fast Blitz Stopwatch */
            int cx = x + 9;
            int cy = y + 11;
            int r = 7;
            uint32_t out  = pack_rgba(16, 24, 34, 255);
            uint32_t gold = pack_rgba(242, 198, 64, 255);
            uint32_t cyan = pack_rgba(72, 224, 255, 255);
            uint32_t face = pack_rgba(244, 252, 255, 255);

            /* Top ring & crown button */
            fill_rect(fb, cx - 2, y + 1, 4, 2, gold);
            fill_rect(fb, cx - 1, y + 3, 2, 2, out);
            put_px(fb, cx + 4, y + 4, gold);

            for (dy = -r; dy <= r; dy++) {
                for (dx = -r; dx <= r; dx++) {
                    int d2 = dx * dx + dy * dy;
                    if (d2 > r * r) continue;
                    uint32_t c;
                    if (d2 > (r - 1) * (r - 1)) c = out;
                    else if (d2 > (r - 2) * (r - 2)) c = gold;
                    else if (d2 > (r - 3) * (r - 3)) c = cyan;
                    else c = face;
                    put_px(fb, cx + dx, cy + dy, c);
                }
            }
            /* Spinning clock hand */
            static const int8_t hx[8] = { 0,  2,  3,  2,  0, -2, -3, -2 };
            static const int8_t hy[8] = {-3, -2,  0,  2,  3,  2,  0, -2 };
            int hi = (int)((b->age >> 2) & 7u);
            put_px(fb, cx, cy, out);
            put_px(fb, cx + hx[hi] / 2, cy + hy[hi] / 2, out);
            put_px(fb, cx + hx[hi], cy + hy[hi], pack_rgba(226, 48, 56, 255));

            /* Motion streak opposite flight direction */
            int sx = b->dir ? (x + 19) : (x - 5);
            fill_rect(fb, sx, y + 8, 4, 1, cyan);
            fill_rect(fb, b->dir ? (sx + 1) : (sx - 1), y + 12, 4, 1, pack_rgba(196, 244, 255, 255));
            break;
        }

        case BONUS_UFO: {
            /* 26x14 Rare Mt. Hood Saucer fly-by */
            uint32_t out    = pack_rgba(14, 22, 28, 255);
            uint32_t dome   = pack_rgba(88, 242, 212, 255);
            uint32_t domehi = pack_rgba(228, 255, 248, 255);
            uint32_t metal  = pack_rgba(176, 194, 214, 255);
            uint32_t shade  = pack_rgba(104, 122, 146, 255);

            /* Dome */
            fill_rect(fb, x + 9, y + 1, 8, 4, dome);
            fill_rect(fb, x + 10, y, 6, 1, out);
            put_px(fb, x + 8, y + 2, out);
            put_px(fb, x + 8, y + 3, out);
            put_px(fb, x + 17, y + 2, out);
            put_px(fb, x + 17, y + 3, out);
            fill_rect(fb, x + 10, y + 2, 2, 2, domehi);

            /* Saucer disc */
            fill_rect(fb, x + 3, y + 4, 20, 2, out);
            fill_rect(fb, x + 1, y + 6, 24, 3, metal);
            fill_rect(fb, x + 3, y + 9, 20, 2, shade);
            fill_rect(fb, x + 6, y + 11, 14, 1, out);
            draw_rect_outline(fb, x + 1, y + 5, 24, 5, out);

            /* 4 chasing rim lights */
            int lit = (int)((frame >> 2) & 3u);
            for (int li = 0; li < 4; li++) {
                uint32_t lc = (li == lit) ? pack_rgba(255, 232, 72, 255) : pack_rgba(92, 246, 224, 255);
                fill_rect(fb, x + 5 + li * 5, y + 7, 2, 2, lc);
            }
            /* Faint tractor glow pixel under center */
            if ((frame & 4u) == 0u) {
                fill_rect_blend(fb, x + 11, y + 12, 4, 2, 92, 246, 224, 110);
            }
            break;
        }
    }
}

static void draw_beer_mug(uint32_t *fb, int x, int y) {
    /* 10x13 frosty golden draft pint with foamy white head & handle */
    uint32_t out   = pack_rgba(24, 18, 12, 255);
    uint32_t foam  = pack_rgba(255, 252, 240, 255);
    uint32_t amber = pack_rgba(232, 162, 36, 255);
    uint32_t gold  = pack_rgba(252, 206, 72, 255);
    /* Handle */
    fill_rect(fb, x + 7, y + 5, 3, 6, out);
    fill_rect(fb, x + 7, y + 6, 2, 4, amber);
    /* Glass mug */
    fill_rect(fb, x, y + 3, 8, 10, out);
    fill_rect(fb, x + 1, y + 4, 6, 8, amber);
    fill_rect(fb, x + 2, y + 4, 2, 7, gold);
    /* Frothy billowing foam head */
    fill_rect(fb, x - 1, y + 1, 9, 4, foam);
    fill_rect(fb, x + 1, y, 5, 2, foam);
    put_px(fb, x, y + 5, foam); /* foam drip */
}

static void draw_heist_target(uint32_t *fb, const HeistTarget *h, uint32_t frame, uint8_t stage_id) {
    int x = h->x, y = h->y;
    int hit_flash = (h->state == 1 && (frame & 2u));

    switch ((HeistKind)h->kind) {
        case HT_BEER_SQUATCH:
        case HT_BEER_GOLD: {
            uint8_t ek = (h->kind == HT_BEER_GOLD) ? ENT_GOLDEN : ENT_BROWN;
            draw_squatch_sprite(fb, x, y, ek, h->state == 1 ? SQ_HIT : SQ_ROAM,
                                h->anim, h->dir, hit_flash);
            /* Stolen frosty beer pint hoisted in front/beside the thief! */
            int mx = h->dir ? (x - 4) : (x + 22);
            draw_beer_mug(fb, mx, y + 8 - (int)((h->anim & 4u) ? 1 : 0));
            if (h->kind == HT_BEER_GOLD) {
                /* Double-pint bonus thief! */
                int mx2 = h->dir ? (x + 22) : (x - 4);
                draw_beer_mug(fb, mx2, y + 10);
            }
            break;
        }

        case HT_BARTENDER: {
            /* Friendly Charlie (Govt. Camp) or Pub 26 Server (Welches)! */
            static const char *const CHARLIE[16] = {
                "....111111....",
                "...12222221...",
                "...13333331...",
                "...13133131...",
                "...13111131...", /* handlebar mustache */
                "....133331....",
                "...11455411...", /* bowtie / collar */
                "..1444444441..",
                ".141666666141.", /* apron */
                ".131666666131.",
                ".111666666111.",
                "...16666661...",
                "...16666661...",
                "...17711771...",
                "...17711771...",
                "...111..111...",
            };
            int is_pub26 = (stage_id == BONUS_STAGE_PUB26);
            uint32_t pal[8] = {0};
            pal[1] = hit_flash ? pack_rgba(255, 255, 255, 255) : pack_rgba(24, 18, 16, 255);
            pal[2] = is_pub26 ? pack_rgba(68, 42, 24, 255)   : pack_rgba(128, 76, 40, 255);  /* Hair */
            pal[3] = pack_rgba(246, 204, 162, 255);                                          /* Skin */
            pal[4] = is_pub26 ? pack_rgba(156, 56, 44, 255)  : pack_rgba(52, 82, 128, 255);  /* Shirt */
            pal[5] = is_pub26 ? pack_rgba(242, 202, 72, 255) : pack_rgba(226, 48, 48, 255);  /* Collar/bowtie */
            pal[6] = is_pub26 ? pack_rgba(38, 118, 66, 255)  : pack_rgba(248, 248, 252, 255);/* Apron */
            pal[7] = pack_rgba(58, 42, 32, 255);                                             /* Trousers */
            draw_grid_sprite(fb, x - 2, y, CHARLIE, 16, 14, 2, 0, pal);
            /* Silver serving tray with frosted root beer */
            fill_rect(fb, x + 16, y + 16, 14, 2, pack_rgba(202, 214, 228, 255));
            fill_rect(fb, x + 20, y + 10, 5, 6, pack_rgba(138, 72, 32, 255));
            fill_rect(fb, x + 20, y + 9, 5, 2, pack_rgba(255, 252, 240, 255));
            draw_text_center(fb, x + 12, y - 9, is_pub26 ? "SERVER" : "CHARLIE",
                             pack_rgba(142, 236, 152, 255), 1, pack_rgba(0, 0, 0, 255));
            break;
        }

        case HT_PRETZEL: {
            /* 18x18 crispy salted golden-brown pretzel */
            uint32_t out  = pack_rgba(68, 34, 12, 255);
            uint32_t gold = hit_flash ? pack_rgba(255, 255, 255, 255) : pack_rgba(218, 138, 48, 255);
            uint32_t salt = pack_rgba(255, 252, 242, 255);
            draw_circle_outline(fb, x + 5, y + 7, 5, out);
            draw_circle_outline(fb, x + 5, y + 7, 4, gold);
            draw_circle_outline(fb, x + 12, y + 7, 5, out);
            draw_circle_outline(fb, x + 12, y + 7, 4, gold);
            fill_rect(fb, x + 5, y + 10, 8, 4, gold);
            draw_rect_outline(fb, x + 5, y + 10, 8, 4, out);
            put_px(fb, x + 4, y + 4, salt);
            put_px(fb, x + 13, y + 5, salt);
            put_px(fb, x + 9, y + 11, salt);
            break;
        }

        case HT_PIZZA: {
            /* 18x18 hot Pub 26 pepperoni pizza slice! */
            uint32_t out    = pack_rgba(62, 28, 12, 255);
            uint32_t crust  = hit_flash ? pack_rgba(255, 255, 255, 255) : pack_rgba(218, 148, 58, 255);
            uint32_t cheese = hit_flash ? pack_rgba(255, 255, 255, 255) : pack_rgba(252, 212, 72, 255);
            uint32_t pep    = pack_rgba(212, 42, 36, 255);
            /* Golden crust along top */
            fill_rect(fb, x + 1, y + 1, 16, 4, crust);
            draw_rect_outline(fb, x + 1, y + 1, 16, 4, out);
            /* Melted cheese triangle */
            for (int dy = 0; dy < 12; dy++) {
                int half = 7 - (dy * 7) / 12;
                if (half < 1) half = 1;
                for (int dx = -half; dx <= half; dx++) {
                    uint32_t c = (dx == -half || dx == half || dy == 11) ? out : cheese;
                    put_px(fb, x + 9 + dx, y + 5 + dy, c);
                }
            }
            /* Pepperoni spots */
            fill_rect(fb, x + 6, y + 6, 3, 3, pep);
            fill_rect(fb, x + 11, y + 7, 3, 3, pep);
            fill_rect(fb, x + 8, y + 11, 2, 2, pep);
            break;
        }

        case HT_CLAY_BERRY: {
            /* 18x12 purple Huckleberry clay pigeon disc */
            uint32_t out  = pack_rgba(26, 14, 42, 255);
            uint32_t mid  = hit_flash ? pack_rgba(255, 255, 255, 255) : pack_rgba(128, 62, 208, 255);
            uint32_t rim  = pack_rgba(244, 204, 72, 255);
            uint32_t hi   = pack_rgba(202, 152, 255, 255);
            fill_rect(fb, x + 2, y, 14, 12, out);
            fill_rect(fb, x, y + 2, 18, 8, out);
            fill_rect(fb, x + 1, y + 3, 16, 6, rim);
            fill_rect(fb, x + 3, y + 1, 12, 10, rim);
            fill_rect(fb, x + 3, y + 3, 12, 6, mid);
            fill_rect(fb, x + 4, y + 3, 6, 2, hi);
            break;
        }

        case HT_CLAY_PIE: {
            /* 22x12 golden Huckleberry pie tin! */
            uint32_t out   = pack_rgba(62, 36, 12, 255);
            uint32_t crust = hit_flash ? pack_rgba(255, 255, 255, 255) : pack_rgba(246, 202, 78, 255);
            uint32_t berry = pack_rgba(132, 48, 198, 255);
            uint32_t tin   = pack_rgba(196, 210, 226, 255);
            fill_rect(fb, x + 2, y, 18, 12, out);
            fill_rect(fb, x, y + 3, 22, 6, out);
            fill_rect(fb, x + 1, y + 4, 20, 4, tin);
            fill_rect(fb, x + 2, y + 2, 18, 6, crust);
            fill_rect(fb, x + 4, y + 3, 14, 4, berry);
            fill_rect(fb, x + 6, y + 4, 10, 1, crust);
            fill_rect(fb, x + 10, y + 2, 2, 6, crust);
            break;
        }
    }
}

static void draw_gem_e4(uint32_t *fb, int x, int y, uint32_t wheel_phase,
                        int headlights_on, int with_squatch, uint32_t sq_frame) {
    uint32_t outline   = pack_rgba(22, 26, 32, 255);
    uint32_t red       = pack_rgba(214, 38, 38, 255);
    uint32_t red_hi    = pack_rgba(244, 78, 72, 255);
    uint32_t red_shd   = pack_rgba(142, 20, 24, 255);
    uint32_t white     = pack_rgba(246, 248, 252, 255);
    uint32_t white_shd = pack_rgba(206, 214, 226, 255);
    uint32_t bumper    = pack_rgba(28, 30, 36, 255);
    uint32_t hub       = pack_rgba(210, 218, 228, 255);
    uint32_t trim      = pack_rgba(236, 192, 86, 255);

    /* Rear mini golf bag rack + mounting brackets (x+0..8, y+11..24) */
    fill_rect(fb, x + 5, y + 15, 5, 2, outline);
    fill_rect(fb, x + 5, y + 21, 3, 2, outline);
    fill_rect(fb, x + 2, y + 7, 1, 5, hub);
    fill_rect(fb, x + 4, y + 6, 1, 6, hub);
    fill_rect(fb, x + 5, y + 8, 1, 4, trim);
    fill_rect(fb, x + 0, y + 11, 6, 13, red);
    fill_rect(fb, x + 1, y + 12, 4, 4, white);
    draw_rect_outline(fb, x + 0, y + 11, 6, 13, outline);

    /* Two rows of white vinyl bench seats (classic 4-passenger e4) */
    fill_rect(fb, x + 13, y + 11, 4, 9, white_shd);   /* rear backrest */
    fill_rect(fb, x + 13, y + 11, 3, 8, white);
    draw_rect_outline(fb, x + 13, y + 11, 4, 9, outline);
    fill_rect(fb, x + 13, y + 16, 13, 4, white);      /* rear cushion */
    draw_rect_outline(fb, x + 13, y + 16, 13, 4, outline);

    fill_rect(fb, x + 33, y + 11, 4, 9, white_shd);   /* front backrest */
    fill_rect(fb, x + 33, y + 11, 3, 8, white);
    draw_rect_outline(fb, x + 33, y + 11, 4, 9, outline);
    fill_rect(fb, x + 33, y + 16, 12, 4, white);      /* front cushion */
    draw_rect_outline(fb, x + 33, y + 16, 12, 4, outline);

    /* Seated 'Squatch driver inside cab (10 rows, no legs poking beneath body!) */
    if (with_squatch) {
        static const char *const DRIVER_IDLE[10] = {
            "....111111....",
            "...12222221...",
            "..122333221...",
            "..121111121...",
            "..121411421...",
            "..124444421...",
            "..122411421...",
            ".11222222211..",
            ".122222222221.",
            ".122222222221.",
        };
        static const char *const DRIVER_WAVE[10] = {
            "....111111.11.",
            "...12222221141",
            "..122333221221",
            "..12111112121.",
            "..12141142121.",
            "..12444442221.",
            "..1224114221..",
            ".1122222221...",
            ".12222222221..",
            ".12222222221..",
        };
        uint32_t pal[10] = {0};
        pal[1] = pack_rgba(32, 18, 12, 255);
        pal[2] = pack_rgba(116, 68, 38, 255);
        pal[3] = pack_rgba(156, 98, 56, 255);
        pal[4] = pack_rgba(214, 166, 124, 255);
        draw_grid_sprite(fb, x + 28, y + 3,
                         ((sq_frame >> 3) & 1u) ? DRIVER_WAVE : DRIVER_IDLE,
                         10, 14, 2, 0, pal);
    }

    /* Iconic curved white GEM e4 canopy roof & arched roll cage pillars */
    fill_rect(fb, x + 16, y, 30, 1, outline);
    fill_rect(fb, x + 13, y + 1, 36, 3, white);
    fill_rect(fb, x + 15, y + 1, 32, 1, white);
    fill_rect(fb, x + 16, y + 1, 30, 1, white);
    fill_rect(fb, x + 12, y + 2, 1, 2, outline);
    fill_rect(fb, x + 49, y + 2, 1, 2, outline);
    fill_rect(fb, x + 13, y + 3, 36, 1, red); /* subtle red roof stripe accent */
    fill_rect(fb, x + 13, y + 4, 36, 1, outline);

    /* Sloped white rear C-pillar */
    for (int i = 0; i <= 16; i++) {
        int px = x + 13 - (i * 5) / 16;
        int py = y + 3 + i;
        put_px(fb, px - 1, py, outline);
        fill_rect(fb, px, py, 3, 1, white);
        put_px(fb, px + 3, py, outline);
    }
    /* Center white B-pillar dividing rear & front seats */
    fill_rect(fb, x + 30, y + 4, 1, 16, outline);
    fill_rect(fb, x + 31, y + 4, 2, 16, white);
    fill_rect(fb, x + 33, y + 4, 1, 16, outline);

    /* Raked icy-blue tinted windshield + steering column/wheel */
    for (int i = 0; i <= 14; i++) {
        int gx = x + 47 + (i * 9) / 14;
        int gy = y + 4 + i;
        fill_rect_blend(fb, gx - 2, gy, 3, 1, 176, 228, 255, 115);
    }
    fill_rect(fb, x + 49, y + 13, 2, 7, outline);
    fill_rect(fb, x + 47, y + 12, 5, 2, outline);

    /* Swept-back white front A-pillar */
    for (int i = 0; i <= 16; i++) {
        int px = x + 47 + (i * 10) / 16;
        int py = y + 3 + i;
        put_px(fb, px - 1, py, outline);
        fill_rect(fb, px, py, 3, 1, white);
        put_px(fb, px + 3, py, outline);
    }

    /* Two-tone red-and-white lower GEM e4 body (y+19..32) */
    /* Sloped cherry-red front hood / nose (x+55..70) */
    for (int col = 0; col <= 14; col++) {
        int hx = x + 55 + col;
        int top = y + 18 + (col * 5) / 14;
        put_px(fb, hx, top - 1, outline);
        put_px(fb, hx, top, red_hi);
        fill_rect(fb, hx, top + 1, 1, (y + 31) - (top + 1), red);
    }
    /* Crisp white upper beltline trim */
    fill_rect(fb, x + 6, y + 20, 50, 2, white);
    fill_rect(fb, x + 6, y + 19, 50, 1, outline);
    /* Cherry-red main side panel & deep-red lower rocker shadow */
    fill_rect(fb, x + 6, y + 22, 63, 9, red);
    fill_rect(fb, x + 6, y + 29, 63, 2, red_shd);
    fill_rect(fb, x + 6, y + 31, 63, 1, outline);
    fill_rect(fb, x + 6, y + 20, 1, 12, outline);
    fill_rect(fb, x + 69, y + 23, 1, 8, outline);

    /* Black wrap-around front/rear bumpers */
    fill_rect(fb, x + 4, y + 27, 4, 4, bumper);
    fill_rect(fb, x + 68, y + 27, 4, 4, bumper);

    /* Rear taillight, front amber corner blinker & round headlight */
    fill_rect(fb, x + 6, y + 22, 2, 3, red_hi);
    fill_rect(fb, x + 66, y + 27, 2, 2, pack_rgba(255, 168, 48, 255));
    fill_rect(fb, x + 66, y + 23, 4, 4, headlights_on
              ? pack_rgba(255, 246, 168, 255) : pack_rgba(214, 218, 206, 255));
    draw_rect_outline(fb, x + 66, y + 23, 4, 4, outline);

    /* Forward translucent headlight beam cone when headlights are on */
    if (headlights_on) {
        for (int dx = 1; dx <= 28; dx++) {
            int spread = 2 + dx / 3;
            uint8_t a = (uint8_t)(68 - dx * 2);
            fill_rect_blend(fb, x + 69 + dx, y + 25 - spread / 2, 1, spread, 255, 246, 178, a);
        }
    }

    /* Crisp white "KNAPP" lettering centered cleanly between the wheel wells */
    draw_text(fb, x + 22, y + 23, "KNAPP", white, 1, red_shd);

    /* Two 12-inch tires with spinning 4-spoke silver alloy wheels (radius 5) */
    int diag = (int)((wheel_phase / 2u) & 1u);
    for (int w = 0; w < 2; w++) {
        int wx = x + (w == 0 ? 15 : 57);
        int wy = y + 32;
        fill_rect(fb, wx - 2, wy - 5, 5, 11, bumper);
        fill_rect(fb, wx - 5, wy - 2, 11, 5, bumper);
        fill_rect(fb, wx - 4, wy - 3, 9, 7, bumper);
        fill_rect(fb, wx - 3, wy - 4, 7, 9, bumper);
        /* Silver rim ring + hub */
        fill_rect(fb, wx - 2, wy - 2, 5, 5, hub);
        put_px(fb, wx, wy, outline);
        if (diag) {
            put_px(fb, wx - 2, wy - 2, bumper);
            put_px(fb, wx + 2, wy - 2, bumper);
            put_px(fb, wx - 2, wy + 2, bumper);
            put_px(fb, wx + 2, wy + 2, bumper);
        } else {
            put_px(fb, wx, wy - 2, bumper);
            put_px(fb, wx, wy + 2, bumper);
            put_px(fb, wx - 2, wy, bumper);
            put_px(fb, wx + 2, wy, bumper);
        }
    }
}

static void draw_story_card(const Game *g, uint32_t *fb) {
    typedef struct {
        const char *tag;
        const char *title;
        const char *l1;
        const char *l2;
        const char *l3;
        LocationId  loc;
        uint8_t     show_beer;
    } StoryCardInfo;
    static const StoryCardInfo STORIES[NUM_STORIES] = {
        { "PROLOGUE",  "WELCHES FAIRWAY HEIST",
          "HOLE 18 AT MT. HOOD RESORT!",
          "A 'SQUATCH SWIPED THE KNAPP'S",
          "RED & WHITE GEM E4 GOLF CART!",
          LOC_RESORT, 0 },
        { "BONUS 1",   "PUB 26 PATIO HEIST",
          "HE PARKED THE GEM E4 AT PUB 26",
          "AND WENT FOR THE COLD PINTS!",
          "SAVE THE BEER! SPARE STAFF!",
          LOC_PUB26, 1 },
        { "CHAPTER 2", "UP HIGHWAY 26",
          "DAWN AT TRILLIUM LAKE.",
          "WE SPOTTED TIRE TRACKS AND",
          "FOOTPRINTS PAST THE DOCK!",
          LOC_TRILLIUM, 0 },
        { "CHAPTER 3", "TRACKS IN THE SNOW",
          "GIANT PRINTS BY TIMBERLINE!",
          "HE'S HEADED STRAIGHT DOWN",
          "TOWARD GOVERNMENT CAMP.",
          LOC_TIMBERLINE, 0 },
        { "BONUS 2",   "CHARLIE'S BAR HEIST",
          "THE 'SQUATCH SLIPPED INTO",
          "CHARLIE'S FOR A COLD PINT!",
          "SAVE THE BEER! SPARE CHARLIE!",
          LOC_CHARLIES, 1 },
        { "CHAPTER 4", "CUT OFF AT THE TAP",
          "THIRSTY & GRUMPY, HE BOLTED",
          "DOWN THE TRAIL TO RAMONA",
          "FALLS. FOLLOW THE MIST!",
          LOC_RAMONA, 0 },
        { "BONUS 3",   "HUCKLEBERRY RANGE",
          "FLYING CLAYS & PIE TINS!",
          "WARM UP YOUR AIM BEFORE",
          "NIGHT FALLS ON MT. HOOD.",
          LOC_RAMONA, 0 },
        { "CHAPTER 5", "ONE LAST CAMPFIRE",
          "MOONLIGHT AT LOST LAKE.",
          "HIKERS SAW THE ALPHA CLAN",
          "GATHERING BY THE EMBERS!",
          LOC_LOSTLAKE, 0 },
        { "FINALE",    "SUMMIT SHOWDOWN",
          "TOP OF MT. HOOD! BLIZZARD!",
          "THE ALPHA 'SQUATCH HAS THE",
          "GEM E4! SHOOT SNOWBALLS!",
          LOC_SUMMIT, 0 },
        { "EPILOGUE",  "LEGEND OF MT. HOOD",
          "KNAPP'S GEM E4 IS BACK HOME!",
          "DRINKS ON US AT CHARLIE'S!",
          "WAIT... WHO TOOK THE KEYS?",
          LOC_CHARLIES, 1 },
    };

    uint8_t sid = (g->story_id < NUM_STORIES) ? g->story_id : 0;
    const StoryCardInfo *st = &STORIES[sid];

    /* Warm comic-book parchment border over dimmed scene backdrop */
    memcpy(fb, bg_cache[st->loc], sizeof(bg_cache[0]));
    fill_rect_blend(fb, 0, 0, FB_W, FB_H, 10, 14, 22, 175);

    /* Main comic card frame */
    fill_rect(fb, 20, 26, 387, 188, pack_rgba(18, 22, 34, 255));
    draw_rect_outline(fb, 20, 26, 387, 188, pack_rgba(238, 192, 86, 255));
    draw_rect_outline(fb, 22, 28, 383, 184, pack_rgba(104, 72, 32, 255));

    /* Top chapter ribbon */
    int is_bonus_card = (sid == STORY_PUB26 || sid == STORY_CHARLIES || sid == STORY_BERRY);
    fill_rect(fb, 34, 18, 110, 18, is_bonus_card
              ? pack_rgba(156, 72, 26, 255) : pack_rgba(40, 102, 62, 255));
    draw_rect_outline(fb, 34, 18, 110, 18, pack_rgba(255, 226, 128, 255));
    draw_text_center(fb, 89, 23, st->tag, pack_rgba(255, 248, 220, 255), 1, 0);

    /* Left framed 16-bit scene illustration (146x120) */
    int px = 34, py = 52, pw = 146, ph = 120;
    for (int sy = 0; sy < ph; sy++) {
        int src_y = (sy * HUD_Y) / ph;
        for (int sx = 0; sx < pw; sx++) {
            int src_x = (sx * FB_W) / pw;
            put_px(fb, px + sx, py + sy, bg_cache[st->loc][src_y * FB_W + src_x]);
        }
    }
    if (st->show_beer) {
        draw_squatch_sprite(fb, px + 56, py + 58, ENT_BROWN, SQ_ROAM, (uint8_t)g->frame, 0, 0);
        draw_beer_mug(fb, px + 84, py + 62);
    } else if (sid == STORY_INTRO) {
        draw_gem_e4(fb, px + 37, py + 62 + (int)((g->frame >> 3) & 1u), 0, 1, 1, g->frame);
    } else if (sid == STORY_SUMMIT) {
        draw_boss_sprite(fb, &(Boss){ .x = (int16_t)(px + 12), .y = (int16_t)(py + 44), .dir = 0, .state = BOSS_ST_WINDUP });
        draw_gem_e4(fb, px + 66, py + 72, 0, 0, 0, 0);
    } else if (sid == STORY_BERRY) {
        HeistTarget clay = { .active = 1, .kind = HT_CLAY_BERRY, .x = (int16_t)(px + 34), .y = (int16_t)(py + 46) };
        HeistTarget pie  = { .active = 1, .kind = HT_CLAY_PIE,   .x = (int16_t)(px + 86), .y = (int16_t)(py + 30) };
        draw_heist_target(fb, &clay, g->frame, BONUS_STAGE_BERRY);
        draw_heist_target(fb, &pie, g->frame, BONUS_STAGE_BERRY);
    } else {
        draw_squatch_sprite(fb, px + 58, py + 62, (sid == STORY_TIMBERLINE) ? ENT_SILVERBACK : ENT_BROWN,
                            SQ_LOOK, (uint8_t)g->frame, 0, 0);
    }
    draw_rect_outline(fb, px, py, pw, ph, pack_rgba(238, 192, 86, 255));

    /* Right comic text panel */
    draw_text(fb, 194, 56, st->title, pack_rgba(255, 228, 118, 255), 1, pack_rgba(0, 0, 0, 255));
    fill_rect(fb, 194, 68, 198, 2, pack_rgba(238, 192, 86, 255));
    draw_text(fb, 194, 82,  st->l1, pack_rgba(244, 248, 255, 255), 1, 0);
    draw_text(fb, 194, 98,  st->l2, pack_rgba(218, 228, 244, 255), 1, 0);
    draw_text(fb, 194, 114, st->l3, pack_rgba(255, 222, 146, 255), 1, 0);

    if (sid == STORY_PUB26) {
        draw_text(fb, 194, 142, "20 SEC  -  SPARE THE SERVER!", pack_rgba(128, 232, 255, 255), 1, 0);
    } else if (sid == STORY_CHARLIES) {
        draw_text(fb, 194, 142, "20 SEC  -  SPARE CHARLIE!", pack_rgba(128, 232, 255, 255), 1, 0);
    } else if (sid == STORY_BERRY) {
        draw_text(fb, 194, 142, "20 SEC  -  HIT 12+ FOR BONUS", pack_rgba(128, 232, 255, 255), 1, 0);
    } else if (sid == STORY_ENDING) {
        char sbuf[32];
        if (g->num_players == 2) {
            snprintf(sbuf, sizeof(sbuf), "P1:%u  P2:%u", (unsigned)g->p[0].score, (unsigned)g->p[1].score);
        } else {
            snprintf(sbuf, sizeof(sbuf), "FINAL SCORE: %u", (unsigned)g->p[0].score);
        }
        draw_text(fb, 194, 142, sbuf, pack_rgba(148, 236, 168, 255), 1, 0);
    }

    /* Blinking continue prompt */
    uint32_t pcol = ((g->frame & 16u) < 8u) ? pack_rgba(255, 232, 128, 255) : pack_rgba(176, 192, 214, 255);
    draw_text_center(fb, FB_W / 2, 188,
                     g->story_guard > 0 ? "..." : "TAP / B / + : CONTINUE",
                     pcol, 1, pack_rgba(0, 0, 0, 255));
}

static void draw_getaway_speech(uint32_t *fb, int bx, int by, const char *msg) {
    int tw = text_width(msg, 1);
    int bw = tw + 12;
    int bh = 16;
    if (bx < 4) bx = 4;
    if (bx + bw > FB_W - 4) bx = FB_W - 4 - bw;
    if (by < 25) by = 25;
    fill_rect(fb, bx, by, bw, bh, pack_rgba(250, 248, 240, 255));
    draw_rect_outline(fb, bx, by, bw, bh, pack_rgba(22, 26, 32, 255));
    /* Small speech pointer tail */
    fill_rect(fb, bx + 14, by + bh, 5, 2, pack_rgba(250, 248, 240, 255));
    fill_rect(fb, bx + 13, by + bh, 1, 3, pack_rgba(22, 26, 32, 255));
    fill_rect(fb, bx + 19, by + bh, 1, 2, pack_rgba(22, 26, 32, 255));
    draw_text(fb, bx + 6, by + 5, msg, pack_rgba(24, 28, 36, 255), 1, 0);
}

static void draw_ambient_fx(const Game *g, uint32_t *fb);

static void draw_getaway_cutscene(const Game *g, uint32_t *fb) {
    uint16_t t = g->cut_timer;
    memcpy(fb, bg_cache[LOC_RESORT], sizeof(bg_cache[0]));
    draw_ambient_fx(g, fb);

    int cart_x = 96;
    int cart_y = 122;

    if (t < 55) {
        if (t < 24) {
            draw_gem_e4(fb, cart_x, cart_y, 0, 0, 0, 0);
            int sx = 68 + (int)t * 2;
            int sy = 120 - (int)(16.0f * sinf((float)t / 24.0f * 3.14159f));
            draw_squatch_sprite(fb, sx, sy, ENT_BROWN, SQ_ROAM, (uint8_t)t, 0, 0);
        } else {
            int rev = (int)((t >> 1) & 1u);
            draw_gem_e4(fb, cart_x, cart_y + rev, 0, 1, 1, t);
            draw_getaway_speech(fb, cart_x + 12, cart_y - 22, "NICE RIDE, KNAPPS!");
        }
    } else {
        float u = (float)(t - 55);
        cart_x = 96 + (int)(0.55f * u + 0.0085f * u * u);
        cart_y = 122 + (int)((t / 3u) & 1u);

        /* Fairway tire tracks left behind the peeling-out rear wheel */
        int track_end = cart_x + 15;
        if (track_end > FB_W) track_end = FB_W;
        if (track_end > 106) {
            fill_rect_blend(fb, 106, 156, track_end - 106, 2, 18, 56, 22, 145);
            fill_rect_blend(fb, 106, 159, track_end - 106, 2, 18, 56, 22, 145);
        }

        if (t < 255) {
            /* Action speed lines trailing behind the roof as the GEM e4 accelerates */
            if (t > 95) {
                for (int sl = 0; sl < 4; sl++) {
                    int lx = cart_x - 10 - sl * 9 - (int)((t * 3u) % 10u);
                    int ly = cart_y + 4 + sl * 7;
                    fill_rect(fb, lx, ly, 12 + (sl & 1) * 8, 1, pack_rgba(255, 252, 232, 255));
                }
            }
            draw_gem_e4(fb, cart_x, cart_y, t, 1, 1, t);
            if (cart_x < 260) {
                draw_getaway_speech(fb, cart_x + 10, cart_y - 22, "SEE YA AT PUB 26!");
            }
        }
    }

    /* Composite Hole 18 foreground hedgerow, golf bag & tee sign in front for depth */
    {
        const uint32_t *fg = fg_layer[LOC_RESORT];
        int k = fg_min_y[LOC_RESORT] * FB_W;
        const int end = FB_W * HUD_Y;
        for (; k < end; k++) {
            uint32_t px = fg[k];
            if (px & 0xFFu) fb[k] = px;
        }
    }

    /* Dramatic getaway card once the cart leaves the fairway */
    if (t >= 245) {
        fill_rect_blend(fb, 0, 22, FB_W, HUD_Y - 22, 10, 16, 24, 95);
        fill_rect(fb, 86, 66, 255, 58, pack_rgba(18, 22, 34, 255));
        draw_rect_outline(fb, 86, 66, 255, 58, pack_rgba(238, 192, 86, 255));
        draw_rect_outline(fb, 88, 68, 251, 54, pack_rgba(156, 38, 36, 255));
        draw_text_center(fb, FB_W / 2, 79,  "THE 'SQUATCH GOT AWAY!", pack_rgba(255, 228, 118, 255), 1, pack_rgba(0, 0, 0, 255));
        draw_text_center(fb, FB_W / 2, 99,  "CHASE THE GEM E4 UP HWY 26!", pack_rgba(244, 248, 255, 255), 1, 0);
    }

    /* Cinematic top & bottom dark navy letterbox bars */
    fill_rect(fb, 0, 0, FB_W, 22, pack_rgba(12, 16, 26, 255));
    fill_rect(fb, 0, 21, FB_W, 1, pack_rgba(238, 192, 86, 255));
    draw_text(fb, 10, 7, "WELCHES, OR - HOLE 18", pack_rgba(255, 228, 128, 255), 1, 0);
    if (g->cut_guard == 0) {
        draw_text(fb, 340, 7, "SKIP: TAP / B", pack_rgba(196, 212, 232, 255), 1, 0);
    }

    fill_rect(fb, 0, HUD_Y, FB_W, FB_H - HUD_Y, pack_rgba(12, 16, 26, 255));
    fill_rect(fb, 0, HUD_Y, FB_W, 1, pack_rgba(238, 192, 86, 255));
    if (t < 55) {
        draw_text_center(fb, FB_W / 2, 203, "HOLD EVERYTHING! THAT 'SQUATCH JUST HOPPED", pack_rgba(244, 248, 255, 255), 1, 0);
        draw_text_center(fb, FB_W / 2, 219, "INTO THE KNAPP'S RED & WHITE GEM E4!", pack_rgba(255, 222, 146, 255), 1, 0);
    } else if (t < 175) {
        draw_text_center(fb, FB_W / 2, 203, "HE'S TEARING ACROSS HOLE 18 AT FULL SPEED!", pack_rgba(244, 248, 255, 255), 1, 0);
        draw_text_center(fb, FB_W / 2, 219, "TURF FLYING - HEADLIGHTS ON - NO BRAKES!", pack_rgba(255, 222, 146, 255), 1, 0);
    } else {
        draw_text_center(fb, FB_W / 2, 203, "HE'S HEADED STRAIGHT FOR HIGHWAY 26!", pack_rgba(244, 248, 255, 255), 1, 0);
        draw_text_center(fb, FB_W / 2, 219, "GRAB YOUR GEAR AND GET THAT GEM E4 BACK!", pack_rgba(255, 222, 146, 255), 1, 0);
    }
}

static void draw_boss_hp_bar(const Game *g, uint32_t *fb) {
    int i;
    int max_hp = g->boss.max_hp > 0 ? g->boss.max_hp : BOSS_MAX_HP;
    int seg_w = (max_hp > 15) ? 6 : 11;
    int gap = 2;
    int total_w = max_hp * (seg_w + gap) - gap;
    int bar_x = 110 + (207 - total_w) / 2;
    int bar_y = 14, seg_h = 8;
    fill_rect(fb, 110, 4, 207, 24, pack_rgba(16, 22, 34, 255));
    draw_rect_outline(fb, 110, 4, 207, 24, g->boss.enraged ? pack_rgba(255, 92, 76, 255) : pack_rgba(238, 192, 86, 255));
    draw_text_center(fb, FB_W / 2, 6,
                     g->boss.enraged ? "ALPHA 'SQUATCH (ENRAGED!)" : "ALPHA 'SQUATCH",
                     g->boss.enraged ? pack_rgba(255, 116, 98, 255) : pack_rgba(255, 228, 128, 255), 1, 0);
    for (i = 0; i < max_hp; i++) {
        int sx = bar_x + i * (seg_w + gap);
        uint32_t col = (i < g->boss.hp)
            ? (g->boss.enraged ? pack_rgba(255, 76, 62, 255) : pack_rgba(236, 178, 56, 255))
            : pack_rgba(38, 44, 58, 255);
        fill_rect(fb, sx, bar_y, seg_w, seg_h, col);
        draw_rect_outline(fb, sx, bar_y, seg_w, seg_h, pack_rgba(12, 16, 24, 255));
    }
}

/* ============================================================================
 * Ambient Location FX
 * ============================================================================ */

static void draw_ambient_fx(const Game *g, uint32_t *fb) {
    uint32_t f = g->frame;
    int i;
    if (g->cur_loc == LOC_RESORT) {
        /* Fluttering red 18th-hole golf flag on the green */
        int wave = (int)((f / 10u) & 1u);
        fill_rect(fb, 295, 95, 12, 7, pack_rgba(224, 46, 42, 255));
        fill_rect(fb, 307, 96 + wave, 5, 5, pack_rgba(224, 46, 42, 255));
        fill_rect(fb, 295, 95, 12, 1, pack_rgba(255, 126, 118, 255));
        /* Soft morning dew glints on the fairway */
        for (i = 0; i < 6; i++) {
            if (((f / 12u + (uint32_t)i) & 3u) == 0u) {
                int gx = 48 + (i * 58) % 330;
                int gy = 128 + (i * 9) % 24;
                put_px(fb, gx, gy, pack_rgba(255, 252, 212, 255));
            }
        }
    } else if (g->cur_loc == LOC_LOSTLAKE) {
        /* Crackling campfire flames */
        for (i = 0; i < 5; i++) {
            int fx = 260 + i * 7;
            int fh = 7 + (int)((f + i * 11) % 7);
            fill_rect(fb, fx, 156 - fh, 5, fh, pack_rgba(236, 98, 28, 255));
            fill_rect(fb, fx + 1, 156 - fh + 2, 3, fh > 2 ? fh - 2 : 1, pack_rgba(255, 224, 92, 255));
        }
        /* Rising embers */
        for (i = 0; i < 6; i++) {
            int ey = 148 - (int)((f / 2 + i * 14) % 58);
            int ex = 274 + (int)(12.0f * sinf((float)(f + i * 25) * 0.08f));
            put_px(fb, ex, ey, pack_rgba(255, 198, 72, 255));
        }
    } else if (g->cur_loc == LOC_TIMBERLINE) {
        /* Gentle alpine snow */
        for (i = 0; i < 20; i++) {
            int sx = (int)((hash2(i, 3) + f / 3 + i * 17) % FB_W);
            int sy = (int)((hash2(i, 9) + f / 2 + i * 13) % HUD_Y);
            fill_rect(fb, sx, sy, (i & 3) ? 1 : 2, (i & 3) ? 1 : 2, pack_rgba(255, 255, 255, 255));
        }
        /* Soft chimney smoke rising from Timberline Lodge */
        for (i = 0; i < 5; i++) {
            int cy = 88 - (int)((f / 3 + i * 12) % 42);
            int cx = 104 + (42 - (88 - cy)) / 2;
            fill_rect_blend(fb, cx, cy, 8, 5, 232, 240, 248, 120);
        }
    } else if (g->cur_loc == LOC_SUMMIT) {
        /* Driving diagonal Summit Ridge blizzard! */
        for (i = 0; i < 36; i++) {
            int sx = (int)((hash2(i, 19) + f * 3 + i * 23) % FB_W);
            int sy = (int)((hash2(i, 41) + f * 2 + i * 11) % HUD_Y);
            fill_rect(fb, sx, sy, (i & 3) ? 2 : 3, 1, pack_rgba(242, 250, 255, 255));
        }
    } else if (g->cur_loc == LOC_RAMONA) {
        /* Cascading mist spray */
        for (i = 0; i < 12; i++) {
            int my = 152 - (int)((f + i * 7) % 18);
            int mx = 142 + (i * 13) % 146;
            fill_rect_blend(fb, mx, my, 6, 3, 232, 250, 255, 95);
        }
    } else if (g->cur_loc == LOC_TRILLIUM) {
        /* Gentle morning mist wisps over Trillium Lake */
        int mx = (int)((f / 3) % (FB_W + 60)) - 60;
        fill_rect_blend(fb, mx, 122, 54, 4, 255, 240, 232, 65);
        fill_rect_blend(fb, (mx + 220) % FB_W, 134, 42, 3, 255, 236, 224, 55);
    } else if (g->cur_loc == LOC_CHARLIES) {
        /* Gentle winter snow seen outside Charlie's Bar window */
        for (i = 0; i < 12; i++) {
            int sx = 98 + (int)((hash2(i, 7) + f / 4 + i * 19) % 230);
            int sy = 26 + (int)((hash2(i, 13) + f / 3 + i * 9) % 86);
            put_px(fb, sx, sy, pack_rgba(244, 250, 255, 255));
        }
        /* Warm twinkling amber string bulbs across the ceiling */
        for (i = 0; i < 11; i++) {
            int bx = 24 + i * 38;
            int by = 36 + (int)(6.0f * sinf((float)bx * 0.025f));
            int glow = ((f / 14u + (uint32_t)i) & 1u);
            uint32_t bc = glow ? pack_rgba(255, 236, 146, 255) : pack_rgba(242, 178, 66, 255);
            fill_rect(fb, bx - 1, by, 3, 3, bc);
            if (glow) fill_rect_blend(fb, bx - 3, by - 2, 7, 7, 255, 212, 92, 65);
        }
    } else if (g->cur_loc == LOC_PUB26) {
        /* Warm twinkling golden Edison bulbs across Pub 26's cedar patio arch */
        for (i = 0; i < 9; i++) {
            int bx = 104 + i * 28;
            int by = 35 + (int)(5.0f * sinf((float)(bx - 92) * 0.028f));
            int glow = ((f / 12u + (uint32_t)i) & 1u);
            uint32_t bc = glow ? pack_rgba(255, 240, 162, 255) : pack_rgba(242, 174, 62, 255);
            fill_rect(fb, bx - 1, by, 3, 3, bc);
            if (glow) fill_rect_blend(fb, bx - 3, by - 2, 7, 7, 255, 206, 86, 68);
        }
        /* Subtle drifting patio hearth wisp */
        int wx = 128 + (int)((f / 4u) % 160u);
        fill_rect_blend(fb, wx, 118, 20, 3, 255, 218, 176, 48);
    }
}

/* ============================================================================
 * Bottom Duck-Hunt Style HUD
 * ============================================================================ */

static const char *const LOC_NAME[NUM_LOCATIONS] = {
    "MT. HOOD RESORT",
    "TRILLIUM LAKE",
    "TIMBERLINE LODGE",
    "RAMONA FALLS",
    "LOST LAKE CAMP",
    "SUMMIT RIDGE",
    "CHARLIE'S BAR",
    "PUB 26 WELCHES",
};

static const char *const LOC_SUB[NUM_LOCATIONS] = {
    "WELCHES GOLF",
    "DAWN MIST",
    "ALPINE SNOW",
    "EMERALD FALLS",
    "MOONLIT CAMP",
    "BLIZZARD BOSS",
    "GOVT. CAMP",
    "HWY 26 PATIO",
};

static int bonus_stage_is_pub(uint8_t id) {
    return (id == BONUS_STAGE_PUB26 || id == BONUS_STAGE_CHARLIE);
}

static const char *bonus_stage_short_name(uint8_t id) {
    if (id == BONUS_STAGE_PUB26) return "PUB 26 WELCHES";
    if (id == BONUS_STAGE_CHARLIE) return "CHARLIE'S BAR";
    return "HUCKLEBERRY";
}

static const char *bonus_stage_hud_title(uint8_t id) {
    if (id == BONUS_STAGE_PUB26) return "BONUS: PUB 26 BEER HEIST";
    if (id == BONUS_STAGE_CHARLIE) return "BONUS: CHARLIE'S BAR HEIST";
    return "BONUS: HUCKLEBERRY RANGE";
}

static void draw_player_hud_box_2p(const Game *g, uint32_t *fb, int pid, int bx, int by) {
    const PlayerState *pl = &g->p[pid];
    int bw = 128, bh = 42;
    int i;
    char buf[24];
    uint32_t border = (pid == 1) ? pack_rgba(72, 212, 255, 255) : pack_rgba(238, 192, 86, 255);
    uint32_t label_col = (pid == 1) ? pack_rgba(128, 232, 255, 255) : pack_rgba(255, 232, 136, 255);
    uint8_t is_gamepad = (pid == 0 && g->p2_setup == P2_SETUP_GAMEPAD_WIIMOTE);

    fill_rect(fb, bx, by, bw, bh, pack_rgba(18, 24, 34, 255));
    draw_rect_outline(fb, bx, by, bw, bh, border);

    snprintf(buf, sizeof(buf), "P%d:%06u", pid + 1, (unsigned)pl->score);
    draw_text(fb, bx + 5, by + 3, buf, label_col, 1, 0);
    if (pl->streak >= 3) {
        snprintf(buf, sizeof(buf), "X%u!", (unsigned)game_streak_mult(pl->streak));
        draw_text(fb, bx + bw - 22, by + 3, buf, pack_rgba(255, 224, 76, 255), 1, 0);
    } else {
        snprintf(buf, sizeof(buf), "H:%u", (unsigned)pl->hits);
        draw_text(fb, bx + bw - 29, by + 3, buf, pack_rgba(186, 200, 220, 255), 1, 0);
    }

    if (pl->reload_timer > 0) {
        int pct = ((RELOAD_FRAMES - pl->reload_timer) * 112) / RELOAD_FRAMES;
        fill_rect(fb, bx + 8, by + 15, 112, 10, pack_rgba(38, 44, 56, 255));
        fill_rect(fb, bx + 8, by + 15, pct, 10, pack_rgba(104, 224, 112, 255));
        draw_rect_outline(fb, bx + 8, by + 15, 112, 10, pack_rgba(220, 232, 240, 255));
        draw_text_center(fb, bx + bw / 2, by + 30, "RELOADING...", pack_rgba(255, 224, 92, 255), 1, 0);
    } else {
        for (i = 0; i < MAG_SIZE; i++) {
            draw_shell_compact(fb, bx + 14 + i * 18, by + 14, (i < pl->ammo), pid);
        }
        if (pl->ammo == 0 || pl->empty_flash > 0) {
            uint32_t col = ((g->frame & 8) == 0) ? pack_rgba(255, 92, 76, 255) : pack_rgba(255, 224, 92, 255);
            draw_text_center(fb, bx + bw / 2, by + 30, is_gamepad ? "ZL/ZR RLD!" : "A: RELOAD!", col, 1, 0);
        } else {
            draw_text_center(fb, bx + bw / 2, by + 30, is_gamepad ? "P1:GAMEPAD" : (pid == 0 ? "P1:WIIMOTE" : "P2:WIIMOTE"),
                             pack_rgba(164, 180, 204, 255), 1, 0);
        }
    }
}

static void draw_hud(const Game *g, uint32_t *fb) {
    int i;
    char buf[36];
    uint32_t hud_bg = pack_rgba(14, 18, 24, 255);
    uint32_t gold = pack_rgba(236, 184, 72, 255);

    /* Main bottom bar */
    fill_rect(fb, 0, HUD_Y, FB_W, FB_H - HUD_Y, hud_bg);
    fill_rect(fb, 0, HUD_Y, FB_W, 2, pack_rgba(46, 56, 70, 255));

    if (g->num_players == 2) {
        draw_player_hud_box_2p(g, fb, 0, 4, 195);

        /* Shared Center Status Box */
        fill_rect(fb, 136, 195, 155, 42, pack_rgba(20, 26, 36, 255));
        draw_rect_outline(fb, 136, 195, 155, 42, gold);
        if (g->state == ST_BONUS_PLAY || g->state == ST_BONUS_END) {
            uint8_t sec = (uint8_t)((g->bonus_timer + 59) / 60);
            int is_pub = bonus_stage_is_pub(g->bonus_stage_id);
            uint32_t tcol = (sec <= 5 && (g->frame & 8) == 0) ? pack_rgba(255, 92, 76, 255) : pack_rgba(255, 232, 112, 255);
            draw_text_center(fb, 213, 198,
                             bonus_stage_short_name(g->bonus_stage_id),
                             pack_rgba(255, 226, 128, 255), 1, 0);
            snprintf(buf, sizeof(buf), "%02uS", (unsigned)sec);
            draw_text_center(fb, 213, 209, buf, tcol, 2, pack_rgba(0, 0, 0, 255));
            snprintf(buf, sizeof(buf), is_pub ? "SAVED:%u MISS:%u" : "HITS:%u MISS:%u",
                     (unsigned)g->bonus_saved, (unsigned)g->bonus_missed);
            draw_text_center(fb, 213, 227, buf, pack_rgba(190, 228, 255, 255), 1, 0);
        } else if (g->state == ST_BOSS_INTRO || g->state == ST_BOSS_PLAY || g->state == ST_BOSS_VICTORY || g->cur_loc == LOC_SUMMIT) {
            draw_text_center(fb, 213, 199, "BOSS FINALE", pack_rgba(164, 218, 255, 255), 1, 0);
            for (i = 0; i < PLAYER_MAX_HP; i++) {
                draw_heart_icon(fb, 184 + i * 22, 210, i < g->player_hp);
            }
            draw_text_center(fb, 213, 227, "SHOOT ICE!", pack_rgba(180, 228, 255, 255), 1, 0);
        } else if (g->mode == MODE_BLITZ) {
            uint8_t sec = (uint8_t)((g->blitz_timer + 59) / 60);
            uint32_t tcol = (sec <= 10 && (g->frame & 8) == 0) ? pack_rgba(255, 92, 76, 255) : pack_rgba(255, 232, 112, 255);
            draw_text_center(fb, 213, 198, LOC_NAME[g->cur_loc], pack_rgba(176, 214, 244, 255), 1, 0);
            snprintf(buf, sizeof(buf), "%02uS", (unsigned)sec);
            draw_text_center(fb, 213, 209, buf, tcol, 2, pack_rgba(0, 0, 0, 255));
            draw_text_center(fb, 213, 227, "BLITZ VERSUS", pack_rgba(255, 186, 112, 255), 1, 0);
        } else {
            snprintf(buf, sizeof(buf), "R=%02u %s", (unsigned)g->round_num, LOC_NAME[g->cur_loc]);
            draw_text_center(fb, 213, 199, buf, pack_rgba(255, 238, 190, 255), 1, 0);
            for (i = 0; i < 10; i++) {
                int ix = 149 + i * 13;
                uint32_t c;
                if (g->hits_arr[i] == 1) c = pack_rgba(248, 168, 52, 255);
                else if (g->hits_arr[i] == 2) c = pack_rgba(182, 54, 54, 255);
                else c = pack_rgba(232, 236, 244, 255);
                fill_rect(fb, ix + 1, 212, 8, 5, c);
                fill_rect(fb, ix, 217, 10, 4, c);
                put_px(fb, ix + 3, 214, hud_bg);
                put_px(fb, ix + 6, 214, hud_bg);
                if (i < g->round_quota) {
                    fill_rect(fb, ix, 223, 10, 2, pack_rgba(236, 184, 72, 255));
                }
            }
            snprintf(buf, sizeof(buf), "HIT %u/%u TO CLEAR", (unsigned)g->round_hits, (unsigned)g->round_quota);
            draw_text_center(fb, 213, 228, buf, pack_rgba(190, 206, 226, 255), 1, 0);
        }

        draw_player_hud_box_2p(g, fb, 1, 295, 195);

        draw_button(fb, BTN_HUD_PAUSE, "II", 0, pack_rgba(32, 42, 54, 255), gold);
        draw_button(fb, BTN_HUD_MUTE, g->muted ? "OFF" : "SFX", 0, pack_rgba(32, 42, 54, 255), gold);
        return;
    }

    /* 1-Player HUD */
    const PlayerState *p1 = &g->p[0];

    /* Box 1: 6-Shell Magazine (tappable to reload!) */
    fill_rect(fb, 6, 196, 92, 40, pack_rgba(20, 26, 36, 255));
    draw_rect_outline(fb, 6, 196, 92, 40, gold);
    if (p1->reload_timer > 0) {
        int pct = ((RELOAD_FRAMES - p1->reload_timer) * 80) / RELOAD_FRAMES;
        draw_text_center(fb, 52, 202, "RELOAD...", pack_rgba(255, 224, 92, 255), 1, 0);
        fill_rect(fb, 12, 214, 80, 10, pack_rgba(38, 44, 56, 255));
        fill_rect(fb, 12, 214, pct, 10, pack_rgba(104, 224, 112, 255));
        draw_rect_outline(fb, 12, 214, 80, 10, pack_rgba(220, 232, 240, 255));
    } else {
        for (i = 0; i < MAG_SIZE; i++) {
            draw_shell_icon(fb, 13 + i * 13, 200, (i < p1->ammo), 2);
        }
        if (p1->ammo == 0 || p1->empty_flash > 0) {
            uint32_t col = ((g->frame & 8) == 0) ? pack_rgba(255, 92, 76, 255) : pack_rgba(255, 224, 92, 255);
            draw_text_center(fb, 52, 223, (g->input_mode == INPUT_WIIMOTE) ? "A: RELOAD!" : "ZL/ZR RLD!", col, 1, 0);
        } else {
            draw_text_center(fb, 52, 223, (g->input_mode == INPUT_WIIMOTE) ? "A: RELOAD" : "ZL/ZR RLD", pack_rgba(176, 190, 210, 255), 1, 0);
        }
    }

    /* Box 2: Mode-specific status (Bonus Stage / Boss Hearts / Blitz Timer / Tour Hit Bar) */
    fill_rect(fb, 104, 196, 196, 40, pack_rgba(20, 26, 36, 255));
    draw_rect_outline(fb, 104, 196, 196, 40, gold);

    if (g->state == ST_BONUS_PLAY || g->state == ST_BONUS_END) {
        uint8_t sec = (uint8_t)((g->bonus_timer + 59) / 60);
        int is_pub = bonus_stage_is_pub(g->bonus_stage_id);
        uint32_t tcol = (sec <= 5 && (g->frame & 8) == 0) ? pack_rgba(255, 92, 76, 255) : pack_rgba(255, 232, 112, 255);
        draw_text_center(fb, 202, 200,
                         bonus_stage_hud_title(g->bonus_stage_id),
                         pack_rgba(255, 226, 128, 255), 1, 0);
        snprintf(buf, sizeof(buf), "TIME %02uS", (unsigned)sec);
        draw_text(fb, 114, 214, buf, tcol, 2, pack_rgba(0, 0, 0, 255));
        snprintf(buf, sizeof(buf), is_pub ? "SAVED:%u" : "HITS:%u", (unsigned)g->bonus_saved);
        draw_text(fb, 228, 218, buf, pack_rgba(148, 236, 168, 255), 1, 0);
    } else if (g->state == ST_BOSS_INTRO || g->state == ST_BOSS_PLAY || g->state == ST_BOSS_VICTORY || g->cur_loc == LOC_SUMMIT) {
        draw_text_center(fb, 202, 200, "SUMMIT RIDGE - BOSS FINALE", pack_rgba(164, 218, 255, 255), 1, 0);
        draw_text(fb, 114, 216, "HEALTH:", pack_rgba(255, 232, 224, 255), 1, 0);
        for (i = 0; i < PLAYER_MAX_HP; i++) {
            draw_heart_icon(fb, 162 + i * 22, 211, i < g->player_hp);
        }
        draw_text(fb, 232, 216, "SHOOT ICE!", pack_rgba(180, 228, 255, 255), 1, 0);
    } else if (g->mode == MODE_BLITZ) {
        uint8_t sec = (uint8_t)((g->blitz_timer + 59) / 60);
        uint32_t tcol = (sec <= 10 && (g->frame & 8) == 0) ? pack_rgba(255, 92, 76, 255) : pack_rgba(255, 232, 112, 255);
        snprintf(buf, sizeof(buf), "BLITZ  -  %s", LOC_NAME[g->cur_loc]);
        draw_text_center(fb, 202, 200, buf, pack_rgba(176, 214, 244, 255), 1, 0);
        snprintf(buf, sizeof(buf), "TIME %02uS", (unsigned)sec);
        draw_text(fb, 114, 214, buf, tcol, 2, pack_rgba(0, 0, 0, 255));
        snprintf(buf, sizeof(buf), "HITS:%u", (unsigned)p1->hits);
        draw_text(fb, 232, 218, buf, pack_rgba(232, 240, 252, 255), 1, 0);
    } else {
        snprintf(buf, sizeof(buf), "R=%02u  %s", (unsigned)g->round_num, LOC_NAME[g->cur_loc]);
        draw_text(fb, 111, 201, buf, pack_rgba(255, 238, 190, 255), 1, 0);
        draw_text(fb, 111, 215, "HIT", pack_rgba(255, 255, 255, 255), 1, 0);
        for (i = 0; i < 10; i++) {
            int ix = 136 + i * 16;
            uint32_t c;
            if (g->hits_arr[i] == 1) c = pack_rgba(248, 168, 52, 255);
            else if (g->hits_arr[i] == 2) c = pack_rgba(182, 54, 54, 255);
            else c = pack_rgba(232, 236, 244, 255);
            fill_rect(fb, ix + 2, 213, 8, 5, c);
            fill_rect(fb, ix + 1, 218, 10, 5, c);
            put_px(fb, ix + 4, 215, hud_bg);
            put_px(fb, ix + 7, 215, hud_bg);
            if (i < g->round_quota) {
                fill_rect(fb, ix, 226, 12, 3, pack_rgba(236, 184, 72, 255));
            }
        }
    }

    /* Box 3: Score + Streak multiplier */
    fill_rect(fb, 306, 196, 115, 40, pack_rgba(20, 26, 36, 255));
    draw_rect_outline(fb, 306, 196, 115, 40, gold);
    snprintf(buf, sizeof(buf), "%07u", (unsigned)p1->score);
    draw_text_center(fb, 363, 204, buf, pack_rgba(255, 255, 255, 255), 1, 0);
    if (p1->streak >= 3) {
        snprintf(buf, sizeof(buf), "STREAK X%u!", (unsigned)game_streak_mult(p1->streak));
        draw_text_center(fb, 363, 219, buf, pack_rgba(255, 224, 76, 255), 1, 0);
    } else {
        draw_text_center(fb, 363, 219, "SCORE", pack_rgba(176, 190, 210, 255), 1, 0);
    }

    /* Corner touch buttons: PAUSE & MUTE */
    draw_button(fb, BTN_HUD_PAUSE, "II", 0, pack_rgba(32, 42, 54, 255), gold);
    draw_button(fb, BTN_HUD_MUTE, g->muted ? "OFF" : "SFX", 0, pack_rgba(32, 42, 54, 255), gold);
}

/* ============================================================================
 * Main Render Entry Points
 * ============================================================================ */

void gfx_render_game(const Game *g, uint32_t *fb) {
    int i;
    char buf[48];

    if (!gfx_ready) gfx_init();

    if (g->state == ST_STORY) {
        draw_story_card(g, fb);
        goto after_hud;
    }

    if (g->state == ST_CUTSCENE) {
        draw_getaway_cutscene(g, fb);
        goto after_hud;
    }

    if (g->state == ST_TITLE || g->state == ST_LOC_SELECT) {
        memcpy(fb, title_bg, sizeof(title_bg));
        draw_squatch_sprite(fb, g->title_sq_x, 102, ENT_BROWN,
                            (g->title_sq_pause > 0) ? SQ_LOOK : SQ_ROAM,
                            (uint8_t)g->frame, g->title_sq_dir, 0);

        /* Title plate */
        fill_rect(fb, 42, 8, 343, 36, pack_rgba(18, 22, 32, 255));
        draw_rect_outline(fb, 42, 8, 343, 36, pack_rgba(238, 192, 86, 255));
        draw_rect_outline(fb, 44, 10, 339, 32, pack_rgba(92, 68, 32, 255));
        draw_text_center(fb, FB_W / 2, 14, "MT. HOOD 'SQUATCH HUNTER", pack_rgba(255, 228, 128, 255), 2, pack_rgba(0, 0, 0, 255));
        draw_text_center(fb, FB_W / 2, 33, "WII U V6 - WELCHES TO SUMMIT", pack_rgba(226, 232, 244, 255), 1, 0);

        if (g->state == ST_TITLE) {
            uint32_t wood   = pack_rgba(116, 68, 38, 255);
            uint32_t blitz  = pack_rgba(138, 48, 38, 255);
            uint32_t pine   = pack_rgba(32, 84, 52, 255);
            uint32_t active = pack_rgba(40, 124, 72, 255);
            uint32_t dim    = pack_rgba(36, 44, 58, 255);
            uint32_t trim   = pack_rgba(238, 192, 86, 255);
            uint32_t cyan   = pack_rgba(72, 212, 255, 255);

            /* Row 1: 1 PLAYER / 2 PLAYERS selector */
            draw_button(fb, BTN_TITLE_P1, "1 PLAYER",
                        g->hover_btn == 10,
                        g->num_players == 1 ? active : dim,
                        g->num_players == 1 ? pack_rgba(255, 236, 128, 255) : pack_rgba(104, 118, 140, 255));
            draw_button(fb, BTN_TITLE_P2, "2 PLAYERS",
                        g->hover_btn == 11,
                        g->num_players == 2 ? pack_rgba(34, 96, 134, 255) : dim,
                        g->num_players == 2 ? cyan : pack_rgba(104, 118, 140, 255));

            if (g->num_players == 1) {
                draw_button(fb, BTN_TITLE_1SQ,   "1 'SQUATCH TOUR", g->hover_btn == 0, wood, trim);
                draw_button(fb, BTN_TITLE_2SQ,   "2 'SQUATCH TOUR", g->hover_btn == 1, wood, trim);
                draw_button(fb, BTN_TITLE_BLITZ, "60S BLITZ",       g->hover_btn == 2, blitz, trim);
                draw_button(fb, BTN_TITLE_LOC,   "LOCATIONS",       g->hover_btn == 3, pine, trim);
                draw_button(fb, BTN_TITLE_MUTE,  g->muted ? "SFX: OFF" : "SFX: ON", g->hover_btn == 4, dim, trim);
                snprintf(buf, sizeof(buf), "1SQ:%06u  2SQ:%06u  BLITZ:%06u",
                         (unsigned)g->save.hi_1sq, (unsigned)g->save.hi_2sq, (unsigned)g->save.hi_blitz);
                draw_text_center(fb, FB_W / 2, 223, buf, pack_rgba(236, 220, 176, 255), 1, pack_rgba(0, 0, 0, 255));
            } else {
                draw_button(fb, BTN_TITLE_1SQ,    "2P TOUR CO-OP",      g->hover_btn == 0, wood, trim);
                draw_button(fb, BTN_TITLE_2SQ,    "2P 60S BLITZ VS",    g->hover_btn == 1, blitz, cyan);
                draw_button(fb, BTN_TITLE_LOC_2P, "2P LOCATIONS / BOSS", g->hover_btn == 3, pine, trim);
                draw_button(fb, BTN_TITLE_MUTE,   g->muted ? "SFX: OFF" : "SFX: ON", g->hover_btn == 4, dim, trim);
                if (g->p2_setup == P2_SETUP_DUAL_WIIMOTE) {
                    draw_text_center(fb, FB_W / 2, 223, "2 WIIMOTES READY (TV + DASHBOARD)",
                                     pack_rgba(128, 232, 255, 255), 1, pack_rgba(0, 0, 0, 255));
                } else if (g->wii_connected[0] || g->wii_connected[1]) {
                    draw_text_center(fb, FB_W / 2, 223, "GAMEPAD (P1) + WIIMOTE (P2) READY",
                                     pack_rgba(255, 228, 136, 255), 1, pack_rgba(0, 0, 0, 255));
                } else {
                    draw_text_center(fb, FB_W / 2, 223, "PAIR 1 OR 2 WII REMOTES FOR P2",
                                     pack_rgba(255, 168, 92, 255), 1, pack_rgba(0, 0, 0, 255));
                }
            }
        } else {
            /* Location Select: 5 Tour postcard tiles + 3 Bonus Stage cards + Summit Ridge Boss */
            for (i = 0; i < NUM_TOUR_LOCATIONS; i++) {
                Rect r = BTN_LOC_CARD[i];
                int sx, sy;
                uint32_t border = (g->hover_btn == i) ? pack_rgba(255, 242, 132, 255) : pack_rgba(238, 192, 86, 255);
                fill_rect(fb, r.x + 2, r.y + 2, r.w, r.h, pack_rgba(0, 0, 0, 255));
                for (sy = 0; sy < r.h - 19; sy++) {
                    int src_y = (sy * HUD_Y) / (r.h - 19);
                    for (sx = 0; sx < r.w; sx++) {
                        int src_x = (sx * FB_W) / r.w;
                        put_px(fb, r.x + sx, r.y + sy, bg_cache[i][src_y * FB_W + src_x]);
                    }
                }
                fill_rect(fb, r.x, r.y + r.h - 19, r.w, 19, pack_rgba(20, 26, 36, 255));
                draw_rect_outline(fb, r.x, r.y, r.w, r.h, border);
                draw_text_center(fb, r.x + r.w / 2, r.y + r.h - 17, LOC_NAME[i], pack_rgba(255, 232, 146, 255), 1, 0);
                draw_text_center(fb, r.x + r.w / 2, r.y + r.h - 9, LOC_SUB[i], pack_rgba(196, 210, 228, 255), 1, 0);
            }

            /* Bonus Stage 1: Pub 26 (Welches) */
            {
                Rect r = BTN_LOC_PUB26;
                int unlocked = (g->save.flags & SAVE_FLAG_PUB26_UNLOCKED) ? 1 : 0;
                uint32_t border = (g->hover_btn == 8) ? pack_rgba(255, 242, 132, 255)
                                                      : (unlocked ? pack_rgba(255, 196, 86, 255) : pack_rgba(110, 120, 138, 255));
                fill_rect(fb, r.x + 2, r.y + 2, r.w, r.h, pack_rgba(0, 0, 0, 255));
                if (unlocked) {
                    int tw = 28;
                    for (int sy = 0; sy < r.h; sy++) {
                        int src_y = (sy * HUD_Y) / r.h;
                        for (int sx = 0; sx < tw; sx++) {
                            int src_x = (sx * FB_W) / tw;
                            put_px(fb, r.x + sx, r.y + sy, bg_cache[LOC_PUB26][src_y * FB_W + src_x]);
                        }
                    }
                    fill_rect(fb, r.x + tw, r.y, r.w - tw, r.h, pack_rgba(44, 58, 34, 255));
                    draw_text_center(fb, r.x + tw + (r.w - tw) / 2, r.y + 8,  "PUB 26 WELCHES", pack_rgba(255, 228, 128, 255), 1, 0);
                    draw_text_center(fb, r.x + tw + (r.w - tw) / 2, r.y + 19, "BEER HEIST",     pack_rgba(182, 240, 168, 255), 1, 0);
                } else {
                    fill_rect(fb, r.x, r.y, r.w, r.h, pack_rgba(24, 28, 38, 255));
                    draw_text_center(fb, r.x + r.w / 2, r.y + 8,  "PUB 26 - LOCKED",    pack_rgba(160, 170, 188, 255), 1, 0);
                    draw_text_center(fb, r.x + r.w / 2, r.y + 19, "CLEAR R1 TO UNLOCK", pack_rgba(232, 184, 96, 255), 1, 0);
                }
                draw_rect_outline(fb, r.x, r.y, r.w, r.h, border);
            }

            /* Bonus Stage 2: Charlie's Bar (Govt. Camp) */
            {
                Rect r = BTN_LOC_CHARLIE;
                int unlocked = (g->save.flags & SAVE_FLAG_CHARLIE_UNLOCKED) ? 1 : 0;
                uint32_t border = (g->hover_btn == 6) ? pack_rgba(255, 242, 132, 255)
                                                      : (unlocked ? pack_rgba(255, 178, 72, 255) : pack_rgba(110, 120, 138, 255));
                fill_rect(fb, r.x + 2, r.y + 2, r.w, r.h, pack_rgba(0, 0, 0, 255));
                if (unlocked) {
                    int tw = 28;
                    for (int sy = 0; sy < r.h; sy++) {
                        int src_y = (sy * HUD_Y) / r.h;
                        for (int sx = 0; sx < tw; sx++) {
                            int src_x = (sx * FB_W) / tw;
                            put_px(fb, r.x + sx, r.y + sy, bg_cache[LOC_CHARLIES][src_y * FB_W + src_x]);
                        }
                    }
                    fill_rect(fb, r.x + tw, r.y, r.w - tw, r.h, pack_rgba(58, 30, 18, 255));
                    draw_text_center(fb, r.x + tw + (r.w - tw) / 2, r.y + 8,  "CHARLIE'S BAR", pack_rgba(255, 226, 118, 255), 1, 0);
                    draw_text_center(fb, r.x + tw + (r.w - tw) / 2, r.y + 19, "BEER HEIST",    pack_rgba(255, 184, 122, 255), 1, 0);
                } else {
                    fill_rect(fb, r.x, r.y, r.w, r.h, pack_rgba(24, 28, 38, 255));
                    draw_text_center(fb, r.x + r.w / 2, r.y + 8,  "CHARLIE'S LOCKED",   pack_rgba(160, 170, 188, 255), 1, 0);
                    draw_text_center(fb, r.x + r.w / 2, r.y + 19, "CLEAR R3 TO UNLOCK", pack_rgba(232, 184, 96, 255), 1, 0);
                }
                draw_rect_outline(fb, r.x, r.y, r.w, r.h, border);
            }

            /* Bonus Stage 3: Huckleberry Clay Shoot */
            {
                Rect r = BTN_LOC_BERRY;
                int unlocked = (g->save.flags & SAVE_FLAG_BERRY_UNLOCKED) ? 1 : 0;
                uint32_t border = (g->hover_btn == 7) ? pack_rgba(255, 242, 132, 255)
                                                      : (unlocked ? pack_rgba(186, 128, 255, 255) : pack_rgba(110, 120, 138, 255));
                fill_rect(fb, r.x + 2, r.y + 2, r.w, r.h, pack_rgba(0, 0, 0, 255));
                if (unlocked) {
                    fill_rect(fb, r.x, r.y, r.w, r.h, pack_rgba(46, 26, 68, 255));
                    draw_text_center(fb, r.x + r.w / 2, r.y + 8,  "HUCKLEBERRY", pack_rgba(224, 182, 255, 255), 1, 0);
                    draw_text_center(fb, r.x + r.w / 2, r.y + 19, "CLAY SHOOT",  pack_rgba(255, 224, 118, 255), 1, 0);
                } else {
                    fill_rect(fb, r.x, r.y, r.w, r.h, pack_rgba(24, 28, 38, 255));
                    draw_text_center(fb, r.x + r.w / 2, r.y + 8,  "BERRY - LOCKED",     pack_rgba(160, 170, 188, 255), 1, 0);
                    draw_text_center(fb, r.x + r.w / 2, r.y + 19, "CLEAR R4 TO UNLOCK", pack_rgba(232, 184, 96, 255), 1, 0);
                }
                draw_rect_outline(fb, r.x, r.y, r.w, r.h, border);
            }

            /* Summit Ridge Boss Finale (unlocked via SD save after beating 5-stage Tour) */
            {
                Rect r = BTN_LOC_SUMMIT;
                int unlocked = (g->save.flags & SAVE_FLAG_BOSS_UNLOCKED) ? 1 : 0;
                uint32_t border = (g->hover_btn == 9) ? pack_rgba(255, 242, 132, 255)
                                                      : (unlocked ? pack_rgba(148, 220, 255, 255) : pack_rgba(110, 120, 138, 255));
                fill_rect(fb, r.x + 2, r.y + 2, r.w, r.h, pack_rgba(0, 0, 0, 255));
                if (unlocked) {
                    int sx, sy;
                    for (sy = 0; sy < r.h; sy++) {
                        int src_y = (sy * HUD_Y) / r.h;
                        for (sx = 0; sx < 76; sx++) {
                            int src_x = (sx * FB_W) / 76;
                            put_px(fb, r.x + sx, r.y + sy, bg_cache[LOC_SUMMIT][src_y * FB_W + src_x]);
                        }
                    }
                    fill_rect(fb, r.x + 76, r.y, r.w - 76, r.h, pack_rgba(20, 32, 52, 255));
                    draw_text_center(fb, r.x + 173, r.y + 5,  g->num_players == 2 ? "2P SUMMIT RIDGE BOSS (24 HP)" : "SUMMIT RIDGE - ALPHA BOSS",
                                     pack_rgba(164, 228, 255, 255), 1, 0);
                    draw_text_center(fb, r.x + 173, r.y + 17, "UNLOCKED! TAP TO CHALLENGE", pack_rgba(255, 228, 128, 255), 1, 0);
                } else {
                    fill_rect(fb, r.x, r.y, r.w, r.h, pack_rgba(24, 28, 38, 255));
                    draw_text_center(fb, r.x + r.w / 2, r.y + 5,  "SUMMIT RIDGE BOSS - LOCKED", pack_rgba(160, 170, 188, 255), 1, 0);
                    draw_text_center(fb, r.x + r.w / 2, r.y + 17, "BEAT 5-STAGE TOUR TO UNLOCK", pack_rgba(232, 184, 96, 255), 1, 0);
                }
                draw_rect_outline(fb, r.x, r.y, r.w, r.h, border);
            }

            draw_button(fb, BTN_LOC_BACK, "BACK", g->hover_btn == 5, pack_rgba(74, 48, 36, 255), pack_rgba(238, 192, 86, 255));
        }
    } else {
        /* Gameplay scene */
        memcpy(fb, bg_cache[g->cur_loc], sizeof(bg_cache[0]));
        if (g->sky_warn) {
            fill_rect_blend(fb, 0, 0, FB_W, 118, 255, 118, 128, 70);
        }

        draw_ambient_fx(g, fb);

        /* Draw active Sasquatches, Decoys, or Summit Ridge Boss BEHIND foreground cover! */
        if (g->state == ST_WAVE_PLAY) {
            for (i = 0; i < MAX_ENTITIES; i++) {
                const Entity *e = &g->ents[i];
                if (!e->active || e->state == SQ_OFF || e->state == SQ_GONE) continue;
                if (game_is_entity_decoy(e->kind)) {
                    draw_decoy_sprite(fb, e->x, e->y, e->kind, e->anim, e->dir);
                } else {
                    draw_squatch_sprite(fb, e->x, e->y, e->kind, e->state, e->anim, e->dir,
                                        (e->state == SQ_HIT && (e->hit_anim & 2)));
                }
            }
            for (i = 0; i < MAX_BONUSES; i++) {
                if (g->bonuses[i].active && g->bonuses[i].kind == BONUS_PINECONE) {
                    draw_bonus_target(fb, &g->bonuses[i], g->frame);
                }
            }
        } else if (g->state == ST_BONUS_PLAY) {
            for (i = 0; i < MAX_HEIST; i++) {
                const HeistTarget *h = &g->heist[i];
                if (!h->active || h->kind == HT_PRETZEL || h->kind == HT_PIZZA) continue;
                draw_heist_target(fb, h, g->frame, g->bonus_stage_id);
            }
        } else if (g->state == ST_BOSS_INTRO || g->state == ST_BOSS_PLAY) {
            draw_boss_sprite(fb, &g->boss);
        } else if (g->state == ST_WAVE_END) {
            if (g->wave_result == 1) {
                draw_ranger_popup(fb, 200, g->popup_y);
            } else {
                draw_squatch_sprite(fb, 200, g->popup_y, ENT_BROWN, 99, (uint8_t)g->frame, 0, 0);
            }
        } else if (g->state == ST_GAMEOVER) {
            if (g->mode == MODE_BLITZ) {
                draw_ranger_popup(fb, 200, g->popup_y);
            } else {
                draw_squatch_sprite(fb, 200, g->popup_y, ENT_BROWN, 99, (uint8_t)g->frame, 0, 0);
            }
        }

        /* Composite true peek-a-boo foreground cover OVER sprites! */
        {
            const uint32_t *fg = fg_layer[g->cur_loc];
            int k = fg_min_y[g->cur_loc] * FB_W;
            const int end = FB_W * HUD_Y;
            for (; k < end; k++) {
                uint32_t px = fg[k];
                if (px & 0xFFu) fb[k] = px;
            }
        }

        /* Flying tavern pretzels, pizza slices & airborne Bonus Targets fly IN FRONT of cover! */
        if (g->state == ST_BONUS_PLAY) {
            for (i = 0; i < MAX_HEIST; i++) {
                if (g->heist[i].active && (g->heist[i].kind == HT_PRETZEL || g->heist[i].kind == HT_PIZZA)) {
                    draw_heist_target(fb, &g->heist[i], g->frame, g->bonus_stage_id);
                }
            }
        }
        if (g->state == ST_WAVE_PLAY || g->state == ST_BOSS_PLAY || g->state == ST_BONUS_PLAY) {
            for (i = 0; i < MAX_BONUSES; i++) {
                if (g->bonuses[i].active && g->bonuses[i].kind != BONUS_PINECONE) {
                    draw_bonus_target(fb, &g->bonuses[i], g->frame);
                }
            }
        }

        /* Incoming Boss snowballs fly IN FRONT of foreground cover! */
        if (g->state == ST_BOSS_PLAY) {
            for (i = 0; i < MAX_SNOWBALLS; i++) {
                if (g->snowballs[i].active) draw_snowball(fb, &g->snowballs[i]);
            }
        }

        /* Top-center Boss HP bar */
        if (g->state == ST_BOSS_INTRO || g->state == ST_BOSS_PLAY) {
            draw_boss_hp_bar(g, fb);
        }

        /* Round Intro / Bonus End / Boss Intro / Victory / Clear / Game Over Banner Box */
        if (g->state == ST_ROUND_INIT || g->state == ST_ROUND_END || g->state == ST_BONUS_END ||
            g->state == ST_BOSS_INTRO || g->state == ST_BOSS_VICTORY || g->state == ST_GAMEOVER) {
            fill_rect(fb, 94, 42, 239, 68, pack_rgba(16, 20, 30, 255));
            draw_rect_outline(fb, 94, 42, 239, 68, pack_rgba(238, 192, 86, 255));
            const char *pair_line = (g->p2_setup == P2_SETUP_DUAL_WIIMOTE)
                                    ? "P1:WIIMOTE1  P2:WIIMOTE2"
                                    : "P1:GAMEPAD   P2:WIIMOTE";

            if (g->state == ST_ROUND_INIT) {
                if (g->mode == MODE_BLITZ) {
                    draw_text_center(fb, FB_W / 2, 50,
                                     g->num_players == 2 ? "2P BLITZ VS!" : "60-SEC BLITZ!",
                                     pack_rgba(255, 226, 128, 255), 2, pack_rgba(0, 0, 0, 255));
                    draw_text_center(fb, FB_W / 2, 72,
                                     g->num_players == 2 ? "HIGHEST SCORE WINS!" : "NONSTOP HIGH-SCORE RUSH!",
                                     pack_rgba(255, 255, 255, 255), 1, 0);
                    draw_text_center(fb, FB_W / 2, 88,
                                     g->num_players == 2 ? pair_line : "CHAIN STREAKS - DODGE DECOYS",
                                     pack_rgba(176, 204, 232, 255), 1, 0);
                } else {
                    snprintf(buf, sizeof(buf), "ROUND %02u%s", (unsigned)g->round_num,
                             g->num_players == 2 ? " (2P CO-OP)" : "");
                    draw_text_center(fb, FB_W / 2, 50, buf, pack_rgba(255, 226, 128, 255), 2, pack_rgba(0, 0, 0, 255));
                    draw_text_center(fb, FB_W / 2, 72, LOC_NAME[g->cur_loc], pack_rgba(255, 255, 255, 255), 1, 0);
                    if (g->num_players == 2) {
                        draw_text_center(fb, FB_W / 2, 88, pair_line, pack_rgba(128, 232, 255, 255), 1, 0);
                    } else {
                        snprintf(buf, sizeof(buf), "%s  -  HIT %u OF 10", LOC_SUB[g->cur_loc], (unsigned)g->round_quota);
                        draw_text_center(fb, FB_W / 2, 88, buf, pack_rgba(176, 204, 232, 255), 1, 0);
                    }
                }
            } else if (g->state == ST_BONUS_END) {
                int is_pub = bonus_stage_is_pub(g->bonus_stage_id);
                int perfect = is_pub
                              ? (g->bonus_missed == 0 && g->bonus_saved > 0)
                              : (g->bonus_saved >= 12);
                draw_text_center(fb, FB_W / 2, 48,
                                 perfect ? "PERFECT BONUS!" : "BONUS COMPLETE!",
                                 pack_rgba(255, 228, 86, 255), 2, pack_rgba(0, 0, 0, 255));
                if (is_pub) {
                    snprintf(buf, sizeof(buf), "SAVED:%u  STOLEN:%u",
                             (unsigned)g->bonus_saved, (unsigned)g->bonus_missed);
                } else {
                    snprintf(buf, sizeof(buf), "CLAYS HIT:%u  MISS:%u",
                             (unsigned)g->bonus_saved, (unsigned)g->bonus_missed);
                }
                draw_text_center(fb, FB_W / 2, 72, buf, pack_rgba(255, 255, 255, 255), 1, 0);
                if (g->bonus_just_unlocked) {
                    const char *ul = (g->bonus_stage_id == BONUS_STAGE_PUB26) ? "PUB 26 UNLOCKED!"
                                   : (g->bonus_stage_id == BONUS_STAGE_CHARLIE ? "CHARLIE'S BAR UNLOCKED!" : "HUCKLEBERRY UNLOCKED!");
                    draw_text_center(fb, FB_W / 2, 88, ul, pack_rgba(148, 236, 168, 255), 1, 0);
                } else if (perfect) {
                    draw_text_center(fb, FB_W / 2, 88,
                                     g->num_players == 2 ? "BONUS +2500 EACH!" : "BONUS +5000 PTS!",
                                     pack_rgba(148, 236, 168, 255), 1, 0);
                } else {
                    draw_text_center(fb, FB_W / 2, 88, "TAP / B TO CONTINUE", pack_rgba(176, 204, 232, 255), 1, 0);
                }
            } else if (g->state == ST_BOSS_INTRO) {
                draw_text_center(fb, FB_W / 2, 50, g->num_players == 2 ? "2P BOSS!" : "BOSS FINALE!",
                                 pack_rgba(255, 118, 96, 255), 2, pack_rgba(0, 0, 0, 255));
                draw_text_center(fb, FB_W / 2, 72, "SUMMIT RIDGE ALPHA 'SQUATCH", pack_rgba(255, 255, 255, 255), 1, 0);
                snprintf(buf, sizeof(buf), "%u HITS - SHOOT SNOWBALLS!", (unsigned)g->boss.max_hp);
                draw_text_center(fb, FB_W / 2, 88, buf, pack_rgba(164, 224, 255, 255), 1, 0);
            } else if (g->state == ST_BOSS_VICTORY) {
                draw_text_center(fb, FB_W / 2, 50, "BOSS DEFEATED!", pack_rgba(255, 228, 86, 255), 2, pack_rgba(0, 0, 0, 255));
                if (g->boss_just_unlocked) {
                    draw_text_center(fb, FB_W / 2, 74, "SUMMIT RIDGE UNLOCKED!", pack_rgba(148, 236, 168, 255), 1, 0);
                } else {
                    draw_text_center(fb, FB_W / 2, 74, "MT. HOOD SUMMIT CONQUERED!", pack_rgba(164, 224, 255, 255), 1, 0);
                }
                if (g->num_players == 2) {
                    const char *mvp = (g->p[0].score > g->p[1].score) ? "P1"
                                    : (g->p[1].score > g->p[0].score ? "P2" : "TIE");
                    snprintf(buf, sizeof(buf), "P1:%u P2:%u MVP:%s",
                             (unsigned)g->p[0].score, (unsigned)g->p[1].score, mvp);
                } else {
                    snprintf(buf, sizeof(buf), "SCORE: %u", (unsigned)g->p[0].score);
                }
                draw_text_center(fb, FB_W / 2, 90, buf, pack_rgba(255, 255, 255, 255), 1, 0);
            } else if (g->state == ST_ROUND_END) {
                if (g->round_hits == 10) {
                    draw_text_center(fb, FB_W / 2, 52, "PERFECT HUNT!", pack_rgba(255, 228, 86, 255), 2, pack_rgba(0, 0, 0, 255));
                    draw_text_center(fb, FB_W / 2, 78,
                                     g->num_players == 2 ? "BONUS +5000 EACH!" : "BONUS +10000 PTS!",
                                     pack_rgba(255, 255, 255, 255), 1, 0);
                } else if (g->round_hits >= g->round_quota) {
                    const char *nxt = "NEXT MT. HOOD LOCATION";
                    if (g->cur_loc == LOC_RESORT) nxt = "NEXT: PUB 26 WELCHES BONUS!";
                    else if (g->cur_loc == LOC_TIMBERLINE) nxt = "NEXT: CHARLIE'S BAR BONUS!";
                    else if (g->cur_loc == LOC_RAMONA) nxt = "NEXT: HUCKLEBERRY RANGE!";
                    else if (g->cur_loc == LOC_LOSTLAKE) nxt = "APPROACHING SUMMIT BOSS!";
                    draw_text_center(fb, FB_W / 2, 52, "ROUND CLEAR!", pack_rgba(132, 236, 138, 255), 2, pack_rgba(0, 0, 0, 255));
                    draw_text_center(fb, FB_W / 2, 78, nxt, pack_rgba(255, 255, 255, 255), 1, 0);
                } else {
                    draw_text_center(fb, FB_W / 2, 52, "GAME OVER", pack_rgba(255, 108, 96, 255), 2, pack_rgba(0, 0, 0, 255));
                    draw_text_center(fb, FB_W / 2, 78, "'SQUATCH ESCAPED!", pack_rgba(255, 232, 224, 255), 1, 0);
                }
            } else {
                if (g->num_players == 2) {
                    const char *hdr = (g->p[0].score > g->p[1].score) ? "P1 WINS!"
                                    : (g->p[1].score > g->p[0].score ? "P2 WINS!" : "TIE GAME!");
                    uint32_t hcol = (g->p[0].score > g->p[1].score) ? pack_rgba(255, 228, 86, 255)
                                  : (g->p[1].score > g->p[0].score ? pack_rgba(88, 224, 255, 255)
                                                                   : pack_rgba(255, 255, 255, 255));
                    if (g->mode == MODE_BLITZ) {
                        draw_text_center(fb, FB_W / 2, 50, hdr, hcol, 2, pack_rgba(0, 0, 0, 255));
                        snprintf(buf, sizeof(buf), "P1:%u(%u)  P2:%u(%u)",
                                 (unsigned)g->p[0].score, (unsigned)g->p[0].hits,
                                 (unsigned)g->p[1].score, (unsigned)g->p[1].hits);
                        draw_text_center(fb, FB_W / 2, 74, buf, pack_rgba(255, 255, 255, 255), 1, 0);
                    } else {
                        draw_text_center(fb, FB_W / 2, 50, "GAME OVER", pack_rgba(255, 108, 96, 255), 2, pack_rgba(0, 0, 0, 255));
                        snprintf(buf, sizeof(buf), "P1:%u  P2:%u", (unsigned)g->p[0].score, (unsigned)g->p[1].score);
                        draw_text_center(fb, FB_W / 2, 74, buf, pack_rgba(255, 255, 255, 255), 1, 0);
                        snprintf(buf, sizeof(buf), "TOP HUNTER: %s",
                                 g->p[0].score > g->p[1].score ? "P1" : (g->p[1].score > g->p[0].score ? "P2" : "TIE"));
                        draw_text_center(fb, FB_W / 2, 90, buf, hcol, 1, 0);
                        draw_hud(g, fb);
                        goto after_hud;
                    }
                    draw_text_center(fb, FB_W / 2, 90, "TAP OR PRESS + FOR TITLE", pack_rgba(198, 212, 232, 255), 1, 0);
                } else if (g->mode == MODE_BLITZ) {
                    draw_text_center(fb, FB_W / 2, 50, "TIME'S UP!", pack_rgba(255, 228, 86, 255), 2, pack_rgba(0, 0, 0, 255));
                    snprintf(buf, sizeof(buf), "BLITZ SCORE: %u  (%u HITS)", (unsigned)g->p[0].score, (unsigned)g->p[0].hits);
                    draw_text_center(fb, FB_W / 2, 74, buf, pack_rgba(255, 255, 255, 255), 1, 0);
                    draw_text_center(fb, FB_W / 2, 90, "TAP OR PRESS + FOR TITLE", pack_rgba(198, 212, 232, 255), 1, 0);
                } else {
                    draw_text_center(fb, FB_W / 2, 52, "GAME OVER", pack_rgba(255, 108, 96, 255), 2, pack_rgba(0, 0, 0, 255));
                    snprintf(buf, sizeof(buf), "FINAL SCORE: %u", (unsigned)g->p[0].score);
                    draw_text_center(fb, FB_W / 2, 76, buf, pack_rgba(255, 255, 255, 255), 1, 0);
                    draw_text_center(fb, FB_W / 2, 92, "TAP OR PRESS + FOR TITLE", pack_rgba(198, 212, 232, 255), 1, 0);
                }
            }
        }

        draw_hud(g, fb);

after_hud:
        /* Subtle brief shot flash */
        if (g->muzzle_flash > 0) {
            fill_rect_blend(fb, 0, 0, FB_W, HUD_Y, 255, 248, 224, (uint8_t)(g->muzzle_flash * 26));
        }

        /* Red damage flash when hit by a Boss snowball! */
        if (g->hurt_flash > 0) {
            uint8_t a = (uint8_t)(g->hurt_flash * 6);
            if (a > 120) a = 120;
            fill_rect_blend(fb, 0, 0, FB_W, HUD_Y, 255, 42, 42, a);
        }

        /* Pause Overlay */
        if (g->paused) {
            fill_rect_blend(fb, 0, 0, FB_W, FB_H, 0, 0, 0, 145);
            fill_rect(fb, 114, 52, 199, 148, pack_rgba(18, 24, 34, 255));
            draw_rect_outline(fb, 114, 52, 199, 148, pack_rgba(238, 192, 86, 255));
            draw_text_center(fb, FB_W / 2, 66, "PAUSED", pack_rgba(255, 226, 128, 255), 2, pack_rgba(0, 0, 0, 255));
            draw_button(fb, BTN_PAUSE_RESUME, "RESUME", g->hover_btn == 0, pack_rgba(32, 88, 52, 255), pack_rgba(238, 192, 86, 255));
            draw_button(fb, BTN_PAUSE_MUTE, g->muted ? "SOUND: OFF" : "SOUND: ON", g->hover_btn == 1,
                        pack_rgba(44, 54, 68, 255), pack_rgba(238, 192, 86, 255));
            draw_button(fb, BTN_PAUSE_TITLE, "TITLE SCREEN", g->hover_btn == 2, pack_rgba(116, 48, 38, 255), pack_rgba(238, 192, 86, 255));
        }
    }

    /* Particles, ripples & floating score popups (on top of cover!) */
    for (i = 0; i < MAX_PARTICLES; i++) {
        const Particle *p = &g->parts[i];
        if (!p->active) continue;
        fill_rect(fb, p->x, p->y, p->size, p->size, p->color);
    }
    for (i = 0; i < MAX_RIPPLES; i++) {
        const TapRipple *r = &g->ripples[i];
        if (!r->active) continue;
        uint32_t rc = (r->owner == 1) ? pack_rgba(88, 224, 255, 255)
                                      : (r->hit ? pack_rgba(255, 232, 92, 255) : pack_rgba(232, 240, 255, 255));
        draw_circle_outline(fb, r->x, r->y, 3 + r->age, rc);
    }
    for (i = 0; i < MAX_POPUPS; i++) {
        const ScorePopup *sp = &g->popups[i];
        if (!sp->active) continue;
        draw_text(fb, sp->x, sp->y, sp->text, sp->color, 1, pack_rgba(0, 0, 0, 255));
    }

    /* Wii Remote IR aiming crosshairs (P1 red/amber, P2 electric cyan) */
    if (g->p[0].aim_visible) {
        draw_crosshair(fb, g->p[0].aim_x, g->p[0].aim_y, 0);
    }
    if (g->num_players == 2 && g->p[1].aim_visible) {
        draw_crosshair(fb, g->p[1].aim_x, g->p[1].aim_y, 1);
    }

    /* Optional live FPS indicator (hidden when g->fps == 0) */
    if (g->fps > 0) {
        snprintf(buf, sizeof(buf), "%2uFPS", (unsigned)g->fps);
        draw_text(fb, 4, 4, buf, pack_rgba(200, 232, 180, 255), 1, pack_rgba(0, 0, 0, 255));
    }
}

void gfx_render_tv_standby(uint32_t *fb) {
    if (!gfx_ready) gfx_init();
    memcpy(fb, tv_standby_bg, sizeof(tv_standby_bg));
}

void gfx_render_drc_status(const Game *g, uint32_t *fb) {
    int i;
    char buf[48];
    if (!gfx_ready) gfx_init();

    draw_sky_grad(fb, 0, FB_H, pack_rgba(10, 14, 24, 255), pack_rgba(18, 24, 38, 255));
    draw_rect_outline(fb, 8, 8, FB_W - 16, FB_H - 16, pack_rgba(72, 86, 110, 255));

    if (g->num_players == 2) {
        draw_text_center(fb, FB_W / 2, 16, "2P COUCH MODE - PLAYING ON TV", pack_rgba(242, 198, 96, 255), 1, 0);
        if (g->state == ST_BONUS_PLAY || g->state == ST_BONUS_END) {
            uint8_t sec = (uint8_t)((g->bonus_timer + 59) / 60);
            snprintf(buf, sizeof(buf), "%s  -  %02uS",
                     bonus_stage_short_name(g->bonus_stage_id),
                     (unsigned)sec);
        } else if (g->mode == MODE_BLITZ) {
            uint8_t sec = (uint8_t)((g->blitz_timer + 59) / 60);
            snprintf(buf, sizeof(buf), "60S BLITZ VS  -  TIME %02uS  -  %s", (unsigned)sec, LOC_NAME[g->cur_loc]);
        } else if (g->cur_loc == LOC_SUMMIT) {
            snprintf(buf, sizeof(buf), "2P BOSS FINALE  -  HP %u/%u",
                     (unsigned)g->boss.hp, (unsigned)(g->boss.max_hp ? g->boss.max_hp : BOSS_MAX_HP_2P));
        } else {
            snprintf(buf, sizeof(buf), "2P CO-OP R=%02u  -  %s", (unsigned)(g->round_num ? g->round_num : 1), LOC_NAME[g->cur_loc]);
        }
        draw_text_center(fb, FB_W / 2, 30, buf, pack_rgba(218, 228, 242, 255), 1, 0);

        /* Side-by-side P1 (gold) & P2 (cyan) magazines and scores */
        for (int pid = 0; pid < 2; pid++) {
            const PlayerState *pl = &g->p[pid];
            int bx = (pid == 0) ? 16 : 221;
            int by = 46, bw = 190, bh = 110;
            uint32_t border = (pid == 1) ? pack_rgba(72, 212, 255, 255) : pack_rgba(236, 184, 72, 255);
            uint32_t lcol = (pid == 1) ? pack_rgba(128, 232, 255, 255) : pack_rgba(255, 232, 136, 255);

            fill_rect(fb, bx, by, bw, bh, pack_rgba(18, 24, 36, 255));
            draw_rect_outline(fb, bx, by, bw, bh, border);
            draw_text_center(fb, bx + bw / 2, by + 7,
                             pid == 0 ? "P1 - WII REMOTE 1" : "P2 - WII REMOTE 2", lcol, 1, 0);

            if (pl->reload_timer > 0) {
                draw_text_center(fb, bx + bw / 2, by + 36, "RELOADING...", pack_rgba(132, 236, 138, 255), 2, pack_rgba(0, 0, 0, 255));
            } else if (pl->ammo == 0) {
                uint32_t col = ((g->frame & 10) < 5) ? pack_rgba(255, 92, 76, 255) : pack_rgba(255, 224, 92, 255);
                draw_text_center(fb, bx + bw / 2, by + 38, "PRESS A: RELOAD!", col, 1, pack_rgba(0, 0, 0, 255));
            } else {
                for (i = 0; i < MAG_SIZE; i++) {
                    draw_shell_icon(fb, bx + 17 + i * 28, by + 24, (i < pl->ammo), 4);
                }
            }

            snprintf(buf, sizeof(buf), "SCORE: %07u", (unsigned)pl->score);
            draw_text_center(fb, bx + bw / 2, by + 74, buf, pack_rgba(255, 255, 255, 255), 1, 0);
            snprintf(buf, sizeof(buf), "STREAK:X%u  HITS:%u", (unsigned)game_streak_mult(pl->streak), (unsigned)pl->hits);
            draw_text_center(fb, bx + bw / 2, by + 90, buf, pack_rgba(186, 200, 220, 255), 1, 0);
        }

        if (g->state == ST_BONUS_PLAY || g->state == ST_BONUS_END) {
            snprintf(buf, sizeof(buf), bonus_stage_is_pub(g->bonus_stage_id) ? "SAVED:%u  STOLEN:%u" : "CLAYS:%u  MISS:%u",
                     (unsigned)g->bonus_saved, (unsigned)g->bonus_missed);
            draw_text_center(fb, FB_W / 2, 170, buf, pack_rgba(255, 224, 128, 255), 1, 0);
        } else if (g->cur_loc == LOC_SUMMIT) {
            for (i = 0; i < PLAYER_MAX_HP; i++) {
                draw_heart_icon(fb, 182 + i * 24, 166, i < g->player_hp);
            }
        } else if (g->mode == MODE_BLITZ) {
            draw_text_center(fb, FB_W / 2, 170, "BLITZ HEAD-TO-HEAD!", pack_rgba(255, 212, 112, 255), 1, 0);
        } else {
            for (i = 0; i < 10; i++) {
                int ix = 132 + i * 16;
                uint32_t c = (g->hits_arr[i] == 1) ? pack_rgba(248, 168, 52, 255) :
                             ((g->hits_arr[i] == 2) ? pack_rgba(182, 54, 54, 255) : pack_rgba(116, 130, 152, 255));
                fill_rect(fb, ix, 168, 12, 10, c);
                draw_rect_outline(fb, ix, 168, 12, 10, pack_rgba(12, 14, 20, 255));
            }
        }

        fill_rect(fb, BTN_DRC_SWITCH_P1.x, BTN_DRC_SWITCH_P1.y, BTN_DRC_SWITCH_P1.w, BTN_DRC_SWITCH_P1.h,
                  pack_rgba(26, 62, 42, 255));
        draw_rect_outline(fb, BTN_DRC_SWITCH_P1.x, BTN_DRC_SWITCH_P1.y, BTN_DRC_SWITCH_P1.w, BTN_DRC_SWITCH_P1.h,
                          pack_rgba(132, 224, 142, 255));
        draw_text_center(fb, FB_W / 2, 204, "TAP TO USE GAMEPAD AS P1", pack_rgba(232, 255, 236, 255), 1, 0);
        return;
    }

    /* 1-Player Ammo Dashboard */
    const PlayerState *p1 = &g->p[0];
    draw_text_center(fb, FB_W / 2, 20, "WII REMOTE MODE - PLAYING ON TV", pack_rgba(242, 198, 96, 255), 1, 0);
    if (g->state == ST_BONUS_PLAY || g->state == ST_BONUS_END) {
        uint8_t sec = (uint8_t)((g->bonus_timer + 59) / 60);
        snprintf(buf, sizeof(buf), "BONUS: %s  -  %02uS",
                 bonus_stage_short_name(g->bonus_stage_id), (unsigned)sec);
    } else if (g->mode == MODE_BLITZ) {
        uint8_t sec = (uint8_t)((g->blitz_timer + 59) / 60);
        snprintf(buf, sizeof(buf), "60S BLITZ  -  TIME %02uS  -  %s", (unsigned)sec, LOC_NAME[g->cur_loc]);
    } else if (g->cur_loc == LOC_SUMMIT) {
        snprintf(buf, sizeof(buf), "BOSS FINALE  -  BOSS HP %u/%u",
                 (unsigned)g->boss.hp, (unsigned)(g->boss.max_hp ? g->boss.max_hp : BOSS_MAX_HP));
    } else {
        snprintf(buf, sizeof(buf), "ROUND %02u  -  %s", (unsigned)(g->round_num ? g->round_num : 1), LOC_NAME[g->cur_loc]);
    }
    draw_text_center(fb, FB_W / 2, 36, buf, pack_rgba(218, 228, 242, 255), 1, 0);

    /* Big tactile 6-shell magazine readout */
    fill_rect(fb, 76, 56, 275, 78, pack_rgba(18, 24, 36, 255));
    draw_rect_outline(fb, 76, 56, 275, 78, pack_rgba(236, 184, 72, 255));
    if (p1->reload_timer > 0) {
        draw_text_center(fb, FB_W / 2, 82, "RELOADING...", pack_rgba(132, 236, 138, 255), 2, pack_rgba(0, 0, 0, 255));
    } else if (p1->ammo == 0) {
        uint32_t col = ((g->frame & 10) < 5) ? pack_rgba(255, 92, 76, 255) : pack_rgba(255, 224, 92, 255);
        draw_text_center(fb, FB_W / 2, 84, "PRESS A TO RELOAD!", col, 2, pack_rgba(0, 0, 0, 255));
    } else {
        for (i = 0; i < MAG_SIZE; i++) {
            draw_shell_icon(fb, 94 + i * 42, 72, (i < p1->ammo), 5);
        }
    }

    /* Score / Streak / Hearts or Hits */
    snprintf(buf, sizeof(buf), "SCORE: %07u     STREAK: X%u", (unsigned)p1->score, (unsigned)game_streak_mult(p1->streak));
    draw_text_center(fb, FB_W / 2, 150, buf, pack_rgba(255, 255, 255, 255), 1, 0);
    if (g->state == ST_BONUS_PLAY || g->state == ST_BONUS_END) {
        snprintf(buf, sizeof(buf), bonus_stage_is_pub(g->bonus_stage_id) ? "SAVED:%u  STOLEN:%u" : "CLAYS:%u  MISS:%u",
                 (unsigned)g->bonus_saved, (unsigned)g->bonus_missed);
        draw_text_center(fb, FB_W / 2, 170, buf, pack_rgba(255, 224, 128, 255), 1, 0);
    } else if (g->cur_loc == LOC_SUMMIT) {
        for (i = 0; i < PLAYER_MAX_HP; i++) {
            draw_heart_icon(fb, 182 + i * 24, 166, i < g->player_hp);
        }
    } else {
        for (i = 0; i < 10; i++) {
            int ix = 132 + i * 16;
            uint32_t c = (g->hits_arr[i] == 1) ? pack_rgba(248, 168, 52, 255) :
                         ((g->hits_arr[i] == 2) ? pack_rgba(182, 54, 54, 255) : pack_rgba(116, 130, 152, 255));
            fill_rect(fb, ix, 168, 12, 10, c);
            draw_rect_outline(fb, ix, 168, 12, 10, pack_rgba(12, 14, 20, 255));
        }
    }

    /* Return-to-touch banner */
    fill_rect(fb, 76, 194, 275, 28, pack_rgba(26, 62, 42, 255));
    draw_rect_outline(fb, 76, 194, 275, 28, pack_rgba(132, 224, 142, 255));
    draw_text_center(fb, FB_W / 2, 204, "TAP SCREEN FOR GAMEPAD TOUCH MODE", pack_rgba(232, 255, 236, 255), 1, 0);
}
