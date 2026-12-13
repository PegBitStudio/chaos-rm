#ifndef CHAOS_PROTO_H
#define CHAOS_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define CHAOS_SENSOR_PATH     "/dev/range_sensor"
#define CHAOS_CTL_PATH        "/dev/chaos_ctl"
#define CHAOS_MAX_DELAY_MS    2000
#define CHAOS_DEFAULT_SHORT   15
#define AMR_DEADLINE_MS       80
#define AMR_MAX_CONSEC_FAULTS 2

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

static inline uint8_t amr_xor_crc(const char *data, size_t len) {
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint8_t)data[i];
    }
    return crc;
}

#endif /* CHAOS_PROTO_H */
