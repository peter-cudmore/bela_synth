#pragma once

#include "config.h"
#include "patch.h"
#include "shm_abi.h"

#include <semaphore.h>
#include <stdint.h>

struct PatchBank {
    Patch patches[MAX_PATCHES];
    uint8_t count = 0;    // number of slots that contain a loaded patch
    uint8_t current = 0;  // index of the currently active patch
};

struct PatchBankManager {
    PatchBank* bank = nullptr;
    int shared_memory_fd = -1;
    sem_t* state_semaphore = SEM_FAILED;
    BassSynthSharedRegion* shared_region = nullptr;

    int init();
    ~PatchBankManager();

    Config& shared_config();
    const Config& shared_config() const;
    BassSynthSharedState& state();
    const BassSynthSharedState& state() const;

    void copy_config_to_shared(const Config& config);
    void copy_config_from_shared(Config& config) const;

    void load_from_file(const char* patches_dir);
    bool save_to_file(const char* patches_dir) const;
    bool save_runtime_state(const Config& config, uint8_t current_slot, const char* config_path) const;

    void set_current_slot(uint8_t slot, bool update_last_loaded_slot);
    uint64_t next_patch_bank_sequence(bool current_patch_changed);
    uint64_t next_config_sequence();
    bool notify_state_change() const;

private:
    void cleanup();
    void initialize_region();
};
