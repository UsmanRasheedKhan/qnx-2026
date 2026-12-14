/**
 * @file telemetry_resmgr.c
 * @brief QNX 8.0 Resource Manager exposing /dev/telemetry.
 *
 * Demonstrates:
 *  - Correct QNX 8.0 header ordering (<sys/iofunc.h> BEFORE <sys/resmgr.h>)
 *  - dispatch_create(), iofunc_func_init(), iofunc_attr_init(), resmgr_attach()
 *  - Custom io_read and io_write handlers supporting POSIX tools (cat, echo)
 *  - Thread-safe telemetry state protected by pthread_mutex_t
 *  - Forwarding heartbeats to the Watchdog server via name_open() + MsgSend()
 */

/* IMPORTANT: <sys/iofunc.h> must be included before <sys/resmgr.h> */
#include <sys/iofunc.h>
#include <sys/resmgr.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "telemetry_common.h"

/* Global telemetry state shared across resource manager handlers */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static telemetry_sample_t g_latest = {
    .seq = 0,
    .timestamp_ns = 0,
    .sensor_id = "boot_sensor",
    .value = 0.0,
    .unit = "C"
};

/* Optional connection ID to the Watchdog server (-1 if not connected) */
static int g_watchdog_coid = -1;

static uint64_t get_monotonic_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void notify_watchdog(uint32_t seq, const char *sensor_id, double value)
{
    if (g_watchdog_coid == -1) {
        g_watchdog_coid = name_open(WATCHDOG_NAME, 0);
        if (g_watchdog_coid == -1) {
            return; /* Watchdog not running; operate standalone */
        }
    }

    watchdog_msg_t msg;
    watchdog_reply_t reply;
    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_TYPE_HEARTBEAT;
    msg.seq = seq;
    snprintf(msg.sensor_id, sizeof(msg.sensor_id), "%s", sensor_id);
    msg.value = value;

    if (MsgSend(g_watchdog_coid, &msg, sizeof(msg), &reply, sizeof(reply)) == -1) {
        name_close(g_watchdog_coid);
        g_watchdog_coid = -1;
    }
}

/**
 * Custom io_read handler: returns the latest telemetry sample as JSON.
 * Supports standard POSIX utilities like `cat /dev/telemetry`.
 */
static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int nonblock = 0;
    int status = iofunc_read_verify(ctp, msg, ocb, &nonblock);
    if (status != EOK) {
        return status;
    }

    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }

    char payload[256];
    pthread_mutex_lock(&g_lock);
    int total_len = snprintf(
        payload, sizeof(payload),
        "{\"seq\":%u,\"timestamp_ns\":%llu,\"sensor_id\":\"%s\",\"value\":%.3f,\"unit\":\"%s\"}\n",
        g_latest.seq,
        (unsigned long long)g_latest.timestamp_ns,
        g_latest.sensor_id,
        g_latest.value,
        g_latest.unit);
    pthread_mutex_unlock(&g_lock);

    if (total_len < 0) {
        return EIO;
    }

    /* Handle EOF when the caller has already read the full payload */
    if (ocb->offset >= total_len) {
        _IO_SET_READ_NBYTES(ctp, 0);
        return _RESMGR_NPARTS(0);
    }

    size_t nleft = (size_t)(total_len - ocb->offset);
    size_t nbytes = (msg->i.nbytes < nleft) ? msg->i.nbytes : nleft;

    ocb->offset += (off_t)nbytes;
    if (nbytes > 0) {
        ocb->attr->flags |= IOFUNC_ATTR_ATIME;
    }

    /* Reply synchronously before stack-allocated `payload` goes out of scope */
    MsgReply(ctp->rcvid, (int)nbytes, payload + (ocb->offset - (off_t)nbytes), nbytes);
    return _RESMGR_NOREPLY;
}

/**
 * Custom io_write handler: accepts "<sensor_id> <value> [unit]" text lines
 * (e.g. `echo "lidar_temp 42.5 C" > /dev/telemetry`).
 */
