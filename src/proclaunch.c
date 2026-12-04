#include "proclaunch.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static char *build_command_line(const char *const argv[]) {
    size_t cap = 64;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    buf[0] = '\0';

    for (size_t i = 0; argv[i] != NULL; ++i) {
        const char *arg = argv[i];
        int need_quotes = (arg[0] == '\0');
        for (const char *p = arg; *p; ++p) {
            if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\v' || *p == '"') {
                need_quotes = 1;
                break;
            }
        }

        size_t req = len + strlen(arg) * 2 + 5;
        if (req > cap) {
            while (cap < req) cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                return NULL;
            }
            buf = nb;
        }

        if (i > 0) buf[len++] = ' ';
        if (!need_quotes) {
            size_t alen = strlen(arg);
            memcpy(buf + len, arg, alen);
            len += alen;
        } else {
            buf[len++] = '"';
            size_t bs = 0;
            for (const char *p = arg; *p; ++p) {
                if (*p == '\\') {
                    bs++;
                } else if (*p == '"') {
                    for (size_t k = 0; k < bs * 2 + 1; ++k) buf[len++] = '\\';
                    buf[len++] = '"';
                    bs = 0;
                } else {
                    for (size_t k = 0; k < bs; ++k) buf[len++] = '\\';
                    buf[len++] = *p;
                    bs = 0;
                }
            }
            for (size_t k = 0; k < bs * 2; ++k) buf[len++] = '\\';
            buf[len++] = '"';
        }
        buf[len] = '\0';
    }
    return buf;
}

int pl_start(const char *const argv[], pl_process *proc) {
    if (!argv || !argv[0] || !proc) return -1;

    char *cmd = build_command_line(argv);
    if (!cmd) return -1;

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    free(cmd);

    if (!ok) return -1;

    CloseHandle(pi.hThread);
    proc->handle = (intptr_t)pi.hProcess;
    proc->pid = (long)pi.dwProcessId;
    return 0;
}

int pl_wait(pl_process *proc, int *exit_code) {
    if (!proc || !proc->handle) return -1;
    HANDLE h = (HANDLE)proc->handle;

    if (WaitForSingleObject(h, INFINITE) != WAIT_OBJECT_0) {
        return -1;
    }

    DWORD code = 0;
    if (!GetExitCodeProcess(h, &code)) {
        CloseHandle(h);
        proc->handle = 0;
        return -1;
    }

    CloseHandle(h);
    proc->handle = 0;
    if (exit_code) *exit_code = (int)code;
    return 0;
}

int pl_poll(pl_process *proc, int *exit_code) {
    if (!proc || !proc->handle) return -1;
    HANDLE h = (HANDLE)proc->handle;

    DWORD res = WaitForSingleObject(h, 0);
    if (res == WAIT_TIMEOUT) {
        return 0;
    }
    if (res != WAIT_OBJECT_0) {
        return -1;
    }

    DWORD code = 0;
    if (!GetExitCodeProcess(h, &code)) {
        CloseHandle(h);
        proc->handle = 0;
        return -1;
    }

    CloseHandle(h);
    proc->handle = 0;
    if (exit_code) *exit_code = (int)code;
    return 1;
}

#else

#include <errno.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

int pl_start(const char *const argv[], pl_process *proc) {
    if (!argv || !argv[0] || !proc) return -1;

    int pipefd[2];
    if (pipe(pipefd) < 0) return -1;

    if (fcntl(pipefd[1], F_SETFD, FD_CLOEXEC) < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    if (pid == 0) {
        close(pipefd[0]);
        execvp(argv[0], (char *const *)argv);
        int err = errno;
        (void)write(pipefd[1], &err, sizeof(err));
        close(pipefd[1]);
        _exit(127);
    }

    close(pipefd[1]);
    int child_err = 0;
    ssize_t n;
    while ((n = read(pipefd[0], &child_err, sizeof(child_err))) < 0 && errno == EINTR) {}
    close(pipefd[0]);

    if (n > 0) {
        int st;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        return -1;
    }

    proc->handle = 0;
    proc->pid = (long)pid;
    return 0;
}

int pl_wait(pl_process *proc, int *exit_code) {
    if (!proc || proc->pid <= 0) return -1;

    int status = 0;
    pid_t r;
    while ((r = waitpid((pid_t)proc->pid, &status, 0)) < 0 && errno == EINTR) {}
    if (r < 0) return -1;

    proc->pid = -1;
    if (exit_code) {
        if (WIFEXITED(status)) {
            *exit_code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            *exit_code = 128 + WTERMSIG(status);
        } else {
            *exit_code = -1;
        }
    }
    return 0;
}

int pl_poll(pl_process *proc, int *exit_code) {
    if (!proc || proc->pid <= 0) return -1;

    int status = 0;
    pid_t r;
    while ((r = waitpid((pid_t)proc->pid, &status, WNOHANG)) < 0 && errno == EINTR) {}
    if (r < 0) return -1;
    if (r == 0) return 0;

    proc->pid = -1;
    if (exit_code) {
        if (WIFEXITED(status)) {
            *exit_code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            *exit_code = 128 + WTERMSIG(status);
        } else {
            *exit_code = -1;
        }
    }
    return 1;
}

#endif
