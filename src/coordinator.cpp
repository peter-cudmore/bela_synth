#include "coordinator.h"

#include <iostream>

#include <shared_mutex>
#include <stdio.h>
#include <stdint.h>
#include <thread>
#include "app_context.h"
#include "patch.h"
#include "server.h"

// ---------------------------------------------------------------------------
// CC lookup table (moved from midi_io.cpp)
// ---------------------------------------------------------------------------

#define KLASS_TAG_float          0
#define KLASS_TAG_int8_t         1
#define KLASS_TAG_uint8_t        2
#define KLASS_TAG_WaveformEnum   3
#define KLASS_TAG_FilterModeEnum 4

struct CCEntry {
    uint8_t       cc;
    Section       section;
    ParameterType param;
    uint8_t       klass_tag;
    float         min;
    float         max;
};

static const CCEntry cc_table[] = {
    { 30, Osc1,       Waveform,     KLASS_TAG_WaveformEnum,   (float)SAW,  (float)SIN    },
    { 31, Osc2,       Waveform,     KLASS_TAG_WaveformEnum,   (float)SAW,  (float)SIN    },
    { 32, Osc3,       Waveform,     KLASS_TAG_WaveformEnum,   (float)SAW,  (float)SIN    },
    { 44, Filter,     Mode,         KLASS_TAG_FilterModeEnum, (float)HP,   (float)LP     },
    { 33, Osc1,       Coarse,       KLASS_TAG_int8_t,         -24.0f,       24.0f        },
    { 51, Osc1,       Fine,         KLASS_TAG_int8_t,         -100.0f,     100.0f        },
    { 52, Osc1,       Gain,         KLASS_TAG_float,           0.0f,         1.0f        },
    { 34, Osc2,       Coarse,       KLASS_TAG_int8_t,         -24.0f,       24.0f        },
    { 53, Osc2,       Fine,         KLASS_TAG_int8_t,         -100.0f,     100.0f        },
    { 54, Osc2,       Gain,         KLASS_TAG_float,           0.0f,         1.0f        },
    { 35, Osc3,       Coarse,       KLASS_TAG_int8_t,         -24.0f,       24.0f        },
    { 55, Osc3,       Fine,         KLASS_TAG_int8_t,         -100.0f,     100.0f        },
    { 56, Osc3,       Gain,         KLASS_TAG_float,           0.0f,         1.0f        },
    { 71, Filter,     Resonance,    KLASS_TAG_float,           0.0f,         1.0f        },
    { 57, Amp,        Gain,         KLASS_TAG_float,           0.0f,         1.0f        },
    { 74, Filter,     Cutoff,       KLASS_TAG_float,          20.0f,     20000.0f        },
    { 38, Filter,     Attack,       KLASS_TAG_float,           1.0f,      2000.0f        },
    { 39, Filter,     Decay,        KLASS_TAG_float,           1.0f,      2000.0f        },
    { 40, Filter,     Sustain,      KLASS_TAG_float,           0.0f,         1.0f        },
    { 41, Filter,     Release,      KLASS_TAG_float,           1.0f,      2000.0f        },
    { 43, Filter,     Emphasis,     KLASS_TAG_float,          -1.0f,         1.0f        },
    { 73, Amp,        Attack,       KLASS_TAG_float,           1.0f,      2000.0f        },
    { 36, Amp,        Decay,        KLASS_TAG_float,           1.0f,      2000.0f        },
    { 37, Amp,        Sustain,      KLASS_TAG_float,           0.0f,         1.0f        },
    { 72, Amp,        Release,      KLASS_TAG_float,           1.0f,      2000.0f        },
    { 76, Glide,      GlideTime,    KLASS_TAG_float,           0.0f,      2000.0f        },
    { 68, Glide,      Legato,       KLASS_TAG_uint8_t,         0.0f,         1.0f        },
    { 77, Unison,     UnisonDetune, KLASS_TAG_float,           0.0f,       100.0f        },
    { 78, Unison,     UnisonSpread, KLASS_TAG_float,           0.0f,         1.0f        },
};

static const uint8_t CC_TABLE_LEN = sizeof(cc_table) / sizeof(cc_table[0]);

// ---------------------------------------------------------------------------
// apply_cc_to_patch: write one CC-mapped field into a Patch struct.
// (moved from midi_io.cpp)
// ---------------------------------------------------------------------------

