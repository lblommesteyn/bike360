/* bike360d: rear close-pass monitor.
 *
 * One poll() loop, no threads, fixed-size buffers. It reads D500-format
 * 47-byte lidar frames from a serial port (the Arduino sonar sends the same
 * frames) or from a TCP bridge, runs the detector, sends the alert state back
 * to the sensor board, and serves a phone dashboard over HTTP with a
 * server-sent event stream. A slow phone is disconnected rather than allowed
 * to stall the loop. Builds on QNX Neutrino 8 (qcc) and on macOS/Linux. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#define _QNX_SOURCE
#include "detector.h"
#include "lidar_packet.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define MAX_CLIENTS 16
#define CLIENT_OUT 32768
#define CLIENT_IN 2048
#define STATE_JSON 8192

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static volatile sig_atomic_t stop_requested;
static void on_signal(int sig) { (void)sig; stop_requested = 1; }

static void logf_(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char line[512];
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(stderr, "[%10.3f] %s\n", now_ms() / 1000.0, line);
}

/* ---------- frame parser (D500 standard frames, resyncs on bad bytes) ---------- */
typedef struct {
    uint8_t buf[BIKE360_PACKET_BYTES];
    size_t used;
    uint64_t frames, crc_errors, invalid, discarded;
} framer;

static void framer_feed(framer *f, const uint8_t *data, size_t n, detector *det, double t,
                        double *proc_us_max, double *proc_us_last) {
    for (size_t i = 0; i < n; ++i) {
        uint8_t b = data[i];
        if (f->used == 0 && b != 0x54) { f->discarded++; continue; }
        if (f->used == 1 && b != 0x2c) {
            f->discarded++;
            f->used = b == 0x54 ? 1 : 0;
            continue;
        }
        f->buf[f->used++] = b;
        if (f->used < BIKE360_PACKET_BYTES) continue;
        double t0 = now_ms();
        bike360_packet p;
        int status = bike360_decode_packet(f->buf, f->used, &p);
        if (status == 0) {
            f->frames++;
            f->used = 0;
            /* Rear sector only: median of valid points within 150..210 degrees. */
            double ranges[12];
            int n_valid = 0, n_rear = 0;
            for (int k = 0; k < 12; ++k) {
                double a = p.points[k].sensor_angle_deg;
                if (a < 150 || a > 210) continue;
                n_rear++;
                if (p.points[k].confidence > 0 && p.points[k].distance_mm > 0)
                    ranges[n_valid++] = p.points[k].distance_mm / 1000.0;
            }
            if (n_rear == 0) continue;
            double range = -1;
            if (n_valid > 0) {
                for (int a = 1; a < n_valid; ++a)
                    for (int b2 = a; b2 > 0 && ranges[b2 - 1] > ranges[b2]; --b2) {
                        double tmp = ranges[b2]; ranges[b2] = ranges[b2 - 1]; ranges[b2 - 1] = tmp;
                    }
                range = ranges[n_valid / 2];
            }
            det_reading_in(det, t, range);
            double us = (now_ms() - t0) * 1000.0;
            *proc_us_last = us;
            if (us > *proc_us_max) *proc_us_max = us;
        } else {
            if (status == -2) f->crc_errors++; else f->invalid++;
            /* Resync: look for another header inside the rejected bytes. */
            size_t k = 1;
            while (k < f->used && f->buf[k] != 0x54) k++;
            f->discarded += k;
            memmove(f->buf, f->buf + k, f->used - k);
            f->used -= k;
        }
    }
}

/* ---------- sensor source: serial device or TCP bridge ---------- */
typedef struct {
    const char *serial_path;
    int baud;
    int tcp_port;
    int listen_fd;
    int fd;
    double retry_at;
    uint64_t connects, disconnects;
    char out_state;
} source;

static speed_t baud_const(int baud) {
    switch (baud) {
    case 9600: return B9600;
    case 57600: return B57600;
    case 115200: return B115200;
#ifdef B230400
    case 230400: return B230400;
#endif
    }
    return B115200;
}

static int set_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    return fl < 0 ? -1 : fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static void source_close(source *s, const char *why) {
    if (s->fd < 0) return;
    close(s->fd);
    s->fd = -1;
    s->disconnects++;
    s->retry_at = now_ms() + 500;
    logf_("sensor link closed: %s", why);
}

