#include "game.h"
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Shared UI Button Rectangles (logical 427x240)
 * ============================================================================ */

const Rect BTN_TITLE_1SQ   = {  44, 158, 164, 24 };
const Rect BTN_TITLE_2SQ   = { 219, 158, 164, 24 };
const Rect BTN_TITLE_BLITZ = {  44, 188, 114, 24 };
const Rect BTN_TITLE_LOC   = { 165, 188, 126, 24 };
const Rect BTN_TITLE_MUTE  = { 298, 188,  85, 24 };

const Rect BTN_LOC_CARD[NUM_TOUR_LOCATIONS] = {
    {  26,  48, 180, 58 }, /* Trillium Lake */
    { 221,  48, 180, 58 }, /* Timberline Lodge */
    {  26, 112, 180, 58 }, /* Ramona Falls */
    { 221, 112, 180, 58 }, /* Lost Lake Camp */
};
const Rect BTN_LOC_SUMMIT = {  26, 176, 270, 32 };
const Rect BTN_LOC_BACK   = { 304, 176,  97, 32 };

const Rect BTN_HUD_AMMO  = {   6, 196,  92, 40 };
const Rect BTN_HUD_PAUSE = { 342,   6,  38, 18 };
const Rect BTN_HUD_MUTE  = { 384,   6,  37, 18 };

const Rect BTN_PAUSE_RESUME = { 133,  92, 161, 26 };
const Rect BTN_PAUSE_MUTE   = { 133, 126, 161, 26 };
const Rect BTN_PAUSE_TITLE  = { 133, 160, 161, 26 };

/* Sprite logical dimensions (w=28, h=38) + generous touch padding (+6 logical = +12 DRC px!) */
#define ENT_W  28
#define ENT_H  38
#define BOSS_W 44
#define BOSS_H 56
#define HIT_PAD_TOUCH 6
#define HIT_PAD_WII   5

/* ============================================================================
 * Helpers
 * ============================================================================ */

static uint32_t rng_next(Game *g) {
    uint32_t x = g->rng;
    if (x == 0) x = 0x5A3D91C7u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g->rng = x;
    return x;
}

static uint32_t rng_range(Game *g, uint32_t lo, uint32_t hi) {
    if (hi <= lo) return lo;
    return lo + (rng_next(g) % (hi - lo + 1));
}

static int pt_in_rect(int x, int y, Rect r) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void push_sfx(Game *g, uint8_t id) {
    if (id == SFX_NONE) return;
    if (g->pending_sfx_count < 4) {
        g->pending_sfx[g->pending_sfx_count++] = id;
    }
}

uint8_t game_pop_sfx(Game *g) {
    uint8_t id;
    uint8_t i;
    if (g->pending_sfx_count == 0) return SFX_NONE;
    id = g->pending_sfx[0];
    for (i = 1; i < g->pending_sfx_count; i++) {
        g->pending_sfx[i - 1] = g->pending_sfx[i];
    }
    g->pending_sfx_count--;
    return id;
}

int game_is_entity_decoy(uint8_t kind) {
    return (kind == ENT_HIKER || kind == ENT_BEAR);
}

int game_is_entity_hittable(const Entity *e) {
    return e->active && (
        e->state == SQ_EMERGE ||
        e->state == SQ_ROAM ||
        e->state == SQ_LOOK ||
        e->state == SQ_ESCAPE
    );
}

uint8_t game_streak_mult(uint8_t streak) {
    if (streak >= 8) return 4;
    if (streak >= 5) return 3;
    if (streak >= 3) return 2;
    return 1;
}

static void add_rumble(Game *g, uint8_t frames) {
    if (g->input_mode == INPUT_TOUCH) {
        if (frames > g->rumble_drc) g->rumble_drc = frames;
    } else {
        if (frames > g->rumble_wii) g->rumble_wii = frames;
    }
}

static void spawn_popup(Game *g, int16_t x, int16_t y, const char *txt, uint32_t color) {
    int i;
    for (i = 0; i < MAX_POPUPS; i++) {
        if (!g->popups[i].active) {
            g->popups[i].active = 1;
            g->popups[i].x = x;
            g->popups[i].y = y;
            g->popups[i].life = 52;
            g->popups[i].color = color;
            snprintf(g->popups[i].text, sizeof(g->popups[i].text), "%s", txt);
            return;
        }
    }
}

static void spawn_ripple(Game *g, int16_t x, int16_t y, uint8_t hit) {
    int i;
    for (i = 0; i < MAX_RIPPLES; i++) {
        if (!g->ripples[i].active) {
            g->ripples[i].active = 1;
            g->ripples[i].x = x;
            g->ripples[i].y = y;
            g->ripples[i].age = 0;
            g->ripples[i].hit = hit;
            return;
        }
    }
}

static void spawn_burst(Game *g, int16_t x, int16_t y, uint32_t c1, uint32_t c2, int count) {
    int i, spawned = 0;
    for (i = 0; i < MAX_PARTICLES && spawned < count; i++) {
        if (!g->parts[i].active) {
            uint32_t r = rng_next(g);
            g->parts[i].active = 1;
            g->parts[i].x = x;
            g->parts[i].y = y;
            g->parts[i].vx = (int8_t)((int)(r & 7) - 3);
            g->parts[i].vy = (int8_t)(-((int)((r >> 3) & 3) + 1));
            g->parts[i].life = (uint8_t)(18 + ((r >> 5) & 15));
            g->parts[i].max_life = g->parts[i].life;
            g->parts[i].color = (spawned & 1) ? c1 : c2;
            g->parts[i].size = (uint8_t)(2 + (r & 1));
            spawned++;
        }
    }
}

static void update_high_score(Game *g) {
    uint32_t *hi;
    if (g->mode == MODE_BLITZ) {
        hi = &g->save.hi_blitz;
    } else if (g->two_squatch) {
        hi = &g->save.hi_2sq;
    } else {
        hi = &g->save.hi_1sq;
    }
    if (g->score > *hi) {
        *hi = g->score;
        g->save_dirty = 1;
    }
}

static void start_reload(Game *g) {
    if (g->reload_timer > 0) return;
    if (g->ammo >= MAG_SIZE) return;
    g->reload_timer = RELOAD_FRAMES;
    g->empty_flash = 0;
    push_sfx(g, SFX_RELOAD);
    add_rumble(g, 5);
}

