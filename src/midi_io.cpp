#include "midi_io.h"
#include "app_context.h"
#include "server.h"
#include "kernel/synth.h"
#include "app_context.h"
#include <messages.hpp>
#include <libraries/Midi/Midi.h>
#include <chrono>

// ---------------------------------------------------------------------------
// Performance event handlers — send directly to the RT FIFO via midi_interface.
// These are latency-sensitive: note-on, pitch bend, MIDI clock.
// ---------------------------------------------------------------------------

#define MIDI_BUFFER_SIZE 512


static void on_note_event(AppContext* context, uint8_t channel, midi_byte_t note, midi_byte_t velocity) {
    ParameterValue event = {0};
    event.noteEvent.note = note;
    event.noteEvent.vel  = velocity;

    SynthMessage msg{
        .destination = Global,
        .parameter   = NoteEvents,
        .channel     = channel,
        .value       = event
    };
    if (context->midiInterface.send(msg)) {
        fprintf(stderr, "Failed to send note message\n");
    }
}

static void on_pitch_bend(AppContext* context, midi_byte_t lsb, midi_byte_t msb) {
    // 14-bit value: 0–16383, center = 8192. Normalise to -1..+1.
    int raw = ((int)(msb & 0x7F) << 7) | (int)(lsb & 0x7F);
    float normalised = ((float)raw - 8192.0f) / 8192.0f;
    SynthMessage msg{};
    msg.destination       = Global;
    msg.parameter         = PitchBend;
    msg.value.value_float = normalised;
    context->midiInterface.send(msg);
}

// Per-klass cast helpers — one cast expression per type, no dead-branch type errors.
static inline float          cc_cast_float(float v)          { return v; }
static inline int8_t         cc_cast_int8_t(float v)         { return (int8_t)v; }
static inline uint8_t        cc_cast_uint8_t(float v)        { return (uint8_t)v; }
static inline WaveformEnum   cc_cast_WaveformEnum(float v)   { return (WaveformEnum)(int)v; }
static inline FilterModeEnum cc_cast_FilterModeEnum(float v) { return (FilterModeEnum)(int)v; }

// Apply a scaled CC value to the corresponding field in a Patch struct.
#define CC_PATCH_ID(S, P) ((((uint16_t)(P)) << 8) | (uint16_t)(S))
static void apply_cc_to_patch(Section section, ParameterType param, float scaled, Patch& p) {
    switch (CC_PATCH_ID(section, param)) {
        case CC_PATCH_ID(Osc1,   Waveform):     p.Osc1_Waveform       = cc_cast_WaveformEnum(scaled);   break;
        case CC_PATCH_ID(Osc2,   Waveform):     p.Osc2_Waveform       = cc_cast_WaveformEnum(scaled);   break;
        case CC_PATCH_ID(Osc3,   Waveform):     p.Osc3_Waveform       = cc_cast_WaveformEnum(scaled);   break;
        case CC_PATCH_ID(Filter, Mode):          p.Filter_Mode         = cc_cast_FilterModeEnum(scaled); break;
        case CC_PATCH_ID(Osc1,   Coarse):       p.Osc1_Coarse         = cc_cast_int8_t(scaled);         break;
        case CC_PATCH_ID(Osc1,   Fine):         p.Osc1_Fine           = cc_cast_int8_t(scaled);         break;
        case CC_PATCH_ID(Osc1,   Gain):         p.Osc1_Gain           = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Osc2,   Coarse):       p.Osc2_Coarse         = cc_cast_int8_t(scaled);         break;
        case CC_PATCH_ID(Osc2,   Fine):         p.Osc2_Fine           = cc_cast_int8_t(scaled);         break;
        case CC_PATCH_ID(Osc2,   Gain):         p.Osc2_Gain           = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Osc3,   Coarse):       p.Osc3_Coarse         = cc_cast_int8_t(scaled);         break;
        case CC_PATCH_ID(Osc3,   Fine):         p.Osc3_Fine           = cc_cast_int8_t(scaled);         break;
        case CC_PATCH_ID(Osc3,   Gain):         p.Osc3_Gain           = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Filter, Resonance):    p.Filter_Resonance    = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Amp,    Gain):         p.Amp_Gain            = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Filter, Cutoff):       p.Filter_Cutoff       = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Filter, Attack):       p.Filter_Attack       = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Filter, Decay):        p.Filter_Decay        = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Filter, Sustain):      p.Filter_Sustain      = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Filter, Release):      p.Filter_Release      = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Filter, Emphasis):     p.Filter_Emphasis     = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Amp,    Attack):       p.Amp_Attack          = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Amp,    Decay):        p.Amp_Decay           = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Amp,    Sustain):      p.Amp_Sustain         = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Amp,    Release):      p.Amp_Release         = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Glide,  GlideTime):    p.Glide_GlideTime     = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Glide,  Legato):       p.Glide_Legato        = cc_cast_uint8_t(scaled);        break;
        case CC_PATCH_ID(Unison, UnisonDetune): p.Unison_UnisonDetune = cc_cast_float(scaled);          break;
        case CC_PATCH_ID(Unison, UnisonSpread): p.Unison_UnisonSpread = cc_cast_float(scaled);          break;
        default: break;
    }
}
#undef CC_PATCH_ID

