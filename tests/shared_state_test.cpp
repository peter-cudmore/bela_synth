#include "config.h"
#include "patch_bank.h"

#include <assert.h>
#include <errno.h>
#include <semaphore.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <stdlib.h>
void init_default_patch(Patch& out) {
    out = Patch{};
}

bool load_patch(uint8_t, Patch&, const char*) {
    return false;
}

bool save_patch(const Patch&, uint8_t, const char*) {
    return true;
}

void ensure_patch_dir(const char* patches_dir) {
    mkdir(patches_dir, 0755);
}

int main() {
    PatchBankManager manager;
    assert(manager.init() == 0);

    Config config{};
    config_defaults(config);
    strncpy(config.midi_port, "hw:9,9,0", sizeof(config.midi_port) - 1);
    strncpy(config.patches_dir, "/tmp/bass_synth_shared_state_test_patches", sizeof(config.patches_dir) - 1);
    config.midi_port[sizeof(config.midi_port) - 1] = '\0';
    config.patches_dir[sizeof(config.patches_dir) - 1] = '\0';

    manager.copy_config_to_shared(config);
    Config copied{};
    manager.copy_config_from_shared(copied);
    assert(strcmp(copied.midi_port, config.midi_port) == 0);
    assert(strcmp(copied.patches_dir, config.patches_dir) == 0);

    manager.set_current_slot(7, true);
    assert(manager.bank->current == 7);
    assert(manager.state().current_slot == 7);
    assert(manager.state().last_loaded_slot == 7);

    assert(manager.next_patch_bank_sequence(true) == 1);
    assert(manager.state().patch_bank_sequence == 1);
    assert(manager.state().current_patch_sequence == 1);
    assert(manager.next_config_sequence() == 1);
    assert(manager.state().config_sequence == 1);

    assert(manager.notify_state_change());
    assert(sem_trywait(manager.state_semaphore) == 0);

    char runtime_path[] = "/tmp/bass_synth_runtime_state_XXXXXX";
    int runtime_fd = mkstemp(runtime_path);
    assert(runtime_fd >= 0);
    close(runtime_fd);
    unlink(runtime_path);

    assert(manager.save_runtime_state(config, 7, runtime_path));
    Config loaded{};
    uint8_t loaded_slot = 0;
    assert(config_load_runtime(loaded, loaded_slot, runtime_path));
    assert(strcmp(loaded.midi_port, config.midi_port) == 0);
    assert(strcmp(loaded.patches_dir, config.patches_dir) == 0);
    assert(loaded_slot == 7);

    assert(manager.save_to_file(config.patches_dir));

    unlink(runtime_path);
    rmdir(config.patches_dir);
    return 0;
}
