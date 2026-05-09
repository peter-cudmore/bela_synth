#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * Production shared-memory and IPC contract.
 *
 * Ownership model:
 * - Shared memory is the source of truth for the full patch bank and config.
 * - Rust rewrites complete ABI patch/config structs in shared memory.
 * - C++ owns current-slot authority and only mutates patch contents in shared memory
 *   when reflecting RT/MIDI-originated changes for the current slot.
 *
 * Notification model:
 * - Rust writes shared memory first, then increments the relevant sequence fields in
 *   BassSynthSharedState, then posts BASS_SYNTH_STATE_SEMAPHORE_NAME, then (when C++
 *   action is required) sends a BassSynthCommandMessage on BASS_SYNTH_COMMAND_QUEUE_NAME.
 * - C++ publishes UI-visible slot/parameter changes on BASS_SYNTH_EVENT_QUEUE_NAME.
 *   Critical current-slot changes use BASS_SYNTH_EVENT_PRIORITY_CRITICAL; parameter-only
 *   updates may use BASS_SYNTH_EVENT_PRIORITY_NORMAL and may drop under overflow.
 * - MIDI/program-change slot changes win immediately; Rust reconciles by consuming the
 *   subsequent CURRENT_SLOT_CHANGED event and shared current_slot state.
 *
 * Restart/reconnect model:
 * - C++ creates/unlinks the production shared-memory object, semaphore, and queues during
 *   startup/shutdown and bumps owner_epoch on each fresh initialization.
 * - Rust treats owner_epoch or abi_version changes as a stale-peer signal, remaps objects,
 *   and rebuilds its listeners/senders.
 */
#define BASS_SYNTH_SHM_ABI_MAGIC UINT32_C(0x42534d48)
#define BASS_SYNTH_SHM_ABI_VERSION 2u

#define BASS_SYNTH_MAX_PATCHES 128u
#define BASS_SYNTH_PATCH_NAME_LENGTH 32u
#define BASS_SYNTH_MOD_SLOT_COUNT 8u
#define BASS_SYNTH_CONFIG_MIDI_PORT_LENGTH 64u
#define BASS_SYNTH_CONFIG_PATCHES_DIR_LENGTH 256u
#define BASS_SYNTH_INVALID_SLOT UINT32_C(0xffffffff)

#define BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY 96u
#define BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME "/bass_synth_bootstrap_shm"
#define BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME "/bass_synth_bootstrap_sem"
#define BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE 128u

#define BASS_SYNTH_STATE_SHM_OBJECT_NAME "/bass_synth_state"
#define BASS_SYNTH_STATE_SEMAPHORE_NAME "/bass_synth_state_sem"
#define BASS_SYNTH_COMMAND_QUEUE_NAME "/bass_synth_command"
#define BASS_SYNTH_EVENT_QUEUE_NAME "/bass_synth_event"

#define BASS_SYNTH_COMMAND_APPLY_SHARED_STATE 1u
#define BASS_SYNTH_COMMAND_LOAD_SLOT 2u
#define BASS_SYNTH_COMMAND_DELETE_SLOT 3u
#define BASS_SYNTH_COMMAND_SHUTDOWN 4u

#define BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED UINT16_C(0x0001)
#define BASS_SYNTH_COMMAND_FLAG_CONFIG_UPDATED UINT16_C(0x0002)
#define BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE UINT16_C(0x0004)

#define BASS_SYNTH_EVENT_CURRENT_SLOT_CHANGED 1u
#define BASS_SYNTH_EVENT_CURRENT_PATCH_CHANGED 2u

#define BASS_SYNTH_EVENT_PRIORITY_NORMAL 0u
#define BASS_SYNTH_EVENT_PRIORITY_CRITICAL 1u

#define BASS_SYNTH_COMMAND_STATUS_OK 0
#define BASS_SYNTH_COMMAND_STATUS_INVALID_SLOT 1
#define BASS_SYNTH_COMMAND_STATUS_APPLY_FAILED 2
#define BASS_SYNTH_COMMAND_STATUS_PERSIST_FAILED 3

