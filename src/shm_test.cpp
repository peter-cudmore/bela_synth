#include "shm_test.h"

#include "../include/shm_abi.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <unistd.h>

extern "C" sem_t* __real_sem_open(const char* name, int oflag, ...);
extern "C" int __real_sem_close(sem_t* sem);
extern "C" int __real_sem_wait(sem_t* sem);
extern "C" int __real_sem_post(sem_t* sem);
extern "C" int __real_sem_unlink(const char* name);

namespace {

struct ShmRuntime {
    int shm_fd = -1;
    sem_t* semaphore = SEM_FAILED;
    BassSynthBootstrapTextPayload* mapped_payload = nullptr;
    std::atomic<bool> stop_requested{false};
};

ShmRuntime s_runtime;

void cleanup_runtime() {
    if (s_runtime.mapped_payload != nullptr) {
        munmap(s_runtime.mapped_payload, sizeof(BassSynthBootstrapTextPayload));
        s_runtime.mapped_payload = nullptr;
    }
    if (s_runtime.shm_fd >= 0) {
        close(s_runtime.shm_fd);
        s_runtime.shm_fd = -1;
    }
    if (s_runtime.semaphore != SEM_FAILED) {
        __real_sem_close(s_runtime.semaphore);
        s_runtime.semaphore = SEM_FAILED;
    }
    shm_unlink(BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME);
    __real_sem_unlink(BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME);
}

bool validate_payload(const BassSynthBootstrapTextPayload& payload) {
    if (payload.header.magic != BASS_SYNTH_SHM_ABI_MAGIC) {
        std::fprintf(stderr, "Ignoring payload with invalid magic 0x%08x\n", payload.header.magic);
        return false;
    }
    if (payload.header.abi_version != BASS_SYNTH_SHM_ABI_VERSION) {
        std::fprintf(stderr,
                     "Ignoring payload with unsupported version %u\n",
                     static_cast<unsigned>(payload.header.abi_version));
        return false;
    }
    if (payload.header.message_length > BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY) {
        std::fprintf(stderr,
                     "Ignoring payload with invalid message length %u\n",
                     static_cast<unsigned>(payload.header.message_length));
        return false;
    }
    return true;
}

bool wait_for_notification() {
    while (!s_runtime.stop_requested.load()) {
        if (__real_sem_wait(s_runtime.semaphore) == 0) {
            return true;
        }
        if (errno == EINTR) {
            continue;
        }
        std::perror("sem_wait");
        return false;
    }
    return false;
}

}  // namespace

void shm_init(AppContext*) {
    s_runtime.stop_requested.store(false);

    shm_unlink(BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME);
    __real_sem_unlink(BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME);

    s_runtime.shm_fd = shm_open(BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (s_runtime.shm_fd < 0) {
        std::perror("shm_open");
        return;
    }

    if (ftruncate(s_runtime.shm_fd, sizeof(BassSynthBootstrapTextPayload)) != 0) {
        std::perror("ftruncate");
        cleanup_runtime();
        return;
    }

    void* mapping = mmap(nullptr,
                         sizeof(BassSynthBootstrapTextPayload),
                         PROT_READ | PROT_WRITE,
                         MAP_SHARED,
                         s_runtime.shm_fd,
                         0);
    if (mapping == MAP_FAILED) {
        std::perror("mmap");
        cleanup_runtime();
        return;
    }
    s_runtime.mapped_payload = static_cast<BassSynthBootstrapTextPayload*>(mapping);
    std::memset(s_runtime.mapped_payload, 0, sizeof(BassSynthBootstrapTextPayload));

    s_runtime.semaphore = __real_sem_open(BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME, O_CREAT | O_EXCL, 0600, 0);
    if (s_runtime.semaphore == SEM_FAILED) {
        std::perror("sem_open");
        cleanup_runtime();
        return;
    }

    std::fprintf(stdout,
                 "Shared-memory bootstrap ready: shm=%s semaphore=%s payload_bytes=%zu\n",
                 BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME,
                 BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME,
                 sizeof(BassSynthBootstrapTextPayload));
}

void stop_server() {
    s_runtime.stop_requested.store(true);
    if (s_runtime.semaphore != SEM_FAILED) {
        __real_sem_post(s_runtime.semaphore);
    }
}

void run_shm(AppContext*) {
    if (s_runtime.mapped_payload == nullptr || s_runtime.semaphore == SEM_FAILED) {
        std::fprintf(stderr, "Shared-memory bootstrap not initialized\n");
        cleanup_runtime();
        return;
    }

    while (!s_runtime.stop_requested.load()) {
        if (!wait_for_notification()) {
            break;
        }
        if (s_runtime.stop_requested.load()) {
            break;
        }

        std::atomic_thread_fence(std::memory_order_acquire);
        BassSynthBootstrapTextPayload payload{};
        std::memcpy(&payload, s_runtime.mapped_payload, sizeof(payload));
        if (!validate_payload(payload)) {
            continue;
        }

        const int message_width = static_cast<int>(payload.header.message_length);
        std::fprintf(stdout,
                     "SHM payload counter=%llu wall_ns=%lld monotonic_ns=%lld message=%.*s\n",
                     static_cast<unsigned long long>(payload.header.sequence),
                     static_cast<long long>(payload.timestamps.wall_clock_unix_ns),
                     static_cast<long long>(payload.timestamps.monotonic_ns),
                     message_width,
                     payload.message);
        std::fflush(stdout);
    }

    cleanup_runtime();
}
