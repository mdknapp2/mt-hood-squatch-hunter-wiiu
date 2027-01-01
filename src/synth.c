#include "synth.h"
#include <math.h>
#include <string.h>

#define TWO_PI 6.28318530717958647692f

typedef struct {
    SfxId    id;
    uint32_t sample_pos;
    uint32_t total_samples;
    float    phase;
    float    phase2;
    float    env1;
    float    decay1;
    float    env2;
    float    decay2;
    float    freq;
    float    freq_decay;
} SfxState;

static SfxState sfx;
static uint8_t  music_on = 0;
static uint8_t  muted = 0;
static uint8_t  amb_on = 0;
static LocationId amb_loc = LOC_RESORT;

static float mus_phase1 = 0.0f;
static float mus_phase2 = 0.0f;
static uint32_t mus_sample = 0;
static uint32_t amb_sample = 0;
static float amb_phase1 = 0.0f;
static float amb_phase2 = 0.0f;
static uint32_t noise_lfsr = 0xACE1u;

static inline float next_noise(void) {
    uint32_t bit = ((noise_lfsr >> 0) ^ (noise_lfsr >> 2) ^ (noise_lfsr >> 3) ^ (noise_lfsr >> 5)) & 1u;
    noise_lfsr = (noise_lfsr >> 1) | (bit << 15);
    return ((float)(noise_lfsr & 0xFFFFu) * (1.0f / 32767.5f)) - 1.0f;
}

static inline float sq_wave(float ph, float duty) {
    return (ph < duty) ? 1.0f : -1.0f;
}

static inline float tri_wave(float ph) {
    return (ph < 0.5f) ? (4.0f * ph - 1.0f) : (3.0f - 4.0f * ph);
}

static inline float wrap_phase(float p) {
    if (p >= 1.0f) p -= (float)((int)p);
    return p;
}

/* Title theme: jaunty 32-step "Mt. Hood Trail Rag" in C major / pentatonic */
static const float TITLE_MEL[32] = {
    329.63f, 392.00f, 440.00f, 523.25f, 587.33f, 523.25f, 440.00f, 392.00f,
    329.63f, 392.00f, 440.00f,   0.00f, 392.00f, 440.00f, 523.25f,   0.00f,
    659.25f, 783.99f, 659.25f, 523.25f, 587.33f, 523.25f, 440.00f, 392.00f,
    440.00f, 523.25f, 587.33f, 392.00f, 523.25f,   0.00f,   0.00f,   0.00f,
};
static const float TITLE_BASS[32] = {
    130.81f,   0.00f, 196.00f,   0.00f, 130.81f,   0.00f, 196.00f,   0.00f,
    174.61f,   0.00f, 130.81f,   0.00f, 196.00f,   0.00f, 146.83f,   0.00f,
    130.81f,   0.00f, 196.00f,   0.00f, 174.61f,   0.00f, 130.81f,   0.00f,
    196.00f,   0.00f, 146.83f,   0.00f, 130.81f,   0.00f, 130.81f,   0.00f,
};

/* Summit Ridge Boss Battle: driving 16-step D minor alpine boss loop */
static const float BOSS_MEL[16] = {
    293.66f, 349.23f, 440.00f, 349.23f, 466.16f, 440.00f, 349.23f, 329.63f,
    293.66f, 440.00f, 523.25f, 466.16f, 440.00f, 349.23f, 329.63f,   0.00f,
};
static const float BOSS_BASS[16] = {
    146.83f, 146.83f, 174.61f, 146.83f, 116.54f, 116.54f, 130.81f, 130.81f,
    146.83f, 146.83f, 174.61f, 174.61f, 116.54f, 130.81f, 110.00f, 130.81f,
};

/* Charlie's Bar / Bonus Stage: bouncy 16-step G major mountain-pub honky-tonk rag */
static const float TAVERN_MEL[16] = {
    392.00f, 493.88f, 587.33f, 659.25f, 587.33f, 493.88f, 440.00f, 493.88f,
    523.25f, 659.25f, 587.33f, 493.88f, 440.00f, 392.00f, 493.88f, 587.33f,
};
static const float TAVERN_BASS[16] = {
    196.00f, 146.83f, 196.00f, 146.83f, 196.00f, 146.83f, 146.83f, 196.00f,
    130.81f, 196.00f, 130.81f, 196.00f, 146.83f, 196.00f, 146.83f,   0.00f,
};

