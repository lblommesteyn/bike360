/* Supervisor: owns shared memory, starts the safety core and dashboard as
 * separate processes, restarts them when they die, kills the dashboard if it
 * stops heartbeating, and runs chaos CPU load on request.
 *
 * On QNX with --aps safety,infotainment, children are launched with
 * `on -X aps=<partition>` so adaptive partitioning guarantees the safety
 * core its CPU budget even when the infotainment partition is saturated. */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "bike360_common.h"
#include "bike360_shm.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_HOGS 32

static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }

static const char *self_path;
static int child_argc;
static char **child_argv;
static char aps_safety[32], aps_info[32];

static pid_t spawn(const char *role, const char *partition) {
    pid_t pid = fork();
    if (pid != 0) return pid;
    char *argv[64];
    int k = 0;
    if (partition && *partition) {
        static char xarg[64];
        snprintf(xarg, sizeof xarg, "aps=%s", partition);
        argv[k++] = "on"; argv[k++] = "-X"; argv[k++] = xarg;
    }
    argv[k++] = (char *)self_path;
    argv[k++] = (char *)role;
    for (int i = 0; i < child_argc && k < 62; ++i) argv[k++] = child_argv[i];
    argv[k] = NULL;
    execvp(argv[0], argv);
    perror("exec");
    _exit(127);
}

static int ncpus(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n < 1 ? 1 : n > MAX_HOGS / 2 ? MAX_HOGS / 2 : (int)n;
}

