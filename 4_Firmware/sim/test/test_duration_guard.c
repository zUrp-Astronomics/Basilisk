/* Tests of the duration guard (sim/test/duration_guard.h), on a child process that arms it. Run by 4_Firmware/run.sh
 * (CI job `firmware`).
 *
 * The guard is 1 s here, whatever -DGUARD_S says: the suspension must outlast it and the loop must reach it in a time
 * the suite can afford. Nothing here depends on the load of the machine: the suspension is observed with waitpid, and
 * the time that decides the two cases is the processor time of the child. */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard; fork, kill, waitpid */

#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>

#undef GUARD_S
#define GUARD_S 1
#include "duration_guard.h"

static int checks, fails;

#define CHECK(c, ...)                                                   \
    do {                                                                \
        checks++;                                                       \
        if (!(c)) {                                                     \
            fails++;                                                    \
            printf("  FAILURE %s:%d: ", __FILE__, __LINE__);             \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
        }                                                               \
    } while (0)

/* A child started with its stdout on *out, the read end of a pipe. body() ends with _exit. */
static pid_t start(void (*body)(void), int *out)
{
    int p[2];
    pid_t pid;
    fflush(stdout);
    if (pipe(p) != 0 || (pid = fork()) < 0) {
        printf("  FAILURE: pipe or fork refused\n");
        _exit(2);
    }
    if (pid == 0) {
        close(p[0]);
        dup2(p[1], 1);
        close(p[1]);
        body();
    }
    close(p[1]);
    *out = p[0];
    return pid;
}

/* The child's whole output, NUL-terminated in b. */
static void read_all(int fd, char *b, size_t size)
{
    size_t n = 0;
    ssize_t r;
    while (n < size - 1 && (r = read(fd, b + n, size - 1 - n)) > 0) n += (size_t)r;
    b[n] = 0;
    close(fd);
}

/* Arms the guard, stops itself, and once resumed ends with status 0. */
static void body_suspended(void)
{
    duration_guard_arm();
    raise(SIGSTOP);
    _exit(0);
}

/* Spins past the guard; 42 means the guard never fired. clock() counts processor time, so a loaded machine does not
 * shorten the spin. */
static void body_loop(void)
{
    duration_guard_arm();
    while (clock() < 3 * CLOCKS_PER_SEC) {}
    _exit(42);
}

/* A program suspended for longer than its guard, then resumed, finishes as if nothing had happened: a suspension
 * consumes no processor time. A guard that counts the real time expires during the stop. */
static void t_suspended(void)
{
    char out[256];
    int st, fd;
    pid_t pid = start(body_suspended, &fd);
    waitpid(pid, &st, WUNTRACED);
    CHECK(WIFSTOPPED(st), "the child did not stop on its SIGSTOP (status 0x%x)", (unsigned)st);
    if (!WIFSTOPPED(st)) { close(fd); return; }
    sleep(GUARD_S + 2);
    kill(pid, SIGCONT);
    read_all(fd, out, sizeof out);
    waitpid(pid, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "suspended then resumed: exits with status 0x%x, 0 expected", (unsigned)st);
    CHECK(strcmp(out, "") == 0, "suspended then resumed: the guard wrote %zu bytes, none expected", strlen(out));
}

/* A program that keeps the processor is stopped by the guard: its line, on stdout, then status 1. The line is the one
 * mutants.sh matches (GUARD_LINE). */
static void t_loop(void)
{
    char out[256];
    int st, fd;
    pid_t pid = start(body_loop, &fd);
    read_all(fd, out, sizeof out);
    waitpid(pid, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 1, "a loop: exits with status 0x%x, 1 expected", (unsigned)st);
    CHECK(strcmp(out, "  FAILURE: the program does not finish in 1 s (endless loop)\n") == 0,
          "a loop: the guard line differs (%zu bytes)", strlen(out));
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("== the duration guard: a suspension does not kill, a loop does\n");
    t_suspended();
    t_loop();
    printf("test_duration_guard: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
