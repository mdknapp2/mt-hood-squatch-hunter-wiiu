#ifndef GAME_H
#define GAME_H

#include <stdint.h>

/* Logical 16:9 retro pixel-art framebuffer (GPU-scaled crisp nearest-neighbor to 1080p/720p TV & 854x480 DRC) */
#define FB_W 427
#define FB_H 240
#define HUD_Y 192

/* Game modes */
typedef enum {
    MODE_TOUR_1SQ = 0,      /* Classic 1-Sasquatch 5-location tour -> 3 Bonus Stages -> Boss Finale */
    MODE_TOUR_2SQ = 1,      /* Classic 2-Sasquatch 5-location tour -> 3 Bonus Stages -> Boss Finale */
    MODE_BLITZ    = 2,      /* 60-Second 'Squatch Blitz high-score rush (or 2P Versus!) */
    MODE_BOSS     = 3,      /* Direct Summit Ridge Alpha 'Squatch Boss battle (from Location Select) */
    MODE_BONUS_CHARLIE = 4, /* Direct replay: Charlie's Bar Beer Heist (Govt. Camp) */
    MODE_BONUS_BERRY   = 5, /* Direct replay: Huckleberry Clay Shoot */
    MODE_BONUS_PUB26   = 6  /* Direct replay: Pub 26 Beer Heist (Welches) */
} GameMode;

/* Game states */
typedef enum {
    ST_TITLE = 0,
    ST_LOC_SELECT,
    ST_STORY,               /* Comic story card cutscene (intro, beats, ending) */
    ST_CUTSCENE,            /* Animated 16-bit getaway cutscene (Hole 18 GEM e4 escape) */
    ST_ROUND_INIT,
    ST_WAVE_PLAY,
    ST_WAVE_END,
    ST_ROUND_END,
    ST_BONUS_PLAY,          /* 20-second arcade Bonus Stage (Pub 26 / Charlie's / Huckleberry) */
    ST_BONUS_END,           /* Bonus Stage tally & unlock banner */
    ST_BOSS_INTRO,
    ST_BOSS_PLAY,
    ST_BOSS_VICTORY,
    ST_GAMEOVER
} GameState;

/* Bonus Stage identifiers */
typedef enum {
    BONUS_STAGE_PUB26   = 0, /* Pub 26 Beer Heist (Welches, after R1 Resort) */
    BONUS_STAGE_CHARLIE = 1, /* Charlie's Bar Beer Heist (Govt. Camp, after R3 Timberline) */
    BONUS_STAGE_BERRY   = 2  /* Huckleberry Clay Shoot (Ramona Falls, after R4 Ramona) */
} BonusStageId;

/* Comic story card beats */
typedef enum {
    STORY_INTRO = 0,     /* Prologue: Mt. Hood Oregon Resort (Welches Golf) */
    STORY_PUB26,         /* Bonus 1: Pub 26 Patio Heist (Welches) */
    STORY_TRILLIUM,      /* Chapter 2: Up Highway 26 to Trillium Lake */
    STORY_TIMBERLINE,    /* Chapter 3: Tracks in the Snow at Timberline */
    STORY_CHARLIES,      /* Bonus 2: Charlie's Bar Heist (Govt. Camp) */
    STORY_RAMONA,        /* Chapter 4: Cut Off at the Tap -> Ramona Falls */
    STORY_BERRY,         /* Bonus 3: Huckleberry Range Clay Shoot */
    STORY_LOSTLAKE,      /* Chapter 5: One Last Campfire at Lost Lake */
    STORY_SUMMIT,        /* Finale: Summit Showdown */
    STORY_ENDING,        /* Epilogue: Legend of Mt. Hood */
    NUM_STORIES
} StoryId;

/* Bonus stage target kinds */
typedef enum {
    HT_BEER_SQUATCH = 0,    /* 'Squatch stealing a cold pint (+1000 x streak) */
    HT_BEER_GOLD,           /* Fast Golden 'Squatch with double pints (+2500 x streak) */
    HT_BARTENDER,           /* Friendly Charlie / Pub 26 Server (DON'T SHOOT! -500) */
    HT_PRETZEL,             /* Arc-tossed pretzel across Charlie's Bar (+1500 x streak) */
    HT_PIZZA,               /* Arc-tossed pepperoni pizza slice at Pub 26 (+1500 x streak) */
    HT_CLAY_BERRY,          /* Purple huckleberry clay disc (+800 x streak) */
    HT_CLAY_PIE             /* Fast golden huckleberry pie tin (+2000 x streak) */
} HeistKind;

