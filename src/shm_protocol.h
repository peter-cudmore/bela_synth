#pragma once

#include <stdint.h>
#include <type_traits>

#define SHM_TEST_PROTOCOL_MAGIC UINT32_C(0x42534d48)
#define SHM_TEST_PROTOCOL_VERSION 1
#define SHM_TEST_MESSAGE_CAPACITY 96
#define SHM_TEST_OBJECT_NAME "/bass_synth_test_shm"
#define SHM_TEST_SEMAPHORE_NAME "/bass_synth_test_sem"

struct alignas(8) ShmTestPayload {
    uint32_t magic;
    uint16_t version;
    uint16_t message_length;
    uint64_t counter;
    int64_t wall_clock_unix_ns;
    int64_t monotonic_ns;
    char message[SHM_TEST_MESSAGE_CAPACITY];
};

static_assert(std::is_standard_layout<ShmTestPayload>::value, "ShmTestPayload must stay POD-like");
static_assert(alignof(ShmTestPayload) == 8, "ShmTestPayload alignment changed");
static_assert(sizeof(ShmTestPayload) == 128, "ShmTestPayload size changed");