#ifdef __cplusplus
extern "C" {
#endif

struct BassSynthShmHeader {
    uint32_t magic;
    uint16_t abi_version;
    uint16_t message_length;
    uint64_t sequence;
};

struct BassSynthShmTimestamps {
    int64_t wall_clock_unix_ns;
    int64_t monotonic_ns;
};

struct BassSynthBootstrapTextPayload {
    struct BassSynthShmHeader header;
    struct BassSynthShmTimestamps timestamps;
    char message[BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY];
};

struct BassSynthModSlot {
    uint8_t source;
    uint8_t target;
    uint8_t reserved0[2];
    float amount;
};

struct BassSynthLfoConfig {
    uint8_t waveform;
    uint8_t reserved0[3];
    float rate_hz;
    uint8_t sync;
    uint8_t retrigger;
    uint8_t reserved1[2];
};

struct BassSynthDistortionConfig {
    uint8_t enabled;
    uint8_t reserved0[3];
    float drive;
    float level;
};

struct BassSynthChorusConfig {
    uint8_t enabled;
    uint8_t reserved0[3];
    float rate;
    float depth;
    float mix;
};

struct BassSynthPhaserConfig {
    uint8_t enabled;
    uint8_t reserved0[3];
    float rate;
    float depth;
    float feedback;
    float mix;
};

struct BassSynthCompressorConfig {
    uint8_t enabled;
    uint8_t reserved0[3];
    float threshold;
    float ratio;
    float attack;
    float release;
    float pre_gain_db;
};

struct BassSynthDelayConfig {
    uint8_t enabled;
    uint8_t reserved0[3];
    float time;
    float feedback;
    float mix;
};

struct BassSynthEffectsConfig {
    struct BassSynthDistortionConfig distortion;
    struct BassSynthChorusConfig chorus;
    struct BassSynthPhaserConfig phaser;
    struct BassSynthCompressorConfig compressor;
    struct BassSynthDelayConfig delay;
};

struct BassSynthPatch {
    uint8_t osc1_waveform;
    uint8_t osc2_waveform;
    uint8_t osc3_waveform;
    uint8_t filter_mode;
    int8_t osc1_coarse;
    int8_t osc1_fine;
    uint8_t reserved0[2];
    float osc1_gain;
    int8_t osc2_coarse;
    int8_t osc2_fine;
    uint8_t reserved1[2];
    float osc2_gain;
    int8_t osc3_coarse;
    int8_t osc3_fine;
    uint8_t reserved2[2];
    float osc3_gain;
    float filter_resonance;
    float amp_gain;
    float filter_cutoff;
    float filter_attack;
    float filter_decay;
    float filter_sustain;
    float filter_release;
    float filter_emphasis;
    float amp_attack;
    float amp_decay;
    float amp_sustain;
    float amp_release;
    float glide_time;
    uint8_t glide_mode;
    uint8_t mono_envelope_legato;
    uint8_t reserved3[2];
    float unison_detune;
    float unison_spread;
    char name[BASS_SYNTH_PATCH_NAME_LENGTH];
    struct BassSynthModSlot mod_slots[BASS_SYNTH_MOD_SLOT_COUNT];
    struct BassSynthLfoConfig lfo;
    struct BassSynthEffectsConfig effects;
};

struct BassSynthPatchBank {
    struct BassSynthPatch patches[BASS_SYNTH_MAX_PATCHES];
    uint8_t count;
    uint8_t current_slot;
    uint8_t reserved0[2];
};

struct BassSynthConfig {
    char midi_port[BASS_SYNTH_CONFIG_MIDI_PORT_LENGTH];
    char patches_dir[BASS_SYNTH_CONFIG_PATCHES_DIR_LENGTH];
};

struct BassSynthSharedRegionHeader {
/* Header for the production shared-memory region. owner_epoch changes whenever C++
 * recreates the region so Rust can detect stale mappings after restart. */
    uint32_t magic;
    uint16_t abi_version;
    uint16_t reserved0;
    uint32_t region_size;
    uint32_t flags;
    uint64_t owner_epoch;
};

struct BassSynthSharedState {
/* Shared non-RT state visible to Rust. Rust updates patch_bank_sequence/config_sequence
 * after fully writing those regions. C++ updates current_slot/current_patch_sequence when
 * MIDI or RT activity changes the live current patch or slot. applied_patch_sequence tracks
 * the latest patch/config sequence C++ has applied to the synth runtime. */
    uint32_t last_command_id;
    uint16_t last_command_type;
    int16_t last_command_status;
    uint8_t current_slot;
    uint8_t last_loaded_slot;
    uint8_t reserved0[6];
    uint64_t patch_bank_sequence;
    uint64_t current_patch_sequence;
    uint64_t config_sequence;
    uint64_t applied_patch_sequence;
};

struct BassSynthSharedRegion {
    struct BassSynthSharedRegionHeader header;
    struct BassSynthSharedState state;
    struct BassSynthConfig config;
    struct BassSynthPatchBank patch_bank;
};

struct BassSynthCommandMessage {
/* Rust -> C++ control path. APPLY_SHARED_STATE is passive for background slots and active
 * only when flags includes BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE for the current slot.
 * LOAD_SLOT and DELETE_SLOT keep current-slot authority on the C++ side. */
    uint32_t size;
    uint32_t request_id;
    uint16_t command_type;
    uint16_t flags;
    uint32_t slot;
    uint64_t patch_bank_sequence;
    uint64_t config_sequence;
};

struct BassSynthEventMessage {
/* C++ -> Rust UI event path. CURRENT_SLOT_CHANGED is critical and should be sent with
 * BASS_SYNTH_EVENT_PRIORITY_CRITICAL. CURRENT_PATCH_CHANGED is best-effort newest-wins. */
    uint32_t size;
    uint32_t event_id;
    uint16_t event_type;
    uint16_t flags;
    uint32_t slot;
    uint64_t patch_bank_sequence;
    uint64_t current_patch_sequence;
};

#ifdef __cplusplus
}

