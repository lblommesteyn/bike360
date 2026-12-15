/* Safety core: the only process on the alarm path.
 *
 * Reads D500-format frames from the sensor (serial or TCP bridge), runs the
 * detector, writes the alert state byte back to the board, and publishes a
 * snapshot to shared memory. It opens no network listener for clients, reads
 * nothing written by the dashboard, and uses fixed-size memory only. */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "bike360_common.h"
#include "bike360_shm.h"
#include "lidar_packet.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdlib.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/mman.h>
#include <termios.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#ifdef __QNXNTO__
#include <sys/iomgr.h>
#include <sys/neutrino.h>
#endif

static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }
static uint32_t wdt_kicks;   /* hardware watchdog kicks (see wdt_kick) */

typedef struct {
    uint8_t buf[BIKE360_PACKET_BYTES];
    size_t used;
} framer;

typedef struct {
    const b360_config *cfg;
    b360_shared *shm;
    b360_safety *pub;      /* shared, seqlocked */
    detector det;
    framer fr;
    int fd, listen_fd;
    double retry_at;
    uint64_t frames, crc, invalid, drops;
    double proc_last, proc_max, late_max, late_last, late_max_load;
    FILE *log;
    uint32_t logged_id;
} core;

static speed_t baud_const(int b) {
    switch (b) {
    case 9600: return B9600;
    case 57600: return B57600;
#ifdef B230400
    case 230400: return B230400;
#endif
    default: return B115200;
    }
}

static void link_close(core *c, const char *why) {
    if (c->fd < 0) return;
    close(c->fd);
    c->fd = -1;
    c->fr.used = 0;
    c->drops++;
    c->retry_at = b360_now_ms() + 500;
    b360_log("safety", "sensor link closed: %s", why);
}

static void link_try_open(core *c) {
    if (c->fd >= 0 || !c->cfg->serial_path || b360_now_ms() < c->retry_at) return;
    int fd = open(c->cfg->serial_path, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) { c->retry_at = b360_now_ms() + 1000; return; }
    struct termios t;
    if (tcgetattr(fd, &t) == 0) {
        t.c_iflag = 0; t.c_oflag = 0; t.c_lflag = 0;
        t.c_cflag = CLOCAL | CREAD | CS8;
        t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
        cfsetispeed(&t, baud_const(c->cfg->baud));
        cfsetospeed(&t, baud_const(c->cfg->baud));
        tcsetattr(fd, TCSANOW, &t);
    }
    c->fd = fd;
    b360_log("safety", "sensor serial open: %s @ %d", c->cfg->serial_path, c->cfg->baud);
}

static char state_byte(det_state s) {
    switch (s) {
    case DET_ALERT: return 'A';
    case DET_CAUTION: return 'W';
    case DET_CLEAR: return 'C';
    default: return 'L';
    }
}

static void send_state(core *c) {
    if (c->fd < 0) return;
    char b = state_byte(c->det.state);
    ssize_t w = write(c->fd, &b, 1);
    (void)w; /* failures surface on the read side */
}

static void record_latency(core *c, double frame_ms, det_state to) {
    double us = (b360_now_ms() - frame_ms) * 1000.0;
    b360_safety *p = c->pub;
    uint32_t i = p->lat_count % B360_LAT_RING;
    p->lat[i].t_ms = frame_ms;
    p->lat[i].latency_us = us;
    p->lat[i].to_state = (uint8_t)to;
    p->lat[i].under_load = c->shm->super.hog_procs > 0;
    p->lat_count++;
}

