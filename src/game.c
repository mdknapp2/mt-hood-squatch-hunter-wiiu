#include "game.h"
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Shared UI Button Rectangles (logical 427x240, zero overlaps)
 * ============================================================================ */

const Rect BTN_TITLE_P1     = { 103, 144, 106, 21 };
const Rect BTN_TITLE_P2     = { 218, 144, 106, 21 };
const Rect BTN_TITLE_1SQ    = {  44, 169, 164, 22 };
const Rect BTN_TITLE_2SQ    = { 219, 169, 164, 22 };
const Rect BTN_TITLE_BLITZ  = {  44, 195, 114, 21 };
const Rect BTN_TITLE_LOC    = { 165, 195, 126, 21 };
const Rect BTN_TITLE_LOC_2P = {  44, 195, 247, 21 };
const Rect BTN_TITLE_MUTE   = { 298, 195,  85, 21 };

const Rect BTN_LOC_CARD[NUM_TOUR_LOCATIONS] = {
    {  14,  47, 128, 48 }, /* Mt. Hood Resort (Welches Golf) */
    { 149,  47, 128, 48 }, /* Trillium Lake */
    { 284,  47, 129, 48 }, /* Timberline Lodge */
    {  14, 100, 196, 48 }, /* Ramona Falls */
    { 217, 100, 196, 48 }, /* Lost Lake Camp */
};
const Rect BTN_LOC_PUB26   = {  14, 153, 128, 34 };
const Rect BTN_LOC_CHARLIE = { 149, 153, 128, 34 };
const Rect BTN_LOC_BERRY   = { 284, 153, 129, 34 };
const Rect BTN_LOC_SUMMIT  = {  14, 193, 294, 32 };
const Rect BTN_LOC_BACK    = { 315, 193,  98, 32 };

const Rect BTN_HUD_AMMO    = {   6, 196,  92, 40 };
const Rect BTN_HUD_AMMO_2P = {   4, 195, 128, 42 };
const Rect BTN_HUD_PAUSE   = { 342,   6,  38, 18 };
const Rect BTN_HUD_MUTE    = { 384,   6,  37, 18 };

const Rect BTN_PAUSE_RESUME = { 133,  92, 161, 26 };
const Rect BTN_PAUSE_MUTE   = { 133, 126, 161, 26 };
const Rect BTN_PAUSE_TITLE  = { 133, 160, 161, 26 };

const Rect BTN_DRC_SWITCH_P1 = {  76, 194, 275, 28 };

/* Sprite logical dimensions (w=28, h=38) + generous touch padding (+6 logical = +12 DRC px!) */
#define ENT_W  28
#define ENT_H  38
#define BOSS_W 44
#define BOSS_H 56
#define HIT_PAD_TOUCH 6
#define HIT_PAD_WII   5

#define COL_P1_POPUP 0xFFE066FFu
#define COL_P2_POPUP 0x5CE6FFFFu

/* Per-frame resolved input for one player */
typedef struct {
    uint8_t fire;
    int16_t x, y;
    int     pad;
    uint8_t reload;
    uint8_t pause;
} PlayerAct;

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

static void add_rumble(Game *g, int pid, uint8_t frames) {
    if (g->num_players == 1) {
        if (g->input_mode == INPUT_TOUCH) {
            if (frames > g->rumble_drc) g->rumble_drc = frames;
        } else {
            if (frames > g->rumble_wii[0]) g->rumble_wii[0] = frames;
        }
    } else if (g->p2_setup == P2_SETUP_DUAL_WIIMOTE) {
        int ch = (pid == 0) ? 0 : 1;
        if (frames > g->rumble_wii[ch]) g->rumble_wii[ch] = frames;
    } else {
        if (pid == 0) {
            if (frames > g->rumble_drc) g->rumble_drc = frames;
        } else {
            int ch = g->p2_wii_chan ? 1 : 0;
            if (frames > g->rumble_wii[ch]) g->rumble_wii[ch] = frames;
        }
    }
}

