#include "patch.h"
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>

#include "app_context.h"
static void patch_path(uint8_t slot, char* buf, size_t bufsz, const char* patches_dir) {
    snprintf(buf, bufsz, "%s/patch_%03d.bin", patches_dir, (int)slot);
}

void ensure_patch_dir(const char* patches_dir) {
    char parent[256];
    strncpy(parent, patches_dir, sizeof(parent) - 1);
    parent[sizeof(parent) - 1] = '\0';
    char* slash = strrchr(parent, '/');
    if (slash && slash != parent) {
        *slash = '\0';
        mkdir(parent, 0755);
    }
    mkdir(patches_dir, 0755);
}

void init_default_patch(Patch& out) {
    out = Patch{};
}


static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void clamp_loaded_patch(Patch& patch) {
    patch.Filter_Attack = clampf(patch.Filter_Attack, kEnvelopeMinMs, kEnvelopeMaxMs);
    patch.Filter_Decay = clampf(patch.Filter_Decay, kEnvelopeMinMs, kEnvelopeMaxMs);
    patch.Filter_Release = clampf(patch.Filter_Release, kEnvelopeMinMs, kEnvelopeMaxMs);
    patch.Amp_Attack = clampf(patch.Amp_Attack, kEnvelopeMinMs, kEnvelopeMaxMs);
    patch.Amp_Decay = clampf(patch.Amp_Decay, kEnvelopeMinMs, kEnvelopeMaxMs);
    patch.Amp_Release = clampf(patch.Amp_Release, kEnvelopeMinMs, kEnvelopeMaxMs);
    patch.effects_config.compressor.attack = clampf(
        patch.effects_config.compressor.attack,
        kCompressorMinTimeSeconds, kCompressorMaxTimeSeconds);
    patch.effects_config.compressor.release = clampf(
        patch.effects_config.compressor.release,
        kCompressorMinTimeSeconds, kCompressorMaxTimeSeconds);
    patch.effects_config.compressor.pre_gain_db = clampf(
        patch.effects_config.compressor.pre_gain_db,
        kCompressorPreGainMinDb, kCompressorPreGainMaxDb);
}
// ---- RT message helpers -----------------------------------------------------

static void send_float(AppContext* context, Section s, ParameterType p, float v, uint8_t ch = 0) {
    SynthMessage msg{};
    msg.destination   = s;
    msg.parameter     = p;
    msg.channel       = ch;
    msg.value.value_float = v;
    context->to_audio_thread.writeNonRt(msg);
}

static void send_uint8(AppContext* context, Section s, ParameterType p, uint8_t v, uint8_t ch = 0) {
    SynthMessage msg{};
    msg.destination       = s;
    msg.parameter         = p;
    msg.channel           = ch;
    msg.value.value_uint8_t = v;
    context->to_audio_thread.writeNonRt(msg);
}

static void send_int8(AppContext* context, Section s, ParameterType p, int8_t v, uint8_t ch = 0) {
    SynthMessage msg{};
    msg.destination      = s;
    msg.parameter        = p;
    msg.channel          = ch;
    msg.value.value_int8_t = v;
    context->to_audio_thread.writeNonRt(msg);
}

static void send_waveform(AppContext* context, Section s, WaveformEnum v) {
    SynthMessage msg{};
    msg.destination            = s;
    msg.parameter              = Waveform;
    msg.channel                = 0;
    msg.value.value_WaveformEnum = v;
    context->to_audio_thread.writeNonRt(msg);
}

static void send_filter_mode(AppContext* context,FilterModeEnum v) {
    SynthMessage msg{};
    msg.destination              = Filter;
    msg.parameter                = Mode;
    msg.channel                  = 0;
    msg.value.value_FilterModeEnum = v;
    context->to_audio_thread.writeNonRt(msg);
}

static void send_mod_slot(AppContext* context, uint8_t slot, ParameterType p, float amount) {
    SynthMessage msg{};
    msg.destination       = ModMatrix;
    msg.parameter         = p;
    msg.mod_slot          = slot;
    msg.value.value_float = amount;
    context->to_audio_thread.writeNonRt(msg);
}