/* Locations (5 Tour locations + Summit Ridge Boss + Charlie's Bar + Pub 26 Welches) */
typedef enum {
    LOC_RESORT = 0,
    LOC_TRILLIUM,
    LOC_TIMBERLINE,
    LOC_RAMONA,
    LOC_LOSTLAKE,
    LOC_SUMMIT,
    LOC_CHARLIES,
    LOC_PUB26,
    NUM_LOCATIONS
} LocationId;

#define NUM_TOUR_LOCATIONS 5

/* Hybrid input mode (1P) */
typedef enum {
    INPUT_TOUCH = 0,    /* Gameplay on DRC (GamePad), standby on TV, GamePad audio */
    INPUT_WIIMOTE = 1   /* Gameplay on TV, status dashboard on DRC, TV audio */
} InputMode;

/* 2-Player controller setup (auto-detected) */
typedef enum {
    P2_SETUP_DUAL_WIIMOTE = 0,    /* P1=Wii Remote 1, P2=Wii Remote 2 on TV; GamePad=2P Dashboard */
    P2_SETUP_GAMEPAD_WIIMOTE = 1  /* P1=GamePad Touch, P2=1 Wii Remote; live gameplay on BOTH screens */
} TwoPlayerSetup;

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

/* Boss states */
typedef enum {
    BOSS_ST_ROAM = 0,
    BOSS_ST_WINDUP,     /* Raising giant snowball before throwing */
    BOSS_ST_DUCK,       /* Brief duck behind snow ridge cover */
    BOSS_ST_STUN,       /* Recoiling from hit */
    BOSS_ST_DEFEATED
} BossState;

/* Live Bonus Target types */
typedef enum {
    BONUS_PINECONE = 0, /* Arc-tossed Golden Pine Cone (+1500 x streak) */
    BONUS_AMMO,         /* Parachuting Ranger Ammo Drop (instant full mag + 500 x streak) */
    BONUS_CLOCK,        /* Fast Blitz Stopwatch (+5s Blitz timer + 750 x streak) */
    BONUS_MEDKIT,       /* Parachuting First-Aid Kit (+1 Boss heart + 1000 x streak) */
    BONUS_UFO           /* Rare Mt. Hood Saucer fly-by (+3000 x streak) */
} BonusKind;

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
    SFX_GAMEOVER,
    SFX_BOSS_ROAR,
    SFX_BOSS_HIT,
    SFX_SNOWBALL,
    SFX_PLAYER_HURT,
    SFX_TIMER_TICK,
    SFX_BONUS
} SfxId;

#define MAG_SIZE            6
#define RELOAD_FRAMES       27   /* ~0.45s at 60 Hz */
#define MAX_ENTITIES        3    /* Up to 2 Sasquatches + 1 optional friendly decoy */
#define MAX_SNOWBALLS       4    /* Up to 4 simultaneous boss snowballs */
#define MAX_BONUSES         2    /* Up to 2 live bonus targets */
#define MAX_HEIST           5    /* Up to 5 simultaneous Bonus Stage targets */
#define MAX_PARTICLES       48
#define MAX_POPUPS          6
#define MAX_RIPPLES         4

#define BOSS_MAX_HP         15
#define BOSS_MAX_HP_2P      24
#define PLAYER_MAX_HP       3
#define BLITZ_FRAMES        (60 * 60) /* 60.0 seconds @ 60 Hz */
#define BLITZ_MAX_FRAMES    (99 * 60) /* Cap stopwatch extensions at 99s */
#define BONUS_STAGE_FRAMES  (20 * 60) /* 20.0 second Bonus Stage @ 60 Hz */

#define SAVE_MAGIC_V1              0x4D485331u /* "MHS1" */
#define SAVE_MAGIC                 0x4D485332u /* "MHS2" */
#define SAVE_FLAG_BOSS_UNLOCKED    0x00000001u
#define SAVE_FLAG_CHARLIE_UNLOCKED 0x00000002u
#define SAVE_FLAG_BERRY_UNLOCKED   0x00000004u
#define SAVE_FLAG_PUB26_UNLOCKED   0x00000008u