#define CC_ID(S, P) ((((uint16_t)(P)) << 8) | (uint16_t)(S))

static void apply_cc_to_patch(Section section, ParameterType param,
                               float scaled, Patch& p) {
    switch (CC_ID(section, param)) {
        case CC_ID(Osc1,   Waveform):     p.Osc1_Waveform       = (WaveformEnum)(int)scaled;   break;
        case CC_ID(Osc2,   Waveform):     p.Osc2_Waveform       = (WaveformEnum)(int)scaled;   break;
        case CC_ID(Osc3,   Waveform):     p.Osc3_Waveform       = (WaveformEnum)(int)scaled;   break;
        case CC_ID(Filter, Mode):         p.Filter_Mode         = (FilterModeEnum)(int)scaled; break;
        case CC_ID(Osc1,   Coarse):       p.Osc1_Coarse         = (int8_t)scaled;               break;
        case CC_ID(Osc1,   Fine):         p.Osc1_Fine           = (int8_t)scaled;               break;
        case CC_ID(Osc1,   Gain):         p.Osc1_Gain           = scaled;                       break;
        case CC_ID(Osc2,   Coarse):       p.Osc2_Coarse         = (int8_t)scaled;               break;
        case CC_ID(Osc2,   Fine):         p.Osc2_Fine           = (int8_t)scaled;               break;
        case CC_ID(Osc2,   Gain):         p.Osc2_Gain           = scaled;                       break;
        case CC_ID(Osc3,   Coarse):       p.Osc3_Coarse         = (int8_t)scaled;               break;
        case CC_ID(Osc3,   Fine):         p.Osc3_Fine           = (int8_t)scaled;               break;
        case CC_ID(Osc3,   Gain):         p.Osc3_Gain           = scaled;                       break;
        case CC_ID(Filter, Resonance):    p.Filter_Resonance    = scaled;                       break;
        case CC_ID(Amp,    Gain):         p.Amp_Gain            = scaled;                       break;
        case CC_ID(Filter, Cutoff):       p.Filter_Cutoff       = scaled;                       break;
        case CC_ID(Filter, Attack):       p.Filter_Attack       = scaled;                       break;
        case CC_ID(Filter, Decay):        p.Filter_Decay        = scaled;                       break;
        case CC_ID(Filter, Sustain):      p.Filter_Sustain      = scaled;                       break;
        case CC_ID(Filter, Release):      p.Filter_Release      = scaled;                       break;
        case CC_ID(Filter, Emphasis):     p.Filter_Emphasis     = scaled;                       break;
        case CC_ID(Amp,    Attack):       p.Amp_Attack          = scaled;                       break;
        case CC_ID(Amp,    Decay):        p.Amp_Decay           = scaled;                       break;
        case CC_ID(Amp,    Sustain):      p.Amp_Sustain         = scaled;                       break;
        case CC_ID(Amp,    Release):      p.Amp_Release         = scaled;                       break;
        case CC_ID(Glide,  GlideTime):    p.Glide_GlideTime     = scaled;                       break;
        case CC_ID(Glide,  Legato):       p.Glide_Legato        = (uint8_t)scaled;              break;
        case CC_ID(Unison, UnisonDetune): p.Unison_UnisonDetune = scaled;                       break;
        case CC_ID(Unison, UnisonSpread): p.Unison_UnisonSpread = scaled;                       break;
        default: break;
    }
}

#undef CC_ID

// ---------------------------------------------------------------------------
// RT send helpers — write SynthMessages to patch_fifo (coordinator → RT).
// These replace the midiInterface-based helpers that were in patch.cpp.
// ---------------------------------------------------------------------------

static void fifo_send_float(Pipe& pipe, Section s, ParameterType p,
                             float v, uint8_t ch = 0) {
    SynthMessage msg{};
    msg.destination       = s;
    msg.parameter         = p;
    msg.channel           = ch;
    msg.value.value_float = v;
    if (pipe.writeNonRt(msg)) { std::cerr<< "Failed to send to audio thread"<<std::endl;};
}

static void fifo_send_uint8(Pipe& pipe, Section s, ParameterType p,
                             uint8_t v, uint8_t ch = 0) {
    SynthMessage msg{};
    msg.destination         = s;
    msg.parameter           = p;
    msg.channel             = ch;
    msg.value.value_uint8_t = v;
    if (pipe.writeNonRt(msg)) { std::cerr<< "Failed to send to audio thread"<<std::endl;};
}