void synth_init(void) {
    memset(&sfx, 0, sizeof(sfx));
    music_on = 0;
    muted = 0;
    amb_on = 0;
    mus_phase1 = mus_phase2 = 0.0f;
    amb_phase1 = amb_phase2 = 0.0f;
    mus_sample = amb_sample = 0;
    noise_lfsr = 0xACE1u;
}

void synth_set_music(uint8_t track) {
    if (music_on != track) {
        music_on = track;
        mus_sample = 0;
    }
}

void synth_set_location(LocationId loc, uint8_t ambient_on) {
    amb_loc = loc;
    amb_on = ambient_on;
}

void synth_set_muted(uint8_t m) {
    muted = m;
}

void synth_play_sfx(SfxId id) {
    if (id == SFX_NONE) return;
    sfx.id = id;
    sfx.sample_pos = 0;
    sfx.phase = 0.0f;
    sfx.phase2 = 0.0f;
    sfx.env1 = 1.0f;
    sfx.decay1 = 1.0f;
    sfx.env2 = 1.0f;
    sfx.decay2 = 1.0f;
    sfx.freq = 180.0f;
    sfx.freq_decay = 1.0f;
    switch (id) {
        case SFX_SHOT:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.20f);
            sfx.decay1 = 0.9995001f;     /* exp(-24/48000) */
            sfx.decay2 = 0.9996251f;     /* exp(-18/48000) */
            sfx.freq = 180.0f;
            sfx.freq_decay = 0.9995418f; /* exp(-22/48000) */
            break;
        case SFX_EMPTY:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.06f);
            sfx.decay1 = 0.9980228f;     /* exp(-95/48000) */
            break;
        case SFX_RELOAD:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.26f);
            sfx.decay1 = 0.9991254f;     /* exp(-42/48000) */
            sfx.decay2 = 0.9992919f;     /* exp(-34/48000) */
            break;
        case SFX_HIT:      sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.34f); break;
        case SFX_GOLDEN:   sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.50f); break;
        case SFX_DECOY:    sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.38f); break;
        case SFX_LAUGH:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.62f);
            sfx.decay1 = 0.9995418f;     /* exp(-22/48000) */
            break;
        case SFX_RUSTLE:   sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.14f); break;
        case SFX_BLIP:     sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.06f); break;
        case SFX_CLEAR:    sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.85f); break;
        case SFX_PERFECT:  sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.72f); break;
        case SFX_GAMEOVER: sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.90f); break;
        case SFX_BOSS_ROAR:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.70f);
            sfx.freq = 145.0f;
            sfx.freq_decay = 0.999975f;
            sfx.decay1 = 0.999935f;
            break;
        case SFX_BOSS_HIT:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.22f);
            sfx.freq = 320.0f;
            sfx.freq_decay = 0.99975f;
            sfx.decay1 = 0.999625f;
            break;
        case SFX_SNOWBALL:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.18f);
            sfx.freq = 540.0f;
            sfx.freq_decay = 0.99965f;
            sfx.decay1 = 0.99955f;
            break;
        case SFX_PLAYER_HURT:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.34f);
            sfx.freq = 150.0f;
            sfx.freq_decay = 0.99978f;
            sfx.decay1 = 0.99972f;
            break;
        case SFX_TIMER_TICK:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.05f);
            break;
        case SFX_BONUS:
            sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.28f);
            break;
        default:           sfx.total_samples = 0; sfx.id = SFX_NONE; break;
    }
}

