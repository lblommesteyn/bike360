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
#include <fcntl.h>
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
static void on_child(int s) { (void)s; }   /* only to cut the poll sleep short */

static const char *mode_names[] = {"full", "priority", "none"};

/* A/B modes reach the children through the environment, read at their startup. */
static void apply_mode(b360_super *sp, int mode, int isolate_cfg) {
    sp->mode = mode;
    if (mode == 0) {
        setenv("B360_ISOLATE", isolate_cfg ? "1" : "0", 1);
        unsetenv("B360_PRIORITY");
    } else {
        setenv("B360_ISOLATE", "0", 1);
        if (mode == 2) setenv("B360_PRIORITY", "0", 1); else unsetenv("B360_PRIORITY");
    }
}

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
    const b360_safety *saf = b360_safety_map(2);
    if (!saf) { perror("safety shm"); return 1; }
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
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_child;          /* no SA_RESTART: a dead child ends usleep early */
    sigaction(SIGCHLD, &sa, NULL);
    char base_partitions[128];
    snprintf(base_partitions, sizeof base_partitions, "%s", sp->partitions);
    int base_safety_cpu = sp->safety_cpu;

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
    uint32_t seen_kill_seq = shm->dash.safety_kill_seq;
    uint32_t seen_hang_seq = shm->dash.safety_hang_seq, seen_hangall_seq = shm->dash.hang_all_seq;
    uint32_t seen_mode_seq = shm->dash.mode_request_seq;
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
        /* safety-core kill test: measure kill -> new core armed, and kill -> first sensor frame */
        if (sp->safety_kill_ms > 0) {
            b360_safety snap;
            b360_safety_read(saf, &snap);
            if (snap.pid == sp->safety_pid && snap.armed_ms > sp->safety_kill_ms) {
                if (sp->safety_rearm_ms == 0) {
                    sp->safety_rearm_ms = snap.armed_ms - sp->safety_kill_ms;
                    b360_log("super", "safety core re-armed %.1f ms after kill", sp->safety_rearm_ms);
                }
                if (sp->safety_sensor_back_ms == 0 && snap.first_frame_ms > sp->safety_kill_ms)
                    sp->safety_sensor_back_ms = snap.first_frame_ms - sp->safety_kill_ms;
            }
        }
        uint32_t kseq = __atomic_load_n(&shm->dash.safety_kill_seq, __ATOMIC_SEQ_CST);
        if (kseq != seen_kill_seq) {
            seen_kill_seq = kseq;
            sp->safety_rearm_ms = sp->safety_sensor_back_ms = 0;
            sp->safety_kill_ms = b360_now_ms();
            sp->safety_kills++;
            b360_log("super", "chaos: killing the safety core (SIGKILL)");
            kill(sp->safety_pid, SIGKILL);
        }
        /* a hung safety core (alive but silent) is killed and replaced */
        {
            b360_safety hb;
            b360_safety_read(saf, &hb);
            if (hb.pid == sp->safety_pid && hb.heartbeat_ms > 0 && now - hb.started_ms > 500 && now - hb.heartbeat_ms > 300 && now - sp->started_ms > 3000) {
                b360_log("super", "safety core silent for %.0f ms: killing and replacing it", now - hb.heartbeat_ms);
                sp->safety_hang_kills++;
                kill(sp->safety_pid, SIGKILL);
                kill(sp->safety_pid, SIGCONT);
            }
        }
        uint32_t hseq = __atomic_load_n(&shm->dash.safety_hang_seq, __ATOMIC_SEQ_CST);
        if (hseq != seen_hang_seq) {
            seen_hang_seq = hseq;
            sp->safety_rearm_ms = sp->safety_sensor_back_ms = 0;
            sp->safety_kill_ms = b360_now_ms();
            b360_log("super", "chaos: freezing the safety core (SIGSTOP)");
            kill(sp->safety_pid, SIGSTOP);
        }
        uint32_t aseq = __atomic_load_n(&shm->dash.hang_all_seq, __ATOMIC_SEQ_CST);
        if (aseq != seen_hangall_seq) {
            seen_hangall_seq = aseq;
            b360_safety w;
            b360_safety_read(saf, &w);
            b360_log("super", "chaos: freezing the safety core (pid %d, %u watchdog kicks so far) AND this supervisor; only the hardware watchdog can recover",
                     (int)sp->safety_pid, w.watchdog_kicks);
            kill(sp->safety_pid, SIGSTOP);
            sleep(30);   /* the watchdog resets the machine long before this returns */
        }
        uint32_t mseq = __atomic_load_n(&shm->dash.mode_request_seq, __ATOMIC_SEQ_CST);
        if (mseq != seen_mode_seq) {
            seen_mode_seq = mseq;
            int m = shm->dash.mode_request;
            if (m < 0 || m > 2) m = 0;
            apply_mode(sp, m, cfg->isolate);
            if (m == 0) {
                sp->safety_cpu = base_safety_cpu;
                snprintf(sp->partitions, sizeof sp->partitions, "%s", base_partitions);
            } else {
                sp->safety_cpu = -1;
                snprintf(sp->partitions, sizeof sp->partitions, m == 1 ? "A/B run: no core isolation, safety core SCHED_FIFO %d"
                         : "A/B run: no core isolation, safety core at ordinary priority", cfg->priority);
            }
            b360_log("super", "mode -> %s; restarting the safety core with it", mode_names[m]);
            kill(sp->safety_pid, SIGKILL);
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
        /* QNX system log: every process also logs to slog2 (buffer set "bike360").
         * Save `slog2info -b bike360` next to the event log every 15 s so the
         * dashboard can serve it at /slog2.txt. */
        static double next_slog;
        if (sp->trace_path[0] && now >= next_slog && now - sp->started_ms > 8000) {
            next_slog = now + 15000;
            pid_t lp = fork();
            if (lp == 0) {
                char out[200];
                const char *slash = strrchr(sp->trace_path, '/');
                snprintf(out, sizeof out, "%.*s/slog2.txt", (int)(slash ? slash - sp->trace_path : 1), slash ? sp->trace_path : ".");
                int fd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
                execlp("slog2info", "slog2info", "-b", "bike360", (char *)NULL);
                _exit(127);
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
    b360_safety_unlink();
    return 0;
}

int b360_hog_main(void) {
    volatile double x = 1.0;
    for (;;) x = x * 1.0000001 + 0.000001;
}
