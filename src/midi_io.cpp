#include "midi_io.h"
#include "app_context.h"
#include "utils.h"
#include <messages.hpp>
#include <chrono>

// ---------------------------------------------------------------------------
// CC lookup table — maps MIDI CC numbers to SynthMessage destinations.
// Moved here from coordinator.cpp (coordinator removed; no extra threads).
// ---------------------------------------------------------------------------

#define KLASS_TAG_float          0
#define KLASS_TAG_int8_t         1
#define KLASS_TAG_uint8_t        2
#define KLASS_TAG_WaveformEnum   3
#define KLASS_TAG_FilterModeEnum 4

enum CCScaleTag : uint8_t {
    CC_SCALE_LINEAR = 0,
    CC_SCALE_POSITIVE_LOG,
    CC_SCALE_ZERO_LOG,
    CC_SCALE_GAIN_DB,
};

struct CCEntry {
    uint8_t       cc;
    Section       section;
    ParameterType param;
    uint8_t       klass_tag;
    CCScaleTag    scale_tag;
    float         min;
    float         max;
};

static float scale_cc_value(const CCEntry& entry, float t) {
    switch (entry.scale_tag) {
        case CC_SCALE_POSITIVE_LOG:
            return positive_log_from_normalized(t, entry.min, entry.max);
        case CC_SCALE_ZERO_LOG:
            return zero_inclusive_log_from_normalized(t, entry.min, entry.max);
        case CC_SCALE_GAIN_DB:
            return gain_factor_from_normalized(t, entry.min, entry.max);
        case CC_SCALE_LINEAR:
        default:
            return entry.min + t * (entry.max - entry.min);
    }
}

static const CCEntry cc_table[] = {
    { 30, Osc1,   Waveform,     KLASS_TAG_WaveformEnum,   CC_SCALE_LINEAR,       (float)SAW,  (float)SIN  },
    { 31, Osc2,   Waveform,     KLASS_TAG_WaveformEnum,   CC_SCALE_LINEAR,       (float)SAW,  (float)SIN  },
    { 32, Osc3,   Waveform,     KLASS_TAG_WaveformEnum,   CC_SCALE_LINEAR,       (float)SAW,  (float)SIN  },
    { 44, Filter, Mode,         KLASS_TAG_FilterModeEnum, CC_SCALE_LINEAR,       (float)HP,   (float)LP   },
    { 33, Osc1,   Coarse,       KLASS_TAG_int8_t,         CC_SCALE_LINEAR,       -24.0f,       24.0f      },
    { 51, Osc1,   Fine,         KLASS_TAG_int8_t,         CC_SCALE_LINEAR,       -100.0f,     100.0f      },
    { 52, Osc1,   Gain,         KLASS_TAG_float,          CC_SCALE_GAIN_DB,      kLevelMinDb,  kLevelMaxDb },
    { 34, Osc2,   Coarse,       KLASS_TAG_int8_t,         CC_SCALE_LINEAR,       -24.0f,       24.0f      },
    { 53, Osc2,   Fine,         KLASS_TAG_int8_t,         CC_SCALE_LINEAR,       -100.0f,     100.0f      },
    { 54, Osc2,   Gain,         KLASS_TAG_float,          CC_SCALE_GAIN_DB,      kLevelMinDb,  kLevelMaxDb },
    { 35, Osc3,   Coarse,       KLASS_TAG_int8_t,         CC_SCALE_LINEAR,       -24.0f,       24.0f      },
    { 55, Osc3,   Fine,         KLASS_TAG_int8_t,         CC_SCALE_LINEAR,       -100.0f,     100.0f      },
    { 56, Osc3,   Gain,         KLASS_TAG_float,          CC_SCALE_GAIN_DB,      kLevelMinDb,  kLevelMaxDb },
    { 71, Filter, Resonance,    KLASS_TAG_float,          CC_SCALE_LINEAR,       0.0f,         1.0f       },
    { 57, Amp,    Gain,         KLASS_TAG_float,          CC_SCALE_GAIN_DB,      kLevelMinDb,  kLevelMaxDb },
    { 74, Filter, Cutoff,       KLASS_TAG_float,          CC_SCALE_POSITIVE_LOG, 20.0f,     20000.0f      },
    { 38, Filter, Attack,       KLASS_TAG_float,          CC_SCALE_POSITIVE_LOG, kEnvelopeMinMs,      kEnvelopeMaxMs      },
    { 39, Filter, Decay,        KLASS_TAG_float,          CC_SCALE_POSITIVE_LOG, kEnvelopeMinMs,      kEnvelopeMaxMs      },
    { 40, Filter, Sustain,      KLASS_TAG_float,          CC_SCALE_LINEAR,       0.0f,                1.0f               },
    { 41, Filter, Release,      KLASS_TAG_float,          CC_SCALE_POSITIVE_LOG, kEnvelopeMinMs,      kEnvelopeMaxMs      },
    { 43, Filter, Emphasis,     KLASS_TAG_float,          CC_SCALE_LINEAR,      -1.0f,                1.0f               },
    { 73, Amp,    Attack,       KLASS_TAG_float,          CC_SCALE_POSITIVE_LOG, kEnvelopeMinMs,      kEnvelopeMaxMs      },
    { 36, Amp,    Decay,        KLASS_TAG_float,          CC_SCALE_POSITIVE_LOG, kEnvelopeMinMs,      kEnvelopeMaxMs      },
    { 37, Amp,    Sustain,      KLASS_TAG_float,          CC_SCALE_LINEAR,       0.0f,                1.0f               },
    { 72, Amp,    Release,      KLASS_TAG_float,          CC_SCALE_POSITIVE_LOG, kEnvelopeMinMs,      kEnvelopeMaxMs      },
    { 76, Glide,  GlideTime,    KLASS_TAG_float,          CC_SCALE_ZERO_LOG,     1.0f,      2000.0f      },
    { 68, Glide,  Mode,         KLASS_TAG_uint8_t,        CC_SCALE_LINEAR,       0.0f,         2.0f       },
    { 77, Unison, UnisonDetune, KLASS_TAG_float,          CC_SCALE_LINEAR,       0.0f,       100.0f      },
    { 78, Unison, UnisonSpread, KLASS_TAG_float,          CC_SCALE_LINEAR,       0.0f,         1.0f       },
};

