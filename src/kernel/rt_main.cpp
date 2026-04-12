#include <Bela.h>
#include <cmath>
#include <libraries/math_neon/math_neon.h>
#include <signal.h>
#include <stdint.h>

#include "synth.h"
#include "constants.h"

#include "../midi_io.h"
#include "../app_context.h"
#include "rt_main.h"
#include <messages.hpp>

float sample_time;
float sample_rate;

bool setup(BelaContext* context, void* userData) {
    sample_time = 1.0f / context->audioSampleRate;
    sample_rate = context->audioSampleRate;

    AppContext* ctx = static_cast<AppContext*>(userData);
    synth_set_patch_bank(&ctx->patch_bank);

    // Initialize the coordinator → RT FIFO. Must happen before coordinator_start()
    // and before synth_engine_start() so both ends are ready on first use.
    // Capacity 128: a worst-case full-patch delta sends ~80 SynthMessages.

    if (!ctx->midi_interface.setup(ctx->config.midi_port, ctx)) {
        rt_printf("Error: unable to setup midi");
        return false;
    }

    return true;
}

// Realtime loop: drain both FIFOs each block before rendering.
//   midi_interface.queue — note/performance events from the MIDI thread (SPSC)
//   patch_fifo           — parameter ramps and patch loads from PatchCoordinator (SPSC)
void render(BelaContext* context, void* userData) {
    AppContext* ctx = static_cast<AppContext*>(userData);
    SynthMessage msg;

    while (ctx->midi_interface.read_rt(msg))
        handle_event(msg);

    // NOTE: ctx->patch_fifo is read here without a lock. The coordinator is
    // the sole writer (SPSC guarantee). No lock is needed or safe on RT.
    while (ctx->rt_to_nonrt_pipe.readRt(msg)) {
        handle_event(msg);
    }

    render_into(context->audioOut, context->audioFrames, context->audioOutChannels);
}

void cleanup(BelaContext* context, void* userData) {}

static BelaInitSettings g_settings;

int synth_engine_init(AppContext* ctx) {
    Bela_defaultSettings(&g_settings);
    g_settings.setup     = setup;
    g_settings.render    = render;
    g_settings.cleanup   = cleanup;
    g_settings.interleave = 1;

    if (Bela_initAudio(&g_settings, ctx) != 0) {
        fprintf(stderr, "Error: unable to initialise audio");
        return -1;
    }
    return 0;
}

int synth_engine_start() {
    if (Bela_startAudio()) {
        fprintf(stderr, "Error: unable to start real-time audio");
        synth_engine_stop();
        return -1;
    }
    return 0;
}

void synth_engine_stop() {
    Bela_stopAudio();
    Bela_cleanupAudio();
}