/* Returns 1 if the detector state changed. */
static int feed(core *c, const uint8_t *data, size_t n, double t) {
    int changed = 0;
    for (size_t i = 0; i < n; ++i) {
        uint8_t b = data[i];
        framer *f = &c->fr;
        if (f->used == 0 && b != 0x54) continue;
        if (f->used == 1 && b != 0x2c) { f->used = b == 0x54 ? 1 : 0; continue; }
        f->buf[f->used++] = b;
        if (f->used < BIKE360_PACKET_BYTES) continue;
        double t0 = b360_now_ms();
        bike360_packet p;
        int st = bike360_decode_packet(f->buf, f->used, &p);
        if (st != 0) {
            if (st == -2) c->crc++; else c->invalid++;
            size_t k = 1;
            while (k < f->used && f->buf[k] != 0x54) k++;
            memmove(f->buf, f->buf + k, f->used - k);
            f->used -= k;
            continue;
        }
        f->used = 0;
        if (!c->frames++) {
            b360_safety_begin(c->pub); c->pub->first_frame_ms = t0; b360_safety_end(c->pub);
        }
        double ranges[12];
        int nv = 0, nr = 0;
        for (int k = 0; k < 12; ++k) {
            double a = p.points[k].sensor_angle_deg;
            if (a < 150 || a > 210) continue;
            nr++;
            if (p.points[k].confidence > 0 && p.points[k].distance_mm > 0)
                ranges[nv++] = p.points[k].distance_mm / 1000.0;
        }
        if (!nr) continue;
        double range = -1;
        if (nv) {
            for (int a = 1; a < nv; ++a)
                for (int j = a; j > 0 && ranges[j - 1] > ranges[j]; --j) {
                    double x = ranges[j]; ranges[j] = ranges[j - 1]; ranges[j - 1] = x;
                }
            range = ranges[nv / 2];
        }
        det_state before = c->det.state;
        det_reading_in(&c->det, t, range);
        c->proc_last = (b360_now_ms() - t0) * 1000.0;
        if (c->proc_last > c->proc_max) c->proc_max = c->proc_last;
        if (c->det.state != before) {
            send_state(c);   /* alarm changes go out immediately, before anything else */
            record_latency(c, t, c->det.state);
            changed = 1;
        }
    }
    return changed;
}

static void publish(core *c) {
    b360_safety *p = c->pub;
    b360_safety_begin(p);
    p->heartbeat_ms = b360_now_ms();
    p->det = c->det;
    p->link_up = c->fd >= 0;
    p->frames = c->frames; p->crc_errors = c->crc; p->invalid_frames = c->invalid; p->link_drops = c->drops;
    p->proc_us_last = c->proc_last; p->proc_us_max = c->proc_max;
    p->loop_late_max_ms = c->late_max;
    p->watchdog_kicks = wdt_kicks; p->loop_late_last_ms = c->late_last; p->loop_late_max_load_ms = c->late_max_load;
    b360_safety_end(p);
}

static void log_events(core *c) {
    if (!c->log) {
        static double next_try;
        double now = b360_now_ms();
        if (!c->cfg->log_path || now < next_try) return;
        next_try = now + 1000;
        if (!(c->log = fopen(c->cfg->log_path, "a"))) return;
    }
    for (int i = (int)c->det.events_len - 1; i >= 0; --i) {
        const det_event *e = det_event_at(&c->det, (unsigned)i);
        if (e->id <= c->logged_id) continue;
        fprintf(c->log, "{\"id\":%u,\"end_ms\":%.0f,\"duration_ms\":%.0f,\"min_m\":%.3f,\"peak_mps\":%.2f,\"status\":\"%s\"}\n",
                e->id, e->end_ms, e->end_ms - e->start_ms, e->min_range_m, e->peak_closing_mps,
                e->complete ? "complete" : "interrupted");
        fflush(c->log);
        b360_log("safety", "close pass #%u: min %.2f m, closing %.1f m/s%s", e->id, e->min_range_m,
                 e->peak_closing_mps, e->complete ? "" : " (sensor lost)");
        c->logged_id = e->id;
    }
}

/* The sensor listener and the event log may not be available yet when the safety
 * core starts early in boot (no network stack, data disk not mounted). The core
 * runs anyway and picks them up when they appear. */
