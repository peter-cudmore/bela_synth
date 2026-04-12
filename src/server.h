#pragma once
#include <stdint.h>

struct AppContext;

void server_init(AppContext* ctx);
void run_server(AppContext* ctx);
void stop_server();

// Called from PatchCoordinator to push SSE events to connected webapp clients.
void server_broadcast_params_change(AppContext* ctx);
void server_broadcast_patch_change(AppContext* ctx, uint8_t slot);
