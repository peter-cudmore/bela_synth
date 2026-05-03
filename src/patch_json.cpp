#include "patch_json.h"
#include "utils.h"
#include <cJSON.h>
#include <string.h>

// ---------- helpers -----------------------------------------------------------

static const char* WAVEFORM_NAMES[] = {"saw", "square", "sine"};

static WaveformEnum waveform_from_str(const char* s) {
    if (s && strcmp(s, "square") == 0) return SQR;
    if (s && strcmp(s, "sine")   == 0) return SIN;
    return SAW;
}

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static const char* lfo_waveform_name(LfoWaveform w) {
    switch (w) {
        case LFO_TRI: return "tri";
        case LFO_SAW: return "saw";
        case LFO_SQR: return "sqr";
        default:      return "sin";
    }
}

static LfoWaveform lfo_waveform_from_str(const char* s) {
    if (!s)                    return LFO_SIN;
    if (strcmp(s, "tri") == 0) return LFO_TRI;
    if (strcmp(s, "saw") == 0) return LFO_SAW;
    if (strcmp(s, "sqr") == 0) return LFO_SQR;
    return LFO_SIN;
}

static const char* glide_mode_name(GlideModeEnum mode) {
    switch (mode) {
        case GLIDE_LEGATO: return "legato";
        case GLIDE_ALWAYS: return "always";
        default:           return "off";
    }
}

static GlideModeEnum glide_mode_from_str(const char* s) {
    if (!s) return GLIDE_OFF;
    if (strcmp(s, "legato") == 0) return GLIDE_LEGATO;
    if (strcmp(s, "always") == 0) return GLIDE_ALWAYS;
    return GLIDE_OFF;
}

static const char* mod_source_name(ModSource src) {
    switch (src) {
        case MOD_PITCH:      return "pitch";
        case MOD_VELOCITY:   return "velocity";
        case MOD_AFTERTOUCH: return "aftertouch";
        default:             return "lfo";
    }
}

static ModSource mod_source_from_str(const char* s) {
    if (!s)                           return MOD_LFO;
    if (strcmp(s, "pitch") == 0)      return MOD_PITCH;
    if (strcmp(s, "velocity") == 0)   return MOD_VELOCITY;
    if (strcmp(s, "aftertouch") == 0) return MOD_AFTERTOUCH;
    return MOD_LFO;
}

static const char* mod_target_name(ModTarget t) {
    switch (t) {
        case MOD_FILTER_CUTOFF:      return "filter_cutoff";
        case MOD_FILTER_RESONANCE:   return "filter_resonance";
        case MOD_OSC_PITCH:          return "osc_pitch";
        case MOD_OSC_GAIN:           return "osc_gain";
        case MOD_AMP_LEVEL:          return "amp_level";
        case MOD_UNISON_DETUNE:      return "unison_detune";
        case MOD_ENV_ATTACK:         return "env_attack";
        case MOD_ENV_DECAY:          return "env_decay";
        case MOD_ENV_SUSTAIN:        return "env_sustain";
        case MOD_ENV_RELEASE:        return "env_release";
        case MOD_OSC1_PITCH:         return "osc1_pitch";
        case MOD_OSC2_PITCH:         return "osc2_pitch";
        case MOD_OSC3_PITCH:         return "osc3_pitch";
        case MOD_OSC1_GAIN:          return "osc1_gain";
        case MOD_OSC2_GAIN:          return "osc2_gain";
        case MOD_OSC3_GAIN:          return "osc3_gain";
        case MOD_FILTER_ENV_ATTACK:  return "filter_env_attack";
        case MOD_FILTER_ENV_DECAY:   return "filter_env_decay";
        case MOD_FILTER_ENV_SUSTAIN: return "filter_env_sustain";
        case MOD_FILTER_ENV_RELEASE: return "filter_env_release";
        case MOD_AMP_ENV_ATTACK:     return "amp_env_attack";
        case MOD_AMP_ENV_DECAY:      return "amp_env_decay";
        case MOD_AMP_ENV_SUSTAIN:    return "amp_env_sustain";
        case MOD_AMP_ENV_RELEASE:    return "amp_env_release";
        default:                     return "filter_cutoff";
    }
}

