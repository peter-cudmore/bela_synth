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



bool setup(BelaContext* context, void* userData){
    sample_time = 1.0 / context->audioSampleRate;
    sample_rate = context->audioSampleRate;

    AppContext* ctx = static_cast<AppContext*>(userData);

//    ctx->from_audio_thread.setup("from_audio",sizeof(SynthMessage) * 128, false, false);
    ctx->to_audio_thread.setup("to_audio", sizeof(SynthMessage) * 8, false, false);
    return ctx->midiInterface.setup(ctx->config.midi_port, ctx);
}

    // Initialize the coordinator → RT FIFO. Must happen before coordinator_start()
    // and before synth_engine_start() so both ends are ready on first use.
    // Capacity 128: a worst-case full-patch delta sends ~80 SynthMessages.

    if (!ctx->midi_interface.setup(ctx->config.midi_port, ctx)) {
        rt_printf("Error: unable to setup midi");
        return false;
    }

    AppContext* ctx = static_cast<AppContext*>(userData);
    SynthMessage msg;

    // Patch Changes
    render_into(context->audioOut, context->audioFrames, context->audioOutChannels);

    while (ctx->midiInterface.read_rt(msg)) {
        handle_event(msg);

    // NOTE: ctx->patch_fifo is read here without a lock. The coordinator is
    // the sole writer (SPSC guarantee). No lock is needed or safe on RT.
    while (ctx->rt_to_nonrt_pipe.readRt(msg)) {
        handle_event(msg);
    }

    if (ctx->to_audio_thread.readRt(msg) > 0) {
        handle_event(msg);
    }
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
