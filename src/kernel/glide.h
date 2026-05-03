#pragma once
#include "constants.h"
#include <messages.hpp>

struct GlideConfig {
    float time_ms = 0.0f;  // 0 = snap immediately
    GlideModeEnum mode = GLIDE_OFF;
};

// Per-voice glide state. Tracks pitch in fractional MIDI note space.
struct GlideState {
    float current_note = 0.0f;
    float target_note  = 0.0f;
    float step         = 0.0f;  // notes per sample (0 when not sliding)
    bool  initialized  = false;
};

// Snap immediately to note. Use for fresh voices.
void glide_snap(GlideState* state, float note);

// Begin sliding from current_note toward to_note over config->time_ms.
// Snaps immediately if time_ms == 0 or there is no initialized source pitch.
void begin_glide(const GlideConfig* config, GlideState* state, float to_note);

// Advance state by one render block. frames is the number of audio samples advanced.
// Returns target_note and zeroes step when slide completes.
float tick_glide(GlideState* state, usize frames);

// True if a slide is currently in progress.
bool glide_active(const GlideState* state);
