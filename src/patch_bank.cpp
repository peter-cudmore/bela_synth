#include "patch_bank.h"

#include <cerrno>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/syscall.h>
#include "posix_ipc.h"
#include <time.h>

namespace {

uint64_t monotonic_epoch_ns() {
    timespec ts{};
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts) != 0) {
        return 1;
    }
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ull + static_cast<uint64_t>(ts.tv_nsec);
}

void patch_path(uint8_t slot, char* buf, size_t bufsz, const char* patches_dir) {
    std::snprintf(buf, bufsz, "%s/patch_%03d.bin", patches_dir, static_cast<int>(slot));
}

bool remove_patch_file(uint8_t slot, const char* patches_dir) {
    char path[320];
    patch_path(slot, path, sizeof(path), patches_dir);
    if (unlink(path) == 0 || errno == ENOENT) {
        return true;
    }
    return false;
}

}  // namespace

int PatchBankManager::init() {
    cleanup();

    posix_ipc::shm_unlink(BASS_SYNTH_STATE_SHM_OBJECT_NAME);
    posix_ipc::sem_unlink(BASS_SYNTH_STATE_SEMAPHORE_NAME);

    shared_memory_fd = posix_ipc::shm_open(BASS_SYNTH_STATE_SHM_OBJECT_NAME, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (shared_memory_fd < 0) {
        std::perror("shm_open");
        return -1;
    }

    if (ftruncate(shared_memory_fd, sizeof(BassSynthSharedRegion)) != 0) {
        std::perror("ftruncate");
        cleanup();
        return -1;
    }

    void* mapping = posix_ipc::mmap(nullptr,
                                    sizeof(BassSynthSharedRegion),
                                    PROT_READ | PROT_WRITE,
                                    MAP_SHARED,
                                    shared_memory_fd,
                                    0);
    if (mapping == MAP_FAILED) {
        std::perror("mmap");
        cleanup();
        return -1;
    }

    shared_region = static_cast<BassSynthSharedRegion*>(mapping);
    state_semaphore = posix_ipc::sem_open(BASS_SYNTH_STATE_SEMAPHORE_NAME, O_CREAT | O_EXCL, 0600, 0);
    if (state_semaphore == SEM_FAILED) {
        std::perror("sem_open");
        cleanup();
        return -1;
    }

    initialize_region();
    return 0;
}

PatchBankManager::~PatchBankManager() {
    cleanup();
}

Config& PatchBankManager::shared_config() {
    return *reinterpret_cast<Config*>(&shared_region->config);
}

const Config& PatchBankManager::shared_config() const {
    return *reinterpret_cast<const Config*>(&shared_region->config);
}

BassSynthSharedState& PatchBankManager::state() {
    return shared_region->state;
}

const BassSynthSharedState& PatchBankManager::state() const {
    return shared_region->state;
}

void PatchBankManager::copy_config_to_shared(const Config& config) {
    shared_config() = config;
}

void PatchBankManager::copy_config_from_shared(Config& config) const {
    config = shared_config();
}

void PatchBankManager::load_from_file(const char* patches_dir) {
    ensure_patch_dir(patches_dir);
    bank->count = 0;

    for (uint8_t slot = 0; slot < MAX_PATCHES; ++slot) {
        init_default_patch(bank->patches[slot]);
        bank->patches[slot].name[0] = '\0';
        if (load_patch(slot, bank->patches[slot], patches_dir)) {
            bank->count++;
        }
    }
}

bool PatchBankManager::save_to_file(const char* patches_dir) const {
    ensure_patch_dir(patches_dir);
    bool ok = true;
    for (uint8_t slot = 0; slot < MAX_PATCHES; ++slot) {
        const Patch& patch = bank->patches[slot];
        if (patch.name[0] == '\0') {
            ok = remove_patch_file(slot, patches_dir) && ok;
            continue;
        }
        ok = save_patch(patch, slot, patches_dir) && ok;
    }
    return ok;
}

bool PatchBankManager::save_runtime_state(const Config& config, uint8_t current_slot, const char* config_path) const {
    return config_save_runtime(config, current_slot, config_path);
}

void PatchBankManager::set_current_slot(uint8_t slot, bool update_last_loaded_slot) {
    bank->current = slot;
    state().current_slot = slot;
    if (update_last_loaded_slot) {
        state().last_loaded_slot = slot;
    }
}

uint64_t PatchBankManager::next_patch_bank_sequence(bool current_patch_changed) {
    const uint64_t next = state().patch_bank_sequence + 1;
    state().patch_bank_sequence = next;
    if (current_patch_changed) {
        state().current_patch_sequence += 1;
    }
    return next;
}

uint64_t PatchBankManager::next_config_sequence() {
    const uint64_t next = state().config_sequence + 1;
    state().config_sequence = next;
    return next;
}

bool PatchBankManager::notify_state_change() const {
    return state_semaphore != SEM_FAILED && posix_ipc::sem_post(state_semaphore) == 0;
}

void PatchBankManager::cleanup() {
    if (state_semaphore != SEM_FAILED) {
        posix_ipc::sem_close(state_semaphore);
        state_semaphore = SEM_FAILED;
    }
    if (shared_region != nullptr) {
        posix_ipc::munmap(shared_region, sizeof(BassSynthSharedRegion));
        shared_region = nullptr;
    }
    if (shared_memory_fd >= 0) {
        posix_ipc::close(shared_memory_fd);
        shared_memory_fd = -1;
    }
    bank = nullptr;

    posix_ipc::shm_unlink(BASS_SYNTH_STATE_SHM_OBJECT_NAME);
    posix_ipc::sem_unlink(BASS_SYNTH_STATE_SEMAPHORE_NAME);
}

void PatchBankManager::initialize_region() {
    std::memset(shared_region, 0, sizeof(*shared_region));
    shared_region->header.magic = BASS_SYNTH_SHM_ABI_MAGIC;
    shared_region->header.abi_version = BASS_SYNTH_SHM_ABI_VERSION;
    shared_region->header.region_size = sizeof(BassSynthSharedRegion);
    shared_region->header.owner_epoch = monotonic_epoch_ns();

    shared_region->state.current_slot = 0;
    shared_region->state.last_loaded_slot = 0;
    shared_region->state.last_command_status = BASS_SYNTH_COMMAND_STATUS_OK;

    bank = reinterpret_cast<PatchBank*>(&shared_region->patch_bank);
    init_default_patch(bank->patches[0]);
}
