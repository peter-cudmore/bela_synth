#pragma once
#include <messages.hpp>
#include <stdint.h>

#define MAX_PATCHES   128
#define PATCH_MAGIC   0x42535900u
#define PATCH_VERSION 2u

struct PatchFileHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t size;      // sizeof(Patch) — used to detect struct layout mismatch
};

// Fill out with compiled-in defaults (from PARAMETERS macro).
void init_default_patch(Patch& out);

// Apply all parameters in patch to the live synth kernel via handle_event.
void apply_patch(const Patch& patch);

// Load patch from slot file. Returns false if file is missing or header is invalid.
// out is not modified on failure.
bool load_patch(uint8_t slot, Patch& out, const char* patches_dir);

// Write patch to slot file. Returns false on I/O error.
bool save_patch(const Patch& patch, uint8_t slot, const char* patches_dir);

// Create patches_dir (and its immediate parent) if they don't already exist.
void ensure_patch_dir(const char* patches_dir);
