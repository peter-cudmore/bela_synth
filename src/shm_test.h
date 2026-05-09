#pragma once

struct AppContext;

void shm_init(AppContext* ctx);
void run_shm(AppContext* ctx);
void stop_server();
