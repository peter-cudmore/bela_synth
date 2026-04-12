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

    // Initial patch application is handled by the PatchCoordinator, which
    // posts a LoadPatch event on startup before the RT thread begins.
    bank.current = 0;
}