static void source_try_open(source *s) {
    if (s->fd >= 0 || !s->serial_path || now_ms() < s->retry_at) return;
    int fd = open(s->serial_path, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) { s->retry_at = now_ms() + 1000; return; }
    struct termios t;
    if (tcgetattr(fd, &t) == 0) {
        t.c_iflag = 0; t.c_oflag = 0; t.c_lflag = 0;
        t.c_cflag = CLOCAL | CREAD | CS8;
        t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
        cfsetispeed(&t, baud_const(s->baud));
        cfsetospeed(&t, baud_const(s->baud));
        tcsetattr(fd, TCSANOW, &t);
    }
    s->fd = fd;
    s->connects++;
    logf_("sensor serial open: %s @ %d", s->serial_path, s->baud);
}

static int listen_on(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 8) || set_nonblock(fd)) {
        close(fd);
        return -1;
    }
    return fd;
}

/* ---------- HTTP / SSE clients ---------- */
typedef struct {
    int fd;
    int sse;
    char in[CLIENT_IN];
    size_t in_len;
    char out[CLIENT_OUT];
    size_t out_len;
    const char *ext;       /* static body streamed after out (the page) */
    size_t ext_len, ext_off;
    int close_after_flush;
} client;

static client clients[MAX_CLIENTS];
static char *page;
static size_t page_len;
static uint64_t clients_dropped_slow;

static void client_close(client *c) {
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
}

static int client_queue(client *c, const char *data, size_t n) {
    if (c->out_len + n > CLIENT_OUT) {
        clients_dropped_slow++;
        client_close(c); /* never let a slow phone back up the monitor */
        return -1;
    }
    memcpy(c->out + c->out_len, data, n);
    c->out_len += n;
    return 0;
}

static void client_flush(client *c) {
    while (c->fd >= 0 && c->out_len) {
        ssize_t w = send(c->fd, c->out, c->out_len, 0);
        if (w < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
            client_close(c);
            return;
        }
        memmove(c->out, c->out + w, c->out_len - (size_t)w);
        c->out_len -= (size_t)w;
    }
    while (c->fd >= 0 && !c->out_len && c->ext_off < c->ext_len) {
        ssize_t w = send(c->fd, c->ext + c->ext_off, c->ext_len - c->ext_off, 0);
        if (w < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
            client_close(c);
            return;
        }
        c->ext_off += (size_t)w;
    }
    if (c->fd >= 0 && !c->out_len && c->ext_off >= c->ext_len && c->close_after_flush) client_close(c);
}

/* ---------- state JSON ---------- */
typedef struct {
    detector det;
    framer fr;
    source src;
    double start_ms, proc_us_max, proc_us_last, loop_late_max_ms;
    char os[128];
    FILE *log;
} app;

static int json_num(char *o, size_t cap, double v) {
    return v < 0 ? snprintf(o, cap, "null") : snprintf(o, cap, "%.3f", v);
}