int b360_super_main(const b360_config *cfg, const char *self, int argc, char **argv) {
    self_path = self; child_argc = argc; child_argv = argv;
    b360_shared *shm = b360_shm_open(1);
    if (!shm) { perror("shm_open"); return 1; }
    b360_super *sp = &shm->super;
    sp->pid = getpid();
    sp->started_ms = b360_now_ms();
    struct utsname u;
    if (uname(&u) == 0) snprintf(sp->os, sizeof sp->os, "%.40s %.40s %.40s", u.sysname, u.release, u.machine);
    if (cfg->aps) {
        const char *comma = strchr(cfg->aps, ',');
        if (comma) {
            snprintf(aps_safety, sizeof aps_safety, "%.*s", (int)(comma - cfg->aps), cfg->aps);
            snprintf(aps_info, sizeof aps_info, "%s", comma + 1);
        }
        snprintf(sp->partitions, sizeof sp->partitions, "aps: %s (safety core), %s (dashboard, load)", aps_safety, aps_info);
    } else {
        snprintf(sp->partitions, sizeof sp->partitions, "none (priority only)");
    }
    sp->ncpus = b360_ncpus();
    sp->safety_cpu = -1;
    if (cfg->isolate) {
        setenv("B360_ISOLATE", "1", 1);   /* children read this before they start work */
        if (b360_isolate_enabled() && b360_pin_others("super") == 0) {
            sp->safety_cpu = b360_safety_cpu();
            snprintf(sp->partitions, sizeof sp->partitions, "cores: safety core alone on CPU %d, everything else on CPU 0-%d",
                     sp->safety_cpu, sp->safety_cpu - 1);
        } else {
            snprintf(sp->partitions, sizeof sp->partitions, "priority only (%s)",
                     b360_isolation_error[0] ? b360_isolation_error : "core isolation needs 2+ CPUs on QNX");
        }
    }
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);

    sp->safety_pid = spawn("safety", aps_safety);
    usleep(100000);
    sp->dash_pid = spawn("dash", aps_info);
    pid_t watcher = -1;
    if (b360_resmgr_available()) {
        sp->dev_pid = spawn("dev", aps_info);
        usleep(50000);
        watcher = spawn("watch", aps_info);   /* prints alarm changes to the console via /dev/bike360 */
    }
    b360_log("super", "supervisor up (pid %d) on %s; safety pid %d, dash pid %d; partitions: %s",
             (int)getpid(), sp->os, (int)sp->safety_pid, (int)sp->dash_pid, sp->partitions);

    pid_t hogs[MAX_HOGS];
    int nhogs = 0;
    uint32_t seen_hog_seq = shm->dash.hog_request_seq;
    uint32_t seen_trace_seq = shm->dash.trace_request_seq;
    pid_t tracer = -1;
    /* kernel traces go next to the event log */
    if (cfg->log_path) {
        const char *slash = strrchr(cfg->log_path, '/');
        int dir = slash ? (int)(slash - cfg->log_path) : 1;
        snprintf(sp->trace_path, sizeof sp->trace_path, "%.*s/storm.kev", dir, slash ? cfg->log_path : ".");
    }
    double dash_started = b360_now_ms();

    while (!stop) {
        usleep(20000);
        double now = b360_now_ms();
        int status;
        pid_t dead;
        while ((dead = waitpid(-1, &status, WNOHANG)) > 0) {
            const char *how = WIFSIGNALED(status) ? strsignal(WTERMSIG(status)) : "exited";
            if (dead == sp->safety_pid) {
                sp->safety_restarts++;
                sp->last_safety_restart_ms = now;
                b360_log("super", "safety core died (%s), restarting", how);
                sp->safety_pid = spawn("safety", aps_safety);
            } else if (dead == sp->dash_pid) {
                sp->dash_restarts++;
                sp->last_dash_restart_ms = now;
                b360_log("super", "dashboard died (%s), restarting; safety core unaffected", how);
                usleep(150000); /* let the port free up */
                sp->dash_pid = spawn("dash", aps_info);
                dash_started = b360_now_ms();
            } else if (sp->dev_pid > 0 && dead == sp->dev_pid) {
                b360_log("super", "/dev/bike360 died (%s), restarting; safety core unaffected", how);
                sp->dev_clients = 0;
                sp->dev_pid = spawn("dev", aps_info);
            } else if (watcher > 0 && dead == watcher) {
                usleep(200000);
                watcher = spawn("watch", aps_info);
            } else if (dead == tracer) {
                tracer = -1;
                int ok = WIFEXITED(status) && WEXITSTATUS(status) == 0 && access(sp->trace_path, R_OK) == 0;
                sp->trace_state = ok ? 2 : -1;
                b360_log("super", "kernel trace %s: %s", ok ? "saved" : "failed", sp->trace_path);
            } else {
                for (int i = 0; i < nhogs; ++i) if (hogs[i] == dead) { hogs[i] = hogs[--nhogs]; break; }
                sp->hog_procs = nhogs;
            }
        }
        /* hung dashboard: no heartbeat for 1.5 s */
        if (sp->dash_pid > 0 && now - dash_started > 2000 && now - shm->dash.heartbeat_ms > 1500) {
            b360_log("super", "dashboard stopped responding, killing it");
            sp->dash_hang_kills++;
            kill(sp->dash_pid, SIGKILL);
            dash_started = now + 1e9; /* wait for waitpid to restart it */
        }
        /* kernel trace: QNX tracelogger in wide mode for 3 s; the dashboard pairs it with a storm */
        uint32_t tseq = __atomic_load_n(&shm->dash.trace_request_seq, __ATOMIC_SEQ_CST);
        if (tseq != seen_trace_seq) {
            seen_trace_seq = tseq;
            if (tracer < 0 && sp->trace_path[0]) {
                unlink(sp->trace_path);
                tracer = fork();
                if (tracer == 0) {
                    execlp("tracelogger", "tracelogger", "-w", "-s", "3", "-f", sp->trace_path, (char *)NULL);
                    _exit(127);
                }
                sp->trace_state = tracer > 0 ? 1 : -1;
                b360_log("super", "recording kernel trace to %s", sp->trace_path);
            }
        }
        /* chaos load */
        uint32_t seq = __atomic_load_n(&shm->dash.hog_request_seq, __ATOMIC_SEQ_CST);
        if (seq != seen_hog_seq) {
            seen_hog_seq = seq;
            sp->hog_until_ms = shm->dash.hog_request_until_ms;
            int want = ncpus() * 2;
            b360_log("super", "chaos: starting %d CPU-burning processes for %.0f s", want - nhogs,
                     (sp->hog_until_ms - now) / 1000.0);
            while (nhogs < want) {
                pid_t h = spawn("hog", aps_info);
                if (h > 0) hogs[nhogs++] = h;
                else break;
            }
            sp->hog_procs = nhogs;
        }
        if (nhogs && now >= sp->hog_until_ms) {
            for (int i = 0; i < nhogs; ++i) kill(hogs[i], SIGKILL);
            b360_log("super", "chaos: load stopped");
            sp->hog_until_ms = 0;
        }
    }
    b360_log("super", "shutting down");
    for (int i = 0; i < nhogs; ++i) kill(hogs[i], SIGKILL);
    kill(sp->dash_pid, SIGTERM);
    kill(sp->safety_pid, SIGTERM);
    while (waitpid(-1, NULL, 0) > 0) { }
    shm_unlink(B360_SHM_NAME);
    return 0;
}

int b360_hog_main(void) {
    volatile double x = 1.0;
    for (;;) x = x * 1.0000001 + 0.000001;
}
