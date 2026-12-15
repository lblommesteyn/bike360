/* Dashboard ("infotainment") process: phone UI over HTTP + server-sent events.
 * Reads the safety core's snapshot from shared memory. It is allowed to fail:
 * the chaos endpoints crash it, hang it or load the CPU on purpose, and the
 * supervisor restarts it while the safety core keeps running. */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "bike360_common.h"
#include "bike360_shm.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_CLIENTS 16
#define OUT_CAP 65536
#define IN_CAP 2048
#define JSON_CAP 24576

typedef struct {
    int fd, sse, close_after;
    char in[IN_CAP];
    size_t in_len;
    char out[OUT_CAP];
    size_t out_len;
    const char *ext;
    size_t ext_len, ext_off;
} client;

static client cl[MAX_CLIENTS];
static char *page;
static size_t page_len;
static b360_shared *shm;
static const b360_safety *saf;   /* read-only mapping of the safety core's state */
static int pending_crash, pending_hang;

static void cclose(client *c) { if (c->fd >= 0) close(c->fd); c->fd = -1; }

static int cqueue(client *c, const char *d, size_t n) {
    if (c->out_len + n > OUT_CAP) { cclose(c); return -1; } /* slow phone: drop it */
    memcpy(c->out + c->out_len, d, n);
    c->out_len += n;
    return 0;
}

static void cflush(client *c) {
    while (c->fd >= 0 && c->out_len) {
        ssize_t w = send(c->fd, c->out, c->out_len, 0);
        if (w < 0) { if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) cclose(c); return; }
        memmove(c->out, c->out + w, c->out_len - (size_t)w);
        c->out_len -= (size_t)w;
    }
    while (c->fd >= 0 && !c->out_len && c->ext_off < c->ext_len) {
        ssize_t w = send(c->fd, c->ext + c->ext_off, c->ext_len - c->ext_off, 0);
        if (w < 0) { if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) cclose(c); return; }
        c->ext_off += (size_t)w;
    }
    if (c->fd >= 0 && !c->out_len && c->ext_off >= c->ext_len && c->close_after) cclose(c);
}

