#include "proclawn.h"

#ifdef _WIN32

#include <windows.h>
#include <stdlib.h>
#include <string.h>

static char *build_cmdline(const char *const argv[]) {
    size_t cap = 256, len = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;

    for (int i = 0; argv[i]; i++) {
        const char *a = argv[i];
        int need_quote = (*a == '\0') || strpbrk(a, " \t\"") != NULL;
        size_t need = strlen(a) * 2 + 4;
        if (len + need + 1 > cap) {
            cap = (len + need + 1) * 2;
            char *nb = realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
        if (i > 0) buf[len++] = ' ';
        if (!need_quote) {
            strcpy(buf + len, a);
            len += strlen(a);
        } else {
            buf[len++] = '"';
            for (const char *p = a; *p; p++) {
                if (*p == '"' || *p == '\\') buf[len++] = '\\';
                buf[len++] = *p;
            }
            buf[len++] = '"';
        }
    }
    buf[len] = '\0';
    return buf;
}

int pl_start(const char *const argv[], pl_process *proc) {
    if (!argv || !argv[0] || !proc) return -1;
    char *cmd = build_cmdline(argv);
    if (!cmd) return -1;

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    ZeroMemory(&pi, sizeof pi);

    BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0,
                             NULL, NULL, &si, &pi);
    free(cmd);
    if (!ok) return -1;

    CloseHandle(pi.hThread);
    proc->handle = (intptr_t)pi.hProcess;
    proc->pid = (long)pi.dwProcessId;
    return 0;
}

int pl_wait(pl_process *proc, int *exit_code) {
    if (!proc || proc->handle == 0) return -1;
    HANDLE h = (HANDLE)proc->handle;
    if (WaitForSingleObject(h, INFINITE) != WAIT_OBJECT_0) {
        CloseHandle(h); proc->handle = 0; return -1;
    }
    DWORD code = 0;
    if (!GetExitCodeProcess(h, &code)) {
        CloseHandle(h); proc->handle = 0; return -1;
    }
    if (exit_code) *exit_code = (int)code;
    CloseHandle(h);
    proc->handle = 0;
    return 0;
}

int pl_poll(pl_process *proc, int *exit_code) {
    if (!proc || proc->handle == 0) return -1;
    HANDLE h = (HANDLE)proc->handle;
    DWORD w = WaitForSingleObject(h, 0);
    if (w == WAIT_TIMEOUT) return 0;
    if (w != WAIT_OBJECT_0) {
        CloseHandle(h); proc->handle = 0; return -1;
    }
    DWORD code = 0;
    if (!GetExitCodeProcess(h, &code)) {
        CloseHandle(h); proc->handle = 0; return -1;
    }
    if (exit_code) *exit_code = (int)code;
    CloseHandle(h);
    proc->handle = 0;
    return 1;
}

#else /* POSIX */

#include <spawn.h>
#include <unistd.h>
#include <sys/wait.h>
#include <errno.h>
#include <stdlib.h>

extern char **environ;

int pl_start(const char *const argv[], pl_process *proc) {
    if (!argv || !argv[0] || !proc) return -1;
    pid_t pid;
    int rc = posix_spawnp(&pid, argv[0], NULL, NULL,
                          (char *const *)argv, environ);
    if (rc != 0) return -1;
    proc->pid = (long)pid;
    proc->handle = 0;
    return 0;
}

static int decode_status(int status) {
    if (WIFEXITED(status))   return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return -1;
}

int pl_wait(pl_process *proc, int *exit_code) {
    if (!proc || proc->pid <= 0) return -1;
    int status;
    pid_t r;
    do {
        r = waitpid((pid_t)proc->pid, &status, 0);
    } while (r < 0 && errno == EINTR);
    if (r < 0) return -1;
    if (exit_code) *exit_code = decode_status(status);
    proc->pid = 0;
    return 0;
}

int pl_poll(pl_process *proc, int *exit_code) {
    if (!proc || proc->pid <= 0) return -1;
    int status;
    pid_t r = waitpid((pid_t)proc->pid, &status, WNOHANG);
    if (r < 0) {
        if (errno == EINTR) return 0;
        return -1;
    }
    if (r == 0) return 0;
    if (exit_code) *exit_code = decode_status(status);
    proc->pid = 0;
    return 1;
}

#endif