static void sensor_listen_try(core *c, double now) {
    static double next_try;
    if (!c->cfg->tcp_port || c->listen_fd >= 0 || now < next_try) return;
    next_try = now + 500;
    int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    if (fd < 0) return;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)c->cfg->tcp_port); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 2)) { close(fd); return; }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    c->listen_fd = fd;
    b360_log("safety", "sensor bridge listener up on tcp %d", c->cfg->tcp_port);
}

/* ---- change pulses to /dev/bike360 ----
 * A low-priority helper thread opens /dev/bike360 (open() is a blocking message to
 * the resource manager, so the safety loop never does it). The safety loop only
 * ever calls MsgSendPulse() on that connection, which never blocks. If the
 * resource manager restarts, the send fails and the helper reconnects. */
#ifdef __QNXNTO__
static volatile int notify_fd = -1, notify_stale = -1;
static core *notify_core;

static void *notify_thread(void *arg) {
    (void)arg;
    for (;;) {
        int st = __atomic_exchange_n(&notify_stale, -1, __ATOMIC_SEQ_CST);
        if (st >= 0) close(st);
        if (__atomic_load_n(&notify_fd, __ATOMIC_SEQ_CST) < 0) {
            int fd = open("/dev/bike360", O_RDONLY);
            if (fd >= 0) __atomic_store_n(&notify_fd, fd, __ATOMIC_SEQ_CST);
        }
        if (notify_core) {
            b360_safety_begin(notify_core->pub);
            notify_core->pub->notify_up = __atomic_load_n(&notify_fd, __ATOMIC_SEQ_CST) >= 0;
            b360_safety_end(notify_core->pub);
        }
        usleep(500000);
    }
    return NULL;
}

static void notify_start(core *c) {
    notify_core = c;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, SCHED_RR);
    struct sched_param sp = {0};
    sp.sched_priority = 10;
    pthread_attr_setschedparam(&a, &sp);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    pthread_create(&t, &a, notify_thread, NULL);
}

static void notify_send(core *c) {
    int fd = __atomic_load_n(&notify_fd, __ATOMIC_SEQ_CST);
    if (fd < 0) return;
    if (MsgSendPulse(fd, 21, _PULSE_CODE_MINAVAIL + B360_PULSE_CHANGED, (int)c->det.state) == -1) {
        __atomic_store_n(&notify_fd, -1, __ATOMIC_SEQ_CST);
        __atomic_store_n(&notify_stale, fd, __ATOMIC_SEQ_CST);
        return;
    }
    b360_safety_begin(c->pub); c->pub->notify_pulses++; b360_safety_end(c->pub);
}
#else
static void notify_start(core *c) { (void)c; }
static void notify_send(core *c) { (void)c; }
#endif

/* ---- hardware watchdog (QEMU iBASE 700) ----
 * The safety core kicks a hardware watchdog on every 10 ms tick. If it ever stops
 * (and the supervisor can't revive it), the timer runs out after 2 s and the
 * machine resets; the boot image re-arms the alarm. The ib700 is two I/O ports:
 * writing a timeout index to 0x443 starts or kicks it, writing 0x441 stops it.
 * I/O privilege (ThreadCtl _NTO_TCTL_IO) is taken before the ability lockdown. */
#ifdef __QNXNTO__
#include <hw/inout.h>
#define WDT_BASE 0x441
#define WDT_2S 14     /* index into the ib700 timeout table: 2 s */
static uintptr_t wdt;
static int wdt_init(void) {
    if (ThreadCtl(_NTO_TCTL_IO, 0) == -1) return -1;
    uintptr_t b = mmap_device_io(3, WDT_BASE);
    if (b == MAP_DEVICE_FAILED) return -1;
    wdt = b;
    out8(wdt + 2, WDT_2S);
    return 0;
}
static inline void wdt_kick(void) { if (wdt) { out8(wdt + 2, WDT_2S); wdt_kicks++; } }
#else
static int wdt_init(void) { return -1; }
static inline void wdt_kick(void) {}
#endif

