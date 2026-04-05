#include "glide.h"

void glide_snap(GlideState* state, float note) {
    state->current_note = note;
    state->target_note  = note;
    state->step         = 0.0f;
}

void begin_glide(const GlideConfig* config, GlideState* state, float to_note) {
    state->target_note = to_note;

    if (config->time_ms <= 0.0f || state->current_note == 0.0f) {
        state->current_note = to_note;
        state->step = 0.0f;
        return;
    }

    float n_blocks = config->time_ms * sample_rate / (1000.0f * (float)MAX_FRAMES);
    if (n_blocks < 1.0f) n_blocks = 1.0f;
    state->step = (to_note - state->current_note) / n_blocks;
}

float tick_glide(GlideState* state) {
    if (state->step == 0.0f) return state->current_note;

    state->current_note += state->step;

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
