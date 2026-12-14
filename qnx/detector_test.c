#include "detector.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

/* Feed readings every 60 ms, ticking every 20 ms like the service loop. */
static double feed(detector *d, double t, const double *ranges, int n) {
    for (int i = 0; i < n; ++i) {
        det_reading_in(d, t, ranges[i]);
        for (int k = 0; k < 3; ++k) { t += 20; det_tick(d, t); }
    }
    return t;
}

static void test_close_pass(void) {
    detector d;
    det_init(&d, det_default_config(), 0);
    double approach[] = {4.0, 3.5, 2.8, 2.2, 1.6, 1.2, 0.9, 0.8, 0.9, -1, -1, -1, -1};
    double t = feed(&d, 0, approach, 7);
    CHECK(d.state == DET_ALERT);
    CHECK(d.closing_mps > 3.0);
    t = feed(&d, t, approach + 7, 6);
    CHECK(d.state == DET_CLEAR);
    const det_event *e = det_event_at(&d, 0);
    CHECK(e && e->complete && fabs(e->min_range_m - 0.8) < 1e-9);
    CHECK(e && e->peak_closing_mps > 3.0);
    CHECK(det_event_at(&d, 1) == NULL);
}

static void test_wide_pass_and_spike(void) {
    detector d;
    det_init(&d, det_default_config(), 0);
    double wide[] = {4.0, 3.0, 2.5, 2.2, 2.4, 1.0, 2.6, 3.5, -1};
    feed(&d, 0, wide, 9);
    CHECK(d.events_len == 0);          /* one sample below 1.5 m is not confirmed */
    CHECK(d.state == DET_CLEAR);
}

static void test_caution(void) {
    detector d;
    det_init(&d, det_default_config(), 0);
    double r[] = {2.5};
    feed(&d, 0, r, 1);
    CHECK(d.state == DET_CAUTION);
}

static void test_loss_mid_event(void) {
    detector d;
    det_init(&d, det_default_config(), 0);
    double r[] = {1.0, 1.0, 0.9};
    double t = feed(&d, 0, r, 3);
    CHECK(d.state == DET_ALERT);
    for (int k = 0; k < 30; ++k) { t += 20; det_tick(&d, t); }
    CHECK(d.state == DET_SENSOR_LOST);
    CHECK(d.lost_count == 1);
    const det_event *e = det_event_at(&d, 0);
    CHECK(e && !e->complete);
    double clear[] = {-1};
    feed(&d, t, clear, 1);
    CHECK(d.state == DET_CLEAR && d.recoveries == 1);
    CHECK(d.history_len == 1);         /* no stitching across the gap */
}

static void test_never_started(void) {
    detector d;
    det_init(&d, det_default_config(), 0);
    det_tick(&d, 2000);
    CHECK(d.state == DET_WAITING);
    det_tick(&d, 3500);
    CHECK(d.state == DET_SENSOR_LOST);
}

static void test_event_ring(void) {
    detector d;
    det_init(&d, det_default_config(), 0);
    double pass[] = {1.0, 1.0, -1, -1, -1};
    double t = 0;
    for (int i = 0; i < DET_EVENTS + 3; ++i) t = feed(&d, t, pass, 5);
    CHECK(d.events_len == DET_EVENTS);
    CHECK(det_event_at(&d, 0)->id == DET_EVENTS + 3);
    CHECK(det_event_at(&d, DET_EVENTS - 1)->id == 4);
}

/* A backlog flushed in one burst must not produce an absurd closing speed. */
static void test_burst_timing(void) {
    detector d;
    det_init(&d, det_default_config(), 0);
    double r[] = {4.0, 3.0, 2.0, 1.2, 1.0};
    for (int i = 0; i < 5; ++i) det_reading_in(&d, 1000 + i * 0.5, r[i]);
    CHECK(d.state == DET_ALERT);
    CHECK(d.closing_mps == 0);
    CHECK(d.current.peak_closing_mps == 0);
}

int main(void) {
    test_burst_timing();
    test_close_pass();
    test_wide_pass_and_spike();
    test_caution();
    test_loss_mid_event();
    test_never_started();
    test_event_ring();
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("detector: all tests passed\n");
    return 0;
}