static void enter_title(Game *g) {
    g->state = ST_TITLE;
    g->paused = 0;
    g->music_track = 1;
    g->sky_warn = 0;
    g->hurt_flash = 0;
    g->reload_timer = 0;
    g->empty_flash = 0;
    g->title_sq_x = 56;
    g->title_sq_dir = 0;
    g->title_sq_pause = 0;
    g->hover_btn = 0xFF;
    memset(g->ents, 0, sizeof(g->ents));
    memset(g->snowballs, 0, sizeof(g->snowballs));
    memset(g->popups, 0, sizeof(g->popups));
    memset(g->ripples, 0, sizeof(g->ripples));
}

static void enter_boss_finale(Game *g) {
    g->cur_loc = LOC_SUMMIT;
    g->loc_changed = 1;
    g->ammo = MAG_SIZE;
    g->reload_timer = 0;
    g->empty_flash = 0;
    g->sky_warn = 0;
    g->hurt_flash = 0;
    g->player_hp = PLAYER_MAX_HP;
    g->boss_just_unlocked = 0;
    g->music_track = 2;

    memset(g->ents, 0, sizeof(g->ents));
    memset(g->snowballs, 0, sizeof(g->snowballs));
    memset(g->parts, 0, sizeof(g->parts));
    memset(g->popups, 0, sizeof(g->popups));
    memset(g->ripples, 0, sizeof(g->ripples));

    memset(&g->boss, 0, sizeof(g->boss));
    g->boss.x = (FB_W - BOSS_W) / 2;
    g->boss.y = 92;
    g->boss.vx = 2;
    g->boss.dir = 0;
    g->boss.hp = BOSS_MAX_HP;
    g->boss.max_hp = BOSS_MAX_HP;
    g->boss.state = BOSS_ST_ROAM;
    g->boss.timer = 75;
    g->boss.throw_cd = 68;

    g->state = ST_BOSS_INTRO;
    g->state_timer = 115;
    push_sfx(g, SFX_BOSS_ROAR);
    add_rumble(g, 14);
}

static void start_game(Game *g, LocationId loc, GameMode mode) {
    g->mode = mode;
    g->two_squatch = (mode == MODE_TOUR_2SQ || mode == MODE_BLITZ) ? 1 : 0;
    g->cur_loc = (loc < NUM_TOUR_LOCATIONS) ? loc : LOC_TRILLIUM;
    g->loc_changed = 1;
    g->round_num = 1;
    g->score = 0;
    g->streak = 0;
    g->max_streak = 0;
    g->ammo = MAG_SIZE;
    g->reload_timer = 0;
    g->empty_flash = 0;
    g->hurt_flash = 0;
    g->paused = 0;
    g->music_track = 0;
    g->sky_warn = 0;
    g->blitz_timer = BLITZ_FRAMES;
    g->blitz_hits = 0;
    g->blitz_last_sec = 60;
    g->player_hp = PLAYER_MAX_HP;
    memset(g->snowballs, 0, sizeof(g->snowballs));
    memset(g->parts, 0, sizeof(g->parts));
    memset(g->popups, 0, sizeof(g->popups));
    memset(g->ripples, 0, sizeof(g->ripples));

    if (mode == MODE_BOSS) {
        enter_boss_finale(g);
    } else {
        g->state = ST_ROUND_INIT;
        g->state_timer = 0;
    }
}

static int16_t ground_y_for_loc(LocationId loc) {
    switch (loc) {
        case LOC_TRILLIUM:   return 146;
        case LOC_TIMBERLINE: return 148;
        case LOC_RAMONA:     return 148;
        case LOC_LOSTLAKE:   return 148;
        case LOC_SUMMIT:     return 148;
        default:             return 148;
    }
}

static void spawn_wave(Game *g) {
    int i;
    int is_blitz = (g->mode == MODE_BLITZ);
    int sq_count = g->two_squatch ? 2 : 1;
    int base_slot = g->two_squatch ? (g->wave_idx * 2) : g->wave_idx;
    int speed = is_blitz ? 2 : (1 + (g->round_num >= 2 ? 1 : 0) + (g->round_num >= 5 ? 1 : 0));
    int16_t gy = ground_y_for_loc(g->cur_loc);

    memset(g->ents, 0, sizeof(g->ents));
    g->sky_warn = 0;
    g->decoy_hit_wave = 0;

    /* Spawn 1 or 2 Sasquatches */
    for (i = 0; i < sq_count; i++) {
        Entity *e = &g->ents[i];
        uint32_t r = rng_next(g);
        e->active = 1;
        e->slot_idx = is_blitz ? 0xFF : (uint8_t)(base_slot + i);

        /* Rare Golden 'Squatch (~10% in Tour, ~18% in Blitz!) */
        if ((is_blitz && (r % 6) == 0) || (!is_blitz && (r % 10) == 0)) {
            e->kind = ENT_GOLDEN;
        } else if ((r & 3) == 0 || (g->cur_loc == LOC_TIMBERLINE && (r & 1) == 0)) {
            e->kind = ENT_SILVERBACK;
        } else {
            e->kind = ENT_BROWN;
        }

        e->state = SQ_EMERGE;
        if (sq_count == 2) {
            e->x = (i == 0) ? (int16_t)rng_range(g, 38, 150) : (int16_t)rng_range(g, 240, 360);
        } else {
            e->x = (int16_t)rng_range(g, 52, 345);
        }
        e->cover_slot = (uint8_t)gy;
        e->y = (int16_t)(gy + 26); /* Starts tucked behind foreground cover */
        e->dir = (uint8_t)(r & 1);
        e->vx = (int8_t)(e->dir ? -speed : speed);
        if (e->kind == ENT_SILVERBACK) {
            e->vx = (int8_t)(e->vx > 0 ? e->vx + 1 : e->vx - 1);
        } else if (e->kind == ENT_GOLDEN) {
            e->vx = (int8_t)(e->vx > 0 ? e->vx + 2 : e->vx - 2);
        }
        e->vy = 0;
        e->anim = 0;
        e->timer = is_blitz ? 195 : (uint16_t)((g->round_num >= 5) ? 210 : (300 - g->round_num * 16));
        if (e->kind == ENT_GOLDEN) e->timer = 155;
        e->sub_timer = is_blitz ? 18 : 26;
    }

    /* Friendly decoy (~50% in Tour, ~40% in Blitz) */
    if ((!is_blitz && ((rng_next(g) & 1) == 0 || g->wave_idx == 1 || g->wave_idx == 4)) ||
        (is_blitz && (rng_next(g) % 5) < 2)) {
        Entity *d = &g->ents[2];
        uint32_t r = rng_next(g);
        d->active = 1;
        d->kind = (r & 1) ? ENT_HIKER : ENT_BEAR;
        d->state = SQ_EMERGE;
        d->cover_slot = (uint8_t)gy;
        d->x = (int16_t)((g->ents[0].x < 210) ? rng_range(g, 260, 365) : rng_range(g, 42, 148));
        d->y = (int16_t)(gy + 26);
        d->dir = (uint8_t)(r & 1);
        d->vx = (int8_t)(d->dir ? -1 : 1);
        d->vy = 0;
        d->timer = 260;
        d->sub_timer = 24;
        d->slot_idx = 0xFF;
    }

    push_sfx(g, SFX_RUSTLE);
    g->state = ST_WAVE_PLAY;
}