static ModTarget mod_target_from_str(const char* s) {
    if (!s)                                         return MOD_FILTER_CUTOFF;
    if (strcmp(s, "filter_cutoff") == 0)           return MOD_FILTER_CUTOFF;
    if (strcmp(s, "filter_resonance") == 0)        return MOD_FILTER_RESONANCE;
    if (strcmp(s, "osc_pitch") == 0)               return MOD_OSC_PITCH;
    if (strcmp(s, "osc_gain") == 0)                return MOD_OSC_GAIN;
    if (strcmp(s, "amp_level") == 0)               return MOD_AMP_LEVEL;
    if (strcmp(s, "unison_detune") == 0)           return MOD_UNISON_DETUNE;
    if (strcmp(s, "env_attack") == 0)              return MOD_ENV_ATTACK;
    if (strcmp(s, "env_decay") == 0)               return MOD_ENV_DECAY;
    if (strcmp(s, "env_sustain") == 0)             return MOD_ENV_SUSTAIN;
    if (strcmp(s, "env_release") == 0)             return MOD_ENV_RELEASE;
    if (strcmp(s, "osc1_pitch") == 0)              return MOD_OSC1_PITCH;
    if (strcmp(s, "osc2_pitch") == 0)              return MOD_OSC2_PITCH;
    if (strcmp(s, "osc3_pitch") == 0)              return MOD_OSC3_PITCH;
    if (strcmp(s, "osc1_gain") == 0)               return MOD_OSC1_GAIN;
    if (strcmp(s, "osc2_gain") == 0)               return MOD_OSC2_GAIN;
    if (strcmp(s, "osc3_gain") == 0)               return MOD_OSC3_GAIN;
    if (strcmp(s, "filter_env_attack") == 0)       return MOD_FILTER_ENV_ATTACK;
    if (strcmp(s, "filter_env_decay") == 0)        return MOD_FILTER_ENV_DECAY;
    if (strcmp(s, "filter_env_sustain") == 0)      return MOD_FILTER_ENV_SUSTAIN;
    if (strcmp(s, "filter_env_release") == 0)      return MOD_FILTER_ENV_RELEASE;
    if (strcmp(s, "amp_env_attack") == 0)          return MOD_AMP_ENV_ATTACK;
    if (strcmp(s, "amp_env_decay") == 0)           return MOD_AMP_ENV_DECAY;
    if (strcmp(s, "amp_env_sustain") == 0)         return MOD_AMP_ENV_SUSTAIN;
    if (strcmp(s, "amp_env_release") == 0)         return MOD_AMP_ENV_RELEASE;
    return MOD_FILTER_CUTOFF;
}

static int8_t clampi8(int v, int lo, int hi) {
    if (v < lo) return (int8_t)lo;
    if (v > hi) return (int8_t)hi;
    return (int8_t)v;
}

// ---------- serialise helpers -------------------------------------------------

static cJSON* make_env(float attack_ms, float decay_ms, float sustain, float release_ms) {
    cJSON* e = cJSON_CreateObject();
    cJSON_AddNumberToObject(e, "attack",  attack_ms  / 1000.0);
    cJSON_AddNumberToObject(e, "decay",   decay_ms   / 1000.0);
    cJSON_AddNumberToObject(e, "sustain", (double)sustain);
    cJSON_AddNumberToObject(e, "release", release_ms / 1000.0);
    return e;
}

static cJSON* make_osc(WaveformEnum waveform, float level, int8_t coarse, int8_t fine) {
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "waveform", WAVEFORM_NAMES[(int)waveform]);
    cJSON_AddNumberToObject(o, "level",    (double)level);
    int octave = (int)coarse / 12;
    int semi   = (int)coarse - octave * 12;
    cJSON_AddNumberToObject(o, "octave",   (double)octave);
    cJSON_AddNumberToObject(o, "semi",     (double)semi);
    cJSON_AddNumberToObject(o, "fine",     (double)fine);
    return o;
}

