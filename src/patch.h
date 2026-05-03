#pragma once
#include <messages.hpp>
#include <stdint.h>

#define MAX_PATCHES        128
#define PATCH_MAGIC        0x42535900u
#define PATCH_VERSION      5u
#define PATCH_VERSION_V4   4u
#define PATCH_VERSION_V3   3u
struct AppContext;
struct PatchFileHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t size;      // sizeof(Patch) — used to detect struct layout mismatch
};

// Fill p with compiled-in defaults.
void init_default_patch(Patch& out);

// Send a single LoadPatch message to the RT thread. The RT thread will fade
// out, copy patch_bank->patches[idx] into patchConfig, then fade back in.
void send_patch_load(AppContext* context, uint8_t idx);

// Send SynthMessages to the RT thread for every field that differs between
// old_p and new_p. Used by the live-edit path (PATCH /api/parameters).
void send_patch_delta(AppContext* context, const Patch& old_p, const Patch& new_p);

// Load patch from slot file. Returns false if file is missing or header is invalid.
// out is not modified on failure.
bool load_patch(uint8_t slot, Patch& out, const char* patches_dir);

// Write patch to slot file. Returns false on I/O error.
bool save_patch(const Patch& patch, uint8_t slot, const char* patches_dir);

// Create patches_dir (and its immediate parent) if they don't already exist.
void ensure_patch_dir(const char* patches_dir);
