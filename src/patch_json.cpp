#include "patch_json.h"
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

static cJSON* make_effects_stub() {
    cJSON* fx = cJSON_CreateObject();

    cJSON* dist = cJSON_CreateObject();
    cJSON_AddBoolToObject(dist, "enabled", 0);
    cJSON_AddNumberToObject(dist, "drive", 0.5);
    cJSON_AddNumberToObject(dist, "level", 0.8);
    cJSON_AddItemToObject(fx, "distortion", dist);

    cJSON* chorus = cJSON_CreateObject();
    cJSON_AddBoolToObject(chorus, "enabled", 0);
    cJSON_AddNumberToObject(chorus, "rate",   1.0);
    cJSON_AddNumberToObject(chorus, "depth",  0.5);
    cJSON_AddNumberToObject(chorus, "mix",    0.3);
    cJSON_AddItemToObject(fx, "chorus", chorus);

    cJSON* phaser = cJSON_CreateObject();
    cJSON_AddBoolToObject(phaser, "enabled",   0);
    cJSON_AddNumberToObject(phaser, "rate",     0.5);
    cJSON_AddNumberToObject(phaser, "depth",    0.5);
    cJSON_AddNumberToObject(phaser, "feedback", 0.5);
    cJSON_AddNumberToObject(phaser, "mix",      0.3);
    cJSON_AddItemToObject(fx, "phaser", phaser);

    cJSON* comp = cJSON_CreateObject();
    cJSON_AddBoolToObject(comp, "enabled",    0);
    cJSON_AddNumberToObject(comp, "threshold", -12.0);
    cJSON_AddNumberToObject(comp, "ratio",      4.0);
    cJSON_AddNumberToObject(comp, "attack",     0.01);
    cJSON_AddNumberToObject(comp, "release",    0.1);
    cJSON_AddItemToObject(fx, "compressor", comp);

    cJSON* delay = cJSON_CreateObject();
    cJSON_AddBoolToObject(delay, "enabled",   0);
    cJSON_AddNumberToObject(delay, "time",     0.375);
    cJSON_AddNumberToObject(delay, "feedback", 0.4);
    cJSON_AddNumberToObject(delay, "mix",      0.3);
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
    cJSON_AddBoolToObject(glide, "enabled", p.Glide_GlideTime > 0.0f ? 1 : 0);
    cJSON_AddNumberToObject(glide, "time", (double)p.Glide_GlideTime / 1000.0);
    cJSON_AddBoolToObject(glide, "legato", p.Glide_Legato ? 1 : 0);
    cJSON_AddItemToObject(root, "glide", glide);

    cJSON_AddItemToObject(root, "effects", make_effects_stub());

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
    level  = clampf((float)get_num(obj, "level", level), 0.0f, 1.0f);
    int octave = (int)get_num(obj, "octave", (double)((int)coarse / 12));
    int semi   = (int)get_num(obj, "semi",   (double)((int)coarse % 12));
    coarse = clampi8(octave * 12 + semi, -24, 24);
    fine   = clampi8((int)get_num(obj, "fine", fine), -100, 100);
}

static void parse_env(cJSON* obj, float& attack_ms, float& decay_ms,
                      float& sustain, float& release_ms) {
    if (!obj || !cJSON_IsObject(obj)) return;
    attack_ms  = clampf((float)(get_num(obj, "attack",  attack_ms  / 1000.0) * 1000.0), 1.0f, 2000.0f);
    decay_ms   = clampf((float)(get_num(obj, "decay",   decay_ms   / 1000.0) * 1000.0), 1.0f, 2000.0f);
    sustain    = clampf((float)get_num(obj, "sustain",  sustain),                        0.0f, 1.0f);
    release_ms = clampf((float)(get_num(obj, "release", release_ms / 1000.0) * 1000.0), 1.0f, 2000.0f);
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
        p.Filter_Emphasis  = clampf((float)get_num(filter, "envAmount", p.Filter_Emphasis),  0.0f,  1.0f);
        parse_env(cJSON_GetObjectItemCaseSensitive(filter, "env"),
                  p.Filter_Attack, p.Filter_Decay, p.Filter_Sustain, p.Filter_Release);
    }

    cJSON* amp = cJSON_GetObjectItemCaseSensitive(root, "amp");
    if (amp && cJSON_IsObject(amp)) {
        p.Amp_Gain = clampf((float)get_num(amp, "level", p.Amp_Gain), 0.0f, 1.0f);
        parse_env(cJSON_GetObjectItemCaseSensitive(amp, "env"),
                  p.Amp_Attack, p.Amp_Decay, p.Amp_Sustain, p.Amp_Release);
    }

    cJSON* glide = cJSON_GetObjectItemCaseSensitive(root, "glide");
    if (glide && cJSON_IsObject(glide)) {
        int enabled  = get_bool_val(glide, "enabled", p.Glide_GlideTime > 0.0f ? 1 : 0);
        float time_s = (float)get_num(glide, "time", (double)p.Glide_GlideTime / 1000.0);
        p.Glide_GlideTime = enabled ? clampf(time_s * 1000.0f, 0.0f, 2000.0f) : 0.0f;
        p.Glide_Legato = (uint8_t)get_bool_val(glide, "legato", p.Glide_Legato);
    }

    // effects: not yet implemented — ignored on input

    cJSON_Delete(root);
    return true;
}