static cJSON* make_effects(const EffectsConfig& e) {
    cJSON* fx = cJSON_CreateObject();

    cJSON* dist = cJSON_CreateObject();
    cJSON_AddBoolToObject  (dist, "enabled", e.distortion.enabled ? 1 : 0);
    cJSON_AddNumberToObject(dist, "drive",   (double)e.distortion.drive);
    cJSON_AddNumberToObject(dist, "level",   (double)e.distortion.level);
    cJSON_AddItemToObject(fx, "distortion", dist);

    cJSON* chorus = cJSON_CreateObject();
    cJSON_AddBoolToObject  (chorus, "enabled", e.chorus.enabled ? 1 : 0);
    cJSON_AddNumberToObject(chorus, "rate",    (double)e.chorus.rate);
    cJSON_AddNumberToObject(chorus, "depth",   (double)e.chorus.depth);
    cJSON_AddNumberToObject(chorus, "mix",     (double)e.chorus.mix);
    cJSON_AddItemToObject(fx, "chorus", chorus);

    cJSON* phaser = cJSON_CreateObject();
    cJSON_AddBoolToObject  (phaser, "enabled",  e.phaser.enabled ? 1 : 0);
    cJSON_AddNumberToObject(phaser, "rate",      (double)e.phaser.rate);
    cJSON_AddNumberToObject(phaser, "depth",     (double)e.phaser.depth);
    cJSON_AddNumberToObject(phaser, "feedback",  (double)e.phaser.feedback);
    cJSON_AddNumberToObject(phaser, "mix",       (double)e.phaser.mix);
    cJSON_AddItemToObject(fx, "phaser", phaser);

    cJSON* comp = cJSON_CreateObject();
    cJSON_AddBoolToObject  (comp, "enabled",    e.compressor.enabled ? 1 : 0);
    cJSON_AddNumberToObject(comp, "threshold",  (double)e.compressor.threshold);
    cJSON_AddNumberToObject(comp, "ratio",      (double)e.compressor.ratio);
    cJSON_AddNumberToObject(comp, "attack",     (double)e.compressor.attack);
    cJSON_AddNumberToObject(comp, "release",    (double)e.compressor.release);
    cJSON_AddNumberToObject(comp, "preGainDb",  (double)e.compressor.pre_gain_db);
    cJSON_AddItemToObject(fx, "compressor", comp);

    cJSON* delay = cJSON_CreateObject();
    cJSON_AddBoolToObject  (delay, "enabled",  e.delay.enabled ? 1 : 0);
    cJSON_AddNumberToObject(delay, "time",     (double)e.delay.time);
    cJSON_AddNumberToObject(delay, "feedback", (double)e.delay.feedback);
    cJSON_AddNumberToObject(delay, "mix",      (double)e.delay.mix);
    cJSON_AddItemToObject(fx, "delay", delay);

    return fx;
}

// ---------- public API --------------------------------------------------------

