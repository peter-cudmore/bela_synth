#include "patch.h"
#include "midi_io.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

// Implemented in src/kernel/synth.cpp — applies LFO config and mod slots via
// the RT-safe pending-update mechanism.
extern void queue_patch_ext(const LfoConfig& lfo, const ModSlot* slots);
extern void queue_effects_config(const EffectsConfig& cfg);

static void patch_path(uint8_t slot, char* buf, size_t bufsz, const char* patches_dir) {
    snprintf(buf, bufsz, "%s/patch_%03d.bin", patches_dir, (int)slot);
}

void ensure_patch_dir(const char* patches_dir) {
    // Create the immediate parent directory first.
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

void apply_patch(const Patch& p) {
#define ENTRY(CC, SECTION, PARAM, KLASS, VALUE, MIN, MAX, SCALE) {  \
    SynthMessage msg{};                                               \
    msg.destination = SECTION;                                        \
    msg.parameter   = PARAM;                                          \
    msg.channel     = 0;                                              \
    msg.value.value_##KLASS = p.SECTION##_##PARAM;                   \
    midiInterface.send(msg);                                          \
}
    PARAMETERS
#undef ENTRY
    queue_patch_ext(p.lfo_config, p.mod_slots);
    queue_effects_config(p.effects_config);
}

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