static void handle_shot(Game *g, int16_t tx, int16_t ty, int pad) {
    int i;
    int hit_idx = -1;
    int hit_decoy = 0;

    if (g->reload_timer > 0) {
        push_sfx(g, SFX_EMPTY);
        return;
    }
    if (g->ammo == 0) {
        g->empty_flash = 48;
        push_sfx(g, SFX_EMPTY);
        spawn_ripple(g, tx, ty, 0);
        return;
    }

    g->ammo--;
    g->muzzle_flash = 3;
    push_sfx(g, SFX_SHOT);
    add_rumble(g, 5);

    /* Reject hit if player tapped deep behind opaque foreground cover! */
    int tapped_cover = gfx_is_fg_solid(g->cur_loc, tx, ty);

    /* Check Sasquatches first (and decoys if missed Sasquatches) */
    for (i = 0; i < MAX_ENTITIES; i++) {
        Entity *e = &g->ents[i];
        if (!game_is_entity_hittable(e)) continue;
        if (tx >= e->x - pad && tx <= e->x + ENT_W + pad &&
            ty >= e->y - pad && ty <= e->y + ENT_H + pad) {
            if (tapped_cover && e->y + ENT_H / 2 > (int)e->cover_slot + 10) {
                continue;
            }
            if (tapped_cover && e->state == SQ_EMERGE) {
                continue;
            }
            hit_idx = i;
            hit_decoy = game_is_entity_decoy(e->kind);
            if (!hit_decoy) break; /* Prefer scoring Sasquatch if overlapping decoy */
        }
    }

    if (hit_idx >= 0) {
        Entity *e = &g->ents[hit_idx];
        spawn_ripple(g, tx, ty, 1);

        if (hit_decoy) {
            /* OOPS! Friendly Oregon hiker or black bear! */
            e->state = SQ_HIT;
            e->sub_timer = 28;
            g->streak = 0;
            g->decoy_hit_wave = 1;
            if (g->score >= 500) g->score -= 500;
            else g->score = 0;
            push_sfx(g, SFX_DECOY);
            add_rumble(g, 14);
            spawn_burst(g, tx, ty, 0xFF5A5AFFu, 0xFFE066FFu, 14);
            spawn_popup(g, (int16_t)(e->x - 4), (int16_t)(e->y - 8), "-500 DECOY!", 0xFF6B6BFFu);
        } else {
            uint32_t base_pts = (e->kind == ENT_GOLDEN) ? 2000u :
                                (e->kind == ENT_SILVERBACK ? 1000u : 500u);
            uint8_t mult;
            uint32_t pts;
            char buf[16];

            g->streak++;
            if (g->streak > g->max_streak) g->max_streak = g->streak;
            mult = game_streak_mult(g->streak);
            pts = base_pts * mult;
            g->score += pts;
            update_high_score(g);

            e->state = SQ_HIT;
            e->sub_timer = (g->mode == MODE_BLITZ) ? 14 : 24;
            if (e->slot_idx < 10) g->hits_arr[e->slot_idx] = 1;
            g->round_hits++;
            if (g->mode == MODE_BLITZ) g->blitz_hits++;

            push_sfx(g, (e->kind == ENT_GOLDEN) ? SFX_GOLDEN : SFX_HIT);
            add_rumble(g, (uint8_t)(e->kind == ENT_GOLDEN ? 14 : 9));

            if (e->kind == ENT_GOLDEN) {
                spawn_burst(g, tx, ty, 0xFFE048FFu, 0xFFFFFFFFu, 20);
            } else if (g->cur_loc == LOC_TIMBERLINE) {
                spawn_burst(g, tx, ty, 0xFFFFFFFFu, 0x99E5FFFFu, 14);
            } else {
                spawn_burst(g, tx, ty, 0x8CE062FFu, 0xFFE066FFu, 14);
            }

            if (mult > 1) {
                snprintf(buf, sizeof(buf), "+%u X%u!", (unsigned)pts, (unsigned)mult);
            } else {
                snprintf(buf, sizeof(buf), "+%u", (unsigned)pts);
            }
            spawn_popup(g, (int16_t)(e->x - 6), (int16_t)(e->y - 10), buf,
                        (e->kind == ENT_GOLDEN) ? 0xFFE048FFu : 0xFFFFFFFFu);
        }
    } else {
        /* Clean miss: leaf / snow puff at exact tap location! */
        spawn_ripple(g, tx, ty, 0);
        if (g->cur_loc == LOC_TIMBERLINE || g->cur_loc == LOC_SUMMIT) {
            spawn_burst(g, tx, ty, 0xFFFFFFFFu, 0xC8ECFFFFu, 8);
        } else if (g->cur_loc == LOC_RAMONA) {
            spawn_burst(g, tx, ty, 0xC8F4FFFFu, 0x70D488FFu, 8);
        } else {
            spawn_burst(g, tx, ty, 0x9EDB66FFu, 0xD8A86AFFu, 7);
        }
        g->streak = 0;
    }

    if (g->ammo == 0) {
        g->empty_flash = 70;
    }
}

/* ============================================================================
 * Summit Ridge Alpha 'Squatch Boss Logic
 * ============================================================================ */

