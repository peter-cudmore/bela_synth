#pragma once
#include <stdint.h>

struct AppContext;

void server_init(AppContext* ctx);
void run_server(AppContext* ctx);
void stop_server();

