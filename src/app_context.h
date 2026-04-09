#pragma once
#include "config.h"
#include "patch_bank.h"
#include <messages.hpp>
#include <mutex>

// All shared non-RT state. Constructed in main() and passed explicitly to
// every subsystem that needs it. No globals, no singletons.
struct AppContext {
    Config     config;
    PatchBank  patch_bank;
    Patch      live_patch;
    std::mutex live_patch_mu;  // guards live_patch across HTTP and MIDI threads
};