static void send_mod_slot_u8(AppContext* context, uint8_t slot, ParameterType p, uint8_t v) {
    SynthMessage msg{};
    msg.destination         = ModMatrix;
    msg.parameter           = p;
    msg.mod_slot            = slot;
    msg.value.value_uint8_t = v;
    context->to_audio_thread.writeNonRt(msg);
}

// ---- Bulk patch load --------------------------------------------------------

void send_patch_load(AppContext* context, uint8_t idx) {
    SynthMessage msg{};
    msg.destination         = PatchControl;
    msg.parameter           = LoadPatch;
    msg.channel             = 0;
    msg.value.value_uint8_t = idx;
    context->to_audio_thread.writeNonRt(msg);
}

// ---- Live-edit delta --------------------------------------------------------
// Sends a SynthMessage for each field that differs between old_p and new_p.
// Used by handle_patch_params so only changed parameters travel the queue.

void send_patch_delta(AppContext* context, const Patch& o, const Patch& n) {
    // Oscillator 1
    if (o.Osc1_Waveform != n.Osc1_Waveform) send_waveform(context, Osc1, n.Osc1_Waveform);
    if (o.Osc1_Coarse   != n.Osc1_Coarse)   send_int8(context, Osc1, Coarse, n.Osc1_Coarse);
    if (o.Osc1_Fine     != n.Osc1_Fine)     send_int8(context, Osc1, Fine,   n.Osc1_Fine);
    if (o.Osc1_Gain     != n.Osc1_Gain)     send_float(context, Osc1, Gain,  n.Osc1_Gain);

    // Oscillator 2
    if (o.Osc2_Waveform != n.Osc2_Waveform) send_waveform(context, Osc2, n.Osc2_Waveform);
    if (o.Osc2_Coarse   != n.Osc2_Coarse)   send_int8(context, Osc2, Coarse, n.Osc2_Coarse);
    if (o.Osc2_Fine     != n.Osc2_Fine)     send_int8(context, Osc2, Fine,   n.Osc2_Fine);
    if (o.Osc2_Gain     != n.Osc2_Gain)     send_float(context, Osc2, Gain,  n.Osc2_Gain);

    // Oscillator 3
    if (o.Osc3_Waveform != n.Osc3_Waveform) send_waveform(context, Osc3, n.Osc3_Waveform);
    if (o.Osc3_Coarse   != n.Osc3_Coarse)   send_int8(context, Osc3, Coarse, n.Osc3_Coarse);
    if (o.Osc3_Fine     != n.Osc3_Fine)     send_int8(context, Osc3, Fine,   n.Osc3_Fine);
    if (o.Osc3_Gain     != n.Osc3_Gain)     send_float(context, Osc3, Gain,  n.Osc3_Gain);

    // Filter
    if (o.Filter_Mode      != n.Filter_Mode)      send_filter_mode(context, n.Filter_Mode);
    if (o.Filter_Cutoff    != n.Filter_Cutoff)    send_float(context, Filter, Cutoff,    n.Filter_Cutoff);
    if (o.Filter_Resonance != n.Filter_Resonance) send_float(context, Filter, Resonance, n.Filter_Resonance);
    if (o.Filter_Emphasis  != n.Filter_Emphasis)  send_float(context, Filter, Emphasis,  n.Filter_Emphasis);
    if (o.Filter_Attack    != n.Filter_Attack)    send_float(context, Filter, Attack,    n.Filter_Attack);
    if (o.Filter_Decay     != n.Filter_Decay)     send_float(context, Filter, Decay,     n.Filter_Decay);
    if (o.Filter_Sustain   != n.Filter_Sustain)   send_float(context, Filter, Sustain,   n.Filter_Sustain);
    if (o.Filter_Release   != n.Filter_Release)   send_float(context, Filter, Release,   n.Filter_Release);

    // Amp
    if (o.Amp_Gain    != n.Amp_Gain)    send_float(context, Amp, Gain,    n.Amp_Gain);
    if (o.Amp_Attack  != n.Amp_Attack)  send_float(context, Amp, Attack,  n.Amp_Attack);
    if (o.Amp_Decay   != n.Amp_Decay)   send_float(context, Amp, Decay,   n.Amp_Decay);
    if (o.Amp_Sustain != n.Amp_Sustain) send_float(context, Amp, Sustain, n.Amp_Sustain);
    if (o.Amp_Release != n.Amp_Release) send_float(context, Amp, Release, n.Amp_Release);

    // Glide / mono
    if (o.Glide_GlideTime != n.Glide_GlideTime) send_float(context, Glide, GlideTime, n.Glide_GlideTime);
    if (o.Glide_Mode      != n.Glide_Mode)      send_uint8(context, Glide, Mode, static_cast<uint8_t>(n.Glide_Mode));
    if (o.Mono_EnvelopeLegato != n.Mono_EnvelopeLegato)
        send_uint8(context, Mono, EnvelopeLegato, n.Mono_EnvelopeLegato);

    // Unison
    if (o.Unison_UnisonDetune != n.Unison_UnisonDetune)
        send_float(context, Unison, UnisonDetune, n.Unison_UnisonDetune);
    if (o.Unison_UnisonSpread != n.Unison_UnisonSpread)
        send_float(context, Unison, UnisonSpread, n.Unison_UnisonSpread);

    // LFO
    if (o.lfo_config.waveform  != n.lfo_config.waveform)
        send_uint8(context, Lfo, Waveform, (uint8_t)n.lfo_config.waveform);
    if (o.lfo_config.rate_hz   != n.lfo_config.rate_hz)
        send_float(context, Lfo, Rate, n.lfo_config.rate_hz);
    if (o.lfo_config.sync      != n.lfo_config.sync)
        send_uint8(context, Lfo, Sync, (uint8_t)n.lfo_config.sync);
    if (o.lfo_config.retrigger != n.lfo_config.retrigger)
        send_uint8(context, Lfo, Retrig, (uint8_t)n.lfo_config.retrigger);

    // Distortion
    const auto& od = o.effects_config.distortion;
    const auto& nd = n.effects_config.distortion;
    if (od.enabled != nd.enabled) send_uint8(context, Distortion, Enabled, (uint8_t)nd.enabled);
    if (od.drive   != nd.drive)   send_float(context, Distortion, Drive,   nd.drive);
    if (od.level   != nd.level)   send_float(context, Distortion, Level,   nd.level);

    // Chorus
    const auto& oc = o.effects_config.chorus;
    const auto& nc = n.effects_config.chorus;
    if (oc.enabled != nc.enabled) send_uint8(context, Chorus, Enabled, (uint8_t)nc.enabled);
    if (oc.rate    != nc.rate)    send_float(context, Chorus, Rate,    nc.rate);
    if (oc.depth   != nc.depth)   send_float(context, Chorus, Depth,   nc.depth);
    if (oc.mix     != nc.mix)     send_float(context, Chorus, Mix,     nc.mix);

    // Phaser
    const auto& op = o.effects_config.phaser;
    const auto& np = n.effects_config.phaser;
    if (op.enabled  != np.enabled)  send_uint8(context, Phaser, Enabled,  (uint8_t)np.enabled);
    if (op.rate     != np.rate)     send_float(context, Phaser, Rate,     np.rate);
    if (op.depth    != np.depth)    send_float(context, Phaser, Depth,    np.depth);
    if (op.feedback != np.feedback) send_float(context, Phaser, Feedback, np.feedback);
    if (op.mix      != np.mix)      send_float(context, Phaser, Mix,      np.mix);

    // Compressor
    const auto& ocomp = o.effects_config.compressor;
    const auto& ncomp = n.effects_config.compressor;
    if (ocomp.enabled     != ncomp.enabled)     send_uint8(context, Compressor, Enabled,   (uint8_t)ncomp.enabled);
    if (ocomp.threshold   != ncomp.threshold)   send_float(context, Compressor, Threshold, ncomp.threshold);
    if (ocomp.ratio       != ncomp.ratio)       send_float(context, Compressor, Ratio,     ncomp.ratio);
    if (ocomp.attack      != ncomp.attack)      send_float(context, Compressor, Attack,    ncomp.attack);
    if (ocomp.release     != ncomp.release)     send_float(context, Compressor, Release,   ncomp.release);
    if (ocomp.pre_gain_db != ncomp.pre_gain_db) send_float(context, Compressor, PreGainDb, ncomp.pre_gain_db);

    // Delay
    const auto& odl = o.effects_config.delay;
    const auto& ndl = n.effects_config.delay;
    if (odl.enabled  != ndl.enabled)  send_uint8(context, Delay, Enabled,  (uint8_t)ndl.enabled);
    if (odl.time     != ndl.time)     send_float(context, Delay, Time,     ndl.time);
    if (odl.feedback != ndl.feedback) send_float(context, Delay, Feedback, ndl.feedback);
    if (odl.mix      != ndl.mix)      send_float(context, Delay, Mix,      ndl.mix);

    // Mod matrix (8 slots x 3 fields)
    for (uint8_t i = 0; i < N_MOD_SLOTS; i++) {
        const ModSlot& os = o.mod_slots[i];
        const ModSlot& ns = n.mod_slots[i];
        if (os.source != ns.source)
            send_mod_slot_u8(context, i, SlotSource, (uint8_t)ns.source);
        if (os.target != ns.target)
            send_mod_slot_u8(context, i, SlotTarget, (uint8_t)ns.target);
        if (os.amount != ns.amount)
            send_mod_slot(context, i, SlotAmount, ns.amount);
    }
}

