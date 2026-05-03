#include "glide.h"

void glide_snap(GlideState* state, float note) {
    state->current_note = note;
    state->target_note  = note;
    state->step         = 0.0f;
    state->initialized  = true;
}

void begin_glide(const GlideConfig* config, GlideState* state, float to_note) {
    state->target_note = to_note;

    if (config->time_ms <= 0.0f || !state->initialized) {
        state->current_note = to_note;
        state->step = 0.0f;
        state->initialized = true;
        return;
    }

    float n_samples = config->time_ms * sample_rate / 1000.0f;
    if (n_samples < 1.0f) n_samples = 1.0f;
    state->step = (to_note - state->current_note) / n_samples;
}

float tick_glide(GlideState* state, usize frames) {
    if (state->step == 0.0f) return state->current_note;

    state->current_note += state->step * (float)frames;

    if ((state->step > 0.0f && state->current_note >= state->target_note) ||
        (state->step < 0.0f && state->current_note <= state->target_note)) {
        state->current_note = state->target_note;
        state->step = 0.0f;
    }

    return state->current_note;
}

bool glide_active(const GlideState* state) {
    return state->step != 0.0f;
}
