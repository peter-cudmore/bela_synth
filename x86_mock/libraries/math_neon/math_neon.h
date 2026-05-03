#pragma once

#include <cmath>

inline float sinf_neon(float x) { return static_cast<float>(std::sin(x)); }
inline float cosf_neon(float x) { return static_cast<float>(std::cos(x)); }
inline float tanf_neon(float x) { return static_cast<float>(std::tan(x)); }
inline float tanhf_neon(float x) { return static_cast<float>(std::tanh(x)); }
inline float expf_neon(float x) { return static_cast<float>(std::exp(x)); }
inline float powf_neon(float x, float y) { return static_cast<float>(std::pow(x, y)); }
inline float logf_neon(float x) { return static_cast<float>(std::log(x)); }
inline float log10f_neon(float x) { return static_cast<float>(std::log10(x)); }
inline float fabsf_neon(float x) { return static_cast<float>(std::fabs(x)); }
