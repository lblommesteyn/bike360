#include "detector.h"
#include <string.h>

det_config det_default_config(void) {
    det_config c = {1.5, 3.0, 0.3, 2, 3, 300.0};
    return c;
}

void det_init(detector *d, det_config cfg, double now_ms) {
    memset(d, 0, sizeof *d);
    d->cfg = cfg;
    d->state = DET_WAITING;
    d->started_ms = now_ms;
    d->range_m = -1;
    d->next_event_id = 1;
}

const char *det_state_name(det_state s) {
    switch (s) {
    case DET_WAITING: return "WAITING";
    case DET_CLEAR: return "CLEAR";
    case DET_CAUTION: return "CAUTION";
    case DET_ALERT: return "ALERT";
    case DET_SENSOR_LOST: return "SENSOR_LOST";
    }
    return "UNKNOWN";
}

static void finish_event(detector *d, double end_ms, int complete) {
    if (!d->in_event) return;
    d->current.end_ms = end_ms;
    d->current.complete = complete;
    d->events[d->events_next] = d->current;
    d->events_next = (d->events_next + 1) % DET_EVENTS;
    if (d->events_len < DET_EVENTS) d->events_len++;
    d->in_event = 0;
}

/* Least-squares slope of range over the last 600 ms of echo readings.
 * Readings that arrive bunched together (a link flushing a backlog) carry no
 * timing information, so the fit needs at least 200 ms of spread, and a result
 * faster than any road vehicle is reported as unknown (0). */
static double closing_speed(const detector *d, double now_ms) {
    double n = 0, st = 0, sr = 0, stt = 0, str = 0, tmin = 0, tmax = -1e9;
    for (unsigned i = 0; i < d->history_len; ++i) {
        const det_reading *r = det_history_at(d, i);
        if (r->range_m < 0 || now_ms - r->t_ms > 600) continue;
        double t = (r->t_ms - now_ms) / 1000.0;
        if (n == 0 || t < tmin) tmin = t;
        if (t > tmax) tmax = t;
        n++; st += t; sr += r->range_m; stt += t * t; str += t * r->range_m;
    }
    double den = n * stt - st * st;
    if (n < 3 || den <= 1e-9 || tmax - tmin < 0.2) return 0;
    double v = -(n * str - st * sr) / den;
    return v > 40.0 || v < -40.0 ? 0 : v;
}

static void clear_history(detector *d) {
    d->history_len = d->history_next = 0;
    d->below_count = d->above_count = 0;
    d->closing_mps = 0;
}

void det_reading_in(detector *d, double t_ms, double range_m) {
    if (d->state == DET_SENSOR_LOST) {
        d->recoveries++;
        clear_history(d); /* never stitch a track across a gap */
    }
    d->last_reading_ms = t_ms;
    d->readings++;
    if (range_m < 0) d->no_echo++;
    d->range_m = range_m;
    d->history[d->history_next] = (det_reading){t_ms, range_m};
    d->history_next = (d->history_next + 1) % DET_HISTORY;
    if (d->history_len < DET_HISTORY) d->history_len++;
    d->closing_mps = closing_speed(d, t_ms);

    int below = range_m >= 0 && range_m < d->cfg.alert_m;
    int above = range_m < 0 || range_m > d->cfg.alert_m + d->cfg.release_margin_m;
    d->below_count = below ? d->below_count + 1 : 0;
    d->above_count = above ? d->above_count + 1 : 0;

    if (d->state == DET_ALERT) {
        if (range_m >= 0 && range_m < d->current.min_range_m) d->current.min_range_m = range_m;
        if (d->closing_mps > d->current.peak_closing_mps) d->current.peak_closing_mps = d->closing_mps;
        if (d->above_count >= d->cfg.release_n) {
            finish_event(d, t_ms, 1);
        } else {
            return;
        }
    } else if (d->below_count >= d->cfg.confirm_n) {
        d->state = DET_ALERT;
        d->in_event = 1;
        memset(&d->current, 0, sizeof d->current);
        d->current.id = d->next_event_id++;
        d->current.start_ms = t_ms;
        d->current.min_range_m = range_m;
        d->current.peak_closing_mps = d->closing_mps > 0 ? d->closing_mps : 0;
        return;
    }
    d->state = (range_m >= 0 && range_m < d->cfg.caution_m) ? DET_CAUTION : DET_CLEAR;
}

void det_tick(detector *d, double now_ms) {
    if (d->state == DET_SENSOR_LOST) return;
    double since = d->state == DET_WAITING ? d->started_ms : d->last_reading_ms;
    if (d->state == DET_WAITING && d->readings == 0) {
        if (now_ms - since > 3000) { d->state = DET_SENSOR_LOST; d->lost_count++; }
        return;
    }
    if (now_ms - since > d->cfg.stale_ms) {
        finish_event(d, d->last_reading_ms, 0);
        d->state = DET_SENSOR_LOST;
        d->lost_count++;
        d->range_m = -1;
        d->closing_mps = 0;
    }
}

const det_event *det_event_at(const detector *d, unsigned i) {
    if (i >= d->events_len) return NULL;
    return &d->events[(d->events_next + DET_EVENTS - 1 - i) % DET_EVENTS];
}

const det_reading *det_history_at(const detector *d, unsigned i) {
    if (i >= d->history_len) return NULL;
    return &d->history[(d->history_next + DET_HISTORY - d->history_len + i) % DET_HISTORY];
}
