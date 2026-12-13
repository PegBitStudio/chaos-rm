#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static long diff_ms(const struct timespec *a, const struct timespec *b) {
    return (b->tv_sec - a->tv_sec) * 1000L +
           (b->tv_nsec - a->tv_nsec) / 1000000L;
}

int main(int argc, char **argv) {
    int count = 5;
    int interval_ms = 100;
    int fd;
    char buf[128];
    int ok = 0, errs = 0, shorts = 0;

    if (argc > 1) {
        count = atoi(argv[1]);
        if (count <= 0) count = 5;
    }
    if (argc > 2) {
        interval_ms = atoi(argv[2]);
        if (interval_ms < 0) interval_ms = 0;
    }

    fd = open("/dev/sensor", O_RDONLY);
    if (fd < 0) {
        perror("open(/dev/sensor)");
        return EXIT_FAILURE;
    }

    for (int i = 0; i < count; i++) {
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        long rtt = diff_ms(&t0, &t1);

        if (n < 0) {
            errs++;
            printf("[client] #%d ERROR (%s) rtt=%ldms -> retrying\n",
                   i + 1, strerror(errno), rtt);
        } else if (n == 0) {
            printf("[client] #%d EOF rtt=%ldms\n", i + 1, rtt);
            break;
        } else {
            buf[n] = '\0';
            if (buf[n - 1] != '\n') {
                shorts++;
                printf("[client] #%d SHORT (%zdB, incomplete frame: \"%s\") rtt=%ldms -> retrying\n",
                       i + 1, n, buf, rtt);
            } else {
                ok++;
                printf("[client] #%d OK (%ldms): %s", i + 1, rtt, buf);
            }
        }
        fflush(stdout);
        if (interval_ms > 0) {
            usleep((useconds_t)interval_ms * 1000U);
        }
    }

    close(fd);
    printf("[client] summary: total=%d ok=%d errors=%d short=%d\n",
           count, ok, errs, shorts);
    return EXIT_SUCCESS;
}
