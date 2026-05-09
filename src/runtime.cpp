#include "runtime.h"

#include "app_context.h"
#include "messages.h"
#include "patch.h"
#include "patch_bank.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <mqueue.h>
#include <time.h>
#include <unistd.h>
#include "posix_ipc.h"

namespace {

AppContext* s_ctx = nullptr;
std::atomic<bool> s_stop_requested{false};
mqd_t s_command_queue = static_cast<mqd_t>(-1);
mqd_t s_event_queue = static_cast<mqd_t>(-1);
uint32_t s_next_event_id = 1;
uint64_t s_seen_patch_bank_sequence = 0;
uint64_t s_seen_config_sequence = 0;

constexpr long kIdleSleepNs = 10L * 1000L * 1000L;

constexpr uint16_t message_id(Section section, ParameterType parameter) {
    return (static_cast<uint16_t>(parameter) << 8) | static_cast<uint16_t>(section);
}

void close_queues() {
    if (s_command_queue != static_cast<mqd_t>(-1)) {
        posix_ipc::mq_close(s_command_queue);
        s_command_queue = static_cast<mqd_t>(-1);
    }
    if (s_event_queue != static_cast<mqd_t>(-1)) {
        posix_ipc::mq_close(s_event_queue);
        s_event_queue = static_cast<mqd_t>(-1);
    }
    posix_ipc::mq_unlink(BASS_SYNTH_COMMAND_QUEUE_NAME);
    posix_ipc::mq_unlink(BASS_SYNTH_EVENT_QUEUE_NAME);
}

bool open_queues() {
    close_queues();

    mq_attr command_attr{};
    command_attr.mq_flags = O_NONBLOCK;
    command_attr.mq_maxmsg = 64;
    command_attr.mq_msgsize = sizeof(BassSynthCommandMessage);

    mq_attr event_attr{};
    event_attr.mq_flags = O_NONBLOCK;
    event_attr.mq_maxmsg = 128;
    event_attr.mq_msgsize = sizeof(BassSynthEventMessage);

    s_command_queue = posix_ipc::mq_open(BASS_SYNTH_COMMAND_QUEUE_NAME, O_CREAT | O_RDWR | O_NONBLOCK, 0600, &command_attr);
    if (s_command_queue == static_cast<mqd_t>(-1)) {
        std::perror("mq_open command");
        close_queues();
        return false;
    }

    s_event_queue = posix_ipc::mq_open(BASS_SYNTH_EVENT_QUEUE_NAME, O_CREAT | O_RDWR | O_NONBLOCK, 0600, &event_attr);
    if (s_event_queue == static_cast<mqd_t>(-1)) {
        std::perror("mq_open event");
        close_queues();
        return false;
    }

    return true;
}

void persist_runtime_state() {
    if (s_ctx == nullptr) return;
    if (!s_ctx->patch_bank_manager.save_runtime_state(s_ctx->config, s_ctx->current_patch_id, CONFIG_PATH)) {
        std::fprintf(stderr, "Failed to persist config/runtime state\n");
    }
}

bool apply_message_to_patch(Patch& patch, const SynthMessage& msg) {
    switch (message_id(msg.destination, msg.parameter)) {
        case message_id(Osc1, Waveform): patch.Osc1_Waveform = msg.value.value_WaveformEnum; return true;
        case message_id(Osc2, Waveform): patch.Osc2_Waveform = msg.value.value_WaveformEnum; return true;
        case message_id(Osc3, Waveform): patch.Osc3_Waveform = msg.value.value_WaveformEnum; return true;
        case message_id(Filter, Mode): patch.Filter_Mode = msg.value.value_FilterModeEnum; return true;

        case message_id(Osc1, Coarse): patch.Osc1_Coarse = msg.value.value_int8_t; return true;
        case message_id(Osc1, Fine): patch.Osc1_Fine = msg.value.value_int8_t; return true;
        case message_id(Osc1, Gain): patch.Osc1_Gain = msg.value.value_float; return true;
        case message_id(Osc2, Coarse): patch.Osc2_Coarse = msg.value.value_int8_t; return true;
        case message_id(Osc2, Fine): patch.Osc2_Fine = msg.value.value_int8_t; return true;
        case message_id(Osc2, Gain): patch.Osc2_Gain = msg.value.value_float; return true;
        case message_id(Osc3, Coarse): patch.Osc3_Coarse = msg.value.value_int8_t; return true;
        case message_id(Osc3, Fine): patch.Osc3_Fine = msg.value.value_int8_t; return true;
        case message_id(Osc3, Gain): patch.Osc3_Gain = msg.value.value_float; return true;

        case message_id(Filter, Resonance): patch.Filter_Resonance = msg.value.value_float; return true;
        case message_id(Filter, Cutoff): patch.Filter_Cutoff = msg.value.value_float; return true;
        case message_id(Filter, Emphasis): patch.Filter_Emphasis = msg.value.value_float; return true;
        case message_id(Filter, Attack): patch.Filter_Attack = msg.value.value_float; return true;
        case message_id(Filter, Decay): patch.Filter_Decay = msg.value.value_float; return true;
        case message_id(Filter, Sustain): patch.Filter_Sustain = msg.value.value_float; return true;
        case message_id(Filter, Release): patch.Filter_Release = msg.value.value_float; return true;

        case message_id(Amp, Gain): patch.Amp_Gain = msg.value.value_float; return true;
        case message_id(Amp, Attack): patch.Amp_Attack = msg.value.value_float; return true;
        case message_id(Amp, Decay): patch.Amp_Decay = msg.value.value_float; return true;
        case message_id(Amp, Sustain): patch.Amp_Sustain = msg.value.value_float; return true;
        case message_id(Amp, Release): patch.Amp_Release = msg.value.value_float; return true;

        case message_id(Glide, GlideTime): patch.Glide_GlideTime = msg.value.value_float; return true;
        case message_id(Glide, Mode): patch.Glide_Mode = static_cast<GlideModeEnum>(msg.value.value_uint8_t); return true;
        case message_id(Mono, EnvelopeLegato): patch.Mono_EnvelopeLegato = msg.value.value_uint8_t; return true;

        case message_id(Unison, UnisonDetune): patch.Unison_UnisonDetune = msg.value.value_float; return true;
        case message_id(Unison, UnisonSpread): patch.Unison_UnisonSpread = msg.value.value_float; return true;

        case message_id(Lfo, Waveform): patch.lfo_config.waveform = static_cast<LfoWaveform>(msg.value.value_uint8_t); return true;
        case message_id(Lfo, Rate): patch.lfo_config.rate_hz = msg.value.value_float; return true;
        case message_id(Lfo, Sync): patch.lfo_config.sync = (msg.value.value_uint8_t != 0); return true;
        case message_id(Lfo, Retrig): patch.lfo_config.retrigger = (msg.value.value_uint8_t != 0); return true;

        case message_id(Distortion, Enabled): patch.effects_config.distortion.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Distortion, Drive): patch.effects_config.distortion.drive = msg.value.value_float; return true;
        case message_id(Distortion, Level): patch.effects_config.distortion.level = msg.value.value_float; return true;

        case message_id(Chorus, Enabled): patch.effects_config.chorus.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Chorus, Rate): patch.effects_config.chorus.rate = msg.value.value_float; return true;
        case message_id(Chorus, Depth): patch.effects_config.chorus.depth = msg.value.value_float; return true;
        case message_id(Chorus, Mix): patch.effects_config.chorus.mix = msg.value.value_float; return true;