/* ---- event handlers shared by both loops ---- */
static const double TICK_MS = 10, CMD_EVERY_MS = 100;

static void do_accept(core *c) {
    int s = accept(c->listen_fd, NULL, NULL);
    if (s < 0) return;
    link_close(c, "replaced by new bridge");
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
    c->fd = s;
    b360_log("safety", "sensor bridge connected");
}

static int drain_link(core *c, double now) {
    int changed = 0;
    for (int i = 0; i < 16 && c->fd >= 0; ++i) {
        uint8_t buf[512];
        ssize_t r = read(c->fd, buf, sizeof buf);
        if (r > 0) { changed |= feed(c, buf, (size_t)r, now); if ((size_t)r < sizeof buf) break; continue; }
        if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
            link_close(c, r == 0 ? "end of stream" : strerror(errno));
        break;
    }
    return changed;
}

/* Lateness is measured against a fixed 10 ms grid that never moves. After a stall,
 * every deadline that passed is counted once, with its own lateness, however the
 * kernel queued the pulses; a queued pulse whose deadline is already counted adds
 * nothing. (Re-basing the grid after a stall would hide the delays that follow.) */
static void score_ticks(core *c, double now, double *next_tick, double start) {
    int load = c->shm->super.hog_procs > 0;
    double worst = 0;
    if (*next_tick > now) return;
    if (load) b360_safety_begin(c->pub);
    for (; *next_tick <= now; *next_tick += TICK_MS) {
        double late = now - *next_tick;
        if (late > worst) worst = late;
        if (!load) continue;
        static const double edges[] = B360_LATE_EDGES;
        int b = 0;
        while (b < B360_LATE_BUCKETS - 1 && late > edges[b]) b++;
        c->pub->load_ticks++;
        c->pub->load_late_hist[b]++;
        if (late > TICK_MS) c->pub->load_missed++;
    }
    if (load) b360_safety_end(c->pub);
    c->late_last = worst;
    if (now - start > 2000 && worst > c->late_max) c->late_max = worst;
    if (load && worst > c->late_max_load) c->late_max_load = worst;
}

static int do_tick(core *c, double now, double *next_tick, double start) {
    wdt_kick();
    score_ticks(c, now, next_tick, start);
    det_state before = c->det.state;
    det_tick(&c->det, now);
    int changed = c->det.state != before;
    if (changed) send_state(c);
    publish(c);
    return changed;
}

static void after_events(core *c, int changed, double now, double *next_cmd) {
    if (changed) {
        b360_safety_begin(c->pub); c->pub->state_changed_ms = now; b360_safety_end(c->pub);
        notify_send(c);
        b360_log("safety", "state -> %s", det_state_name(c->det.state));
        publish(c);
        *next_cmd = now + CMD_EVERY_MS;
    }
    if (now >= *next_cmd) { send_state(c); *next_cmd = now + CMD_EVERY_MS; }
    log_events(c);
}

/* Portable loop: poll() with a timeout up to the next 10 ms tick. */
static void poll_loop(core *c, double start) {
    double next_tick = start, next_cmd = start;
    b360_safety_begin(c->pub); c->pub->tick_source = 0; b360_safety_end(c->pub);
    while (!stop) {
        link_try_open(c);
        sensor_listen_try(c, b360_now_ms());
        struct pollfd fds[2];
        int nf = 0, i_listen = -1, i_link = -1;
        if (c->listen_fd >= 0) { fds[nf] = (struct pollfd){c->listen_fd, POLLIN, 0}; i_listen = nf++; }
        if (c->fd >= 0) { fds[nf] = (struct pollfd){c->fd, POLLIN, 0}; i_link = nf++; }
        double now = b360_now_ms();
        int wait = (int)(next_tick - now);
        poll(fds, (nfds_t)nf, wait < 0 ? 0 : wait);
        now = b360_now_ms();
        int changed = 0;
        if (i_listen >= 0 && fds[i_listen].revents) do_accept(c);
        if (i_link >= 0 && fds[i_link].revents && c->fd >= 0) changed |= drain_link(c, now);
        if (now >= next_tick) changed |= do_tick(c, now, &next_tick, start);
        after_events(c, changed, now, &next_cmd);
    }
}