static void add_rumble_all(Game *g, uint8_t frames) {
    add_rumble(g, 0, frames);
    if (g->num_players == 2) add_rumble(g, 1, frames);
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

static void spawn_ripple(Game *g, int16_t x, int16_t y, uint8_t hit, uint8_t owner) {
    int i;
    for (i = 0; i < MAX_RIPPLES; i++) {
        if (!g->ripples[i].active) {
            g->ripples[i].active = 1;
            g->ripples[i].x = x;
            g->ripples[i].y = y;
            g->ripples[i].age = 0;
            g->ripples[i].hit = hit;
            g->ripples[i].owner = owner;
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

static void update_high_score(Game *g, int pid) {
    /* Only record solo high scores so 2P double firepower doesn't skew 1P records */
    if (g->num_players != 1 || pid != 0) return;
    if (g->mode == MODE_BONUS_PUB26 || g->mode == MODE_BONUS_CHARLIE || g->mode == MODE_BONUS_BERRY) return;
    uint32_t *hi;
    if (g->mode == MODE_BLITZ) {
        hi = &g->save.hi_blitz;
    } else if (g->two_squatch) {
        hi = &g->save.hi_2sq;
    } else {
        hi = &g->save.hi_1sq;
    }
    if (g->p[0].score > *hi) {
        *hi = g->p[0].score;
        g->save_dirty = 1;
    }
}

static void reset_players(Game *g) {
    int i;
    for (i = 0; i < 2; i++) {
        int16_t ax = g->p[i].aim_x;
        int16_t ay = g->p[i].aim_y;
        uint8_t av = g->p[i].aim_visible;
        memset(&g->p[i], 0, sizeof(g->p[i]));
        g->p[i].ammo = MAG_SIZE;
        g->p[i].aim_x = ax;
        g->p[i].aim_y = ay;
        g->p[i].aim_visible = av;
    }
}

static void start_reload(Game *g, int pid) {
    PlayerState *pl = &g->p[pid];
    if (pl->reload_timer > 0) return;
    if (pl->ammo >= MAG_SIZE) return;
    pl->reload_timer = RELOAD_FRAMES;
    pl->empty_flash = 0;
    push_sfx(g, SFX_RELOAD);
    add_rumble(g, pid, 5);
}

static void enter_title(Game *g) {
    g->state = ST_TITLE;
    g->paused = 0;
    g->music_track = 1;
    g->sky_warn = 0;
    g->hurt_flash = 0;
    g->p2_prefer_gamepad = 0;
    g->p[0].reload_timer = 0;
    g->p[0].empty_flash = 0;
    g->p[1].reload_timer = 0;
    g->p[1].empty_flash = 0;
    g->title_sq_x = 56;
    g->title_sq_dir = 0;
    g->title_sq_pause = 0;
    g->hover_btn = 0xFF;
    memset(g->ents, 0, sizeof(g->ents));
    memset(g->snowballs, 0, sizeof(g->snowballs));
    memset(g->bonuses, 0, sizeof(g->bonuses));
    memset(g->heist, 0, sizeof(g->heist));
    g->bonus_cd = 0;
    g->bonus_just_unlocked = 0;
    memset(g->popups, 0, sizeof(g->popups));
    memset(g->ripples, 0, sizeof(g->ripples));
}

static void enter_story(Game *g, StoryId sid) {
    g->story_id = (uint8_t)sid;
    g->story_guard = 12;
    g->state = ST_STORY;
    g->state_timer = 480; /* Auto-advance after 8 seconds if player doesn't tap */
    g->sky_warn = 0;
    g->hurt_flash = 0;
    memset(g->ents, 0, sizeof(g->ents));
    memset(g->snowballs, 0, sizeof(g->snowballs));
    memset(g->bonuses, 0, sizeof(g->bonuses));
    memset(g->heist, 0, sizeof(g->heist));
    memset(g->ripples, 0, sizeof(g->ripples));
    memset(g->popups, 0, sizeof(g->popups));

    if (sid == STORY_PUB26 || sid == STORY_CHARLIES || sid == STORY_BERRY) {
        g->music_track = 3;
    } else if (sid == STORY_SUMMIT) {
        g->music_track = 2;
    } else if (sid == STORY_INTRO || sid == STORY_ENDING) {
        g->music_track = 1;
    } else {
        g->music_track = 0;
    }
    push_sfx(g, SFX_BLIP);
}

static void enter_getaway_cutscene(Game *g) {
    g->state = ST_CUTSCENE;
    g->cur_loc = LOC_RESORT;
    g->loc_changed = 1;
    g->cut_timer = 0;
    g->cut_guard = 25;
    g->music_track = 3;
    g->sky_warn = 0;
    g->hurt_flash = 0;
    memset(g->ents, 0, sizeof(g->ents));
    memset(g->snowballs, 0, sizeof(g->snowballs));
    memset(g->bonuses, 0, sizeof(g->bonuses));
    memset(g->heist, 0, sizeof(g->heist));
    memset(g->parts, 0, sizeof(g->parts));
    memset(g->ripples, 0, sizeof(g->ripples));
    memset(g->popups, 0, sizeof(g->popups));
}

static void enter_bonus_stage(Game *g, uint8_t stage_id) {
    int i;
    g->bonus_stage_id = stage_id;
    if (stage_id == BONUS_STAGE_PUB26) g->cur_loc = LOC_PUB26;
    else if (stage_id == BONUS_STAGE_CHARLIE) g->cur_loc = LOC_CHARLIES;
    else g->cur_loc = LOC_RAMONA;
    g->loc_changed = 1;
    g->bonus_timer = BONUS_STAGE_FRAMES;
    g->bonus_last_sec = 20;
    g->bonus_saved = 0;
    g->bonus_missed = 0;
    g->bonus_spawn_cd = 18;
    g->bonus_just_unlocked = 0;
    g->sky_warn = 0;
    g->hurt_flash = 0;
    g->music_track = 3;
    for (i = 0; i < 2; i++) {
        g->p[i].ammo = MAG_SIZE;
        g->p[i].reload_timer = 0;
        g->p[i].empty_flash = 0;
    }
    memset(g->ents, 0, sizeof(g->ents));
    memset(g->snowballs, 0, sizeof(g->snowballs));
    memset(g->bonuses, 0, sizeof(g->bonuses));
    memset(g->heist, 0, sizeof(g->heist));
    memset(g->parts, 0, sizeof(g->parts));
    memset(g->popups, 0, sizeof(g->popups));
    memset(g->ripples, 0, sizeof(g->ripples));

    g->state = ST_BONUS_PLAY;
    push_sfx(g, SFX_CLEAR);
}

static void enter_boss_finale(Game *g) {
    int i;
    int is_2p = (g->num_players == 2);
    uint8_t max_hp = is_2p ? BOSS_MAX_HP_2P : BOSS_MAX_HP;

    g->cur_loc = LOC_SUMMIT;
    g->loc_changed = 1;
    for (i = 0; i < 2; i++) {
        g->p[i].ammo = MAG_SIZE;
        g->p[i].reload_timer = 0;
        g->p[i].empty_flash = 0;
    }
    g->sky_warn = 0;
    g->hurt_flash = 0;
    g->player_hp = PLAYER_MAX_HP;
    g->boss_just_unlocked = 0;
    g->music_track = 2;

    memset(g->ents, 0, sizeof(g->ents));
    memset(g->snowballs, 0, sizeof(g->snowballs));
    memset(g->bonuses, 0, sizeof(g->bonuses));
    memset(g->heist, 0, sizeof(g->heist));
    g->bonus_cd = 150;
    memset(g->parts, 0, sizeof(g->parts));
    memset(g->popups, 0, sizeof(g->popups));
    memset(g->ripples, 0, sizeof(g->ripples));

    memset(&g->boss, 0, sizeof(g->boss));
    g->boss.x = (FB_W - BOSS_W) / 2;
    g->boss.y = 92;
    g->boss.vx = 2;
    g->boss.dir = 0;
    g->boss.hp = max_hp;
    g->boss.max_hp = max_hp;
    g->boss.state = BOSS_ST_ROAM;
    g->boss.timer = 75;
    g->boss.throw_cd = is_2p ? 56 : 68;

    g->state = ST_BOSS_INTRO;
    g->state_timer = 115;
    push_sfx(g, SFX_BOSS_ROAR);
    add_rumble_all(g, 14);
}

static void start_game(Game *g, LocationId loc, GameMode mode) {
    g->mode = mode;
    if (g->num_players == 2 && mode == MODE_TOUR_1SQ) {
        g->mode = MODE_TOUR_2SQ;
    }
    g->two_squatch = (g->num_players == 2 || g->mode == MODE_TOUR_2SQ || g->mode == MODE_BLITZ) ? 1 : 0;
    g->cur_loc = (loc < NUM_TOUR_LOCATIONS) ? loc : LOC_RESORT;
    g->loc_changed = 1;
    g->round_num = (loc < NUM_TOUR_LOCATIONS) ? (uint8_t)(loc + 1) : 1;
    reset_players(g);
    g->hurt_flash = 0;
    g->paused = 0;
    g->music_track = 0;
    g->sky_warn = 0;
    g->blitz_timer = BLITZ_FRAMES;
    g->blitz_last_sec = 60;
    g->player_hp = PLAYER_MAX_HP;
    g->bonus_just_unlocked = 0;
    g->boss_just_unlocked = 0;
    memset(g->snowballs, 0, sizeof(g->snowballs));
    memset(g->bonuses, 0, sizeof(g->bonuses));
    memset(g->heist, 0, sizeof(g->heist));
    g->bonus_cd = 120;
    memset(g->parts, 0, sizeof(g->parts));
    memset(g->popups, 0, sizeof(g->popups));
    memset(g->ripples, 0, sizeof(g->ripples));

    if (g->mode == MODE_BOSS) {
        enter_boss_finale(g);
    } else if (g->mode == MODE_BONUS_PUB26) {
        enter_bonus_stage(g, BONUS_STAGE_PUB26);
    } else if (g->mode == MODE_BONUS_CHARLIE) {
        enter_bonus_stage(g, BONUS_STAGE_CHARLIE);
    } else if (g->mode == MODE_BONUS_BERRY) {
        enter_bonus_stage(g, BONUS_STAGE_BERRY);
    } else if ((g->mode == MODE_TOUR_1SQ || g->mode == MODE_TOUR_2SQ) && loc == LOC_RESORT) {
        enter_story(g, STORY_INTRO);
    } else {
        g->state = ST_ROUND_INIT;
        g->state_timer = 0;
    }
}

static int16_t ground_y_for_loc(LocationId loc) {
    switch (loc) {
        case LOC_RESORT:     return 148;
        case LOC_TRILLIUM:   return 146;
        case LOC_TIMBERLINE: return 148;
        case LOC_RAMONA:     return 148;
        case LOC_LOSTLAKE:   return 148;
        case LOC_SUMMIT:     return 148;
        case LOC_CHARLIES:   return 144;
        case LOC_PUB26:      return 144;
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

    /* Friendly decoy (~50% in Tour, ~40% in 1P Blitz / ~60% in 2P Blitz VS!) */
    int spawn_decoy = (!is_blitz && ((rng_next(g) & 1) == 0 || g->wave_idx == 1 || g->wave_idx == 4)) ||
                      (is_blitz && (rng_next(g) % 5) < (g->num_players == 2 ? 3 : 2));
    if (spawn_decoy) {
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

/* ============================================================================
 * Live Bonus Targets (Tour, 60s Blitz, and Summit Ridge Boss Finale)
 * ============================================================================ */

static void spawn_bonus(Game *g) {
    int i, slot = -1;
    int has_medkit = 0;
    int has_clock = 0;
    int low_ammo = (g->p[0].ammo <= 3 || (g->num_players == 2 && g->p[1].ammo <= 3));
    uint32_t r;
    BonusKind kind;

    for (i = 0; i < MAX_BONUSES; i++) {
        if (!g->bonuses[i].active) {
            if (slot < 0) slot = i;
        } else {
            if (g->bonuses[i].kind == BONUS_MEDKIT) has_medkit = 1;
            if (g->bonuses[i].kind == BONUS_CLOCK) has_clock = 1;
        }
    }
    if (slot < 0) return;

    r = rng_next(g) % 100u;
    if (g->state == ST_BOSS_PLAY) {
        if (g->player_hp < PLAYER_MAX_HP && !has_medkit && r < 45u) {
            kind = BONUS_MEDKIT;
        } else if (r < 82u) {
            kind = BONUS_AMMO;
        } else {
            kind = BONUS_UFO;
        }
    } else if (g->mode == MODE_BLITZ) {
        if (!has_clock && r < 32u) {
            kind = BONUS_CLOCK;
        } else if (r < (low_ammo ? 68u : 58u)) {
            kind = BONUS_AMMO;
        } else if (r < 84u) {
            kind = BONUS_PINECONE;
        } else {
            kind = BONUS_UFO;
        }
    } else {
        if (r < 48u) {
            kind = BONUS_PINECONE;
        } else if (r < (low_ammo ? 88u : 82u)) {
            kind = BONUS_AMMO;
        } else {
            kind = BONUS_UFO;
        }
    }

    BonusTarget *b = &g->bonuses[slot];
    memset(b, 0, sizeof(*b));
    b->kind = (uint8_t)kind;

    switch (kind) {
        case BONUS_PINECONE:
            b->w = 18;
            b->h = 18;
            b->dir = (uint8_t)(rng_next(g) & 1u);
            b->fx = b->dir ? (float)rng_range(g, 280, 358) : (float)rng_range(g, 52, 130);
            b->fy = (float)ground_y_for_loc(g->cur_loc);
            b->vx = (b->dir ? -1.0f : 1.0f) * (1.6f + (float)(rng_next(g) % 7u) * 0.1f);
            b->vy = -3.6f;
            b->gravity = 0.062f;
            break;

        case BONUS_AMMO:
            b->w = 20;
            b->h = 24;
            b->fx = (float)rng_range(g, 48, FB_W - 68);
            b->fy = -24.0f;
            b->vx = 0.0f;
            b->vy = 0.75f;
            b->gravity = 0.0f;
            b->dir = 0;
            break;

        case BONUS_MEDKIT:
            b->w = 20;
            b->h = 24;
            b->fx = (float)rng_range(g, 56, FB_W - 76);
            b->fy = -24.0f;
            b->vx = 0.0f;
            b->vy = 0.70f;
            b->gravity = 0.0f;
            b->dir = 0;
            break;

        case BONUS_CLOCK:
            b->w = 18;
            b->h = 20;
            b->dir = (uint8_t)(rng_next(g) & 1u);
            b->fx = b->dir ? (float)FB_W : -18.0f;
            b->fy = (float)rng_range(g, 34, 78);
            b->vx = b->dir ? -2.4f : 2.4f;
            b->vy = 0.0f;
            b->gravity = 0.0f;
            break;

        case BONUS_UFO:
            b->w = 26;
            b->h = 14;
            b->dir = (uint8_t)(rng_next(g) & 1u);
            b->fx = b->dir ? (float)FB_W : -26.0f;
            b->fy = (float)rng_range(g, 32, 62);
            b->vx = b->dir ? -3.0f : 3.0f;
            b->vy = 0.0f;
            b->gravity = 0.0f;
            break;
    }

    b->x = (int16_t)b->fx;
    b->y = (int16_t)b->fy;
    b->age = 0;
    b->active = 1;
}

static void update_bonuses(Game *g) {
    int i;
    int active_cnt = 0;

    for (i = 0; i < MAX_BONUSES; i++) {
        BonusTarget *b = &g->bonuses[i];
        if (!b->active) continue;

        b->age++;
        b->fx += b->vx;
        b->fy += b->vy;
        b->vy += b->gravity;

        if (b->kind == BONUS_AMMO || b->kind == BONUS_MEDKIT) {
            b->fx += ((b->age & 63u) < 32u) ? 0.35f : -0.35f;
        } else if (b->kind == BONUS_CLOCK) {
            b->fy += ((b->age & 31u) < 16u) ? 0.35f : -0.35f;
        } else if (b->kind == BONUS_UFO) {
            b->fy += ((b->age & 23u) < 12u) ? 0.45f : -0.45f;
        }

        b->x = (int16_t)b->fx;
        b->y = (int16_t)b->fy;

        if (b->kind == BONUS_PINECONE) {
            if (b->y > HUD_Y + 8 || b->x < -32 || b->x > FB_W + 32) {
                b->active = 0;
            }
        } else if (b->kind == BONUS_AMMO || b->kind == BONUS_MEDKIT) {
            if (b->y > HUD_Y - 6) {
                b->active = 0;
            }
        } else {
            if (b->x < -36 || b->x > FB_W + 12) {
                b->active = 0;
            }
        }

        if (b->active) active_cnt++;
    }

    if (g->bonus_cd > 0) {
        g->bonus_cd--;
    } else {
        int cap = (g->mode == MODE_BLITZ) ? 2 : 1;
        if (active_cnt < cap) {
            spawn_bonus(g);
        }
        if (g->state == ST_BOSS_PLAY) {
            g->bonus_cd = (uint16_t)rng_range(g, 240, 360);
        } else if (g->mode == MODE_BLITZ) {
            g->bonus_cd = (uint16_t)rng_range(g, 160, 260);
        } else {
            g->bonus_cd = (uint16_t)rng_range(g, 190, 310);
        }
    }
}

static int try_hit_bonus(Game *g, int pid, int16_t tx, int16_t ty, int pad) {
    PlayerState *pl = &g->p[pid];
    int is_2p = (g->num_players == 2);
    int bp = pad + 2;
    int i;
    int16_t gy = ground_y_for_loc(g->cur_loc);
    int tapped_cover = gfx_is_fg_solid(g->cur_loc, tx, ty);

    for (i = 0; i < MAX_BONUSES; i++) {
        BonusTarget *b = &g->bonuses[i];
        if (!b->active) continue;
        if (tx < b->x - bp || tx > b->x + b->w + bp ||
            ty < b->y - bp || ty > b->y + b->h + bp) {
            continue;
        }
        if (b->kind == BONUS_PINECONE && tapped_cover && b->y + b->h / 2 > (int)gy + 8) {
            continue;
        }

        b->active = 0;
        pl->streak++;
        if (pl->streak > pl->max_streak) pl->max_streak = pl->streak;
        pl->hits++;
        uint8_t mult = game_streak_mult(pl->streak);
        uint32_t pts = 0;
        uint32_t pcol = (pid == 0) ? COL_P1_POPUP : COL_P2_POPUP;
        uint32_t col = 0xFFFFFFFFu;
        char buf[16];

        switch ((BonusKind)b->kind) {
            case BONUS_PINECONE:
                pts = 1500u * mult;
                pl->score += pts;
                push_sfx(g, SFX_BONUS);
                add_rumble(g, pid, 10);
                spawn_burst(g, tx, ty, 0xFFE048FFu, 0xD89030FFu, 16);
                if (is_2p) snprintf(buf, sizeof(buf), "P%d +%u!", pid + 1, (unsigned)pts);
                else snprintf(buf, sizeof(buf), "+%u CONE!", (unsigned)pts);
                col = is_2p ? pcol : 0xFFE048FFu;
                break;

            case BONUS_AMMO:
                pts = 500u * mult;
                pl->score += pts;
                pl->ammo = MAG_SIZE;
                pl->reload_timer = 0;
                pl->empty_flash = 0;
                push_sfx(g, SFX_BONUS);
                add_rumble(g, pid, 10);
                spawn_burst(g, tx, ty, 0x90FF88FFu, 0xFFE066FFu, 16);
                if (is_2p) snprintf(buf, sizeof(buf), "P%d AMMO!", pid + 1);
                else snprintf(buf, sizeof(buf), "FULL AMMO!");
                col = is_2p ? pcol : 0x90FF88FFu;
                break;

            case BONUS_CLOCK: {
                pts = 750u * mult;
                pl->score += pts;
                uint32_t nt = (uint32_t)g->blitz_timer + 300u;
                if (nt > BLITZ_MAX_FRAMES) nt = BLITZ_MAX_FRAMES;
                g->blitz_timer = (uint16_t)nt;
                g->blitz_last_sec = (uint8_t)((g->blitz_timer + 59u) / 60u);
                push_sfx(g, SFX_BONUS);
                add_rumble(g, pid, 10);
                spawn_burst(g, tx, ty, 0x6CEEFFFFu, 0xFFFFFFFFu, 16);
                if (is_2p) snprintf(buf, sizeof(buf), "P%d +5 SEC!", pid + 1);
                else snprintf(buf, sizeof(buf), "+5 SECONDS!");
                col = is_2p ? pcol : 0x6CEEFFFFu;
                break;
            }

            case BONUS_MEDKIT:
                pts = 1000u * mult;
                pl->score += pts;
                if (g->player_hp < PLAYER_MAX_HP) g->player_hp++;
                push_sfx(g, SFX_BONUS);
                add_rumble(g, pid, 11);
                spawn_burst(g, tx, ty, 0xFF6B7BFFu, 0xFFFFFFFFu, 18);
                if (is_2p) snprintf(buf, sizeof(buf), "P%d +1 HP!", pid + 1);
                else snprintf(buf, sizeof(buf), "+1 HEART!");
                col = is_2p ? pcol : 0xFF8899FFu;
                break;

            case BONUS_UFO:
                pts = 3000u * mult;
                pl->score += pts;
                push_sfx(g, SFX_GOLDEN);
                add_rumble(g, pid, 14);
                spawn_burst(g, tx, ty, 0x7CFFE0FFu, 0xFFE048FFu, 26);
                if (is_2p) snprintf(buf, sizeof(buf), "P%d +%u!", pid + 1, (unsigned)pts);
                else snprintf(buf, sizeof(buf), "+%u UFO!", (unsigned)pts);
                col = is_2p ? pcol : 0x7CFFE0FFu;
                break;
        }

        update_high_score(g, pid);
        spawn_ripple(g, tx, ty, 1, (uint8_t)pid);
        spawn_popup(g, (int16_t)(b->x - 8), (int16_t)(b->y - 8), buf, col);
        if (pl->ammo == 0) pl->empty_flash = 70;
        return 1;
    }

    return 0;
}

static void handle_shot(Game *g, int pid, int16_t tx, int16_t ty, int pad) {
    PlayerState *pl = &g->p[pid];
    int is_2p = (g->num_players == 2);
    int i;
    int hit_idx = -1;
    int hit_decoy = 0;

    if (pl->reload_timer > 0) {
        push_sfx(g, SFX_EMPTY);
        return;
    }
    if (pl->ammo == 0) {
        pl->empty_flash = 48;
        push_sfx(g, SFX_EMPTY);
        spawn_ripple(g, tx, ty, 0, (uint8_t)pid);
        return;
    }

    pl->ammo--;
    g->muzzle_flash = 3;
    push_sfx(g, SFX_SHOT);
    add_rumble(g, pid, 5);

    /* Priority: live bonus targets take precedence over decoys/entities */
    if (try_hit_bonus(g, pid, tx, ty, pad)) return;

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
        spawn_ripple(g, tx, ty, 1, (uint8_t)pid);

        if (hit_decoy) {
            char buf[16];
            e->state = SQ_HIT;
            e->sub_timer = 28;
            pl->streak = 0;
            g->decoy_hit_wave = 1;
            if (pl->score >= 500) pl->score -= 500;
            else pl->score = 0;
            push_sfx(g, SFX_DECOY);
            add_rumble(g, pid, 14);
            spawn_burst(g, tx, ty, 0xFF5A5AFFu, 0xFFE066FFu, 14);
            if (is_2p) snprintf(buf, sizeof(buf), "P%d DECOY!", pid + 1);
            else snprintf(buf, sizeof(buf), "-500 DECOY!");
            spawn_popup(g, (int16_t)(e->x - 4), (int16_t)(e->y - 8), buf, 0xFF6B6BFFu);
        } else {
            uint32_t base_pts = (e->kind == ENT_GOLDEN) ? 2000u :
                                (e->kind == ENT_SILVERBACK ? 1000u : 500u);
            uint8_t mult;
            uint32_t pts;
            char buf[16];

            pl->streak++;
            if (pl->streak > pl->max_streak) pl->max_streak = pl->streak;
            mult = game_streak_mult(pl->streak);
            pts = base_pts * mult;
            pl->score += pts;
            pl->hits++;
            update_high_score(g, pid);

            e->state = SQ_HIT;
            e->sub_timer = (g->mode == MODE_BLITZ) ? 14 : 24;
            if (e->slot_idx < 10) g->hits_arr[e->slot_idx] = 1;
            g->round_hits++;

            push_sfx(g, (e->kind == ENT_GOLDEN) ? SFX_GOLDEN : SFX_HIT);
            add_rumble(g, pid, (uint8_t)(e->kind == ENT_GOLDEN ? 14 : 9));

            if (e->kind == ENT_GOLDEN) {
                spawn_burst(g, tx, ty, 0xFFE048FFu, 0xFFFFFFFFu, 20);
            } else if (g->cur_loc == LOC_TIMBERLINE) {
                spawn_burst(g, tx, ty, 0xFFFFFFFFu, 0x99E5FFFFu, 14);
            } else {
                spawn_burst(g, tx, ty, 0x8CE062FFu, 0xFFE066FFu, 14);
            }

            if (is_2p) {
                if (mult > 1) snprintf(buf, sizeof(buf), "P%d +%u!", pid + 1, (unsigned)pts);
                else snprintf(buf, sizeof(buf), "P%d +%u", pid + 1, (unsigned)pts);
            } else {
                if (mult > 1) snprintf(buf, sizeof(buf), "+%u X%u!", (unsigned)pts, (unsigned)mult);
                else snprintf(buf, sizeof(buf), "+%u", (unsigned)pts);
            }
            uint32_t col = is_2p ? (pid == 0 ? COL_P1_POPUP : COL_P2_POPUP)
                                 : ((e->kind == ENT_GOLDEN) ? 0xFFE048FFu : 0xFFFFFFFFu);
            spawn_popup(g, (int16_t)(e->x - 6), (int16_t)(e->y - 10), buf, col);
        }
    } else {
        /* Clean miss: leaf / snow puff at exact tap location! */
        spawn_ripple(g, tx, ty, 0, (uint8_t)pid);
        if (g->cur_loc == LOC_TIMBERLINE || g->cur_loc == LOC_SUMMIT) {
            spawn_burst(g, tx, ty, 0xFFFFFFFFu, 0xC8ECFFFFu, 8);
        } else if (g->cur_loc == LOC_RAMONA) {
            spawn_burst(g, tx, ty, 0xC8F4FFFFu, 0x70D488FFu, 8);
        } else {
            spawn_burst(g, tx, ty, 0x9EDB66FFu, 0xD8A86AFFu, 7);
        }
        pl->streak = 0;
    }

    if (pl->ammo == 0) {
        pl->empty_flash = 70;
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

static void handle_boss_shot(Game *g, int pid, int16_t tx, int16_t ty, int pad) {
    PlayerState *pl = &g->p[pid];
    int is_2p = (g->num_players == 2);
    int i;

    if (pl->reload_timer > 0) {
        push_sfx(g, SFX_EMPTY);
        return;
    }
    if (pl->ammo == 0) {
        pl->empty_flash = 48;
        push_sfx(g, SFX_EMPTY);
        spawn_ripple(g, tx, ty, 0, (uint8_t)pid);
        return;
    }

    pl->ammo--;
    g->muzzle_flash = 3;
    push_sfx(g, SFX_SHOT);
    add_rumble(g, pid, 5);

    /* 1. Priority: shoot incoming snowballs out of the air! */
    for (i = 0; i < MAX_SNOWBALLS; i++) {
        Snowball *sb = &g->snowballs[i];
        if (!sb->active) continue;
        int r = 7 + (int)(sb->z * 14.0f) + pad;
        int dx = tx - (int)sb->x;
        int dy = ty - (int)sb->y;
        if (dx * dx + dy * dy <= r * r) {
            char buf[16];
            sb->active = 0;
            pl->score += 250;
            update_high_score(g, pid);
            spawn_ripple(g, tx, ty, 1, (uint8_t)pid);
            spawn_burst(g, (int16_t)sb->x, (int16_t)sb->y, 0xFFFFFFFFu, 0x99E8FFFFu, 14);
            if (is_2p) snprintf(buf, sizeof(buf), "P%d BLOCK!", pid + 1);
            else snprintf(buf, sizeof(buf), "+250 BLOCK!");
            spawn_popup(g, (int16_t)(sb->x - 14), (int16_t)(sb->y - 8), buf,
                        is_2p ? (pid == 0 ? COL_P1_POPUP : COL_P2_POPUP) : 0xA8F0FFFFu);
            push_sfx(g, SFX_SNOWBALL);
            add_rumble(g, pid, 7);
            if (pl->ammo == 0) pl->empty_flash = 70;
            return;
        }
    }

    /* 2. Live bonus targets take priority over the boss body (snowballs stay highest) */
    if (try_hit_bonus(g, pid, tx, ty, pad)) return;

    /* 3. Check Alpha 'Squatch Boss hit (blocked if ducked behind snow ridge!) */
    Boss *b = &g->boss;
    int tapped_cover = gfx_is_fg_solid(LOC_SUMMIT, tx, ty);
    if (b->state != BOSS_ST_DEFEATED &&
        tx >= b->x - pad && tx <= b->x + BOSS_W + pad &&
        ty >= b->y - pad && ty <= b->y + BOSS_H + pad &&
        !(tapped_cover && b->state == BOSS_ST_DUCK)) {

        char buf[16];
        pl->streak++;
        if (pl->streak > pl->max_streak) pl->max_streak = pl->streak;
        uint8_t mult = game_streak_mult(pl->streak);
        uint32_t pts = 500u * mult;
        pl->score += pts;
        pl->hits++;
        update_high_score(g, pid);

        if (b->hp > 0) b->hp--;
        b->flash = 10;
        spawn_ripple(g, tx, ty, 1, (uint8_t)pid);
        spawn_burst(g, tx, ty, 0xFFFFFFFFu, 0xFFE066FFu, 16);

        if (b->hp == 0) {
            /* BOSS DEFEATED! */
            uint32_t bonus = 15000u + (uint32_t)g->player_hp * 2500u;
            pl->score += bonus;
            update_high_score(g, pid);

            /* Always unlock Summit Ridge on SD save when beaten in 1P OR 2P! */
            if ((g->save.flags & SAVE_FLAG_BOSS_UNLOCKED) == 0) {
                g->save.flags |= SAVE_FLAG_BOSS_UNLOCKED;
                g->save_dirty = 1;
                g->boss_just_unlocked = 1;
            }

            b->state = BOSS_ST_DEFEATED;
            memset(g->snowballs, 0, sizeof(g->snowballs));
            memset(g->bonuses, 0, sizeof(g->bonuses));
            spawn_burst(g, (int16_t)(b->x + BOSS_W / 2), (int16_t)(b->y + BOSS_H / 2), 0xFFE048FFu, 0xFFFFFFFFu, 32);
            if (is_2p) snprintf(buf, sizeof(buf), "P%d KO!", pid + 1);
            else snprintf(buf, sizeof(buf), "+%u BOSS!", (unsigned)bonus);
            spawn_popup(g, (int16_t)(b->x - 4), (int16_t)(b->y - 10), buf,
                        is_2p ? (pid == 0 ? COL_P1_POPUP : COL_P2_POPUP) : 0xFFE048FFu);
            push_sfx(g, SFX_PERFECT);
            add_rumble_all(g, 18);
            g->state = ST_BOSS_VICTORY;
            g->state_timer = 195;
            g->music_track = 0;
        } else {
            uint8_t enrage_hp = is_2p ? 8 : 5;
            if (!b->enraged && b->hp <= enrage_hp) {
                b->enraged = 1;
                push_sfx(g, SFX_BOSS_ROAR);
                spawn_popup(g, (int16_t)(b->x - 6), (int16_t)(b->y - 12), "ENRAGED!", 0xFF6B6BFFu);
            } else {
                push_sfx(g, SFX_BOSS_HIT);
                if (is_2p) snprintf(buf, sizeof(buf), "P%d +%u", pid + 1, (unsigned)pts);
                else if (mult > 1) snprintf(buf, sizeof(buf), "+%u X%u", (unsigned)pts, (unsigned)mult);
                else snprintf(buf, sizeof(buf), "+%u", (unsigned)pts);
                spawn_popup(g, (int16_t)(b->x + 2), (int16_t)(b->y - 10), buf,
                            is_2p ? (pid == 0 ? COL_P1_POPUP : COL_P2_POPUP) : 0xFFFFFFFFu);
            }
            add_rumble(g, pid, 10);
            if (b->state == BOSS_ST_ROAM) {
                b->state = BOSS_ST_STUN;
                b->timer = 14;
            }
        }
    } else {
        spawn_ripple(g, tx, ty, 0, (uint8_t)pid);
        spawn_burst(g, tx, ty, 0xFFFFFFFFu, 0xB8E4FFFFu, 8);
        pl->streak = 0;
    }

    if (pl->ammo == 0) {
        pl->empty_flash = 70;
    }
}

static void update_boss(Game *g) {
    Boss *b = &g->boss;
    int is_2p = (g->num_players == 2);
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
                    if (is_2p) {
                        b->throw_cd = (uint16_t)(b->enraged ? rng_range(g, 40, 68) : rng_range(g, 58, 90));
                    } else {
                        b->throw_cd = (uint16_t)(b->enraged ? rng_range(g, 52, 82) : rng_range(g, 74, 110));
                    }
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
            g->p[0].streak = 0;
            g->p[1].streak = 0;
            push_sfx(g, SFX_PLAYER_HURT);
            add_rumble_all(g, 16);
            spawn_burst(g, (int16_t)sb->x, (int16_t)sb->y, 0xFFFFFFFFu, 0xFF6B6BFFu, 18);
            if (g->player_hp > 0) g->player_hp--;
            if (g->player_hp == 0) {
                memset(g->snowballs, 0, sizeof(g->snowballs));
                memset(g->bonuses, 0, sizeof(g->bonuses));
                g->music_track = 0;
                push_sfx(g, SFX_GAMEOVER);
                g->state = ST_GAMEOVER;
                g->state_timer = 195;
                g->popup_y = 126;
                return;
            }
        }
    }
}

/* ============================================================================
 * Bonus Stage Logic: Charlie's Bar Beer Heist & Huckleberry Clay Shoot
 * ============================================================================ */

static void spawn_heist(Game *g) {
    int i, slot = -1;
    int active_bartender = 0;
    uint32_t r = rng_next(g);

    for (i = 0; i < MAX_HEIST; i++) {
        if (!g->heist[i].active) {
            if (slot < 0) slot = i;
        } else if (g->heist[i].kind == HT_BARTENDER) {
            active_bartender = 1;
        }
    }
    if (slot < 0) return;

    HeistTarget *h = &g->heist[slot];
    memset(h, 0, sizeof(*h));
    h->active = 1;
    h->state = 0;

    int is_pub = (g->bonus_stage_id == BONUS_STAGE_PUB26 || g->bonus_stage_id == BONUS_STAGE_CHARLIE);
    if (is_pub) {
        /* Pub 26 (Welches) & Charlie's Bar (Govt. Camp) Beer Heist */
        uint32_t roll = r % 100u;
        int16_t bar_y = 112;
        if (roll < 16u && !active_bartender) {
            h->kind = HT_BARTENDER;
            h->w = 24; h->h = 34;
            h->dir = (uint8_t)(r & 1u);
            h->fx = (float)rng_range(g, 80, FB_W - 104);
            h->fy = (float)(bar_y + 38);
            h->vx = 0.0f;
            h->vy = -1.8f;
            h->life = 135;
        } else if (roll < 30u) {
            h->kind = (g->bonus_stage_id == BONUS_STAGE_PUB26) ? HT_PIZZA : HT_PRETZEL;
            h->w = 18; h->h = 18;
            h->dir = (uint8_t)(r & 1u);
            h->fx = h->dir ? (float)rng_range(g, 300, 380) : (float)rng_range(g, 36, 110);
            h->fy = (float)(bar_y + 24);
            h->vx = (h->dir ? -1.0f : 1.0f) * (1.8f + (float)(r % 6u) * 0.15f);
            h->vy = -3.7f;
            h->gravity = 0.062f;
            h->life = 220;
        } else if (roll < 48u) {
            h->kind = HT_BEER_GOLD;
            h->w = 28; h->h = 38;
            h->dir = (uint8_t)(r & 1u);
            h->fx = h->dir ? (float)FB_W - 4.0f : -24.0f;
            h->fy = (float)bar_y;
            h->vx = h->dir ? -2.35f : 2.35f;
            h->vy = 0.0f;
            h->life = 260;
        } else {
            h->kind = HT_BEER_SQUATCH;
            h->w = 28; h->h = 38;
            h->dir = (uint8_t)(r & 1u);
            h->fx = h->dir ? (float)FB_W - 4.0f : -24.0f;
            h->fy = (float)(bar_y + (int)(r % 8u));
            h->vx = h->dir ? -(1.45f + (float)(r % 5u) * 0.15f) : (1.45f + (float)(r % 5u) * 0.15f);
            h->vy = 0.0f;
            h->life = 320;
        }
    } else {
        /* Huckleberry Clay Shoot */
        uint32_t roll = r % 100u;
        h->dir = (uint8_t)(r & 1u);
        h->kind = (roll < 28u) ? HT_CLAY_PIE : HT_CLAY_BERRY;
        h->w = (h->kind == HT_CLAY_PIE) ? 22 : 18;
        h->h = 12;
        h->fx = h->dir ? (float)rng_range(g, 290, 385) : (float)rng_range(g, 28, 125);
        h->fy = 158.0f;
        float spd = (h->kind == HT_CLAY_PIE) ? 2.8f : 1.9f;
        h->vx = (h->dir ? -spd : spd) + ((float)((int)(r % 5u) - 2) * 0.18f);
        h->vy = (h->kind == HT_CLAY_PIE) ? -4.1f : -3.7f;
        h->gravity = 0.052f;
        h->life = 240;
    }

    h->x = (int16_t)h->fx;
    h->y = (int16_t)h->fy;
    h->age = 0;
}

static void handle_bonus_shot(Game *g, int pid, int16_t tx, int16_t ty, int pad) {
    PlayerState *pl = &g->p[pid];
    int is_2p = (g->num_players == 2);
    int i, hit_idx = -1, hit_bartender = 0;
    int bp = pad + 4;

    if (pl->reload_timer > 0) {
        push_sfx(g, SFX_EMPTY);
        return;
    }
    if (pl->ammo == 0) {
        pl->empty_flash = 48;
        push_sfx(g, SFX_EMPTY);
        spawn_ripple(g, tx, ty, 0, (uint8_t)pid);
        return;
    }

    pl->ammo--;
    g->muzzle_flash = 3;
    push_sfx(g, SFX_SHOT);
    add_rumble(g, pid, 5);

    /* Priority: airborne bonus targets first! */
    if (try_hit_bonus(g, pid, tx, ty, pad)) return;

    for (i = 0; i < MAX_HEIST; i++) {
        HeistTarget *h = &g->heist[i];
        if (!h->active || h->state != 0) continue;
        if (tx >= h->x - bp && tx <= h->x + h->w + bp &&
            ty >= h->y - bp && ty <= h->y + h->h + bp) {
            hit_idx = i;
            hit_bartender = (h->kind == HT_BARTENDER);
            if (!hit_bartender) break; /* Prefer thieves over staff if overlapping */
        }
    }

    if (hit_idx >= 0) {
        HeistTarget *h = &g->heist[hit_idx];
        char buf[16];
        spawn_ripple(g, tx, ty, 1, (uint8_t)pid);
        h->state = 1;
        h->age = 0;

        if (hit_bartender) {
            pl->streak = 0;
            if (pl->score >= 500) pl->score -= 500;
            else pl->score = 0;
            push_sfx(g, SFX_DECOY);
            add_rumble(g, pid, 14);
            spawn_burst(g, tx, ty, 0xFF5A5AFFu, 0xFFFFFFFFu, 14);
            if (g->bonus_stage_id == BONUS_STAGE_PUB26) {
                if (is_2p) snprintf(buf, sizeof(buf), "P%d SERVER!", pid + 1);
                else snprintf(buf, sizeof(buf), "SERVER! -500");
            } else {
                if (is_2p) snprintf(buf, sizeof(buf), "P%d CHARLIE!", pid + 1);
                else snprintf(buf, sizeof(buf), "CHARLIE! -500");
            }
            spawn_popup(g, (int16_t)(h->x - 8), (int16_t)(h->y - 8), buf, 0xFF6B6BFFu);
        } else {
            uint32_t base = 1000u;
            uint8_t sfx = SFX_BONUS;
            uint32_t bc1 = 0xFFF2A8FFu, bc2 = 0xFFFFFFFFu;
            if (h->kind == HT_BEER_GOLD) {
                base = 2500u; sfx = SFX_GOLDEN; bc1 = 0xFFE048FFu; bc2 = 0xFFFFFFFFu;
            } else if (h->kind == HT_PRETZEL) {
                base = 1500u; sfx = SFX_BONUS; bc1 = 0xE89C42FFu; bc2 = 0xFFE088FFu;
            } else if (h->kind == HT_PIZZA) {
                base = 1500u; sfx = SFX_BONUS; bc1 = 0xFF7844FFu; bc2 = 0xFFE066FFu;
            } else if (h->kind == HT_CLAY_BERRY) {
                base = 800u; sfx = SFX_HIT; bc1 = 0x8A58E8FFu; bc2 = 0xFFE066FFu;
            } else if (h->kind == HT_CLAY_PIE) {
                base = 2000u; sfx = SFX_GOLDEN; bc1 = 0xFFE048FFu; bc2 = 0xC868FFFFu;
            }

            pl->streak++;
            if (pl->streak > pl->max_streak) pl->max_streak = pl->streak;
            pl->hits++;
            g->bonus_saved++;
            uint8_t mult = game_streak_mult(pl->streak);
            uint32_t pts = base * mult;
            pl->score += pts;
            update_high_score(g, pid);

            push_sfx(g, sfx);
            add_rumble(g, pid, (uint8_t)(sfx == SFX_GOLDEN ? 13 : 9));
            spawn_burst(g, tx, ty, bc1, bc2, 16);

            if (is_2p) snprintf(buf, sizeof(buf), "P%d +%u!", pid + 1, (unsigned)pts);
            else if (h->kind == HT_BEER_SQUATCH || h->kind == HT_BEER_GOLD)
                snprintf(buf, sizeof(buf), "SAVED +%u", (unsigned)pts);
            else
                snprintf(buf, sizeof(buf), "+%u!", (unsigned)pts);
            uint32_t col = is_2p ? (pid == 0 ? COL_P1_POPUP : COL_P2_POPUP) : bc1;
            spawn_popup(g, (int16_t)(h->x - 6), (int16_t)(h->y - 8), buf, col);
        }
    } else {
        spawn_ripple(g, tx, ty, 0, (uint8_t)pid);
        spawn_burst(g, tx, ty, 0xE8C888FFu, 0xFFFFFFFFu, 7);
        pl->streak = 0;
    }

    if (pl->ammo == 0) {
        pl->empty_flash = 70;
    }
}

static void update_bonus_stage(Game *g) {
    int i, active_cnt = 0;
    int is_pub = (g->bonus_stage_id == BONUS_STAGE_PUB26 || g->bonus_stage_id == BONUS_STAGE_CHARLIE);

    if (g->bonus_timer > 0) {
        g->bonus_timer--;
        uint8_t sec = (uint8_t)((g->bonus_timer + 59u) / 60u);
        if (sec != g->bonus_last_sec) {
            g->bonus_last_sec = sec;
            if (sec > 0 && sec <= 5) push_sfx(g, SFX_TIMER_TICK);
        }
    }

    if (g->bonus_timer == 0) {
        /* Finish Bonus Stage & unlock permanently on SD save! */
        uint32_t flag;
        if (g->bonus_stage_id == BONUS_STAGE_PUB26) flag = SAVE_FLAG_PUB26_UNLOCKED;
        else if (g->bonus_stage_id == BONUS_STAGE_CHARLIE) flag = SAVE_FLAG_CHARLIE_UNLOCKED;
        else flag = SAVE_FLAG_BERRY_UNLOCKED;
        if ((g->save.flags & flag) == 0) {
            g->save.flags |= flag;
            g->save_dirty = 1;
            g->bonus_just_unlocked = 1;
        }
        int perfect = is_pub
                      ? (g->bonus_missed == 0 && g->bonus_saved > 0)
                      : (g->bonus_saved >= 12);
        if (perfect) {
            if (g->num_players == 2) {
                g->p[0].score += 2500u;
                g->p[1].score += 2500u;
            } else {
                g->p[0].score += 5000u;
                update_high_score(g, 0);
            }
            push_sfx(g, SFX_PERFECT);
        } else {
            push_sfx(g, SFX_CLEAR);
        }
        memset(g->heist, 0, sizeof(g->heist));
        memset(g->bonuses, 0, sizeof(g->bonuses));
        g->state = ST_BONUS_END;
        g->state_timer = 190;
        return;
    }

    for (i = 0; i < MAX_HEIST; i++) {
        HeistTarget *h = &g->heist[i];
        if (!h->active) continue;
        h->anim++;
        h->age++;

        if (h->state == 1) {
            if (h->age >= 12) {
                h->state = 2;
                h->age = 0;
            }
            active_cnt++;
            continue;
        }
        if (h->state == 2) {
            h->y += 4;
            if (h->y > HUD_Y + 24) h->active = 0;
            continue;
        }

        if (h->kind == HT_BARTENDER) {
            /* Pops up behind the bar, waves, ducks back down */
            if (h->age < 24) {
                if (h->fy > 112.0f) h->fy -= 1.8f;
            } else if (h->age > h->life - 24) {
                h->fy += 2.0f;
            }
            h->y = (int16_t)h->fy;
            if (h->age >= h->life) h->active = 0;
        } else {
            h->fx += h->vx;
            h->fy += h->vy;
            h->vy += h->gravity;
            h->x = (int16_t)h->fx;
            h->y = (int16_t)h->fy;

            if (h->kind == HT_BEER_SQUATCH || h->kind == HT_BEER_GOLD) {
                if (h->x < -h->w - 10 || h->x > FB_W + 10) {
                    g->bonus_missed++;
                    g->sky_warn = 1;
                    push_sfx(g, SFX_LAUGH);
                    h->active = 0;
                }
            } else if (h->kind == HT_PRETZEL || h->kind == HT_PIZZA) {
                if (h->y > HUD_Y + 12 || h->x < -30 || h->x > FB_W + 30) {
                    h->active = 0;
                }
            } else {
                if (h->y > HUD_Y + 12 || h->x < -36 || h->x > FB_W + 36) {
                    g->bonus_missed++;
                    h->active = 0;
                }
            }
        }
        if (h->active) active_cnt++;
    }

    if (g->sky_warn > 0 && (g->frame % 18u) == 0u) {
        g->sky_warn = 0;
    }

    if (g->bonus_spawn_cd > 0) {
        g->bonus_spawn_cd--;
    } else {
        int cap = is_pub ? 3 : 4;
        if (active_cnt < cap) {
            spawn_heist(g);
            if (g->bonus_stage_id == BONUS_STAGE_BERRY && active_cnt + 1 < cap && (rng_next(g) & 1u)) {
                spawn_heist(g); /* Launch double clays! */
            }
        }
        g->bonus_spawn_cd = is_pub
                            ? (uint16_t)rng_range(g, 36, 62)
                            : (uint16_t)rng_range(g, 42, 70);
    }

    update_bonuses(g);
}

/* ============================================================================
 * Initialization & Per-Frame Step
 * ============================================================================ */

void game_init(Game *g, const SaveData *loaded_save) {
    SaveData tmp;
    int has_save = (loaded_save != NULL);
    if (has_save) {
        tmp = *loaded_save;
    }
    memset(g, 0, sizeof(*g));
    g->rng = 0x5A3D91C7u;
    g->save.magic = SAVE_MAGIC;
    if (has_save) {
        if (tmp.magic == SAVE_MAGIC) {
            g->save = tmp;
        } else if (tmp.magic == SAVE_MAGIC_V1) {
            g->save.magic = SAVE_MAGIC;
            g->save.hi_1sq = tmp.hi_1sq;
            g->save.hi_2sq = tmp.hi_2sq;
            g->save_dirty = 1;
        }
    }
    g->num_players = 1;
    g->input_mode = INPUT_TOUCH;
    g->p2_setup = P2_SETUP_GAMEPAD_WIIMOTE;
    g->cur_loc = LOC_RESORT;
    g->loc_changed = 1;
    g->p[0].ammo = MAG_SIZE;
    g->p[1].ammo = MAG_SIZE;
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
                        g->p[0].streak = 0;
                        g->p[1].streak = 0;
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
            g->sky_warn = 0;
            spawn_wave(g);
            return;
        }

        int got = 0;
        for (i = 0; i < sq_count; i++) {
            if (g->ents[i].slot_idx < 10 && g->hits_arr[g->ents[i].slot_idx] == 1) got++;
        }
        g->sky_warn = 0;
        memset(g->bonuses, 0, sizeof(g->bonuses));
        g->wave_result = g->decoy_hit_wave ? 2 : (got > 0 ? 1 : 0);
        g->popup_y = 176;
        g->state_timer = 76;
        if (g->wave_result == 0) push_sfx(g, SFX_LAUGH);
        else if (g->wave_result == 1) push_sfx(g, SFX_BLIP);
        g->state = ST_WAVE_END;
    }
}

void game_step(Game *g, const InputFrame *in) {
    PlayerAct act[2];
    int i;
    memset(act, 0, sizeof(act));

    g->frame++;
    if (g->muzzle_flash > 0) g->muzzle_flash--;
    if (g->hurt_flash > 0) g->hurt_flash--;
    for (i = 0; i < 2; i++) {
        if (g->p[i].empty_flash > 0) g->p[i].empty_flash--;
        if (g->p[i].touch_debounce > 0) g->p[i].touch_debounce--;
    }
    if (g->rumble_drc > 0) g->rumble_drc--;
    if (g->rumble_wii[0] > 0) g->rumble_wii[0]--;
    if (g->rumble_wii[1] > 0) g->rumble_wii[1]--;

    g->wii_connected[0] = in->wii[0].connected;
    g->wii_connected[1] = in->wii[1].connected;

    /* 1. Resolve Controller Mode / Routing */
    if (g->num_players == 1) {
        const WiimoteInput *w0 = &in->wii[0];
        if (g->input_mode == INPUT_TOUCH) {
            if (w0->activity) {
                g->input_mode = INPUT_WIIMOTE;
                g->p[0].aim_visible = w0->valid;
                g->p[0].aim_x = w0->x;
                g->p[0].aim_y = w0->y;
                push_sfx(g, SFX_BLIP);
            }
        } else {
            if (in->pressed) {
                g->input_mode = INPUT_TOUCH;
                g->p[0].touch_debounce = 8;
                g->p[0].aim_visible = 0;
                push_sfx(g, SFX_BLIP);
                update_fx(g);
                return;
            }
            g->p[0].aim_visible = w0->valid;
            g->p[0].aim_x = w0->x;
            g->p[0].aim_y = w0->y;
        }
        g->p[1].aim_visible = 0;

        if (g->input_mode == INPUT_TOUCH) {
            if (in->pressed && g->p[0].touch_debounce == 0) {
                act[0].fire = 1;
                act[0].x = in->x;
                act[0].y = in->y;
                act[0].pad = HIT_PAD_TOUCH;
                g->p[0].touch_debounce = 5;
            }
            act[0].reload = in->reload_pressed;
            act[0].pause = in->pause_pressed;
        } else {
            if (w0->fire && w0->valid) {
                act[0].fire = 1;
                act[0].x = w0->x;
                act[0].y = w0->y;
                act[0].pad = HIT_PAD_WII;
            }
            act[0].reload = w0->reload;
            act[0].pause = w0->pause;
        }
    } else {
        /* 2-Player auto-detection: Dual Wii Remotes when both paired (unless opted into GamePad) */
        if (in->wii[0].connected && in->wii[1].connected && !g->p2_prefer_gamepad) {
            g->p2_setup = P2_SETUP_DUAL_WIIMOTE;
            g->p[0].aim_visible = in->wii[0].valid;
            g->p[0].aim_x = in->wii[0].x;
            g->p[0].aim_y = in->wii[0].y;
            g->p[1].aim_visible = in->wii[1].valid;
            g->p[1].aim_x = in->wii[1].x;
            g->p[1].aim_y = in->wii[1].y;

            /* Allow switching P1 to GamePad mid-game by tapping the 2P Dashboard button */
            int in_drc_dash = (g->state != ST_TITLE && g->state != ST_LOC_SELECT && g->state != ST_STORY && g->state != ST_CUTSCENE);
            if (in_drc_dash && in->pressed && pt_in_rect(in->x, in->y, BTN_DRC_SWITCH_P1)) {
                g->p2_prefer_gamepad = 1;
                g->p[0].touch_debounce = 8;
                g->p[0].aim_visible = 0;
                push_sfx(g, SFX_BLIP);
                update_fx(g);
                return;
            }

            if (in->wii[0].fire && in->wii[0].valid) {
                act[0].fire = 1; act[0].x = in->wii[0].x; act[0].y = in->wii[0].y; act[0].pad = HIT_PAD_WII;
            }
            act[0].reload = in->wii[0].reload;
            act[0].pause = in->wii[0].pause;

            if (in->wii[1].fire && in->wii[1].valid) {
                act[1].fire = 1; act[1].x = in->wii[1].x; act[1].y = in->wii[1].y; act[1].pad = HIT_PAD_WII;
            }
            act[1].reload = in->wii[1].reload;
            act[1].pause = in->wii[1].pause;
        } else {
            /* GamePad Touch (P1) + 1 Wii Remote (P2) */
            g->p2_setup = P2_SETUP_GAMEPAD_WIIMOTE;
            if (g->p2_prefer_gamepad && in->wii[1].connected) {
                g->p2_wii_chan = 1;
            } else {
                g->p2_wii_chan = (!in->wii[0].connected && in->wii[1].connected) ? 1 : 0;
            }
            const WiimoteInput *w2 = &in->wii[g->p2_wii_chan];

            g->p[0].aim_visible = 0;
            g->p[1].aim_visible = w2->valid;
            g->p[1].aim_x = w2->x;
            g->p[1].aim_y = w2->y;

            if (in->pressed && g->p[0].touch_debounce == 0) {
                act[0].fire = 1; act[0].x = in->x; act[0].y = in->y; act[0].pad = HIT_PAD_TOUCH;
                g->p[0].touch_debounce = 5;
            }
            act[0].reload = in->reload_pressed;
            act[0].pause = in->pause_pressed;

            if (w2->fire && w2->valid) {
                act[1].fire = 1; act[1].x = w2->x; act[1].y = w2->y; act[1].pad = HIT_PAD_WII;
            }
            act[1].reload = w2->reload;
            act[1].pause = w2->pause;
        }
    }

    /* Unified menu click helper (accepts P1, or P2 in 2P mode) */
    uint8_t any_pause = (uint8_t)(act[0].pause || (g->num_players == 2 && act[1].pause));
    uint8_t menu_fire = 0;
    int16_t menu_x = 0, menu_y = 0;
    uint8_t menu_owner = 0;
    if (act[0].fire) {
        menu_fire = 1; menu_x = act[0].x; menu_y = act[0].y; menu_owner = 0;
    } else if (g->num_players == 2 && act[1].fire) {
        menu_fire = 1; menu_x = act[1].x; menu_y = act[1].y; menu_owner = 1;
    } else if (g->num_players == 2 && g->p2_setup == P2_SETUP_DUAL_WIIMOTE &&
               (g->state == ST_TITLE || g->state == ST_LOC_SELECT || g->state == ST_STORY || g->state == ST_CUTSCENE) &&
               in->pressed && g->p[0].touch_debounce == 0) {
        menu_fire = 1; menu_x = in->x; menu_y = in->y; menu_owner = 0;
        g->p[0].touch_debounce = 5;
    }

    /* 2. Reload timers run independently for both players */
    if (!g->paused) {
        for (i = 0; i < 2; i++) {
            if (g->p[i].reload_timer > 0) {
                g->p[i].reload_timer--;
                if (g->p[i].reload_timer == 0) {
                    g->p[i].ammo = MAG_SIZE;
                    add_rumble(g, i, 3);
                }
            }
        }
    }

    /* 3. Pause overlay handling */
    if (g->paused) {
        g->hover_btn = 0xFF;
        for (int pid = 0; pid < g->num_players && g->hover_btn == 0xFF; pid++) {
            if (g->p[pid].aim_visible) {
                if (pt_in_rect(g->p[pid].aim_x, g->p[pid].aim_y, BTN_PAUSE_RESUME)) g->hover_btn = 0;
                else if (pt_in_rect(g->p[pid].aim_x, g->p[pid].aim_y, BTN_PAUSE_MUTE)) g->hover_btn = 1;
                else if (pt_in_rect(g->p[pid].aim_x, g->p[pid].aim_y, BTN_PAUSE_TITLE)) g->hover_btn = 2;
            }
        }
        if (any_pause) {
            g->paused = 0;
            push_sfx(g, SFX_BLIP);
        } else if (menu_fire) {
            if (pt_in_rect(menu_x, menu_y, BTN_PAUSE_RESUME)) {
                g->paused = 0;
                push_sfx(g, SFX_BLIP);
            } else if (pt_in_rect(menu_x, menu_y, BTN_PAUSE_MUTE)) {
                g->muted ^= 1;
                push_sfx(g, SFX_BLIP);
            } else if (pt_in_rect(menu_x, menu_y, BTN_PAUSE_TITLE)) {
                enter_title(g);
                push_sfx(g, SFX_BLIP);
            }
        }
        return;
    }

    update_fx(g);

    /* 4. Main Game State Machine */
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

            /* In 2P mode on title, reflect live setup badge cleanly */
            if (g->num_players == 2) {
                g->p2_setup = (in->wii[0].connected && in->wii[1].connected && !g->p2_prefer_gamepad)
                              ? P2_SETUP_DUAL_WIIMOTE : P2_SETUP_GAMEPAD_WIIMOTE;
            }

            g->hover_btn = 0xFF;
            for (int pid = 0; pid < g->num_players && g->hover_btn == 0xFF; pid++) {
                if (g->p[pid].aim_visible) {
                    int hx = g->p[pid].aim_x, hy = g->p[pid].aim_y;
                    if (pt_in_rect(hx, hy, BTN_TITLE_P1)) g->hover_btn = 10;
                    else if (pt_in_rect(hx, hy, BTN_TITLE_P2)) g->hover_btn = 11;
                    else if (pt_in_rect(hx, hy, BTN_TITLE_1SQ)) g->hover_btn = 0;
                    else if (pt_in_rect(hx, hy, BTN_TITLE_2SQ)) g->hover_btn = 1;
                    else if (g->num_players == 1 && pt_in_rect(hx, hy, BTN_TITLE_BLITZ)) g->hover_btn = 2;
                    else if (g->num_players == 1 && pt_in_rect(hx, hy, BTN_TITLE_LOC)) g->hover_btn = 3;
                    else if (g->num_players == 2 && pt_in_rect(hx, hy, BTN_TITLE_LOC_2P)) g->hover_btn = 3;
                    else if (pt_in_rect(hx, hy, BTN_TITLE_MUTE)) g->hover_btn = 4;
                }
            }

            if (menu_fire) {
                spawn_ripple(g, menu_x, menu_y, 1, menu_owner);
                if (pt_in_rect(menu_x, menu_y, BTN_TITLE_P1)) {
                    g->num_players = 1;
                    g->p2_prefer_gamepad = 0;
                    push_sfx(g, SFX_BLIP);
                } else if (pt_in_rect(menu_x, menu_y, BTN_TITLE_P2)) {
                    g->num_players = 2;
                    g->p2_prefer_gamepad = 0;
                    push_sfx(g, SFX_BLIP);
                } else if (pt_in_rect(menu_x, menu_y, BTN_TITLE_1SQ)) {
                    push_sfx(g, SFX_BLIP);
                    start_game(g, LOC_RESORT, (g->num_players == 2) ? MODE_TOUR_2SQ : MODE_TOUR_1SQ);
                } else if (pt_in_rect(menu_x, menu_y, BTN_TITLE_2SQ)) {
                    push_sfx(g, SFX_BLIP);
                    start_game(g, LOC_RESORT, (g->num_players == 2) ? MODE_BLITZ : MODE_TOUR_2SQ);
                } else if (g->num_players == 1 && pt_in_rect(menu_x, menu_y, BTN_TITLE_BLITZ)) {
                    push_sfx(g, SFX_BLIP);
                    start_game(g, LOC_RESORT, MODE_BLITZ);
                } else if ((g->num_players == 1 && pt_in_rect(menu_x, menu_y, BTN_TITLE_LOC)) ||
                           (g->num_players == 2 && pt_in_rect(menu_x, menu_y, BTN_TITLE_LOC_2P))) {
                    push_sfx(g, SFX_BLIP);
                    memset(g->ripples, 0, sizeof(g->ripples));
                    g->state = ST_LOC_SELECT;
                } else if (pt_in_rect(menu_x, menu_y, BTN_TITLE_MUTE)) {
                    g->muted ^= 1;
                    push_sfx(g, SFX_BLIP);
                } else {
                    push_sfx(g, SFX_SHOT);
                    add_rumble(g, menu_owner, 4);
                }
            }
            break;

        case ST_LOC_SELECT:
            g->hover_btn = 0xFF;
            for (int pid = 0; pid < g->num_players && g->hover_btn == 0xFF; pid++) {
                if (g->p[pid].aim_visible) {
                    int hx = g->p[pid].aim_x, hy = g->p[pid].aim_y;
                    for (i = 0; i < NUM_TOUR_LOCATIONS; i++) {
                        if (pt_in_rect(hx, hy, BTN_LOC_CARD[i])) g->hover_btn = (uint8_t)i;
                    }
                    if (pt_in_rect(hx, hy, BTN_LOC_PUB26)) g->hover_btn = 8;
                    if (pt_in_rect(hx, hy, BTN_LOC_CHARLIE)) g->hover_btn = 6;
                    if (pt_in_rect(hx, hy, BTN_LOC_BERRY)) g->hover_btn = 7;
                    if (pt_in_rect(hx, hy, BTN_LOC_SUMMIT)) g->hover_btn = 9;
                    if (pt_in_rect(hx, hy, BTN_LOC_BACK)) g->hover_btn = 5;
                }
            }
            if (menu_fire) {
                spawn_ripple(g, menu_x, menu_y, 1, menu_owner);
                for (i = 0; i < NUM_TOUR_LOCATIONS; i++) {
                    if (pt_in_rect(menu_x, menu_y, BTN_LOC_CARD[i])) {
                        push_sfx(g, SFX_BLIP);
                        start_game(g, (LocationId)i, (g->num_players == 2 || g->two_squatch) ? MODE_TOUR_2SQ : MODE_TOUR_1SQ);
                        return;
                    }
                }
                if (pt_in_rect(menu_x, menu_y, BTN_LOC_PUB26)) {
                    if (g->save.flags & SAVE_FLAG_PUB26_UNLOCKED) {
                        push_sfx(g, SFX_BLIP);
                        start_game(g, LOC_PUB26, MODE_BONUS_PUB26);
                        return;
                    } else {
                        push_sfx(g, SFX_EMPTY);
                        spawn_popup(g, 36, 145, "CLEAR R1!", 0xFFE066FFu);
                    }
                }
                if (pt_in_rect(menu_x, menu_y, BTN_LOC_CHARLIE)) {
                    if (g->save.flags & SAVE_FLAG_CHARLIE_UNLOCKED) {
                        push_sfx(g, SFX_BLIP);
                        start_game(g, LOC_CHARLIES, MODE_BONUS_CHARLIE);
                        return;
                    } else {
                        push_sfx(g, SFX_EMPTY);
                        spawn_popup(g, 174, 145, "CLEAR R3!", 0xFFE066FFu);
                    }
                }
                if (pt_in_rect(menu_x, menu_y, BTN_LOC_BERRY)) {
                    if (g->save.flags & SAVE_FLAG_BERRY_UNLOCKED) {
                        push_sfx(g, SFX_BLIP);
                        start_game(g, LOC_RAMONA, MODE_BONUS_BERRY);
                        return;
                    } else {
                        push_sfx(g, SFX_EMPTY);
                        spawn_popup(g, 310, 145, "CLEAR R4!", 0xFFE066FFu);
                    }
                }
                if (pt_in_rect(menu_x, menu_y, BTN_LOC_SUMMIT)) {
                    if (g->save.flags & SAVE_FLAG_BOSS_UNLOCKED) {
                        push_sfx(g, SFX_BLIP);
                        start_game(g, LOC_SUMMIT, MODE_BOSS);
                        return;
                    } else {
                        push_sfx(g, SFX_EMPTY);
                        spawn_popup(g, 130, 185, "BEAT TOUR!", 0xFFE066FFu);
                    }
                }
                if (pt_in_rect(menu_x, menu_y, BTN_LOC_BACK)) {
                    push_sfx(g, SFX_BLIP);
                    enter_title(g);
                }
            }
            break;

        case ST_STORY:
            if (g->story_guard > 0) g->story_guard--;
            if (g->state_timer > 0) g->state_timer--;
            if (g->state_timer == 0 || (g->story_guard == 0 && (menu_fire || any_pause))) {
                push_sfx(g, SFX_BLIP);
                switch ((StoryId)g->story_id) {
                    case STORY_INTRO:
                        enter_getaway_cutscene(g);
                        break;
                    case STORY_PUB26:
                        enter_bonus_stage(g, BONUS_STAGE_PUB26);
                        break;
                    case STORY_TRILLIUM:
                        g->cur_loc = LOC_TRILLIUM;
                        g->loc_changed = 1;
                        g->music_track = 0;
                        g->state = ST_ROUND_INIT;
                        g->state_timer = 0;
                        break;
                    case STORY_TIMBERLINE:
                        g->cur_loc = LOC_TIMBERLINE;
                        g->loc_changed = 1;
                        g->music_track = 0;
                        g->state = ST_ROUND_INIT;
                        g->state_timer = 0;
                        break;
                    case STORY_CHARLIES:
                        enter_bonus_stage(g, BONUS_STAGE_CHARLIE);
                        break;
                    case STORY_RAMONA:
                        g->cur_loc = LOC_RAMONA;
                        g->loc_changed = 1;
                        g->music_track = 0;
                        g->state = ST_ROUND_INIT;
                        g->state_timer = 0;
                        break;
                    case STORY_BERRY:
                        enter_bonus_stage(g, BONUS_STAGE_BERRY);
                        break;
                    case STORY_LOSTLAKE:
                        g->cur_loc = LOC_LOSTLAKE;
                        g->loc_changed = 1;
                        g->music_track = 0;
                        g->state = ST_ROUND_INIT;
                        g->state_timer = 0;
                        break;
                    case STORY_SUMMIT:
                        enter_boss_finale(g);
                        break;
                    case STORY_ENDING:
                    default:
                        enter_title(g);
                        break;
                }
            }
            break;

        case ST_CUTSCENE:
            g->cut_timer++;
            if (g->cut_guard > 0) g->cut_guard--;
            if (g->cut_timer == 22) {
                push_sfx(g, SFX_LAUGH);
            } else if (g->cut_timer == 55) {
                push_sfx(g, SFX_BONUS);
                spawn_burst(g, 106, 156, 0xE8E2C8FFu, 0x62C452FFu, 14);
            } else if (g->cut_timer >= 58 && g->cut_timer <= 245 && (g->cut_timer % 4) == 0) {
                float u = (float)(g->cut_timer - 55);
                int cx = 96 + (int)(0.55f * u + 0.0085f * u * u);
                if (cx < FB_W + 10) {
                    spawn_burst(g, (int16_t)(cx + 12), 156, 0xEDE6CEFFu, 0x5EC050FFu, 4);
                }
            }
            if (g->cut_timer == 145) {
                push_sfx(g, SFX_LAUGH);
            } else if (g->cut_timer == 245) {
                push_sfx(g, SFX_CLEAR);
            }
            if (g->cut_timer >= 305 || (g->cut_guard == 0 && (menu_fire || any_pause))) {
                if (g->cut_timer < 305) push_sfx(g, SFX_BLIP);
                memset(g->parts, 0, sizeof(g->parts));
                memset(g->ripples, 0, sizeof(g->ripples));
                g->cur_loc = LOC_RESORT;
                g->loc_changed = 1;
                g->music_track = 0;
                g->state = ST_ROUND_INIT;
                g->state_timer = 0;
            }
            break;

        case ST_ROUND_INIT:
            if (g->state_timer == 0) {
                for (i = 0; i < 10; i++) g->hits_arr[i] = 0;
                g->round_hits = 0;
                g->wave_idx = 0;
                g->p[0].ammo = MAG_SIZE; g->p[0].reload_timer = 0;
                g->p[1].ammo = MAG_SIZE; g->p[1].reload_timer = 0;
                memset(g->bonuses, 0, sizeof(g->bonuses));
                g->bonus_cd = (g->mode == MODE_BLITZ) ? 135 : 115;
                g->round_quota = (uint8_t)(6 + ((g->round_num - 1) / 2));
                if (g->round_quota > 9) g->round_quota = 9;
                push_sfx(g, SFX_CLEAR);
                g->state_timer = (g->mode == MODE_BLITZ) ? 95 : 110;
            } else {
                g->state_timer--;
                if (g->state_timer == 0 || menu_fire || any_pause) {
                    spawn_wave(g);
                }
            }
            break;

        case ST_WAVE_PLAY: {
            if (any_pause) {
                g->paused = 1;
                push_sfx(g, SFX_BLIP);
                break;
            }
            int first = (int)(g->frame & 1u);
            int p_count = g->num_players;
            for (int step = 0; step < p_count; step++) {
                int pid = (p_count == 2) ? (first ^ step) : 0;
                PlayerAct *a = &act[pid];
                if (a->reload) start_reload(g, pid);
                if (a->fire) {
                    if (pt_in_rect(a->x, a->y, BTN_HUD_PAUSE)) {
                        g->paused = 1;
                        push_sfx(g, SFX_BLIP);
                        break;
                    }
                    if (pt_in_rect(a->x, a->y, BTN_HUD_MUTE)) {
                        g->muted ^= 1;
                        push_sfx(g, SFX_BLIP);
                        continue;
                    }
                    if (pid == 0 && pt_in_rect(a->x, a->y, (p_count == 2) ? BTN_HUD_AMMO_2P : BTN_HUD_AMMO)) {
                        start_reload(g, 0);
                        continue;
                    }
                    handle_shot(g, pid, a->x, a->y, a->pad);
                }
            }
            if (g->paused) break;

            if (g->mode == MODE_BLITZ) {
                if (g->blitz_timer > 0) {
                    g->blitz_timer--;
                    uint8_t sec = (uint8_t)((g->blitz_timer + 59) / 60);
                    if (sec != g->blitz_last_sec) {
                        g->blitz_last_sec = sec;
                        if (sec > 0 && sec <= 10) push_sfx(g, SFX_TIMER_TICK);
                        if (sec == 48 || sec == 36 || sec == 24 || sec == 12) {
                            g->cur_loc = (LocationId)((g->cur_loc + 1) % NUM_TOUR_LOCATIONS);
                            g->loc_changed = 1;
                        }
                    }
                }
                if (g->blitz_timer == 0) {
                    update_high_score(g, 0);
                    memset(g->bonuses, 0, sizeof(g->bonuses));
                    uint32_t top = (g->p[0].score >= g->p[1].score) ? g->p[0].score : g->p[1].score;
                    push_sfx(g, (top >= 25000u) ? SFX_PERFECT : SFX_CLEAR);
                    g->state = ST_GAMEOVER;
                    g->state_timer = 215;
                    g->popup_y = 126;
                    break;
                }
            }

            update_bonuses(g);
            update_entities(g);
            break;
        }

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
                            if (g->num_players == 2) {
                                g->p[0].score += 5000;
                                g->p[1].score += 5000;
                            } else {
                                g->p[0].score += 10000;
                                update_high_score(g, 0);
                            }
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
            if (g->state_timer == 0 || (g->state_timer < 95 && menu_fire)) {
                if (g->round_hits >= g->round_quota) {
                    LocationId prev = g->cur_loc;
                    g->round_num++;
                    if (g->round_num > 99) g->round_num = 99;
                    if (prev == LOC_RESORT) {
                        enter_story(g, STORY_PUB26);
                    } else if (prev == LOC_TRILLIUM) {
                        enter_story(g, STORY_TIMBERLINE);
                    } else if (prev == LOC_TIMBERLINE) {
                        enter_story(g, STORY_CHARLIES);
                    } else if (prev == LOC_RAMONA) {
                        enter_story(g, STORY_BERRY);
                    } else if (prev == LOC_LOSTLAKE) {
                        enter_story(g, STORY_SUMMIT);
                    } else {
                        g->cur_loc = (LocationId)((g->cur_loc + 1) % NUM_TOUR_LOCATIONS);
                        g->loc_changed = 1;
                        g->state = ST_ROUND_INIT;
                        g->state_timer = 0;
                    }
                } else {
                    g->state = ST_GAMEOVER;
                    g->state_timer = 190;
                    g->popup_y = 126;
                }
            }
            break;

        case ST_BONUS_PLAY: {
            if (any_pause) {
                g->paused = 1;
                push_sfx(g, SFX_BLIP);
                break;
            }
            int first = (int)(g->frame & 1u);
            int p_count = g->num_players;
            for (int step = 0; step < p_count; step++) {
                int pid = (p_count == 2) ? (first ^ step) : 0;
                PlayerAct *a = &act[pid];
                if (a->reload) start_reload(g, pid);
                if (a->fire) {
                    if (pt_in_rect(a->x, a->y, BTN_HUD_PAUSE)) {
                        g->paused = 1;
                        push_sfx(g, SFX_BLIP);
                        break;
                    }
                    if (pt_in_rect(a->x, a->y, BTN_HUD_MUTE)) {
                        g->muted ^= 1;
                        push_sfx(g, SFX_BLIP);
                        continue;
                    }
                    if (pid == 0 && pt_in_rect(a->x, a->y, (p_count == 2) ? BTN_HUD_AMMO_2P : BTN_HUD_AMMO)) {
                        start_reload(g, 0);
                        continue;
                    }
                    handle_bonus_shot(g, pid, a->x, a->y, a->pad);
                }
            }
            if (g->paused) break;
            update_bonus_stage(g);
            break;
        }

        case ST_BONUS_END:
            if (g->state_timer > 0) g->state_timer--;
            if (g->state_timer == 0 || (g->state_timer < 120 && (menu_fire || any_pause))) {
                if (g->mode == MODE_BONUS_PUB26 || g->mode == MODE_BONUS_CHARLIE || g->mode == MODE_BONUS_BERRY) {
                    enter_title(g);
                } else if (g->bonus_stage_id == BONUS_STAGE_PUB26) {
                    enter_story(g, STORY_TRILLIUM);
                } else if (g->bonus_stage_id == BONUS_STAGE_CHARLIE) {
                    enter_story(g, STORY_RAMONA);
                } else {
                    enter_story(g, STORY_LOSTLAKE);
                }
            }
            break;

        case ST_BOSS_INTRO:
            if (g->state_timer > 0) g->state_timer--;
            if (g->state_timer == 0 || (g->state_timer < 80 && (menu_fire || any_pause))) {
                g->state = ST_BOSS_PLAY;
            }
            break;

        case ST_BOSS_PLAY: {
            if (any_pause) {
                g->paused = 1;
                push_sfx(g, SFX_BLIP);
                break;
            }
            int first = (int)(g->frame & 1u);
            int p_count = g->num_players;
            for (int step = 0; step < p_count; step++) {
                int pid = (p_count == 2) ? (first ^ step) : 0;
                PlayerAct *a = &act[pid];
                if (a->reload) start_reload(g, pid);
                if (a->fire) {
                    if (pt_in_rect(a->x, a->y, BTN_HUD_PAUSE)) {
                        g->paused = 1;
                        push_sfx(g, SFX_BLIP);
                        break;
                    }
                    if (pt_in_rect(a->x, a->y, BTN_HUD_MUTE)) {
                        g->muted ^= 1;
                        push_sfx(g, SFX_BLIP);
                        continue;
                    }
                    if (pid == 0 && pt_in_rect(a->x, a->y, (p_count == 2) ? BTN_HUD_AMMO_2P : BTN_HUD_AMMO)) {
                        start_reload(g, 0);
                        continue;
                    }
                    handle_boss_shot(g, pid, a->x, a->y, a->pad);
                    if (g->state != ST_BOSS_PLAY) break;
                }
            }
            if (g->paused || g->state != ST_BOSS_PLAY) break;
            update_bonuses(g);
            update_boss(g);
            break;
        }

        case ST_BOSS_VICTORY:
            if (g->state_timer > 0) g->state_timer--;
            if (g->state_timer == 0 || (g->state_timer < 115 && (menu_fire || any_pause))) {
                if (g->mode == MODE_BOSS) {
                    enter_title(g);
                } else {
                    enter_story(g, STORY_ENDING);
                }
            }
            break;

        case ST_GAMEOVER:
            if (g->state_timer > 0) g->state_timer--;
            if (g->state_timer == 0 || (g->state_timer < 110 && (menu_fire || any_pause))) {
                enter_title(g);
            }
            break;
    }
}
