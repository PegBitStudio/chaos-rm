#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include <sys/resmgr.h>
#include <unistd.h>

#include "chaos_proto.h"

static volatile sig_atomic_t g_running = 1;
static unsigned long g_seq = 0;

static void handle_sig(int sig) {
    (void)sig;
    g_running = 0;
}

static int sensor_io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    int status;
    int nonblock = 0;
    char payload[96];
    char frame[128];
    int plen, len;
    size_t nbytes;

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

    g_seq++;
    /* Deterministic AMR obstacle distance oscillating safely between 180 and 300 cm */
    int dist_cm = 180 + (int)((g_seq * 15) % 120);
    plen = snprintf(payload, sizeof(payload), "seq=%lu;dist_cm=%d;", g_seq, dist_cm);
    if (plen < 0 || (size_t)plen >= sizeof(payload)) {
        return EIO;
    }

    uint8_t crc = amr_xor_crc(payload, (size_t)plen);
    len = snprintf(frame, sizeof(frame), "%scrc=%02X\n", payload, crc);
    if (len < 0) {
        return EIO;
    }
    if ((size_t)len > nbytes) {
        len = (int)nbytes;
    }

    MsgReply(ctp->rcvid, len, frame, (size_t)len);
    return _RESMGR_NOREPLY;
}

int main(void) {
    resmgr_attr_t resmgr_attr;
    dispatch_t *dpp;
    dispatch_context_t *ctp;
    resmgr_connect_funcs_t connect_funcs;
    resmgr_io_funcs_t io_funcs;
    iofunc_attr_t attr;
    int id;

    signal(SIGINT, handle_sig);
    signal(SIGTERM, handle_sig);

    dpp = dispatch_create();
    if (dpp == NULL) {
        perror("dispatch_create");
        return EXIT_FAILURE;
    }

    memset(&resmgr_attr, 0, sizeof(resmgr_attr));
    resmgr_attr.nparts_max = 1;
    resmgr_attr.msg_max_size = 2048;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs,
                     _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = sensor_io_read;

    iofunc_attr_init(&attr, S_IFCHR | 0666, 0, 0);

    id = resmgr_attach(dpp, &resmgr_attr, CHAOS_SENSOR_PATH, _FTYPE_ANY, 0,
                       &connect_funcs, &io_funcs, &attr);
    if (id == -1) {
        perror("resmgr_attach(" CHAOS_SENSOR_PATH ")");
        return EXIT_FAILURE;
    }

    printf("[sensor_rm] registered %s (id=%d)\n", CHAOS_SENSOR_PATH, id);
    fflush(stdout);

    ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        perror("dispatch_context_alloc");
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

    resmgr_detach(dpp, id, _RESMGR_DETACH_ALL);
    printf("[sensor_rm] detached %s\n", CHAOS_SENSOR_PATH);
    return EXIT_SUCCESS;
}
