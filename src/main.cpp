//
// Created by Pete on 26/11/2023.
//

#include <signal.h>
#include "server.h"
#include "kernel/rt_main.h"
#include "app_context.h"

int gShouldStop = 0;

void interrupt_handler(int)
{
    gShouldStop = 1;
    stop_server();
}

int main() {
    signal(SIGINT, interrupt_handler);
    signal(SIGTERM, interrupt_handler);

    AppContext ctx{};
    config_defaults(ctx.config);
    config_load(ctx.config, CONFIG_PATH);

    if (synth_engine_init(&ctx) != 0)
        return 1;

    // Load patches and apply the initial state before the RT thread starts,
    // so the synth has valid coefficients from the first audio callback.
    server_init(&ctx);

    if (synth_engine_start() != 0)
        return 1;

    run_server(&ctx);

    synth_engine_stop();
    return 0;
}
