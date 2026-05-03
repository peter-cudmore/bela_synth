#include "osc.h"
#include "../utils.h"

#include "constants.h"
#include "synth.h"


static const float band_limit_proportion = 0.48f;
static const float twopi = 2.0f * (float)M_PI;
static const float one_on_twopi = 0.5f / (float)M_PI;

static const float integrator_a = 0.999773268f;
static const float integrator_k = 3300.0f * (1.0f - integrator_a);

static const float fi_min = 0.05f * (float)M_PI;
static const float fi_max = 0.45f * (float)M_PI;


static void reset(OscillatorArrayState* /*state*/, usize /*channel*/) {}

static void set_frequency(OscillatorVoiceConfig* cfg, float f) {
    cfg->phase_increment = twopi * sample_time * f;
    float band_limit_frequency = sample_rate * band_limit_proportion;
    float m = (2.0f * (int)(((int)(band_limit_frequency / f) - 1.0f) * 0.5f) + 1.0f);
    cfg->m = m;
    cfg->attenuation = 0.5f / m;
    cfg->band_limit_factor = 2.0f * m + 1.0f;
}


void copy_voice(usize from, usize to,
    OscillatorVoiceConfig* voice_config,
    OscillatorArrayState* state
) {
    for (usize osc = 0; osc < N_OSCS; osc++) {
        usize from_idx = from * N_OSCS + osc;
        usize to_idx   = to   * N_OSCS + osc;
        voice_config[to_idx] = voice_config[from_idx];
        state->phase[to_idx]       = state->phase[from_idx];
        state->accumulator[to_idx] = state->accumulator[from_idx];
    }
}

void update_frequency(
    uint8_t note,
    usize voice,
    uint8_t osc,
    const OscillatorArrayConfig* array_config,
    OscillatorVoiceConfig* voice_config
) {
    float freq = midi_to_freq(note);
    float tune = static_cast<float>(array_config->coarse[osc]) + array_config->fine[osc];
    freq *= powf(2.0f, tune / 12.0f);
    set_frequency(voice_config + voice * N_OSCS + osc, freq);
}

void update_voice_pitch(
    float note,
    usize channel,
    const OscillatorArrayConfig* array_config,
    OscillatorVoiceConfig* voice_config,
    float detune_cents,
    const float* osc_note_offsets) {
    for (usize u = 0; u < N_UNISON; u++) {
        float spread = (N_UNISON > 1) ? ((float)u / (float)(N_UNISON - 1) - 0.5f) : 0.0f;
        float detune_st = spread * detune_cents / 100.0f;
        usize voice = channel * N_UNISON + u;
        for (usize osc = 0; osc < N_OSCS; osc++) {
            float note_offset = osc_note_offsets ? osc_note_offsets[osc] : 0.0f;
            float base_note = note + note_offset;
            float base_freq = 440.0f * powf_neon(2.0f, (base_note - 69.0f) / 12.0f);
            float tune = (float)array_config->coarse[osc] + array_config->fine[osc] + detune_st;
            float freq = base_freq * powf_neon(2.0f, tune / 12.0f);
            set_frequency(voice_config + voice * N_OSCS + osc, freq);
        }
    }
}

void start_oscillators(uint8_t note, float vel,
    usize channel,
    const OscillatorArrayConfig* array_config,
    OscillatorVoiceConfig* voice_config,
    OscillatorArrayState* state,
    float detune_cents
) {
    reset(state, channel);
    float base_freq = midi_to_freq(note);
    for (usize u = 0; u < N_UNISON; u++) {
        float spread = (N_UNISON > 1) ? ((float)u / (float)(N_UNISON - 1) - 0.5f) : 0.0f;
        float detune_st = spread * detune_cents / 100.0f;
        usize voice = channel * N_UNISON + u;
        for (usize osc = 0; osc < N_OSCS; osc++) {
            float tune = (float)array_config->coarse[osc] + array_config->fine[osc] + detune_st;
            float freq = base_freq * powf_neon(2.0f, tune / 12.0f);
            set_frequency(voice_config + voice * N_OSCS + osc, freq);
        }
    }
}


static inline float calculate_theta_upper(float theta, float band_limit_factor) {
    float upper = (theta + (float)M_PI) * band_limit_factor;
    float offset = twopi * (int)(upper * one_on_twopi);
    return upper - offset - (float)M_PI;
}

