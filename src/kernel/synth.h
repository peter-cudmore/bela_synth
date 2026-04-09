#pragma once
#include "osc.h"
#include "adsr.h"
#include "svf.h"
#include "glide.h"
#include "lfo.h"
#include "fx.h"
#include <messages.hpp>

struct NoteData {
    uint8_t midi_note;
    uint8_t velocity;
};

// Per patch config for synth.
// Generated and updated from MIDI CC and patch changes.
struct PatchConfig {
    OscillatorArrayConfig oscillatorArrayConfig = {0};
    ADSRConfig amp_config = {};
    SVFConfig filter_config = {};
    GlideConfig glide_config = {};
    float amp_level = 0.8f;
    float pitch_bend_range = 2.0f;  // semitones
    float unison_detune_cents = 0.0f;
    float unison_spread = 1.0f;
    LfoConfig     lfo_config             = {};
    ModSlot       mod_slots[N_MOD_SLOTS] = {};
    float         aftertouch_value       = 0.0f;
    EffectsConfig effects_config         = {};
};

// Per voice config for synth.
// Generated and updated from note on/off and velocity changes.
struct VoiceConfig {
    NoteData notes[MAX_VOICES] = {0};
    OscillatorVoiceConfig oscillatorVoiceConfig[MAX_VOICES * N_UNISON * N_OSCS] = {0};
    ADSRSampleDelta amp_envelopes[MAX_VOICES] = {0};
    ADSRSampleDelta filter_envelopes[MAX_VOICES] = {0};
    uint16_t active_voices = 0;
};

// Real-time state for all voices.
struct VoiceState {
    OscillatorArrayState oscillatorArrayState = {0};
    ADSRState amp_env_state[MAX_VOICES] = {};
    ADSRState filter_env_state[MAX_VOICES] = {};
    SVFVoiceState filter_state[MAX_VOICES][2] = {};  // [voice][0=L, 1=R]
    GlideState glide_state[MAX_VOICES] = {};
    LfoState  lfo_state[MAX_VOICES] = {};
    float pitch_bend_offset = 0.0f;  // semitones, applied to all active voices
};


void handle_event(const SynthMessage& msg);
void render_into(float* buffer, usize samples, usize channels);

// Thread-safe: queue an LFO config and mod matrix for the RT thread to apply.
// Call after apply_patch() when loading a patch from the slow path.
void queue_patch_ext(const LfoConfig& lfo, const ModSlot* slots);

// Thread-safe: queue an effects config for the RT thread to apply.
void queue_effects_config(const EffectsConfig& cfg);

// Thread-safe: update the tempo used for LFO sync. Called from the MIDI thread
// on receipt of MIDI clock ticks (0xF8).
void synth_set_tempo(float bpm);
