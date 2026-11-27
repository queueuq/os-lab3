#include "platform.h"
#include "shared.h"
#include "proclawn.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdarg>
#include <atomic>
#include <thread>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <pthread.h>
#endif

static std::atomic<bool> g_stop(false);
static FILE *g_log = nullptr;

// Лог пишется только под замком, поэтому функция сама замок не берёт.
static void log_line(const char *fmt, ...) {
    if (!g_log) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(g_log, "%s [pid %lld] %s\n",
            now_string().c_str(), (long long)my_pid(), buf);
    fflush(g_log);
}

// ---------------------------------------------------------------------------
// Копии
// ---------------------------------------------------------------------------

static void run_copy1() {
    if (!shared_open("lab3")) return;
    g_log = fopen("lab3.log", "a");
    if (!g_log) { shared_close(); return; }

    shared_lock();
    log_line("start (copy 1)");
    shared_data()->counter += 10;
    log_line("exit (copy 1)");
    shared_unlock();

    fclose(g_log);
    g_log = nullptr;
    shared_close();
}

static void run_copy2() {
    if (!shared_open("lab3")) return;
    g_log = fopen("lab3.log", "a");
    if (!g_log) { shared_close(); return; }

    shared_lock();
    log_line("start (copy 2)");
    shared_data()->counter *= 2;
    shared_unlock();

    sleep_ms(2000);

    shared_lock();
    shared_data()->counter /= 2;
    log_line("exit (copy 2)");
    shared_unlock();

    fclose(g_log);
    g_log = nullptr;
    shared_close();
}

// ---------------------------------------------------------------------------
// Таймер
// ---------------------------------------------------------------------------

static pl_process g_child[2];
static bool g_running[2] = { false, false };

static void launch_copies() {
    std::string self = self_path();
    if (self.empty()) return;

    for (int i = 0; i < 2; i++) {
        // Забрать завершившуюся копию (чтобы не было зомби)
        if (g_running[i]) {
            int code = 0;
            int st = pl_poll(&g_child[i], &code);
            if (st == 1) {
                g_running[i] = false;
            } else if (st == 0) {
                // ещё работает — новую не запускаем
                shared_lock();
                log_line("copy %d (pid %ld) is still running, not started",
                         i + 1, g_child[i].pid);
                shared_unlock();
                continue;
            } else {
                g_running[i] = false;
            }
        }

        const char *args[] = {
            self.c_str(),
            i == 0 ? "--copy1" : "--copy2",
            nullptr
        };
        if (pl_start(args, &g_child[i]) == 0) {
            g_running[i] = true;
        }
    }
}

static void reap_copies() {
    for (int i = 0; i < 2; i++) {
        if (g_running[i]) {
            int code = 0;
            if (pl_poll(&g_child[i], &code) == 1) {
                g_running[i] = false;
            }
        }
    }
}

static void timer_thread() {
    int64_t next_tick = mono_ms() + 300;
    int64_t next_log = mono_ms() + 1000;
    int64_t next_spawn = mono_ms() + 3000;

    while (!g_stop.load()) {
        int64_t now = mono_ms();

        if (now < next_tick) {
            sleep_ms((int)(next_tick - now));
            continue;
        }
        next_tick += 300;  // от расписания, а не от текущего времени

        // --- тик: прибавить 1 и разобраться с ведущим ---
        shared_lock();
        SharedData *d = shared_data();
        d->counter += 1;
        int64_t c = d->counter;

        bool am_leader = false;
        if (d->leader_pid == my_pid()) {
            d->leader_beat = now;
            am_leader = true;
        } else if (d->leader_pid == 0 || now - d->leader_beat > 1000) {
            d->leader_pid = my_pid();
            d->leader_beat = now;
            am_leader = true;
            log_line("became the leader");
        }
        shared_unlock();

        // --- раз в 1 с: строка в лог (только ведущий) ---
        if (now >= next_log) {
            next_log += 1000;
            if (am_leader) {
                shared_lock();
                log_line("counter=%lld", (long long)c);
                shared_unlock();
            }
        }

        // --- на каждом тике: забрать завершившиеся копии ---
        reap_copies();

        // --- раз в 3 с: запустить копии (только ведущий) ---
        if (now >= next_spawn) {
            next_spawn += 3000;
            if (am_leader) {
                launch_copies();
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Ввод и Ctrl+C
// ---------------------------------------------------------------------------

#ifdef _WIN32
static BOOL WINAPI ctrl_handler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        g_stop.store(true);
        HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        Sleep(3000);
        return TRUE;
    }
    return FALSE;
}
#else
static void on_sigint(int) {
    g_stop.store(true);
}
#endif

int main(int argc, char **argv) {
    // --- режим копии ---
    if (argc >= 2) {
        if (strcmp(argv[1], "--copy1") == 0) {
            run_copy1();
            return 0;
        }
        if (strcmp(argv[1], "--copy2") == 0) {
            run_copy2();
            return 0;
        }
    }

    // --- основной режим ---
    if (!shared_open("lab3")) {
        fprintf(stderr, "shared_open failed\n");
        return 1;
    }

    g_log = fopen("lab3.log", "a");
    if (!g_log) {
        fprintf(stderr, "cannot open lab3.log\n");
        shared_close();
        return 1;
    }

    shared_lock();
    log_line("start");
    shared_unlock();

#ifdef _WIN32
    SetConsoleCtrlHandler(ctrl_handler, TRUE);  
    std::thread timer(timer_thread);
#else
    // Блокируем SIGINT на время создания потока, чтобы сигнал пришёл
    // в основной поток (маска наследуется потоком).
    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    pthread_sigmask(SIG_BLOCK, &set, &old);

    std::thread timer(timer_thread);

    pthread_sigmask(SIG_SETMASK, &old, nullptr);

    struct sigaction sa = {};
    sa.sa_handler = on_sigint;
    // без SA_RESTART: fgets должен прерваться и вернуть NULL
    sigaction(SIGINT, &sa, nullptr);
#endif

    char line[256];
    while (!g_stop.load() && fgets(line, sizeof line, stdin)) {
        // число — установить счётчик
        char *end = nullptr;
        long v = strtol(line, &end, 10);
        if (end != line) {
            shared_lock();
            shared_data()->counter = v;
            log_line("counter set to %ld", v);
            shared_unlock();
            continue;
        }
        if (line[0] == 'q' || line[0] == 'Q') break;
    }

    g_stop.store(true);
    timer.join();

    // Отпустить место ведущего
    shared_lock();
    SharedData *d = shared_data();
    if (d->leader_pid == my_pid()) d->leader_pid = 0;
    log_line("exit");
    shared_unlock();

    // Дождаться запущенных копий
    for (int i = 0; i < 2; i++) {
        if (g_running[i]) {
            int code = 0;
            pl_wait(&g_child[i], &code);
        }
    }

    fclose(g_log);
    g_log = nullptr;
    shared_close();
    return 0;
}