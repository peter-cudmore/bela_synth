#include "synth.h"
#include <Bela.h>
#include <messages.hpp>
#include <atomic>
#include <string.h>

struct Synth {
    PatchConfig patchConfig;
    VoiceConfig voiceConfig;
    VoiceState state;
};

Synth synth = {0};

// ---- Helpers ----------------------------------------------------------------

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// ---- Parameter ramps (de-zippering) ----------------------------------------
// Each parameter ramp steps toward target over RAMP_BLOCKS render calls (~3ms).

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
    if (n_ramps >= 16) { *ptr = target; return; }  // queue full: apply immediately
    ramp_queue[n_ramps++] = { ptr, target, (target - *ptr) / (float)RAMP_BLOCKS };
}

// Advance all active ramps by one step. Returns true if any ramp was active.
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

// ---- Pending patch ext (LFO config + mod slots) ----------------------------
// Written by the slow path (apply_patch); consumed by the RT thread.

static LfoConfig         pending_lfo;
static ModSlot           pending_slots[N_MOD_SLOTS];
static std::atomic<bool> patch_ext_pending{false};

// ---- Pending effects config -------------------------------------------------

static EffectsConfig      pending_effects;
static std::atomic<bool>  effects_pending{false};
static EffectsState       s_effects_state = {};

// ---- Tempo (for LFO sync) --------------------------------------------------
// Written by the MIDI thread on clock ticks; read by the RT thread.

static std::atomic<float> s_tempo_bpm{120.0f};

void synth_set_tempo(float bpm) {
    s_tempo_bpm.store(bpm, std::memory_order_relaxed);
}

void queue_patch_ext(const LfoConfig& lfo, const ModSlot* slots) {
    pending_lfo = lfo;
    memcpy(pending_slots, slots, N_MOD_SLOTS * sizeof(ModSlot));
    patch_ext_pending.store(true, std::memory_order_release);
}

void queue_effects_config(const EffectsConfig& cfg) {
    pending_effects = cfg;
    effects_pending.store(true, std::memory_order_release);
}

// ---- Voice helpers ----------------------------------------------------------

float apply_velocity_curve(uint8_t vel) {
    return static_cast<float>(vel) * (1.0f / 127.0f);
}

void start_voice(uint8_t channel, const NoteOnOffEvent event) {
    start_oscillators(event.note, apply_velocity_curve(event.vel), channel,
        &synth.patchConfig.oscillatorArrayConfig,
        synth.voiceConfig.oscillatorVoiceConfig,
        &synth.state.oscillatorArrayState,
        synth.patchConfig.unison_detune_cents
    );
    begin_attack(&synth.patchConfig.amp_config,
        synth.voiceConfig.amp_envelopes + channel,
        synth.state.amp_env_state + channel
    );
    begin_attack(&synth.patchConfig.filter_config.env_config,
        synth.voiceConfig.filter_envelopes + channel,
        synth.state.filter_env_state + channel
    );
    glide_snap(&synth.state.glide_state[channel], (float)event.note);
    synth.voiceConfig.notes[channel] = {event.note, event.vel};

    if (synth.patchConfig.lfo_config.retrigger)
        lfo_retrigger(&synth.state.lfo_state[channel]);
}

void handle_note_event(uint8_t channel, NoteOnOffEvent event) {
    if (channel >= MAX_VOICES) return;

    if (event.vel == 0) {
        begin_release(synth.state.amp_env_state + channel);
        begin_release(synth.state.filter_env_state + channel);
        return;
    }

    if (synth.state.amp_env_state[channel].phase == ADSR_STATE_SILENT) {
        start_voice(channel, event);
    } else {
        if (!synth.patchConfig.glide_config.legato) {
            begin_retrigger(synth.state.amp_env_state + channel);
            begin_retrigger(synth.state.filter_env_state + channel);
        }
        begin_glide(&synth.patchConfig.glide_config,
                    &synth.state.glide_state[channel],
                    (float)event.note);
        synth.voiceConfig.notes[channel] = {event.note, event.vel};
    }
}

void update_osc(uint8_t osc) {};

