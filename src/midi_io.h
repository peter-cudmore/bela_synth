#pragma once
#include <DataFifo.h>
#include <libraries/Midi/Midi.h>
#include <messages.hpp>

struct AppContext;

struct MidiInterface {
    Midi     midi;
    DataFifo queue;  // SPSC: MIDI RT thread → RT audio thread (note/perf events only)
    bool setup(const char* port, AppContext* ctx);
    bool read_rt(SynthMessage& msg);
    bool send(const SynthMessage& msg);
};

