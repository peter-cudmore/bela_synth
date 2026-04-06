//
// Created by Pete on 26/11/2023.
//

#include <signal.h>
#include "server.h"
#include "kernel/rt_main.h"

int gShouldStop = 0;

void interrupt_handler(int)
{
    gShouldStop = 1;
    stop_server();
}

int main() {
    signal(SIGINT, interrupt_handler);
    signal(SIGTERM, interrupt_handler);

    if (synth_engine_init() != 0)
        return 1;

    // Load patches and apply the initial state before the RT thread starts,
    // so the synth has valid coefficients from the first audio callback.
    server_init();

    if (synth_engine_start() != 0)
        return 1;

    run_server();

    synth_engine_stop();
    return 0;
}