#ifndef CHAOS_PROTO_H
#define CHAOS_PROTO_H

#define CHAOS_SENSOR_PATH   "/dev/sensor"
#define CHAOS_CTL_PATH      "/dev/chaos_ctl"
#define CHAOS_MAX_DELAY_MS  2000
#define CHAOS_DEFAULT_SHORT 8

typedef enum {
    CHAOS_MODE_PASS = 0,
    CHAOS_MODE_DELAY = 1,
    CHAOS_MODE_ERROR = 2,
    CHAOS_MODE_SHORT = 3
} chaos_mode_t;

typedef struct {
    chaos_mode_t mode;
    int delay_ms;
    int err_code;
    int short_bytes;
    int every_n;
    int remaining; /* 0 = unlimited while active, >0 = countdown */
    unsigned long total_reads;
    unsigned long injected_faults;
} chaos_state_t;

#endif /* CHAOS_PROTO_H */
