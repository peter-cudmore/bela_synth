#include "fx.h"
#include "constants.h"
#include <libraries/math_neon/math_neon.h>

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// ---- Distortion (soft clip via tanh) ----------------------------------------
// drive 0–1 maps to pre-gain 1–10. Output is normalised so drive=0 is unity,
// then scaled by the level param.

static void process_distortion(const DistortionConfig* cfg,
                                float* L, float* R, usize frames) {
    if (!cfg->enabled) return;
    float pre  = 1.0f + cfg->drive * 9.0f;
    float norm = 1.0f / tanhf_neon(pre);
    float gain = cfg->level * norm;
    for (usize i = 0; i < frames; i++) {
        L[i] = tanhf_neon(pre * L[i]) * gain;
        R[i] = tanhf_neon(pre * R[i]) * gain;
    }
}

// ---- Chorus ------------------------------------------------------------------
// Modulated stereo delay line. LFO sweeps the read position around a base delay
// of half the max depth, creating a pitch-shifted wet signal mixed back in.

static void process_chorus(const ChorusConfig* cfg, ChorusState* st,
                            float* L, float* R, usize frames) {
    if (!cfg->enabled) return;
    // depth param (0–1) → max deviation ±10 ms; base delay = 10 ms.
    float base_smp  = sample_rate * 0.010f;
    float depth_smp = cfg->depth * sample_rate * 0.010f;
    float lfo_inc   = cfg->rate / sample_rate;
    float wet = cfg->mix;
    float dry = 1.0f - wet;
    const float pi2 = 6.28318530f;

    for (usize i = 0; i < frames; i++) {
        st->buf_L[st->write_pos] = L[i];
        st->buf_R[st->write_pos] = R[i];

        float lfo   = sinf_neon(pi2 * st->lfo_phase);
        float delay = base_smp + lfo * depth_smp;

        float rf = (float)st->write_pos - delay;
        while (rf < 0.0f) rf += (float)CHORUS_BUF_LEN;
        int   ri0  = (int)rf % CHORUS_BUF_LEN;
        int   ri1  = (ri0 + 1) % CHORUS_BUF_LEN;
        float frac = rf - (float)(int)rf;

        float tapL = st->buf_L[ri0] + frac * (st->buf_L[ri1] - st->buf_L[ri0]);
        float tapR = st->buf_R[ri0] + frac * (st->buf_R[ri1] - st->buf_R[ri0]);

        L[i] = dry * L[i] + wet * tapL;
        R[i] = dry * R[i] + wet * tapR;

        st->lfo_phase += lfo_inc;
        if (st->lfo_phase >= 1.0f) st->lfo_phase -= 1.0f;
        st->write_pos = (st->write_pos + 1) % CHORUS_BUF_LEN;
    }
}

// ---- Phaser ------------------------------------------------------------------
// 4-stage 1st-order all-pass with LFO-modulated notch frequency and feedback.
// Transposed direct form II: one state variable per stage per channel.

static void process_phaser(const PhaserConfig* cfg, PhaserState* st,
                            float* L, float* R, usize frames) {
    if (!cfg->enabled) return;
    float lfo_inc = cfg->rate / sample_rate;
    float wet = cfg->mix;
    float dry = 1.0f - wet;
    // Notch sweeps 200 Hz – 4000 Hz (log scale) modulated by depth.
    float ln_ratio = logf_neon(4000.0f / 200.0f);
    const float pi2 = 6.28318530f;
    const float pi  = 3.14159265f;

    for (usize i = 0; i < frames; i++) {
        float lfo = 0.5f + 0.5f * sinf_neon(pi2 * st->lfo_phase);
        float f   = (200.0f / sample_rate) * expf_neon(lfo * cfg->depth * ln_ratio);
        float t   = tanf_neon(pi * f);
        float ap  = (t - 1.0f) / (t + 1.0f);   // Schur coefficient

        // Left: run through N_PHASER_STAGES all-pass stages with feedback.
        float xL = L[i] + cfg->feedback * st->fb_L;
        for (int s = 0; s < N_PHASER_STAGES; s++) {
            float y     = ap * xL + st->z_L[s];
            st->z_L[s]  = xL - ap * y;
            xL = y;
        }
        st->fb_L = xL;
        L[i] = dry * L[i] + wet * xL;

        // Right.
        float xR = R[i] + cfg->feedback * st->fb_R;
        for (int s = 0; s < N_PHASER_STAGES; s++) {
            float y     = ap * xR + st->z_R[s];
            st->z_R[s]  = xR - ap * y;
            xR = y;
        }
        st->fb_R = xR;
        R[i] = dry * R[i] + wet * xR;

        st->lfo_phase += lfo_inc;
        if (st->lfo_phase >= 1.0f) st->lfo_phase -= 1.0f;
    }
}

