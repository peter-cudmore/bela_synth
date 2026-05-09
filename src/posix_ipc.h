#pragma once

#include <sys/types.h>
#include <mqueue.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace posix_ipc {

int shm_open(const char* name, int oflag, mode_t mode);
int shm_unlink(const char* name);

sem_t* sem_open(const char* name, int oflag, mode_t mode, unsigned int value);
int sem_close(sem_t* semaphore);
int sem_post(sem_t* semaphore);
int sem_trywait(sem_t* semaphore);
int sem_unlink(const char* name);

mqd_t mq_open(const char* name, int oflag, mode_t mode, mq_attr* attr);
int mq_close(mqd_t queue);
int mq_getattr(mqd_t queue, mq_attr* attr);
int mq_unlink(const char* name);
ssize_t mq_receive(mqd_t queue, char* buffer, size_t length, unsigned int* priority);
int mq_send(mqd_t queue, const char* buffer, size_t length, unsigned int priority);

void* mmap(void* addr, size_t length, int prot, int flags, int fd, off_t offset);
int munmap(void* addr, size_t length);
int close(int fd);

}  // namespace posix_ipc