struct CompressorConfigV4 {
    bool  enabled   = false;
    float threshold = -12.0f;
    float ratio     = 4.0f;
    float attack    = 0.01f;
    float release   = 0.1f;
};

struct EffectsConfigV4 {
    DistortionConfig   distortion;
    ChorusConfig       chorus;
    PhaserConfig       phaser;
    CompressorConfigV4 compressor;
    FxDelayConfig      delay;
};

struct PatchV3 {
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
    float          Filter_Resonance    = 0.3f;
    float          Amp_Gain            = 0.8f;
    float          Filter_Cutoff       = 2000.0f;
    float          Filter_Attack       = 10.0f;
    float          Filter_Decay        = 200.0f;
    float          Filter_Sustain      = 0.7f;
    float          Filter_Release      = 300.0f;
    float          Filter_Emphasis     = 0.5f;
    float          Amp_Attack          = 10.0f;
    float          Amp_Decay           = 200.0f;
    float          Amp_Sustain         = 0.7f;
    float          Amp_Release         = 300.0f;
    float          Glide_GlideTime     = 0.0f;
    uint8_t        Glide_Legato        = 0;
    float          Unison_UnisonDetune = 10.0f;
    float          Unison_UnisonSpread = 1.0f;
    char           name[32]            = "Init";
    ModSlot        mod_slots[N_MOD_SLOTS] = {};
    LfoConfig      lfo_config             = {};
    EffectsConfigV4 effects_config        = {};
};

