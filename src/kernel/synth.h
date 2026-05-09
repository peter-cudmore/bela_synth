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

struct MonophonicNoteState {
    uint8_t  held_counts[128] = {0};
    uint8_t  held_velocity[128] = {0};
    uint64_t held_order[128] = {0};
    uint16_t held_total = 0;
    uint64_t next_order = 1;
};

enum class MonoTransitionKind : uint8_t {
    None,
    SilentStart,
    HeldNoteTransition,
    FallbackTransition,
    PhraseRestart,
    FinalRelease,
};

enum class MonoPitchAction : uint8_t {
    None,
    Snap,
    Glide,
};

enum class MonoEnvelopeAction : uint8_t {
    None,
    Start,
    Retrigger,
    Hold,
    Release,
};

enum class MonoVoicePhase : uint8_t {
    Silent,
    Active,
    Release,
};

struct MonoTransitionPlan {
    MonoTransitionKind  kind            = MonoTransitionKind::None;
    MonoPitchAction     pitch_action    = MonoPitchAction::None;
    MonoEnvelopeAction  envelope_action = MonoEnvelopeAction::None;
};

// Per patch config for synth.
// Generated and updated from MIDI CC and patch changes.
struct PatchConfig {
    OscillatorArrayConfig oscillatorArrayConfig = {0};
    ADSRConfig amp_config = {};
    SVFConfig filter_config = {};
    GlideConfig glide_config = {};
    bool mono_envelope_legato = false;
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
    MonophonicNoteState note_state[MAX_VOICES] = {};
    MonoVoicePhase mono_phase[MAX_VOICES] = {};
    float pitch_bend_offset = 0.0f;  // semitones, applied to all active voices
};

float apply_filter_keytrack(float cutoff_hz, float note_offset_semitones, float amount);
ADSRConfig build_filter_env_mod_config(const ADSRConfig& base, const float mod_accum[N_MOD_TARGETS]);
ADSRConfig build_amp_env_mod_config(const ADSRConfig& base, const float mod_accum[N_MOD_TARGETS]);

inline void hold_note(MonophonicNoteState& note_state, const NoteOnOffEvent& event) {
    if (note_state.held_counts[event.note] < UINT8_MAX) {
        note_state.held_counts[event.note]++;
    }
    if (note_state.held_total < UINT16_MAX) {
        note_state.held_total++;
    }
    note_state.held_velocity[event.note] = event.vel;
    note_state.held_order[event.note] = note_state.next_order++;
}

inline bool release_held_note(MonophonicNoteState& note_state, uint8_t note) {
    if (note_state.held_counts[note] == 0) {
        return false;
    }

    note_state.held_counts[note]--;
    if (note_state.held_total > 0) {
        note_state.held_total--;
    }
    if (note_state.held_counts[note] == 0) {
        note_state.held_velocity[note] = 0;
        note_state.held_order[note] = 0;
    }
    return true;
}

inline NoteData current_held_note(const MonophonicNoteState& note_state) {
    uint8_t best_note = 0;
    uint64_t best_order = 0;
    for (uint16_t note = 0; note < 128; ++note) {
        if (note_state.held_counts[note] == 0) continue;
        if (note_state.held_order[note] < best_order) continue;
        best_order = note_state.held_order[note];
        best_note = static_cast<uint8_t>(note);
    }
    return {best_note, note_state.held_velocity[best_note]};
}

inline MonoTransitionPlan plan_mono_transition(
    GlideModeEnum glide_mode,
    bool envelope_legato,
    MonoTransitionKind kind) {
    MonoTransitionPlan plan{};
    plan.kind = kind;

    switch (kind) {
        case MonoTransitionKind::SilentStart:
            plan.pitch_action = MonoPitchAction::Snap;
            plan.envelope_action = MonoEnvelopeAction::Start;
            return plan;
        case MonoTransitionKind::HeldNoteTransition:
        case MonoTransitionKind::FallbackTransition:
            plan.pitch_action = (glide_mode == GLIDE_OFF) ? MonoPitchAction::Snap : MonoPitchAction::Glide;
            plan.envelope_action = envelope_legato ? MonoEnvelopeAction::Hold : MonoEnvelopeAction::Retrigger;
            return plan;
        case MonoTransitionKind::PhraseRestart:
            plan.pitch_action = (glide_mode == GLIDE_ALWAYS) ? MonoPitchAction::Glide : MonoPitchAction::Snap;
            plan.envelope_action = MonoEnvelopeAction::Retrigger;
            return plan;
        case MonoTransitionKind::FinalRelease:
            plan.envelope_action = MonoEnvelopeAction::Release;
            return plan;
        case MonoTransitionKind::None:
        default:
            return plan;
    }
}

void handle_event(const SynthMessage& msg);
void render_into(float* buffer, usize samples, usize channels);

// Set the patch bank pointer used by the RT thread for bulk patch loads.
// Call once during setup(), before audio starts.
struct PatchBank;
void synth_set_patch_bank(const PatchBank* bank);
void synth_set_initial_patch(const Patch& patch, uint8_t slot);
