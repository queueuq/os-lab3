#include "shared.h"

#ifdef _WIN32

#include <windows.h>
#include <cstring>
#include <cstdio>

static const uint32_t MAGIC = 0x4C414233; // 'LAB3'

static SharedData *g_data = nullptr;
static HANDLE g_mutex = nullptr;
static HANDLE g_mapping = nullptr;
static char g_mutex_name[64];
static char g_mapping_name[64];

void shared_lock() {
    DWORD r = WaitForSingleObject(g_mutex, INFINITE);
    // WAIT_ABANDONED — прежний владелец умер, не освободив мьютекс.
    // Замок при этом получен, это не ошибка.
    (void)r;
}

void shared_unlock() {
    ReleaseMutex(g_mutex);
}

SharedData *shared_data() {
    return g_data;
}

bool shared_open(const char *name) {
    snprintf(g_mutex_name, sizeof g_mutex_name, "Local\\%s_mutex", name);
    snprintf(g_mapping_name, sizeof g_mapping_name, "Local\\%s_shm", name);

    g_mutex = CreateMutexA(NULL, FALSE, g_mutex_name);
    if (!g_mutex) return false;

    shared_lock();

    g_mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL,
                                   PAGE_READWRITE, 0,
                                   sizeof(SharedData), g_mapping_name);
    if (!g_mapping) {
        shared_unlock();
        return false;
    }
    void *p = MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0,
                            sizeof(SharedData));
    if (!p) {
        CloseHandle(g_mapping);
        g_mapping = nullptr;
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
    if (!g_data || !g_mutex) return;

    shared_lock();
    g_data->attached--;
    bool last = (g_data->attached <= 0);
    shared_unlock();

    UnmapViewOfFile(g_data);
    g_data = nullptr;

    if (g_mapping) {
        CloseHandle(g_mapping);
        g_mapping = nullptr;
    }

    // Объекты в Windows удаляет ОС, когда закрыт последний описатель.
    // Явный CloseHandle(mutex) — после того как все отпустили замок.
    if (last) {
        // ничего дополнительно не нужно: ОС сама уберёт объекты,
        // когда закроются все описатели
    }
    CloseHandle(g_mutex);
    g_mutex = nullptr;
}

#else /* POSIX */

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
        // семафор НЕ удаляем (sem_unlink) — иначе следующий процесс
        // создаст новый семафор, и замки окажутся разными
    }
}

#endif