static void fifo_send_int8(Pipe& pipe, Section s, ParameterType p,
                            int8_t v, uint8_t ch = 0) {
    SynthMessage msg{};
    msg.destination        = s;
    msg.parameter          = p;
    msg.channel            = ch;
    msg.value.value_int8_t = v;
    if (pipe.writeNonRt(msg)) { std::cerr<< "Failed to send to audio thread"<<std::endl;};
}

static void fifo_send_waveform(Pipe& pipe, Section s, WaveformEnum v) {
    SynthMessage msg{};
    msg.destination              = s;
    msg.parameter                = Waveform;
    msg.value.value_WaveformEnum = v;
    if (pipe.writeNonRt(msg)) { std::cerr<< "Failed to send to audio thread"<<std::endl;};
}

static void fifo_send_filter_mode(Pipe& pipe, FilterModeEnum v) {
    SynthMessage msg{};
    msg.destination                = Filter;
    msg.parameter                  = Mode;
    msg.value.value_FilterModeEnum = v;
    if (pipe.writeNonRt(msg)) { std::cerr<< "Failed to send to audio thread"<<std::endl;};
}

static void fifo_send_mod_slot_float(Pipe& pipe, uint8_t slot,
                                      ParameterType p, float v) {
    SynthMessage msg{};
    msg.destination       = ModMatrix;
    msg.parameter         = p;
    msg.mod_slot          = slot;
    msg.value.value_float = v;
    if (pipe.writeNonRt(msg)) { std::cerr<< "Failed to send to audio thread"<<std::endl;};
}

static void fifo_send_mod_slot_uint8(Pipe& pipe, uint8_t slot,
                                      ParameterType p, uint8_t v) {
    SynthMessage msg{};
    msg.destination         = ModMatrix;
    msg.parameter           = p;
    msg.mod_slot            = slot;
    msg.value.value_uint8_t = v;
    if (pipe.writeNonRt(msg)) { std::cerr<< "Failed to send to audio thread"<<std::endl;};
}

// ---------------------------------------------------------------------------
// send_patch_delta: emit one SynthMessage per changed field.
// (replaces the version in patch.cpp that used the midiInterface global)
// ---------------------------------------------------------------------------

