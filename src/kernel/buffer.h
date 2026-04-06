#pragma once
#include "constants.h"

// Planar mono buffer — one sample per frame.
struct MonoBuffer {
    float samples[MAX_FRAMES] = {0};
};

// Interleaved stereo buffer — L,R,L,R,... pairs, 2*MAX_FRAMES floats total.
struct StereoBuffer {
    float samples[2 * MAX_FRAMES] = {0};
};
