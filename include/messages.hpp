#pragma once
#include <cstdint>

// ---- Note events ------------------------------------------------------------

struct NoteOnOffEvent {
    uint8_t note;
    uint8_t vel;
};

// ---- Waveform / filter mode enums -------------------------------------------

enum WaveformEnum : uint8_t { SAW, SQR, SIN };
enum FilterModeEnum : uint8_t { HP, LP };
enum GlideModeEnum : uint8_t { GLIDE_OFF, GLIDE_LEGATO, GLIDE_ALWAYS };

// ---- Section and ParameterType ----------------------------------------------
//
// ARCHITECTURAL NOTE: All non-RT → RT communication MUST go through the
// DataFifo message queue (midiInterface.send). No shared atomics, no direct
// writes to Synth fields from non-RT threads. The RT thread is the sole
// writer of Synth/patchConfig; non-RT threads write live_patch. The queue
// is the only bridge between the two.

enum Section : uint8_t {
    Global = 0,
    Osc1,
    Osc2,
    Osc3,
    Filter,
    Amp,
    Glide,
    Mono,
    Unison,
    Lfo,
    Distortion,
    Chorus,
    Phaser,
    Compressor,
    Delay,
    ModMatrix,
    PatchControl,
    N_SECTIONS
};

enum ParameterType : uint8_t {
    // Shared across sections (disambiguation by Section)
    Waveform,       // Osc1/2/3: WaveformEnum; Lfo: LfoWaveform via value_uint8_t
    Coarse,         // Osc1/2/3: int8_t semitones
    Fine,           // Osc1/2/3: int8_t cents
    Gain,           // Osc1/2/3, Amp: float gain factor (0 = mute, up to +6 dB)
    Mode,           // Filter: FilterModeEnum; Glide: GlideModeEnum
    Cutoff,         // Filter: float Hz
    Resonance,      // Filter: float 0-1
    Emphasis,       // Filter: float -1-1 bipolar env depth
    Attack,         // Filter, Amp: float ms; Compressor: float s
    Decay,          // Filter, Amp: float ms
    Sustain,        // Filter, Amp: float 0-1
    Release,        // Filter, Amp: float ms; Compressor: float s
    GlideTime,      // Glide: float ms
    EnvelopeLegato, // Mono: uint8_t 0/1
    UnisonDetune,   // Unison: float cents
    UnisonSpread,   // Unison: float 0-1
    NoteEvents,     // Global: NoteOnOffEvent
    PitchBend,      // Global: float -1-1 normalised
    // Effects / LFO shared
    Rate,           // Lfo, Chorus, Phaser: float Hz
    Mix,            // Chorus, Phaser, Delay: float 0-1 wet
    Enabled,        // All effects: uint8_t 0/1
    Drive,          // Distortion: float 0-1
    Level,          // Distortion: float gain factor (0 = mute, up to +6 dB)
    Depth,          // Chorus, Phaser: float 0-1
    Feedback,       // Phaser, Delay: float 0-1
    Threshold,      // Compressor: float dBFS
    Ratio,          // Compressor: float
    PreGainDb,      // Compressor: float dB input drive
    Time,           // Delay: float s
    // Lfo-specific
    Sync,           // Lfo: uint8_t 0/1
    Retrig,         // Lfo: uint8_t 0/1
    // Mod matrix
    SlotSource,     // ModMatrix section: uint8_t (ModSource enum value)
    SlotTarget,     // ModMatrix section: uint8_t (ModTarget enum value)
    SlotAmount,     // ModMatrix section: float -1-1
    // Patch control
    LoadPatch,      // PatchControl section: uint8_t patch index
    // Tempo
    TempoBpm,       // Global section: float BPM (computed from MIDI clock ticks)
};

// ---- Parameter value union --------------------------------------------------

union ParameterValue {
    float          value_float;
    int8_t         value_int8_t;
    uint8_t        value_uint8_t;
    WaveformEnum   value_WaveformEnum;
    FilterModeEnum value_FilterModeEnum;
    GlideModeEnum  value_GlideModeEnum;
    NoteOnOffEvent noteEvent;
};

// ---- Message struct ---------------------------------------------------------

struct SynthMessage {
    Section       destination;
    ParameterType parameter;
    union {
        uint8_t channel;    // MIDI channel for note/pitch events
        uint8_t mod_slot;   // mod matrix slot index (0-7) for ModSlot messages
    };
    // (1 byte implicit padding before value)
    ParameterValue value;
};

// ---- LFO config -------------------------------------------------------------

enum LfoWaveform : uint8_t { LFO_SIN, LFO_TRI, LFO_SAW, LFO_SQR };

constexpr float kEnvelopeMinMs = 50.0f;
constexpr float kEnvelopeMaxMs = 2000.0f;
constexpr float kCompressorMinTimeSeconds = 0.05f;
constexpr float kCompressorMaxTimeSeconds = 2.0f;
constexpr float kCompressorPreGainMinDb = 0.0f;
constexpr float kCompressorPreGainMaxDb = 24.0f;

