#include <signal.h>
#include "server.h"
#include "kernel/rt_main.h"
#include "app_context.h"
#include "coordinator.h"



void interrupt_handler(int)
{
    gShouldStop = 1;
    stop_server();
}

int main() {
    signal(SIGINT,  interrupt_handler);
    signal(SIGTERM, interrupt_handler);
    gShouldStop = 0;
    AppContext ctx{};
    if (ctx.patch_bank_manager.init() !=0) {
        return 1;
    };
    config_defaults(ctx.config);
    config_load(ctx.config, CONFIG_PATH);

    if (synth_engine_init(&ctx) != 0)
        return 1;


    // Load patches and apply the initial state before the RT thread starts,
    // so the synth has valid coefficients from the first audio callback.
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
