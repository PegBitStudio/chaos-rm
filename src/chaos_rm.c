#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include <sys/resmgr.h>
#include <time.h>
#include <unistd.h>

#include "chaos_proto.h"

static volatile sig_atomic_t g_running = 1;
static int g_base_fd = -1;
static int g_sensor_clients = 0;
static struct timespec g_start_ts;

static chaos_state_t g_state = {
    .mode = CHAOS_MODE_PASS,
    .delay_ms = 0,
    .err_code = EIO,
    .short_bytes = CHAOS_DEFAULT_SHORT,
    .every_n = 1,
    .remaining = 0,
    .total_reads = 0,
    .injected_faults = 0
};

static void handle_sig(int sig) {
    (void)sig;
    g_running = 0;
}

static long elapsed_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - g_start_ts.tv_sec) * 1000L +
           (now.tv_nsec - g_start_ts.tv_nsec) / 1000000L;
}

static const char *mode_name(chaos_mode_t m) {
    switch (m) {
        case CHAOS_MODE_PASS:  return "PASS";
        case CHAOS_MODE_DELAY: return "DELAY";
        case CHAOS_MODE_ERROR: return "ERROR";
        case CHAOS_MODE_SHORT: return "SHORT";
        default:               return "UNKNOWN";
    }
}

static const char *err_name(int err) {
    switch (err) {
        case EIO:       return "EIO";
        case ETIMEDOUT: return "ETIMEDOUT";
        case EAGAIN:    return "EAGAIN";
        default:        return "ERR";
    }
}

static int parse_err_name(const char *s) {
    if (strcmp(s, "EIO") == 0) return EIO;
    if (strcmp(s, "ETIMEDOUT") == 0) return ETIMEDOUT;
    if (strcmp(s, "EAGAIN") == 0) return EAGAIN;
    return -1;
}

static int should_inject_now(void) {
    if (g_state.mode == CHAOS_MODE_PASS) {
        return 0;
    }
    int every = (g_state.every_n <= 0) ? 1 : g_state.every_n;
    if ((g_state.total_reads % (unsigned long)every) != 0) {
        return 0;
    }
    if (g_state.remaining > 0) {
        g_state.remaining--;
        if (g_state.remaining == 0) {
            /* This is the final injected fault; caller will apply current mode,
               then we reset to PASS afterwards. */
            return 2;
        }
    }
    return 1;
}

static void log_event(unsigned long seq, const char *action, int rc_or_err) {
    printf("[%6ldms] seq=%lu op=READ action=%s rc=%d\n",
           elapsed_ms(), seq, action, rc_or_err);
    fflush(stdout);
}

/* --- /dev/sensor handlers (single-client, local open/close, proxied read) --- */

static int sensor_io_open(resmgr_context_t *ctp, io_open_t *msg,
                          RESMGR_HANDLE_T *handle, void *extra) {
    if (g_sensor_clients > 0) {
        printf("[%6ldms] op=OPEN action=REJECT(EBUSY) single-client\n", elapsed_ms());
        fflush(stdout);
        return EBUSY;
    }
    int rc = iofunc_open_default(ctp, msg, handle, extra);
    if (rc == EOK) {
        g_sensor_clients++;
        printf("[%6ldms] op=OPEN action=LOCAL_OK\n", elapsed_ms());
        fflush(stdout);
    }
    return rc;
}

static int sensor_io_close_ocb(resmgr_context_t *ctp, void *reserved,
                               RESMGR_OCB_T *ocb) {
    if (g_sensor_clients > 0) {
        g_sensor_clients--;
    }
    printf("[%6ldms] op=CLOSE action=LOCAL_OK\n", elapsed_ms());
    fflush(stdout);
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}

static int sensor_io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    int status;
    int nonblock = 0;
    char buf[256];
    size_t nbytes;
    ssize_t n;

    if ((status = iofunc_read_verify(ctp, msg, ocb, &nonblock)) != EOK) {
        return status;
    }
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }

    nbytes = _IO_READ_GET_NBYTES(msg);
    if (nbytes == 0) {
        MsgReply(ctp->rcvid, 0, NULL, 0);
        return _RESMGR_NOREPLY;
    }
    if (nbytes > sizeof(buf)) {
        nbytes = sizeof(buf);
    }

    g_state.total_reads++;
    chaos_mode_t active_mode = g_state.mode;
    int delay_ms = g_state.delay_ms;
    int err_code = g_state.err_code;
    int short_bytes = g_state.short_bytes;

    int trig = should_inject_now();
    if (trig == 0) {
        active_mode = CHAOS_MODE_PASS;
    } else {
        g_state.injected_faults++;
        if (trig == 2) {
            g_state.mode = CHAOS_MODE_PASS;
        }
    }

    if (active_mode == CHAOS_MODE_ERROR) {
        char act[32];
        snprintf(act, sizeof(act), "ERROR(%s)", err_name(err_code));
        log_event(g_state.total_reads, act, -err_code);
        return err_code;
    }

    if (active_mode == CHAOS_MODE_DELAY && delay_ms > 0) {
        usleep((useconds_t)delay_ms * 1000U);
    }

    n = read(g_base_fd, buf, nbytes);
    if (n < 0) {
        int err = errno;
        log_event(g_state.total_reads, "BASE_ERR", -err);
        return err;
    }

    if (active_mode == CHAOS_MODE_SHORT && n > 1) {
        ssize_t cut = (short_bytes > 0 && short_bytes < n) ? short_bytes : (n / 2);
        if (cut < 1) cut = 1;
        n = cut;
        char act[32];
        snprintf(act, sizeof(act), "SHORT(%zdB)", n);
        log_event(g_state.total_reads, act, (int)n);
    } else if (active_mode == CHAOS_MODE_DELAY) {
        char act[32];
        snprintf(act, sizeof(act), "DELAY(%dms)", delay_ms);
        log_event(g_state.total_reads, act, (int)n);
    } else {
        log_event(g_state.total_reads, "PASS", (int)n);
    }

    MsgReply(ctp->rcvid, (int)n, buf, (size_t)n);
    return _RESMGR_NOREPLY;
}

