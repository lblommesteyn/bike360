/* QNX-specific isolation for the mixed-criticality split.
 *
 *  - Core isolation: the safety core runs alone on the last CPU; the dashboard,
 *    the supervisor and any load are confined to the other CPUs (thread runmask).
 *  - Budget cap: the dashboard runs under SCHED_SPORADIC, so a runaway dashboard
 *    gets at most its budget per period at normal priority and then drops to
 *    background priority until the budget replenishes.
 *
 * QNX 8.0 ships without adaptive partitioning; these two kernel features give an
 * enforced boundary instead of a priority-only one. On other systems every call
 * reports "not available" and the system runs priority-only. */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "bike360_common.h"
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#ifdef __QNXNTO__
#include <sys/neutrino.h>
#include <sys/syspage.h>
#endif

char b360_isolation_error[96];

int b360_ncpus(void) {
#ifdef __QNXNTO__
    return _syspage_ptr->num_cpu;
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n < 1 ? 1 : (int)n;
#endif
}

int b360_isolate_enabled(void) {
    const char *e = getenv("B360_ISOLATE");
    return e && *e == '1' && b360_ncpus() >= 2;
}

int b360_safety_cpu(void) { return b360_ncpus() - 1; }

/* Pin the calling thread (and threads/processes it creates) to CPUs in mask. */
static int pin(unsigned mask, const char *who) {
#ifdef __QNXNTO__
    /* layout from the ThreadCtl docs: int size; unsigned run[size]; unsigned inherit[size] */
    int sz = RMSK_SIZE(b360_ncpus());
    int buf[1 + 2 * 8];
    if (sz > 8) sz = 8;
    memset(buf, 0, sizeof buf);
    buf[0] = sz;
    unsigned *run = (unsigned *)(buf + 1), *inherit = run + sz;
    run[0] = mask; inherit[0] = mask;
    if (ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf) == -1) {
        int e1 = errno;
        /* fallback: this thread only (children re-pin themselves at startup anyway) */
        if (ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)mask) == -1) {
            snprintf(b360_isolation_error, sizeof b360_isolation_error, "runmask: %s / %s", strerror(e1), strerror(errno));
            b360_log(who, "runmask 0x%x not applied: %s", mask, b360_isolation_error);
            return -1;
        }
    }
    b360_log(who, "pinned to CPU mask 0x%x", mask);
    return 0;
#else
    (void)mask; (void)who;
    return -1;
#endif
}

int b360_pin_safety(const char *who) {
    if (!b360_isolate_enabled()) return -1;
    return pin(1u << b360_safety_cpu(), who);
}

/* QNX 8 only accepts runmasks that match a scheduler cluster; by default that is
 * each single CPU or all of them. So everything that is not the safety core is
 * pinned to one of the remaining CPUs, spread by pid. */
int b360_pin_others(const char *who) {
    if (!b360_isolate_enabled()) return -1;
    int n = b360_safety_cpu();   /* CPUs 0 .. n-1 are for everything else */
    int cpu = strcmp(who, "hog") == 0 ? (int)(getpid() % n) : 0;
    return pin(1u << cpu, who);
}

/* Isolation switched off at runtime (A/B runs): undo the CPU mask inherited from
 * the supervisor so this process may run on any CPU, like an ordinary system. */
int b360_unpin(const char *who) {
    const char *e = getenv("B360_ISOLATE");
    if (!e || *e != '0' || b360_ncpus() < 2) return -1;
    return pin((1u << b360_ncpus()) - 1, who);
}

int b360_set_sporadic(int prio, int low_prio, int budget_ms, int period_ms, const char *who) {
#if defined(__QNXNTO__) && defined(SCHED_SPORADIC)
    struct sched_param p;
    memset(&p, 0, sizeof p);
    p.sched_priority = prio;
    p.sched_ss_low_priority = low_prio;
    p.sched_ss_max_repl = 8;
    p.sched_ss_repl_period.tv_sec = period_ms / 1000;
    p.sched_ss_repl_period.tv_nsec = (long)(period_ms % 1000) * 1000000L;
    p.sched_ss_init_budget.tv_sec = budget_ms / 1000;
    p.sched_ss_init_budget.tv_nsec = (long)(budget_ms % 1000) * 1000000L;
    int err = pthread_setschedparam(pthread_self(), SCHED_SPORADIC, &p);
    if (err) { b360_log(who, "SCHED_SPORADIC not applied: %s", strerror(err)); return -1; }
    b360_log(who, "SCHED_SPORADIC: priority %d for %d ms every %d ms, then %d", prio, budget_ms, period_ms, low_prio);
    return 0;
#else
    (void)prio; (void)low_prio; (void)budget_ms; (void)period_ms; (void)who;
    return -1;
#endif
}