static int cmp_d(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static size_t state_json(char *o, size_t cap) {
    static b360_safety s;
    b360_safety_read(saf, &s);
    b360_super sp = shm->super;
    double t = b360_now_ms();
    const detector *d = &s.det;
    size_t n = 0;
#define PUT(...) do { int w_ = snprintf(o + n, cap - n, __VA_ARGS__); if (w_ < 0 || (size_t)w_ >= cap - n) return 0; n += (size_t)w_; } while (0)
#define NUM(v) do { if ((v) < 0) PUT("null"); else PUT("%.3f", (v)); } while (0)
    double hb_age = s.heartbeat_ms > 0 ? t - s.heartbeat_ms : -1;
    int alive = hb_age >= 0 && hb_age < 500;
    PUT("{\"state\":\"%s\",\"range_m\":", alive ? det_state_name(d->state) : "SENSOR_LOST");
    NUM(alive && d->state != DET_SENSOR_LOST ? d->range_m : -1);
    PUT(",\"closing_mps\":%.2f,\"age_ms\":", d->closing_mps);
    if (d->readings) PUT("%.0f", t - d->last_reading_ms); else PUT("null");
    PUT(",\"alert_m\":%.2f,\"caution_m\":%.2f,\"link\":%s,\"readings\":%llu,\"no_echo\":%llu,\"lost_count\":%llu,",
        d->cfg.alert_m, d->cfg.caution_m, s.link_up ? "true" : "false",
        (unsigned long long)d->readings, (unsigned long long)d->no_echo, (unsigned long long)d->lost_count);

    PUT("\"events\":[");
    int first = 1;
    if (d->in_event) {
        PUT("{\"id\":%u,\"ago_s\":%.1f,\"duration_ms\":%.0f,\"min_m\":%.3f,\"peak_mps\":%.2f,\"status\":\"active\"}",
            d->current.id, (t - d->current.start_ms) / 1000.0, t - d->current.start_ms,
            d->current.min_range_m, d->current.peak_closing_mps);
        first = 0;
    }
    for (unsigned i = 0; i < DET_EVENTS; ++i) {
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
        if (t - r->t_ms > 8000) continue;
        PUT("%s[%.0f,", first ? "" : ",", r->t_ms - t);
        NUM(r->range_m);
        PUT("]");
        first = 0;
    }

    /* alarm latency: frame received -> state byte written to the board */
    static double vals[B360_LAT_RING];
    uint32_t cnt = s.lat_count < B360_LAT_RING ? s.lat_count : B360_LAT_RING;
    for (uint32_t i = 0; i < cnt; ++i) vals[i] = s.lat[i].latency_us;
    qsort(vals, cnt, sizeof vals[0], cmp_d);
    PUT("],\"latency\":{\"count\":%u,", s.lat_count);
    if (cnt) PUT("\"p50_us\":%.1f,\"p99_us\":%.1f,\"max_us\":%.1f,", vals[cnt / 2],
                 vals[(cnt * 99) / 100 < cnt ? (cnt * 99) / 100 : cnt - 1], vals[cnt - 1]);
    PUT("\"recent\":[");
    uint32_t shown = cnt < 80 ? cnt : 80;
    for (uint32_t k = 0; k < shown; ++k) {
        uint32_t idx = (s.lat_count - shown + k) % B360_LAT_RING;
        PUT("%s[%.1f,%d,%.0f]", k ? "," : "", s.lat[idx].latency_us, s.lat[idx].under_load, (t - s.lat[idx].t_ms) / 1000.0);
    }
    PUT("]},\"safety\":{\"alive\":%s,\"pid\":%d,\"uptime_s\":%.1f,\"heartbeat_age_ms\":%.0f,\"sched_fifo\":%s,"
        "\"priority\":%d,\"frames\":%llu,\"crc_errors\":%llu,\"invalid_frames\":%llu,\"link_drops\":%llu,"
        "\"proc_us_last\":%.1f,\"proc_us_max\":%.1f,\"loop_late_last_ms\":%.2f,\"loop_late_max_ms\":%.2f,\"loop_late_max_load_ms\":%.2f,"
        "\"armed_since_boot_s\":%.3f,\"tick_source\":\"%s\",\"locked_down\":%s,\"mem_locked\":%s,\"watchdog\":%s,\"watchdog_kicks\":%u,\"notify_up\":%s,\"notify_pulses\":%u,\"load_ticks\":%u,\"load_missed\":%u,\"load_late_hist\":[%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u],"
        "\"source\":\"%s\"},",
        alive ? "true" : "false", (int)s.pid, s.started_ms > 0 ? (t - s.started_ms) / 1000.0 : 0, hb_age,
        s.sched_fifo ? "true" : "false", s.priority, (unsigned long long)s.frames, (unsigned long long)s.crc_errors,
        (unsigned long long)s.invalid_frames, (unsigned long long)s.link_drops, s.proc_us_last, s.proc_us_max,
        s.loop_late_last_ms, s.loop_late_max_ms, s.loop_late_max_load_ms, s.armed_ms / 1000.0, s.tick_source ? "qnx_timer_pulse" : "poll",
        s.locked_down ? "true" : "false", s.mem_locked ? "true" : "false", s.watchdog ? "true" : "false", s.watchdog_kicks, s.notify_up ? "true" : "false", s.notify_pulses,
        s.load_ticks, s.load_missed, s.load_late_hist[0], s.load_late_hist[1], s.load_late_hist[2], s.load_late_hist[3],
        s.load_late_hist[4], s.load_late_hist[5], s.load_late_hist[6], s.load_late_hist[7], s.load_late_hist[8],
        s.load_late_hist[9], s.load_late_hist[10], s.load_late_hist[11], s.source);
    double hog_left = sp.hog_until_ms > t ? (sp.hog_until_ms - t) / 1000.0 : 0;
    PUT("\"super\":{\"uptime_s\":%.1f,\"safety_restarts\":%u,\"dash_restarts\":%u,\"dash_hang_kills\":%u,"
        "\"last_dash_restart_ago_s\":%.1f,\"hog_procs\":%d,\"hog_left_s\":%.1f,\"partitions\":\"%s\",\"os\":\"%s\","
        "\"safety_cpu\":%d,\"dash_budget_pct\":%d,\"ncpus\":%d,\"trace_state\":%d,"
        "\"dev_pid\":%d,\"dev_clients\":%d,\"dev_reads\":%u,\"mode\":%d,\"safety_kills\":%u,"
        "\"safety_rearm_ms\":%.2f,\"safety_sensor_back_ms\":%.1f,\"dev_pulses\":%u,\"dev_notify_us_last\":%.1f,"
        "\"dev_notify_us_max\":%.1f,\"dev_wakes\":%u,\"dev_wake_us_last\":%.1f,\"dev_wake_us_max\":%.1f,"
        "\"dev_notify_us_p50\":%.1f,\"dev_wake_us_p50\":%.1f,\"safety_hang_kills\":%u},",
        (t - sp.started_ms) / 1000.0, sp.safety_restarts, sp.dash_restarts, sp.dash_hang_kills,
        sp.last_dash_restart_ms > 0 ? (t - sp.last_dash_restart_ms) / 1000.0 : -1.0,
        sp.hog_procs, hog_left, sp.partitions, sp.os, sp.safety_cpu, sp.dash_budget_pct, sp.ncpus, sp.trace_state, (int)sp.dev_pid, sp.dev_clients, sp.dev_reads,
        sp.mode, sp.safety_kills, sp.safety_rearm_ms, sp.safety_sensor_back_ms, sp.dev_pulses, sp.dev_notify_us_last,
        sp.dev_notify_us_max, sp.dev_wakes, sp.dev_wake_us_last, sp.dev_wake_us_max,
        sp.dev_notify_us_p50, sp.dev_wake_us_p50, sp.safety_hang_kills);
    int clients = 0;
    for (int i = 0; i < MAX_CLIENTS; ++i) clients += cl[i].fd >= 0 && cl[i].sse;
    char sbx[sizeof shm->dash.sandbox_detail];
    snprintf(sbx, sizeof sbx, "%s", shm->dash.sandbox_detail);
    for (char *q = sbx; *q; ++q) if (*q == '"' || *q == '\\') *q = '\'';
    PUT("\"dash\":{\"pid\":%d,\"uptime_s\":%.1f,\"clients\":%d,\"uid\":%d,\"sandbox_uid\":%d,\"sandbox_checks\":%d,"
        "\"sandbox_refused\":%d,\"sandbox_detail\":\"%s\"}}", (int)getpid(),
        (t - shm->dash.started_ms) / 1000.0, clients, (int)getuid(), shm->dash.sandbox_uid, shm->dash.sandbox_checks,
        shm->dash.sandbox_refused, sbx);
#undef PUT
#undef NUM
    return n;
}

static void reply(client *c, const char *status, const char *type, const char *body, size_t len) {
    char h[320];
    int k = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Access-Control-Allow-Origin: *\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
                     status, type, len);
    if (cqueue(c, h, (size_t)k) == 0 && (!len || cqueue(c, body, len) == 0)) c->close_after = 1;
}