#ifdef __QNXNTO__
/* QNX loop: the safety core is one thread blocked in MsgReceivePulse() on a private
 * channel. A kernel timer delivers a pulse every 10 ms; ionotify() turns "sensor
 * data ready" and "bridge connecting" into pulses on the same channel. Pulses
 * carry the safety core's priority, so the kernel runs it at SCHED_FIFO 40 the
 * moment either happens. */
enum { P_TICK = _PULSE_CODE_MINAVAIL, P_IO };

typedef struct { int fd; struct sigevent ev; int armed; } io_arm;

static int arm(io_arm *a, int fd, int coid, int prio) {
    if (a->fd != fd) {
        if (a->fd >= 0) MsgUnregisterEvent(&a->ev);
        a->fd = fd; a->armed = 0;
        SIGEV_PULSE_INIT(&a->ev, coid, prio, P_IO, fd);
        MsgRegisterEvent(&a->ev, fd);   /* QNX 8: events handed to a server are registered first */
    }
    if (fd < 0 || a->armed) return 0;
    int r = ionotify(fd, _NOTIFY_ACTION_POLLARM, _NOTIFY_COND_INPUT, &a->ev);
    if (r == -1) return -1;
    if (r & _NOTIFY_COND_INPUT) return 2;   /* already readable: handle now, arm again after */
    a->armed = 1;
    return 0;
}

static int pulse_loop(core *c, double start, int prio) {
    if (prio <= 0) prio = 10;
    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = chid == -1 ? -1 : ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent tev;
    SIGEV_PULSE_INIT(&tev, coid, prio, P_TICK, 0);
    timer_t tid;
    if (coid == -1 || timer_create(CLOCK_MONOTONIC, &tev, &tid) == -1) return -1;
    struct itimerspec its = {{0, (long)(TICK_MS * 1e6)}, {0, (long)(TICK_MS * 1e6)}};
    double next_tick = b360_now_ms() + TICK_MS, next_cmd = start;
    if (timer_settime(tid, 0, &its, NULL) == -1) return -1;
    b360_safety_begin(c->pub); c->pub->tick_source = 1; b360_safety_end(c->pub);
    b360_log("safety", "event loop: kernel timer pulse every %.0f ms + ionotify pulses, one MsgReceivePulse() at priority %d", TICK_MS, prio);
    io_arm al = {-1, {0}, 0}, ak = {-1, {0}, 0};
    while (!stop) {
        double now = b360_now_ms();
        int changed = 0;
        /* arm I/O pulses; anything already readable is handled right away */
        for (int guard = 0; guard < 8; ++guard) {
            int ra = arm(&al, c->listen_fd, coid, prio);
            if (ra == 2) { do_accept(c); continue; }
            int rk = arm(&ak, c->fd, coid, prio);
            if (rk == 2) { changed |= drain_link(c, b360_now_ms()); continue; }
            break;
        }
        if (changed) after_events(c, changed, b360_now_ms(), &next_cmd);
        struct _pulse pl;
        if (MsgReceivePulse(chid, &pl, sizeof pl, NULL) == -1) {
            if (errno == EINTR) continue;
            b360_log("safety", "MsgReceivePulse: %s", strerror(errno));
            return -1;
        }
        now = b360_now_ms();
        changed = 0;
        if (pl.code == P_IO) {
            int fd = pl.value.sival_int;
            if (fd == al.fd) { al.armed = 0; if (fd == c->listen_fd) do_accept(c); }
            if (fd == ak.fd) { ak.armed = 0; if (fd == c->fd) changed |= drain_link(c, now); }
        } else if (pl.code == P_TICK) {
            link_try_open(c);
            sensor_listen_try(c, now);
            changed |= do_tick(c, now, &next_tick, start);
        }
        after_events(c, changed, now, &next_cmd);
    }
    return 0;
}
#endif

