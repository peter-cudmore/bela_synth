#include "patch_bank.h"

void load_all_patches(PatchBank& bank, const char* patches_dir) {
    ensure_patch_dir(patches_dir);
    bank.count = 0;

    for (uint8_t slot = 0; slot < MAX_PATCHES; slot++) {
        init_default_patch(bank.patches[slot]);
        bank.patches[slot].name[0] = '\0';  // mark unoccupied until loaded from disk
        if (load_patch(slot, bank.patches[slot], patches_dir)) {
            bank.count++;
        }
    }

    // Apply slot 0 on startup so the synth has a known state.
    apply_patch(bank.patches[0]);
    bank.current = 0;
}

bool select_patch(PatchBank& bank, uint8_t idx) {
    if (idx >= MAX_PATCHES) return false;
    bank.current = idx;
    apply_patch(bank.patches[idx]);
    return true;
}

bool save_current_patch(PatchBank& bank, uint8_t slot, const char* patches_dir) {
    if (slot >= MAX_PATCHES) return false;
    bool ok = save_patch(bank.patches[bank.current], slot, patches_dir);
    if (ok) {
        bank.patches[slot] = bank.patches[bank.current];
        // Update count if this is a newly occupied slot.
        if (slot >= bank.count) {
            bank.count = slot + 1;
        }
    }
    return ok;
}
