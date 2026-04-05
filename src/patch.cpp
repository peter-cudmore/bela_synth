#include "patch.h"
#include "kernel/synth.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void patch_path(uint8_t slot, char* buf) {
    snprintf(buf, 64, "%s/patch_%03d.bin", PATCH_DIR, (int)slot);
}

void ensure_patch_dir() {
    mkdir("/root/.bass_synth", 0755);
    mkdir(PATCH_DIR, 0755);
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
    handle_event(msg);                                                \
}
    PARAMETERS
#undef ENTRY
    // glide_time_ms and unison_detune are applied once their message
    // types are added to PARAMETERS.
}

bool save_patch(const Patch& patch, uint8_t slot) {
    char path[64];
    patch_path(slot, path);

    FILE* f = fopen(path, "wb");
    if (!f) return false;

    PatchFileHeader header = { PATCH_MAGIC, PATCH_VERSION, (uint32_t)sizeof(Patch) };
    bool ok = (fwrite(&header, sizeof(header), 1, f) == 1)
           && (fwrite(&patch,  sizeof(Patch),  1, f) == 1);

    fclose(f);
    return ok;
}

bool load_patch(uint8_t slot, Patch& out) {
    char path[64];
    patch_path(slot, path);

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
