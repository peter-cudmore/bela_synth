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

MidiInterface midiInterface;


bool setup(BelaContext* context, void* userData){
    sample_time = 1.0 / context->audioSampleRate;
    sample_rate = context->audioSampleRate;

    AppContext* ctx = static_cast<AppContext*>(userData);
    synth_set_patch_bank(&ctx->patch_bank);
    return midiInterface.setup(ctx->config.midi_port, ctx);
}


// realtime loop
void render(BelaContext* context, void* userData){

    SynthMessage msg;

    /*
     * while (server.read_rt(msg) {
     *      handle_event(msg);
     *  }
     */
    while (midiInterface.read_rt(msg)) {
        handle_event(msg);
    }

    

    render_into(context->audioOut, context->audioFrames, context->audioOutChannels);

}


void cleanup(BelaContext* context, void* userData){

}

static BelaInitSettings g_settings;

int synth_engine_init(AppContext* ctx) {
    Bela_defaultSettings(&g_settings);
    g_settings.setup = setup;
    g_settings.render = render;
    g_settings.cleanup = cleanup;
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

void synth_engine_stop(){
    // Stop the audio device
    Bela_stopAudio();

    // Clean up any resources allocated for audio
    Bela_cleanupAudio();

    // All done!
}