static float render_sfx_sample(void) {
    if (sfx.id == SFX_NONE || sfx.sample_pos >= sfx.total_samples) {
        sfx.id = SFX_NONE;
        return 0.0f;
    }
    const float inv_sr = 1.0f / (float)SYNTH_RATE;
    float p = (float)sfx.sample_pos / (float)sfx.total_samples;
    float out = 0.0f;

    switch (sfx.id) {
        case SFX_SHOT: {
            float n = next_noise() * sfx.env1 * 0.70f;
            float f = sfx.freq + 45.0f;
            sfx.phase = wrap_phase(sfx.phase + f * inv_sr);
            out = n + tri_wave(sfx.phase) * sfx.env2 * 0.55f;
            sfx.env1 *= sfx.decay1;
            sfx.env2 *= sfx.decay2;
            sfx.freq *= sfx.freq_decay;
            break;
        }
        case SFX_EMPTY:
            out = next_noise() * sfx.env1 * 0.40f;
            sfx.env1 *= sfx.decay1;
            break;

        case SFX_RELOAD: {
            /* Crisp two-stage shotgun pump/click! */
            const uint32_t stage2_pos = (uint32_t)(SYNTH_RATE * 0.11f);
            if (sfx.sample_pos < stage2_pos) {
                sfx.phase = wrap_phase(sfx.phase + 290.0f * inv_sr);
                out = (next_noise() * 0.35f + sq_wave(sfx.phase, 0.5f) * 0.25f) * sfx.env1;
                sfx.env1 *= sfx.decay1;
            } else {
                sfx.phase = wrap_phase(sfx.phase + 480.0f * inv_sr);
                out = (next_noise() * 0.30f + sq_wave(sfx.phase, 0.5f) * 0.35f) * sfx.env2;
                sfx.env2 *= sfx.decay2;
            }
            break;
        }

        case SFX_HIT: {
            float t = (float)sfx.sample_pos * inv_sr;
            float f = (t < 0.10f) ? (620.0f - t * 2800.0f) : (t < 0.21f ? 659.25f : 880.00f);
            sfx.phase = wrap_phase(sfx.phase + f * inv_sr);
            out = sq_wave(sfx.phase, 0.5f) * (1.0f - p) * 0.40f;
            break;
        }

        case SFX_GOLDEN: {
            static const float arp[6] = {523.25f, 659.25f, 783.99f, 1046.50f, 1318.51f, 1567.98f};
            int idx = (int)(p * 6.0f);
            if (idx > 5) idx = 5;
            sfx.phase = wrap_phase(sfx.phase + arp[idx] * inv_sr);
            out = (sq_wave(sfx.phase, 0.25f) * 0.36f + tri_wave(sfx.phase) * 0.22f) * (1.0f - p * 0.7f);
            break;
        }

        case SFX_DECOY: {
            /* Comic low buzzer "uh-oh!" */
            float f = (sfx.sample_pos < (uint32_t)(SYNTH_RATE * 0.18f)) ? 165.0f : 122.0f;
            sfx.phase = wrap_phase(sfx.phase + f * inv_sr);
            out = sq_wave(sfx.phase, 0.5f) * (1.0f - p) * 0.45f;
            break;
        }

        case SFX_LAUGH: {
            /* Cheeky "Heh-heh-heh-heh!" */
            const uint32_t seg_len = (uint32_t)(SYNTH_RATE * 0.095f);
            uint32_t seg = sfx.sample_pos / seg_len;
            if ((sfx.sample_pos % seg_len) == 0) sfx.env1 = 1.0f;
            float f = (seg & 1u) ? 310.0f : 395.0f;
            sfx.phase = wrap_phase(sfx.phase + f * inv_sr);
            out = sq_wave(sfx.phase, 0.25f) * sfx.env1 * 0.38f;
            sfx.env1 *= sfx.decay1;
            break;
        }

        case SFX_RUSTLE: {
            /* Smooth parabolic bell 4*p*(1-p) instead of sinf(p*pi) */
            float bell = 4.0f * p * (1.0f - p);
            out = next_noise() * bell * 0.20f;
            break;
        }

        case SFX_BLIP:
            sfx.phase = wrap_phase(sfx.phase + 720.0f * inv_sr);
            out = sq_wave(sfx.phase, 0.5f) * (1.0f - p) * 0.26f;
            break;

        case SFX_CLEAR: {
            static const float fan[5] = {523.25f, 659.25f, 783.99f, 1046.50f, 1046.50f};
            int idx = (int)(p * 5.0f);
            if (idx > 4) idx = 4;
            sfx.phase = wrap_phase(sfx.phase + fan[idx] * inv_sr);
            out = sq_wave(sfx.phase, 0.5f) * (1.0f - p * 0.45f) * 0.34f;
            break;
        }

        case SFX_PERFECT: {
            static const float pf[8] = {523.25f, 659.25f, 783.99f, 1046.50f, 783.99f, 1046.50f, 1318.51f, 1567.98f};
            int idx = (int)(p * 8.0f);
            if (idx > 7) idx = 7;
            sfx.phase = wrap_phase(sfx.phase + pf[idx] * inv_sr);
            out = sq_wave(sfx.phase, 0.5f) * (1.0f - p * 0.5f) * 0.36f;
            break;
        }

        case SFX_GAMEOVER: {
            static const float go[4] = {392.00f, 349.23f, 329.63f, 261.63f};
            int idx = (int)(p * 4.0f);
            if (idx > 3) idx = 3;
            sfx.phase = wrap_phase(sfx.phase + go[idx] * inv_sr);
            out = sq_wave(sfx.phase, 0.25f) * (1.0f - p * 0.55f) * 0.34f;
            break;
        }

        case SFX_BOSS_ROAR: {
            /* Deep growling Yeti/Alpha 'Squatch roar! */
            sfx.phase = wrap_phase(sfx.phase + sfx.freq * inv_sr);
            sfx.phase2 = wrap_phase(sfx.phase2 + (sfx.freq * 0.52f) * inv_sr);
            float bell = (p < 0.15f) ? (p / 0.15f) : (1.0f - (p - 0.15f) / 0.85f);
            out = (sq_wave(sfx.phase, 0.35f) * 0.30f + tri_wave(sfx.phase2) * 0.25f + next_noise() * 0.24f) * bell;
            sfx.freq *= sfx.freq_decay;
            break;
        }

        case SFX_BOSS_HIT: {
            /* Heavy meaty thud + armor crack */
            sfx.phase = wrap_phase(sfx.phase + sfx.freq * inv_sr);
            out = (sq_wave(sfx.phase, 0.5f) * 0.38f + next_noise() * 0.28f) * sfx.env1;
            sfx.freq *= sfx.freq_decay;
            sfx.env1 *= sfx.decay1;
            break;
        }

        case SFX_SNOWBALL: {
            /* Crisp icy whoosh / shatter */
            sfx.phase = wrap_phase(sfx.phase + sfx.freq * inv_sr);
            out = (next_noise() * 0.38f + tri_wave(sfx.phase) * 0.24f) * sfx.env1;
            sfx.freq *= sfx.freq_decay;
            sfx.env1 *= sfx.decay1;
            break;
        }

        case SFX_PLAYER_HURT: {
            /* Heavy impact crunch + low warning buzz */
            sfx.phase = wrap_phase(sfx.phase + sfx.freq * inv_sr);
            out = (sq_wave(sfx.phase, 0.5f) * 0.42f + next_noise() * 0.40f) * sfx.env1;
            sfx.freq *= sfx.freq_decay;
            sfx.env1 *= sfx.decay1;
            break;
        }

        case SFX_TIMER_TICK:
            sfx.phase = wrap_phase(sfx.phase + 980.0f * inv_sr);
            out = sq_wave(sfx.phase, 0.5f) * (1.0f - p) * 0.22f;
            break;

        case SFX_BONUS: {
            static const float notes[4] = {659.25f, 880.00f, 1174.66f, 1567.98f};
            int idx = (int)(p * 4.0f);
            if (idx > 3) idx = 3;
            sfx.phase = wrap_phase(sfx.phase + notes[idx] * inv_sr);
            out = (sq_wave(sfx.phase, 0.25f) * 0.30f + tri_wave(sfx.phase) * 0.22f) * (1.0f - p * 0.55f);
            break;
        }

        default:
            break;
    }

    /* Smooth tail fade-out prevents clicks & guarantees exact 0.0f end! */
    if (p > 0.90f) out *= (1.0f - p) * 10.0f;
    sfx.sample_pos++;
    if (sfx.sample_pos >= sfx.total_samples) {
        sfx.id = SFX_NONE;
    }
    return out;
}

