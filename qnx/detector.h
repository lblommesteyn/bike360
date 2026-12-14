/* Rear close-pass detector. Pure logic: no I/O, no clocks, no allocation.
 * The caller feeds readings and periodic ticks with a monotonic time in ms. */
#ifndef BIKE360_DETECTOR_H
#define BIKE360_DETECTOR_H
#include <stdint.h>

typedef enum {
    DET_WAITING,     /* no reading received yet */
    DET_CLEAR,       /* nothing within the caution distance */
    DET_CAUTION,     /* something within caution_m */
    DET_ALERT,       /* confirmed close pass in progress */
    DET_SENSOR_LOST  /* readings stopped: coverage unknown, never shown as clear */
} det_state;

typedef struct {
    double alert_m;        /* enter alert below this range */
    double caution_m;      /* show caution below this range */
    double release_margin_m;
    int confirm_n;         /* consecutive readings below alert_m to enter alert */
    int release_n;         /* consecutive readings above alert_m+margin to leave */
    double stale_ms;       /* no reading for this long: sensor lost */
} det_config;

#define DET_HISTORY 64
#define DET_EVENTS 16

typedef struct {
    uint32_t id;
    double start_ms, end_ms;
    double min_range_m;
    double peak_closing_mps;
    int complete;          /* 0 when the sensor was lost mid-event */
} det_event;

typedef struct {
    double t_ms;
    double range_m;        /* <0 means no echo within sensor range */
} det_reading;

typedef struct {
    det_config cfg;
    det_state state;
    double started_ms, last_reading_ms;
    det_reading history[DET_HISTORY];
    unsigned history_len, history_next;
    int below_count, above_count;
    double range_m;        /* latest, <0 when no echo */
    double closing_mps;    /* positive when the object approaches */
    det_event current;
    int in_event;
    det_event events[DET_EVENTS];
    unsigned events_len, events_next;
    uint32_t next_event_id;
    uint64_t readings, no_echo, lost_count, recoveries;
} detector;

det_config det_default_config(void);
void det_init(detector *d, det_config cfg, double now_ms);
void det_reading_in(detector *d, double t_ms, double range_m);
void det_tick(detector *d, double now_ms);
const char *det_state_name(det_state s);
/* Completed events, newest first. Returns NULL past the end. */
const det_event *det_event_at(const detector *d, unsigned newest_index);
/* History samples, oldest first. */
const det_reading *det_history_at(const detector *d, unsigned oldest_index);
#endif
