#pragma once
#include "constants.h"
#include <messages.hpp>

// ---- State ------------------------------------------------------------------

// Max chorus delay depth: 25 ms at 44100 Hz → round up to power-of-2.
#define CHORUS_BUF_LEN  2048

// 6-stage 1st-order all-pass phaser.
#define N_PHASER_STAGES 6

// Max delay time: 2 s at 44100 Hz.
#define DELAY_BUF_LEN   88200

struct ChorusState {
    float buf_L[CHORUS_BUF_LEN];
    float buf_R[CHORUS_BUF_LEN];
    int   write_pos;
    float lfo_phase;   // 0–1
};

struct PhaserState {
    float z_L[N_PHASER_STAGES];   // all-pass delay state
    float z_R[N_PHASER_STAGES];
    float lfo_phase;
    float fb_L;        // last all-pass output (feedback)
    float fb_R;
};

struct CompressorState {
    float env;         // peak envelope follower
};

struct DelayState {
    float buf_L[DELAY_BUF_LEN];
    float buf_R[DELAY_BUF_LEN];
    int   write_pos;
};

struct EffectsState {
    ChorusState     chorus;
    PhaserState     phaser;
    CompressorState comp;
    DelayState      delay;
};

// Process the full effects chain on interleaved stereo output.
// buffer: L,R,L,R,... interleaved; frames = number of sample frames.
void fx_process(const EffectsConfig* cfg, EffectsState* state,
                float* buffer, usize frames);
