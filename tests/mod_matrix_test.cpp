#include "../src/kernel/synth.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

float sample_time = 1.0f / 48000.0f;
float sample_rate = 48000.0f;

static void fail(const char* message) {
    std::cerr << "FAIL: " << message << std::endl;
    std::exit(1);
}

static void expect(bool condition, const char* message) {
    if (!condition) fail(message);
}

static void expect_near(float actual, float expected, float tolerance, const char* message) {
    if (std::fabs(actual - expected) > tolerance) fail(message);
}

static void test_positive_pitch_tracks_filter_cutoff() {
    float base = 1000.0f;
    float higher = apply_filter_keytrack(base, 12.0f, 1.0f);
    float lower = apply_filter_keytrack(base, -12.0f, 1.0f);

    expect(higher > base, "positive pitch amount should open the filter for higher notes");
    expect(lower < base, "positive pitch amount should close the filter for lower notes");
    expect_near(higher, 2000.0f, 0.5f, "one octave up at full keytrack should double cutoff");
    expect_near(lower, 500.0f, 0.5f, "one octave down at full keytrack should halve cutoff");
}

static void test_split_env_targets_do_not_cross_route() {
    ADSRConfig base{};
    base.attack = 200.0f;
    base.decay = 300.0f;
    base.sustain = 0.5f;
    base.release = 400.0f;

    float filter_mods[N_MOD_TARGETS] = {};
    filter_mods[MOD_FILTER_ENV_ATTACK] = 0.25f;
    filter_mods[MOD_FILTER_ENV_RELEASE] = -0.20f;

    ADSRConfig filter_env = build_filter_env_mod_config(base, filter_mods);
    ADSRConfig amp_env = build_amp_env_mod_config(base, filter_mods);

    expect_near(filter_env.attack, 450.0f, 0.001f, "filter env attack target should affect filter attack");
    expect_near(filter_env.release, 200.0f, 0.001f, "filter env release target should affect filter release");
    expect_near(amp_env.attack, 200.0f, 0.001f, "filter env targets should not affect amp attack");
    expect_near(amp_env.release, 400.0f, 0.001f, "filter env targets should not affect amp release");

    float amp_mods[N_MOD_TARGETS] = {};
    amp_mods[MOD_ENV_ATTACK] = 0.10f;
    amp_mods[MOD_AMP_ENV_DECAY] = 0.20f;

    filter_env = build_filter_env_mod_config(base, amp_mods);
    amp_env = build_amp_env_mod_config(base, amp_mods);

    expect_near(filter_env.attack, 200.0f, 0.001f, "shared legacy env targets should not affect the filter envelope");
    expect_near(amp_env.attack, 300.0f, 0.001f, "legacy env targets should still affect the amp envelope");
    expect_near(amp_env.decay, 500.0f, 0.001f, "split amp env targets should affect only the amp envelope");
}

static void test_oscillator_specific_pitch_offsets_diverge() {
    OscillatorArrayConfig config{};
    OscillatorVoiceConfig voices[MAX_VOICES * N_UNISON * N_OSCS] = {};
    float offsets[N_OSCS] = { 12.0f, 0.0f, -12.0f };

    update_voice_pitch(60.0f, 0, &config, voices, 0.0f, offsets);

    expect(voices[0].phase_increment > voices[1].phase_increment,
        "osc1 positive pitch modulation should raise osc1 frequency above osc2");
    expect(voices[1].phase_increment > voices[2].phase_increment,
        "osc3 negative pitch modulation should lower osc3 frequency below osc2");
}

int main() {
    test_positive_pitch_tracks_filter_cutoff();
    test_split_env_targets_do_not_cross_route();
    test_oscillator_specific_pitch_offsets_diverge();
    std::cout << "mod_matrix_test passed" << std::endl;
    return 0;
}