static float render_ambient_sample(void) {
    if (!amb_on) return 0.0f;
    const float inv_sr = 1.0f / (float)SYNTH_RATE;
    amb_sample++;
    switch (amb_loc) {
        case LOC_RAMONA:
            /* Soft misty waterfall hush */
            return next_noise() * 0.025f;
        case LOC_TIMBERLINE: {
            /* Gentle alpine breeze swell using triangle LFO (no sinf!) */
            amb_phase1 = wrap_phase(amb_phase1 + 0.11f * inv_sr);
            float lfo = 0.5f + 0.5f * tri_wave(amb_phase1);
            return next_noise() * (0.012f + 0.018f * lfo);
        }
        case LOC_SUMMIT: {
            /* Howling Summit Ridge blizzard gust */
            amb_phase1 = wrap_phase(amb_phase1 + 0.26f * inv_sr);
            float lfo = 0.5f + 0.5f * tri_wave(amb_phase1);
            return next_noise() * (0.028f + 0.032f * lfo);
        }
        case LOC_LOSTLAKE: {
            /* Quiet night cricket chirp pulses (no sinf/fmodf!) */
            const uint32_t period = (uint32_t)(SYNTH_RATE * 1.8f);
            const uint32_t chirp_len = (uint32_t)(SYNTH_RATE * 0.08f);
            uint32_t cyc = amb_sample % period;
            if (cyc < chirp_len) {
                float u = (float)cyc / (float)chirp_len;
                float bell = 4.0f * u * (1.0f - u);
                amb_phase2 = wrap_phase(amb_phase2 + 4200.0f * inv_sr);
                return tri_wave(amb_phase2) * bell * 0.028f;
            }
            return 0.0f;
        }
        case LOC_RESORT: {
            /* Gentle Welches golf fairway breeze + occasional morning bird chirp */
            const uint32_t period = (uint32_t)(SYNTH_RATE * 3.2f);
            const uint32_t chirp_len = (uint32_t)(SYNTH_RATE * 0.11f);
            uint32_t cyc = amb_sample % period;
            float mix = next_noise() * 0.008f;
            if (cyc < chirp_len) {
                float u = (float)cyc / (float)chirp_len;
                float bell = 4.0f * u * (1.0f - u);
                float f = 1950.0f + u * 650.0f;
                amb_phase2 = wrap_phase(amb_phase2 + f * inv_sr);
                mix += tri_wave(amb_phase2) * bell * 0.022f;
            }
            return mix;
        }
        default:
            /* Trillium dawn lake quiet air */
            return next_noise() * 0.010f;
    }
}

