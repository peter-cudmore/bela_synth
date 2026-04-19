#pragma once
#include "patch.h"



struct PatchBank {
    Patch   patches[MAX_PATCHES];
    uint8_t count   = 0;   // number of slots that contain a loaded patch
    uint8_t current = 0;   // index of the currently active patch
};

struct PatchBankManager {

    PatchBank* bank;
    int shared_memory_fd;

    int init();
    ~PatchBankManager();

    void load_from_file(const char* patches_dir);
    bool save_current_patch(uint8_t slot, const char* patches_dir) const;
};