char* patch_to_json(const Patch& p) {
    cJSON* root = cJSON_CreateObject();

    cJSON_AddStringToObject(root, "name", p.name);

    cJSON* oscs = cJSON_CreateArray();
    cJSON_AddItemToArray(oscs, make_osc(p.Osc1_Waveform, p.Osc1_Gain, p.Osc1_Coarse, p.Osc1_Fine));
    cJSON_AddItemToArray(oscs, make_osc(p.Osc2_Waveform, p.Osc2_Gain, p.Osc2_Coarse, p.Osc2_Fine));
    cJSON_AddItemToArray(oscs, make_osc(p.Osc3_Waveform, p.Osc3_Gain, p.Osc3_Coarse, p.Osc3_Fine));
    cJSON_AddItemToObject(root, "oscillators", oscs);

    cJSON* unison = cJSON_CreateObject();
    cJSON_AddNumberToObject(unison, "detune",  (double)p.Unison_UnisonDetune);
    cJSON_AddNumberToObject(unison, "spread",  (double)p.Unison_UnisonSpread);
    cJSON_AddItemToObject(root, "unison", unison);

    cJSON* filter = cJSON_CreateObject();
    cJSON_AddStringToObject(filter, "mode",      p.Filter_Mode == HP ? "hp" : "lp");
    cJSON_AddNumberToObject(filter, "cutoff",    (double)p.Filter_Cutoff);
    cJSON_AddNumberToObject(filter, "resonance", (double)p.Filter_Resonance);
    cJSON_AddItemToObject(filter, "env",
        make_env(p.Filter_Attack, p.Filter_Decay, p.Filter_Sustain, p.Filter_Release));
    cJSON_AddNumberToObject(filter, "envAmount", (double)p.Filter_Emphasis);
    cJSON_AddItemToObject(root, "filter", filter);

    cJSON* amp = cJSON_CreateObject();
    cJSON_AddNumberToObject(amp, "level", (double)p.Amp_Gain);
    cJSON_AddItemToObject(amp, "env",
        make_env(p.Amp_Attack, p.Amp_Decay, p.Amp_Sustain, p.Amp_Release));
    cJSON_AddItemToObject(root, "amp", amp);

    cJSON* glide = cJSON_CreateObject();
    cJSON_AddNumberToObject(glide, "time", (double)p.Glide_GlideTime / 1000.0);
    cJSON_AddStringToObject(glide, "mode", glide_mode_name(p.Glide_Mode));
    cJSON_AddItemToObject(root, "glide", glide);

    cJSON* mono = cJSON_CreateObject();
    cJSON_AddBoolToObject(mono, "envelope_legato", p.Mono_EnvelopeLegato ? 1 : 0);
    cJSON_AddItemToObject(root, "mono", mono);

    cJSON_AddItemToObject(root, "effects", make_effects(p.effects_config));

    // LFO
    cJSON* lfo = cJSON_CreateObject();
    cJSON_AddStringToObject(lfo, "waveform", lfo_waveform_name(p.lfo_config.waveform));
    cJSON_AddNumberToObject(lfo, "rate_hz",  (double)p.lfo_config.rate_hz);
    cJSON_AddBoolToObject(lfo, "sync",       p.lfo_config.sync      ? 1 : 0);
    cJSON_AddBoolToObject(lfo, "retrigger",  p.lfo_config.retrigger ? 1 : 0);
    cJSON_AddItemToObject(root, "lfo", lfo);

    // Mod matrix — only write active slots (amount != 0)
    cJSON* slots = cJSON_CreateArray();
    for (int i = 0; i < N_MOD_SLOTS; i++) {
        if (p.mod_slots[i].amount == 0.0f) continue;
        cJSON* slot = cJSON_CreateObject();
        cJSON_AddStringToObject(slot, "source", mod_source_name(p.mod_slots[i].source));
        cJSON_AddStringToObject(slot, "target", mod_target_name(p.mod_slots[i].target));
        cJSON_AddNumberToObject(slot, "amount", (double)p.mod_slots[i].amount);
        cJSON_AddItemToArray(slots, slot);
    }
    cJSON_AddItemToObject(root, "mod_matrix", slots);

    char* result = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return result;
}

void patch_json_free(char* json) {
    cJSON_free(json);
}

// ---------- parse helpers -----------------------------------------------------

static double get_num(cJSON* obj, const char* key, double fallback) {
    cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (item && cJSON_IsNumber(item)) return item->valuedouble;
    return fallback;
}

static int get_bool_val(cJSON* obj, const char* key, int fallback) {
    cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (item && cJSON_IsBool(item)) return cJSON_IsTrue(item) ? 1 : 0;
    return fallback;
}

static const char* get_str(cJSON* obj, const char* key) {
    cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (item && cJSON_IsString(item)) return item->valuestring;
    return nullptr;
}