static void spawn_snowball(Game *g) {
    int i;
    for (i = 0; i < MAX_SNOWBALLS; i++) {
        if (!g->snowballs[i].active) {
            Snowball *sb = &g->snowballs[i];
            float sx = (float)(g->boss.x + BOSS_W / 2);
            float sy = (float)(g->boss.y + 16);
            float tx = (float)rng_range(g, 76, FB_W - 76);
            float ty = (float)rng_range(g, 62, HUD_Y - 26);
            float flight_frames = g->boss.enraged ? 78.0f : 98.0f;
            sb->active = 1;
            sb->x = sx;
            sb->y = sy;
            sb->vx = (tx - sx) / flight_frames;
            sb->vy = (ty - sy) / flight_frames;
            sb->z = 0.0f;
            sb->vz = 1.0f / flight_frames;
            sb->spin = 0;
            push_sfx(g, SFX_SNOWBALL);
            return;
        }
    }
}

static void handle_boss_shot(Game *g, int16_t tx, int16_t ty, int pad) {
    int i;

    if (g->reload_timer > 0) {
        push_sfx(g, SFX_EMPTY);
        return;
    }
    if (g->ammo == 0) {
        g->empty_flash = 48;
        push_sfx(g, SFX_EMPTY);
        spawn_ripple(g, tx, ty, 0);
        return;
    }

    g->ammo--;
    g->muzzle_flash = 3;
    push_sfx(g, SFX_SHOT);
    add_rumble(g, 5);

    /* 1. Priority: shoot incoming snowballs out of the air! */
    for (i = 0; i < MAX_SNOWBALLS; i++) {
        Snowball *sb = &g->snowballs[i];
        if (!sb->active) continue;
        int r = 7 + (int)(sb->z * 14.0f) + pad;
        int dx = tx - (int)sb->x;
        int dy = ty - (int)sb->y;
        if (dx * dx + dy * dy <= r * r) {
            sb->active = 0;
            g->score += 250;
            update_high_score(g);
            spawn_ripple(g, tx, ty, 1);
            spawn_burst(g, (int16_t)sb->x, (int16_t)sb->y, 0xFFFFFFFFu, 0x99E8FFFFu, 14);
            spawn_popup(g, (int16_t)(sb->x - 14), (int16_t)(sb->y - 8), "+250 BLOCK!", 0xA8F0FFFFu);
            push_sfx(g, SFX_SNOWBALL);
            add_rumble(g, 7);
            if (g->ammo == 0) g->empty_flash = 70;
            return;
        }
    }

    /* 2. Check Alpha 'Squatch Boss hit (blocked if ducked behind snow ridge!) */
    Boss *b = &g->boss;
    int tapped_cover = gfx_is_fg_solid(LOC_SUMMIT, tx, ty);
    if (b->state != BOSS_ST_DEFEATED &&
        tx >= b->x - pad && tx <= b->x + BOSS_W + pad &&
        ty >= b->y - pad && ty <= b->y + BOSS_H + pad &&
        !(tapped_cover && b->state == BOSS_ST_DUCK)) {

        char buf[16];
        g->streak++;
        if (g->streak > g->max_streak) g->max_streak = g->streak;
        uint8_t mult = game_streak_mult(g->streak);
        uint32_t pts = 500u * mult;
        g->score += pts;
        update_high_score(g);

        if (b->hp > 0) b->hp--;
        b->flash = 10;
        spawn_ripple(g, tx, ty, 1);
        spawn_burst(g, tx, ty, 0xFFFFFFFFu, 0xFFE066FFu, 16);

        if (b->hp == 0) {
            /* BOSS DEFEATED! */
            uint32_t bonus = 15000u + (uint32_t)g->player_hp * 2500u;
            g->score += bonus;
            update_high_score(g);

            if ((g->save.flags & SAVE_FLAG_BOSS_UNLOCKED) == 0) {
                g->save.flags |= SAVE_FLAG_BOSS_UNLOCKED;
                g->save_dirty = 1;
                g->boss_just_unlocked = 1;
            }

            b->state = BOSS_ST_DEFEATED;
            memset(g->snowballs, 0, sizeof(g->snowballs));
            spawn_burst(g, (int16_t)(b->x + BOSS_W / 2), (int16_t)(b->y + BOSS_H / 2), 0xFFE048FFu, 0xFFFFFFFFu, 32);
            snprintf(buf, sizeof(buf), "+%u BOSS!", (unsigned)bonus);
            spawn_popup(g, (int16_t)(b->x - 10), (int16_t)(b->y - 10), buf, 0xFFE048FFu);
            push_sfx(g, SFX_PERFECT);
            add_rumble(g, 18);
            g->state = ST_BOSS_VICTORY;
            g->state_timer = 175;
            g->music_track = 0;
        } else {
            if (!b->enraged && b->hp <= 5) {
                b->enraged = 1;
                push_sfx(g, SFX_BOSS_ROAR);
                spawn_popup(g, (int16_t)(b->x - 6), (int16_t)(b->y - 12), "ENRAGED!", 0xFF6B6BFFu);
            } else {
                push_sfx(g, SFX_BOSS_HIT);
                if (mult > 1) snprintf(buf, sizeof(buf), "+%u X%u", (unsigned)pts, (unsigned)mult);
                else snprintf(buf, sizeof(buf), "+%u", (unsigned)pts);
                spawn_popup(g, (int16_t)(b->x + 2), (int16_t)(b->y - 10), buf, 0xFFFFFFFFu);
            }
            add_rumble(g, 10);
            if (b->state == BOSS_ST_ROAM) {
                b->state = BOSS_ST_STUN;
                b->timer = 14;
            }
        }
    } else {
        spawn_ripple(g, tx, ty, 0);
        spawn_burst(g, tx, ty, 0xFFFFFFFFu, 0xB8E4FFFFu, 8);
        g->streak = 0;
    }

    if (g->ammo == 0) {
        g->empty_flash = 70;
    }
}