typedef struct {
    int16_t  x, y;          /* Logical 427x240 Wii Remote IR cursor */
    uint8_t  valid;         /* IR pointer valid */
    uint8_t  connected;     /* Controller currently paired/active */
    uint8_t  fire;          /* Wii Remote B rising edge */
    uint8_t  reload;        /* Wii Remote A rising edge */
    uint8_t  pause;         /* Wii Remote + rising edge */
    uint8_t  activity;      /* Pointer moved > threshold or any Wii Remote button pressed */
} WiimoteInput;

typedef struct {
    int16_t      x, y;          /* Logical 427x240 GamePad touch position */
    uint8_t      down;          /* Touch currently held */
    uint8_t      pressed;       /* Rising-edge tap (debounced) */
    uint8_t      reload_pressed;/* ZL / ZR edge */
    uint8_t      pause_pressed; /* + / Start edge */
    WiimoteInput wii[2];        /* WPAD_CHAN_0 and WPAD_CHAN_1 */
} InputFrame;

typedef struct {
    uint32_t magic;
    uint32_t hi_1sq;
    uint32_t hi_2sq;
    uint32_t hi_blitz;
    uint32_t flags;         /* SAVE_FLAG_* bitmask */
} SaveData;

typedef struct {
    uint32_t score;
    uint8_t  ammo;
    uint8_t  reload_timer;  /* >0 means reloading */
    uint8_t  empty_flash;   /* >0 flashes RELOAD warning */
    uint8_t  streak;        /* Consecutive clean Sasquatch hits */
    uint8_t  max_streak;
    uint16_t hits;          /* Personal hit count (Blitz VS / stats) */
    int16_t  aim_x, aim_y;
    uint8_t  aim_visible;
    uint8_t  touch_debounce;
} PlayerState;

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
    float    x, y;
    float    vx, vy;
    float    z;             /* 0.0 (at boss) -> 1.0 (hits player!) */
    float    vz;
    uint8_t  spin;
} Snowball;

typedef struct {
    uint8_t  active;
    uint8_t  kind;          /* BonusKind */
    int16_t  x, y;
    int16_t  w, h;
    float    fx, fy;
    float    vx, vy;
    float    gravity;
    uint16_t age;
    uint8_t  dir;           /* 0=right, 1=left */
} BonusTarget;

typedef struct {
    uint8_t  active;
    uint8_t  kind;          /* HeistKind */
    uint8_t  state;         /* 0=active/moving, 1=hit flash, 2=falling/cleared */
    int16_t  x, y;
    int16_t  w, h;
    float    fx, fy;
    float    vx, vy;
    float    gravity;
    uint16_t age;
    uint16_t life;
    uint8_t  dir;           /* 0=right, 1=left */
    uint8_t  anim;
} HeistTarget;

typedef struct {
    int16_t  x, y;          /* Top-left of giant 44x56 Alpha 'Squatch */
    int8_t   vx;
    uint8_t  dir;
    uint8_t  hp;
    uint8_t  max_hp;
    uint8_t  state;         /* BossState */
    uint8_t  enraged;       /* 1 when hp <= threshold */
    uint8_t  flash;         /* Hit flash frames */
    uint8_t  anim;
    uint16_t timer;
    uint16_t throw_cd;
    uint8_t  throws_left;   /* Multi-throw burst when enraged */
} Boss;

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
    uint8_t  owner;         /* 0=P1 (gold/white), 1=P2 (cyan) */
} TapRipple;

typedef struct {
    int16_t x, y, w, h;
} Rect;

