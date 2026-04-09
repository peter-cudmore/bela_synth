#pragma once
#include <cstdint>

struct NoteOnOffEvent {
    uint8_t note;
    uint8_t vel;
};

enum WaveformEnum: uint8_t  {SAW, SQR, SIN};
enum FilterModeEnum:uint8_t {HP, LP};

enum Section : uint8_t {
    Global = 0,
    Osc1,
    Osc2,
    Osc3,
    Filter,
    Amp,
    Glide,
    Unison,
    N_SECTIONS
};

enum Scale {
    SCALE_STEP = 0,
    SCALE_Lin,
    SCALE_FreqExp,
    SCALE_DB,
    SCALE_PCT,
    SCALE_LogTime
};

enum ParameterType : uint8_t {
    Waveform,
    Coarse,
    Mode,
    Cutoff,
    Fine,
    Frequency,
    Resonance,
    Emphasis,
    Mix,
    Gain,
    NoteEvents,
    Attack,
    Decay,
    Sustain,
    Release,
    GlideTime,
    Legato,
    UnisonDetune,
    UnisonSpread,
    PitchBend
};

union ParameterValue {
    float time;
    float freq;
    float pct;
    uint8_t gain;

    uint8_t value_uint8_t;
    float value_float;
    int8_t value_int8_t;
    WaveformEnum value_WaveformEnum;
    FilterModeEnum value_FilterModeEnum;
    NoteOnOffEvent noteEvent;
};

struct SynthMessage {
    Section destination;
    ParameterType parameter;
    uint8_t channel;
    // 8 bit padding.
    ParameterValue value;
};

//       CC     Section  Param         Type           Default  Min      Max       Scale
#define PARAMETERS \
    ENTRY(30,   Osc1,    Waveform,     WaveformEnum,  SAW,     SAW,     SIN,      SCALE_STEP)    \
    ENTRY(31,   Osc2,    Waveform,     WaveformEnum,  SAW,     SAW,     SIN,      SCALE_STEP)    \
    ENTRY(32,   Osc3,    Waveform,     WaveformEnum,  SAW,     SAW,     SIN,      SCALE_STEP)    \
    ENTRY(44,   Filter,  Mode,         FilterModeEnum, LP,     HP,      LP,       SCALE_STEP)    \
    ENTRY(33,   Osc1,    Coarse,       int8_t,        0,       -24,     24,       SCALE_STEP)    \
    ENTRY(51,   Osc1,    Fine,         int8_t,        0,       -100,    100,      SCALE_STEP)    \
    ENTRY(52,   Osc1,    Gain,         float,         1.0f,    0.0f,    1.0f,     SCALE_Lin)     \
    ENTRY(34,   Osc2,    Coarse,       int8_t,        0,       -24,     24,       SCALE_STEP)    \
    ENTRY(53,   Osc2,    Fine,         int8_t,        0,       -100,    100,      SCALE_STEP)    \
    ENTRY(54,   Osc2,    Gain,         float,         0.0f,    0.0f,    1.0f,     SCALE_Lin)     \
    ENTRY(35,   Osc3,    Coarse,       int8_t,        0,       -24,     24,       SCALE_STEP)    \
    ENTRY(55,   Osc3,    Fine,         int8_t,        0,       -100,    100,      SCALE_STEP)    \
    ENTRY(56,   Osc3,    Gain,         float,         0.0f,    0.0f,    1.0f,     SCALE_Lin)     \
    ENTRY(71,   Filter,  Resonance,    float,         0.3f,    0.0f,    1.0f,     SCALE_Lin)     \
    ENTRY(57,   Amp,     Gain,         float,         0.8f,    0.0f,    1.0f,     SCALE_Lin)     \
    ENTRY(74,   Filter,  Cutoff,       float,         2000.0f, 20.0f,   20000.0f, SCALE_FreqExp) \
    ENTRY(38,   Filter,  Attack,       float,         10.0f,   1.0f,    2000.0f,  SCALE_LogTime) \
    ENTRY(39,   Filter,  Decay,        float,         200.0f,  1.0f,    2000.0f,  SCALE_LogTime) \
    ENTRY(40,   Filter,  Sustain,      float,         0.7f,    0.0f,    1.0f,     SCALE_Lin)     \
    ENTRY(41,   Filter,  Release,      float,         300.0f,  1.0f,    2000.0f,  SCALE_LogTime) \
    ENTRY(43,   Filter,  Emphasis,     float,         0.5f,    0.0f,    1.0f,     SCALE_Lin)     \
    ENTRY(73,   Amp,     Attack,       float,         10.0f,   1.0f,    2000.0f,  SCALE_LogTime) \
    ENTRY(36,   Amp,     Decay,        float,         200.0f,  1.0f,    2000.0f,  SCALE_LogTime) \
    ENTRY(37,   Amp,     Sustain,      float,         0.7f,    0.0f,    1.0f,     SCALE_Lin)     \
    ENTRY(72,   Amp,     Release,      float,         300.0f,  1.0f,    2000.0f,  SCALE_LogTime) \
    ENTRY(76,   Glide,   GlideTime,    float,         0.0f,    0.0f,    2000.0f,  SCALE_LogTime) \
    ENTRY(68,   Glide,   Legato,       uint8_t,       0,       0,       1,        SCALE_STEP)    \
    ENTRY(77,   Unison,  UnisonDetune, float,         10.0f,   0.0f,    100.0f,   SCALE_Lin)  \
    ENTRY(78,   Unison,  UnisonSpread, float,         1.0f,    0.0f,    1.0f,     SCALE_Lin)


