/**
 * @file telemetry_client.c
 * @brief Client application demonstrating POSIX file I/O against /dev/telemetry
 *        and direct QNX 8.0 IPC status queries against the Watchdog server.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "telemetry_common.h"

static void query_watchdog_status(void)
{
    int coid = name_open(WATCHDOG_NAME, 0);
    if (coid == -1) {
        printf("[client] Watchdog '%s' not reachable (%s)\n",
               WATCHDOG_NAME, strerror(errno));
        return;
    }

    watchdog_msg_t req;
    watchdog_reply_t rep;
    memset(&req, 0, sizeof(req));
    req.type = MSG_TYPE_QUERY_STATUS;

    if (MsgSend(coid, &req, sizeof(req), &rep, sizeof(rep)) == -1) {
        perror("MsgSend");
    } else {
        printf("[client] Watchdog -> healthy=%u, heartbeats=%u, missed_ticks=%u, last_seq=%u\n",
               rep.healthy, rep.total_heartbeats, rep.missed_ticks, rep.last_seq);
    }

    name_close(coid);
}

int main(int argc, char *argv[])
{
    const char *sensor = (argc > 1) ? argv[1] : "imu_accel_z";
    double value = (argc > 2) ? atof(argv[2]) : 9.81;
    const char *unit = (argc > 3) ? argv[3] : "m/s2";

    /* 1. Write a telemetry sample via standard POSIX open/write */
    int fd = open(TELEMETRY_DEV_PATH, O_WRONLY);
    if (fd == -1) {
        perror("open(O_WRONLY) " TELEMETRY_DEV_PATH);
        return EXIT_FAILURE;
    }

    char out_buf[128];
    int len = snprintf(out_buf, sizeof(out_buf), "%s %.3f %s\n", sensor, value, unit);
    if (write(fd, out_buf, (size_t)len) == -1) {
        perror("write");
        close(fd);
        return EXIT_FAILURE;
    }
    close(fd);
    printf("[client] Wrote sample: %s", out_buf);

    /* 2. Read back the formatted JSON telemetry state via POSIX open/read */
    fd = open(TELEMETRY_DEV_PATH, O_RDONLY);
    if (fd == -1) {
        perror("open(O_RDONLY) " TELEMETRY_DEV_PATH);
        return EXIT_FAILURE;
    }

    char in_buf[256];
    ssize_t nread = read(fd, in_buf, sizeof(in_buf) - 1);
    if (nread > 0) {
        in_buf[nread] = '\0';
        printf("[client] Read from %s: %s", TELEMETRY_DEV_PATH, in_buf);
    } else if (nread == -1) {
        perror("read");
    }
    close(fd);

    /* 3. Query Watchdog health directly over QNX IPC */
    query_watchdog_status();

    return EXIT_SUCCESS;
}