template<typename V, typename F>
void compare_set_and_update(V &current, const V& target, F fn) {
    if (current != target) { current = target; fn(); }
}
template<typename V>
void compare_set(V &current, const V& target) {
    if (current != target) { current = target; }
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

// ---- Render -----------------------------------------------------------------

void render_into(float* buffer, usize samples, usize channels) {
    static MonoBuffer osc_bufs[MAX_VOICES * N_UNISON * N_OSCS];
    static MonoBuffer voice_L[MAX_VOICES];
    static MonoBuffer voice_R[MAX_VOICES];
    static float      env_buf[MAX_FRAMES];
    static float      lfo_buf[MAX_FRAMES];

    // Apply any pending LFO config / mod slots from the slow path.
    if (patch_ext_pending.load(std::memory_order_acquire)) {
        synth.patchConfig.lfo_config = pending_lfo;
        memcpy(synth.patchConfig.mod_slots, pending_slots, sizeof(pending_slots));
        patch_ext_pending.store(false, std::memory_order_relaxed);
    }

    // Apply any pending effects config from the slow path.
    if (effects_pending.load(std::memory_order_acquire)) {
        synth.patchConfig.effects_config = pending_effects;
        effects_pending.store(false, std::memory_order_relaxed);
    }

    // Advance parameter ramps (de-zippering). If any ramp touched filter params,
    // refresh SVF coefficients before the render loop.
    if (drain_ramps())
        update_svf_coeffs(&synth.patchConfig.filter_config,
                          synth.patchConfig.filter_config.cutoff);

    for (usize v = 0; v < MAX_VOICES; v++) {
        if (synth.state.amp_env_state[v].phase == ADSR_STATE_SILENT) {
            for (usize i = 0; i < samples; i++) {
                voice_L[v].samples[i] = 0.0f;
                voice_R[v].samples[i] = 0.0f;
            }
            continue;
        }

        // --- LFO (with optional tempo sync) ---
        LfoConfig eff_lfo = synth.patchConfig.lfo_config;
        if (eff_lfo.sync) {
            float bpm = s_tempo_bpm.load(std::memory_order_relaxed);
            eff_lfo.rate_hz = eff_lfo.rate_hz * (bpm / 60.0f);
        }
        render_lfo_into(&eff_lfo, &synth.state.lfo_state[v], lfo_buf, samples);
        float lfo_mean = 0.0f;
        for (usize i = 0; i < samples; i++) lfo_mean += lfo_buf[i];
        lfo_mean /= (float)samples;

        // --- Mod matrix ---
        float pitch_norm = ((float)synth.voiceConfig.notes[v].midi_note - 60.0f) / 60.0f;
        float vel_norm   = (float)synth.voiceConfig.notes[v].velocity / 127.0f;

        float mod_accum[N_MOD_TARGETS] = {};
        for (usize s = 0; s < N_MOD_SLOTS; s++) {
            const ModSlot& slot = synth.patchConfig.mod_slots[s];
            if (slot.amount == 0.0f) continue;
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

        // Modulated amp ADSR deltas (MOD_ENV_* targets; ±1.0 → ±1000 ms offset on times).
        // Sustain is additive ±1.0 on the 0..1 range.
        ADSRConfig eff_amp_config = synth.patchConfig.amp_config;
        eff_amp_config.attack  = clampf(eff_amp_config.attack  + mod_accum[MOD_ENV_ATTACK]  * 1000.0f, 1.0f, 2000.0f);
        eff_amp_config.decay   = clampf(eff_amp_config.decay   + mod_accum[MOD_ENV_DECAY]   * 1000.0f, 1.0f, 2000.0f);
        eff_amp_config.sustain = clampf(eff_amp_config.sustain + mod_accum[MOD_ENV_SUSTAIN], 0.0f, 1.0f);
        eff_amp_config.release = clampf(eff_amp_config.release + mod_accum[MOD_ENV_RELEASE] * 1000.0f, 1.0f, 2000.0f);
        ADSRSampleDelta eff_amp_deltas;
        compute_adsr_deltas(&eff_amp_config, &eff_amp_deltas);

        // --- Glide + pitch modulation ---
        GlideState* gs = &synth.state.glide_state[v];
        bool was_gliding = glide_active(gs);
        float base_note  = was_gliding ? tick_glide(gs) : gs->current_note;

        if (was_gliding || mod_accum[MOD_OSC_PITCH] != 0.0f || mod_accum[MOD_UNISON_DETUNE] != 0.0f) {
            float eff_detune = clampf(
                synth.patchConfig.unison_detune_cents + mod_accum[MOD_UNISON_DETUNE] * 100.0f,
                0.0f, 100.0f);
            update_voice_pitch(
                base_note + synth.state.pitch_bend_offset + mod_accum[MOD_OSC_PITCH] * 24.0f,
                v,
                &synth.patchConfig.oscillatorArrayConfig,
                synth.voiceConfig.oscillatorVoiceConfig,
                eff_detune);
        }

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
            synth.patchConfig.oscillatorArrayConfig.mix,
            N_UNISON,
            synth.patchConfig.unison_spread,
            voice_L[v], voice_R[v], samples
        );

        // --- Pre-filter oscillator gain modulation ---
        float eff_osc_gain = clampf(1.0f + mod_accum[MOD_OSC_GAIN], 0.0f, 2.0f);
        if (eff_osc_gain != 1.0f) {
            for (usize i = 0; i < samples; i++) {
                voice_L[v].samples[i] *= eff_osc_gain;
                voice_R[v].samples[i] *= eff_osc_gain;
            }
        }

        // --- Filter (with modulated cutoff/resonance) ---
        render_adsr_into(
            &synth.voiceConfig.filter_envelopes[v],
            &synth.state.filter_env_state[v],
            env_buf, samples
        );
        SVFConfig voice_filter = synth.patchConfig.filter_config;
        voice_filter.cutoff = clampf(
            synth.patchConfig.filter_config.cutoff + mod_accum[MOD_FILTER_CUTOFF] * 19980.0f,
            20.0f, 20000.0f);
        float eff_res = clampf(
            synth.patchConfig.filter_config.resonance + mod_accum[MOD_FILTER_RESONANCE],
            0.0f, 1.0f);
        voice_filter.k = 2.0f - 2.0f * eff_res;
        render_svf(&voice_filter, env_buf, &synth.state.filter_state[v][0], voice_L[v].samples, samples);
        render_svf(&voice_filter, env_buf, &synth.state.filter_state[v][1], voice_R[v].samples, samples);

        // --- Amp envelope (with modulated ADSR times) ---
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

    // Mix all voices to interleaved stereo output.
    const float amp_level = synth.patchConfig.amp_level;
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

    // Post-mix effects chain.
    fx_process(&synth.patchConfig.effects_config, &s_effects_state, mix_start, samples);
}

// ---- Message dispatch -------------------------------------------------------

#define ID_OF(SECTION, PARAM) ((((uint16_t) PARAM) << 8) | SECTION)
#define xstr(a) str(a)
#define str(a) #a

void handle_Osc1_Waveform(uint8_t, WaveformEnum waveform) {
    synth.patchConfig.oscillatorArrayConfig.kind[0] = waveform;
}
void handle_Osc2_Waveform(uint8_t, WaveformEnum waveform) {
    synth.patchConfig.oscillatorArrayConfig.kind[1] = waveform;
}
void handle_Osc3_Waveform(uint8_t, WaveformEnum waveform) {
    synth.patchConfig.oscillatorArrayConfig.kind[2] = waveform;
}
void handle_Filter_Mode(uint8_t, FilterModeEnum mode) {
    synth.patchConfig.filter_config.mode = mode;
}
void handle_Osc1_Coarse(uint8_t, int8_t semitones) {
    synth.patchConfig.oscillatorArrayConfig.coarse[0] = (int)semitones;
    repitch_all_voices();
}
void handle_Osc1_Fine(uint8_t, int8_t cents) {
    synth.patchConfig.oscillatorArrayConfig.fine[0] = (float)cents / 100.0f;
    repitch_all_voices();
}
void handle_Osc1_Gain(uint8_t, float level) {
    push_ramp(&synth.patchConfig.oscillatorArrayConfig.mix[0], level);
}
void handle_Osc2_Coarse(uint8_t, int8_t semitones) {
    synth.patchConfig.oscillatorArrayConfig.coarse[1] = (int)semitones;
    repitch_all_voices();
}
void handle_Osc2_Fine(uint8_t, int8_t cents) {
    synth.patchConfig.oscillatorArrayConfig.fine[1] = (float)cents / 100.0f;
    repitch_all_voices();
}
void handle_Osc2_Gain(uint8_t, float level) {
    push_ramp(&synth.patchConfig.oscillatorArrayConfig.mix[1], level);
}
void handle_Osc3_Coarse(uint8_t, int8_t semitones) {
    synth.patchConfig.oscillatorArrayConfig.coarse[2] = (int)semitones;
    repitch_all_voices();
}
void handle_Osc3_Fine(uint8_t, int8_t cents) {
    synth.patchConfig.oscillatorArrayConfig.fine[2] = (float)cents / 100.0f;
    repitch_all_voices();
}
void handle_Osc3_Gain(uint8_t, float level) {
    push_ramp(&synth.patchConfig.oscillatorArrayConfig.mix[2], level);
}
void handle_Filter_Resonance(uint8_t, float res) {
    push_ramp(&synth.patchConfig.filter_config.resonance, res);
}
void handle_Amp_Gain(uint8_t, float level) {
    push_ramp(&synth.patchConfig.amp_level, level);
}
void handle_Filter_Cutoff(uint8_t, float cutoff) {
    push_ramp(&synth.patchConfig.filter_config.cutoff, cutoff);
}
void handle_Filter_Attack(uint8_t, float ms) {
    synth.patchConfig.filter_config.env_config.attack = ms;
}
void handle_Filter_Decay(uint8_t, float ms) {
    synth.patchConfig.filter_config.env_config.decay = ms;
}
void handle_Filter_Sustain(uint8_t, float sustain) {
    synth.patchConfig.filter_config.env_config.sustain = sustain;
}
void handle_Filter_Release(uint8_t, float ms) {
    synth.patchConfig.filter_config.env_config.release = ms;
}
void handle_Filter_Emphasis(uint8_t, float amount) {
    synth.patchConfig.filter_config.env_amount = amount;
}
void handle_Amp_Attack(uint8_t, float ms) {
    synth.patchConfig.amp_config.attack = ms;
}
void handle_Amp_Decay(uint8_t, float ms) {
    synth.patchConfig.amp_config.decay = ms;
}
void handle_Amp_Sustain(uint8_t, float sustain) {
    synth.patchConfig.amp_config.sustain = sustain;
}
void handle_Amp_Release(uint8_t, float ms) {
    synth.patchConfig.amp_config.release = ms;
}
void handle_Glide_GlideTime(uint8_t, float ms) {
    synth.patchConfig.glide_config.time_ms = ms;
}
void handle_Glide_Legato(uint8_t, uint8_t value) {
    synth.patchConfig.glide_config.legato = (value != 0);
}
void handle_Unison_UnisonDetune(uint8_t, float cents) {
    synth.patchConfig.unison_detune_cents = cents;
    repitch_all_voices();
}
void handle_Unison_UnisonSpread(uint8_t, float spread) {
    synth.patchConfig.unison_spread = spread;
}

void handle_event(const SynthMessage &msg) {
    switch (ID_OF(msg.destination, msg.parameter)) {
#define ENTRY(CC, SECTION, PARAM, KLASS, VALUE, MIN, MAX, SCALE)            \
    case ID_OF(SECTION, PARAM): {                                            \
        KLASS value = msg.value.value##_##KLASS;                             \
        if ((MIN <= value) && (MAX >= value)) {                              \
            handle_##SECTION##_##PARAM(msg.channel, value);                  \
        } else { fprintf(stderr, "Invalid msg %s-%s", str(SECTION), str(PARAM)); } \
        break;                                                               \
    }
    PARAMETERS
#undef ENTRY
        case ID_OF(Global, NoteEvents):
            handle_note_event(msg.channel, msg.value.noteEvent);
            break;
        case ID_OF(Global, PitchBend):
            synth.state.pitch_bend_offset = msg.value.value_float * synth.patchConfig.pitch_bend_range;
            repitch_all_voices();
            break;
        default:
            fprintf(stderr, "Unknown message");
            break;
    }
}