typedef struct {
    GameMode       mode;
    GameState      state;
    InputMode      input_mode;
    uint8_t        num_players;        /* 1 or 2 */
    TwoPlayerSetup p2_setup;
    uint8_t        p2_prefer_gamepad;  /* Set if players opt to put P1 on GamePad in 2P */
    uint8_t        p2_wii_chan;        /* 0 or 1: which WPAD channel drives P2 in GamePad+Wiimote */
    uint8_t        wii_connected[2];
    uint8_t        paused;
    uint8_t        muted;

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

    /* 60-Second Blitz mode */
    uint16_t  blitz_timer;      /* Counts down from BLITZ_FRAMES to 0 */
    uint8_t   blitz_last_sec;

    /* Storyline cutscenes & Bonus Stages (Charlie's Bar / Huckleberry Clay Shoot) */
    uint8_t   story_id;            /* StoryId */
    uint8_t   story_guard;         /* Brief input lock so stray fire won't skip card */
    uint16_t  cut_timer;           /* Animated getaway cutscene frame counter */
    uint8_t   cut_guard;           /* Brief input lock before cutscene can be skipped */
    uint8_t   bonus_stage_id;      /* 0=Pub 26, 1=Charlie's Bar, 2=Huckleberry Clay Shoot */
    uint16_t  bonus_timer;         /* Counts down from BONUS_STAGE_FRAMES to 0 */
    uint8_t   bonus_last_sec;
    uint16_t  bonus_saved;         /* Beers saved / clays hit */
    uint16_t  bonus_missed;        /* Beers stolen / clays dropped */
    uint16_t  bonus_spawn_cd;
    uint8_t   bonus_just_unlocked; /* 1 when a bonus stage unlocked for Location Select */

    /* Summit Ridge Boss Finale */
    Boss      boss;
    Snowball  snowballs[MAX_SNOWBALLS];
    uint8_t   player_hp;
    uint8_t   hurt_flash;       /* Red screen damage flash */
    uint8_t   boss_just_unlocked;

    /* Symmetric per-player state (p[0] = P1, p[1] = P2) */
    PlayerState p[2];

    uint8_t   muzzle_flash;     /* Brief screen impact flash */
    uint8_t   sky_warn;         /* Pink escape tint */
    uint8_t   decoy_hit_wave;

    SaveData  save;
    uint8_t   save_dirty;

    /* Frame counter & RNG */
    uint32_t  frame;
    uint32_t  rng;

    /* Rumble request frames (consumed by platform backend) */
    uint8_t   rumble_drc;
    uint8_t   rumble_wii[2];

    /* Pending audio cues (consumed by platform / synth) */
    uint8_t   pending_sfx[4];
    uint8_t   pending_sfx_count;
    uint8_t   music_track;      /* 0=ambient/off, 1=title theme, 2=boss tension, 3=Charlie's Bar rag */

    /* Title strolling Sasquatch */
    int16_t   title_sq_x;
    uint8_t   title_sq_dir;
    uint8_t   title_sq_pause;

    /* Hit / Decoy entities, Bonus targets, Bonus Stage targets, FX */
    Entity      ents[MAX_ENTITIES];
    BonusTarget bonuses[MAX_BONUSES];
    uint16_t    bonus_cd;
    HeistTarget heist[MAX_HEIST];
    Particle    parts[MAX_PARTICLES];
    ScorePopup  popups[MAX_POPUPS];
    TapRipple   ripples[MAX_RIPPLES];

    /* Screen button layout rectangles (logical 427x240) */
    uint8_t   hover_btn;        /* Highlighted button index for Wii Remote */
    uint8_t   loc_changed;      /* Signals renderer to rebuild bg_cache/fg_layer */
    uint8_t   fps;              /* Optional live FPS telemetry (0 = hidden) */
} Game;

/* Shared UI Button rects (logical 427x240) */
extern const Rect BTN_TITLE_P1;
extern const Rect BTN_TITLE_P2;
extern const Rect BTN_TITLE_1SQ;
extern const Rect BTN_TITLE_2SQ;
extern const Rect BTN_TITLE_BLITZ;
extern const Rect BTN_TITLE_LOC;
extern const Rect BTN_TITLE_LOC_2P;
extern const Rect BTN_TITLE_MUTE;

extern const Rect BTN_LOC_CARD[NUM_TOUR_LOCATIONS];
extern const Rect BTN_LOC_PUB26;
extern const Rect BTN_LOC_CHARLIE;
extern const Rect BTN_LOC_BERRY;
extern const Rect BTN_LOC_SUMMIT;
extern const Rect BTN_LOC_BACK;

extern const Rect BTN_HUD_AMMO;
extern const Rect BTN_HUD_AMMO_2P;
extern const Rect BTN_HUD_PAUSE;
extern const Rect BTN_HUD_MUTE;

extern const Rect BTN_PAUSE_RESUME;
extern const Rect BTN_PAUSE_MUTE;
extern const Rect BTN_PAUSE_TITLE;

extern const Rect BTN_DRC_SWITCH_P1;

void game_init(Game *g, const SaveData *loaded_save);
void game_step(Game *g, const InputFrame *in);
uint8_t game_pop_sfx(Game *g);
int game_is_entity_decoy(uint8_t kind);
int game_is_entity_hittable(const Entity *e);
uint8_t game_streak_mult(uint8_t streak);

/* Provided by gfx.c: returns 1 if foreground cover pixel (x,y) is opaque for cur_loc */
int gfx_is_fg_solid(LocationId loc, int x, int y);

#endif
