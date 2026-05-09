#include "synth.h"
#include <Bela.h>
#include <messages.hpp>
#include <string.h>
#include "../patch_bank.h"
#include "../utils.h"

struct Synth {
    PatchConfig  patchConfig;
    VoiceConfig  voiceConfig;
    VoiceState   state;
    EffectsState effects_state;

    const PatchBank* patch_bank = nullptr;
    float            tempo_bpm  = 120.0f;

    // Fade state for bulk patch load (PatchControl/LoadPatch message).
    enum class FadeState : uint8_t { Normal, FadingOut, FadingIn };
    FadeState fade_state    = FadeState::Normal;
    float     fade_gain     = 1.0f;
    uint8_t   pending_patch = 0;

    static constexpr float FADE_STEP = 1.0f / 8.0f;  // 8 blocks ~= 5.8 ms @ 44100/32
};

Synth synth = {};

static void apply_patch_to_config(const Patch& p, PatchConfig& cfg);
void synth_set_patch_bank(const PatchBank* bank) {
    synth.patch_bank = bank;
}

void synth_set_initial_patch(const Patch& patch, uint8_t slot) {
    synth.pending_patch = slot;
    apply_patch_to_config(patch, synth.patchConfig);
}

// ---- Helpers ----------------------------------------------------------------

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static constexpr float kPitchTrackReferenceNote = 60.0f;
static constexpr float kOscPitchModRangeSemitones = 24.0f;
static constexpr float kEnvelopeTimeModRangeMs = 1000.0f;
static constexpr float kMaxModulatedGainFactor = 2.0f;

float apply_filter_keytrack(float cutoff_hz, float note_offset_semitones, float amount) {
    if (amount == 0.0f) return cutoff_hz;
    return cutoff_hz * powf_neon(2.0f, (note_offset_semitones * amount) / 12.0f);
}

ADSRConfig build_filter_env_mod_config(const ADSRConfig& base, const float mod_accum[N_MOD_TARGETS]) {
    ADSRConfig config = base;
    config.attack = clampf(
        config.attack + mod_accum[MOD_FILTER_ENV_ATTACK] * kEnvelopeTimeModRangeMs,
        kEnvelopeMinMs, kEnvelopeMaxMs);
    config.decay = clampf(
        config.decay + mod_accum[MOD_FILTER_ENV_DECAY] * kEnvelopeTimeModRangeMs,
        kEnvelopeMinMs, kEnvelopeMaxMs);
    config.sustain = clampf(
        config.sustain + mod_accum[MOD_FILTER_ENV_SUSTAIN],
        0.0f, 1.0f);
    config.release = clampf(
        config.release + mod_accum[MOD_FILTER_ENV_RELEASE] * kEnvelopeTimeModRangeMs,
        kEnvelopeMinMs, kEnvelopeMaxMs);
    return config;
}

ADSRConfig build_amp_env_mod_config(const ADSRConfig& base, const float mod_accum[N_MOD_TARGETS]) {
    ADSRConfig config = base;
    config.attack = clampf(
        config.attack + (mod_accum[MOD_ENV_ATTACK] + mod_accum[MOD_AMP_ENV_ATTACK]) * kEnvelopeTimeModRangeMs,
        kEnvelopeMinMs, kEnvelopeMaxMs);
    config.decay = clampf(
        config.decay + (mod_accum[MOD_ENV_DECAY] + mod_accum[MOD_AMP_ENV_DECAY]) * kEnvelopeTimeModRangeMs,
        kEnvelopeMinMs, kEnvelopeMaxMs);
    config.sustain = clampf(
        config.sustain + mod_accum[MOD_ENV_SUSTAIN] + mod_accum[MOD_AMP_ENV_SUSTAIN],
        0.0f, 1.0f);
    config.release = clampf(
        config.release + (mod_accum[MOD_ENV_RELEASE] + mod_accum[MOD_AMP_ENV_RELEASE]) * kEnvelopeTimeModRangeMs,
        kEnvelopeMinMs, kEnvelopeMaxMs);
    return config;
}

// ---- Parameter ramps (de-zippering) -----------------------------------------
// Each ramp steps the target value over RAMP_BLOCKS render calls (~3 ms).
// Queued in handle_event for parameters that would otherwise cause zipper noise.

static const usize RAMP_BLOCKS = 4;

struct ParameterRamp {
    float* ptr;
    float  target;
    float  step;
};

static ParameterRamp ramp_queue[16];
static uint8_t       n_ramps = 0;

static void push_ramp(float* ptr, float target) {
    for (uint8_t i = 0; i < n_ramps; i++) {
        if (ramp_queue[i].ptr == ptr) {
            ramp_queue[i].target = target;
            ramp_queue[i].step   = (target - *ptr) / (float)RAMP_BLOCKS;
            return;
        }
    }
    if (n_ramps >= 16) { *ptr = target; return; }
    ramp_queue[n_ramps++] = { ptr, target, (target - *ptr) / (float)RAMP_BLOCKS };
}

