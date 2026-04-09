#include "midi_io.h"
#include "app_context.h"
#include "server.h"
#include "kernel/synth.h"
#include <messages.hpp>
#include "../external/include/libraries/Midi/Midi.h"
#include <chrono>

// --- CC lookup table --------------------------------------------------------

#define KLASS_TAG_float          0
#define KLASS_TAG_int8_t         1
#define KLASS_TAG_uint8_t        2
#define KLASS_TAG_WaveformEnum   3
#define KLASS_TAG_FilterModeEnum 4

struct CCEntry {
    uint8_t       cc;
    Section       section;
    ParameterType param;
    uint8_t       klass_tag;
    float         min;
    float         max;
};

static const CCEntry cc_table[] = {
#define ENTRY(CC, SECTION, PARAM, KLASS, VALUE, MIN, MAX, SCALE) \
    { CC, SECTION, PARAM, KLASS_TAG_##KLASS, (float)(MIN), (float)(MAX) },
    PARAMETERS
#undef ENTRY
};

static const uint8_t CC_TABLE_LEN = sizeof(cc_table) / sizeof(cc_table[0]);

// ---------------------------------------------------------------------------

#define MIDI_BUFFER_SIZE 512

extern MidiInterface midiInterface;

static void on_note_event(uint8_t channel, midi_byte_t note, midi_byte_t velocity) {
    ParameterValue event = {0};
    event.noteEvent.note = note;
    event.noteEvent.vel  = velocity;

    SynthMessage msg{
        .destination = Global,
        .parameter   = NoteEvents,
        .channel     = channel,
        .value       = event
    };
    if (midiInterface.send(msg)) {
        fprintf(stderr, "Failed to send note message\n");
    }
}

static void on_pitch_bend(midi_byte_t lsb, midi_byte_t msb) {
    // 14-bit value: 0–16383, center = 8192. Normalise to -1..+1.
    int raw = ((int)(msb & 0x7F) << 7) | (int)(lsb & 0x7F);
    float normalised = ((float)raw - 8192.0f) / 8192.0f;

    SynthMessage msg{};
    msg.destination       = Global;
    msg.parameter         = PitchBend;
    msg.channel           = 0;
    msg.value.value_float = normalised;
    midiInterface.send(msg);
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
#define ENTRY(CC, SECTION, PARAM, KLASS, VALUE, MIN, MAX, SCALE)               \
        case CC_PATCH_ID(SECTION, PARAM):                                       \
            p.SECTION##_##PARAM = cc_cast_##KLASS(scaled);                     \
            break;
        PARAMETERS
#undef ENTRY
        default: break;
    }
}
#undef CC_PATCH_ID

// MIDI clock: 24 ticks per beat. Compute BPM from the last two tick intervals
// and forward to the synth via synth_set_tempo.
static void on_midi_clock() {
    using clock = std::chrono::steady_clock;
    static clock::time_point last_tick{};
    static float             smooth_bpm = 120.0f;

    clock::time_point now = clock::now();
    if (last_tick != clock::time_point{}) {
        float interval_s = std::chrono::duration<float>(now - last_tick).count();
        if (interval_s > 0.0f && interval_s < 2.0f) {  // ignore stale/implausible gaps
            float raw_bpm = 60.0f / (interval_s * 24.0f);
            // One-pole smoothing (τ ≈ 4 ticks) to avoid jitter.
            smooth_bpm = 0.75f * smooth_bpm + 0.25f * raw_bpm;
            synth_set_tempo(smooth_bpm);
        }
    }
    last_tick = now;
}

static void on_cc_event(AppContext* ctx, uint8_t channel, uint8_t cc, uint8_t value) {
    for (uint8_t i = 0; i < CC_TABLE_LEN; i++) {
        if (cc_table[i].cc != cc) continue;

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
        midiInterface.send(msg);

        // Update live_patch and push to all SSE clients.
        {
            std::lock_guard<std::mutex> lk(ctx->live_patch_mu);
            apply_cc_to_patch(cc_table[i].section, cc_table[i].param,
                              scaled, ctx->live_patch);
        }
        server_notify_params_change(ctx);
        return;
    }
}


void midiMessageCallback(MidiChannelMessage message, void* arg) {
    AppContext* ctx = static_cast<AppContext*>(arg);

    switch (message.getType()) {
        case kmmNoteOff:
            on_note_event(message.getChannel(), message.getDataByte(0), 0);
            break;
        case kmmNoteOn:
            on_note_event(message.getChannel(), message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmControlChange:
            on_cc_event(ctx, message.getChannel(), message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmPitchBend:
            on_pitch_bend(message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmPolyphonicKeyPressure:
            break;
        case kmmProgramChange:
            if (select_patch(ctx->patch_bank, message.getDataByte(0)))
                server_notify_patch_change(ctx,
                                           ctx->patch_bank.patches[ctx->patch_bank.current],
                                           ctx->patch_bank.current);
            break;
        case kmmChannelPressure:
            break;
        case kmmSystem:
            // 0xF8 = MIDI clock tick (24 per beat)
            if (message.getStatusByte() == 0xF8)
                on_midi_clock();
            break;
        case kmmNone:
        case kmmAny:
            break;
    }
}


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
