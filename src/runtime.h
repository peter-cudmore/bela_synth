#pragma once

struct AppContext;

void runtime_init(AppContext* ctx);
void run_runtime(AppContext* ctx);
void stop_runtime();
