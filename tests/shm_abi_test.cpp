#include "shm_abi.h"

#include <cassert>
#include <cstddef>
#include <cstdint>

int main() {
    static_assert(sizeof(BassSynthShmHeader) == 16, "header size");
    static_assert(alignof(BassSynthShmHeader) == 8, "header alignment");
    static_assert(offsetof(BassSynthShmHeader, magic) == 0, "header magic offset");
    static_assert(offsetof(BassSynthShmHeader, abi_version) == 4, "header abi_version offset");
    static_assert(offsetof(BassSynthShmHeader, message_length) == 6, "header message_length offset");
    static_assert(offsetof(BassSynthShmHeader, sequence) == 8, "header sequence offset");

    static_assert(sizeof(BassSynthShmTimestamps) == 16, "timestamps size");
    static_assert(offsetof(BassSynthShmTimestamps, wall_clock_unix_ns) == 0, "timestamps wall offset");
    static_assert(offsetof(BassSynthShmTimestamps, monotonic_ns) == 8, "timestamps monotonic offset");

    static_assert(sizeof(BassSynthBootstrapTextPayload) == BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE, "payload size");
    static_assert(alignof(BassSynthBootstrapTextPayload) == 8, "payload alignment");
    static_assert(offsetof(BassSynthBootstrapTextPayload, header) == 0, "payload header offset");
    static_assert(offsetof(BassSynthBootstrapTextPayload, timestamps) == 16, "payload timestamps offset");
    static_assert(offsetof(BassSynthBootstrapTextPayload, message) == 32, "payload message offset");

    assert(BASS_SYNTH_SHM_ABI_VERSION == 1u);
    assert(BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY == 96u);
    assert(BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE == sizeof(BassSynthBootstrapTextPayload));
    return 0;
}