static void handle(client *c) {
    char *end = strstr(c->in, "\r\n\r\n");
    if (!end) { if (c->in_len >= IN_CAP - 1) cclose(c); return; }
    char method[8] = {0}, path[160] = {0};
    sscanf(c->in, "%7s %159s", method, path);
    c->in_len = 0;
    static char body[JSON_CAP];
    if (!strcmp(path, "/") || !strncmp(path, "/?", 2) || !strcmp(path, "/index.html")) {
        char h[256];
        int k = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                         "Content-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", page_len);
        if (cqueue(c, h, (size_t)k) == 0) { c->ext = page; c->ext_len = page_len; c->ext_off = 0; c->close_after = 1; }
    } else if (!strcmp(path, "/state")) {
        size_t n = state_json(body, sizeof body);
        reply(c, "200 OK", "application/json", body, n);
    } else if (!strcmp(path, "/events")) {
        const char *h = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
                        "Access-Control-Allow-Origin: *\r\nConnection: keep-alive\r\n\r\nretry: 500\n\n";
        if (cqueue(c, h, strlen(h)) == 0) c->sse = 1;
    } else if (!strcmp(method, "POST") && !strcmp(path, "/chaos/crash")) {
        reply(c, "202 Accepted", "application/json", "{\"ok\":true}", 11);
        pending_crash = 1;
    } else if (!strcmp(method, "POST") && !strcmp(path, "/chaos/hang")) {
        reply(c, "202 Accepted", "application/json", "{\"ok\":true}", 11);
        pending_hang = 1;
    } else if (!strcmp(method, "POST") && !strncmp(path, "/chaos/load", 11)) {
        double secs = 15;
        const char *q = strstr(path, "s=");
        if (q) secs = atof(q + 2);
        if (secs < 1) secs = 1;
        if (secs > 60) secs = 60;
        shm->dash.hog_request_until_ms = b360_now_ms() + secs * 1000;
        __atomic_fetch_add(&shm->dash.hog_request_seq, 1, __ATOMIC_SEQ_CST);
        reply(c, "202 Accepted", "application/json", "{\"ok\":true}", 11);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/chaos/kill_safety")) {
        __atomic_fetch_add(&shm->dash.safety_kill_seq, 1, __ATOMIC_SEQ_CST);
        reply(c, "202 Accepted", "application/json", "{\"ok\":true}", 11);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/chaos/hang_safety")) {
        __atomic_fetch_add(&shm->dash.safety_hang_seq, 1, __ATOMIC_SEQ_CST);
        reply(c, "202 Accepted", "application/json", "{\"ok\":true}", 11);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/chaos/hang_all")) {
        __atomic_fetch_add(&shm->dash.hang_all_seq, 1, __ATOMIC_SEQ_CST);
        reply(c, "202 Accepted", "application/json", "{\"ok\":true}", 11);
    } else if (!strcmp(method, "POST") && !strncmp(path, "/chaos/mode", 11)) {
        /* A/B runs: full (isolation + SCHED_FIFO), priority (SCHED_FIFO only), none */
        const char *q = strstr(path, "m=");
        int m = !q ? 0 : !strncmp(q + 2, "priority", 8) ? 1 : !strncmp(q + 2, "none", 4) ? 2 : 0;
        shm->dash.mode_request = m;
        __atomic_fetch_add(&shm->dash.mode_request_seq, 1, __ATOMIC_SEQ_CST);
        reply(c, "202 Accepted", "application/json", "{\"ok\":true}", 11);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/chaos/trace")) {
        /* storm for 5 s with a 3 s kernel trace inside it */
        shm->dash.hog_request_until_ms = b360_now_ms() + 5000;
        __atomic_fetch_add(&shm->dash.hog_request_seq, 1, __ATOMIC_SEQ_CST);
        __atomic_fetch_add(&shm->dash.trace_request_seq, 1, __ATOMIC_SEQ_CST);
        reply(c, "202 Accepted", "application/json", "{\"ok\":true}", 11);
    } else if (!strcmp(method, "GET") && !strcmp(path, "/trace.kev")) {
        static char *trace; static size_t trace_len;
        FILE *f = shm->super.trace_state == 2 ? fopen(shm->super.trace_path, "rb") : NULL;
        if (!f) { reply(c, "404 Not Found", "text/plain", "no trace yet", 12); cflush(c); return; }
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        free(trace); trace = n > 0 ? malloc((size_t)n) : NULL;
        trace_len = trace && fread(trace, 1, (size_t)n, f) == (size_t)n ? (size_t)n : 0;
        fclose(f);
        char h[256];
        int k = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                         "Content-Length: %zu\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n", trace_len);
        if (cqueue(c, h, (size_t)k) == 0) { c->ext = trace; c->ext_len = trace_len; c->ext_off = 0; c->close_after = 1; }
    } else if (!strcmp(method, "GET") && !strcmp(path, "/slog2.txt")) {
        /* the QNX system log for the bike360 buffer set, saved by the supervisor */
        static char slog[60000];
        char p2[200];
        const char *tp = shm->super.trace_path, *slash = strrchr(tp, '/');
        snprintf(p2, sizeof p2, "%.*s/slog2.txt", (int)(slash ? slash - tp : 1), slash ? tp : ".");
        FILE *f = fopen(p2, "r");
        size_t n = f ? fread(slog, 1, sizeof slog - 1, f) : 0;
        if (f) fclose(f);
        if (!n) { reply(c, "404 Not Found", "text/plain", "no slog2 output yet", 19); cflush(c); return; }
        reply(c, "200 OK", "text/plain; charset=utf-8", slog, n);
    } else if (!strcmp(method, "OPTIONS")) {
        const char *h = "HTTP/1.1 204 No Content\r\nAccess-Control-Allow-Origin: *\r\n"
                        "Access-Control-Allow-Methods: GET, POST\r\nConnection: close\r\n\r\n";
        if (cqueue(c, h, strlen(h)) == 0) c->close_after = 1;
    } else {
        reply(c, "404 Not Found", "text/plain", "", 0);
    }
    cflush(c);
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