struct PatchV4 {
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
    float          Filter_Resonance    = 0.3f;
    float          Amp_Gain            = 0.8f;
    float          Filter_Cutoff       = 2000.0f;
    float          Filter_Attack       = 10.0f;
    float          Filter_Decay        = 200.0f;
    float          Filter_Sustain      = 0.7f;
    float          Filter_Release      = 300.0f;
    float          Filter_Emphasis     = 0.5f;
    float          Amp_Attack          = 10.0f;
    float          Amp_Decay           = 200.0f;
    float          Amp_Sustain         = 0.7f;
    float          Amp_Release         = 300.0f;
    float          Glide_GlideTime     = 0.0f;
    GlideModeEnum  Glide_Mode          = GLIDE_OFF;
    uint8_t        Mono_EnvelopeLegato = 0;
    float          Unison_UnisonDetune = 10.0f;
    float          Unison_UnisonSpread = 1.0f;
    char           name[32]            = "Init";
    ModSlot        mod_slots[N_MOD_SLOTS] = {};
    LfoConfig      lfo_config             = {};
    EffectsConfigV4 effects_config        = {};
};

static_assert(sizeof(PatchV3) == sizeof(PatchV4), "PatchV3 layout diverged");
static_assert(offsetof(PatchV3, Unison_UnisonDetune) == offsetof(PatchV4, Unison_UnisonDetune),
    "PatchV3 migration assumes stable unison offset");
