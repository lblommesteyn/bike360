/* bike360: one binary, four roles.
 *   bike360 run    [options]   supervisor: starts safety core + dashboard
 *   bike360 safety [options]   (started by run)
 *   bike360 dash   [options]   (started by run)
 *   bike360 dev                (/dev/bike360 resource manager, QNX, started by run)
 *   bike360 watch              (prints alarm changes from /dev/bike360)
 *   bike360 hog                (chaos CPU load, started by run)
 */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "bike360_common.h"
#include "bike360_shm.h"
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __QNXNTO__
#include <sys/slog2.h>
#endif

void b360_log(const char *who, const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(stderr, "[%10.3f] %-6s %s\n", b360_now_ms() / 1000.0, who, line);
#ifdef __QNXNTO__
    /* also to the QNX system logger: `slog2info -b bike360` shows every process */
    static slog2_buffer_t buf;
    static int tried;
    if (!tried) {
        tried = 1;
        static slog2_buffer_set_config_t cfg;
        static char name[32];
        snprintf(name, sizeof name, "%s", who);
        cfg.buffer_set_name = "bike360";
        cfg.num_buffers = 1;
        cfg.verbosity_level = SLOG2_INFO;
        cfg.buffer_config[0].buffer_name = name;
        cfg.buffer_config[0].num_pages = 4;
        if (slog2_register(&cfg, &buf, 0) == -1) buf = NULL;
    }
    if (buf) slog2f(buf, 0, SLOG2_INFO, "%s", line);
#endif
}

int b360_set_priority(int priority, const char *who) {
    if (priority <= 0) return -1;
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = priority;
    int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (err) { b360_log(who, "SCHED_FIFO priority %d not available: %s", priority, strerror(err)); return -1; }
    b360_log(who, "running SCHED_FIFO priority %d", priority);
    return 0;
}

static void usage(void) {
    fprintf(stderr,
        "usage: bike360 run (--serial DEV [--baud N] | --tcp PORT) [--http PORT] [--web index.html]\n"
        "                   [--alert-m M] [--caution-m M] [--stale-ms MS] [--log events.jsonl]\n"
        "                   [--priority N] [--aps SAFETY_PARTITION,INFO_PARTITION] [--isolate 1] [--watchdog 1]\n");
}

int b360_parse_args(int argc, char **argv, b360_config *c) {
    memset(c, 0, sizeof *c);
    c->baud = 115200; c->http_port = 8080; c->web = "web/index.html";
    c->det = det_default_config();
    for (int i = 0; i < argc; i += 2) {
        const char *k = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) return -1;
        if (!strcmp(k, "--serial")) c->serial_path = v;
        else if (!strcmp(k, "--baud")) c->baud = atoi(v);
        else if (!strcmp(k, "--tcp")) c->tcp_port = atoi(v);
        else if (!strcmp(k, "--http")) c->http_port = atoi(v);
        else if (!strcmp(k, "--web")) c->web = v;
        else if (!strcmp(k, "--alert-m")) c->det.alert_m = atof(v);
        else if (!strcmp(k, "--caution-m")) c->det.caution_m = atof(v);
        else if (!strcmp(k, "--stale-ms")) c->det.stale_ms = atof(v);
        else if (!strcmp(k, "--log")) c->log_path = v;
        else if (!strcmp(k, "--priority")) c->priority = atoi(v);
        else if (!strcmp(k, "--aps")) c->aps = v;
        else if (!strcmp(k, "--isolate")) c->isolate = atoi(v);
        else if (!strcmp(k, "--watchdog")) c->watchdog = atoi(v);
        else return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { usage(); return 2; }
    const char *role = argv[1];
    if (!strcmp(role, "hog")) { if (b360_pin_others("hog")) b360_unpin("hog"); return b360_hog_main(); }
    if (!strcmp(role, "dev")) return b360_resmgr_main();
    if (!strcmp(role, "watch")) return b360_watch_main();
    b360_config cfg;
    if (b360_parse_args(argc - 2, argv + 2, &cfg)) { usage(); return 2; }
    if (!strcmp(role, "run")) {
        if (!cfg.serial_path == !cfg.tcp_port) { usage(); return 2; }
        return b360_super_main(&cfg, argv[0], argc - 2, argv + 2);
    }
    if (!strcmp(role, "safety")) return b360_safety_main(&cfg);
    if (!strcmp(role, "dash")) { cfg.priority = 0; return b360_dash_main(&cfg); }
    usage();
    return 2;
}