void synth_render_mono(int16_t *out, int samples) {
    int i;
    float inv_sr = 1.0f / (float)SYNTH_RATE;
    uint32_t step_len = (uint32_t)(SYNTH_RATE * 0.185f);      /* ~162 BPM title rag */
    uint32_t boss_step_len = (uint32_t)(SYNTH_RATE * 0.135f); /* Faster urgent boss beat */

    if (muted) {
        memset(out, 0, (size_t)samples * sizeof(int16_t));
        /* Still advance SFX clock so finished cues don't replay on unmute */
        for (i = 0; i < samples; i++) (void)render_sfx_sample();
        return;
    }

    for (i = 0; i < samples; i++) {
        float mix = 0.0f;

        if (music_on == 1) {
            uint32_t step = (mus_sample / step_len) % 32;
            float mel_f = TITLE_MEL[step];
            float bas_f = TITLE_BASS[step];
            float env = 1.0f - 0.55f * ((float)(mus_sample % step_len) / (float)step_len);
            if (mel_f > 0.0f) {
                mus_phase1 = wrap_phase(mus_phase1 + mel_f * inv_sr);
                mix += sq_wave(mus_phase1, 0.5f) * env * 0.16f;
            }
            if (bas_f > 0.0f) {
                mus_phase2 = wrap_phase(mus_phase2 + bas_f * inv_sr);
                mix += tri_wave(mus_phase2) * env * 0.22f;
            }
            mus_sample++;
        } else if (music_on == 2) {
            uint32_t step = (mus_sample / boss_step_len) % 16;
            float mel_f = BOSS_MEL[step];
            float bas_f = BOSS_BASS[step];
            float env = 1.0f - 0.45f * ((float)(mus_sample % boss_step_len) / (float)boss_step_len);
            if (mel_f > 0.0f) {
                mus_phase1 = wrap_phase(mus_phase1 + mel_f * inv_sr);
                mix += sq_wave(mus_phase1, 0.25f) * env * 0.12f;
            }
            if (bas_f > 0.0f) {
                mus_phase2 = wrap_phase(mus_phase2 + bas_f * inv_sr);
                mix += tri_wave(mus_phase2) * env * 0.18f;
            }
            mus_sample++;
            mix += render_ambient_sample();
        } else if (music_on == 3) {
            uint32_t tlen = (uint32_t)(SYNTH_RATE * 0.145f);
            uint32_t step = (mus_sample / tlen) % 16;
            float mel_f = TAVERN_MEL[step];
            float bas_f = TAVERN_BASS[step];
            float env = 1.0f - 0.50f * ((float)(mus_sample % tlen) / (float)tlen);
            if (mel_f > 0.0f) {
                mus_phase1 = wrap_phase(mus_phase1 + mel_f * inv_sr);
                mix += sq_wave(mus_phase1, 0.35f) * env * 0.13f;
            }
            if (bas_f > 0.0f) {
                mus_phase2 = wrap_phase(mus_phase2 + bas_f * inv_sr);
                mix += tri_wave(mus_phase2) * env * 0.19f;
            }
            mus_sample++;
        } else {
            mix += render_ambient_sample();
        }

        mix += render_sfx_sample();

        if (mix > 0.98f) mix = 0.98f;
        if (mix < -0.98f) mix = -0.98f;
        out[i] = (int16_t)(mix * 28000.0f);
    }
}
