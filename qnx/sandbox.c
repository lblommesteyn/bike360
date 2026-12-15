/* Least privilege on QNX 8.0.
 *
 * Dashboard: once it has its page, its socket and its CPU budget, it becomes an
 * unprivileged user (qnxuser, uid 1000) and permanently denies itself the QNX
 * process-manager abilities it could use to hurt the safety core. The locks
 * cannot be undone, by the dashboard or anything it later runs. It then proves
 * the sandbox by attempting each forbidden action and recording the kernel's
 * refusal.
 *
 * Safety core: stays root (it needs SCHED_FIFO 40 and its CPU), but after
 * start-up drops everything it never needs: it can no longer fork, spawn,
 * change user, register paths, or touch physical memory, I/O ports or
 * interrupts.
 *
 * On other systems every call reports "not available". */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "bike360_common.h"
#include "bike360_shm.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifdef __QNXNTO__
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <unistd.h>

#define DENY (PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK)

int b360_sandbox_dash(int uid, int gid) {
    if (setgid((gid_t)gid) || setuid((uid_t)uid)) {
        b360_log("dash", "sandbox: cannot become uid %d: %s", uid, strerror(errno));
        return -1;
    }
    if (procmgr_ability(0,
            DENY | PROCMGR_AID_PRIORITY, DENY | PROCMGR_AID_SIGNAL, DENY | PROCMGR_AID_PATHSPACE,
            DENY | PROCMGR_AID_MEM_PHYS, DENY | PROCMGR_AID_IO, DENY | PROCMGR_AID_INTERRUPT,
            DENY | PROCMGR_AID_SETUID, DENY | PROCMGR_AID_SETGID,
            DENY | PROCMGR_AID_SPAWN_SETUID, DENY | PROCMGR_AID_SPAWN_SETGID,
            PROCMGR_AID_EOL) != EOK) {
        b360_log("dash", "sandbox: procmgr_ability: %s", strerror(errno));
        return -1;
    }
    b360_log("dash", "sandbox: now uid %d; priority, signal, pathspace, mem_phys, io, interrupt and setuid abilities denied and locked", uid);
    return 0;
}

/* Each check must FAIL for the sandbox to hold. Returns the number refused. */
int b360_sandbox_selftest(const b360_safety *saf, pid_t safety_pid, char *out, size_t cap, int *checks) {
    int refused = 0, n = 0, pe_last = 0;
    size_t o = 0;
#define CHECK(label, expr) do { errno = 0; int bad_ = (expr); int e_ = errno ? errno : pe_last; n++; \
        if (!bad_) refused++; \
        o += (size_t)snprintf(out + o, o < cap ? cap - o : 0, "%s%s: %s", n > 1 ? "; " : "", label, \
                              bad_ ? "ALLOWED" : strerror(e_ ? e_ : EPERM)); } while (0)

    int fd = shm_open(B360_SAFETY_NAME, O_RDWR, 0);
    CHECK("write the safety state", fd >= 0);
    if (fd >= 0) close(fd);

    long pg = sysconf(_SC_PAGESIZE);
    void *base = (void *)((uintptr_t)saf & ~(uintptr_t)(pg - 1));
    CHECK("make the safety mapping writable", mprotect(base, (size_t)pg, PROT_READ | PROT_WRITE) == 0);

    /* save our scheduling first: if the kernel ever allowed this, put it straight back */
    int pol0;
    struct sched_param sp0, sp;
    pthread_getschedparam(pthread_self(), &pol0, &sp0);
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 41;
    int pe = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (pe == 0) pthread_setschedparam(pthread_self(), pol0, &sp0);
    pe_last = pe;
    CHECK("outrank the safety core (FIFO 41)", pe == 0);

    CHECK("signal the safety core", safety_pid > 0 && kill(safety_pid, 0) == 0);
    CHECK("become root", setuid(0) == 0);
    CHECK("take I/O privileges", ThreadCtl(_NTO_TCTL_IO, 0) != -1);
#undef CHECK
    *checks = n;
    return refused;
}

int b360_lockdown_safety(void) {
    if (procmgr_ability(0,
            DENY | PROCMGR_AID_FORK, DENY | PROCMGR_AID_SPAWN, DENY | PROCMGR_AID_PATHSPACE,
            DENY | PROCMGR_AID_MEM_PHYS, DENY | PROCMGR_AID_IO, DENY | PROCMGR_AID_INTERRUPT,
            DENY | PROCMGR_AID_SETUID, DENY | PROCMGR_AID_SETGID,
            DENY | PROCMGR_AID_SPAWN_SETUID, DENY | PROCMGR_AID_SPAWN_SETGID,
            PROCMGR_AID_EOL) != EOK) {
        b360_log("safety", "lockdown: procmgr_ability: %s", strerror(errno));
        return -1;
    }
    b360_log("safety", "lockdown: fork, spawn, pathspace, mem_phys, io, interrupt and setuid abilities denied and locked");
    return 0;
}

#else
int b360_sandbox_dash(int uid, int gid) { (void)uid; (void)gid; return -1; }
int b360_sandbox_selftest(const b360_safety *saf, pid_t safety_pid, char *out, size_t cap, int *checks) {
    (void)saf; (void)safety_pid;
    snprintf(out, cap, "sandbox needs QNX");
    *checks = 0;
    return 0;
}
int b360_lockdown_safety(void) { return -1; }
#endif