/* --- /dev/chaos_ctl handlers --- */

static int ctl_io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    iofunc_ocb_t *iocb = (iofunc_ocb_t *)ocb;
    int status;
    int nonblock = 0;
    char out[256];
    int len;
    size_t nbytes;

    if ((status = iofunc_read_verify(ctp, msg, ocb, &nonblock)) != EOK) {
        return status;
    }
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    if (iocb->offset > 0) {
        MsgReply(ctp->rcvid, 0, NULL, 0);
        return _RESMGR_NOREPLY;
    }

    len = snprintf(out, sizeof(out),
                   "mode=%s delay_ms=%d err=%s short_bytes=%d every_n=%d remaining=%d total_reads=%lu injected=%lu\n",
                   mode_name(g_state.mode),
                   g_state.delay_ms,
                   err_name(g_state.err_code),
                   g_state.short_bytes,
                   g_state.every_n,
                   g_state.remaining,
                   g_state.total_reads,
                   g_state.injected_faults);
    if (len < 0) return EIO;

    nbytes = _IO_READ_GET_NBYTES(msg);
    if ((size_t)len > nbytes) {
        len = (int)nbytes;
    }
    iocb->offset += len;
    MsgReply(ctp->rcvid, len, out, (size_t)len);
    return _RESMGR_NOREPLY;
}

static int apply_ctl_cmd(const char *cmd_in) {
    char buf[128];
    strncpy(buf, cmd_in, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    /* Strip trailing newline/CR */
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[--len] = '\0';
    }

    char op[16] = {0};
    char arg1[32] = {0};
    int a2 = 1;
    int a3 = 0;

    int fields = sscanf(buf, "%15s %31s %d %d", op, arg1, &a2, &a3);
    if (fields < 1) {
        return EINVAL;
    }

    if (strcmp(op, "clear") == 0) {
        g_state.mode = CHAOS_MODE_PASS;
        g_state.delay_ms = 0;
        g_state.every_n = 1;
        g_state.remaining = 0;
        printf("[%6ldms] op=CTL cmd=CLEAR\n", elapsed_ms());
        fflush(stdout);
        return EOK;
    }

    if (strcmp(op, "delay") == 0 && fields >= 2) {
        int ms = atoi(arg1);
        if (ms < 0) ms = 0;
        if (ms > CHAOS_MAX_DELAY_MS) ms = CHAOS_MAX_DELAY_MS;
        g_state.mode = CHAOS_MODE_DELAY;
        g_state.delay_ms = ms;
        g_state.every_n = (fields >= 3 && a2 > 0) ? a2 : 1;
        g_state.remaining = (fields >= 4 && a3 > 0) ? a3 : 0;
        printf("[%6ldms] op=CTL cmd=DELAY ms=%d every=%d count=%d\n",
               elapsed_ms(), g_state.delay_ms, g_state.every_n, g_state.remaining);
        fflush(stdout);
        return EOK;
    }

    if (strcmp(op, "error") == 0 && fields >= 2) {
        int ec = parse_err_name(arg1);
        if (ec < 0) return EINVAL;
        g_state.mode = CHAOS_MODE_ERROR;
        g_state.err_code = ec;
        g_state.every_n = (fields >= 3 && a2 > 0) ? a2 : 1;
        g_state.remaining = (fields >= 4 && a3 > 0) ? a3 : 0;
        printf("[%6ldms] op=CTL cmd=ERROR err=%s every=%d count=%d\n",
               elapsed_ms(), err_name(ec), g_state.every_n, g_state.remaining);
        fflush(stdout);
        return EOK;
    }

    if (strcmp(op, "short") == 0 && fields >= 2) {
        int sb = atoi(arg1);
        if (sb < 1) sb = 1;
        g_state.mode = CHAOS_MODE_SHORT;
        g_state.short_bytes = sb;
        g_state.every_n = (fields >= 3 && a2 > 0) ? a2 : 1;
        g_state.remaining = (fields >= 4 && a3 > 0) ? a3 : 0;
        printf("[%6ldms] op=CTL cmd=SHORT bytes=%d every=%d count=%d\n",
               elapsed_ms(), g_state.short_bytes, g_state.every_n, g_state.remaining);
        fflush(stdout);
        return EOK;
    }

    return EINVAL;
}