static bool drain_ramps() {
    if (n_ramps == 0) return false;
    for (uint8_t i = 0; i < n_ramps; ) {
        ParameterRamp& r = ramp_queue[i];
        *r.ptr += r.step;
        bool done = (r.step >= 0.0f) ? (*r.ptr >= r.target) : (*r.ptr <= r.target);
        if (done) {
            *r.ptr = r.target;
            ramp_queue[i] = ramp_queue[--n_ramps];
        } else {
            i++;
        }
    }
    return true;
}

// ---- Apply a full Patch to PatchConfig (used by bulk patch load) ------------
// Does direct field assignment — no de-zippering, no side effects.
// Audio must be faded out before calling this.

static void apply_patch_to_config(const Patch& p, PatchConfig& cfg) {
    cfg.oscillatorArrayConfig.kind[0]   = p.Osc1_Waveform;
    cfg.oscillatorArrayConfig.coarse[0] = (int)p.Osc1_Coarse;
    cfg.oscillatorArrayConfig.fine[0]   = (float)p.Osc1_Fine / 100.0f;
    cfg.oscillatorArrayConfig.mix[0]    = p.Osc1_Gain;
    cfg.oscillatorArrayConfig.kind[1]   = p.Osc2_Waveform;
    cfg.oscillatorArrayConfig.coarse[1] = (int)p.Osc2_Coarse;
    cfg.oscillatorArrayConfig.fine[1]   = (float)p.Osc2_Fine / 100.0f;
    cfg.oscillatorArrayConfig.mix[1]    = p.Osc2_Gain;
    cfg.oscillatorArrayConfig.kind[2]   = p.Osc3_Waveform;
    cfg.oscillatorArrayConfig.coarse[2] = (int)p.Osc3_Coarse;
    cfg.oscillatorArrayConfig.fine[2]   = (float)p.Osc3_Fine / 100.0f;
    cfg.oscillatorArrayConfig.mix[2]    = p.Osc3_Gain;

    cfg.filter_config.mode       = p.Filter_Mode;
    cfg.filter_config.cutoff     = p.Filter_Cutoff;
    cfg.filter_config.resonance  = p.Filter_Resonance;
    cfg.filter_config.k          = 2.0f - 2.0f * p.Filter_Resonance;
    cfg.filter_config.env_amount = p.Filter_Emphasis;
    cfg.filter_config.env_config.attack  = p.Filter_Attack;
    cfg.filter_config.env_config.decay   = p.Filter_Decay;
    cfg.filter_config.env_config.sustain = p.Filter_Sustain;
    cfg.filter_config.env_config.release = p.Filter_Release;

    cfg.amp_level          = p.Amp_Gain;
    cfg.amp_config.attack  = p.Amp_Attack;
    cfg.amp_config.decay   = p.Amp_Decay;
    cfg.amp_config.sustain = p.Amp_Sustain;
    cfg.amp_config.release = p.Amp_Release;

    cfg.glide_config.time_ms = p.Glide_GlideTime;
    cfg.glide_config.mode    = p.Glide_Mode;
    cfg.mono_envelope_legato = (p.Mono_EnvelopeLegato != 0);
    cfg.unison_detune_cents = p.Unison_UnisonDetune;
    cfg.unison_spread       = p.Unison_UnisonSpread;

    cfg.lfo_config = p.lfo_config;
    memcpy(cfg.mod_slots, p.mod_slots, sizeof(cfg.mod_slots));
    cfg.effects_config = p.effects_config;
}

// ---- Voice helpers ----------------------------------------------------------

void retrigger_lfo_if_needed(uint8_t channel) {
    if (synth.patchConfig.lfo_config.retrigger) {
        lfo_retrigger(&synth.state.lfo_state[channel]);
    }
}


void retarget_voice_pitch(uint8_t channel, MonoPitchAction action, uint8_t note) {
    const float pitch = (float)note;
    switch (action) {
        case MonoPitchAction::Snap:
            glide_snap(&synth.state.glide_state[channel], pitch);
            update_voice_pitch(pitch + synth.state.pitch_bend_offset, channel,
                &synth.patchConfig.oscillatorArrayConfig,
                synth.voiceConfig.oscillatorVoiceConfig,
                synth.patchConfig.unison_detune_cents);
            return;
        case MonoPitchAction::Glide:
            begin_glide(&synth.patchConfig.glide_config, &synth.state.glide_state[channel], pitch);
            return;
        case MonoPitchAction::None:
        default:
            return;
    }
}

void apply_envelope_action(uint8_t channel, MonoEnvelopeAction action) {
    switch (action) {
        case MonoEnvelopeAction::Start:
            begin_attack(&synth.patchConfig.amp_config,
                synth.voiceConfig.amp_envelopes + channel,
                synth.state.amp_env_state + channel);
            begin_attack(&synth.patchConfig.filter_config.env_config,
                synth.voiceConfig.filter_envelopes + channel,
                synth.state.filter_env_state + channel);
            retrigger_lfo_if_needed(channel);
            return;
        case MonoEnvelopeAction::Retrigger:
            begin_retrigger(synth.state.amp_env_state + channel);
            begin_retrigger(synth.state.filter_env_state + channel);
            retrigger_lfo_if_needed(channel);
            return;
        case MonoEnvelopeAction::Release:
            begin_release(synth.state.amp_env_state + channel);
            begin_release(synth.state.filter_env_state + channel);
            return;
        case MonoEnvelopeAction::Hold:
        case MonoEnvelopeAction::None:
        default:
            return;
    }
}

