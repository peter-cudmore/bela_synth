#include "patch_bank.h"
#include <fcntl.h>
#include <iostream>
#include <ostream>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
#define SHM_NAME "patch_bank"

int PatchBankManager::init() {
    /*
    if (shared_memory_fd < 0 ) {
        shared_memory_fd = shm_open(SHM_NAME, O_RDWR | O_CREAT, 0);
        if (shared_memory_fd < 0) {
            std::cerr << "Failed to open shared memory segment" << std::endl;
            return -1;
        }
    }

    void* addr = mmap(NULL, sizeof(PatchBank), PROT_READ | PROT_WRITE , MAP_PRIVATE, shared_memory_fd, 0);
    if (addr == MAP_FAILED) {
        char msg[32];
        perror(msg);
        std::cerr << "Failed to map PatchBank: " << errno << msg << std::endl;

        close(shared_memory_fd);
        shared_memory_fd = -1;
        return -1;
    }
    this->bank = (PatchBank*) addr;
    */
    this->bank = new PatchBank();
    return 0;
}

PatchBankManager::~PatchBankManager() {
    /*
    if (shared_memory_fd > -1) {
        void* result =  (void*) munmap(this->bank, sizeof(PatchBank));
        if (result == MAP_FAILED) {
            std::cerr << "Failed to unmap PatchBank" << std::endl;
        }
        close(shared_memory_fd);
    }
    */
    delete this->bank;
}


void PatchBankManager::load_from_file(const char* patches_dir) {
    ensure_patch_dir(patches_dir);
    bank->count = 0;

    for (uint8_t slot = 0; slot < MAX_PATCHES; slot++) {
        init_default_patch(bank->patches[slot]);
        bank->patches[slot].name[0] = '\0';  // mark unoccupied until loaded from disk
        if (load_patch(slot, bank->patches[slot], patches_dir)) {
            bank->count++;
        }
    }
}

bool PatchBankManager::save_current_patch(uint8_t slot, const char *patches_dir) const {
    if (slot >= MAX_PATCHES) return false;
    bool ok = save_patch(bank->patches[bank->current], slot, patches_dir);
    if (ok) {
        bank->patches[slot] = bank->patches[bank->current];
        // Update count if this is a newly occupied slot.
        if (slot >= bank->count) {
            bank->count = slot + 1;
        }
    }
    return ok;
}
