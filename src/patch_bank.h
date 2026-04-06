#pragma once
#include "patch.h"

struct PatchBank {
    Patch   patches[MAX_PATCHES];
    uint8_t count   = 0;   // number of slots that contain a loaded patch
    uint8_t current = 0;   // index of the currently active patch
};

// Scan all slots 0..MAX_PATCHES-1, loading any that exist on disk.
// Slots that have no file are left as defaults. Always initialises every
// slot so the bank is fully usable even on a fresh install.
void load_all_patches(PatchBank& bank, const char* patches_dir);

// Switch to slot idx and apply it to the live synth.
// Returns false if idx >= MAX_PATCHES.
bool select_patch(PatchBank& bank, uint8_t idx);

// Overwrite slot with the current in-memory patch and persist to disk.
// Returns false on I/O error.
bool save_current_patch(PatchBank& bank, uint8_t slot, const char* patches_dir);
