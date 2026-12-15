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
#include <termios.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }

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
    p->loop_late_max_ms = c->late_max; p->loop_late_last_ms = c->late_last; p->loop_late_max_load_ms = c->late_max_load;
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

int b360_safety_main(const b360_config *cfg) {
    static core c;
    memset(&c, 0, sizeof c);
    c.cfg = cfg; c.fd = -1; c.listen_fd = -1;
    c.shm = b360_shm_open(0);
    if (!c.shm) { b360_log("safety", "shared memory not found: start with `bike360 run`"); return 1; }
    c.pub = &c.shm->safety;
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
    /* B360_PRIORITY overrides --priority for A/B runs (0 = ordinary priority, like the load) */
    int prio = getenv("B360_PRIORITY") ? atoi(getenv("B360_PRIORITY")) : cfg->priority;
    c.pub->priority = prio;
    if (b360_pin_safety("safety")) b360_unpin("safety");
    c.pub->sched_fifo = b360_set_priority(prio, "safety") == 0;
    snprintf(c.pub->source, sizeof c.pub->source, "%s", cfg->serial_path ? cfg->serial_path : "tcp bridge");
    b360_safety_end(c.pub);

    if (cfg->tcp_port) b360_log("safety", "waiting for sensor bridge on tcp %d", cfg->tcp_port);
    double start = b360_now_ms();
    det_init(&c.det, cfg->det, start);
    b360_safety_begin(c.pub); c.pub->armed_ms = start; b360_safety_end(c.pub);
    b360_log("safety", "safety core up (pid %d), alert < %.2f m, stale %.0f ms", (int)getpid(),
             cfg->det.alert_m, cfg->det.stale_ms);

    const double tick = 10, cmd_every = 100;
    double next_tick = start, next_cmd = start;
    while (!stop) {
        link_try_open(&c);
        sensor_listen_try(&c, b360_now_ms());
        struct pollfd fds[2];
        int nf = 0, i_listen = -1, i_link = -1;
        if (c.listen_fd >= 0) { fds[nf] = (struct pollfd){c.listen_fd, POLLIN, 0}; i_listen = nf++; }
        if (c.fd >= 0) { fds[nf] = (struct pollfd){c.fd, POLLIN, 0}; i_link = nf++; }
        double now = b360_now_ms();
        int wait = (int)(next_tick - now);
        if (wait < 0) wait = 0;
        poll(fds, (nfds_t)nf, wait);
        now = b360_now_ms();
        int changed = 0;
        if (i_listen >= 0 && fds[i_listen].revents) {
            int s = accept(c.listen_fd, NULL, NULL);
            if (s >= 0) {
                link_close(&c, "replaced by new bridge");
                fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
                c.fd = s;
                b360_log("safety", "sensor bridge connected");
            }
        }
        if (i_link >= 0 && fds[i_link].revents) {
            uint8_t buf[512];
            ssize_t r = read(c.fd, buf, sizeof buf);
            if (r > 0) changed = feed(&c, buf, (size_t)r, now);
            else if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
                link_close(&c, r == 0 ? "end of stream" : strerror(errno));
        }
        if (now >= next_tick) {
            c.late_last = now - next_tick;
            if (now - start > 2000 && c.late_last > c.late_max) c.late_max = c.late_last;
            if (c.shm->super.hog_procs > 0) {
                if (c.late_last > c.late_max_load) c.late_max_load = c.late_last;
                static const double edges[] = B360_LATE_EDGES;
                int b = 0;
                while (b < B360_LATE_BUCKETS - 1 && c.late_last > edges[b]) b++;
                b360_safety_begin(c.pub);
                c.pub->load_ticks++;
                c.pub->load_late_hist[b]++;
                if (c.late_last > tick) c.pub->load_missed++;
                b360_safety_end(c.pub);
            }
            det_state before = c.det.state;
            det_tick(&c.det, now);
            if (c.det.state != before) { send_state(&c); changed = 1; }
            next_tick += tick;
            if (next_tick < now) next_tick = now + tick;
            publish(&c);
        }
        if (changed) {
            b360_log("safety", "state -> %s", det_state_name(c.det.state));
            publish(&c);
            next_cmd = now + cmd_every;
        }
        if (now >= next_cmd) { send_state(&c); next_cmd = now + cmd_every; }
        log_events(&c);
    }
    if (c.fd >= 0) close(c.fd);
    if (c.log) fclose(c.log);
    return 0;
}
