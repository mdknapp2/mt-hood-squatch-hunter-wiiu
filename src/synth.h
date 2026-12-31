#ifndef SYNTH_H
#define SYNTH_H

#include <stdint.h>
#include "game.h"

#define SYNTH_RATE 48000

void synth_init(void);
void synth_set_music(uint8_t track);
void synth_set_location(LocationId loc, uint8_t ambient_on);
void synth_set_muted(uint8_t muted);
void synth_play_sfx(SfxId id);
void synth_render_mono(int16_t *out, int samples);

#endif