        case message_id(Phaser, Enabled): patch.effects_config.phaser.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Phaser, Rate): patch.effects_config.phaser.rate = msg.value.value_float; return true;
        case message_id(Phaser, Depth): patch.effects_config.phaser.depth = msg.value.value_float; return true;
        case message_id(Phaser, Feedback): patch.effects_config.phaser.feedback = msg.value.value_float; return true;
        case message_id(Phaser, Mix): patch.effects_config.phaser.mix = msg.value.value_float; return true;

        case message_id(Compressor, Enabled): patch.effects_config.compressor.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Compressor, Threshold): patch.effects_config.compressor.threshold = msg.value.value_float; return true;
        case message_id(Compressor, Ratio): patch.effects_config.compressor.ratio = msg.value.value_float; return true;
        case message_id(Compressor, Attack): patch.effects_config.compressor.attack = msg.value.value_float; return true;
        case message_id(Compressor, Release): patch.effects_config.compressor.release = msg.value.value_float; return true;
        case message_id(Compressor, PreGainDb): patch.effects_config.compressor.pre_gain_db = msg.value.value_float; return true;

        case message_id(Delay, Enabled): patch.effects_config.delay.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Delay, Time): patch.effects_config.delay.time = msg.value.value_float; return true;
        case message_id(Delay, Feedback): patch.effects_config.delay.feedback = msg.value.value_float; return true;
        case message_id(Delay, Mix): patch.effects_config.delay.mix = msg.value.value_float; return true;

        case message_id(ModMatrix, SlotSource):
            if (msg.mod_slot >= N_MOD_SLOTS) return false;
            patch.mod_slots[msg.mod_slot].source = static_cast<ModSource>(msg.value.value_uint8_t);
            return true;
        case message_id(ModMatrix, SlotTarget):
            if (msg.mod_slot >= N_MOD_SLOTS) return false;
            patch.mod_slots[msg.mod_slot].target = static_cast<ModTarget>(msg.value.value_uint8_t);
            return true;
        case message_id(ModMatrix, SlotAmount):
            if (msg.mod_slot >= N_MOD_SLOTS) return false;
            patch.mod_slots[msg.mod_slot].amount = msg.value.value_float;
            return true;
        default:
            return false;
    }
}

