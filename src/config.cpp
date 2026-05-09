#include "config.h"

#include <cJSON.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

bool load_config_json(cJSON*& root, const char* path) {
    root = nullptr;
    FILE* f = fopen(path, "r");
    if (!f) return false;

    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);

    char* buf = static_cast<char*>(malloc(len + 1));
    if (!buf) {
        fclose(f);
        return false;
    }

    const size_t read_count = fread(buf, 1, static_cast<size_t>(len), f);
    buf[read_count] = '\0';
    fclose(f);

    root = cJSON_Parse(buf);
    free(buf);
    return root != nullptr;
}

void load_config_fields(Config& c, const cJSON* root) {
    cJSON* v = cJSON_GetObjectItemCaseSensitive(const_cast<cJSON*>(root), "midi_port");
    if (cJSON_IsString(v) && v->valuestring) {
        strncpy(c.midi_port, v->valuestring, sizeof(c.midi_port) - 1);
        c.midi_port[sizeof(c.midi_port) - 1] = '\0';
    }

    v = cJSON_GetObjectItemCaseSensitive(const_cast<cJSON*>(root), "patches_dir");
    if (cJSON_IsString(v) && v->valuestring) {
        strncpy(c.patches_dir, v->valuestring, sizeof(c.patches_dir) - 1);
        c.patches_dir[sizeof(c.patches_dir) - 1] = '\0';
    }
}

bool save_config_json(const Config& c, uint8_t current_slot, bool include_current_slot, const char* path) {
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "midi_port", c.midi_port);
    cJSON_AddStringToObject(root, "patches_dir", c.patches_dir);
    if (include_current_slot) {
        cJSON_AddNumberToObject(root, "current_slot", static_cast<double>(current_slot));
    }

    char* json = cJSON_Print(root);
    cJSON_Delete(root);
    if (!json) return false;

    FILE* f = fopen(path, "w");
    if (!f) {
        cJSON_free(json);
        return false;
    }

    fputs(json, f);
    fclose(f);
    cJSON_free(json);
    return true;
}

}  // namespace

void config_defaults(Config& c) {
    strncpy(c.midi_port, CONFIG_DEFAULT_MIDI_PORT, sizeof(c.midi_port) - 1);
    strncpy(c.patches_dir, CONFIG_DEFAULT_PATCHES_DIR, sizeof(c.patches_dir) - 1);
    c.midi_port[sizeof(c.midi_port) - 1] = '\0';
    c.patches_dir[sizeof(c.patches_dir) - 1] = '\0';
}

bool config_load(Config& c, const char* path) {
    uint8_t ignored_slot = 0;
    return config_load_runtime(c, ignored_slot, path);
}

bool config_save(const Config& c, const char* path) {
    return save_config_json(c, 0, false, path);
}

bool config_load_runtime(Config& c, uint8_t& current_slot, const char* path) {
    config_defaults(c);
    current_slot = 0;

    cJSON* root = nullptr;
    if (!load_config_json(root, path)) {
        return false;
    }

    load_config_fields(c, root);

    cJSON* slot = cJSON_GetObjectItemCaseSensitive(root, "current_slot");
    if (cJSON_IsNumber(slot) && slot->valuedouble >= 0.0 && slot->valuedouble <= 255.0) {
        current_slot = static_cast<uint8_t>(slot->valuedouble);
    }

    cJSON_Delete(root);
    return true;
}

bool config_save_runtime(const Config& c, uint8_t current_slot, const char* path) {
    return save_config_json(c, current_slot, true, path);
}
