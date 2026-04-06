#pragma once

struct AppContext;  // forward declaration

int synth_engine_init(AppContext* ctx);
int synth_engine_start();
void synth_engine_stop();
