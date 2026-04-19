#include "patch.h"
#include <stdio.h>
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

    // Glide
    if (o.Glide_GlideTime != n.Glide_GlideTime) send_float(context, Glide, GlideTime, n.Glide_GlideTime);
    if (o.Glide_Legato    != n.Glide_Legato)    send_uint8(context, Glide, Legato,    n.Glide_Legato);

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
    if (ocomp.enabled   != ncomp.enabled)   send_uint8(context, Compressor, Enabled,   (uint8_t)ncomp.enabled);
    if (ocomp.threshold != ncomp.threshold) send_float(context, Compressor, Threshold, ncomp.threshold);
    if (ocomp.ratio     != ncomp.ratio)     send_float(context, Compressor, Ratio,     ncomp.ratio);
    if (ocomp.attack    != ncomp.attack)    send_float(context, Compressor, Attack,    ncomp.attack);
    if (ocomp.release   != ncomp.release)   send_float(context, Compressor, Release,   ncomp.release);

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

    if (fread(&header, sizeof(header), 1, f) == 1
            && header.magic   == PATCH_MAGIC
            && header.version == PATCH_VERSION
            && header.size    == sizeof(Patch)) {
        ok = (fread(&out, sizeof(Patch), 1, f) == 1);
    }

    fclose(f);
    return ok;
}
