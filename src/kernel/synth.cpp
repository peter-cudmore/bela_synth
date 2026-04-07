#include "synth.h"
#include <Bela.h>
#include <messages.hpp>

struct Synth {
    PatchConfig patchConfig;
    VoiceConfig voiceConfig;
    VoiceState state;
};

Synth synth = {0};



float apply_velocity_curve(uint8_t vel) {
        return static_cast<float>(vel) * (1.0f  /127.0f);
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



void update_osc(uint8_t osc) {

};

template<typename V, typename F>
void compare_set_and_update(V &current, const V& target, F fn) {
    if (current != target) {
        current = target;
        fn();
    }
}
template<typename V>
void compare_set(V &current, const V& target) {
    if (current != target) {
        current = target;
    }
}

// Re-pitch all active voices using current glide position + pitch bend offset.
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

struct ParameterTick {
    Section section;
    ParameterType parameter;
    float target;
    float step;
};

struct SlowLoopUpdates {

    uint8_t n = 0;
};

void handle_osc_event(uint8_t osc, ParameterType p, ParameterValue v) {
    auto &config = synth.patchConfig.oscillatorArrayConfig;

    switch (p) {
        case Waveform:
            config.kind[osc] = v.value_WaveformEnum;
            break;
        case Fine:
            compare_set_and_update(config.fine[osc],v.pct,
                [&]() {repitch_all_voices();}
            );
            break;
        case Coarse:
            compare_set_and_update(config.coarse[osc],(int) v.value_int8_t,
                [&]() {repitch_all_voices();}
            );
            break;
        case Mix:
            compare_set(config.mix[osc],v.pct);
        default:
            break;
    }


}

void render_into(float* buffer, usize samples, usize channels) {
    static MonoBuffer osc_bufs[MAX_VOICES * N_UNISON * N_OSCS];
    static MonoBuffer voice_L[MAX_VOICES];
    static MonoBuffer voice_R[MAX_VOICES];
    static float env_buf[MAX_FRAMES];

    for (usize v = 0; v < MAX_VOICES; v++) {
        if (synth.state.amp_env_state[v].phase == ADSR_STATE_SILENT) {
            for (usize i = 0; i < samples; i++) {
                voice_L[v].samples[i] = 0.0f;
                voice_R[v].samples[i] = 0.0f;
            }
            continue;
        }

        // Glide
        GlideState* gs = &synth.state.glide_state[v];
        if (glide_active(gs)) {
            float note = tick_glide(gs) + synth.state.pitch_bend_offset;
            update_voice_pitch(note, v,
                &synth.patchConfig.oscillatorArrayConfig,
                synth.voiceConfig.oscillatorVoiceConfig,
                synth.patchConfig.unison_detune_cents
            );
        }

        // Render all oscillators for this voice into their own mono buffers.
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

        // Mix oscillators and unison sub-voices to a stereo pair.
        mix_voice_to_stereo(
            osc_bufs + v * N_UNISON * N_OSCS,
            synth.patchConfig.oscillatorArrayConfig.mix,
            N_UNISON,
            synth.patchConfig.unison_spread,
            voice_L[v], voice_R[v], samples
        );

        // Filter envelope + SVF (independent state for L and R).
        render_adsr_into(
            &synth.voiceConfig.filter_envelopes[v],
            &synth.state.filter_env_state[v],
            env_buf, samples
        );
        render_svf(&synth.patchConfig.filter_config, env_buf,
                   &synth.state.filter_state[v][0], voice_L[v].samples, samples);
        render_svf(&synth.patchConfig.filter_config, env_buf,
                   &synth.state.filter_state[v][1], voice_R[v].samples, samples);

        // Amp envelope.
        render_adsr_into(
            &synth.voiceConfig.amp_envelopes[v],
            &synth.state.amp_env_state[v],
            env_buf, samples
        );
        for (usize i = 0; i < samples; i++) {
            voice_L[v].samples[i] *= env_buf[i];
            voice_R[v].samples[i] *= env_buf[i];
        }
    }

    // Mix all voices to interleaved stereo output.
    const float amp_level = synth.patchConfig.amp_level;
    for (usize i = 0; i < samples; i++) {
        float L = 0.0f, R = 0.0f;
        for (usize v = 0; v < MAX_VOICES; v++) {
            L += voice_L[v].samples[i];
            R += voice_R[v].samples[i];
        }
        L *= amp_level;
        R *= amp_level;
        *buffer++ = L;
        *buffer++ = R;
    }
}

#define ID_OF(SECTION, PARAM) ((((uint16_t) PARAM)  << 8) | SECTION)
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
    synth.patchConfig.oscillatorArrayConfig.mix[0] = level;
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
    synth.patchConfig.oscillatorArrayConfig.mix[1] = level;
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
    synth.patchConfig.oscillatorArrayConfig.mix[2] = level;
}
void handle_Filter_Resonance(uint8_t, float res) {
    synth.patchConfig.filter_config.resonance = res;
    update_svf_coeffs(&synth.patchConfig.filter_config, synth.patchConfig.filter_config.cutoff);
}
void handle_Amp_Gain(uint8_t, float level) {
    synth.patchConfig.amp_level = level;
}
void handle_Filter_Cutoff(uint8_t, float cutoff) {
    synth.patchConfig.filter_config.cutoff = cutoff;
    update_svf_coeffs(&synth.patchConfig.filter_config, cutoff);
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
    case ID_OF(SECTION, PARAM):{                                             \
        KLASS value = msg.value.value##_##KLASS;                           \
        if ((MIN <= value) && (MAX >= value)){                              \
           handle_##SECTION##_##PARAM(msg.channel, value);                      \
    } else { fprintf(stderr, "Invalid msg %s-%s", str(SECTION), str(PARAM));}     \
        break; \
        }      \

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