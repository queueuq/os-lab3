#include "shared.h"

#ifdef _WIN32

#else

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <semaphore.h>
#include <unistd.h>
#include <cstring>
#include <cstdio>

static const uint32_t MAGIC = 0x4C414233; // 'LAB3'

static SharedData *g_data = nullptr;
static sem_t *g_sem = nullptr;
static char g_shm_name[64];
static char g_sem_name[64];

void shared_lock() {
    while (sem_wait(g_sem) != 0) {
        // EINTR — повторить
    }
}

void shared_unlock() {
    sem_post(g_sem);
}

SharedData *shared_data() {
    return g_data;
}

bool shared_open(const char *name) {
    snprintf(g_shm_name, sizeof g_shm_name, "/%s_shm", name);
    snprintf(g_sem_name, sizeof g_sem_name, "/%s_sem", name);

    g_sem = sem_open(g_sem_name, O_CREAT, 0600, 1);
    if (g_sem == SEM_FAILED) {
        g_sem = nullptr;
        return false;
    }

    shared_lock();

    int fd = shm_open(g_shm_name, O_CREAT | O_RDWR, 0600);
    if (fd < 0) {
        shared_unlock();
        return false;
    }
    if (ftruncate(fd, sizeof(SharedData)) != 0) {
        close(fd);
        shared_unlock();
        return false;
    }
    void *p = mmap(nullptr, sizeof(SharedData),
                   PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) {
        shared_unlock();
        return false;
    }
    g_data = (SharedData *)p;

    if (g_data->magic != MAGIC) {
        memset(g_data, 0, sizeof *g_data);
        g_data->magic = MAGIC;
    }
    g_data->attached++;

    shared_unlock();
    return true;
}

void shared_close() {
    if (!g_data || !g_sem) return;

    shared_lock();
    g_data->attached--;
    bool last = (g_data->attached <= 0);
    shared_unlock();

    munmap(g_data, sizeof(SharedData));
    g_data = nullptr;

    sem_close(g_sem);
    g_sem = nullptr;

    if (last) {
        shm_unlink(g_shm_name);
    }
}

#endif