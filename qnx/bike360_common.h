#ifndef BIKE360_COMMON_H
#define BIKE360_COMMON_H
#include "detector.h"

typedef struct {
    const char *serial_path;
    int baud, tcp_port, http_port, priority;
    const char *web, *log_path, *aps;
    int isolate, watchdog;                       /* 1: safety core gets its own CPU, dashboard is budget-capped */  /* aps: "safety,infotainment" partition names on QNX */
    det_config det;
} b360_config;

/* Parses the shared option set. Unknown options are an error. */
int b360_parse_args(int argc, char **argv, b360_config *cfg);
void b360_log(const char *who, const char *fmt, ...);
int b360_set_priority(int priority, const char *who);

int b360_safety_main(const b360_config *cfg);
int b360_dash_main(const b360_config *cfg);
int b360_super_main(const b360_config *cfg, const char *self, int argc, char **argv);
int b360_hog_main(void);
int b360_resmgr_main(void);    /* resmgr.c: /dev/bike360 (QNX only) */
int b360_watch_main(void);
int b360_resmgr_available(void);

/* isolation.c: QNX core isolation and sporadic budgets (no-ops elsewhere) */
int b360_ncpus(void);
extern char b360_isolation_error[96];
int b360_isolate_enabled(void);
int b360_safety_cpu(void);
int b360_pin_safety(const char *who);
int b360_pin_others(const char *who);
int b360_unpin(const char *who);
int b360_set_sporadic(int prio, int low_prio, int budget_ms, int period_ms, const char *who);
#endif