static void update_boss(Game *g) {
    Boss *b = &g->boss;
    int i;
    int16_t base_y = 92;

    if (b->flash > 0) b->flash--;
    b->anim++;

    switch (b->state) {
        case BOSS_ST_ROAM: {
            int spd = b->enraged ? 3 : 2;
            b->vx = (int8_t)(b->dir ? -spd : spd);
            b->x += b->vx;
            if (b->x < 22) { b->x = 22; b->dir = 0; }
            if (b->x > FB_W - BOSS_W - 22) { b->x = FB_W - BOSS_W - 22; b->dir = 1; }
            if (b->y > base_y) b->y -= 2;
            if (b->y < base_y) b->y = base_y;

            if (b->throw_cd > 0) b->throw_cd--;
            else {
                b->state = BOSS_ST_WINDUP;
                b->timer = b->enraged ? 24 : 32;
                b->throws_left = b->enraged ? 2 : 1;
                break;
            }

            if (b->timer > 0) b->timer--;
            else {
                uint32_t r = rng_next(g);
                if ((r % 3) == 0) {
                    b->state = BOSS_ST_DUCK;
                    b->timer = b->enraged ? 38 : 48;
                } else {
                    if (r & 1) b->dir ^= 1;
                    b->timer = (uint16_t)rng_range(g, 42, 78);
                }
            }
            break;
        }

        case BOSS_ST_WINDUP:
            if (b->timer > 0) b->timer--;
            else {
                spawn_snowball(g);
                if (b->throws_left > 1) {
                    b->throws_left--;
                    b->timer = 18;
                } else {
                    b->state = BOSS_ST_ROAM;
                    b->throw_cd = (uint16_t)(b->enraged ? rng_range(g, 52, 82) : rng_range(g, 74, 110));
                    b->timer = (uint16_t)rng_range(g, 36, 66);
                }
            }
            break;

        case BOSS_ST_DUCK:
            if (b->timer > 18) {
                if (b->y < 134) b->y += 3;
            } else {
                if (b->y > base_y) b->y -= 3;
            }
            if (b->timer > 0) b->timer--;
            else {
                b->y = base_y;
                b->dir ^= 1;
                b->state = BOSS_ST_ROAM;
                b->timer = (uint16_t)rng_range(g, 44, 72);
            }
            break;

        case BOSS_ST_STUN:
            if (b->timer > 0) b->timer--;
            else b->state = BOSS_ST_ROAM;
            break;

        default:
            break;
    }

    /* Advance incoming snowballs toward player */
    for (i = 0; i < MAX_SNOWBALLS; i++) {
        Snowball *sb = &g->snowballs[i];
        if (!sb->active) continue;
        sb->x += sb->vx;
        sb->y += sb->vy;
        sb->z += sb->vz;
        sb->spin++;
        if (sb->z >= 1.0f) {
            sb->active = 0;
            g->hurt_flash = 22;
            g->streak = 0;
            push_sfx(g, SFX_PLAYER_HURT);
            add_rumble(g, 16);
            spawn_burst(g, (int16_t)sb->x, (int16_t)sb->y, 0xFFFFFFFFu, 0xFF6B6BFFu, 18);
            if (g->player_hp > 0) g->player_hp--;
            if (g->player_hp == 0) {
                memset(g->snowballs, 0, sizeof(g->snowballs));
                g->music_track = 0;
                push_sfx(g, SFX_GAMEOVER);
                g->state = ST_GAMEOVER;
                g->state_timer = 175;
                g->popup_y = 126;
                return;
            }
        }
    }
}

/* ============================================================================
 * Initialization & Per-Frame Step
 * ============================================================================ */

void game_init(Game *g, const SaveData *loaded_save) {
    memset(g, 0, sizeof(*g));
    g->rng = 0x5A3D91C7u;
    g->save.magic = SAVE_MAGIC;
    if (loaded_save) {
        if (loaded_save->magic == SAVE_MAGIC) {
            g->save = *loaded_save;
        } else if (loaded_save->magic == SAVE_MAGIC_V1) {
            g->save.magic = SAVE_MAGIC;
            g->save.hi_1sq = loaded_save->hi_1sq;
            g->save.hi_2sq = loaded_save->hi_2sq;
            g->save_dirty = 1;
        }
    }
    g->input_mode = INPUT_TOUCH;
    g->cur_loc = LOC_TRILLIUM;
    g->loc_changed = 1;
    g->ammo = MAG_SIZE;
    g->player_hp = PLAYER_MAX_HP;
    enter_title(g);
}

static void update_fx(Game *g) {
    int i;
    for (i = 0; i < MAX_PARTICLES; i++) {
        Particle *p = &g->parts[i];
        if (!p->active) continue;
        p->x += p->vx;
        p->y += p->vy;
        if ((g->frame & 3) == 0 && p->vy < 3) p->vy++;
        if (p->life > 0) p->life--;
        else p->active = 0;
    }
    for (i = 0; i < MAX_POPUPS; i++) {
        ScorePopup *sp = &g->popups[i];
        if (!sp->active) continue;
        if ((g->frame & 1) == 0) sp->y--;
        if (sp->life > 0) sp->life--;
        else sp->active = 0;
    }
    for (i = 0; i < MAX_RIPPLES; i++) {
        TapRipple *r = &g->ripples[i];
        if (!r->active) continue;
        r->age++;
        if (r->age >= 16) r->active = 0;
    }
}