static int ctl_io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb) {
    int status;
    int nonblock = 0;
    char buf[128];
    size_t nbytes;

    if ((status = iofunc_write_verify(ctp, msg, ocb, &nonblock)) != EOK) {
        return status;
    }
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }

    nbytes = _IO_WRITE_GET_NBYTES(msg);
    if (nbytes == 0 || nbytes >= sizeof(buf)) {
        return EINVAL;
    }

    ssize_t r = resmgr_msgread(ctp, buf, nbytes, sizeof(msg->i));
    if (r < 0) {
        return errno;
    }
    buf[r] = '\0';

    int rc = apply_ctl_cmd(buf);
    if (rc != EOK) {
        return rc;
    }

    _IO_SET_WRITE_NBYTES(ctp, (int)nbytes);
    return EOK;
}

int main(void) {
    resmgr_attr_t resmgr_attr;
    dispatch_t *dpp;
    dispatch_context_t *ctp;
    resmgr_connect_funcs_t sensor_conn, ctl_conn;
    resmgr_io_funcs_t sensor_io, ctl_io;
    iofunc_attr_t sensor_attr, ctl_attr;
    int sensor_id, ctl_id;

    clock_gettime(CLOCK_MONOTONIC, &g_start_ts);
    signal(SIGINT, handle_sig);
    signal(SIGTERM, handle_sig);

    /* Open underlying /dev/sensor BEFORE attaching _RESMGR_FLAG_BEFORE */
    g_base_fd = open(CHAOS_SENSOR_PATH, O_RDONLY);
    if (g_base_fd < 0) {
        perror("open(" CHAOS_SENSOR_PATH ") before attach");
        return EXIT_FAILURE;
    }

    dpp = dispatch_create();
    if (dpp == NULL) {
        perror("dispatch_create");
        close(g_base_fd);
        return EXIT_FAILURE;
    }

    memset(&resmgr_attr, 0, sizeof(resmgr_attr));
    resmgr_attr.nparts_max = 1;
    resmgr_attr.msg_max_size = 2048;

    /* 1. Interpose on /dev/sensor */
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &sensor_conn,
                     _RESMGR_IO_NFUNCS, &sensor_io);
    sensor_conn.open = sensor_io_open;
    sensor_io.close_ocb = sensor_io_close_ocb;
    sensor_io.read = sensor_io_read;
    iofunc_attr_init(&sensor_attr, S_IFCHR | 0666, 0, 0);

    sensor_id = resmgr_attach(dpp, &resmgr_attr, CHAOS_SENSOR_PATH, _FTYPE_ANY,
                              _RESMGR_FLAG_BEFORE, &sensor_conn, &sensor_io, &sensor_attr);
    if (sensor_id == -1) {
        perror("resmgr_attach(" CHAOS_SENSOR_PATH ")");
        close(g_base_fd);
        return EXIT_FAILURE;
    }

    /* 2. Control endpoint /dev/chaos_ctl */
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &ctl_conn,
                     _RESMGR_IO_NFUNCS, &ctl_io);
    ctl_io.read = ctl_io_read;
    ctl_io.write = ctl_io_write;
    iofunc_attr_init(&ctl_attr, S_IFCHR | 0666, 0, 0);

    ctl_id = resmgr_attach(dpp, &resmgr_attr, CHAOS_CTL_PATH, _FTYPE_ANY,
                           0, &ctl_conn, &ctl_io, &ctl_attr);
    if (ctl_id == -1) {
        perror("resmgr_attach(" CHAOS_CTL_PATH ")");
        resmgr_detach(dpp, sensor_id, _RESMGR_DETACH_ALL);
        close(g_base_fd);
        return EXIT_FAILURE;
    }

    printf("[     0ms] chaos_rm ready: sensor=%s (_RESMGR_FLAG_BEFORE, base_fd=%d) ctl=%s\n",
           CHAOS_SENSOR_PATH, g_base_fd, CHAOS_CTL_PATH);
    fflush(stdout);

    ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        perror("dispatch_context_alloc");
        resmgr_detach(dpp, ctl_id, _RESMGR_DETACH_ALL);
        resmgr_detach(dpp, sensor_id, _RESMGR_DETACH_ALL);
        close(g_base_fd);
        return EXIT_FAILURE;
    }

    while (g_running) {
        if (dispatch_block(ctp) == NULL) {
            if (errno == EINTR) {
                continue;
            }
            perror("dispatch_block");
            break;
        }
        dispatch_handler(ctp);
    }

    resmgr_detach(dpp, ctl_id, _RESMGR_DETACH_ALL);
    resmgr_detach(dpp, sensor_id, _RESMGR_DETACH_ALL);
    close(g_base_fd);
    printf("[%6ldms] chaos_rm detached cleanly\n", elapsed_ms());
    return EXIT_SUCCESS;
}