// ---- Compressor --------------------------------------------------------------
// Peak envelope follower with independent attack/release, soft-knee gain
// reduction applied equally to both channels.

static void process_compressor(const CompressorConfig* cfg, CompressorState* st,
                                float* L, float* R, usize frames) {
    if (!cfg->enabled) return;
    float atk_coef = 1.0f - expf_neon(-1.0f / (cfg->attack  * sample_rate));
    float rel_coef = 1.0f - expf_neon(-1.0f / (cfg->release * sample_rate));
    float thr_lin  = powf_neon(10.0f, cfg->threshold / 20.0f);
    float pregain  = powf_neon(10.0f, cfg->pre_gain_db / 20.0f);
    float slope    = 1.0f - 1.0f / cfg->ratio;

    for (usize i = 0; i < frames; i++) {
        float driven_L = L[i] * pregain;
        float driven_R = R[i] * pregain;
        float peak = fabsf_neon(driven_L) > fabsf_neon(driven_R) ? fabsf_neon(driven_L) : fabsf_neon(driven_R);
        float coef = (peak > st->env) ? atk_coef : rel_coef;
        st->env += coef * (peak - st->env);

        float gain = 1.0f;
        if (st->env > thr_lin) {
            float over_db = 20.0f * log10f_neon(st->env / thr_lin);
            gain = powf_neon(10.0f, -slope * over_db / 20.0f);
        }
        L[i] = driven_L * gain;
        R[i] = driven_R * gain;
    }
}

// ---- Delay -------------------------------------------------------------------
// Stereo feedback delay with wet/dry mix.

static void process_delay(const FxDelayConfig* cfg, DelayState* st,
                           float* L, float* R, usize frames) {
    if (!cfg->enabled) return;
    int delay_smp = (int)(cfg->time * sample_rate);
    if (delay_smp < 1)               delay_smp = 1;
    if (delay_smp >= DELAY_BUF_LEN)  delay_smp = DELAY_BUF_LEN - 1;
    float wet = cfg->mix;
    float dry = 1.0f - wet;

    for (usize i = 0; i < frames; i++) {
        int   rp   = (st->write_pos - delay_smp + DELAY_BUF_LEN) % DELAY_BUF_LEN;
        float tapL = st->buf_L[rp];
        float tapR = st->buf_R[rp];

        st->buf_L[st->write_pos] = L[i] + cfg->feedback * tapL;
        st->buf_R[st->write_pos] = R[i] + cfg->feedback * tapR;

        L[i] = dry * L[i] + wet * tapL;
        R[i] = dry * R[i] + wet * tapR;

        st->write_pos = (st->write_pos + 1) % DELAY_BUF_LEN;
    }
}

// ---- Public API --------------------------------------------------------------

void fx_process(const EffectsConfig* cfg, EffectsState* state,
                float* buffer, usize frames) {
    // Deinterleave into planar buffers (reuse static scratch — single RT thread).
    static float L[MAX_FRAMES];
    static float R[MAX_FRAMES];
    for (usize i = 0; i < frames; i++) {
        L[i] = buffer[i * 2];
        R[i] = buffer[i * 2 + 1];
    }

    process_distortion(&cfg->distortion, L, R, frames);
    process_chorus    (&cfg->chorus,     &state->chorus, L, R, frames);
    process_phaser    (&cfg->phaser,     &state->phaser, L, R, frames);
    process_compressor(&cfg->compressor, &state->comp,   L, R, frames);
    process_delay     (&cfg->delay,      &state->delay,  L, R, frames);

    for (usize i = 0; i < frames; i++) {
        buffer[i * 2]     = L[i];
        buffer[i * 2 + 1] = R[i];
    }
}