static void send_patch_delta(Pipe& fifo, const Patch& o, const Patch& n) {
    // Oscillator 1
    if (o.Osc1_Waveform != n.Osc1_Waveform) fifo_send_waveform(fifo, Osc1, n.Osc1_Waveform);
    if (o.Osc1_Coarse   != n.Osc1_Coarse)   fifo_send_int8(fifo, Osc1, Coarse, n.Osc1_Coarse);
    if (o.Osc1_Fine     != n.Osc1_Fine)     fifo_send_int8(fifo, Osc1, Fine,   n.Osc1_Fine);
    if (o.Osc1_Gain     != n.Osc1_Gain)     fifo_send_float(fifo, Osc1, Gain,  n.Osc1_Gain);

    // Oscillator 2
    if (o.Osc2_Waveform != n.Osc2_Waveform) fifo_send_waveform(fifo, Osc2, n.Osc2_Waveform);
    if (o.Osc2_Coarse   != n.Osc2_Coarse)   fifo_send_int8(fifo, Osc2, Coarse, n.Osc2_Coarse);
    if (o.Osc2_Fine     != n.Osc2_Fine)     fifo_send_int8(fifo, Osc2, Fine,   n.Osc2_Fine);
    if (o.Osc2_Gain     != n.Osc2_Gain)     fifo_send_float(fifo, Osc2, Gain,  n.Osc2_Gain);

    // Oscillator 3
    if (o.Osc3_Waveform != n.Osc3_Waveform) fifo_send_waveform(fifo, Osc3, n.Osc3_Waveform);
    if (o.Osc3_Coarse   != n.Osc3_Coarse)   fifo_send_int8(fifo, Osc3, Coarse, n.Osc3_Coarse);
    if (o.Osc3_Fine     != n.Osc3_Fine)     fifo_send_int8(fifo, Osc3, Fine,   n.Osc3_Fine);
    if (o.Osc3_Gain     != n.Osc3_Gain)     fifo_send_float(fifo, Osc3, Gain,  n.Osc3_Gain);

    // Filter
    if (o.Filter_Mode      != n.Filter_Mode)      fifo_send_filter_mode(fifo, n.Filter_Mode);
    if (o.Filter_Cutoff    != n.Filter_Cutoff)    fifo_send_float(fifo, Filter, Cutoff,    n.Filter_Cutoff);
    if (o.Filter_Resonance != n.Filter_Resonance) fifo_send_float(fifo, Filter, Resonance, n.Filter_Resonance);
    if (o.Filter_Emphasis  != n.Filter_Emphasis)  fifo_send_float(fifo, Filter, Emphasis,  n.Filter_Emphasis);
    if (o.Filter_Attack    != n.Filter_Attack)    fifo_send_float(fifo, Filter, Attack,    n.Filter_Attack);
    if (o.Filter_Decay     != n.Filter_Decay)     fifo_send_float(fifo, Filter, Decay,     n.Filter_Decay);
    if (o.Filter_Sustain   != n.Filter_Sustain)   fifo_send_float(fifo, Filter, Sustain,   n.Filter_Sustain);
    if (o.Filter_Release   != n.Filter_Release)   fifo_send_float(fifo, Filter, Release,   n.Filter_Release);

    // Amp
    if (o.Amp_Gain    != n.Amp_Gain)    fifo_send_float(fifo, Amp, Gain,    n.Amp_Gain);
    if (o.Amp_Attack  != n.Amp_Attack)  fifo_send_float(fifo, Amp, Attack,  n.Amp_Attack);
    if (o.Amp_Decay   != n.Amp_Decay)   fifo_send_float(fifo, Amp, Decay,   n.Amp_Decay);
    if (o.Amp_Sustain != n.Amp_Sustain) fifo_send_float(fifo, Amp, Sustain, n.Amp_Sustain);
    if (o.Amp_Release != n.Amp_Release) fifo_send_float(fifo, Amp, Release, n.Amp_Release);

    // Glide
    if (o.Glide_GlideTime != n.Glide_GlideTime) fifo_send_float(fifo, Glide, GlideTime, n.Glide_GlideTime);
    if (o.Glide_Legato    != n.Glide_Legato)    fifo_send_uint8(fifo, Glide, Legato,    n.Glide_Legato);

    // Unison
    if (o.Unison_UnisonDetune != n.Unison_UnisonDetune)
        fifo_send_float(fifo, Unison, UnisonDetune, n.Unison_UnisonDetune);
    if (o.Unison_UnisonSpread != n.Unison_UnisonSpread)
        fifo_send_float(fifo, Unison, UnisonSpread, n.Unison_UnisonSpread);

    // LFO
    if (o.lfo_config.waveform  != n.lfo_config.waveform)
        fifo_send_uint8(fifo, Lfo, Waveform, (uint8_t)n.lfo_config.waveform);
    if (o.lfo_config.rate_hz   != n.lfo_config.rate_hz)
        fifo_send_float(fifo, Lfo, Rate, n.lfo_config.rate_hz);
    if (o.lfo_config.sync      != n.lfo_config.sync)
        fifo_send_uint8(fifo, Lfo, Sync, (uint8_t)n.lfo_config.sync);
    if (o.lfo_config.retrigger != n.lfo_config.retrigger)
        fifo_send_uint8(fifo, Lfo, Retrig, (uint8_t)n.lfo_config.retrigger);

    // Distortion
    const auto& od = o.effects_config.distortion;
    const auto& nd = n.effects_config.distortion;
    if (od.enabled != nd.enabled) fifo_send_uint8(fifo, Distortion, Enabled, (uint8_t)nd.enabled);
    if (od.drive   != nd.drive)   fifo_send_float(fifo, Distortion, Drive,   nd.drive);
    if (od.level   != nd.level)   fifo_send_float(fifo, Distortion, Level,   nd.level);

    // Chorus
    const auto& oc = o.effects_config.chorus;
    const auto& nc = n.effects_config.chorus;
    if (oc.enabled != nc.enabled) fifo_send_uint8(fifo, Chorus, Enabled, (uint8_t)nc.enabled);
    if (oc.rate    != nc.rate)    fifo_send_float(fifo, Chorus, Rate,    nc.rate);
    if (oc.depth   != nc.depth)   fifo_send_float(fifo, Chorus, Depth,   nc.depth);
    if (oc.mix     != nc.mix)     fifo_send_float(fifo, Chorus, Mix,     nc.mix);

    // Phaser
    const auto& op = o.effects_config.phaser;
    const auto& np = n.effects_config.phaser;
    if (op.enabled  != np.enabled)  fifo_send_uint8(fifo, Phaser, Enabled,  (uint8_t)np.enabled);
    if (op.rate     != np.rate)     fifo_send_float(fifo, Phaser, Rate,     np.rate);
    if (op.depth    != np.depth)    fifo_send_float(fifo, Phaser, Depth,    np.depth);
    if (op.feedback != np.feedback) fifo_send_float(fifo, Phaser, Feedback, np.feedback);
    if (op.mix      != np.mix)      fifo_send_float(fifo, Phaser, Mix,      np.mix);

    // Compressor
    const auto& ocomp = o.effects_config.compressor;
    const auto& ncomp = n.effects_config.compressor;
    if (ocomp.enabled   != ncomp.enabled)   fifo_send_uint8(fifo, Compressor, Enabled,   (uint8_t)ncomp.enabled);
    if (ocomp.threshold != ncomp.threshold) fifo_send_float(fifo, Compressor, Threshold, ncomp.threshold);
    if (ocomp.ratio     != ncomp.ratio)     fifo_send_float(fifo, Compressor, Ratio,     ncomp.ratio);
    if (ocomp.attack    != ncomp.attack)    fifo_send_float(fifo, Compressor, Attack,    ncomp.attack);
    if (ocomp.release   != ncomp.release)   fifo_send_float(fifo, Compressor, Release,   ncomp.release);

    // Delay
    const auto& odl = o.effects_config.delay;
    const auto& ndl = n.effects_config.delay;
    if (odl.enabled  != ndl.enabled)  fifo_send_uint8(fifo, Delay, Enabled,  (uint8_t)ndl.enabled);
    if (odl.time     != ndl.time)     fifo_send_float(fifo, Delay, Time,     ndl.time);
    if (odl.feedback != ndl.feedback) fifo_send_float(fifo, Delay, Feedback, ndl.feedback);
    if (odl.mix      != ndl.mix)      fifo_send_float(fifo, Delay, Mix,      ndl.mix);

    // Mod matrix (8 slots × 3 fields each)
    for (uint8_t i = 0; i < N_MOD_SLOTS; i++) {
        const ModSlot& os = o.mod_slots[i];
        const ModSlot& ns = n.mod_slots[i];
        if (os.source != ns.source)
            fifo_send_mod_slot_uint8(fifo, i, SlotSource, (uint8_t)ns.source);
        if (os.target != ns.target)
            fifo_send_mod_slot_uint8(fifo, i, SlotTarget, (uint8_t)ns.target);
        if (os.amount != ns.amount)
            fifo_send_mod_slot_float(fifo, i, SlotAmount, ns.amount);
    }
}