int b360_dash_main(const b360_config *cfg) {
    shm = b360_shm_open(0);
    if (!shm) { b360_log("dash", "shared memory not found"); return 1; }
    saf = b360_safety_map(0);
    if (!saf) { b360_log("dash", "safety state not found"); return 1; }
    signal(SIGPIPE, SIG_IGN);
    b360_pin_others("dash");
    /* runaway dashboard: 15 ms of CPU per 100 ms at normal priority, then background */
    shm->super.dash_budget_pct = cfg->isolate && b360_set_sporadic(12, 1, 15, 100, "dash") == 0 ? 15 : 0;
    shm->dash.pid = getpid();
    shm->dash.started_ms = shm->dash.heartbeat_ms = b360_now_ms();

    /* Early in boot the page's disk or the network stack may not be up yet:
     * keep heartbeating (so the supervisor doesn't treat this as a hang) and retry. */
    int lfd = -1, one = 1, said = 0;
    for (;;) {
        shm->dash.heartbeat_ms = b360_now_ms();
        if (page_len || load_page(cfg->web) == 0) {
            if (lfd < 0) lfd = socket(AF_INET, SOCK_STREAM, 0);
            if (lfd >= 0) {
                setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
                struct sockaddr_in a = {0};
                a.sin_family = AF_INET; a.sin_port = htons((uint16_t)cfg->http_port); a.sin_addr.s_addr = htonl(INADDR_ANY);
                if (bind(lfd, (struct sockaddr *)&a, sizeof a) == 0 && listen(lfd, 16) == 0) break;
                close(lfd); lfd = -1;
            }
        }
        if (!said++) b360_log("dash", "waiting for %s and the network", cfg->web);
        usleep(250000);
    }
    fcntl(lfd, F_SETFL, fcntl(lfd, F_GETFL) | O_NONBLOCK);
    /* Everything that needed root is done (CPU budget, page, socket): drop to an
     * unprivileged user, lock the dangerous abilities, and prove it. */
    {
        int checks = 0;
        int dropped = b360_sandbox_dash(1000, 1000) == 0;
        b360_safety s0;
        b360_safety_read(saf, &s0);
        int refused = b360_sandbox_selftest(saf, s0.pid, shm->dash.sandbox_detail, sizeof shm->dash.sandbox_detail, &checks);
        shm->dash.sandbox_uid = dropped ? (int)getuid() : -1;
        shm->dash.sandbox_checks = checks;
        shm->dash.sandbox_refused = refused;
        if (checks) b360_log("dash", "sandbox self-test: %d of %d forbidden actions refused: %s", refused, checks, shm->dash.sandbox_detail);
    }
    for (int i = 0; i < MAX_CLIENTS; ++i) cl[i].fd = -1;
    b360_log("dash", "dashboard up (pid %d) on http port %d", (int)getpid(), cfg->http_port);

    double next_push = b360_now_ms();
    for (;;) {
        struct pollfd fds[1 + MAX_CLIENTS];
        int map[1 + MAX_CLIENTS], nf = 0;
        fds[nf] = (struct pollfd){lfd, POLLIN, 0}; map[nf++] = -1;
        for (int i = 0; i < MAX_CLIENTS; ++i) {
            if (cl[i].fd < 0) continue;
            short ev = POLLIN;
            if (cl[i].out_len || cl[i].ext_off < cl[i].ext_len) ev |= POLLOUT;
            fds[nf] = (struct pollfd){cl[i].fd, ev, 0}; map[nf++] = i;
        }
        int wait = (int)(next_push - b360_now_ms());
        poll(fds, (nfds_t)nf, wait < 0 ? 0 : wait);
        shm->dash.heartbeat_ms = b360_now_ms();
        for (int k = 0; k < nf; ++k) {
            if (!fds[k].revents) continue;
            if (map[k] < 0) {
                int fd = accept(lfd, NULL, NULL);
                if (fd < 0) continue;
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; ++i) if (cl[i].fd < 0) { slot = i; break; }
                if (slot < 0) { close(fd); continue; }
                fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
                setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                memset(&cl[slot], 0, sizeof cl[slot]);
                cl[slot].fd = fd;
                continue;
            }
            client *c = &cl[map[k]];
            if (fds[k].revents & POLLOUT) cflush(c);
            if (c->fd >= 0 && (fds[k].revents & (POLLIN | POLLHUP | POLLERR))) {
                ssize_t r = recv(c->fd, c->in + c->in_len, IN_CAP - 1 - c->in_len, 0);
                if (r <= 0) { if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) cclose(c); }
                else if (!c->sse) { c->in_len += (size_t)r; c->in[c->in_len] = 0; handle(c); }
            }
        }
        if (b360_now_ms() >= next_push) {
            static char msg[JSON_CAP + 16];
            memcpy(msg, "data: ", 6);
            size_t n = state_json(msg + 6, JSON_CAP);
            if (n) {
                memcpy(msg + 6 + n, "\n\n", 2);
                for (int i = 0; i < MAX_CLIENTS; ++i)
                    if (cl[i].fd >= 0 && cl[i].sse && cqueue(&cl[i], msg, n + 8) == 0) cflush(&cl[i]);
            }
            next_push = b360_now_ms() + 100;
        }
        if (pending_crash || pending_hang) {
            for (int i = 0; i < MAX_CLIENTS; ++i) if (cl[i].fd >= 0) cflush(&cl[i]);
            usleep(50000);
            if (pending_crash) {
                b360_log("dash", "chaos: crashing dashboard on purpose (SIGSEGV)");
                signal(SIGSEGV, SIG_DFL);
                raise(SIGSEGV);  /* dies by signal, like a real crash, not a clean exit */
            }
            b360_log("dash", "chaos: hanging dashboard on purpose");
            for (;;) { } /* stop heartbeating; supervisor must detect and kill us */
        }
    }
}
