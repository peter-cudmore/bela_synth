#include "svf.h"
#include <libraries/math_neon/math_neon.h>

static const float PI = (float)M_PI;

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void update_svf_coeffs(SVFConfig* config, float cutoff_hz) {
    cutoff_hz = clampf(cutoff_hz, 20.0f, 20000.0f);
    float g  = tanf_neon(PI * cutoff_hz * sample_time);
    float k  = 2.0f - 2.0f * clampf(config->resonance, 0.0f, 1.0f);
    float a1 = 1.0f / (1.0f + g * (g + k));
    config->k  = k;
    config->a1 = a1;
    config->a2 = g * a1;
    config->a3 = g * g * a1;
}

void render_svf(const SVFConfig* config, const float* env_buf,
                SVFVoiceState* state, float* samples, usize n_frames) {
    // Compute effective cutoff from envelope at block start, then hold for the block.
    // env_amount is bipolar [-1, 1]. Positive sweeps cutoff up toward 20 kHz; negative sweeps down toward 20 Hz.
    float env_val = env_buf[0];
    float effective_cutoff = config->cutoff
        + env_val * config->env_amount * (20000.0f - config->cutoff);

    effective_cutoff = clampf(effective_cutoff, 20.0f, 20000.0f);

    float g  = tanf_neon(PI * effective_cutoff * sample_time);
    float k  = config->k;
    float a1 = 1.0f / (1.0f + g * (g + k));
    float a2 = g * a1;
    float a3 = g * a2;

    float ic1 = state->ic1eq;
    float ic2 = state->ic2eq;

    const int lp_mode = (config->mode == LP);

    for (usize i = 0; i < n_frames; i++) {
        float x  = samples[i];
        float v3 = x - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2  + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;

        samples[i] = lp_mode ? v2 : (x - k * v1 - v2);
    }

    state->ic1eq = ic1;
    state->ic2eq = ic2;
}