static inline float wrap_pi(float phase) {
    if (phase > (float)M_PI) {
        return phase - twopi;
    }
    return phase;
}


static void render_sin(
    const OscillatorVoiceConfig* cfg,
    OscillatorArrayState* state,
    usize idx,
    float* out,
    usize frames
) {
    float phase = state->phase[idx];
    for (usize n = 0; n < frames; n++) {
        out[n] = sinf_neon(phase);
        phase = wrap_pi(phase + cfg->phase_increment);
    }
    state->phase[idx] = phase;
}

static void render_saw(
    const OscillatorVoiceConfig* cfg,
    OscillatorArrayState* state,
    usize idx,
    float* out,
    usize frames
) {
    float phase = state->phase[idx];
    float acc   = state->accumulator[idx];
    for (usize n = 0; n < frames; n++) {
        float a       = 0.5f * phase;
        float a_upper = calculate_theta_upper(a, cfg->band_limit_factor);
        float pulses  = cfg->attenuation * (1.0f + cosf_neon(a_upper) / cosf_neon(a));
        acc    = pulses + integrator_a * acc;
        out[n] = integrator_k * acc;
        phase  = wrap_pi(phase + cfg->phase_increment);
    }
    state->phase[idx]       = phase;
    state->accumulator[idx] = acc;
}

static void render_sqr(
    const OscillatorVoiceConfig* cfg,
    OscillatorArrayState* state,
    usize idx,
    float* out,
    usize frames
) {
    float phase = state->phase[idx];
    float acc   = state->accumulator[idx];
    // fi is constant for the block — hoist out of the loop.
    const float fi = clamp(fi_min + (fi_max - fi_min) * (0.5f * cfg->pulse_width), fi_min, fi_max);
    for (usize n = 0; n < frames; n++) {
        float theta1       = 0.5f * phase + fi;
        float theta2       = 0.5f * phase - fi;
        float theta1_upper = calculate_theta_upper(theta1, cfg->band_limit_factor);
        float theta2_upper = calculate_theta_upper(theta2, cfg->band_limit_factor);
        float pulses = cfg->attenuation * (
            (cosf_neon(theta1_upper) / cosf_neon(theta1)) -
            (cosf_neon(theta2_upper) / cosf_neon(theta2)));
        acc    = pulses + integrator_a * acc;
        out[n] = integrator_k * acc;
        phase  = wrap_pi(phase + cfg->phase_increment);
    }
    state->phase[idx]       = phase;
    state->accumulator[idx] = acc;
}


void render_osc_into(
    usize idx,
    usize osc,
    const OscillatorArrayConfig* array_config,
    const OscillatorVoiceConfig* voice_config,
    OscillatorArrayState* state,
    MonoBuffer& out,
    usize frames
) {
    const OscillatorVoiceConfig* cfg = voice_config + idx;
    switch (array_config->kind[osc]) {
        case SIN: render_sin(cfg, state, idx, out.samples, frames); break;
        case SAW: render_saw(cfg, state, idx, out.samples, frames); break;
        case SQR: render_sqr(cfg, state, idx, out.samples, frames); break;
    }
}


void mix_voice_to_stereo(
    const MonoBuffer* osc_bufs,
    const float* osc_mix,
    usize n_unison,
    float spread,
    MonoBuffer& out_L,
    MonoBuffer& out_R,
    usize frames
) {
    for (usize i = 0; i < frames; i++) {
        out_L.samples[i] = 0.0f;
        out_R.samples[i] = 0.0f;
    }

    const float scale = 1.0f / (float)n_unison;

    for (usize u = 0; u < n_unison; u++) {
        // pan: 0 = full left, 1 = full right, 0.5 = centre.
        // spread scales the distribution; N_UNISON=1 always centres.
        float pos = (n_unison > 1) ? (float)u / (float)(n_unison - 1) : 0.5f;
        float pan = 0.5f + (pos - 0.5f) * spread;
        float gain_L = cosf_neon(pan * (float)M_PI * 0.5f) * scale;
        float gain_R = sinf_neon(pan * (float)M_PI * 0.5f) * scale;

        for (usize osc = 0; osc < N_OSCS; osc++) {
            float mix = osc_mix[osc];
            const float* src = osc_bufs[u * N_OSCS + osc].samples;
            for (usize i = 0; i < frames; i++) {
                out_L.samples[i] += mix * gain_L * src[i];
                out_R.samples[i] += mix * gain_R * src[i];
            }
        }
    }
}
