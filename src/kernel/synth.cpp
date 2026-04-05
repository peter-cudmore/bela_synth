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
        &synth.patchConfig.unison_config,
        synth.voiceConfig.oscillatorVoiceConfig,
        &synth.state.oscillatorArrayState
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
        begin_retrigger(synth.state.amp_env_state + channel);
        begin_retrigger(synth.state.filter_env_state + channel);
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

void update_pitches(uint8_t osc) {
    for (usize v = 0; v < MAX_VOICES; v++) {
        if (synth.state.amp_env_state[v].phase == ADSR_STATE_SILENT) continue;

        uint8_t note = synth.voiceConfig.notes[v].midi_note;
        update_frequency(note, v, osc,
            &synth.patchConfig.oscillatorArrayConfig,
            synth.voiceConfig.oscillatorVoiceConfig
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
                [&]() {update_pitches(osc);}
            );
            break;
        case Coarse:
            compare_set_and_update(config.coarse[osc],(int) v.value_int8_t,
                [&]() {update_pitches(osc);}
            );
            break;
        case Mix:
            compare_set(config.mix[osc],v.pct);
        default:
            break;
    }


}

void render_into(float* buffer, usize samples, usize channels) {

    Buffer ibuffer = {0};
    ibuffer.frames = samples;
    ibuffer.channels = MAX_VOICES;

    render_osc(
        &synth.patchConfig.oscillatorArrayConfig,
        synth.voiceConfig.oscillatorVoiceConfig,
        &synth.state.oscillatorArrayState,
        ibuffer
    );

    for (usize v = 0; v < MAX_VOICES; v++) {
        if (synth.state.amp_env_state[v].phase == ADSR_STATE_SILENT) continue;

        GlideState* gs = &synth.state.glide_state[v];
        if (glide_active(gs)) {
            float note = tick_glide(gs);
            update_voice_pitch(note, v,
                &synth.patchConfig.oscillatorArrayConfig,
                &synth.patchConfig.unison_config,
                synth.voiceConfig.oscillatorVoiceConfig
            );
        }

        float* voice_samples = ibuffer.samples + v * ibuffer.frames;

        Buffer filter_env_buf = {0};
        filter_env_buf.frames = samples;
        filter_env_buf.channels = 1;
        render_adsr_into_buffer(
            &synth.voiceConfig.filter_envelopes[v],
            &synth.state.filter_env_state[v],
            filter_env_buf
        );
        render_svf(
            &synth.patchConfig.filter_config,
            filter_env_buf.samples,
            &synth.state.filter_state[v],
            voice_samples,
            samples
        );

        Buffer amp_env_buf = {0};
        amp_env_buf.frames = samples;
        amp_env_buf.channels = 1;
        render_adsr_into_buffer(
            &synth.voiceConfig.amp_envelopes[v],
            &synth.state.amp_env_state[v],
            amp_env_buf
        );
        for (usize i = 0; i < samples; i++) {
            voice_samples[i] *= amp_env_buf.samples[i];
        }
    }

    // mix all voices to output
    for (usize i = 0; i < samples; i++) {
        float out = 0.0f;
        for (usize v = 0; v < MAX_VOICES; v++) {
            out += ibuffer.samples[v * ibuffer.frames + i];
        }
        for (usize c = 0; c < channels; c++) {
            *buffer++ = out;
        }
    }
}

#define ID_OF(SECTION, PARAM) ((((uint16_t) PARAM)  << 8) | SECTION)
#define xstr(a) str(a)
#define str(a) #a

void handle_Osc1_Waveform(uint8_t channel, WaveformEnum waveform) {

}
void handle_Osc2_Waveform(uint8_t channel, WaveformEnum waveform) {

}

void handle_Osc3_Waveform(uint8_t channel, WaveformEnum waveform){

}

void handle_Filter_Mode(uint8_t, FilterModeEnum mode) {
    synth.patchConfig.filter_config.mode = mode;
}
void handle_Osc1_Coarse(uint8_t, int8_t){}
void handle_Osc1_Fine(uint8_t, int8_t){}
void handle_Osc1_Gain(uint8_t, int8_t){}
void handle_Osc2_Coarse(uint8_t, int8_t){}
void handle_Osc2_Fine(uint8_t, int8_t){}
void handle_Osc2_Gain(uint8_t, int8_t){}
void handle_Osc3_Coarse(uint8_t, int8_t){}
void handle_Osc3_Fine(uint8_t, int8_t){}
void handle_Osc3_Gain(uint8_t, int8_t){}
void handle_Filter_Resonance(uint8_t, uint8_t res) {
    synth.patchConfig.filter_config.resonance = res * (1.0f / 255.0f);
    update_svf_coeffs(&synth.patchConfig.filter_config, synth.patchConfig.filter_config.cutoff);
}
void handle_Amp_Gain(uint8_t, int8_t){}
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
void handle_Filter_Sustain(uint8_t, float pct) {
    synth.patchConfig.filter_config.env_config.sustain = pct * 0.01f;
}
void handle_Filter_Release(uint8_t, float ms) {
    synth.patchConfig.filter_config.env_config.release = ms;
}
void handle_Filter_Emphasis(uint8_t, float pct) {
    synth.patchConfig.filter_config.env_amount = pct * 0.01f;
}
void handle_Amp_Attack(uint8_t, float){}
void handle_Amp_Decay(uint8_t, float){}
void handle_Amp_Sustain(uint8_t, float){}
void handle_Amp_Release(uint8_t, float){}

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
        default:
            fprintf(stderr, "Unknown message");
            break;
    }
}