static void parse_osc(cJSON* obj, WaveformEnum& waveform, float& level,
                      int8_t& coarse, int8_t& fine) {
    if (!obj || !cJSON_IsObject(obj)) return;
    const char* wf = get_str(obj, "waveform");
    if (wf) waveform = waveform_from_str(wf);
    level  = clampf((float)get_num(obj, "level", level), 0.0f, max_gain_factor());
    int octave = (int)get_num(obj, "octave", (double)((int)coarse / 12));
    int semi   = (int)get_num(obj, "semi",   (double)((int)coarse % 12));
    coarse = clampi8(octave * 12 + semi, -24, 24);
    fine   = clampi8((int)get_num(obj, "fine", fine), -100, 100);
}

static void parse_env(cJSON* obj, float& attack_ms, float& decay_ms,
                      float& sustain, float& release_ms) {
    if (!obj || !cJSON_IsObject(obj)) return;
    attack_ms  = clampf((float)(get_num(obj, "attack",  attack_ms  / 1000.0) * 1000.0), kEnvelopeMinMs, kEnvelopeMaxMs);
    decay_ms   = clampf((float)(get_num(obj, "decay",   decay_ms   / 1000.0) * 1000.0), kEnvelopeMinMs, kEnvelopeMaxMs);
    sustain    = clampf((float)get_num(obj, "sustain",  sustain),                               0.0f, 1.0f);
    release_ms = clampf((float)(get_num(obj, "release", release_ms / 1000.0) * 1000.0), kEnvelopeMinMs, kEnvelopeMaxMs);
}