static size_t state_json(app *a, char *o, size_t cap) {
    double t = now_ms();
    const detector *d = &a->det;
    size_t n = 0;
#define PUT(...) do { int w_ = snprintf(o + n, cap - n, __VA_ARGS__); if (w_ < 0 || (size_t)w_ >= cap - n) return 0; n += (size_t)w_; } while (0)
    PUT("{\"state\":\"%s\",\"range_m\":", det_state_name(d->state));
    n += (size_t)json_num(o + n, cap - n, d->state == DET_SENSOR_LOST ? -1 : d->range_m);
    PUT(",\"closing_mps\":%.2f,\"age_ms\":", d->closing_mps);
    if (d->readings) PUT("%.0f", t - d->last_reading_ms); else PUT("null");
    PUT(",\"alert_m\":%.2f,\"caution_m\":%.2f,\"uptime_s\":%.1f,\"os\":\"%s\",",
        d->cfg.alert_m, d->cfg.caution_m, (t - a->start_ms) / 1000.0, a->os);
    PUT("\"link\":%s,\"readings\":%llu,\"no_echo\":%llu,\"frames\":%llu,\"crc_errors\":%llu,"
        "\"invalid_frames\":%llu,\"lost_count\":%llu,\"link_drops\":%llu,\"proc_us_last\":%.1f,"
        "\"proc_us_max\":%.1f,\"loop_late_max_ms\":%.2f,\"slow_clients_dropped\":%llu,\"events\":[",
        a->src.fd >= 0 ? "true" : "false",
        (unsigned long long)d->readings, (unsigned long long)d->no_echo,
        (unsigned long long)a->fr.frames, (unsigned long long)a->fr.crc_errors,
        (unsigned long long)a->fr.invalid, (unsigned long long)d->lost_count,
        (unsigned long long)a->src.disconnects, a->proc_us_last, a->proc_us_max,
        a->loop_late_max_ms, (unsigned long long)clients_dropped_slow);
    int first = 1;
    if (d->in_event) {
        PUT("{\"id\":%u,\"ago_s\":%.1f,\"duration_ms\":%.0f,\"min_m\":%.3f,\"peak_mps\":%.2f,\"status\":\"active\"}",
            d->current.id, (t - d->current.start_ms) / 1000.0, t - d->current.start_ms,
            d->current.min_range_m, d->current.peak_closing_mps);
        first = 0;
    }
    for (unsigned i = 0; i < 8; ++i) {
        const det_event *e = det_event_at(d, i);
        if (!e) break;
        PUT("%s{\"id\":%u,\"ago_s\":%.1f,\"duration_ms\":%.0f,\"min_m\":%.3f,\"peak_mps\":%.2f,\"status\":\"%s\"}",
            first ? "" : ",", e->id, (t - e->start_ms) / 1000.0, e->end_ms - e->start_ms,
            e->min_range_m, e->peak_closing_mps, e->complete ? "complete" : "interrupted");
        first = 0;
    }
    PUT("],\"history\":[");
    first = 1;
    for (unsigned i = 0; i < d->history_len; ++i) {
        const det_reading *r = det_history_at(d, i);
        if (t - r->t_ms > 5000) continue;
        PUT("%s[%.0f,", first ? "" : ",", r->t_ms - t);
        n += (size_t)json_num(o + n, cap - n, r->range_m);
        PUT("]");
        first = 0;
    }
    PUT("]}");
#undef PUT
    return n;
}

static void handle_request(app *a, client *c) {
    char *end = strstr(c->in, "\r\n\r\n");
    if (!end) {
        if (c->in_len >= CLIENT_IN - 1) client_close(c);
        return;
    }
    char method[8] = {0}, path[128] = {0};
    sscanf(c->in, "%7s %127s", method, path);
    c->in_len = 0;
    char hdr[256], body[STATE_JSON];
    if (!strcmp(path, "/") || !strcmp(path, "/index.html")) {
        int h = snprintf(hdr, sizeof hdr,
            "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %zu\r\n"
            "Cache-Control: no-store\r\nConnection: close\r\n\r\n", page_len);
        if (client_queue(c, hdr, (size_t)h) == 0) {
            c->ext = page; c->ext_len = page_len; c->ext_off = 0;
            c->close_after_flush = 1;
        }
    } else if (!strcmp(path, "/state")) {
        size_t n = state_json(a, body, sizeof body);
        int h = snprintf(hdr, sizeof hdr,
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n"
            "Access-Control-Allow-Origin: *\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", n);
        if (client_queue(c, hdr, (size_t)h) == 0 && client_queue(c, body, n) == 0)
            c->close_after_flush = 1;
    } else if (!strcmp(path, "/events")) {
        const char *h = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
                        "Access-Control-Allow-Origin: *\r\nConnection: keep-alive\r\n\r\nretry: 1000\n\n";
        if (client_queue(c, h, strlen(h)) == 0) c->sse = 1;
    } else {
        const char *h = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        if (client_queue(c, h, strlen(h)) == 0) c->close_after_flush = 1;
    }
    client_flush(c);
}

static void broadcast(app *a) {
    char body[STATE_JSON + 16];
    memcpy(body, "data: ", 6);
    size_t n = state_json(a, body + 6, STATE_JSON);
    if (!n) return;
    memcpy(body + 6 + n, "\n\n", 2);
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        client *c = &clients[i];
        if (c->fd < 0 || !c->sse) continue;
        if (client_queue(c, body, n + 8) == 0) client_flush(c);
    }
}

static char state_byte(det_state s) {
    switch (s) {
    case DET_ALERT: return 'A';
    case DET_CAUTION: return 'W';
    case DET_CLEAR: return 'C';
    default: return 'L';
    }
}

