#include "proclaunch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static void sleep_ms(int ms) {
    Sleep((DWORD)ms);
}
#else
#include <time.h>
static void sleep_ms(int ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}
#endif

static int check_test(const char *name, int condition) {
    if (condition) {
        printf("[ OK ] %s\n", name);
        return 1;
    } else {
        printf("[FAIL] %s\n", name);
        return 0;
    }
}

int main(int argc, char *argv[]) {
    if (argc >= 4 && strcmp(argv[1], "--child") == 0) {
        int code = atoi(argv[2]);
        int ms = atoi(argv[3]);
        if (ms > 0) {
            sleep_ms(ms);
        }
        if (argc >= 5) {
            if (strcmp(argv[4], "hello \"big\" world\\") != 0) {
                return 99;
            }
        }
        return code;
    }

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    const char *self = argv[0];
    int passed = 0;
    int total = 5;

    {
        const char *args[] = {self, "--child", "42", "1000", NULL};
        pl_process proc;
        int code = -1;
        int iterations = 0;
        int ok = 0;

        if (pl_start(args, &proc) == 0) {
            int status = 0;
            while ((status = pl_poll(&proc, &code)) == 0) {
                iterations++;
                sleep_ms(100);
            }
            if (status == 1 && iterations > 3 && code == 42) {
                ok = 1;
            }
        }
        passed += check_test("Тест 1: Фоновая работа и pl_poll (код 42)", ok);
    }

    {
        const char *args[] = {self, "--child", "7", "300", NULL};
        pl_process proc;
        int code = -1;
        int ok = 0;

        if (pl_start(args, &proc) == 0) {
            if (pl_wait(&proc, &code) == 0 && code == 7) {
                ok = 1;
            }
        }
        passed += check_test("Тест 2: Ожидание через pl_wait (код 7)", ok);
    }

    {
        const char *special_arg = "hello \"big\" world\\";
        const char *args[] = {self, "--child", "0", "0", special_arg, NULL};
        pl_process proc;
        int code = -1;
        int ok = 0;

        if (pl_start(args, &proc) == 0) {
            if (pl_wait(&proc, &code) == 0 && code == 0) {
                ok = 1;
            }
        }
        passed += check_test("Тест 3: Аргумент hello \"big\" world\\", ok);
    }

    {
        const char *args[] = {"no_such_program_12345", NULL};
        pl_process proc;
        int ok = (pl_start(args, &proc) == -1);
        passed += check_test("Тест 4: Ошибка запуска несуществующей программы", ok);
    }

    {
        const char *args[] = {self, "--child", "300", "0", NULL};
        pl_process proc;
        int code = -1;
        int ok = 0;

#ifdef _WIN32
        int expected = 300;
#else
        int expected = 44;
#endif
        if (pl_start(args, &proc) == 0) {
            if (pl_wait(&proc, &code) == 0 && code == expected) {
                ok = 1;
            }
        }
        passed += check_test("Тест 5: Код возврата 300 (44 на Linux / 300 на Windows)", ok);
    }

    printf("\nИтого пройдено: %d из %d\n", passed, total);
    return (passed == total) ? 0 : 1;
}
