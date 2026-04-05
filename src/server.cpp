#include "server.h"
#include "patch_bank.h"
#include "midi_io.h"

#include <Bela.h>
#include <zmq.h>
#include <cassert>
#include <unistd.h>
#include <stdio.h>

extern Patch patch;

PatchBank patch_bank;

void run_server(){
    load_all_patches(patch_bank);

    void* context = zmq_ctx_new();
    void* socket = zmq_socket(context, ZMQ_PAIR);

    assert(0 == zmq_bind(socket, "tcp://*:5555"));

    while (!gShouldStop) {
        SynthMessage msg{};
        int bytes = zmq_recv(socket, &msg, sizeof(SynthMessage), ZMQ_DONTWAIT);
        if (bytes == sizeof(SynthMessage)) {
            midiInterface.send(msg);
        }

        zmq_send(socket, &patch_bank.patches[patch_bank.current], sizeof(Patch), 0);
        usleep(15000);
    }

    fprintf(stdout, "Server exited cleanly\n");
}