static_assert(sizeof(BassSynthShmHeader) == 16, "BassSynthShmHeader size changed");
static_assert(alignof(BassSynthShmHeader) == 8, "BassSynthShmHeader alignment changed");
static_assert(offsetof(BassSynthShmHeader, sequence) == 8, "BassSynthShmHeader sequence offset changed");

static_assert(sizeof(BassSynthShmTimestamps) == 16, "BassSynthShmTimestamps size changed");
static_assert(alignof(BassSynthShmTimestamps) == 8, "BassSynthShmTimestamps alignment changed");

static_assert(sizeof(BassSynthBootstrapTextPayload) == BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE,
              "BassSynthBootstrapTextPayload size changed");
static_assert(alignof(BassSynthBootstrapTextPayload) == 8, "BassSynthBootstrapTextPayload alignment changed");
static_assert(offsetof(BassSynthBootstrapTextPayload, header) == 0,
              "BassSynthBootstrapTextPayload header offset changed");
static_assert(offsetof(BassSynthBootstrapTextPayload, timestamps) == 16,
              "BassSynthBootstrapTextPayload timestamp offset changed");
static_assert(offsetof(BassSynthBootstrapTextPayload, message) == 32,
              "BassSynthBootstrapTextPayload message offset changed");

static_assert(sizeof(BassSynthModSlot) == 8, "BassSynthModSlot size changed");
static_assert(sizeof(BassSynthLfoConfig) == 12, "BassSynthLfoConfig size changed");
static_assert(sizeof(BassSynthDistortionConfig) == 12, "BassSynthDistortionConfig size changed");
static_assert(sizeof(BassSynthChorusConfig) == 16, "BassSynthChorusConfig size changed");
static_assert(sizeof(BassSynthPhaserConfig) == 20, "BassSynthPhaserConfig size changed");
static_assert(sizeof(BassSynthCompressorConfig) == 24, "BassSynthCompressorConfig size changed");
static_assert(sizeof(BassSynthDelayConfig) == 16, "BassSynthDelayConfig size changed");
static_assert(sizeof(BassSynthEffectsConfig) == 88, "BassSynthEffectsConfig size changed");
static_assert(sizeof(BassSynthPatch) == 288, "BassSynthPatch size changed");
static_assert(sizeof(BassSynthPatchBank) == 36868, "BassSynthPatchBank size changed");
static_assert(sizeof(BassSynthConfig) == 320, "BassSynthConfig size changed");
static_assert(sizeof(BassSynthSharedRegionHeader) == 24, "BassSynthSharedRegionHeader size changed");
static_assert(sizeof(BassSynthSharedState) == 48, "BassSynthSharedState size changed");
static_assert(sizeof(BassSynthSharedRegion) == 37264, "BassSynthSharedRegion size changed");
static_assert(sizeof(BassSynthCommandMessage) == 32, "BassSynthCommandMessage size changed");
static_assert(sizeof(BassSynthEventMessage) == 32, "BassSynthEventMessage size changed");
#endif
