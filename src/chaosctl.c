#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "chaos_proto.h"

static void usage(const char *prog) {
    fprintf(stderr,
            "Usage:\n"
            "  %s status\n"
            "  %s clear\n"
            "  %s delay <ms> [--every N] [--count C]\n"
            "  %s error <EIO|ETIMEDOUT|EAGAIN> [--every N] [--count C]\n"
            "  %s short <bytes> [--every N] [--count C]\n",
            prog, prog, prog, prog, prog);
}

static int parse_opts(int argc, char **argv, int start_idx, int *every, int *count) {
    *every = 1;
    *count = 0;
    for (int i = start_idx; i < argc; i++) {
        if (strcmp(argv[i], "--every") == 0 && i + 1 < argc) {
            *every = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--count") == 0 && i + 1 < argc) {
            *count = atoi(argv[++i]);
        } else {
            return -1;
        }
    }
    return 0;
}

static int send_cmd(const char *cmd) {
    int fd = open(CHAOS_CTL_PATH, O_WRONLY);
    if (fd < 0) {
        perror("open(" CHAOS_CTL_PATH ")");
        return EXIT_FAILURE;
    }
    size_t len = strlen(cmd);
    ssize_t w = write(fd, cmd, len);
    if (w < 0 || (size_t)w != len) {
        perror("write(" CHAOS_CTL_PATH ")");
        close(fd);
        return EXIT_FAILURE;
    }
    close(fd);
    return EXIT_SUCCESS;
}

static int read_status(void) {
    int fd = open(CHAOS_CTL_PATH, O_RDONLY);
    if (fd < 0) {
        perror("open(" CHAOS_CTL_PATH ")");
        return EXIT_FAILURE;
    }
    char buf[256];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    if (n < 0) {
        perror("read(" CHAOS_CTL_PATH ")");
        close(fd);
        return EXIT_FAILURE;
    }
    buf[n] = '\0';
    printf("%s", buf);
    close(fd);
    return EXIT_SUCCESS;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(argv[0]);
        return EXIT_FAILURE;
    }

    const char *sub = argv[1];
    if (strcmp(sub, "status") == 0) {
        return read_status();
    }
    if (strcmp(sub, "clear") == 0) {
        return send_cmd("clear");
    }

    if ((strcmp(sub, "delay") == 0 || strcmp(sub, "error") == 0 || strcmp(sub, "short") == 0) && argc >= 3) {
        int every = 1, count = 0;
        if (parse_opts(argc, argv, 3, &every, &count) != 0) {
            usage(argv[0]);
            return EXIT_FAILURE;
        }
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "%s %s %d %d", sub, argv[2], every, count);
        if (send_cmd(cmd) != EXIT_SUCCESS) {
            return EXIT_FAILURE;
        }
        return read_status();
    }

    usage(argv[0]);
    return EXIT_FAILURE;
}
