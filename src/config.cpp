#include "config.h"
#include <cJSON.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

void config_defaults(Config& c) {
    strncpy(c.midi_port,   CONFIG_DEFAULT_MIDI_PORT,   sizeof(c.midi_port)   - 1);
    strncpy(c.patches_dir, CONFIG_DEFAULT_PATCHES_DIR, sizeof(c.patches_dir) - 1);
    c.midi_port[sizeof(c.midi_port) - 1]     = '\0';
    c.patches_dir[sizeof(c.patches_dir) - 1] = '\0';
}

bool config_load(Config& c, const char* path) {
    config_defaults(c);

    FILE* f = fopen(path, "r");
    if (!f) return false;

    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);

    char* buf = (char*)malloc(len + 1);
    if (!buf) { fclose(f); return false; }
    fread(buf, 1, len, f);
    buf[len] = '\0';
    fclose(f);

    cJSON* root = cJSON_Parse(buf);
    free(buf);
    if (!root) return false;

    cJSON* v;
    v = cJSON_GetObjectItemCaseSensitive(root, "midi_port");
    if (cJSON_IsString(v) && v->valuestring)
        strncpy(c.midi_port, v->valuestring, sizeof(c.midi_port) - 1);

    v = cJSON_GetObjectItemCaseSensitive(root, "patches_dir");
    if (cJSON_IsString(v) && v->valuestring)
        strncpy(c.patches_dir, v->valuestring, sizeof(c.patches_dir) - 1);

    cJSON_Delete(root);
    return true;
}

bool config_save(const Config& c, const char* path) {
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "midi_port",   c.midi_port);
    cJSON_AddStringToObject(root, "patches_dir", c.patches_dir);

    char* json = cJSON_Print(root);
    cJSON_Delete(root);
    if (!json) return false;

    FILE* f = fopen(path, "w");
    if (!f) { cJSON_free(json); return false; }
    fputs(json, f);
    fclose(f);
    cJSON_free(json);
    return true;
}
