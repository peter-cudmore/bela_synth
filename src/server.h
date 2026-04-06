//
// Created by Pete on 9/09/2023.
//

#ifndef BASS_SYNTH_SERVER_H
#define BASS_SYNTH_SERVER_H
#include <messages.hpp>
void server_init();
void run_server();
void stop_server();
void server_notify_patch_change(const Patch& p, uint8_t slot);
#endif//BASS_SYNTH_SERVER_H
