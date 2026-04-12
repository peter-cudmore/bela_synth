#include "midi_io.h"
#include "app_context.h"
#include "coordinator.h"
#include <messages.hpp>
#include <chrono>

// ---------------------------------------------------------------------------
// Performance event handlers — send directly to the RT FIFO via midi_interface.
// These are latency-sensitive: note-on, pitch bend, MIDI clock.
// ---------------------------------------------------------------------------

static void on_note_event(MidiInterface* iface, uint8_t channel,
                          midi_byte_t note, midi_byte_t velocity) {
    SynthMessage msg{};
    msg.destination          = Global;
    msg.parameter            = NoteEvents;
    msg.channel              = channel;
    msg.value.noteEvent.note = note;
    msg.value.noteEvent.vel  = velocity;
    iface->send(msg);
}

static void on_pitch_bend(MidiInterface* iface, midi_byte_t lsb, midi_byte_t msb) {
    int raw = ((int)(msb & 0x7F) << 7) | (int)(lsb & 0x7F);
    float normalised = ((float)raw - 8192.0f) / 8192.0f;
    SynthMessage msg{};
    msg.destination       = Global;
    msg.parameter         = PitchBend;
    msg.value.value_float = normalised;
    iface->send(msg);
}

static void on_midi_clock(MidiInterface* iface) {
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
            iface->send(msg);
        }
    }
    last_tick = now;
}

// ---------------------------------------------------------------------------
// CC and program-change handler — post to PatchCoordinator (non-RT path).
// The coordinator owns all patch state mutations.
// ---------------------------------------------------------------------------

static void on_cc_event(AppContext* ctx, uint8_t channel,
                        uint8_t cc, uint8_t value) {
    CoordinatorEvent ev{};
    ev.type       = CoordinatorEvent::Type::CcChange;
    ev.cc_channel = channel;
    ev.cc_number  = cc;
    ev.cc_value   = value;
    ctx->coordinator_inbox.post(ev);
}

// ---------------------------------------------------------------------------
// MIDI callback (runs in Bela's MIDI thread)
// ---------------------------------------------------------------------------

void midiMessageCallback(MidiChannelMessage message, void* arg) {
    AppContext* ctx = static_cast<AppContext*>(arg);

    switch (message.getType()) {
        case kmmNoteOff:
            on_note_event(&ctx->midi_interface, message.getChannel(),
                          message.getDataByte(0), 0);
            break;
        case kmmNoteOn:
            on_note_event(&ctx->midi_interface, message.getChannel(),
                          message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmControlChange:
            on_cc_event(ctx, message.getChannel(),
                        message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmPitchBend:
            on_pitch_bend(&ctx->midi_interface,
                          message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmProgramChange: {
            CoordinatorEvent ev{};
            ev.type = CoordinatorEvent::Type::LoadPatch;
            ev.slot = message.getDataByte(0);
            ctx->coordinator_inbox.post(ev);
            break;
        }
        case kmmSystem:
            if (message.getStatusByte() == 0xF8)
                on_midi_clock(&ctx->midi_interface);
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