void apply_mono_transition(uint8_t channel, const NoteData* note, const MonoTransitionPlan& plan) {
    if (note) {
        synth.state.mono_phase[channel] = MonoVoicePhase::Active;
        synth.voiceConfig.notes[channel] = *note;
        retarget_voice_pitch(channel, plan.pitch_action, note->midi_note);
    } else if (plan.envelope_action == MonoEnvelopeAction::Release) {
        synth.state.mono_phase[channel] = MonoVoicePhase::Release;
    }
    apply_envelope_action(channel, plan.envelope_action);
}

void handle_note_event(uint8_t channel, NoteOnOffEvent event) {
    if (channel >= MAX_VOICES) return;

    MonophonicNoteState& note_state = synth.state.note_state[channel];
    const MonoVoicePhase phase_before = synth.state.mono_phase[channel];

    if (event.vel == 0) {
        if (!release_held_note(note_state, event.note)) return;
        if (note_state.held_total == 0) {
            if (phase_before == MonoVoicePhase::Silent) return;
            apply_mono_transition(
                channel,
                nullptr,
                plan_mono_transition(
                    synth.patchConfig.glide_config.mode,
                    synth.patchConfig.mono_envelope_legato,
                    MonoTransitionKind::FinalRelease));
            return;
        }

        const NoteData next_note = current_held_note(note_state);
        if (next_note.midi_note == synth.voiceConfig.notes[channel].midi_note) return;

        apply_mono_transition(
            channel,
            &next_note,
            plan_mono_transition(
                synth.patchConfig.glide_config.mode,
                synth.patchConfig.mono_envelope_legato,
                MonoTransitionKind::FallbackTransition));
        return;
    }

    const bool had_held_notes = note_state.held_total != 0;
    hold_note(note_state, event);

    const NoteData next_note{event.note, event.vel};
    const MonoTransitionKind kind = had_held_notes
        ? MonoTransitionKind::HeldNoteTransition
        : (phase_before == MonoVoicePhase::Silent
            ? MonoTransitionKind::SilentStart
            : MonoTransitionKind::PhraseRestart);

    apply_mono_transition(
        channel,
        &next_note,
        plan_mono_transition(
            synth.patchConfig.glide_config.mode,
            synth.patchConfig.mono_envelope_legato,
            kind));
}

static void repitch_all_voices() {
    for (usize v = 0; v < MAX_VOICES; v++) {
        if (synth.state.amp_env_state[v].phase == ADSR_STATE_SILENT) continue;
        float note = synth.state.glide_state[v].current_note + synth.state.pitch_bend_offset;
        update_voice_pitch(note, v,
            &synth.patchConfig.oscillatorArrayConfig,
            synth.voiceConfig.oscillatorVoiceConfig,
            synth.patchConfig.unison_detune_cents
        );
    }
}

// ---- Individual parameter handlers -----------------------------------------
// These are called from handle_event. De-zippering (push_ramp) is applied here
// for parameters that would cause audible zipper noise on live change.

static void handle_Osc1_Waveform(WaveformEnum v)  { synth.patchConfig.oscillatorArrayConfig.kind[0] = v; }
static void handle_Osc2_Waveform(WaveformEnum v)  { synth.patchConfig.oscillatorArrayConfig.kind[1] = v; }
static void handle_Osc3_Waveform(WaveformEnum v)  { synth.patchConfig.oscillatorArrayConfig.kind[2] = v; }
static void handle_Filter_Mode(FilterModeEnum v)  { synth.patchConfig.filter_config.mode = v; }

static void handle_Osc1_Coarse(int8_t v) { synth.patchConfig.oscillatorArrayConfig.coarse[0] = (int)v; repitch_all_voices(); }
static void handle_Osc1_Fine(int8_t v)   { synth.patchConfig.oscillatorArrayConfig.fine[0] = (float)v / 100.0f; repitch_all_voices(); }
static void handle_Osc1_Gain(float v)    { push_ramp(&synth.patchConfig.oscillatorArrayConfig.mix[0], v); }

static void handle_Osc2_Coarse(int8_t v) { synth.patchConfig.oscillatorArrayConfig.coarse[1] = (int)v; repitch_all_voices(); }
static void handle_Osc2_Fine(int8_t v)   { synth.patchConfig.oscillatorArrayConfig.fine[1] = (float)v / 100.0f; repitch_all_voices(); }
static void handle_Osc2_Gain(float v)    { push_ramp(&synth.patchConfig.oscillatorArrayConfig.mix[1], v); }