// MIDI clock: 24 ticks per beat. Compute BPM from the last two tick intervals
// and forward to the synth via synth_set_tempo.
static void on_midi_clock(AppContext* context) {
    using clock = std::chrono::steady_clock;
    static clock::time_point last_tick{};
    static float             smooth_bpm = 120.0f;

    clock::time_point now = clock::now();
    if (last_tick != clock::time_point{}) {
        float interval_s = std::chrono::duration<float>(now - last_tick).count();
        if (interval_s > 0.0f && interval_s < 2.0f) {
            float raw_bpm = 60.0f / (interval_s * 24.0f);
            smooth_bpm = 0.75f * smooth_bpm + 0.25f * raw_bpm;
            SynthMessage msg{};
            msg.destination       = Global;
            msg.parameter         = TempoBpm;
            msg.value.value_float = smooth_bpm;
            context->midiInterface.send(msg);
        }
    }
    last_tick = now;
}

// ---------------------------------------------------------------------------
// CC and program-change handler — post to PatchCoordinator (non-RT path).
// The coordinator owns all patch state mutations.
// ---------------------------------------------------------------------------

        float t      = value / 127.0f;
        float scaled = cc_table[i].min + t * (cc_table[i].max - cc_table[i].min);

        SynthMessage msg{};
        msg.destination = cc_table[i].section;
        msg.parameter   = cc_table[i].param;
        msg.channel     = channel;

        switch (cc_table[i].klass_tag) {
            case KLASS_TAG_float:
                msg.value.value_float = scaled;                     break;
            case KLASS_TAG_int8_t:
                msg.value.value_int8_t = (int8_t)scaled;            break;
            case KLASS_TAG_uint8_t:
                msg.value.value_uint8_t = (uint8_t)scaled;          break;
            case KLASS_TAG_WaveformEnum:
                msg.value.value_WaveformEnum = (WaveformEnum)(int)scaled;   break;
            case KLASS_TAG_FilterModeEnum:
                msg.value.value_FilterModeEnum = (FilterModeEnum)(int)scaled; break;
        }
        ctx->midiInterface.send(msg);

        // Update live_patch and push to all SSE clients.
        ctx->from_audio_thread.writeRt(msg);
        return;
    }
}

// ---------------------------------------------------------------------------
// MIDI callback (runs in Bela's MIDI thread)
// ---------------------------------------------------------------------------

void midiMessageCallback(MidiChannelMessage message, void* arg) {
    AppContext* ctx = static_cast<AppContext*>(arg);

    switch (message.getType()) {
        case kmmNoteOff:
            on_note_event(ctx, message.getChannel(), message.getDataByte(0), 0);
            break;
        case kmmNoteOn:
            on_note_event(ctx, message.getChannel(), message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmControlChange:
            on_cc_event(ctx, message.getChannel(),
                        message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmPitchBend:
            on_pitch_bend(ctx, message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmProgramChange: {
            CoordinatorEvent ev{};
            ev.type = CoordinatorEvent::Type::LoadPatch;
            ev.slot = message.getDataByte(0);
            ctx->coordinator_inbox.post(ev);
            break;
        case kmmProgramChange:
            SynthMessage msg;
            msg.destination = PatchControl;
            msg.parameter = LoadPatch;
            msg.value.value_uint8_t = message.getDataByte(0);
            ctx->midiInterface.send(msg);
            ctx->from_audio_thread.writeRt(msg);
            break;
        case kmmChannelPressure:
            break;
        case kmmSystem:
            if (message.getStatusByte() == 0xF8)
                on_midi_clock(ctx);
            break;
        case kmmPolyphonicKeyPressure:
        case kmmChannelPressure:
        case kmmNone:
        case kmmAny:
            break;
    }
}

// ---------------------------------------------------------------------------
// MidiInterface methods
// ---------------------------------------------------------------------------

bool MidiInterface::setup(const char* port, AppContext* ctx) {
    midi.readFrom(port);
    midi.enableParser(true);
    midi.getParser()->setCallback(midiMessageCallback, static_cast<void*>(ctx));
    if (queue.setup("/bela/midi_in", sizeof(SynthMessage), 64, false, false) < 0) {
        fprintf(stderr, "Error: unable to initialise midi queue\n");
        return false;
    }
    return true;
}

bool MidiInterface::read_rt(SynthMessage& msg) {
    return (queue.receive((char*)&msg, 0) > 0);
}

bool MidiInterface::send(const SynthMessage& msg) {
    return (queue.send((char*)&msg, sizeof(msg)) < 0);
}