bool publish_event(uint16_t event_type,
                   uint32_t slot,
                   uint64_t patch_bank_sequence,
                   uint64_t current_patch_sequence,
                   unsigned priority) {
    if (s_event_queue == static_cast<mqd_t>(-1)) {
        return false;
    }

    mq_attr attr{};
    if (posix_ipc::mq_getattr(s_event_queue, &attr) != 0) {
        std::perror("mq_getattr event");
        return false;
    }

    if (priority == BASS_SYNTH_EVENT_PRIORITY_NORMAL && attr.mq_curmsgs >= attr.mq_maxmsg - 1) {
        return false;
    }

    BassSynthEventMessage event{};
    event.size = sizeof(event);
    event.event_id = s_next_event_id++;
    event.event_type = event_type;
    event.flags = static_cast<uint16_t>(priority == BASS_SYNTH_EVENT_PRIORITY_CRITICAL ? 1u : 0u);
    event.slot = slot;
    event.patch_bank_sequence = patch_bank_sequence;
    event.current_patch_sequence = current_patch_sequence;

    if (posix_ipc::mq_send(s_event_queue,
                           reinterpret_cast<const char*>(&event),
                           sizeof(event),
                           priority) == 0) {
        return true;
    }

    if (errno != EAGAIN) {
        std::perror("mq_send event");
    }
    return false;
}

void handle_current_slot_change(uint8_t slot) {
    s_ctx->current_patch_id = slot;
    s_ctx->patch_bank_manager.set_current_slot(slot, true);
    const uint64_t patch_sequence = s_ctx->patch_bank_manager.next_patch_bank_sequence(false);
    s_ctx->patch_bank_manager.state().applied_patch_sequence = patch_sequence;
    publish_event(BASS_SYNTH_EVENT_CURRENT_SLOT_CHANGED,
                  slot,
                  patch_sequence,
                  s_ctx->patch_bank_manager.state().current_patch_sequence,
                  BASS_SYNTH_EVENT_PRIORITY_CRITICAL);
    persist_runtime_state();
}