static void handle_Osc3_Coarse(int8_t v) { synth.patchConfig.oscillatorArrayConfig.coarse[2] = (int)v; repitch_all_voices(); }
static void handle_Osc3_Fine(int8_t v)   { synth.patchConfig.oscillatorArrayConfig.fine[2] = (float)v / 100.0f; repitch_all_voices(); }
static void handle_Osc3_Gain(float v)    { push_ramp(&synth.patchConfig.oscillatorArrayConfig.mix[2], v); }

static void handle_Filter_Resonance(float v) { push_ramp(&synth.patchConfig.filter_config.resonance, v); }
static void handle_Filter_Cutoff(float v)    { push_ramp(&synth.patchConfig.filter_config.cutoff, v); }
static void handle_Filter_Attack(float v)    { synth.patchConfig.filter_config.env_config.attack  = v; }
static void handle_Filter_Decay(float v)     { synth.patchConfig.filter_config.env_config.decay   = v; }
static void handle_Filter_Sustain(float v)   { synth.patchConfig.filter_config.env_config.sustain = v; }
static void handle_Filter_Release(float v)   { synth.patchConfig.filter_config.env_config.release = v; }
static void handle_Filter_Emphasis(float v)  { synth.patchConfig.filter_config.env_amount = v; }

static void handle_Amp_Gain(float v)    { push_ramp(&synth.patchConfig.amp_level, v); }
static void handle_Amp_Attack(float v)  { synth.patchConfig.amp_config.attack  = v; }
static void handle_Amp_Decay(float v)   { synth.patchConfig.amp_config.decay   = v; }
static void handle_Amp_Sustain(float v) { synth.patchConfig.amp_config.sustain = v; }
static void handle_Amp_Release(float v) { synth.patchConfig.amp_config.release = v; }

static void handle_Glide_GlideTime(float v) { synth.patchConfig.glide_config.time_ms = v; }
static void handle_Glide_Mode(uint8_t v)    { synth.patchConfig.glide_config.mode = static_cast<GlideModeEnum>(v); }
static void handle_Mono_EnvelopeLegato(uint8_t v) { synth.patchConfig.mono_envelope_legato = (v != 0); }

static void handle_Unison_UnisonDetune(float v) { synth.patchConfig.unison_detune_cents = v; repitch_all_voices(); }
static void handle_Unison_UnisonSpread(float v) { synth.patchConfig.unison_spread = v; }

// ---- Message dispatch -------------------------------------------------------
// Compound key: (ParameterType << 8) | Section, enabling a single flat switch.
// Eventually this switch will be replaced with a jump table.

#define ID_OF(SECTION, PARAM) ((((uint16_t)(PARAM)) << 8) | (uint16_t)(SECTION))

