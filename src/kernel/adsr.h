#pragma once
#include "constants.h"
#include "../messages.h"

struct ADSRConfig {
    float attack = 20.0f; //pct
    float decay = 200.0f;
    float sustain = 0.5f;
    float release = 500.0f;
};


struct ADSRSampleDelta {
    float attack; //pct
    float decay;
    float sustain;
    float release;
};


enum ADSR_STATES: uint8_t {
    ADSR_STATE_SILENT = 0,
    ADSR_STATE_ATTACK,
    ADSR_STATE_DECAY,
    ADSR_STATE_SUSTAIN,
    ADSR_STATE_RELEASE,
};

struct ADSRState {
    ADSR_STATES phase;
    uint32_t elapsed_samples;
    float value;
};

// Compute sample deltas from config without touching state.
// Used for per-block modulation of ADSR times.
void compute_adsr_deltas(const ADSRConfig* config, ADSRSampleDelta* out);

void begin_attack(
    const ADSRConfig* times,
    ADSRSampleDelta* adsrs,
    ADSRState *state);

void begin_release(ADSRState *state);

void begin_retrigger(ADSRState* state);

// Render ADSR envelope into a plain float array.
void render_adsr_into(
    const ADSRSampleDelta* adsrs,
    ADSRState* state,
    float* out,
    usize frames);

void set_from_parameter(
    ParameterType type,
    float value,
    ADSRConfig* config);
