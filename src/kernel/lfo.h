#pragma once
#include "constants.h"
#include <messages.hpp>

struct LfoState {
    float phase = 0.0f;   // 0..1
};

// Render LFO into a plain float array (bipolar -1..+1 output).
void render_lfo_into(const LfoConfig* cfg, LfoState* state, float* out, usize frames);

// Reset phase to 0 — call on note-on when cfg->retrigger is true.
void lfo_retrigger(LfoState* state);
