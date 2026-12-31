#include "game.h"
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Shared UI Button Rectangles (logical 427x240)
 * ============================================================================ */

const Rect BTN_TITLE_1SQ  = {  52, 166, 152, 26 };
const Rect BTN_TITLE_2SQ  = { 223, 166, 152, 26 };
const Rect BTN_TITLE_LOC  = {  52, 198, 224, 24 };
const Rect BTN_TITLE_MUTE = { 286, 198,  89, 24 };

const Rect BTN_LOC_CARD[NUM_LOCATIONS] = {
    {  26,  48, 180, 74 }, /* Trillium Lake */
    { 221,  48, 180, 74 }, /* Timberline Lodge */
    {  26, 132, 180, 74 }, /* Ramona Falls */
    { 221, 132, 180, 74 }, /* Lost Lake Camp */
};
const Rect BTN_LOC_BACK = { 163, 212, 100, 22 };

const Rect BTN_HUD_AMMO  = {   6, 196,  92, 40 };
const Rect BTN_HUD_PAUSE = { 342,   6,  38, 18 };
const Rect BTN_HUD_MUTE  = { 384,   6,  37, 18 };

const Rect BTN_PAUSE_RESUME = { 133,  92, 161, 26 };
const Rect BTN_PAUSE_MUTE   = { 133, 126, 161, 26 };
const Rect BTN_PAUSE_TITLE  = { 133, 160, 161, 26 };

/* Sprite logical dimensions (w=28, h=38) + generous touch padding (+6 logical = +12 DRC px!) */
#define ENT_W 28
#define ENT_H 38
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
            strncpy(g->popups[i].text, txt, sizeof(g->popups[i].text) - 1);
            g->popups[i].text[sizeof(g->popups[i].text) - 1] = '\0';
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
    uint32_t *hi = g->two_squatch ? &g->save.hi_2sq : &g->save.hi_1sq;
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
    g->reload_timer = 0;
    g->empty_flash = 0;
    g->title_sq_x = 56;
    g->title_sq_dir = 0;
    g->title_sq_pause = 0;
    g->hover_btn = 0xFF;
    memset(g->ents, 0, sizeof(g->ents));
    memset(g->popups, 0, sizeof(g->popups));
    memset(g->ripples, 0, sizeof(g->ripples));
}

static void start_game(Game *g, LocationId loc, uint8_t two_sq) {
    g->two_squatch = two_sq;
    g->cur_loc = loc;
    g->loc_changed = 1;
    g->round_num = 1;
    g->score = 0;
    g->streak = 0;
    g->max_streak = 0;
    g->ammo = MAG_SIZE;
    g->reload_timer = 0;
    g->empty_flash = 0;
    g->paused = 0;
    g->music_track = 0;
    g->sky_warn = 0;
    g->state = ST_ROUND_INIT;
    g->state_timer = 0;
    memset(g->parts, 0, sizeof(g->parts));
    memset(g->popups, 0, sizeof(g->popups));
    memset(g->ripples, 0, sizeof(g->ripples));
}

static int16_t ground_y_for_loc(LocationId loc) {
    switch (loc) {
        case LOC_TRILLIUM:   return 146;
        case LOC_TIMBERLINE: return 148;
        case LOC_RAMONA:     return 148;
        case LOC_LOSTLAKE:   return 148;
        default:             return 148;
    }
}