static void update_entities(Game *g) {
    int i;
    int sq_count = g->two_squatch ? 2 : 1;
    int all_sq_done = 1;
    int any_escaping = 0;

    for (i = 0; i < MAX_ENTITIES; i++) {
        Entity *e = &g->ents[i];
        if (!e->active) continue;

        int is_decoy = game_is_entity_decoy(e->kind);
        int16_t gy = e->cover_slot;

        switch (e->state) {
            case SQ_EMERGE:
                if (!is_decoy) all_sq_done = 0;
                if (e->y > gy - 22) e->y -= 2;
                if (e->sub_timer > 0) e->sub_timer--;
                else {
                    e->state = SQ_ROAM;
                    e->sub_timer = (uint16_t)rng_range(g, 38, 86);
                }
                break;

            case SQ_ROAM:
                if (!is_decoy) all_sq_done = 0;
                e->anim++;
                if (e->timer > 0) e->timer--;
                else {
                    e->state = SQ_ESCAPE;
                    e->vx = (int8_t)((e->x < FB_W / 2) ? -3 : 3);
                    e->dir = (e->vx < 0) ? 1 : 0;
                    break;
                }
                e->x += e->vx;
                if (e->x < 16) { e->x = 16; e->vx = (int8_t)(-e->vx); e->dir = 0; }
                if (e->x > FB_W - ENT_W - 16) { e->x = FB_W - ENT_W - 16; e->vx = (int8_t)(-e->vx); e->dir = 1; }

                if ((e->anim & 3) == 0) {
                    e->y += e->vy;
                    if (e->y < 86) { e->y = 86; e->vy = 1; }
                    if (e->y > gy - 6) { e->y = (int16_t)(gy - 6); e->vy = -1; }
                }

                if (e->sub_timer > 0) e->sub_timer--;
                else {
                    uint32_t r = rng_next(g);
                    if (!is_decoy && (r % 5) == 0) {
                        e->state = SQ_PEEK;
                        e->sub_timer = (uint16_t)rng_range(g, 32, 54);
                    } else if (!is_decoy && (r & 3) == 0) {
                        e->state = SQ_LOOK;
                        e->sub_timer = (uint16_t)rng_range(g, 22, 42);
                    } else {
                        if (r & 4) {
                            e->vx = (int8_t)(-e->vx);
                            e->dir = (e->vx < 0) ? 1 : 0;
                        }
                        e->vy = (int8_t)((r & 8) ? -1 : 1);
                        e->sub_timer = (uint16_t)rng_range(g, 32, 74);
                    }
                }
                break;

            case SQ_LOOK:
                if (!is_decoy) all_sq_done = 0;
                if (e->timer > 0) e->timer--;
                if (e->sub_timer > 0) e->sub_timer--;
                else {
                    e->state = SQ_ROAM;
                    e->sub_timer = (uint16_t)rng_range(g, 30, 64);
                }
                break;

            case SQ_PEEK:
                if (!is_decoy) all_sq_done = 0;
                if (e->timer > 0) e->timer--;
                if (e->sub_timer > 18) {
                    if (e->y < gy + 16) e->y += 2;
                } else {
                    if (e->y > gy - 18) e->y -= 2;
                }
                if (e->sub_timer > 0) e->sub_timer--;
                else {
                    e->state = SQ_ROAM;
                    e->sub_timer = (uint16_t)rng_range(g, 34, 70);
                }
                break;

            case SQ_ESCAPE:
                if (!is_decoy) {
                    all_sq_done = 0;
                    any_escaping = 1;
                }
                e->anim++;
                e->x += (int16_t)(e->vx < 0 ? -4 : 4);
                if (e->x < -ENT_W - 8 || e->x > FB_W + 8) {
                    if (!is_decoy && e->slot_idx < 10) {
                        g->hits_arr[e->slot_idx] = 2;
                        g->streak = 0;
                    }
                    e->state = SQ_GONE;
                    e->active = 0;
                }
                break;

            case SQ_HIT:
                if (!is_decoy) all_sq_done = 0;
                e->hit_anim++;
                if (e->sub_timer > 0) e->sub_timer--;
                else e->state = SQ_FALL;
                break;

            case SQ_FALL:
                if (!is_decoy) all_sq_done = 0;
                e->anim++;
                e->y += 3;
                if (e->y > gy + 30) {
                    e->state = SQ_GONE;
                    e->active = 0;
                }
                break;

            default:
                break;
        }
    }

    g->sky_warn = (uint8_t)any_escaping;

    if (all_sq_done) {
        if (g->mode == MODE_BLITZ) {
            /* Instant wave turnover in 60s Blitz! */
            g->sky_warn = 0;
            spawn_wave(g);
            return;
        }

        int got = 0;
        for (i = 0; i < sq_count; i++) {
            if (g->ents[i].slot_idx < 10 && g->hits_arr[g->ents[i].slot_idx] == 1) got++;
        }
        g->sky_warn = 0;
        g->wave_result = g->decoy_hit_wave ? 2 : (got > 0 ? 1 : 0);
        g->popup_y = 176;
        g->state_timer = 76;
        if (g->wave_result == 0) push_sfx(g, SFX_LAUGH);
        else if (g->wave_result == 1) push_sfx(g, SFX_BLIP);
        g->state = ST_WAVE_END;
    }
}

