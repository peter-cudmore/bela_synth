#include <signal.h>

#include "runtime.h"
#include "app_context.h"
#include "kernel/rt_main.h"

namespace {

void interrupt_handler(int) {
    gShouldStop = 1;
    stop_runtime();
}

bool clamp_current_slot(uint8_t& slot) {
    if (slot >= MAX_PATCHES) {
        slot = 0;
        return false;
    }
    return true;
}

}  // namespace

int main() {
    signal(SIGINT, interrupt_handler);
    signal(SIGTERM, interrupt_handler);
    gShouldStop = 0;

    AppContext ctx{};
    if (ctx.patch_bank_manager.init() != 0) {
        return 1;
    }

    uint8_t persisted_slot = 0;
    config_load_runtime(ctx.config, persisted_slot, CONFIG_PATH);
    clamp_current_slot(persisted_slot);

    ctx.patch_bank_manager.copy_config_to_shared(ctx.config);
    ctx.patch_bank_manager.load_from_file(ctx.config.patches_dir);
    ctx.current_patch_id = persisted_slot;
    ctx.patch_bank_manager.set_current_slot(ctx.current_patch_id, true);
    ctx.patch_bank_manager.next_config_sequence();
    ctx.patch_bank_manager.next_patch_bank_sequence(true);

    if (synth_engine_init(&ctx) != 0) {
        return 1;
    }

    runtime_init(&ctx);
    if (synth_engine_start() != 0) {
        return 1;
    }

    run_runtime(&ctx);
    synth_engine_stop();

    const bool saved_patches = ctx.patch_bank_manager.save_to_file(ctx.config.patches_dir);
    const bool saved_runtime = ctx.patch_bank_manager.save_runtime_state(ctx.config, ctx.current_patch_id, CONFIG_PATH);
    if (!saved_patches || !saved_runtime) {
        return 1;
    }
    return 0;
}
