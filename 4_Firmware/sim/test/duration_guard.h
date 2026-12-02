/* The duration guard of the test programs of 4_Firmware/sim: a program that never gives control back is a failure, not
 * a crash. On expiry the guard writes its line and exits; 4_Firmware/sim/test/mutants.sh reads that line and counts
 * the mutant killed by the guard.
 *
 * The guard counts the processor time of the program (setitimer(ITIMER_PROF)): the machine that plays the suites also
 * runs other work, and a loaded machine slows a program without making it loop; a suspended program consumes none. A
 * program blocked without consuming processor time is therefore not stopped by it; none of the programs guarded this
 * way sleeps, forks or reads stdin, and under mutants.sh `timeout` refuses such a mutant.
 *
 * Define before including, if needed:
 *   GUARD_S     the expiry, in seconds of processor time, also written in the line: 10 by default; the sanitizer pass of
 *               4_Firmware/run.sh and mutants.sh raise it (-DGUARD_S);
 *   GUARD_EXIT  the exit status on expiry: 1 by default, a failed check for mutants.sh.
 * The includer defines _POSIX_C_SOURCE to 200809L before its first system header. */
#ifndef DURATION_GUARD_H
#define DURATION_GUARD_H

#include <signal.h>
#include <sys/time.h>
#include <unistd.h>

#ifndef GUARD_S
#define GUARD_S 10
#endif
#ifndef GUARD_EXIT
#define GUARD_EXIT 1
#endif
#define GUARD_TEXT_(x) #x
#define GUARD_TEXT(x) GUARD_TEXT_(x)

/* Runs in a signal handler: write and _exit only. mutants.sh matches this line (GUARD_LINE). */
static void duration_guard_expired(int sig)
{
    static const char m[] = "  FAILURE: the program does not finish in " GUARD_TEXT(GUARD_S) " s (endless loop)\n";
    (void)sig;
    (void)!write(1, m, sizeof m - 1);
    _exit(GUARD_EXIT);
}

/* Starts the guard: called once, at the start of main. */
static void duration_guard_arm(void)
{
    struct itimerval v = {.it_value = {.tv_sec = GUARD_S}};
    signal(SIGPROF, duration_guard_expired);
    setitimer(ITIMER_PROF, &v, NULL);
}

#endif
