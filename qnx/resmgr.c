/* /dev/bike360: the alarm state as a QNX resource manager.
 *
 * Any process on the bike (a helmet light, a dashcam, a logger) can use the
 * alarm without linking against Bike360 or touching its memory:
 *
 *     cat /dev/bike360                      # one line: current state
 *     select()/poll() on an open fd         # wakes on the next state change
 *
 * Every open, read and select is a QNX native message to this process, which
 * reads the safety core's published snapshot. The safety core pushes a pulse to
 * this process on every alarm change (MsgSendPulse never blocks the sender). It runs outside the safety core
 * at normal priority on the non-reserved CPUs: a client that misbehaves, or
 * this process crashing, cannot delay the alarm. The supervisor restarts it.
 *
 * `bike360 watch` is a client: it blocks in select() and prints each change.
 * On other systems both roles report "not available". */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "bike360_common.h"
#include "bike360_shm.h"
#include <stdio.h>

#ifdef __QNXNTO__
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#define DEV_PATH "/dev/bike360"

static b360_shared *shm;
static const b360_safety *saf;
static iofunc_attr_t attr;
static iofunc_notify_t notify[3];
static char line[256];
static size_t line_len;
static int last_state = -1;
static uint32_t last_events;
static double pending_wake_ms;   /* alarm change that the last notify announced; the next read measures wake-up */

#define RING 128
typedef struct { double v[RING]; unsigned n; } ring;
static ring r_notify, r_wake;
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double ring_add(ring *r, double v) {
    r->v[r->n++ % RING] = v;
    unsigned k = r->n < RING ? r->n : RING;
    double tmp[RING];
    memcpy(tmp, r->v, k * sizeof *tmp);
    qsort(tmp, k, sizeof *tmp, cmpd);
    return tmp[k / 2];
}

static void format_line(void) {
    b360_safety s;
    b360_safety_read(saf, &s);
    const detector *d = &s.det;
    uint32_t passes = d->events_len ? det_event_at(d, 0)->id : 0;
    /* range: "--" when nothing is in range, so the line stays one token per field */
    char r[16];
    if (d->range_m >= 0 && (d->state == DET_ALERT || d->state == DET_CAUTION || d->state == DET_CLEAR))
        snprintf(r, sizeof r, "%.2f", d->range_m);
    else
        snprintf(r, sizeof r, "--");
    int n = snprintf(line, sizeof line,
        "state=%s range_m=%s closing_mps=%.2f passes=%u link=%s safety_pid=%d\n",
        det_state_name(d->state), r, d->closing_mps, passes, s.link_up ? "up" : "down", (int)s.pid);
    line_len = n < 0 ? 0 : (size_t)n >= sizeof line ? sizeof line - 1 : (size_t)n;
}

static int io_open(resmgr_context_t *ctp, io_open_t *msg, RESMGR_HANDLE_T *handle, void *extra) {
    int st = iofunc_open_default(ctp, msg, handle, extra);
    if (st == EOK) shm->super.dev_clients++;
    return st;
}

static int io_close_ocb(resmgr_context_t *ctp, void *reserved, RESMGR_OCB_T *ocb) {
    iofunc_notify_remove(ctp, notify);
    if (shm->super.dev_clients > 0) shm->super.dev_clients--;
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}

/* read(): the current state as one text line; offset past the end is EOF so `cat` stops */
static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *rocb) {
    iofunc_ocb_t *ocb = (iofunc_ocb_t *)rocb;
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK) return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (ocb->offset == 0) format_line();
    if (pending_wake_ms > 0 && ocb->offset == 0) {
        double us = (b360_now_ms() - pending_wake_ms) * 1000.0;
        pending_wake_ms = 0;
        shm->super.dev_wakes++;
        shm->super.dev_wake_us_last = us;
        if (us > shm->super.dev_wake_us_max) shm->super.dev_wake_us_max = us;
        shm->super.dev_wake_us_p50 = ring_add(&r_wake, us);
    }
    size_t off = (size_t)ocb->offset;
    size_t n = off < line_len ? line_len - off : 0;
    if (n > msg->i.nbytes) n = msg->i.nbytes;
    shm->super.dev_reads++;
    _IO_SET_READ_NBYTES(ctp, n);
    if (n) {
        SETIOV(ctp->iov, line + off, n);
        ocb->offset += n;
        return _RESMGR_NPARTS(1);
    }
    return _RESMGR_NPARTS(0);
}

/* select()/poll()/ionotify(): "readable" means the alarm state changed since the client armed */
static int io_notify(resmgr_context_t *ctp, io_notify_t *msg, RESMGR_OCB_T *ocb) {
    (void)ocb;
    return iofunc_notify(ctp, msg, notify, _NOTIFY_COND_OUTPUT, NULL, NULL);
}

/* Wake select() clients when the published alarm state changes. Normally the
 * safety core pushes a pulse on every change; a 250 ms timer is only a fallback
 * for when it is not connected yet. */
