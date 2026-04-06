#pragma once
#include "app_context.h"

void server_init(AppContext* ctx);
void run_server(AppContext* ctx);
void stop_server();
void server_notify_patch_change(AppContext* ctx, const Patch& p, uint8_t slot);
