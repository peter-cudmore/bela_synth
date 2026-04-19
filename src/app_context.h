#pragma once
#include <DataFifo.h>
#include <shared_mutex>
#include "config.h"
#include "coordinator.h"
#include "midi_io.h"
#include "patch_bank.h"
#include <libraries/Pipe/Pipe.h>
#include "midi_io.h"
// All shared non-RT state. Constructed in main() and passed explicitly to
// every subsystem that needs it. No globals, no singletons.

struct AppContext {
    Config     config;
    PatchBankManager patch_bank_manager;
    MidiInterface midiInterface;
    Pipe to_audio_thread;
    Pipe from_audio_thread;
    uint8_t current_patch_id;
    const Patch& current_patch() const {
        return patch_bank_manager.bank->patches[current_patch_id];
    }
};
