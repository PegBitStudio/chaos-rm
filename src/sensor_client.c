#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "chaos_proto.h"

static long diff_ms(const struct timespec *a, const struct timespec *b) {
    return (b->tv_sec - a->tv_sec) * 1000L +
           (b->tv_nsec - a->tv_nsec) / 1000000L;
}

static int parse_verified_frame(const char *buf, ssize_t n,
                                unsigned long *seq_out, int *dist_out) {
    if (n <= 0 || buf[n - 1] != '\n') {
        return -1;
    }
    const char *crc_tag = strstr(buf, "crc=");
    if (crc_tag == NULL) {
        return -1;
    }
    size_t prefix_len = (size_t)(crc_tag - buf);
    unsigned long seq = 0;
    int dist = 0;
    unsigned int crc_val = 0;
    if (sscanf(buf, "seq=%lu;dist_cm=%d;crc=%02X", &seq, &dist, &crc_val) != 3) {
        return -1;
    }
    uint8_t expected = amr_xor_crc(buf, prefix_len);
    if ((uint8_t)crc_val != expected) {
        return -1;
    }
    *seq_out = seq;
    *dist_out = dist;
    return 0;
}

int main(int argc, char **argv) {
    int naive = 0;
    int count = 4;
    int interval_ms = 50;
    int arg_idx = 1;

    if (argc > 1 && strcmp(argv[1], "--naive") == 0) {
        naive = 1;
        arg_idx = 2;
    } else if (argc > 1 && strcmp(argv[1], "--hardened") == 0) {
        naive = 0;
        arg_idx = 2;
    }
    if (argc > arg_idx) {
        count = atoi(argv[arg_idx]);
        if (count <= 0) count = 4;
    }
    if (argc > arg_idx + 1) {
        interval_ms = atoi(argv[arg_idx + 1]);
        if (interval_ms < 0) interval_ms = 0;
    }

    int fd = open(CHAOS_SENSOR_PATH, O_RDONLY);
    if (fd < 0) {
        perror("open(" CHAOS_SENSOR_PATH ")");
        return EXIT_FAILURE;
    }

    const char *mode_lbl = naive ? "naive" : "hardened";
    int valid = 0, rejected = 0, violations = 0, consec_bad = 0, in_safe_stop = 0, safe_stops = 0;
    int last_dist = 200;
    char buf[128];

    for (int i = 0; i < count; i++) {
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        long rtt = diff_ms(&t0, &t1);

        if (naive) {
            if (n < 0) {
                violations++;
                printf("[amr:naive] #%d read_err(%s) rtt=%ldms -> VIOLATION: coasting on stale dist=%dcm\n",
                       i + 1, strerror(errno), rtt, last_dist);
            } else if (n == 0) {
                printf("[amr:naive] #%d EOF\n", i + 1);
                break;
            } else {
                buf[n] = '\0';
                unsigned long seq = 0;
                int dist = -1;
                int parsed = sscanf(buf, "seq=%lu;dist_cm=%d", &seq, &dist);
                int bad_frame = (buf[n - 1] != '\n');
                int late = (rtt > AMR_DEADLINE_MS);

                if (bad_frame || late || parsed < 2) {
                    violations++;
                    printf("[amr:naive] #%d %s rtt=%ldms raw=\"%.*s\" -> VIOLATION: acted on %s data (dist=%dcm)\n",
                           i + 1,
                           bad_frame ? "TRUNCATED" : "STALE",
                           rtt,
                           (int)(n > 0 && buf[n - 1] == '\n' ? n - 1 : n),
                           buf,
                           bad_frame ? "partial" : "late",
                           dist >= 0 ? dist : last_dist);
                    if (dist >= 0) last_dist = dist;
                } else {
                    valid++;
                    last_dist = dist;
                    printf("[amr:naive] #%d OK seq=%lu dist=%dcm rtt=%ldms -> DRIVE_CRUISE\n",
                           i + 1, seq, dist, rtt);
                }
            }
        } else {
            if (n == 0) {
                printf("[amr:hardened] #%d EOF\n", i + 1);
                break;
            }
            unsigned long seq = 0;
            int dist = 0;
            int frame_ok = (n > 0) ? (buf[n] = '\0', parse_verified_frame(buf, n, &seq, &dist) == 0) : 0;
            int deadline_ok = (rtt <= AMR_DEADLINE_MS);

            if (n < 0 || !frame_ok || !deadline_ok) {
                rejected++;
                consec_bad++;
                const char *reason = (n < 0) ? strerror(errno)
                                   : (!frame_ok ? "BAD_FRAME_OR_CRC" : "DEADLINE_MISS");
                if (consec_bad >= AMR_MAX_CONSEC_FAULTS) {
                    if (!in_safe_stop) {
                        safe_stops++;
                        in_safe_stop = 1;
                    }
                    printf("[amr:hardened] #%d REJECT(%s) rtt=%ldms consec=%d -> SAFE_STOP (v=0.0 m/s)\n",
                           i + 1, reason, rtt, consec_bad);
                } else {
                    printf("[amr:hardened] #%d REJECT(%s) rtt=%ldms consec=%d -> HOLD_RETRY\n",
                           i + 1, reason, rtt, consec_bad);
                }
            } else {
                valid++;
                consec_bad = 0;
                last_dist = dist;
                const char *state = in_safe_stop ? "RECOVERED_CRUISE" : "DRIVE_CRUISE";
                in_safe_stop = 0;
                printf("[amr:hardened] #%d OK seq=%lu dist=%dcm rtt=%ldms -> %s\n",
                       i + 1, seq, dist, rtt, state);
            }
        }
        fflush(stdout);
        if (interval_ms > 0) {
            usleep((useconds_t)interval_ms * 1000U);
        }
    }

    close(fd);
    const char *verdict = (violations == 0) ? "PASS" : "FAIL";
    printf("[amr:%s] total=%d valid=%d rejected=%d safe_stops=%d violations=%d VERDICT=%s\n",
           mode_lbl, count, valid, rejected, safe_stops, violations, verdict);
    return (violations == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