static_assert(offsetof(PatchV4, effects_config) == offsetof(Patch, effects_config),
    "PatchV4 migration assumes effects config stays last");

static PatchV4 migrate_patch_v3(const PatchV3& legacy) {
    PatchV4 patch{};
    memcpy(&patch, &legacy, sizeof(legacy));
    patch.Glide_Mode = legacy.Glide_Legato ? GLIDE_LEGATO : GLIDE_OFF;
    patch.Mono_EnvelopeLegato = legacy.Glide_Legato ? 1 : 0;
    return patch;
}

static Patch migrate_patch_v4(const PatchV4& legacy) {
    Patch patch{};
    memcpy(&patch, &legacy, offsetof(PatchV4, effects_config));
    patch.effects_config.distortion = legacy.effects_config.distortion;
    patch.effects_config.chorus = legacy.effects_config.chorus;
    patch.effects_config.phaser = legacy.effects_config.phaser;
    patch.effects_config.compressor.enabled = legacy.effects_config.compressor.enabled;
    patch.effects_config.compressor.threshold = legacy.effects_config.compressor.threshold;
    patch.effects_config.compressor.ratio = legacy.effects_config.compressor.ratio;
    patch.effects_config.compressor.attack = legacy.effects_config.compressor.attack;
    patch.effects_config.compressor.release = legacy.effects_config.compressor.release;
    patch.effects_config.compressor.pre_gain_db = kCompressorPreGainMinDb;
    patch.effects_config.delay = legacy.effects_config.delay;
    clamp_loaded_patch(patch);
    return patch;
}

// ---- Patch file I/O ---------------------------------------------------------

bool save_patch(const Patch& patch, uint8_t slot, const char* patches_dir) {
    char path[320];
    patch_path(slot, path, sizeof(path), patches_dir);

    FILE* f = fopen(path, "wb");
    if (!f) return false;

    PatchFileHeader header = { PATCH_MAGIC, PATCH_VERSION, (uint32_t)sizeof(Patch) };
    bool ok = (fwrite(&header, sizeof(header), 1, f) == 1)
           && (fwrite(&patch,  sizeof(Patch),  1, f) == 1);

    fclose(f);
    return ok;
}

bool load_patch(uint8_t slot, Patch& out, const char* patches_dir) {
    char path[320];
    patch_path(slot, path, sizeof(path), patches_dir);

    FILE* f = fopen(path, "rb");
    if (!f) return false;

    PatchFileHeader header{};
    bool ok = false;

    if (fread(&header, sizeof(header), 1, f) == 1 && header.magic == PATCH_MAGIC) {
        if (header.version == PATCH_VERSION && header.size == sizeof(Patch)) {
            ok = (fread(&out, sizeof(Patch), 1, f) == 1);
            if (ok) clamp_loaded_patch(out);
        } else if (header.version == PATCH_VERSION_V4 && header.size == sizeof(PatchV4)) {
            PatchV4 legacy{};
            if (fread(&legacy, sizeof(PatchV4), 1, f) == 1) {
                out = migrate_patch_v4(legacy);
                ok = true;
            }
        } else if (header.version == PATCH_VERSION_V3 && header.size == sizeof(PatchV3)) {
            PatchV3 legacy{};
            if (fread(&legacy, sizeof(PatchV3), 1, f) == 1) {
                out = migrate_patch_v4(migrate_patch_v3(legacy));
                ok = true;
            }
        }
    }

    fclose(f);
    return ok;
}
