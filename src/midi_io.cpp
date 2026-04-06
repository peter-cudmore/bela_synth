#include "midi_io.h"
#include "patch_bank.h"
#include "server.h"
#include <messages.hpp>
#include "../external/include/libraries/Midi/Midi.h"

extern PatchBank patch_bank;

// --- CC lookup table --------------------------------------------------------

// Map each KLASS name used in PARAMETERS to a small integer tag so we can
// set the right union field at runtime without templates or virtual dispatch.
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

const char* midi_port = "hw:1,0,0";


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

static void on_cc_event(uint8_t channel, uint8_t cc, uint8_t value) {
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
                msg.value.value_float = scaled;
                break;
            case KLASS_TAG_int8_t:
                msg.value.value_int8_t = (int8_t)scaled;
                break;
            case KLASS_TAG_uint8_t:
                msg.value.value_uint8_t = (uint8_t)scaled;
                break;
            case KLASS_TAG_WaveformEnum:
                msg.value.value_WaveformEnum = (WaveformEnum)(int)scaled;
                break;
            case KLASS_TAG_FilterModeEnum:
                msg.value.value_FilterModeEnum = (FilterModeEnum)(int)scaled;
                break;
        }

        midiInterface.send(msg);
        return;
    }
}


void midiMessageCallback(MidiChannelMessage message, void* arg) {
    switch (message.getType()) {
        case kmmNoteOff:
            on_note_event(message.getChannel(), message.getDataByte(0), 0);
            break;
        case kmmNoteOn:
            on_note_event(message.getChannel(), message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmControlChange:
            on_cc_event(message.getChannel(), message.getDataByte(0), message.getDataByte(1));
            break;
        case kmmPitchBend:
        case kmmPolyphonicKeyPressure:
            break;
        case kmmProgramChange:
            if (select_patch(patch_bank, message.getDataByte(0)))
                server_notify_patch_change(patch_bank.patches[patch_bank.current],
                                           patch_bank.current);
            break;
        case kmmChannelPressure:
        case kmmSystem:
        case kmmNone:
        case kmmAny:
            break;
    }
}


bool MidiInterface::setup() {
    midi.readFrom(midi_port);
    midi.enableParser(true);
    midi.getParser()->setCallback(midiMessageCallback, (void*)midi_port);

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