static const uint8_t CC_TABLE_LEN = sizeof(cc_table) / sizeof(cc_table[0]);

// ---------------------------------------------------------------------------
// Performance event handlers — latency-sensitive, go directly to RT queue.
// ---------------------------------------------------------------------------

static void on_note_event(AppContext* ctx, uint8_t channel,
                          midi_byte_t note, midi_byte_t velocity) {
    SynthMessage msg{};
    msg.destination          = Global;
    msg.parameter            = NoteEvents;
    msg.channel              = channel;
    msg.value.noteEvent.note = note;
    msg.value.noteEvent.vel  = velocity;
    ctx->midiInterface.send(msg);
}

static void on_pitch_bend(AppContext* ctx, midi_byte_t lsb, midi_byte_t msb) {
    // 14-bit value: 0–16383, center = 8192. Normalise to -1..+1.
    int raw = ((int)(msb & 0x7F) << 7) | (int)(lsb & 0x7F);
    float normalised = ((float)raw - 8192.0f) / 8192.0f;
    SynthMessage msg{};
    msg.destination       = Global;
    msg.parameter         = PitchBend;
    msg.value.value_float = normalised;
    ctx->midiInterface.send(msg);
}

// MIDI clock: 24 ticks per beat. Derive BPM from tick interval and forward to synth.
static void on_midi_clock(AppContext* ctx) {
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
            ctx->midiInterface.send(msg);
        }
    }
    last_tick = now;
}

// ---------------------------------------------------------------------------
// CC handler — sends to RT audio engine and to the UI via from_audio_thread.
// Runs in the low-priority RT MIDI thread; use writeRt on the Pipe.
// ---------------------------------------------------------------------------

static void on_cc_event(AppContext* ctx, uint8_t channel,
                        uint8_t cc, uint8_t value) {
    for (uint8_t i = 0; i < CC_TABLE_LEN; i++) {
        if (cc_table[i].cc != cc) continue;

        float t      = value / 127.0f;
        float scaled = scale_cc_value(cc_table[i], t);

        SynthMessage msg{};
        msg.destination = cc_table[i].section;
        msg.parameter   = cc_table[i].param;
        msg.channel     = channel;

        switch (cc_table[i].klass_tag) {
            case KLASS_TAG_float:
                msg.value.value_float          = scaled;                          break;
            case KLASS_TAG_int8_t:
                msg.value.value_int8_t         = (int8_t)scaled;                  break;
            case KLASS_TAG_uint8_t:
                msg.value.value_uint8_t        = (uint8_t)scaled;                 break;
            case KLASS_TAG_WaveformEnum:
                msg.value.value_WaveformEnum   = (WaveformEnum)(int)scaled;       break;
            case KLASS_TAG_FilterModeEnum:
                msg.value.value_FilterModeEnum = (FilterModeEnum)(int)scaled;     break;
        }

        ctx->midiInterface.send(msg);              // → RT audio engine
        ctx->from_audio_thread.writeRt(msg);        // → UI / SSE broadcast
        return;
    }
}

// ---------------------------------------------------------------------------
// MIDI callback (runs in Bela's low-priority RT MIDI thread)
// ---------------------------------------------------------------------------

void midiMessageCallback(MidiChannelMessage message, void* arg) {
    AppContext* ctx = static_cast<AppContext*>(arg);

    switch (message.getType()) {
        case kmmNoteOff:
            on_note_event(ctx, message.getChannel(), message.getDataByte(0), 0);
            break;
        case kmmNoteOn:
            on_note_event(ctx, message.getChannel(),
                          message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmControlChange:
            on_cc_event(ctx, message.getChannel(),
                        message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmPitchBend:
            on_pitch_bend(ctx, message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmProgramChange: {
            SynthMessage msg{};
            msg.destination         = PatchControl;
            msg.parameter           = LoadPatch;
            msg.value.value_uint8_t = message.getDataByte(0);
            ctx->midiInterface.send(msg);          // → RT audio engine
            ctx->from_audio_thread.writeRt(msg);    // → UI / SSE broadcast
            break;
        }
        case kmmSystem:
            // 0xF8 = MIDI clock tick (24 per beat)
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