// ---------------------------------------------------------------------------
// Coordinator event handlers
// ---------------------------------------------------------------------------

static void handle_cc_change(AppContext* ctx,
                              uint8_t channel, uint8_t cc, uint8_t value) {
    for (uint8_t i = 0; i < CC_TABLE_LEN; i++) {
        if (cc_table[i].cc != cc) continue;

        float t      = value / 127.0f;
        float scaled = cc_table[i].min + t * (cc_table[i].max - cc_table[i].min);

        SynthMessage msg{};
        msg.destination = cc_table[i].section;
        msg.parameter   = cc_table[i].param;
        msg.channel     = channel;
        switch (cc_table[i].klass_tag) {
            case KLASS_TAG_float:
                msg.value.value_float = scaled;                           break;
            case KLASS_TAG_int8_t:
                msg.value.value_int8_t = (int8_t)scaled;                 break;
            case KLASS_TAG_uint8_t:
                msg.value.value_uint8_t = (uint8_t)scaled;               break;
            case KLASS_TAG_WaveformEnum:
                msg.value.value_WaveformEnum = (WaveformEnum)(int)scaled; break;
            case KLASS_TAG_FilterModeEnum:
                msg.value.value_FilterModeEnum = (FilterModeEnum)(int)scaled; break;
        }

        {
            std::unique_lock<std::shared_mutex> lk(ctx->patch_rwlock);
            apply_cc_to_patch(cc_table[i].section, cc_table[i].param,
                              scaled,
                              ctx->patch_bank.patches[ctx->patch_bank.current]);
        }

        if (!ctx->rt_to_nonrt_pipe.writeNonRt(msg)) {
            std::cerr << "Failed to send CC change message" << std::endl;
        }
        server_broadcast_params_change(ctx);
        return;
    }
}