static void check_and_notify(int from_pulse) {
    b360_safety s;
    b360_safety_read(saf, &s);
    uint32_t ev = s.det.events_len ? det_event_at(&s.det, 0)->id : 0;
    if (from_pulse && s.state_changed_ms > 0) {
        double us = (b360_now_ms() - s.state_changed_ms) * 1000.0;
        shm->super.dev_pulses++;
        shm->super.dev_notify_us_last = us;
        if (us > shm->super.dev_notify_us_max) shm->super.dev_notify_us_max = us;
        shm->super.dev_notify_us_p50 = ring_add(&r_notify, us);
    }
    if ((int)s.det.state != last_state || ev != last_events) {
        int state_changed = (int)s.det.state != last_state;
        last_state = (int)s.det.state;
        last_events = ev;
        if (IOFUNC_NOTIFY_INPUT_CHECK(notify, 1, 0)) {
            /* only time wake-ups for real state changes announced by a pulse */
            pending_wake_ms = from_pulse && state_changed ? s.state_changed_ms : 0;
            iofunc_notify_trigger(notify, 1, IOFUNC_NOTIFY_INPUT);
        }
    }
}

static int on_change(message_context_t *ctp, int code, unsigned flags, void *handle) {
    (void)ctp; (void)code; (void)flags; (void)handle;
    check_and_notify(1);
    return 0;
}

static int on_tick(message_context_t *ctp, int code, unsigned flags, void *handle) {
    (void)ctp; (void)code; (void)flags; (void)handle;
    check_and_notify(0);
    return 0;
}

int b360_resmgr_main(void) {
    shm = b360_shm_open(0);
    saf = b360_safety_map(0);
    if (!shm || !saf) { b360_log("dev", "shared memory not found"); return 1; }
    b360_pin_others("dev");
    dispatch_t *dpp = dispatch_create();
    if (!dpp) { b360_log("dev", "dispatch_create: %s", strerror(errno)); return 1; }

    static resmgr_connect_funcs_t cf;
    static resmgr_io_funcs_t io;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &io);
    cf.open = io_open;
    io.read = io_read;
    io.notify = io_notify;
    io.close_ocb = io_close_ocb;
    iofunc_attr_init(&attr, S_IFCHR | 0444, NULL, NULL);
    IOFUNC_NOTIFY_INIT(notify);

    resmgr_attr_t ra;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 2048;
    if (resmgr_attach(dpp, &ra, DEV_PATH, _FTYPE_ANY, 0, &cf, &io, &attr) == -1) {
        b360_log("dev", "resmgr_attach %s: %s", DEV_PATH, strerror(errno));
        return 1;
    }

    /* the safety core's change pulse arrives on our channel through its open of /dev/bike360 */
    if (pulse_attach(dpp, 0, _PULSE_CODE_MINAVAIL + B360_PULSE_CHANGED, on_change, NULL) == -1)
        b360_log("dev", "change pulse: %s", strerror(errno));
    /* fallback timer for when the safety core is not connected */
    int code = pulse_attach(dpp, MSG_FLAG_ALLOC_PULSE, 0, on_tick, NULL);
    int coid = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, code, 0);
    timer_t tid;
    if (code < 0 || coid < 0 || timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) {
        b360_log("dev", "change-notify timer: %s", strerror(errno));
        return 1;
    }
    struct itimerspec it = {{0, 250 * 1000000L}, {0, 250 * 1000000L}};
    timer_settime(tid, 0, &it, NULL);

    shm->super.dev_pid = getpid();
    b360_log("dev", "%s up (pid %d): cat it, or select() on it to wake on alarm changes", DEV_PATH, (int)getpid());
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if (!(ctp = dispatch_block(ctp))) { b360_log("dev", "dispatch_block: %s", strerror(errno)); return 1; }
        dispatch_handler(ctp);
    }
}

/* Client: block in select() on /dev/bike360 and print every alarm change. */
int b360_watch_main(void) {
    int fd = -1;
    for (int i = 0; i < 50 && fd < 0; ++i) {
        fd = open(DEV_PATH, O_RDONLY);
        if (fd < 0) usleep(100000);
    }
    if (fd < 0) { b360_log("watch", "open %s: %s", DEV_PATH, strerror(errno)); return 1; }
    char buf[256], last[256] = "";
    for (;;) {
        lseek(fd, 0, SEEK_SET);
        ssize_t n = read(fd, buf, sizeof buf - 1);
        if (n > 0) {
            buf[n] = 0;
            /* print state changes only (the range moves constantly) */
            char *sp = strchr(buf, ' ');
            size_t k = sp ? (size_t)(sp - buf) : (size_t)n;
            if (strncmp(buf, last, k) || last[k] != ' ') {
                printf("[/dev/bike360] %s", buf);
                fflush(stdout);
                snprintf(last, sizeof last, "%s", buf);
            }
        }
        fd_set r;
        FD_ZERO(&r);
        FD_SET(fd, &r);
        if (select(fd + 1, &r, NULL, NULL, NULL) < 0 && errno != EINTR) {
            b360_log("watch", "select: %s", strerror(errno));
            return 1;
        }
    }
}

int b360_resmgr_available(void) { return 1; }

#else
int b360_resmgr_main(void) { b360_log("dev", "/dev/bike360 needs QNX"); return 1; }
int b360_watch_main(void) { b360_log("watch", "/dev/bike360 needs QNX"); return 1; }
int b360_resmgr_available(void) { return 0; }
#endif