void handle_current_patch_change(const SynthMessage& msg) {
    Patch& patch = s_ctx->patch_bank_manager.bank->patches[s_ctx->current_patch_id];
    if (!apply_message_to_patch(patch, msg)) {
        return;
    }

    const uint64_t patch_sequence = s_ctx->patch_bank_manager.next_patch_bank_sequence(true);
    s_ctx->patch_bank_manager.state().applied_patch_sequence = patch_sequence;
    publish_event(BASS_SYNTH_EVENT_CURRENT_PATCH_CHANGED,
                  s_ctx->current_patch_id,
                  patch_sequence,
                  s_ctx->patch_bank_manager.state().current_patch_sequence,
                  BASS_SYNTH_EVENT_PRIORITY_NORMAL);
}

bool drain_rt_events() {
    bool drained_any = false;
    SynthMessage msg{};
    while (s_ctx->from_audio_thread.readNonRt(msg) > 0) {
        drained_any = true;
        if (msg.destination == PatchControl && msg.parameter == LoadPatch && msg.value.value_uint8_t < MAX_PATCHES) {
            handle_current_slot_change(msg.value.value_uint8_t);
            continue;
        }
        handle_current_patch_change(msg);
    }
    return drained_any;
}

void reconcile_shared_sequences() {
    BassSynthSharedState& state = s_ctx->patch_bank_manager.state();
    if (state.config_sequence != s_seen_config_sequence) {
        s_seen_config_sequence = state.config_sequence;
        s_ctx->patch_bank_manager.copy_config_from_shared(s_ctx->config);
        persist_runtime_state();
    }
    if (state.patch_bank_sequence != s_seen_patch_bank_sequence) {
        s_seen_patch_bank_sequence = state.patch_bank_sequence;
    }
}

void apply_shared_state_command(const BassSynthCommandMessage& command) {
    BassSynthSharedState& state = s_ctx->patch_bank_manager.state();
    state.last_command_id = command.request_id;
    state.last_command_type = command.command_type;
    state.last_command_status = BASS_SYNTH_COMMAND_STATUS_OK;

    switch (command.command_type) {
        case BASS_SYNTH_COMMAND_APPLY_SHARED_STATE:
            if ((command.flags & BASS_SYNTH_COMMAND_FLAG_CONFIG_UPDATED) != 0) {
                s_ctx->patch_bank_manager.copy_config_from_shared(s_ctx->config);
                persist_runtime_state();
            }
            if ((command.flags & BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED) != 0) {
                s_seen_patch_bank_sequence = state.patch_bank_sequence;
                if ((command.flags & BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE) != 0) {
                    send_patch_load(s_ctx, s_ctx->current_patch_id);
                    state.applied_patch_sequence = state.patch_bank_sequence;
                    publish_event(BASS_SYNTH_EVENT_CURRENT_PATCH_CHANGED,
                                  s_ctx->current_patch_id,
                                  state.patch_bank_sequence,
                                  state.current_patch_sequence,
                                  BASS_SYNTH_EVENT_PRIORITY_NORMAL);
                }
            }
            break;

        case BASS_SYNTH_COMMAND_LOAD_SLOT:
            if (command.slot >= MAX_PATCHES) {
                state.last_command_status = BASS_SYNTH_COMMAND_STATUS_INVALID_SLOT;
                break;
            }
            s_ctx->current_patch_id = static_cast<uint8_t>(command.slot);
            s_ctx->patch_bank_manager.set_current_slot(static_cast<uint8_t>(command.slot), true);
            send_patch_load(s_ctx, static_cast<uint8_t>(command.slot));
            state.applied_patch_sequence = state.patch_bank_sequence;
            publish_event(BASS_SYNTH_EVENT_CURRENT_SLOT_CHANGED,
                          command.slot,
                          state.patch_bank_sequence,
                          state.current_patch_sequence,
                          BASS_SYNTH_EVENT_PRIORITY_CRITICAL);
            persist_runtime_state();
            break;

        case BASS_SYNTH_COMMAND_DELETE_SLOT:
            if (command.slot >= MAX_PATCHES) {
                state.last_command_status = BASS_SYNTH_COMMAND_STATUS_INVALID_SLOT;
                break;
            }
            init_default_patch(s_ctx->patch_bank_manager.bank->patches[command.slot]);
            s_ctx->patch_bank_manager.bank->patches[command.slot].name[0] = '\0';
            s_ctx->patch_bank_manager.next_patch_bank_sequence(command.slot == s_ctx->current_patch_id);
            if (command.slot == s_ctx->current_patch_id) {
                send_patch_load(s_ctx, static_cast<uint8_t>(command.slot));
                state.applied_patch_sequence = state.patch_bank_sequence;
                publish_event(BASS_SYNTH_EVENT_CURRENT_PATCH_CHANGED,
                              command.slot,
                              state.patch_bank_sequence,
                              state.current_patch_sequence,
                              BASS_SYNTH_EVENT_PRIORITY_CRITICAL);
            }
            break;

        case BASS_SYNTH_COMMAND_SHUTDOWN:
            s_stop_requested.store(true);
            break;

        default:
            state.last_command_status = BASS_SYNTH_COMMAND_STATUS_APPLY_FAILED;
            break;
    }
}