static void handle_patch_delta(AppContext* ctx, const Patch& updated) {
    Patch old_patch;
    {
        std::unique_lock<std::shared_mutex> lk(ctx->patch_rwlock);
        old_patch = ctx->patch_bank.patches[ctx->patch_bank.current];
        ctx->patch_bank.patches[ctx->patch_bank.current] = updated;
    }
    send_patch_delta(ctx->rt_to_nonrt_pipe, old_patch, updated);
    server_broadcast_params_change(ctx);
}

static void handle_load_patch(AppContext* ctx, uint8_t slot) {
    if (slot >= MAX_PATCHES) return;
    {
        std::unique_lock<std::shared_mutex> lk(ctx->patch_rwlock);
        ctx->patch_bank.current = slot;
    }
    SynthMessage msg{};
    msg.destination         = PatchControl;
    msg.parameter           = LoadPatch;
    msg.value.value_uint8_t = slot;

   if (!ctx->rt_to_nonrt_pipe.writeNonRt(msg)){
        std::cerr << "Failed to send audio thread" << std::endl;
    }
    server_broadcast_patch_change(ctx, slot);
}

static void handle_save_patch(AppContext* ctx, uint8_t slot, const Patch& patch) {
    {
        std::unique_lock<std::shared_mutex> lk(ctx->patch_rwlock);
        ctx->patch_bank.patches[slot] = patch;
    }
    save_patch(patch, slot, ctx->config.patches_dir);
}

static void handle_clear_patch(AppContext* ctx, uint8_t slot) {
    Patch empty{};
    empty.name[0] = '\0';
    {
        std::unique_lock<std::shared_mutex> lk(ctx->patch_rwlock);
        ctx->patch_bank.patches[slot] = empty;
    }
    // Intentionally no disk write — clear is in-memory only.
}

// ---------------------------------------------------------------------------
// CoordinatorInbox
// ---------------------------------------------------------------------------

void CoordinatorInbox::post(CoordinatorEvent ev) {
    {
        std::lock_guard<std::mutex> lk(mu);
        events.push_back(std::move(ev));
    }
    cv.notify_one();
}

// ---------------------------------------------------------------------------
// Thread loop
// ---------------------------------------------------------------------------

static void coordinator_thread(AppContext* ctx) {
    while (true) {
        CoordinatorEvent ev;
        {
            std::unique_lock<std::mutex> lk(ctx->coordinator_inbox.mu);
            ctx->coordinator_inbox.cv.wait(lk, [&] {
                return !ctx->coordinator_inbox.events.empty()
                    || ctx->coordinator_inbox.stop.load();
            });
            if (ctx->coordinator_inbox.stop.load()
                    && ctx->coordinator_inbox.events.empty())
                break;
            ev = std::move(ctx->coordinator_inbox.events.front());
            ctx->coordinator_inbox.events.pop_front();
        }

        switch (ev.type) {
            case CoordinatorEvent::Type::CcChange:
                handle_cc_change(ctx, ev.cc_channel, ev.cc_number, ev.cc_value);
                break;
            case CoordinatorEvent::Type::PatchDelta:
                handle_patch_delta(ctx, ev.patch);
                break;
            case CoordinatorEvent::Type::LoadPatch:
                handle_load_patch(ctx, ev.slot);
                break;
            case CoordinatorEvent::Type::SavePatch:
                handle_save_patch(ctx, ev.slot, ev.patch);
                break;
            case CoordinatorEvent::Type::ClearPatch:
                handle_clear_patch(ctx, ev.slot);
                break;
        }
    }
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

static std::thread s_coordinator_thread;

void coordinator_start(AppContext* ctx) {
    // Prime the RT FIFO with the initial patch before the audio thread starts.
    CoordinatorEvent ev{};
    ev.type = CoordinatorEvent::Type::LoadPatch;
    ev.slot = ctx->patch_bank.current;
    ctx->coordinator_inbox.post(ev);

    s_coordinator_thread = std::thread(coordinator_thread, ctx);
}

void coordinator_stop(AppContext* ctx) {
    ctx->coordinator_inbox.stop.store(true);
    ctx->coordinator_inbox.cv.notify_all();
    if (s_coordinator_thread.joinable())
        s_coordinator_thread.join();
}
