#include "posix_ipc.h"

#include <cerrno>
#include <cstdio>
#include <dlfcn.h>
#include <type_traits>

namespace posix_ipc {
namespace {

struct Symbols {
    void* librt = nullptr;
    void* libc = nullptr;
    int (*shm_open_fn)(const char*, int, mode_t) = nullptr;
    int (*shm_unlink_fn)(const char*) = nullptr;
    sem_t* (*sem_open_fn)(const char*, int, mode_t, unsigned int) = nullptr;
    int (*sem_close_fn)(sem_t*) = nullptr;
    int (*sem_post_fn)(sem_t*) = nullptr;
    int (*sem_trywait_fn)(sem_t*) = nullptr;
    int (*sem_unlink_fn)(const char*) = nullptr;
    mqd_t (*mq_open_fn)(const char*, int, mode_t, mq_attr*) = nullptr;
    int (*mq_close_fn)(mqd_t) = nullptr;
    int (*mq_getattr_fn)(mqd_t, mq_attr*) = nullptr;
    int (*mq_unlink_fn)(const char*) = nullptr;
    ssize_t (*mq_receive_fn)(mqd_t, char*, size_t, unsigned int*) = nullptr;
    int (*mq_send_fn)(mqd_t, const char*, size_t, unsigned int) = nullptr;
    void* (*mmap_fn)(void*, size_t, int, int, int, off_t) = nullptr;
    int (*munmap_fn)(void*, size_t) = nullptr;
    int (*close_fn)(int) = nullptr;
};

void* open_library(const char* soname) {
    void* handle = dlopen(soname, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        std::fprintf(stderr, "dlopen(%s) failed: %s\n", soname, dlerror());
    }
    return handle;
}

template <typename Fn>
Fn resolve_symbol(void* primary, void* secondary, const char* name) {
    dlerror();
    if (primary != nullptr) {
        if (void* symbol = dlsym(primary, name)) {
            return reinterpret_cast<Fn>(symbol);
        }
    }
    if (secondary != nullptr) {
        if (void* symbol = dlsym(secondary, name)) {
            return reinterpret_cast<Fn>(symbol);
        }
    }
    std::fprintf(stderr, "dlsym(%s) failed: %s\n", name, dlerror());
    return nullptr;
}

const Symbols& symbols() {
    static const Symbols table = [] {
        Symbols s;
        s.librt = open_library("librt.so.1");
        s.libc = open_library("libc.so.6");
        s.shm_open_fn = resolve_symbol<int (*)(const char*, int, mode_t)>(s.librt, s.libc, "shm_open");
        s.shm_unlink_fn = resolve_symbol<int (*)(const char*)>(s.librt, s.libc, "shm_unlink");
        s.sem_open_fn = resolve_symbol<sem_t* (*)(const char*, int, mode_t, unsigned int)>(s.librt, s.libc, "sem_open");
        s.sem_close_fn = resolve_symbol<int (*)(sem_t*)>(s.librt, s.libc, "sem_close");
        s.sem_post_fn = resolve_symbol<int (*)(sem_t*)>(s.librt, s.libc, "sem_post");
        s.sem_trywait_fn = resolve_symbol<int (*)(sem_t*)>(s.librt, s.libc, "sem_trywait");
        s.sem_unlink_fn = resolve_symbol<int (*)(const char*)>(s.librt, s.libc, "sem_unlink");
        s.mq_open_fn = resolve_symbol<mqd_t (*)(const char*, int, mode_t, mq_attr*)>(s.librt, s.libc, "mq_open");
        s.mq_close_fn = resolve_symbol<int (*)(mqd_t)>(s.librt, s.libc, "mq_close");
        s.mq_getattr_fn = resolve_symbol<int (*)(mqd_t, mq_attr*)>(s.librt, s.libc, "mq_getattr");
        s.mq_unlink_fn = resolve_symbol<int (*)(const char*)>(s.librt, s.libc, "mq_unlink");
        s.mq_receive_fn = resolve_symbol<ssize_t (*)(mqd_t, char*, size_t, unsigned int*)>(s.librt, s.libc, "mq_receive");
        s.mq_send_fn = resolve_symbol<int (*)(mqd_t, const char*, size_t, unsigned int)>(s.librt, s.libc, "mq_send");
        s.mmap_fn = resolve_symbol<void* (*)(void*, size_t, int, int, int, off_t)>(s.libc, nullptr, "mmap");
        s.munmap_fn = resolve_symbol<int (*)(void*, size_t)>(s.libc, nullptr, "munmap");
        s.close_fn = resolve_symbol<int (*)(int)>(s.libc, nullptr, "close");
        return s;
    }();
    return table;
}

template <typename Result, bool IsPointer = std::is_pointer<Result>::value>
struct MissingResult;

template <typename Result>
struct MissingResult<Result, false> {
    static Result value() {
        errno = ENOSYS;
        return static_cast<Result>(-1);
    }
};

template <typename Result>
struct MissingResult<Result, true> {
    static Result value() {
        errno = ENOSYS;
        return reinterpret_cast<Result>(-1);
    }
};

template <>
struct MissingResult<void*, true> {
    static void* value() {
        errno = ENOSYS;
        return MAP_FAILED;
    }
};

template <>
struct MissingResult<sem_t*, true> {
    static sem_t* value() {
        errno = ENOSYS;
        return SEM_FAILED;
    }
};

template <typename Result>
Result missing_result() {
    return MissingResult<Result>::value();
}

template <typename Fn, typename... Args>
auto call(Fn fn, Args... args) -> decltype(fn(args...)) {
    using Result = decltype(fn(args...));
    if (fn == nullptr) {
        return missing_result<Result>();
    }
    return fn(args...);
}

}  // namespace

int shm_open(const char* name, int oflag, mode_t mode) {
    return call(symbols().shm_open_fn, name, oflag, mode);
}

int shm_unlink(const char* name) {
    return call(symbols().shm_unlink_fn, name);
}

sem_t* sem_open(const char* name, int oflag, mode_t mode, unsigned int value) {
    return call(symbols().sem_open_fn, name, oflag, mode, value);
}

int sem_close(sem_t* semaphore) {
    return call(symbols().sem_close_fn, semaphore);
}

int sem_post(sem_t* semaphore) {
    return call(symbols().sem_post_fn, semaphore);
}

int sem_trywait(sem_t* semaphore) {
    return call(symbols().sem_trywait_fn, semaphore);
}

int sem_unlink(const char* name) {
    return call(symbols().sem_unlink_fn, name);
}

mqd_t mq_open(const char* name, int oflag, mode_t mode, mq_attr* attr) {
    return call(symbols().mq_open_fn, name, oflag, mode, attr);
}

int mq_close(mqd_t queue) {
    return call(symbols().mq_close_fn, queue);
}

int mq_getattr(mqd_t queue, mq_attr* attr) {
    return call(symbols().mq_getattr_fn, queue, attr);
}

int mq_unlink(const char* name) {
    return call(symbols().mq_unlink_fn, name);
}

ssize_t mq_receive(mqd_t queue, char* buffer, size_t length, unsigned int* priority) {
    return call(symbols().mq_receive_fn, queue, buffer, length, priority);
}

int mq_send(mqd_t queue, const char* buffer, size_t length, unsigned int priority) {
    return call(symbols().mq_send_fn, queue, buffer, length, priority);
}

void* mmap(void* addr, size_t length, int prot, int flags, int fd, off_t offset) {
    return call(symbols().mmap_fn, addr, length, prot, flags, fd, offset);
}

int munmap(void* addr, size_t length) {
    return call(symbols().munmap_fn, addr, length);
}

int close(int fd) {
    return call(symbols().close_fn, fd);
}

}  // namespace posix_ipc