int b360_safety_main(const b360_config *cfg) {
    static core c;
    memset(&c, 0, sizeof c);
    c.cfg = cfg; c.fd = -1; c.listen_fd = -1;
    c.shm = b360_shm_open(0);
    if (!c.shm) { b360_log("safety", "shared memory not found: start with `bike360 run`"); return 1; }
    c.pub = b360_safety_map(1);
    if (!c.pub) { b360_log("safety", "safety state not found"); return 1; }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    b360_safety_begin(c.pub);
    memset(c.pub->lat, 0, sizeof c.pub->lat);
    c.pub->lat_count = 0;
    c.pub->first_frame_ms = 0;
    c.pub->load_ticks = c.pub->load_missed = 0;
    memset(c.pub->load_late_hist, 0, sizeof c.pub->load_late_hist);
    c.pub->pid = getpid();
    c.pub->started_ms = b360_now_ms();
    c.pub->heartbeat_ms = c.pub->started_ms;   /* same update as the pid: the supervisor never sees a new pid with an old heartbeat */
    /* B360_PRIORITY overrides --priority for A/B runs (0 = ordinary priority, like the load) */
    int prio = getenv("B360_PRIORITY") ? atoi(getenv("B360_PRIORITY")) : cfg->priority;
    c.pub->priority = prio;
    if (b360_pin_safety("safety")) b360_unpin("safety");
    c.pub->sched_fifo = b360_set_priority(prio, "safety") == 0;
    /* Real-time hygiene: lock every page we have and will have into RAM, and touch
     * the stack up front, so the alarm path can never wait on a page fault. */
    c.pub->mem_locked = mlockall(MCL_CURRENT | MCL_FUTURE) == 0;
    {
        volatile char pre[64 * 1024];
        memset((char *)pre, 0, sizeof pre);
    }
    if (c.pub->mem_locked) b360_log("safety", "memory locked (mlockall), stack prefaulted");
    snprintf(c.pub->source, sizeof c.pub->source, "%s", cfg->serial_path ? cfg->serial_path : "tcp bridge");
    b360_safety_end(c.pub);

    if (cfg->tcp_port) b360_log("safety", "waiting for sensor bridge on tcp %d", cfg->tcp_port);
    double start = b360_now_ms();
    det_init(&c.det, cfg->det, start);
    notify_start(&c);
    int wdt_on = cfg->watchdog && wdt_init() == 0;
    if (cfg->watchdog) b360_log("safety", wdt_on ? "hardware watchdog armed: ib700, 2 s, kicked every tick" : "hardware watchdog not available");
    int locked = b360_lockdown_safety() == 0;
    b360_safety_begin(c.pub); c.pub->armed_ms = start; c.pub->locked_down = locked; c.pub->watchdog = wdt_on; b360_safety_end(c.pub);
    b360_log("safety", "safety core up (pid %d), alert < %.2f m, stale %.0f ms", (int)getpid(),
             cfg->det.alert_m, cfg->det.stale_ms);
#ifdef __QNXNTO__
    if (pulse_loop(&c, start, prio) == 0) goto done;
    b360_log("safety", "timer pulses unavailable, falling back to poll()");
#endif
    poll_loop(&c, start);
#ifdef __QNXNTO__
done:
#endif
    if (c.fd >= 0) close(c.fd);
    if (c.log) fclose(c.log);
    return 0;
}
