#pragma once
#include "constants.h"
#include "buffer.h"
#include "../common.h"
#include <messages.hpp>
#include "../message_dispatch.h"

struct OscillatorArrayConfig {
    int coarse[N_OSCS] = {0, 0, 0};
    float fine[N_OSCS] = {0.0f, 0.0f, 0.0f}; // semitones (±1 = ±100 cents)
    float mix[N_OSCS] = {1.0f, 0.0f, 0.0f};
    WaveformEnum kind[N_OSCS] = {SIN, SIN, SIN};
};

struct OscillatorVoiceConfig {
    float phase_increment = 0.0f;
    float attenuation = 0.0f;
    float m = 0.0f;
    float band_limit_factor = 0.0f;
    float pulse_width = 0.0f;
};

struct OscillatorArrayState {
    float phase[MAX_VOICES * N_UNISON * N_OSCS] = {0};
    float accumulator[MAX_VOICES * N_UNISON * N_OSCS] = {0};
};

// Set frequency for a channel (and all its N_UNISON sub-voices).
// detune_cents: total spread across all sub-voices (0 = no spread).
void start_oscillators(uint8_t note, float vel,
    usize channel,
    const OscillatorArrayConfig* array_config,
    OscillatorVoiceConfig* voice_config,
    OscillatorArrayState* state,
    float detune_cents);

// Render a single oscillator into a MonoBuffer.
// idx  = channel * N_UNISON * N_OSCS + u * N_OSCS + osc  (flat state/config index)
// osc  = oscillator index within the array (for waveform/mix lookup)
void render_osc_into(
    usize idx,
    usize osc,
    const OscillatorArrayConfig* array_config,
    const OscillatorVoiceConfig* voice_config,
    OscillatorArrayState* state,
    MonoBuffer& out,
    usize frames);

// Mix N_UNISON * N_OSCS mono oscillator buffers for one voice into an L/R pair.
// osc_bufs: pointer to the first of N_UNISON * N_OSCS MonoBuffers (indexed u*N_OSCS+osc).
// spread: 0 = all voices centred, 1 = full left-to-right spread; N_UNISON=1 always centres.
void mix_voice_to_stereo(
    const MonoBuffer* osc_bufs,
    const float* osc_mix,
    usize n_unison,
    float spread,
    MonoBuffer& out_L,
    MonoBuffer& out_R,
    usize frames);

void copy_voice(usize from, usize to,
    OscillatorVoiceConfig* voice_config,
    OscillatorArrayState* state);

void update_frequency(
    uint8_t note,
    usize voice,
    uint8_t osc,
    const OscillatorArrayConfig* array_config,
    OscillatorVoiceConfig* voice_config);

// Update pitch for all N_UNISON sub-voices of a channel (e.g. during glide).
// detune_cents: total spread across all sub-voices (0 = no spread).
// osc_note_offsets: optional per-oscillator semitone offsets applied after note + bend.
void update_voice_pitch(
    float note,
    usize channel,
    const OscillatorArrayConfig* array_config,
    OscillatorVoiceConfig* voice_config,
    float detune_cents,
    const float* osc_note_offsets = nullptr);