struct LfoConfig {
    LfoWaveform waveform  = LFO_SIN;
    float       rate_hz   = 1.0f;
    bool        sync      = false;
    bool        retrigger = false;
};

// ---- Mod matrix -------------------------------------------------------------

enum ModSource : uint8_t { MOD_PITCH, MOD_VELOCITY, MOD_AFTERTOUCH, MOD_LFO };
enum ModTarget : uint8_t {
    MOD_FILTER_CUTOFF, MOD_FILTER_RESONANCE,
    MOD_OSC_PITCH, MOD_OSC_GAIN, MOD_AMP_LEVEL, MOD_UNISON_DETUNE,
    MOD_ENV_ATTACK, MOD_ENV_DECAY, MOD_ENV_SUSTAIN, MOD_ENV_RELEASE,
    MOD_OSC1_PITCH, MOD_OSC2_PITCH, MOD_OSC3_PITCH,
    MOD_OSC1_GAIN, MOD_OSC2_GAIN, MOD_OSC3_GAIN,
    MOD_FILTER_ENV_ATTACK, MOD_FILTER_ENV_DECAY, MOD_FILTER_ENV_SUSTAIN, MOD_FILTER_ENV_RELEASE,
    MOD_AMP_ENV_ATTACK, MOD_AMP_ENV_DECAY, MOD_AMP_ENV_SUSTAIN, MOD_AMP_ENV_RELEASE,
    N_MOD_TARGETS
};

#define N_MOD_SLOTS 8

struct ModSlot {
    ModSource source = MOD_LFO;
    ModTarget target = MOD_FILTER_CUTOFF;
    float     amount = 0.0f;   // bipolar -1..+1; 0 = inactive
};

// ---- Effects config ---------------------------------------------------------

struct DistortionConfig {
    bool  enabled = false;
    float drive   = 0.5f;
    float level   = 0.8f;
};

struct ChorusConfig {
    bool  enabled = false;
    float rate    = 1.0f;
    float depth   = 0.5f;
    float mix     = 0.3f;
};

struct PhaserConfig {
    bool  enabled  = false;
    float rate     = 0.5f;
    float depth    = 0.5f;
    float feedback = 0.5f;
    float mix      = 0.3f;
};

struct CompressorConfig {
    bool  enabled     = false;
    float threshold   = -12.0f;
    float ratio       = 4.0f;
    float attack      = kCompressorMinTimeSeconds;
    float release     = 0.1f;
    float pre_gain_db = 0.0f;
};

struct FxDelayConfig {
    bool  enabled  = false;
    float time     = 0.375f;
    float feedback = 0.4f;
    float mix      = 0.3f;
};

struct EffectsConfig {
    DistortionConfig distortion;
    ChorusConfig     chorus;
    PhaserConfig     phaser;
    CompressorConfig compressor;
    FxDelayConfig    delay;
};

// ---- Patch ------------------------------------------------------------------
// Field order preserves the original PARAMETERS macro expansion order exactly
// for binary patch file compatibility (PATCH_VERSION 5).
struct Patch {
    // Oscillators
    WaveformEnum   Osc1_Waveform       = SAW;
    WaveformEnum   Osc2_Waveform       = SAW;
    WaveformEnum   Osc3_Waveform       = SAW;
    FilterModeEnum Filter_Mode         = LP;
    int8_t         Osc1_Coarse         = 0;
    int8_t         Osc1_Fine           = 0;
    float          Osc1_Gain           = 1.0f;
    int8_t         Osc2_Coarse         = 0;
    int8_t         Osc2_Fine           = 0;
    float          Osc2_Gain           = 0.0f;
    int8_t         Osc3_Coarse         = 0;
    int8_t         Osc3_Fine           = 0;
    float          Osc3_Gain           = 0.0f;
    // Filter
    float          Filter_Resonance    = 0.3f;
    float          Amp_Gain            = 0.8f;
    float          Filter_Cutoff       = 2000.0f;
    float          Filter_Attack       = kEnvelopeMinMs;
    float          Filter_Decay        = 200.0f;
    float          Filter_Sustain      = 0.7f;
    float          Filter_Release      = 300.0f;
    float          Filter_Emphasis     = 0.5f;
    // Amp
    float          Amp_Attack          = kEnvelopeMinMs;
    float          Amp_Decay           = 200.0f;
    float          Amp_Sustain         = 0.7f;
    float          Amp_Release         = 300.0f;
    // Glide / mono
    float          Glide_GlideTime      = 0.0f;
    GlideModeEnum  Glide_Mode           = GLIDE_OFF;
    uint8_t        Mono_EnvelopeLegato  = 0;
    // Unison
    float          Unison_UnisonDetune = 10.0f;
    float          Unison_UnisonSpread = 1.0f;
    // Metadata
    char           name[32]            = "Init";
    // Extended state
    ModSlot        mod_slots[N_MOD_SLOTS] = {};
    LfoConfig      lfo_config             = {};
    EffectsConfig  effects_config         = {};
};