bool drain_commands() {
    bool drained_any = false;
    while (true) {
        BassSynthCommandMessage command{};
        const ssize_t n = posix_ipc::mq_receive(s_command_queue,
                                                reinterpret_cast<char*>(&command),
                                                sizeof(command),
                                                nullptr);
        if (n < 0) {
            if (errno == EAGAIN) {
                return drained_any;
            }
            std::perror("mq_receive command");
            return drained_any;
        }
        if (static_cast<size_t>(n) != sizeof(command) || command.size != sizeof(command)) {
            continue;
        }
        drained_any = true;
        apply_shared_state_command(command);
    }
}

bool drain_state_notifications() {
    bool drained_any = false;
    while (posix_ipc::sem_trywait(s_ctx->patch_bank_manager.state_semaphore) == 0) {
        drained_any = true;
        reconcile_shared_sequences();
    }

    if (errno != EAGAIN && errno != 0) {
        std::perror("sem_trywait");
    }
    return drained_any;
}

void sleep_if_idle(bool did_work) {
    if (did_work || s_stop_requested.load()) {
        return;
    }
    timespec ts{};
    ts.tv_sec = 0;
    ts.tv_nsec = kIdleSleepNs;
    nanosleep(&ts, nullptr);
}

}  // namespace

void runtime_init(AppContext* ctx) {
    s_ctx = ctx;
    s_stop_requested.store(false);
    s_seen_patch_bank_sequence = ctx->patch_bank_manager.state().patch_bank_sequence;
    s_seen_config_sequence = ctx->patch_bank_manager.state().config_sequence;
    open_queues();
}

void stop_runtime() {
    s_stop_requested.store(true);
    if (s_ctx != nullptr) {
        s_ctx->patch_bank_manager.notify_state_change();
    }
}

void run_runtime(AppContext* ctx) {
    s_ctx = ctx;
    if (s_command_queue == static_cast<mqd_t>(-1) || s_event_queue == static_cast<mqd_t>(-1)) {
        if (!open_queues()) {
            return;
        }
    }

    while (!s_stop_requested.load()) {
        bool did_work = false;
        did_work = drain_commands() || did_work;
        did_work = drain_state_notifications() || did_work;
        did_work = drain_rt_events() || did_work;
        sleep_if_idle(did_work);
    }

    close_queues();
}
