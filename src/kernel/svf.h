#pragma once
#include "constants.h"
#include "adsr.h"
#include <messages.hpp>

// Patch-level SVF configuration.
// Call update_svf_coeffs() after changing cutoff or resonance.
struct SVFConfig {
    float cutoff     = 1000.0f; // base cutoff (Hz)
    float resonance  = 0.0f;    // 0 = no resonance, 1 = self-oscillation
    float env_amount = 0.0f;    // -1–1: bipolar envelope depth; positive sweeps cutoff up toward 20 kHz, negative sweeps down toward 20 Hz
    FilterModeEnum mode = LP;

    // Pre-computed coefficients — do not set directly
    float a1 = 0.0f;
    float a2 = 0.0f;
    float a3 = 0.0f;
    float k  = 2.0f;

    ADSRConfig env_config;
};

// Per-voice SVF integrator state.
struct SVFVoiceState {
    float ic1eq = 0.0f;
    float ic2eq = 0.0f;
};

// Recompute a1/a2/a3/k from cutoff_hz and config->resonance.
// cutoff_hz overrides config->cutoff for coefficient calculation —
// pass config->cutoff for a plain update, or a modulated value when needed.
void update_svf_coeffs(SVFConfig* config, float cutoff_hz);

// Process n_frames samples in-place for one voice.
// env_buf: per-frame filter envelope values [0, 1], length n_frames.
// Coefficients are recomputed once per block from env_buf[0].
void render_svf(const SVFConfig* config, const float* env_buf,
                SVFVoiceState* state, float* samples, usize n_frames);