bool json_to_patch(const char* json, Patch& p) {
    cJSON* root = cJSON_Parse(json);
    if (!root) return false;

    const char* name = get_str(root, "name");
    if (name) {
        strncpy(p.name, name, sizeof(p.name) - 1);
        p.name[sizeof(p.name) - 1] = '\0';
    }

    cJSON* oscs = cJSON_GetObjectItemCaseSensitive(root, "oscillators");
    if (oscs && cJSON_IsArray(oscs)) {
        parse_osc(cJSON_GetArrayItem(oscs, 0),
                  p.Osc1_Waveform, p.Osc1_Gain, p.Osc1_Coarse, p.Osc1_Fine);
        parse_osc(cJSON_GetArrayItem(oscs, 1),
                  p.Osc2_Waveform, p.Osc2_Gain, p.Osc2_Coarse, p.Osc2_Fine);
        parse_osc(cJSON_GetArrayItem(oscs, 2),
                  p.Osc3_Waveform, p.Osc3_Gain, p.Osc3_Coarse, p.Osc3_Fine);
    }

    cJSON* unison = cJSON_GetObjectItemCaseSensitive(root, "unison");
    if (unison && cJSON_IsObject(unison)) {
        p.Unison_UnisonDetune = clampf(
            (float)get_num(unison, "detune",  p.Unison_UnisonDetune), 0.0f, 100.0f);
        p.Unison_UnisonSpread = clampf(
            (float)get_num(unison, "spread",  p.Unison_UnisonSpread), 0.0f,   1.0f);
    }

    cJSON* filter = cJSON_GetObjectItemCaseSensitive(root, "filter");
    if (filter && cJSON_IsObject(filter)) {
        const char* mode = get_str(filter, "mode");
        if (mode) p.Filter_Mode = (strcmp(mode, "hp") == 0) ? HP : LP;
        p.Filter_Cutoff    = clampf((float)get_num(filter, "cutoff",    p.Filter_Cutoff),    20.0f, 20000.0f);
        p.Filter_Resonance = clampf((float)get_num(filter, "resonance", p.Filter_Resonance), 0.0f,  1.0f);
        p.Filter_Emphasis  = clampf((float)get_num(filter, "envAmount", p.Filter_Emphasis), -1.0f,  1.0f);
        parse_env(cJSON_GetObjectItemCaseSensitive(filter, "env"),
                  p.Filter_Attack, p.Filter_Decay, p.Filter_Sustain, p.Filter_Release);
    }

    cJSON* amp = cJSON_GetObjectItemCaseSensitive(root, "amp");
    if (amp && cJSON_IsObject(amp)) {
        p.Amp_Gain = clampf((float)get_num(amp, "level", p.Amp_Gain), 0.0f, max_gain_factor());
        parse_env(cJSON_GetObjectItemCaseSensitive(amp, "env"),
                  p.Amp_Attack, p.Amp_Decay, p.Amp_Sustain, p.Amp_Release);
    }

    cJSON* glide = cJSON_GetObjectItemCaseSensitive(root, "glide");
    bool has_legacy_glide_legato = false;
    uint8_t legacy_glide_legato = 0;
    if (glide && cJSON_IsObject(glide)) {
        float time_s = (float)get_num(glide, "time", (double)p.Glide_GlideTime / 1000.0);
        p.Glide_GlideTime = clampf(time_s * 1000.0f, 0.0f, 2000.0f);

        const char* mode = get_str(glide, "mode");
        if (mode) {
            p.Glide_Mode = glide_mode_from_str(mode);
        } else {
            cJSON* legacy_legato = cJSON_GetObjectItemCaseSensitive(glide, "legato");
            if (legacy_legato && cJSON_IsBool(legacy_legato)) {
                has_legacy_glide_legato = true;
                legacy_glide_legato = cJSON_IsTrue(legacy_legato) ? 1 : 0;
                p.Glide_Mode = legacy_glide_legato ? GLIDE_LEGATO : GLIDE_OFF;
            }
        }
    }

    cJSON* mono = cJSON_GetObjectItemCaseSensitive(root, "mono");
    bool mono_overrode_legacy = false;
    if (mono && cJSON_IsObject(mono)) {
        cJSON* envelope_legato = cJSON_GetObjectItemCaseSensitive(mono, "envelope_legato");
        if (envelope_legato && cJSON_IsBool(envelope_legato)) {
            p.Mono_EnvelopeLegato = cJSON_IsTrue(envelope_legato) ? 1 : 0;
            mono_overrode_legacy = true;
        }
    }
    if (!mono_overrode_legacy && has_legacy_glide_legato) {
        p.Mono_EnvelopeLegato = legacy_glide_legato;
    }

    // Effects
    cJSON* fx = cJSON_GetObjectItemCaseSensitive(root, "effects");
    if (fx && cJSON_IsObject(fx)) {
        cJSON* dist = cJSON_GetObjectItemCaseSensitive(fx, "distortion");
        if (dist && cJSON_IsObject(dist)) {
            p.effects_config.distortion.enabled = get_bool_val(dist, "enabled", 0) != 0;
            p.effects_config.distortion.drive   = clampf((float)get_num(dist, "drive", p.effects_config.distortion.drive), 0.0f, 1.0f);
            p.effects_config.distortion.level   = clampf((float)get_num(dist, "level", p.effects_config.distortion.level), 0.0f, max_gain_factor());
        }
        cJSON* ch = cJSON_GetObjectItemCaseSensitive(fx, "chorus");
        if (ch && cJSON_IsObject(ch)) {
            p.effects_config.chorus.enabled = get_bool_val(ch, "enabled", 0) != 0;
            p.effects_config.chorus.rate    = clampf((float)get_num(ch, "rate",  p.effects_config.chorus.rate),  0.01f, 20.0f);
            p.effects_config.chorus.depth   = clampf((float)get_num(ch, "depth", p.effects_config.chorus.depth), 0.0f,  1.0f);
            p.effects_config.chorus.mix     = clampf((float)get_num(ch, "mix",   p.effects_config.chorus.mix),   0.0f,  1.0f);
        }
        cJSON* ph = cJSON_GetObjectItemCaseSensitive(fx, "phaser");
        if (ph && cJSON_IsObject(ph)) {
            p.effects_config.phaser.enabled  = get_bool_val(ph, "enabled",  0) != 0;
            p.effects_config.phaser.rate     = clampf((float)get_num(ph, "rate",     p.effects_config.phaser.rate),     0.01f, 20.0f);
            p.effects_config.phaser.depth    = clampf((float)get_num(ph, "depth",    p.effects_config.phaser.depth),    0.0f,  1.0f);
            p.effects_config.phaser.feedback = clampf((float)get_num(ph, "feedback", p.effects_config.phaser.feedback), 0.0f,  1.0f);
            p.effects_config.phaser.mix      = clampf((float)get_num(ph, "mix",      p.effects_config.phaser.mix),      0.0f,  1.0f);
        }
        cJSON* co = cJSON_GetObjectItemCaseSensitive(fx, "compressor");
        if (co && cJSON_IsObject(co)) {
            p.effects_config.compressor.enabled     = get_bool_val(co, "enabled", 0) != 0;
            p.effects_config.compressor.threshold   = clampf((float)get_num(co, "threshold", p.effects_config.compressor.threshold), -60.0f, 0.0f);
            p.effects_config.compressor.ratio       = clampf((float)get_num(co, "ratio",     p.effects_config.compressor.ratio),       1.0f, 20.0f);
            p.effects_config.compressor.attack      = clampf((float)get_num(co, "attack",    p.effects_config.compressor.attack),  kCompressorMinTimeSeconds, kCompressorMaxTimeSeconds);
            p.effects_config.compressor.release     = clampf((float)get_num(co, "release",   p.effects_config.compressor.release), kCompressorMinTimeSeconds, kCompressorMaxTimeSeconds);
            p.effects_config.compressor.pre_gain_db = clampf((float)get_num(co, "preGainDb", p.effects_config.compressor.pre_gain_db), kCompressorPreGainMinDb, kCompressorPreGainMaxDb);
        }
        cJSON* dl = cJSON_GetObjectItemCaseSensitive(fx, "delay");
        if (dl && cJSON_IsObject(dl)) {
            p.effects_config.delay.enabled  = get_bool_val(dl, "enabled",  0) != 0;
            p.effects_config.delay.time     = clampf((float)get_num(dl, "time",     p.effects_config.delay.time),     0.001f, 2.0f);
            p.effects_config.delay.feedback = clampf((float)get_num(dl, "feedback", p.effects_config.delay.feedback), 0.0f,   1.0f);
            p.effects_config.delay.mix      = clampf((float)get_num(dl, "mix",      p.effects_config.delay.mix),      0.0f,   1.0f);
        }
    }

    // LFO
    cJSON* lfo = cJSON_GetObjectItemCaseSensitive(root, "lfo");
    if (lfo && cJSON_IsObject(lfo)) {
        p.lfo_config.waveform  = lfo_waveform_from_str(get_str(lfo, "waveform"));
        p.lfo_config.rate_hz   = clampf((float)get_num(lfo, "rate_hz", p.lfo_config.rate_hz), 0.01f, 20.0f);
        p.lfo_config.sync      = get_bool_val(lfo, "sync",      0) != 0;
        p.lfo_config.retrigger = get_bool_val(lfo, "retrigger", 0) != 0;
    }

    // Mod matrix
    cJSON* slots = cJSON_GetObjectItemCaseSensitive(root, "mod_matrix");
    if (slots && cJSON_IsArray(slots)) {
        int n = 0;
        cJSON* slot;
        cJSON_ArrayForEach(slot, slots) {
            if (n >= N_MOD_SLOTS) break;
            p.mod_slots[n].source = mod_source_from_str(get_str(slot, "source"));
            p.mod_slots[n].target = mod_target_from_str(get_str(slot, "target"));
            p.mod_slots[n].amount = clampf((float)get_num(slot, "amount", 0.0), -1.0f, 1.0f);
            n++;
        }
        // Zero out any remaining slots
        for (; n < N_MOD_SLOTS; n++)
            p.mod_slots[n] = ModSlot{};
    }

    cJSON_Delete(root);
    return true;
}
