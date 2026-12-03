/*
 * check-cmd-fork-detached.c - the process of a local command that the
 * command invoker of DtSvc forks (dtexec, for an action) must not be left a
 * zombie of the client.
 *
 * CmdForkDetached is extracted from lib/DtSvc/DtUtil1/CmdMain.c by
 * check-cmd-fork-detached.py and included here as cmd-fork-detached.inc.
 * Each case forks a command the way the invoker does, under one SIGCHLD
 * disposition of the client: the default (dtwm-panel, dtpad, dtmail, dtcm),
 * SIG_IGN, or a handler that reaps every child (dtsession, dtfile).  The
 * command reports that it ran over a pipe and ends; afterwards the client
 * must have no child left, neither running nor a zombie.
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "cmd-fork-detached.inc"

static int failures;

static void check(const char *name, int ok, const char *detail)
{
    printf("%-5s %s%s%s\n", ok ? "ok" : "FAIL", name, (!ok && detail) ? ": " : "",
           (!ok && detail) ? detail : "");
    if (!ok) failures++;
}

static void reap_all(int sig)
{
    int saved = errno;
    (void)sig;
    while (waitpid(-1, nullptr, WNOHANG) > 0) {
    }
    errno = saved;
}

/* Whether this process still has a child, zombie or not, after the command
 * has ended: a zombie is reported by waitpid at once, a running child only
 * as 0, so wait a little for a command that is still exiting. */
static pid_t leftover_child(void)
{
    const struct timespec step = {0, 20 * 1000 * 1000};
    for (int i = 0; i < 50; i++) {
        pid_t pid = waitpid(-1, nullptr, WNOHANG);
        if (pid != 0) return pid > 0 ? pid : 0;
        nanosleep(&step, nullptr);
    }
    return -1;
}

static void run_case(const char *label, void (*handler)(int))
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGCHLD, &sa, nullptr);

    int pfd[2];
    if (pipe(pfd) != 0) {
        perror("pipe");
        exit(2);
    }
    pid_t pid = CmdForkDetached();
    if (pid == 0) {
        /* the command */
        close(pfd[0]);
        const char ran = 'r';
        if (write(pfd[1], &ran, 1) != 1) _exit(3);
        _exit(0);
    }
    close(pfd[1]);

    char name[160];
    snprintf(name, sizeof(name), "%s: the invoker forks the command", label);
    check(name, pid > 0, strerror(errno));

    char got = 0;
    ssize_t n;
    do {
        n = read(pfd[0], &got, 1);
    } while (n < 0 && errno == EINTR);
    /* EOF once the command has ended */
    char rest;
    for (;;) {
        ssize_t r = read(pfd[0], &rest, 1);
        if (r > 0 || (r < 0 && errno == EINTR)) continue;
        break;
    }
    close(pfd[0]);
    snprintf(name, sizeof(name), "%s: the command runs", label);
    check(name, n == 1 && got == 'r', nullptr);

    pid_t left = leftover_child();
    char detail[64];
    snprintf(detail, sizeof(detail), "child %ld is left", (long)left);
    snprintf(name, sizeof(name), "%s: no zombie or child is left to the client", label);
    check(name, left == 0, detail);
}

int main(void)
{
    run_case("SIGCHLD default", SIG_DFL);
    run_case("SIGCHLD ignored", SIG_IGN);
    run_case("SIGCHLD handler reaps all", reap_all);
    printf("%s\n", failures ? "checks failed" : "all checks passed");
    return failures ? 1 : 0;
}
