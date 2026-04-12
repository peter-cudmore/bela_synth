#pragma once
#include <DataFifo.h>
#include <shared_mutex>
#include "config.h"
#include "coordinator.h"
#include "midi_io.h"
#include "patch_bank.h"
#include <libraries/Pipe/Pipe.h>
// All shared non-RT state. Constructed in main() and passed explicitly to
// every subsystem that needs it. No globals, no singletons.

struct AppContext {
    Config            config;
    PatchBank         patch_bank;
    std::shared_mutex patch_rwlock;   // guards patch_bank; coordinator is sole writer
    MidiInterface     midi_interface;
    Pipe              rt_to_nonrt_pipe;
    CoordinatorInbox  coordinator_inbox; // MPSC: non-RT writers → PatchCoordinator


    [[nodiscard]] bool send_to_audio_thread(const SynthMessage& msg) {
        return rt_to_nonrt_pipe.writeNonRt(msg);
    }

    [[nodiscard]] bool read_from_audio_thread(const SynthMessage& msg) {
        return rt_to_nonrt_pipe.readRt(msg);
    }
};