void handle_event(const SynthMessage& msg) {
    switch (ID_OF(msg.destination, msg.parameter)) {

        // ---- Oscillators ---------------------------------------------------
        case ID_OF(Osc1, Waveform):
            handle_Osc1_Waveform(msg.value.value_WaveformEnum); break;
        case ID_OF(Osc2, Waveform):
            handle_Osc2_Waveform(msg.value.value_WaveformEnum); break;
        case ID_OF(Osc3, Waveform):
            handle_Osc3_Waveform(msg.value.value_WaveformEnum); break;
        case ID_OF(Filter, Mode):
            handle_Filter_Mode(msg.value.value_FilterModeEnum); break;

        case ID_OF(Osc1, Coarse): {
            int8_t v = msg.value.value_int8_t;
            if (v >= -24 && v <= 24) handle_Osc1_Coarse(v);
            break;
        }
        case ID_OF(Osc1, Fine): {
            int8_t v = msg.value.value_int8_t;
            if (v >= -100 && v <= 100) handle_Osc1_Fine(v);
            break;
        }
        case ID_OF(Osc1, Gain): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 1.0f) handle_Osc1_Gain(v);
            break;
        }
        case ID_OF(Osc2, Coarse): {
            int8_t v = msg.value.value_int8_t;
            if (v >= -24 && v <= 24) handle_Osc2_Coarse(v);
            break;
        }
        case ID_OF(Osc2, Fine): {
            int8_t v = msg.value.value_int8_t;
            if (v >= -100 && v <= 100) handle_Osc2_Fine(v);
            break;
        }
        case ID_OF(Osc2, Gain): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 1.0f) handle_Osc2_Gain(v);
            break;
        }
        case ID_OF(Osc3, Coarse): {
            int8_t v = msg.value.value_int8_t;
            if (v >= -24 && v <= 24) handle_Osc3_Coarse(v);
            break;
        }
        case ID_OF(Osc3, Fine): {
            int8_t v = msg.value.value_int8_t;
            if (v >= -100 && v <= 100) handle_Osc3_Fine(v);
            break;
        }
        case ID_OF(Osc3, Gain): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 1.0f) handle_Osc3_Gain(v);
            break;
        }

        // ---- Filter --------------------------------------------------------
        case ID_OF(Filter, Resonance): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 1.0f) handle_Filter_Resonance(v);
            break;
        }
        case ID_OF(Filter, Cutoff): {
            float v = msg.value.value_float;
            if (v >= 20.0f && v <= 20000.0f) handle_Filter_Cutoff(v);
            break;
        }
        case ID_OF(Filter, Emphasis): {
            float v = msg.value.value_float;
            if (v >= -1.0f && v <= 1.0f) handle_Filter_Emphasis(v);
            break;
        }
        case ID_OF(Filter, Attack): {
            float v = msg.value.value_float;
            if (v >= kEnvelopeMinMs && v <= kEnvelopeMaxMs) handle_Filter_Attack(v);
            break;
        }
        case ID_OF(Filter, Decay): {
            float v = msg.value.value_float;
            if (v >= kEnvelopeMinMs && v <= kEnvelopeMaxMs) handle_Filter_Decay(v);
            break;
        }
        case ID_OF(Filter, Sustain): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 1.0f) handle_Filter_Sustain(v);
            break;
        }
        case ID_OF(Filter, Release): {
            float v = msg.value.value_float;
            if (v >= kEnvelopeMinMs && v <= kEnvelopeMaxMs) handle_Filter_Release(v);
            break;
        }

        // ---- Amp -----------------------------------------------------------
        case ID_OF(Amp, Gain): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 1.0f) handle_Amp_Gain(v);
            break;
        }
        case ID_OF(Amp, Attack): {
            float v = msg.value.value_float;
            if (v >= kEnvelopeMinMs && v <= kEnvelopeMaxMs) handle_Amp_Attack(v);
            break;
        }
        case ID_OF(Amp, Decay): {
            float v = msg.value.value_float;
            if (v >= kEnvelopeMinMs && v <= kEnvelopeMaxMs) handle_Amp_Decay(v);
            break;
        }
        case ID_OF(Amp, Sustain): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 1.0f) handle_Amp_Sustain(v);
            break;
        }
        case ID_OF(Amp, Release): {
            float v = msg.value.value_float;
            if (v >= kEnvelopeMinMs && v <= kEnvelopeMaxMs) handle_Amp_Release(v);
            break;
        }

        // ---- Glide / mono --------------------------------------------------
        case ID_OF(Glide, GlideTime): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 2000.0f) handle_Glide_GlideTime(v);
            break;
        }
        case ID_OF(Glide, Mode): {
            uint8_t v = msg.value.value_uint8_t;
            if (v <= (uint8_t)GLIDE_ALWAYS) handle_Glide_Mode(v);
            break;
        }
        case ID_OF(Mono, EnvelopeLegato): {
            uint8_t v = msg.value.value_uint8_t;
            if (v <= 1) handle_Mono_EnvelopeLegato(v);
            break;
        }

        // ---- Unison --------------------------------------------------------
        case ID_OF(Unison, UnisonDetune): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 100.0f) handle_Unison_UnisonDetune(v);
            break;
        }
        case ID_OF(Unison, UnisonSpread): {
            float v = msg.value.value_float;
            if (v >= 0.0f && v <= 1.0f) handle_Unison_UnisonSpread(v);
            break;
        }

        // ---- Global --------------------------------------------------------
        case ID_OF(Global, NoteEvents):
            handle_note_event(msg.channel, msg.value.noteEvent);
            break;
        case ID_OF(Global, PitchBend):
            synth.state.pitch_bend_offset =
                msg.value.value_float * synth.patchConfig.pitch_bend_range;
            repitch_all_voices();
            break;
        case ID_OF(Global, TempoBpm):
            synth.tempo_bpm = msg.value.value_float;
            break;

        // ---- LFO -----------------------------------------------------------
        case ID_OF(Lfo, Waveform):
            synth.patchConfig.lfo_config.waveform =
                (LfoWaveform)msg.value.value_uint8_t;
            break;
        case ID_OF(Lfo, Rate):
            synth.patchConfig.lfo_config.rate_hz = msg.value.value_float;
            break;
        case ID_OF(Lfo, Sync):
            synth.patchConfig.lfo_config.sync = (msg.value.value_uint8_t != 0);
            break;
        case ID_OF(Lfo, Retrig):
            synth.patchConfig.lfo_config.retrigger = (msg.value.value_uint8_t != 0);
            break;

        // ---- Distortion ----------------------------------------------------
        case ID_OF(Distortion, Enabled):
            synth.patchConfig.effects_config.distortion.enabled =
                (msg.value.value_uint8_t != 0);
            break;
        case ID_OF(Distortion, Drive):
            synth.patchConfig.effects_config.distortion.drive =
                clampf(msg.value.value_float, 0.0f, 1.0f);
            break;
        case ID_OF(Distortion, Level):
            synth.patchConfig.effects_config.distortion.level =
                clampf(msg.value.value_float, 0.0f, max_gain_factor());
            break;

        // ---- Chorus --------------------------------------------------------
        case ID_OF(Chorus, Enabled):
            synth.patchConfig.effects_config.chorus.enabled =
                (msg.value.value_uint8_t != 0);
            break;
        case ID_OF(Chorus, Rate):
            synth.patchConfig.effects_config.chorus.rate =
                clampf(msg.value.value_float, 0.1f, 5.0f);
            break;
        case ID_OF(Chorus, Depth):
            synth.patchConfig.effects_config.chorus.depth =
                clampf(msg.value.value_float, 0.0f, 1.0f);
            break;
        case ID_OF(Chorus, Mix):
            synth.patchConfig.effects_config.chorus.mix =
                clampf(msg.value.value_float, 0.0f, 1.0f);
            break;

        // ---- Phaser --------------------------------------------------------
        case ID_OF(Phaser, Enabled):
            synth.patchConfig.effects_config.phaser.enabled =
                (msg.value.value_uint8_t != 0);
            break;
        case ID_OF(Phaser, Rate):
            synth.patchConfig.effects_config.phaser.rate =
                clampf(msg.value.value_float, 0.1f, 5.0f);
            break;
        case ID_OF(Phaser, Depth):
            synth.patchConfig.effects_config.phaser.depth =
                clampf(msg.value.value_float, 0.0f, 1.0f);
            break;
        case ID_OF(Phaser, Feedback):
            synth.patchConfig.effects_config.phaser.feedback =
                clampf(msg.value.value_float, 0.0f, 1.0f);
            break;
        case ID_OF(Phaser, Mix):
            synth.patchConfig.effects_config.phaser.mix =
                clampf(msg.value.value_float, 0.0f, 1.0f);
            break;

        // ---- Compressor ----------------------------------------------------
        case ID_OF(Compressor, Enabled):
            synth.patchConfig.effects_config.compressor.enabled =
                (msg.value.value_uint8_t != 0);
            break;
        case ID_OF(Compressor, Threshold):
            synth.patchConfig.effects_config.compressor.threshold =
                clampf(msg.value.value_float, -60.0f, 0.0f);
            break;
        case ID_OF(Compressor, Ratio):
            synth.patchConfig.effects_config.compressor.ratio =
                clampf(msg.value.value_float, 1.0f, 20.0f);
            break;
        case ID_OF(Compressor, Attack):
            synth.patchConfig.effects_config.compressor.attack =
                clampf(msg.value.value_float, kCompressorMinTimeSeconds, kCompressorMaxTimeSeconds);
            break;
        case ID_OF(Compressor, Release):
            synth.patchConfig.effects_config.compressor.release =
                clampf(msg.value.value_float, kCompressorMinTimeSeconds, kCompressorMaxTimeSeconds);
            break;
        case ID_OF(Compressor, PreGainDb):
            synth.patchConfig.effects_config.compressor.pre_gain_db =
                clampf(msg.value.value_float, kCompressorPreGainMinDb, kCompressorPreGainMaxDb);
            break;

        // ---- Delay ---------------------------------------------------------
        case ID_OF(Delay, Enabled):
            synth.patchConfig.effects_config.delay.enabled =
                (msg.value.value_uint8_t != 0);
            break;
        case ID_OF(Delay, Time):
            synth.patchConfig.effects_config.delay.time =
                clampf(msg.value.value_float, 0.001f, 2.0f);
            break;
        case ID_OF(Delay, Feedback):
            synth.patchConfig.effects_config.delay.feedback =
                clampf(msg.value.value_float, 0.0f, 0.95f);
            break;
        case ID_OF(Delay, Mix):
            synth.patchConfig.effects_config.delay.mix =
                clampf(msg.value.value_float, 0.0f, 1.0f);
            break;

        // ---- Mod matrix ----------------------------------------------------
        case ID_OF(ModMatrix, SlotSource):
            if (msg.mod_slot < N_MOD_SLOTS)
                synth.patchConfig.mod_slots[msg.mod_slot].source =
                    (ModSource)msg.value.value_uint8_t;
            break;
        case ID_OF(ModMatrix, SlotTarget):
            if (msg.mod_slot < N_MOD_SLOTS)
                synth.patchConfig.mod_slots[msg.mod_slot].target =
                    (ModTarget)msg.value.value_uint8_t;
            break;
        case ID_OF(ModMatrix, SlotAmount):
            if (msg.mod_slot < N_MOD_SLOTS)
                synth.patchConfig.mod_slots[msg.mod_slot].amount =
                    clampf(msg.value.value_float, -1.0f, 1.0f);
            break;

        // ---- Patch control -------------------------------------------------
        case ID_OF(PatchControl, LoadPatch):
            if (synth.patch_bank && msg.value.value_uint8_t < MAX_PATCHES) {
                synth.pending_patch = msg.value.value_uint8_t;
                synth.fade_gain     = 1.0f;
                synth.fade_state    = Synth::FadeState::FadingOut;
                rt_printf("Loading patch %u", msg.value.value_uint8_t);
            }
            break;

        default:
            fprintf(stderr, "Unknown message dest=%d param=%d\n",
                    msg.destination, msg.parameter);
            break;
    }
}