// ---- LFO ------------------------------------------------------------------

enum LfoWaveform : uint8_t { LFO_SIN, LFO_TRI, LFO_SAW, LFO_SQR };

struct LfoConfig {
    LfoWaveform waveform  = LFO_SIN;
    float       rate_hz   = 1.0f;
    bool        sync      = false;
    bool        retrigger = false;
};

// ---- Mod matrix -----------------------------------------------------------

enum ModSource : uint8_t { MOD_PITCH, MOD_VELOCITY, MOD_AFTERTOUCH, MOD_LFO };
enum ModTarget : uint8_t {
    MOD_FILTER_CUTOFF, MOD_FILTER_RESONANCE,
    MOD_OSC_PITCH, MOD_OSC_GAIN, MOD_AMP_LEVEL, MOD_UNISON_DETUNE,
    MOD_ENV_ATTACK, MOD_ENV_DECAY, MOD_ENV_SUSTAIN, MOD_ENV_RELEASE,
    N_MOD_TARGETS
};

#define N_MOD_SLOTS 8

struct ModSlot {
    ModSource source = MOD_LFO;
    ModTarget target = MOD_FILTER_CUTOFF;
    float     amount = 0.0f;   // bipolar ±1.0; 0 = inactive
};

// ---- Effects -----------------------------------------------------------------

struct DistortionConfig {
    bool  enabled  = false;
    float drive    = 0.5f;   // 0–1
    float level    = 0.8f;   // 0–1 output level
};

struct ChorusConfig {
    bool  enabled = false;
    float rate    = 1.0f;   // Hz
    float depth   = 0.5f;   // 0–1
    float mix     = 0.3f;   // 0–1 wet
};

struct PhaserConfig {
    bool  enabled  = false;
    float rate     = 0.5f;
    float depth    = 0.5f;
    float feedback = 0.5f;
    float mix      = 0.3f;
};

struct CompressorConfig {
    bool  enabled   = false;
    float threshold = -12.0f;  // dBFS
    float ratio     = 4.0f;
    float attack    = 0.01f;   // seconds
    float release   = 0.1f;   // seconds
};

struct FxDelayConfig {
    bool  enabled  = false;
    float time     = 0.375f;   // seconds
    float feedback = 0.4f;
    float mix      = 0.3f;
};

struct EffectsConfig {
    DistortionConfig  distortion;
    ChorusConfig      chorus;
    PhaserConfig      phaser;
    CompressorConfig  compressor;
    FxDelayConfig     delay;
};

// ---- Patch ----------------------------------------------------------------

struct Patch {
#define ENTRY(CC, SECTION, NAME, KLASS, VALUE, MIN, MAX, SCALE) KLASS SECTION##_##NAME = VALUE;
    PARAMETERS
#undef ENTRY
    char          name[32]              = "Init";
    ModSlot       mod_slots[N_MOD_SLOTS] = {};
    LfoConfig     lfo_config             = {};
    EffectsConfig effects_config         = {};
};
