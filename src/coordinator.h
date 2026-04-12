#pragma once
#include <DataFifo.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <messages.hpp>
#include <mutex>
#include "patch_bank.h"

struct AppContext;

// ---------------------------------------------------------------------------
// Events posted to the PatchCoordinator from non-RT threads.
// All patch state changes (CC, webapp, UI) funnel through here.
// ---------------------------------------------------------------------------

struct CoordinatorEvent {
    enum class Type : uint8_t {
        CcChange,   // raw MIDI CC from the MIDI thread
        PatchDelta, // full updated Patch from HTTP PATCH /api/parameters
        LoadPatch,  // switch to a stored slot
        SavePatch,  // write a patch to a bank slot and persist to disk
        ClearPatch, // clear a bank slot in memory (no disk write)
    } type = Type::CcChange;

    // CcChange
    uint8_t cc_channel = 0;
    uint8_t cc_number  = 0;
    uint8_t cc_value   = 0;

    // LoadPatch, SavePatch, ClearPatch
    uint8_t slot = 0;

    // PatchDelta, SavePatch (large — kept last)
    Patch patch = {};
};

// ---------------------------------------------------------------------------
// MPSC inbox for the coordinator thread.
// post() is non-blocking and safe to call from any non-RT thread.
// ---------------------------------------------------------------------------

struct CoordinatorInbox {
    std::mutex                   mu;
    std::condition_variable      cv;
    std::deque<CoordinatorEvent> events;
    std::atomic<bool>            stop{false};

    void post(CoordinatorEvent ev);
};

// ---------------------------------------------------------------------------
// Lifecycle — call from main().
// coordinator_start posts the initial LoadPatch{bank.current} so the RT
// thread receives the patch state as soon as it begins running.
// ---------------------------------------------------------------------------

void coordinator_start(AppContext* ctx);
void coordinator_stop(AppContext* ctx);