static void spawn_wave(Game *g) {
    int i;
    int sq_count = g->two_squatch ? 2 : 1;
    int base_slot = g->two_squatch ? (g->wave_idx * 2) : g->wave_idx;
    int speed = 1 + (g->round_num >= 2 ? 1 : 0) + (g->round_num >= 5 ? 1 : 0);
    int16_t gy = ground_y_for_loc(g->cur_loc);

    memset(g->ents, 0, sizeof(g->ents));
    g->sky_warn = 0;
    g->decoy_hit_wave = 0;

    /* Spawn 1 or 2 Sasquatches */
    for (i = 0; i < sq_count; i++) {
        Entity *e = &g->ents[i];
        uint32_t r = rng_next(g);
        e->active = 1;
        e->slot_idx = (uint8_t)(base_slot + i);

        /* Rare Golden 'Squatch (~10% chance), Alpine Silverback more common at Timberline */
        if ((r % 10) == 0) {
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
        e->timer = (uint16_t)((g->round_num >= 5) ? 210 : (300 - g->round_num * 16));
        if (e->kind == ENT_GOLDEN) e->timer = 170;
        e->sub_timer = 26;
    }

    /* ~50% chance of spawning a friendly decoy (Oregon hiker or black bear!) */
    if ((rng_next(g) & 1) == 0 || g->wave_idx == 1 || g->wave_idx == 4) {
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
        d->timer = 280;
        d->sub_timer = 28;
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
            /* True peek-a-boo cover occlusion: if entity is peeking/hidden and tap hit cover, block! */
            if (tapped_cover && e->y + ENT_H / 2 > (int)e->cover_slot + 10) {
                continue;
            }
            /* Check if top/head region is exposed above cover */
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
            e->sub_timer = 32;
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
            e->sub_timer = 24;
            if (e->slot_idx < 10) g->hits_arr[e->slot_idx] = 1;
            g->round_hits++;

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
        if (g->cur_loc == LOC_TIMBERLINE) {
            spawn_burst(g, tx, ty, 0xFFFFFFFFu, 0xC8ECFFFFu, 8);
        } else if (g->cur_loc == LOC_RAMONA) {
            spawn_burst(g, tx, ty, 0xC8F4FFFFu, 0x70D488FFu, 8);
        } else {
            spawn_burst(g, tx, ty, 0x9EDB66FFu, 0xD8A86AFFu, 7);
        }
        /* Don't break streak on harmless cover tap? Wait: classic Duck Hunt breaks streak on miss */
        g->streak = 0;
    }

    if (g->ammo == 0) {
        g->empty_flash = 70;
    }
}

/* ============================================================================
 * Initialization & Per-Frame Step
 * ============================================================================ */

void game_init(Game *g, const SaveData *loaded_save) {
    memset(g, 0, sizeof(*g));
    g->rng = 0x5A3D91C7u;
    g->save.magic = SAVE_MAGIC;
    if (loaded_save && loaded_save->magic == SAVE_MAGIC) {
        g->save = *loaded_save;
    }
    g->input_mode = INPUT_TOUCH;
    g->cur_loc = LOC_TRILLIUM;
    g->loc_changed = 1;
    g->ammo = MAG_SIZE;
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

                /* Gentle vertical stroll/bob along clearing */
                if ((e->anim & 3) == 0) {
                    e->y += e->vy;
                    if (e->y < 86) { e->y = 86; e->vy = 1; }
                    if (e->y > gy - 6) { e->y = (int16_t)(gy - 6); e->vy = -1; }
                }

                if (e->sub_timer > 0) e->sub_timer--;
                else {
                    uint32_t r = rng_next(g);
                    if (!is_decoy && (r % 5) == 0) {
                        /* True peek-a-boo duck behind foreground cover! (Shielded from hits!) */
                        e->state = SQ_PEEK;
                        e->sub_timer = (uint16_t)rng_range(g, 32, 54);
                    } else if (!is_decoy && (r & 3) == 0) {
                        /* Classic Patterson-Gimlin look-back pose! */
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
                /* Duck down into cover so bushes hide & shield the Sasquatch! */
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
        /* Tapping anywhere on GamePad while in Wii Remote mode snaps back to Touch Mode cleanly! */
        if (in->pressed) {
            g->input_mode = INPUT_TOUCH;
            g->touch_debounce = 8;
            g->aim_visible = 0;
            push_sfx(g, SFX_BLIP);
            /* Consume wake-up tap so we never fire a stray shot on mode switch */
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
            g->touch_debounce = 5; /* ~83ms debounce */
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
            /* Strolling Sasquatch demo behind title buttons */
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
                else if (pt_in_rect(in->wii_x, in->wii_y, BTN_TITLE_LOC)) g->hover_btn = 2;
                else if (pt_in_rect(in->wii_x, in->wii_y, BTN_TITLE_MUTE)) g->hover_btn = 3;
            }

            if (act_fire) {
                spawn_ripple(g, act_x, act_y, 1);
                if (pt_in_rect(act_x, act_y, BTN_TITLE_1SQ)) {
                    push_sfx(g, SFX_BLIP);
                    start_game(g, LOC_TRILLIUM, 0);
                } else if (pt_in_rect(act_x, act_y, BTN_TITLE_2SQ)) {
                    push_sfx(g, SFX_BLIP);
                    start_game(g, LOC_TRILLIUM, 1);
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
                for (i = 0; i < NUM_LOCATIONS; i++) {
                    if (pt_in_rect(in->wii_x, in->wii_y, BTN_LOC_CARD[i])) g->hover_btn = (uint8_t)i;
                }
                if (pt_in_rect(in->wii_x, in->wii_y, BTN_LOC_BACK)) g->hover_btn = 4;
            }
            if (act_fire) {
                int i;
                spawn_ripple(g, act_x, act_y, 1);
                for (i = 0; i < NUM_LOCATIONS; i++) {
                    if (pt_in_rect(act_x, act_y, BTN_LOC_CARD[i])) {
                        push_sfx(g, SFX_BLIP);
                        start_game(g, (LocationId)i, g->two_squatch);
                        return;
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
                g->state_timer = 110;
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
                    g->round_num++;
                    if (g->round_num > 99) g->round_num = 99;
                    g->cur_loc = (LocationId)((g->cur_loc + 1) % NUM_LOCATIONS);
                    g->loc_changed = 1;
                    g->state = ST_ROUND_INIT;
                    g->state_timer = 0;
                } else {
                    g->state = ST_GAMEOVER;
                    g->state_timer = 160;
                    g->popup_y = 126;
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
