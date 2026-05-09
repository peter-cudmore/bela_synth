#pragma once

#include <stddef.h>
#include <stdint.h>

#define BASS_SYNTH_SHM_ABI_MAGIC UINT32_C(0x42534d48)
#define BASS_SYNTH_SHM_ABI_VERSION 1u

#define BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY 96u
#define BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME "/bass_synth_bootstrap_shm"
#define BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME "/bass_synth_bootstrap_sem"
#define BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE 128u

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
#endif
