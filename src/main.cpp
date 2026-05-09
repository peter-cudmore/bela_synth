#include <signal.h>
#ifdef TEST_SHM
#include "shm_test.h"
#else
#include "server.h"
#endif
#include "kernel/rt_main.h"
#include "app_context.h"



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
#ifndef TEST_SHM
    server_init(&ctx);
#else
    shm_init(&ctx);
#endif
    if (synth_engine_start() != 0) {
        return 1;
    }
#ifndef TEST_SHM
    run_server(&ctx);  // blocks until stop_server() is called
#else
    run_shm(&ctx);
#endif

    synth_engine_stop();
    return 0;
}