// ---- Render -----------------------------------------------------------------

void render_into(float* buffer, usize samples, usize channels) {
    static MonoBuffer osc_bufs[MAX_VOICES * N_UNISON * N_OSCS];
    static MonoBuffer voice_L[MAX_VOICES];
    static MonoBuffer voice_R[MAX_VOICES];
    static float      env_buf[MAX_FRAMES];
    static float      lfo_buf[MAX_FRAMES];

    // --- Fade state machine (bulk patch load) ---
    if (synth.fade_state != Synth::FadeState::Normal) {
        if (synth.fade_state == Synth::FadeState::FadingOut) {
            synth.fade_gain -= Synth::FADE_STEP;
            if (synth.fade_gain <= 0.0f) {
                synth.fade_gain = 0.0f;
                apply_patch_to_config(
                    synth.patch_bank->patches[synth.pending_patch],
                    synth.patchConfig);
                for (usize v = 0; v < MAX_VOICES; v++) {
                    synth.state.amp_env_state[v].phase    = ADSR_STATE_SILENT;
                    synth.state.filter_env_state[v].phase = ADSR_STATE_SILENT;
                    synth.state.filter_state[v][0] = {};
                    synth.state.filter_state[v][1] = {};
                    synth.state.note_state[v] = {};
                    synth.state.mono_phase[v] = MonoVoicePhase::Silent;
                }
                synth.effects_state = {};
                synth.fade_state = Synth::FadeState::FadingIn;
            }
        } else {
            synth.fade_gain += Synth::FADE_STEP;
            if (synth.fade_gain >= 1.0f) {
                synth.fade_gain  = 1.0f;
                synth.fade_state = Synth::FadeState::Normal;
            }
        }
    }

    // Advance parameter ramps (de-zippering).
    if (drain_ramps())
        update_svf_coeffs(&synth.patchConfig.filter_config,
                          synth.patchConfig.filter_config.cutoff);

    for (usize v = 0; v < MAX_VOICES; v++) {
        if (synth.state.amp_env_state[v].phase == ADSR_STATE_SILENT) {
            if (synth.state.note_state[v].held_total == 0) {
                synth.state.mono_phase[v] = MonoVoicePhase::Silent;
            }
            for (usize i = 0; i < samples; i++) {
                voice_L[v].samples[i] = 0.0f;
                voice_R[v].samples[i] = 0.0f;
            }
            continue;
        }

        // --- LFO (with optional tempo sync) ---
        LfoConfig eff_lfo = synth.patchConfig.lfo_config;
        if (eff_lfo.sync)
            eff_lfo.rate_hz = eff_lfo.rate_hz * (synth.tempo_bpm / 60.0f);
        render_lfo_into(&eff_lfo, &synth.state.lfo_state[v], lfo_buf, samples);
        float lfo_mean = 0.0f;
        for (usize i = 0; i < samples; i++) lfo_mean += lfo_buf[i];
        lfo_mean /= (float)samples;

        // --- Glide + pitch source ---
        GlideState* gs = &synth.state.glide_state[v];
        bool was_gliding = glide_active(gs);
        float base_note  = was_gliding ? tick_glide(gs, samples) : gs->current_note;
        float played_note = base_note + synth.state.pitch_bend_offset;
        float pitch_norm = (played_note - kPitchTrackReferenceNote) / 60.0f;
        float pitch_note_offset = played_note - kPitchTrackReferenceNote;
        float vel_norm   = (float)synth.voiceConfig.notes[v].velocity / 127.0f;

        // --- Mod matrix ---
        float mod_accum[N_MOD_TARGETS] = {};
        float filter_cutoff_pitch_track = 0.0f;
        for (usize s = 0; s < N_MOD_SLOTS; s++) {
            const ModSlot& slot = synth.patchConfig.mod_slots[s];
            if (slot.amount == 0.0f) continue;
            if (slot.source == MOD_PITCH && slot.target == MOD_FILTER_CUTOFF) {
                filter_cutoff_pitch_track = clampf(filter_cutoff_pitch_track + slot.amount, -1.0f, 1.0f);
                continue;
            }

            float src = 0.0f;
            switch (slot.source) {
                case MOD_PITCH:      src = pitch_norm; break;
                case MOD_VELOCITY:   src = vel_norm;   break;
                case MOD_AFTERTOUCH: src = synth.patchConfig.aftertouch_value; break;
                case MOD_LFO:        src = lfo_mean;   break;
            }
            float& acc = mod_accum[slot.target];
            acc = clampf(acc + src * slot.amount, -1.0f, 1.0f);
        }

        ADSRConfig eff_filter_env = build_filter_env_mod_config(
            synth.patchConfig.filter_config.env_config,
            mod_accum);
        ADSRSampleDelta eff_filter_deltas;
        compute_adsr_deltas(&eff_filter_env, &eff_filter_deltas);

        ADSRConfig eff_amp_config = build_amp_env_mod_config(
            synth.patchConfig.amp_config,
            mod_accum);
        ADSRSampleDelta eff_amp_deltas;
        compute_adsr_deltas(&eff_amp_config, &eff_amp_deltas);

        float osc_note_offsets[N_OSCS] = {
            (mod_accum[MOD_OSC_PITCH] + mod_accum[MOD_OSC1_PITCH]) * kOscPitchModRangeSemitones,
            (mod_accum[MOD_OSC_PITCH] + mod_accum[MOD_OSC2_PITCH]) * kOscPitchModRangeSemitones,
            (mod_accum[MOD_OSC_PITCH] + mod_accum[MOD_OSC3_PITCH]) * kOscPitchModRangeSemitones,
        };
        bool has_osc_pitch_mod =
            (osc_note_offsets[0] != 0.0f) || (osc_note_offsets[1] != 0.0f) || (osc_note_offsets[2] != 0.0f);
        float eff_detune = clampf(
            synth.patchConfig.unison_detune_cents + mod_accum[MOD_UNISON_DETUNE] * 100.0f,
            0.0f, 100.0f);
        if (was_gliding || has_osc_pitch_mod || mod_accum[MOD_UNISON_DETUNE] != 0.0f) {
            update_voice_pitch(
                played_note,
                v,
                &synth.patchConfig.oscillatorArrayConfig,
                synth.voiceConfig.oscillatorVoiceConfig,
                eff_detune,
                has_osc_pitch_mod ? osc_note_offsets : nullptr);
        }

        float osc_mix[N_OSCS] = {
            synth.patchConfig.oscillatorArrayConfig.mix[0] * clampf(1.0f + mod_accum[MOD_OSC_GAIN] + mod_accum[MOD_OSC1_GAIN], 0.0f, kMaxModulatedGainFactor),
            synth.patchConfig.oscillatorArrayConfig.mix[1] * clampf(1.0f + mod_accum[MOD_OSC_GAIN] + mod_accum[MOD_OSC2_GAIN], 0.0f, kMaxModulatedGainFactor),
            synth.patchConfig.oscillatorArrayConfig.mix[2] * clampf(1.0f + mod_accum[MOD_OSC_GAIN] + mod_accum[MOD_OSC3_GAIN], 0.0f, kMaxModulatedGainFactor),
        };

        // --- Oscillators ---
        for (usize u = 0; u < N_UNISON; u++) {
            for (usize osc = 0; osc < N_OSCS; osc++) {
                usize idx = v * N_UNISON * N_OSCS + u * N_OSCS + osc;
                render_osc_into(idx, osc,
                    &synth.patchConfig.oscillatorArrayConfig,
                    synth.voiceConfig.oscillatorVoiceConfig,
                    &synth.state.oscillatorArrayState,
                    osc_bufs[idx], samples
                );
            }
        }

        mix_voice_to_stereo(
            osc_bufs + v * N_UNISON * N_OSCS,
            osc_mix,
            N_UNISON,
            synth.patchConfig.unison_spread,
            voice_L[v], voice_R[v], samples
        );

        // --- Filter ---
        render_adsr_into(
            &eff_filter_deltas,
            &synth.state.filter_env_state[v],
            env_buf, samples
        );
        SVFConfig voice_filter = synth.patchConfig.filter_config;
        float tracked_cutoff = apply_filter_keytrack(
            synth.patchConfig.filter_config.cutoff,
            pitch_note_offset,
            filter_cutoff_pitch_track);
        voice_filter.cutoff = clampf(
            tracked_cutoff + mod_accum[MOD_FILTER_CUTOFF] * 19980.0f,
            20.0f, 20000.0f);
        float eff_res = clampf(
            synth.patchConfig.filter_config.resonance + mod_accum[MOD_FILTER_RESONANCE],
            0.0f, 1.0f);
        voice_filter.k = 2.0f - 2.0f * eff_res;
        render_svf(&voice_filter, env_buf, &synth.state.filter_state[v][0], voice_L[v].samples, samples);
        render_svf(&voice_filter, env_buf, &synth.state.filter_state[v][1], voice_R[v].samples, samples);

        // --- Amp envelope ---
        render_adsr_into(
            &eff_amp_deltas,
            &synth.state.amp_env_state[v],
            env_buf, samples
        );
        float eff_amp = clampf(1.0f + mod_accum[MOD_AMP_LEVEL], 0.0f, 2.0f);
        for (usize i = 0; i < samples; i++) {
            voice_L[v].samples[i] *= env_buf[i] * eff_amp;
            voice_R[v].samples[i] *= env_buf[i] * eff_amp;
        }
    }

    // Mix all voices to interleaved stereo output, applying fade gain.
    const float amp_level = synth.patchConfig.amp_level * synth.fade_gain;
    float* mix_start = buffer;
    for (usize i = 0; i < samples; i++) {
        float L = 0.0f, R = 0.0f;
        for (usize v = 0; v < MAX_VOICES; v++) {
            L += voice_L[v].samples[i];
            R += voice_R[v].samples[i];
        }
        *buffer++ = L * amp_level;
        *buffer++ = R * amp_level;
    }

    fx_process(&synth.patchConfig.effects_config, &synth.effects_state, mix_start, samples);
}
