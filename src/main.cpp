#include <signal.h>
#include "server.h"
#include "kernel/rt_main.h"
#include "app_context.h"
#include "coordinator.h"

static AppContext* g_ctx = nullptr;

void interrupt_handler(int) {
    if (g_ctx) coordinator_stop(g_ctx);
    stop_server();
}

int main() {
    signal(SIGINT,  interrupt_handler);
    signal(SIGTERM, interrupt_handler);

    AppContext ctx{};
    g_ctx = &ctx;

    config_defaults(ctx.config);
    config_load(ctx.config, CONFIG_PATH);

    if (synth_engine_init(&ctx) != 0)
        return 1;


    // Load patch bank from disk. PatchCoordinator will apply the initial
    // patch to the RT thread once both are running.
    server_init(&ctx);

    // Start coordinator: posts LoadPatch{0} to prime the RT FIFO, then
    // begins processing the coordinator_inbox in its own thread.
    coordinator_start(&ctx);

    if (synth_engine_start() != 0) {
        coordinator_stop(&ctx);
        return 1;
    }

    run_server(&ctx);  // blocks until stop_server() is called

    synth_engine_stop();
    return 0;
}
