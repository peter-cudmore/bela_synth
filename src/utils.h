//
// Created by Pete on 12/11/2023.
//

#ifndef BASS_SYNTH_UTILS_H
#define BASS_SYNTH_UTILS_H
#include <stdint.h>
#include <libraries/math_neon/math_neon.h>
#include <cmath>
#include <limits>
#include <cfloat>

inline float midi_to_freq(uint8_t note){
    return powf(2, ((float) note - 69) / 12.f) * 440.f;
}

inline float clamp(float x, float min, float max){
    if (x < min){
        return min;
    } else if ( x> max){
        return max;
    }
    return x;
}

constexpr float kLevelMinDb = -60.0f;
constexpr float kLevelMaxDb = 6.0f;

inline float db_to_factor(float gain_db) {

    if (gain_db < 20 * FLT_MIN){
        return 0.0f;
    } else {
        return powf(10.0f, gain_db / 20.0f);
    }
}

inline float max_gain_factor() {
    return db_to_factor(kLevelMaxDb);
}

inline float positive_log_from_normalized(float t, float min, float max) {
    t = clamp(t, 0.0f, 1.0f);
    return min * powf(max / min, t);
}

inline float zero_inclusive_log_from_normalized(float t, float min, float max) {
    if (t <= 0.0f) return 0.0f;
    return positive_log_from_normalized(t, min, max);
}

inline float gain_factor_from_normalized(float t, float min_db = kLevelMinDb, float max_db = kLevelMaxDb) {
    if (t <= 0.0f) return 0.0f;
    t = clamp(t, 0.0f, 1.0f);
    return db_to_factor(min_db + t * (max_db - min_db));
}

#endif//BASS_SYNTH_UTILS_H