static void log_events(app *a, uint32_t *logged_id) {
    if (!a->log) return;
    for (int i = (int)a->det.events_len - 1; i >= 0; --i) {
        const det_event *e = det_event_at(&a->det, (unsigned)i);
        if (e->id <= *logged_id) continue;
        fprintf(a->log, "{\"id\":%u,\"start_s\":%.3f,\"duration_ms\":%.0f,\"min_m\":%.3f,\"peak_mps\":%.2f,\"status\":\"%s\"}\n",
                e->id, (e->start_ms - a->start_ms) / 1000.0, e->end_ms - e->start_ms, e->min_range_m,
                e->peak_closing_mps, e->complete ? "complete" : "interrupted");
        fflush(a->log);
        logf_("close pass #%u: min %.2f m, peak closing %.1f m/s, %.0f ms%s", e->id, e->min_range_m,
              e->peak_closing_mps, e->end_ms - e->start_ms, e->complete ? "" : " (interrupted)");
        *logged_id = e->id;
    }
}

static int load_page(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    page = malloc((size_t)len + 1);
    if (!page || fread(page, 1, (size_t)len, f) != (size_t)len) { fclose(f); return -1; }
    fclose(f);
    page_len = (size_t)len;
    return 0;
}

static void usage(const char *argv0) {
    fprintf(stderr,
        "usage: %s (--serial DEV [--baud N] | --tcp PORT) [--http PORT] [--web index.html]\n"
        "          [--alert-m M] [--caution-m M] [--stale-ms MS] [--log events.jsonl] [--priority N]\n", argv0);
}

