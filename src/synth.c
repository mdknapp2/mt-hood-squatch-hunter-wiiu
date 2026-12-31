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
} SfxState;

static SfxState sfx;
static uint8_t  music_on = 0;
static uint8_t  muted = 0;
static uint8_t  amb_on = 0;
static LocationId amb_loc = LOC_TRILLIUM;

static float mus_phase1 = 0.0f;
static float mus_phase2 = 0.0f;
static uint32_t mus_sample = 0;
static uint32_t amb_sample = 0;
static uint32_t noise_lfsr = 0xACE1u;

static inline float next_noise(void) {
    uint32_t bit = ((noise_lfsr >> 0) ^ (noise_lfsr >> 2) ^ (noise_lfsr >> 3) ^ (noise_lfsr >> 5)) & 1u;
    noise_lfsr = (noise_lfsr >> 1) | (bit << 15);
    return ((float)(noise_lfsr & 0xFFFFu) / 32767.5f) - 1.0f;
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

void synth_init(void) {
    memset(&sfx, 0, sizeof(sfx));
    music_on = 0;
    muted = 0;
    amb_on = 0;
    mus_phase1 = mus_phase2 = 0.0f;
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
    switch (id) {
        case SFX_SHOT:     sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.20f); break;
        case SFX_EMPTY:    sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.06f); break;
        case SFX_RELOAD:   sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.26f); break;
        case SFX_HIT:      sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.34f); break;
        case SFX_GOLDEN:   sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.50f); break;
        case SFX_DECOY:    sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.38f); break;
        case SFX_LAUGH:    sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.62f); break;
        case SFX_RUSTLE:   sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.14f); break;
        case SFX_BLIP:     sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.06f); break;
        case SFX_CLEAR:    sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.85f); break;
        case SFX_PERFECT:  sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.72f); break;
        case SFX_GAMEOVER: sfx.total_samples = (uint32_t)(SYNTH_RATE * 0.90f); break;
        default:           sfx.total_samples = 0; sfx.id = SFX_NONE; break;
    }
}

static float render_sfx_sample(void) {
    if (sfx.id == SFX_NONE || sfx.sample_pos >= sfx.total_samples) {
        sfx.id = SFX_NONE;
        return 0.0f;
    }
    float t = (float)sfx.sample_pos / (float)SYNTH_RATE;
    float p = (float)sfx.sample_pos / (float)sfx.total_samples;
    float out = 0.0f;
    float inv_sr = 1.0f / (float)SYNTH_RATE;

    switch (sfx.id) {
        case SFX_SHOT: {
            float n = next_noise() * expf(-t * 24.0f) * 0.70f;
            float freq = 180.0f * expf(-t * 22.0f) + 45.0f;
            sfx.phase = wrap_phase(sfx.phase + freq * inv_sr);
            out = n + tri_wave(sfx.phase) * expf(-t * 18.0f) * 0.55f;
            break;
        }
        case SFX_EMPTY:
            out = next_noise() * expf(-t * 95.0f) * 0.40f;
            break;

        case SFX_RELOAD: {
            /* Crisp two-stage shotgun pump/click! */
            if (t < 0.11f) {
                float lt = t;
                sfx.phase = wrap_phase(sfx.phase + 290.0f * inv_sr);
                out = (next_noise() * 0.35f + sq_wave(sfx.phase, 0.5f) * 0.25f) * expf(-lt * 42.0f);
            } else {
                float lt = t - 0.11f;
                sfx.phase = wrap_phase(sfx.phase + 480.0f * inv_sr);
                out = (next_noise() * 0.30f + sq_wave(sfx.phase, 0.5f) * 0.35f) * expf(-lt * 34.0f);
            }
            break;
        }

        case SFX_HIT: {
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
            float f = (t < 0.18f) ? 165.0f : 122.0f;
            sfx.phase = wrap_phase(sfx.phase + f * inv_sr);
            out = sq_wave(sfx.phase, 0.5f) * (1.0f - p) * 0.45f;
            break;
        }

        case SFX_LAUGH: {
            /* Cheeky "Heh-heh-heh-heh!" */
            int seg = (int)(t / 0.095f);
            float lt = t - seg * 0.095f;
            float f = (seg & 1) ? 310.0f : 395.0f;
            sfx.phase = wrap_phase(sfx.phase + f * inv_sr);
            out = sq_wave(sfx.phase, 0.25f) * expf(-lt * 22.0f) * 0.38f;
            break;
        }

        case SFX_RUSTLE:
            out = next_noise() * sinf(p * 3.14159f) * 0.20f;
            break;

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

        default:
            break;
    }

    /* Smooth tail fade-out prevents clicks & guarantees exact 0.0f end! */
    if (p > 0.90f) out *= (1.0f - p) / 0.10f;
    sfx.sample_pos++;
    if (sfx.sample_pos >= sfx.total_samples) {
        sfx.id = SFX_NONE;
    }
    return out;
}

static float render_ambient_sample(void) {
    if (!amb_on) return 0.0f;
    float t = (float)amb_sample / (float)SYNTH_RATE;
    amb_sample++;
    switch (amb_loc) {
        case LOC_RAMONA:
            /* Soft misty waterfall hush */
            return next_noise() * 0.025f;
        case LOC_TIMBERLINE:
            /* Gentle alpine breeze swell */
            return next_noise() * (0.015f + 0.015f * sinf(t * 0.7f));
        case LOC_LOSTLAKE: {
            /* Quiet night cricket chirp pulses */
            float cyc = fmodf(t, 1.8f);
            if (cyc < 0.08f) {
                return sinf(t * TWO_PI * 4200.0f) * sinf(cyc / 0.08f * 3.14159f) * 0.028f;
            }
            return 0.0f;
        }
        default:
            /* Trillium dawn lake quiet air */
            return next_noise() * 0.010f;
    }
}

void synth_render_mono(int16_t *out, int samples) {
    int i;
    float inv_sr = 1.0f / (float)SYNTH_RATE;
    uint32_t step_len = (uint32_t)(SYNTH_RATE * 0.185f); /* ~162 BPM eighth notes */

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
        } else {
            mix += render_ambient_sample();
        }

        mix += render_sfx_sample();

        if (mix > 0.98f) mix = 0.98f;
        if (mix < -0.98f) mix = -0.98f;
        out[i] = (int16_t)(mix * 28000.0f);
    }
}
