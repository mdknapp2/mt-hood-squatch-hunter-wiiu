#ifndef GAME_H
#define GAME_H

#include <stdint.h>

/* Logical 16:9 retro pixel-art framebuffer (2x nearest-neighbor -> 854x480 DRC, ~3x -> 1280x720 TV) */
#define FB_W 427
#define FB_H 240
#define HUD_Y 192

/* Game states */
typedef enum {
    ST_TITLE = 0,
    ST_LOC_SELECT,
    ST_ROUND_INIT,
    ST_WAVE_PLAY,
    ST_WAVE_END,
    ST_ROUND_END,
    ST_GAMEOVER
} GameState;

/* Locations (extensible enum for v2 Summit Ridge boss) */
typedef enum {
    LOC_TRILLIUM = 0,
    LOC_TIMBERLINE,
    LOC_RAMONA,
    LOC_LOSTLAKE,
    NUM_LOCATIONS
} LocationId;

/* Hybrid input mode */
typedef enum {
    INPUT_TOUCH = 0,    /* Gameplay on DRC (GamePad), standby on TV, GamePad audio */
    INPUT_WIIMOTE = 1   /* Gameplay on TV, status dashboard on DRC, TV audio */
} InputMode;

/* Target entity types */
typedef enum {
    ENT_BROWN = 0,      /* Classic shaggy Brown Sasquatch */
    ENT_SILVERBACK,     /* Faster Alpine Silverback Sasquatch */
    ENT_GOLDEN,         /* Rare blazing-fast Golden 'Squatch bonus */
    ENT_HIKER,          /* Friendly Oregon hiker decoy (DON'T SHOOT!) */
    ENT_BEAR            /* Friendly Mt. Hood black bear decoy (DON'T SHOOT!) */
} EntityKind;

/* Entity lifecycle states */
typedef enum {
    SQ_OFF = 0,
    SQ_EMERGE,
    SQ_ROAM,
    SQ_LOOK,
    SQ_PEEK,            /* Ducked behind foreground cover (shielded!) */
    SQ_ESCAPE,
    SQ_HIT,
    SQ_FALL,
    SQ_GONE
} EntityState;

/* Sound effects IDs */
typedef enum {
    SFX_NONE = 0,
    SFX_SHOT,
    SFX_EMPTY,
    SFX_RELOAD,
    SFX_HIT,
    SFX_GOLDEN,
    SFX_DECOY,
    SFX_LAUGH,
    SFX_RUSTLE,
    SFX_BLIP,
    SFX_CLEAR,
    SFX_PERFECT,
    SFX_GAMEOVER
} SfxId;

#define MAG_SIZE 6
#define RELOAD_FRAMES 27 /* ~0.45s at 60 Hz */
#define MAX_ENTITIES 3   /* Up to 2 Sasquatches + 1 optional friendly decoy */
#define MAX_PARTICLES 48
#define MAX_POPUPS 6
#define MAX_RIPPLES 4
#define SAVE_MAGIC 0x4D485331u /* "MHS1" */

typedef struct {
    int16_t  x, y;          /* Logical 427x240 touch position */
    uint8_t  down;          /* Touch currently held */
    uint8_t  pressed;       /* Rising-edge tap (debounced) */
    uint8_t  reload_pressed;/* ZL / ZR edge */
    uint8_t  pause_pressed; /* + / Start edge */

    int16_t  wii_x, wii_y;  /* Logical 427x240 Wii Remote IR cursor */
    uint8_t  wii_valid;     /* IR pointer valid */
    uint8_t  wii_fire;      /* Wii Remote B rising edge */
    uint8_t  wii_reload;    /* Wii Remote A rising edge */
    uint8_t  wii_pause;     /* Wii Remote + rising edge */
    uint8_t  wii_activity;  /* Pointer moved > threshold or any Wii Remote button pressed */
} InputFrame;

typedef struct {
    uint32_t magic;
    uint32_t hi_1sq;
    uint32_t hi_2sq;
    uint32_t reserved;      /* Reserved for v2 Blitz / Boss unlock */
} SaveData;

typedef struct {
    uint8_t  active;
    uint8_t  kind;          /* EntityKind */
    uint8_t  state;         /* EntityState */
    int16_t  x, y;          /* Top-left of sprite (28x38 logical) */
    int8_t   vx, vy;
    uint8_t  dir;           /* 0=right, 1=left */
    uint8_t  anim;
    uint16_t timer;
    uint16_t sub_timer;
    uint8_t  slot_idx;      /* 0..9 HUD hit icon slot (valid for Sasquatches) */
    uint8_t  cover_slot;    /* Ground Y reference */
    uint8_t  hit_anim;
} Entity;

