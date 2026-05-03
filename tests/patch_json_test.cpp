#include "../src/patch_json.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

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

static void expect_contains(const std::string& haystack, const char* needle, const char* message) {
    if (haystack.find(needle) == std::string::npos) fail(message);
}

static void test_env_and_compressor_bounds_clamp() {
    Patch patch{};
    const char* json = R"JSON(
{
  "filter": { "env": { "attack": 0.01, "decay": 0.001, "sustain": 0.4, "release": 0.02 } },
  "amp":    { "env": { "attack": 0.0,  "decay": 0.02,  "sustain": 0.8, "release": 0.01 } },
  "effects": {
    "compressor": {
      "attack": 0.001,
      "release": 4.0,
      "preGainDb": 30.0
    }
  }
}
)JSON";

    expect(json_to_patch(json, patch), "json_to_patch should parse bounds fixture");
    expect_near(patch.Filter_Attack, 50.0f, 0.001f, "filter attack should clamp to 50 ms");
    expect_near(patch.Filter_Decay, 50.0f, 0.001f, "filter decay should clamp to 50 ms");
    expect_near(patch.Filter_Release, 50.0f, 0.001f, "filter release should clamp to 50 ms");
    expect_near(patch.Amp_Attack, 50.0f, 0.001f, "amp attack should clamp to 50 ms");
    expect_near(patch.Amp_Decay, 50.0f, 0.001f, "amp decay should clamp to 50 ms");
    expect_near(patch.Amp_Release, 50.0f, 0.001f, "amp release should clamp to 50 ms");
    expect_near(patch.effects_config.compressor.attack, 0.05f, 0.0001f, "compressor attack should clamp to 50 ms");
    expect_near(patch.effects_config.compressor.release, 2.0f, 0.0001f, "compressor release should clamp to 2 s");
    expect_near(patch.effects_config.compressor.pre_gain_db, 24.0f, 0.0001f, "compressor pre-gain should clamp to 24 dB");
}

static void test_mod_target_mapping_and_compressor_round_trip() {
    Patch patch{};
    const char* json = R"JSON(
{
  "effects": {
    "compressor": {
      "preGainDb": 12.5
    }
  },
  "mod_matrix": [
    { "source": "pitch",      "target": "osc1_pitch",      "amount": 0.5 },
    { "source": "lfo",        "target": "amp_env_attack",  "amount": 0.25 },
    { "source": "velocity",   "target": "osc_gain",        "amount": -0.5 },
    { "source": "aftertouch", "target": "env_attack",      "amount": 0.2 }
  ]
}
)JSON";

    expect(json_to_patch(json, patch), "json_to_patch should parse mod target fixture");
    expect(patch.mod_slots[0].target == MOD_OSC1_PITCH, "osc1_pitch should map to the split oscillator pitch target");
    expect(patch.mod_slots[1].target == MOD_AMP_ENV_ATTACK, "amp_env_attack should map to the split amp env target");
    expect(patch.mod_slots[2].target == MOD_OSC_GAIN, "legacy osc_gain should remain loadable");
    expect(patch.mod_slots[3].target == MOD_ENV_ATTACK, "legacy env_attack should remain loadable");
    expect_near(patch.effects_config.compressor.pre_gain_db, 12.5f, 0.0001f, "compressor pre-gain should parse from JSON");

    char* serialized = patch_to_json(patch);
    expect(serialized != nullptr, "patch_to_json should serialize patch");
    std::string out(serialized);
    patch_json_free(serialized);

    expect_contains(out, "\"preGainDb\":12.5", "compressor pre-gain should round-trip in JSON");
    expect_contains(out, "\"target\":\"osc1_pitch\"", "split oscillator target should serialize with the new name");
    expect_contains(out, "\"target\":\"amp_env_attack\"", "split amp env target should serialize with the new name");
    expect_contains(out, "\"target\":\"osc_gain\"", "legacy osc_gain target should still serialize with the legacy name");
    expect_contains(out, "\"target\":\"env_attack\"", "legacy env target should still serialize with the legacy name");
}

int main() {
    test_env_and_compressor_bounds_clamp();
    test_mod_target_mapping_and_compressor_round_trip();
    std::cout << "patch_json_test passed" << std::endl;
    return 0;
}
