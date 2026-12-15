/* Shared state between Bike360 processes.
 *
 *   safety core  (writer of `safety`)   sensor I/O, detector, buzzer commands
 *   supervisor   (writer of `super`)    starts/restarts processes, runs chaos load
 *   dashboard    (writer of `dash`)     phone UI; reads everything, writes only
 *                                        its own heartbeat and chaos requests
 *
 * The safety core never reads anything the dashboard writes, so a crashed,
 * hung or malicious dashboard cannot stall or corrupt the alarm path.
 * `safety` is published with a seqlock; readers copy and retry. */
#ifndef BIKE360_SHM_H
#define BIKE360_SHM_H
#include "detector.h"
#include <stdint.h>
#include <sys/types.h>

#define B360_SHM_NAME "/bike360_state"
/* The safety core's published state lives in its own object: root-owned, mode 0644.
 * Only the safety core maps it writable; everyone else (dashboard included) maps it
 * read-only, so the kernel refuses any write to it from outside the safety core. */
#define B360_SAFETY_NAME "/bike360_safety"
#define B360_MAGIC 0xB1C3600Du
#define B360_LAT_RING 256
/* pulse code offset the safety core sends to /dev/bike360 on every alarm change: _PULSE_CODE_MINAVAIL + this */
#define B360_PULSE_CHANGED 7
#define B360_LATE_BUCKETS 12
/* upper bucket edges in ms; the last bucket is everything above 50 ms */
#define B360_LATE_EDGES {0.05, 0.1, 0.2, 0.5, 1, 2, 3, 5, 10, 20, 50}

typedef struct {
    double t_ms;           /* when the alarm-changing frame finished arriving */
    double latency_us;     /* frame received -> state byte written to the board */
    uint8_t to_state;
    uint8_t under_load;
} b360_latency;

typedef struct {
    uint64_t seq;          /* odd while the safety core is writing */
    pid_t pid;
    double started_ms, heartbeat_ms;
    detector det;
    int link_up;
    uint64_t frames, crc_errors, invalid_frames, link_drops;
    double proc_us_last, proc_us_max, loop_late_max_ms, loop_late_last_ms;
    double loop_late_max_load_ms;  /* worst loop delay while chaos load was running */
    double armed_ms;               /* monotonic clock when the detector loop started (time since boot on QNX) */
    double first_frame_ms;         /* first valid sensor frame after this process started, 0 until then */
    double state_changed_ms;       /* last alarm-state change (for /dev/bike360 wake-up latency) */
    int tick_source;               /* 0 poll() timeout, 1 QNX timer pulse */
    int locked_down;               /* abilities it no longer needs were dropped after start-up */
    int mem_locked;                /* mlockall() succeeded: no page faults on the alarm path */
    int watchdog;                  /* hardware watchdog armed and kicked every tick */
    uint32_t watchdog_kicks;
    int notify_up;                 /* connected to /dev/bike360 for change pulses */
    uint32_t notify_pulses;
    /* every 10 ms tick while chaos load runs: how late it was (histogram, edges in B360_LATE_EDGES) */
    uint32_t load_ticks, load_missed;   /* missed = later than one full tick period */
    uint32_t load_late_hist[B360_LATE_BUCKETS];
    int sched_fifo, priority;
    b360_latency lat[B360_LAT_RING];
    uint32_t lat_count;    /* total recorded; ring index = count % ring */
    char source[96];
} b360_safety;

typedef struct {
    pid_t pid, safety_pid, dash_pid;
    double started_ms;
    uint32_t safety_restarts, dash_restarts, dash_hang_kills;
    double last_dash_restart_ms, last_safety_restart_ms;
    int hog_procs;          /* chaos load processes currently running */
    double hog_until_ms;
    int safety_cpu;         /* -1 when the safety core shares CPUs */
    int dash_budget_pct;    /* 0 when the dashboard has no budget cap */
    int ncpus;
    char partitions[128];   /* e.g. "aps: safety 50%, infotainment 30%" or "none" */
    char os[128];
    pid_t dev_pid;          /* /dev/bike360 resource manager, 0 when not running */
    int dev_clients;        /* open file descriptors on /dev/bike360 */
    uint32_t dev_reads;
    int trace_state;        /* 0 none, 1 recording, 2 ready, -1 failed */
    char trace_path[160];
    /* scheduling mode for A/B runs: 0 full (core isolation + SCHED_FIFO), 1 priority only, 2 neither */
    int mode;
    /* safety-core kill test: when it was killed, how long until the new one was armed / had sensor data */
    uint32_t safety_kills, safety_hang_kills;
    double safety_kill_ms, safety_rearm_ms, safety_sensor_back_ms;
    /* /dev/bike360 push notification: safety core pulse -> resource manager -> client */
    uint32_t dev_pulses, dev_wakes;
    double dev_notify_us_last, dev_notify_us_max;   /* alarm change -> resource manager handled the pulse */
    double dev_wake_us_last, dev_wake_us_max;       /* alarm change -> a select() client read the new state */
    double dev_notify_us_p50, dev_wake_us_p50;      /* medians over the last 128 changes */
} b360_super;

typedef struct {
    pid_t pid;
    double heartbeat_ms, started_ms;
    uint32_t clients;
    /* chaos requests, consumed by the supervisor */
    double hog_request_until_ms;
    uint32_t hog_request_seq;
    uint32_t trace_request_seq;   /* record a kernel trace while the chaos load runs */
    uint32_t safety_kill_seq;     /* SIGKILL the safety core (restart test) */
    uint32_t safety_hang_seq;     /* SIGSTOP the safety core: the supervisor must notice the silence */
    uint32_t hang_all_seq;        /* SIGSTOP the safety core and stop supervising: only the hardware watchdog is left */
    /* dashboard sandbox self-test (it reports on itself; the checks are attempts the kernel must refuse) */
    int sandbox_uid, sandbox_checks, sandbox_refused;
    char sandbox_detail[400];
    uint32_t mode_request_seq;
    int mode_request;
} b360_dash;

typedef struct {
    uint32_t magic, version;
    b360_super super;
    b360_dash dash;
} b360_shared;

b360_shared *b360_shm_open(int create);
/* mode 0: read-only mapping, 1: writable (safety core only), 2: create (supervisor; maps read-only) */
b360_safety *b360_safety_map(int mode);
void b360_safety_unlink(void);

/* sandbox.c: least privilege on QNX (report "not available" elsewhere) */
int b360_sandbox_dash(int uid, int gid);
int b360_sandbox_selftest(const b360_safety *saf, pid_t safety_pid, char *out, size_t cap, int *checks);
int b360_lockdown_safety(void);
double b360_now_ms(void);
/* seqlock helpers */
void b360_safety_begin(b360_safety *s);
void b360_safety_end(b360_safety *s);
void b360_safety_read(const b360_safety *src, b360_safety *out);
#endif