void game_step(Game *g, const InputFrame *in) {
    uint8_t act_fire = 0;
    int16_t act_x = 0, act_y = 0;
    int act_pad = HIT_PAD_TOUCH;
    uint8_t act_reload = 0;
    uint8_t act_pause = 0;

    g->frame++;
    if (g->muzzle_flash > 0) g->muzzle_flash--;
    if (g->hurt_flash > 0) g->hurt_flash--;
    if (g->empty_flash > 0) g->empty_flash--;
    if (g->touch_debounce > 0) g->touch_debounce--;
    if (g->rumble_drc > 0) g->rumble_drc--;
    if (g->rumble_wii > 0) g->rumble_wii--;

    /* 1. Seamless Hybrid Switching: GamePad Touch <-> Wii Remote TV */
    if (g->input_mode == INPUT_TOUCH) {
        if (in->wii_activity) {
            g->input_mode = INPUT_WIIMOTE;
            g->aim_visible = in->wii_valid;
            g->aim_x = in->wii_x;
            g->aim_y = in->wii_y;
            push_sfx(g, SFX_BLIP);
        }
    } else {
        if (in->pressed) {
            g->input_mode = INPUT_TOUCH;
            g->touch_debounce = 8;
            g->aim_visible = 0;
            push_sfx(g, SFX_BLIP);
            update_fx(g);
            return;
        }
        g->aim_visible = in->wii_valid;
        g->aim_x = in->wii_x;
        g->aim_y = in->wii_y;
    }

    /* 2. Map unified action inputs based on active mode */
    if (g->input_mode == INPUT_TOUCH) {
        if (in->pressed && g->touch_debounce == 0) {
            act_fire = 1;
            act_x = in->x;
            act_y = in->y;
            act_pad = HIT_PAD_TOUCH;
            g->touch_debounce = 5;
        }
        act_reload = in->reload_pressed;
        act_pause = in->pause_pressed;
    } else {
        if (in->wii_fire && in->wii_valid) {
            act_fire = 1;
            act_x = in->wii_x;
            act_y = in->wii_y;
            act_pad = HIT_PAD_WII;
        }
        act_reload = in->wii_reload;
        act_pause = in->wii_pause;
    }

    /* 3. Reload timer runs even during live play */
    if (!g->paused && g->reload_timer > 0) {
        g->reload_timer--;
        if (g->reload_timer == 0) {
            g->ammo = MAG_SIZE;
            add_rumble(g, 3);
        }
    }

    /* 4. Pause overlay handling */
    if (g->paused) {
        g->hover_btn = 0xFF;
        if (g->input_mode == INPUT_WIIMOTE && in->wii_valid) {
            if (pt_in_rect(in->wii_x, in->wii_y, BTN_PAUSE_RESUME)) g->hover_btn = 0;
            else if (pt_in_rect(in->wii_x, in->wii_y, BTN_PAUSE_MUTE)) g->hover_btn = 1;
            else if (pt_in_rect(in->wii_x, in->wii_y, BTN_PAUSE_TITLE)) g->hover_btn = 2;
        }
        if (act_pause) {
            g->paused = 0;
            push_sfx(g, SFX_BLIP);
        } else if (act_fire) {
            if (pt_in_rect(act_x, act_y, BTN_PAUSE_RESUME)) {
                g->paused = 0;
                push_sfx(g, SFX_BLIP);
            } else if (pt_in_rect(act_x, act_y, BTN_PAUSE_MUTE)) {
                g->muted ^= 1;
                push_sfx(g, SFX_BLIP);
            } else if (pt_in_rect(act_x, act_y, BTN_PAUSE_TITLE)) {
                enter_title(g);
                push_sfx(g, SFX_BLIP);
            }
        }
        return;
    }

    update_fx(g);

    /* 5. Main Game State Machine */
    switch (g->state) {
        case ST_TITLE:
            if (g->title_sq_pause > 0) {
                g->title_sq_pause--;
            } else if ((g->frame & 1) == 0) {
                if (g->title_sq_dir == 0) {
                    g->title_sq_x++;
                    if (g->title_sq_x >= 325) { g->title_sq_dir = 1; g->title_sq_pause = 40; }
                } else {
                    g->title_sq_x--;
                    if (g->title_sq_x <= 72) { g->title_sq_dir = 0; g->title_sq_pause = 40; }
                }
                if (g->title_sq_x == 200 && g->title_sq_pause == 0) {
                    g->title_sq_pause = 48;
                }
            }

            g->hover_btn = 0xFF;
            if (g->input_mode == INPUT_WIIMOTE && in->wii_valid) {
                if (pt_in_rect(in->wii_x, in->wii_y, BTN_TITLE_1SQ)) g->hover_btn = 0;
                else if (pt_in_rect(in->wii_x, in->wii_y, BTN_TITLE_2SQ)) g->hover_btn = 1;
                else if (pt_in_rect(in->wii_x, in->wii_y, BTN_TITLE_BLITZ)) g->hover_btn = 2;
                else if (pt_in_rect(in->wii_x, in->wii_y, BTN_TITLE_LOC)) g->hover_btn = 3;
                else if (pt_in_rect(in->wii_x, in->wii_y, BTN_TITLE_MUTE)) g->hover_btn = 4;
            }

            if (act_fire) {
                spawn_ripple(g, act_x, act_y, 1);
                if (pt_in_rect(act_x, act_y, BTN_TITLE_1SQ)) {
                    push_sfx(g, SFX_BLIP);
                    start_game(g, LOC_TRILLIUM, MODE_TOUR_1SQ);
                } else if (pt_in_rect(act_x, act_y, BTN_TITLE_2SQ)) {
                    push_sfx(g, SFX_BLIP);
                    start_game(g, LOC_TRILLIUM, MODE_TOUR_2SQ);
                } else if (pt_in_rect(act_x, act_y, BTN_TITLE_BLITZ)) {
                    push_sfx(g, SFX_BLIP);
                    start_game(g, LOC_TRILLIUM, MODE_BLITZ);
                } else if (pt_in_rect(act_x, act_y, BTN_TITLE_LOC)) {
                    push_sfx(g, SFX_BLIP);
                    memset(g->ripples, 0, sizeof(g->ripples));
                    g->state = ST_LOC_SELECT;
                } else if (pt_in_rect(act_x, act_y, BTN_TITLE_MUTE)) {
                    g->muted ^= 1;
                    push_sfx(g, SFX_BLIP);
                } else {
                    push_sfx(g, SFX_SHOT);
                    add_rumble(g, 4);
                }
            }
            break;

        case ST_LOC_SELECT:
            g->hover_btn = 0xFF;
            if (g->input_mode == INPUT_WIIMOTE && in->wii_valid) {
                int i;
                for (i = 0; i < NUM_TOUR_LOCATIONS; i++) {
                    if (pt_in_rect(in->wii_x, in->wii_y, BTN_LOC_CARD[i])) g->hover_btn = (uint8_t)i;
                }
                if (pt_in_rect(in->wii_x, in->wii_y, BTN_LOC_SUMMIT)) g->hover_btn = 4;
                if (pt_in_rect(in->wii_x, in->wii_y, BTN_LOC_BACK)) g->hover_btn = 5;
            }
            if (act_fire) {
                int i;
                spawn_ripple(g, act_x, act_y, 1);
                for (i = 0; i < NUM_TOUR_LOCATIONS; i++) {
                    if (pt_in_rect(act_x, act_y, BTN_LOC_CARD[i])) {
                        push_sfx(g, SFX_BLIP);
                        start_game(g, (LocationId)i, g->two_squatch ? MODE_TOUR_2SQ : MODE_TOUR_1SQ);
                        return;
                    }
                }
                if (pt_in_rect(act_x, act_y, BTN_LOC_SUMMIT)) {
                    if (g->save.flags & SAVE_FLAG_BOSS_UNLOCKED) {
                        push_sfx(g, SFX_BLIP);
                        start_game(g, LOC_SUMMIT, MODE_BOSS);
                        return;
                    } else {
                        push_sfx(g, SFX_EMPTY);
                        spawn_popup(g, 130, 170, "BEAT TOUR!", 0xFFE066FFu);
                    }
                }
                if (pt_in_rect(act_x, act_y, BTN_LOC_BACK)) {
                    push_sfx(g, SFX_BLIP);
                    enter_title(g);
                }
            }
            break;

        case ST_ROUND_INIT:
            if (g->state_timer == 0) {
                int i;
                for (i = 0; i < 10; i++) g->hits_arr[i] = 0;
                g->round_hits = 0;
                g->wave_idx = 0;
                g->ammo = MAG_SIZE;
                g->reload_timer = 0;
                g->round_quota = (uint8_t)(6 + ((g->round_num - 1) / 2));
                if (g->round_quota > 9) g->round_quota = 9;
                push_sfx(g, SFX_CLEAR);
                g->state_timer = (g->mode == MODE_BLITZ) ? 95 : 110;
            } else {
                g->state_timer--;
                if (g->state_timer == 0 || act_fire || act_pause) {
                    spawn_wave(g);
                }
            }
            break;

        case ST_WAVE_PLAY:
            if (act_pause) {
                g->paused = 1;
                push_sfx(g, SFX_BLIP);
                break;
            }
            if (act_reload) {
                start_reload(g);
            }
            if (act_fire) {
                if (pt_in_rect(act_x, act_y, BTN_HUD_PAUSE)) {
                    g->paused = 1;
                    push_sfx(g, SFX_BLIP);
                    break;
                }
                if (pt_in_rect(act_x, act_y, BTN_HUD_MUTE)) {
                    g->muted ^= 1;
                    push_sfx(g, SFX_BLIP);
                    break;
                }
                if (pt_in_rect(act_x, act_y, BTN_HUD_AMMO)) {
                    start_reload(g);
                    break;
                }
                handle_shot(g, act_x, act_y, act_pad);
            }

            if (g->mode == MODE_BLITZ) {
                if (g->blitz_timer > 0) {
                    g->blitz_timer--;
                    uint8_t sec = (uint8_t)((g->blitz_timer + 59) / 60);
                    if (sec != g->blitz_last_sec) {
                        g->blitz_last_sec = sec;
                        if (sec > 0 && sec <= 10) push_sfx(g, SFX_TIMER_TICK);
                        /* Cycle through the 4 Mt. Hood locations every 15 seconds! */
                        if (sec == 45 || sec == 30 || sec == 15) {
                            g->cur_loc = (LocationId)((g->cur_loc + 1) % NUM_TOUR_LOCATIONS);
                            g->loc_changed = 1;
                        }
                    }
                }
                if (g->blitz_timer == 0) {
                    update_high_score(g);
                    push_sfx(g, (g->score >= 25000u) ? SFX_PERFECT : SFX_CLEAR);
                    g->state = ST_GAMEOVER;
                    g->state_timer = 185;
                    g->popup_y = 126;
                    break;
                }
            }

            update_entities(g);
            break;

        case ST_WAVE_END: {
            int max_waves = g->two_squatch ? 5 : 10;
            if (g->state_timer > 54) {
                if (g->popup_y > 124) g->popup_y -= 2;
            } else if (g->state_timer < 18) {
                if (g->popup_y < 178) g->popup_y += 2;
            }
            if (g->state_timer > 0) g->state_timer--;
            else {
                g->wave_idx++;
                if (g->wave_idx < max_waves) {
                    spawn_wave(g);
                } else {
                    g->state = ST_ROUND_END;
                    g->state_timer = 135;
                    if (g->round_hits >= g->round_quota) {
                        if (g->round_hits == 10) {
                            g->score += 10000;
                            update_high_score(g);
                            push_sfx(g, SFX_PERFECT);
                        } else {
                            push_sfx(g, SFX_CLEAR);
                        }
                    } else {
                        push_sfx(g, SFX_GAMEOVER);
                    }
                }
            }
            break;
        }

        case ST_ROUND_END:
            if (g->state_timer > 0) g->state_timer--;
            if (g->state_timer == 0 || (g->state_timer < 95 && act_fire)) {
                if (g->round_hits >= g->round_quota) {
                    /* After clearing every 4th Tour round (Round 4, 9, 14...), launch Summit Ridge Boss Finale! */
                    if ((g->round_num % 5) == 4) {
                        g->round_num++;
                        if (g->round_num > 99) g->round_num = 99;
                        enter_boss_finale(g);
                    } else {
                        g->round_num++;
                        if (g->round_num > 99) g->round_num = 99;
                        g->cur_loc = (LocationId)((g->cur_loc + 1) % NUM_TOUR_LOCATIONS);
                        g->loc_changed = 1;
                        g->state = ST_ROUND_INIT;
                        g->state_timer = 0;
                    }
                } else {
                    g->state = ST_GAMEOVER;
                    g->state_timer = 160;
                    g->popup_y = 126;
                }
            }
            break;

        case ST_BOSS_INTRO:
            if (g->state_timer > 0) g->state_timer--;
            if (g->state_timer == 0 || (g->state_timer < 80 && (act_fire || act_pause))) {
                g->state = ST_BOSS_PLAY;
            }
            break;

        case ST_BOSS_PLAY:
            if (act_pause) {
                g->paused = 1;
                push_sfx(g, SFX_BLIP);
                break;
            }
            if (act_reload) {
                start_reload(g);
            }
            if (act_fire) {
                if (pt_in_rect(act_x, act_y, BTN_HUD_PAUSE)) {
                    g->paused = 1;
                    push_sfx(g, SFX_BLIP);
                    break;
                }
                if (pt_in_rect(act_x, act_y, BTN_HUD_MUTE)) {
                    g->muted ^= 1;
                    push_sfx(g, SFX_BLIP);
                    break;
                }
                if (pt_in_rect(act_x, act_y, BTN_HUD_AMMO)) {
                    start_reload(g);
                    break;
                }
                handle_boss_shot(g, act_x, act_y, act_pad);
                if (g->state != ST_BOSS_PLAY) break;
            }
            update_boss(g);
            break;

        case ST_BOSS_VICTORY:
            if (g->state_timer > 0) g->state_timer--;
            if (g->state_timer == 0 || (g->state_timer < 115 && (act_fire || act_pause))) {
                if (g->mode == MODE_BOSS) {
                    enter_title(g);
                } else {
                    g->round_num++;
                    if (g->round_num > 99) g->round_num = 99;
                    g->cur_loc = LOC_TRILLIUM;
                    g->loc_changed = 1;
                    g->state = ST_ROUND_INIT;
                    g->state_timer = 0;
                }
            }
            break;

        case ST_GAMEOVER:
            if (g->state_timer > 0) g->state_timer--;
            if (g->state_timer == 0 || (g->state_timer < 110 && (act_fire || act_pause))) {
                enter_title(g);
            }
            break;
    }
}