int main(int argc, char **argv) {
    static app a;
    det_config cfg = det_default_config();
    const char *web = "web/index.html", *log_path = NULL;
    int http_port = 8080, priority = 0;
    a.src.fd = -1; a.src.listen_fd = -1; a.src.baud = 115200;
    for (int i = 1; i < argc; i += 2) {
        const char *k = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) { usage(argv[0]); return 2; }
        if (!strcmp(k, "--serial")) a.src.serial_path = v;
        else if (!strcmp(k, "--baud")) a.src.baud = atoi(v);
        else if (!strcmp(k, "--tcp")) a.src.tcp_port = atoi(v);
        else if (!strcmp(k, "--http")) http_port = atoi(v);
        else if (!strcmp(k, "--web")) web = v;
        else if (!strcmp(k, "--alert-m")) cfg.alert_m = atof(v);
        else if (!strcmp(k, "--caution-m")) cfg.caution_m = atof(v);
        else if (!strcmp(k, "--stale-ms")) cfg.stale_ms = atof(v);
        else if (!strcmp(k, "--log")) log_path = v;
        else if (!strcmp(k, "--priority")) priority = atoi(v);
        else { usage(argv[0]); return 2; }
    }
    if (!a.src.serial_path == !a.src.tcp_port) { usage(argv[0]); return 2; }
    if (load_page(web)) { fprintf(stderr, "cannot read %s\n", web); return 1; }
    if (log_path && !(a.log = fopen(log_path, "a"))) { perror(log_path); return 1; }

    struct utsname u;
    if (uname(&u) == 0) snprintf(a.os, sizeof a.os, "%s %s (%s)", u.sysname, u.release, u.machine);

    if (priority > 0) {
        struct sched_param sp = {0};
        sp.sched_priority = priority;
        int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
        if (err) logf_("could not set SCHED_FIFO priority %d: %s", priority, strerror(err));
        else logf_("running SCHED_FIFO priority %d", priority);
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    int http_fd = listen_on(http_port);
    if (http_fd < 0) { perror("http listen"); return 1; }
    if (a.src.tcp_port) {
        a.src.listen_fd = listen_on(a.src.tcp_port);
        if (a.src.listen_fd < 0) { perror("sensor listen"); return 1; }
        logf_("waiting for sensor bridge on tcp port %d", a.src.tcp_port);
    }
    for (int i = 0; i < MAX_CLIENTS; ++i) clients[i].fd = -1;

    a.start_ms = now_ms();
    det_init(&a.det, cfg, a.start_ms);
    logf_("bike360d on %s, dashboard on port %d, alert < %.2f m, caution < %.2f m, stale %.0f ms",
          a.os, http_port, cfg.alert_m, cfg.caution_m, cfg.stale_ms);

    const double tick_ms = 20, push_ms = 100, cmd_ms = 100;
    double next_tick = a.start_ms, next_push = a.start_ms, next_cmd = a.start_ms;
    det_state last_state = a.det.state;
    uint32_t logged_id = 0;

    while (!stop_requested) {
        source_try_open(&a.src);
        struct pollfd fds[3 + MAX_CLIENTS];
        int map[3 + MAX_CLIENTS], nf = 0;
        fds[nf] = (struct pollfd){http_fd, POLLIN, 0}; map[nf++] = -1;
        if (a.src.listen_fd >= 0) { fds[nf] = (struct pollfd){a.src.listen_fd, POLLIN, 0}; map[nf++] = -2; }
        if (a.src.fd >= 0) { fds[nf] = (struct pollfd){a.src.fd, POLLIN, 0}; map[nf++] = -3; }
        for (int i = 0; i < MAX_CLIENTS; ++i) {
            if (clients[i].fd < 0) continue;
            fds[nf] = (struct pollfd){clients[i].fd, (short)(POLLIN | (clients[i].out_len || clients[i].ext_off < clients[i].ext_len ? POLLOUT : 0)), 0};
            map[nf++] = i;
        }
        double t = now_ms();
        int wait = (int)(next_tick - t);
        if (wait < 0) wait = 0;
        if (poll(fds, (nfds_t)nf, wait) < 0 && errno != EINTR) { perror("poll"); break; }
        t = now_ms();

        for (int k = 0; k < nf; ++k) {
            if (!fds[k].revents) continue;
            if (map[k] == -1) {
                int cfd = accept(http_fd, NULL, NULL);
                if (cfd < 0) continue;
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; ++i) if (clients[i].fd < 0) { slot = i; break; }
                if (slot < 0 || set_nonblock(cfd)) { close(cfd); continue; }
                int one = 1;
                setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                memset(&clients[slot], 0, sizeof clients[slot]);
                clients[slot].fd = cfd;
            } else if (map[k] == -2) {
                int sfd = accept(a.src.listen_fd, NULL, NULL);
                if (sfd < 0) continue;
                source_close(&a.src, "replaced by new bridge connection");
                set_nonblock(sfd);
                a.src.fd = sfd;
                a.src.connects++;
                a.fr.used = 0;
                logf_("sensor bridge connected");
            } else if (map[k] == -3) {
                uint8_t buf[512];
                ssize_t r = read(a.src.fd, buf, sizeof buf);
                if (r > 0) {
                    framer_feed(&a.fr, buf, (size_t)r, &a.det, t, &a.proc_us_max, &a.proc_us_last);
                } else if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
                    a.fr.used = 0;
                    source_close(&a.src, r == 0 ? "end of stream" : strerror(errno));
                }
            } else {
                client *c = &clients[map[k]];
                if (fds[k].revents & POLLOUT) client_flush(c);
                if (c->fd >= 0 && (fds[k].revents & (POLLIN | POLLHUP | POLLERR))) {
                    ssize_t r = recv(c->fd, c->in + c->in_len, CLIENT_IN - 1 - c->in_len, 0);
                    if (r <= 0) {
                        if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) client_close(c);
                    } else if (!c->sse) {
                        c->in_len += (size_t)r;
                        c->in[c->in_len] = 0;
                        handle_request(&a, c);
                    }
                }
            }
        }

        if (t >= next_tick) {
            double late = t - next_tick;
            if (t - a.start_ms > 2000 && late > a.loop_late_max_ms) a.loop_late_max_ms = late;
            det_tick(&a.det, t);
            next_tick += tick_ms;
            if (next_tick < t) next_tick = t + tick_ms;
        }
        if (a.det.state != last_state) {
            logf_("state %s -> %s", det_state_name(last_state), det_state_name(a.det.state));
            last_state = a.det.state;
            next_push = t; next_cmd = t;
        }
        log_events(&a, &logged_id);
        if (t >= next_cmd) {
            if (a.src.fd >= 0) {
                char b = state_byte(a.det.state);
                if (write(a.src.fd, &b, 1) < 0 && errno != EAGAIN) { /* read side reports the failure */ }
            }
            next_cmd = t + cmd_ms;
        }
        if (t >= next_push) { broadcast(&a); next_push = t + push_ms; }
    }
    logf_("shutting down");
    for (int i = 0; i < MAX_CLIENTS; ++i) client_close(&clients[i]);
    if (a.src.fd >= 0) close(a.src.fd);
    if (a.log) fclose(a.log);
    return 0;
}
