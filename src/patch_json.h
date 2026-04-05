#pragma once
#include <messages.hpp>

// Serialise a Patch to a heap-allocated JSON string.
// Caller must free the returned pointer with patch_json_free().
char* patch_to_json(const Patch& p);

// Parse JSON into p. Only top-level sections present in the JSON are updated.
// Applies bounds-clamping on all fields.
// Returns true on success.
bool json_to_patch(const char* json, Patch& p);

// Free a string returned by patch_to_json.
void patch_json_free(char* json);
