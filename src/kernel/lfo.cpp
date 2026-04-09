#include "lfo.h"
#include <libraries/math_neon/math_neon.h>

void render_lfo_into(const LfoConfig* cfg, LfoState* state, float* out, usize frames) {
    const float phase_inc = cfg->rate_hz * sample_time;
    float phase = state->phase;

    for (usize i = 0; i < frames; i++) {
        float s;
        switch (cfg->waveform) {
            case LFO_SIN:
                s = sinf_neon(6.2831853f * phase);
                break;
            case LFO_TRI:
                s = (phase < 0.5f) ? (4.0f * phase - 1.0f) : (3.0f - 4.0f * phase);
                break;
            case LFO_SAW:
                s = 2.0f * phase - 1.0f;
                break;
            case LFO_SQR:
            default:
                s = (phase < 0.5f) ? 1.0f : -1.0f;
                break;
        }
        out[i] = s;
        phase += phase_inc;
        if (phase >= 1.0f) phase -= 1.0f;
    }
    state->phase = phase;
}

void lfo_retrigger(LfoState* state) {
    state->phase = 0.0f;
}