static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    int nonblock = 0;
    int status = iofunc_write_verify(ctp, msg, ocb, &nonblock);
    if (status != EOK) {
        return status;
    }

    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }

    size_t nbytes = _IO_WRITE_GET_NBYTES(msg);
    if (nbytes == 0) {
        _IO_SET_WRITE_NBYTES(ctp, 0);
        return _RESMGR_NPARTS(0);
    }

    char buf[256];
    size_t copy_len = (nbytes < sizeof(buf) - 1) ? nbytes : (sizeof(buf) - 1);
    int r = resmgr_msgget(ctp, buf, copy_len, sizeof(msg->i));
    if (r == -1) {
        return errno;
    }
    buf[copy_len] = '\0';

    char sensor[32] = "unknown";
    double val = 0.0;
    char unit[16] = "raw";
    int parsed = sscanf(buf, "%31s %lf %15s", sensor, &val, unit);
    if (parsed < 2) {
        return EINVAL;
    }

    uint32_t new_seq;
    pthread_mutex_lock(&g_lock);
    g_latest.seq++;
    new_seq = g_latest.seq;
    g_latest.timestamp_ns = get_monotonic_ns();
    snprintf(g_latest.sensor_id, sizeof(g_latest.sensor_id), "%s", sensor);
    g_latest.value = val;
    snprintf(g_latest.unit, sizeof(g_latest.unit), "%s", unit);
    pthread_mutex_unlock(&g_lock);

    notify_watchdog(new_seq, sensor, val);

    _IO_SET_WRITE_NBYTES(ctp, nbytes);
    ocb->attr->flags |= IOFUNC_ATTR_MTIME | IOFUNC_ATTR_CTIME;
    return _RESMGR_NPARTS(0);
}

int main(void)
{
    dispatch_t *dpp;
    resmgr_attr_t resmgr_attr;
    resmgr_connect_funcs_t connect_funcs;
    resmgr_io_funcs_t io_funcs;
    iofunc_attr_t io_attr;
    dispatch_context_t *ctp;
    int id;

    /* 1. Create the dispatch interface */
    dpp = dispatch_create();
    if (dpp == NULL) {
        perror("dispatch_create");
        return EXIT_FAILURE;
    }

    /* 2. Initialize default POSIX connect & I/O functions, then override read/write */
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs,
                     _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    io_funcs.write = io_write;

    /* 3. Initialize device attributes for a character device (0666) */
    iofunc_attr_init(&io_attr, S_IFCHR | 0666, NULL, NULL);

    memset(&resmgr_attr, 0, sizeof(resmgr_attr));
    resmgr_attr.nparts_max = 1;
    resmgr_attr.msg_max_size = 2048;

    /* 4. Attach /dev/telemetry to the QNX pathname space */
    id = resmgr_attach(dpp, &resmgr_attr, TELEMETRY_DEV_PATH, _FTYPE_ANY, 0,
                       &connect_funcs, &io_funcs, &io_attr);
    if (id == -1) {
        perror("resmgr_attach");
        dispatch_destroy(dpp);
        return EXIT_FAILURE;
    }

    /* 5. Allocate dispatch context and enter the event loop */
    ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        perror("dispatch_context_alloc");
        resmgr_detach(dpp, id, _RESMGR_DETACH_ALL);
        dispatch_destroy(dpp);
        return EXIT_FAILURE;
    }

    printf("[resmgr] Mounted %s (id=%d)\n", TELEMETRY_DEV_PATH, id);
    fflush(stdout);

    for (;;) {
        ctp = dispatch_block(ctp);
        if (ctp == NULL) {
            perror("dispatch_block");
            break;
        }
        dispatch_handler(ctp);
    }

    if (g_watchdog_coid != -1) {
        name_close(g_watchdog_coid);
    }
    dispatch_context_free(ctp);
    resmgr_detach(dpp, id, _RESMGR_DETACH_ALL);
    dispatch_destroy(dpp);
    return EXIT_SUCCESS;
}