typedef struct {
    uint8_t  active;
    int16_t  x, y;
    int8_t   vx, vy;
    uint8_t  life;
    uint8_t  max_life;
    uint32_t color;
    uint8_t  size;
} Particle;

typedef struct {
    uint8_t  active;
    int16_t  x, y;
    uint8_t  life;
    char     text[16];
    uint32_t color;
} ScorePopup;

typedef struct {
    uint8_t  active;
    int16_t  x, y;
    uint8_t  age;
    uint8_t  hit;
} TapRipple;

typedef struct {
    int16_t x, y, w, h;
} Rect;

typedef struct {
    GameState state;
    InputMode input_mode;
    uint8_t   paused;
    uint8_t   muted;

    uint8_t   two_squatch;
    LocationId cur_loc;
    uint8_t   round_num;
    uint8_t   wave_idx;
    uint8_t   round_hits;
    uint8_t   round_quota;
    uint8_t   hits_arr[10]; /* 0=pending, 1=hit, 2=miss */
    uint8_t   wave_result;  /* 0=miss, 1=hit, 2=decoy oops */
    uint8_t   popup_y;
    uint16_t  state_timer;

    /* 6-shot magazine & reload */
    uint8_t   ammo;
    uint8_t   reload_timer;     /* >0 means reloading */
    uint8_t   empty_flash;      /* >0 flashes RELOAD warning */
    uint8_t   muzzle_flash;     /* Brief screen impact flash */
    uint8_t   sky_warn;         /* Pink escape tint */

    /* Score & streak */
    uint32_t  score;
    uint8_t   streak;           /* Consecutive clean Sasquatch hits */
    uint8_t   max_streak;
    uint8_t   decoy_hit_wave;
    SaveData  save;
    uint8_t   save_dirty;

    /* Active cursor / aim tracking */
    int16_t   aim_x, aim_y;
    uint8_t   aim_visible;
    uint8_t   touch_debounce;

    /* Frame counter & RNG */
    uint32_t  frame;
    uint32_t  rng;

    /* Rumble request frames (consumed by platform backend) */
    uint8_t   rumble_drc;
    uint8_t   rumble_wii;

    /* Pending audio cues (consumed by platform / synth) */
    uint8_t   pending_sfx[4];
    uint8_t   pending_sfx_count;
    uint8_t   music_track;      /* 0=ambient/off, 1=title theme */

    /* Title strolling Sasquatch */
    int16_t   title_sq_x;
    uint8_t   title_sq_dir;
    uint8_t   title_sq_pause;

    /* Hit / Decoy entities, FX */
    Entity     ents[MAX_ENTITIES];
    Particle   parts[MAX_PARTICLES];
    ScorePopup popups[MAX_POPUPS];
    TapRipple  ripples[MAX_RIPPLES];

    /* Screen button layout rectangles (logical 427x240) */
    uint8_t   hover_btn;        /* Highlighted button index for Wii Remote */
    uint8_t   loc_changed;      /* Signals renderer to rebuild bg_cache/fg_layer */
    uint8_t   fps;              /* Optional live FPS telemetry (0 = hidden) */
} Game;

/* Shared UI Button rects (logical 427x240) */
extern const Rect BTN_TITLE_1SQ;
extern const Rect BTN_TITLE_2SQ;
extern const Rect BTN_TITLE_LOC;
extern const Rect BTN_TITLE_MUTE;

extern const Rect BTN_LOC_CARD[NUM_LOCATIONS];
extern const Rect BTN_LOC_BACK;

extern const Rect BTN_HUD_AMMO;
extern const Rect BTN_HUD_PAUSE;
extern const Rect BTN_HUD_MUTE;

extern const Rect BTN_PAUSE_RESUME;
extern const Rect BTN_PAUSE_MUTE;
extern const Rect BTN_PAUSE_TITLE;

void game_init(Game *g, const SaveData *loaded_save);
void game_step(Game *g, const InputFrame *in);
uint8_t game_pop_sfx(Game *g);
int game_is_entity_decoy(uint8_t kind);
int game_is_entity_hittable(const Entity *e);
uint8_t game_streak_mult(uint8_t streak);

/* Provided by gfx.c: returns 1 if foreground cover pixel (x,y) is opaque for cur_loc */
int gfx_is_fg_solid(LocationId loc, int x, int y);

#endif
