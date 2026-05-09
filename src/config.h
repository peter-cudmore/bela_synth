#pragma once

#define CONFIG_PATH                "/root/.bass_synth/config.json"
#define CONFIG_DEFAULT_MIDI_PORT   "hw:1,0,0"
#define CONFIG_DEFAULT_PATCHES_DIR "/root/.bass_synth/patches"

#include <stdint.h>

struct Config {
    char midi_port[64];
    char patches_dir[256];
};

void config_defaults(Config& c);

// Load config from JSON file. Returns false if the file is missing or invalid;
// in that case c is filled with defaults.
bool config_load(Config& c, const char* path);

// Write config to JSON file. Returns false on I/O error.
bool config_save(const Config& c, const char* path);

// Runtime config persistence also stores the current slot alongside the public
// config fields. The HTTP API continues to expose only midi_port/patches_dir.
bool config_load_runtime(Config& c, uint8_t& current_slot, const char* path);
bool config_save_runtime(const Config& c, uint8_t current_slot, const char* path);
