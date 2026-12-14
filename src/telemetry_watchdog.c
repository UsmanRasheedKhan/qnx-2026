/**
 * @file telemetry_watchdog.c
 * @brief Deterministic Real-Time IPC Watchdog Server for QNX 8.0.
 *
 * Demonstrates:
 *  - Named channel registration via name_attach()
 *  - Periodic CLOCK_MONOTONIC timer delivering QNX pulses (SIGEV_PULSE_INIT)
 *  - QNX 8.0 explicit rcvid_t handling in MsgReceive()
 *  - Synchronous MsgReply() for health status queries and heartbeats
 */

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/dispatch.h>
#include <sys/netmgr.h>
#include <sys/neutrino.h>
#include <sys/siginfo.h>

#include "telemetry_common.h"

static uint64_t monotonic_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec;
}

int main(void)
{
    name_attach_t *attach;
    int timer_coid;
    struct sigevent ev;
    timer_t timer_id;
    struct itimerspec itime;

    /* 1. Register a named channel in /dev/name/local/telemetry_watchdog */
    attach = name_attach(NULL, WATCHDOG_NAME, 0);
    if (attach == NULL) {
        perror("name_attach");
        return EXIT_FAILURE;
    }

    /* 2. Create a side-channel connection to our own channel for timer pulses */
    timer_coid = ConnectAttach(ND_LOCAL_NODE, 0, attach->chid, _NTO_SIDE_CHANNEL, 0);
    if (timer_coid == -1) {
        perror("ConnectAttach");
        name_detach(attach, 0);
        return EXIT_FAILURE;
    }

    /* 3. Configure a 1 Hz monotonic timer delivering a priority-inheriting pulse */
    SIGEV_PULSE_INIT(&ev, timer_coid, SIGEV_PULSE_PRIO_INHERIT,
                     PULSE_CODE_WATCHDOG_TICK, 0);

    if (timer_create(CLOCK_MONOTONIC, &ev, &timer_id) == -1) {
        perror("timer_create");
        ConnectDetach(timer_coid);
        name_detach(attach, 0);
        return EXIT_FAILURE;
    }

    itime.it_value.tv_sec = 1;
    itime.it_value.tv_nsec = 0;
    itime.it_interval.tv_sec = 1;
    itime.it_interval.tv_nsec = 0;
    if (timer_settime(timer_id, 0, &itime, NULL) == -1) {
        perror("timer_settime");
        timer_delete(timer_id);
        ConnectDetach(timer_coid);
        name_detach(attach, 0);
        return EXIT_FAILURE;
    }

    printf("[watchdog] Listening on name '%s' (chid=%d, timeout=%ds)\n",
           WATCHDOG_NAME, attach->chid, WATCHDOG_TIMEOUT_SEC);
    fflush(stdout);

    uint32_t total_heartbeats = 0;
    uint32_t missed_ticks = 0;
    uint32_t last_seq = 0;
    uint32_t healthy = 1;
    uint64_t last_hb_sec = monotonic_sec();

    /* 4. Deterministic Receive-Process-Reply loop */
    for (;;) {
        watchdog_msg_t msg;
        rcvid_t rcvid = MsgReceive(attach->chid, &msg, sizeof(msg), NULL);

        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("MsgReceive");
            break;
        }

        /* rcvid == 0 indicates a kernel/timer pulse rather than a client message */
        if (rcvid == 0) {
            switch (msg.hdr.code) {
            case _PULSE_CODE_DISCONNECT:
                ConnectDetach(msg.hdr.scoid);
                break;

            case PULSE_CODE_WATCHDOG_TICK: {
                uint64_t now = monotonic_sec();
                if ((now - last_hb_sec) > WATCHDOG_TIMEOUT_SEC) {
                    if (healthy) {
                        fprintf(stderr,
                                "[watchdog] FAULT: No telemetry heartbeat for %llu s!\n",
                                (unsigned long long)(now - last_hb_sec));
                    }
                    healthy = 0;
                    missed_ticks++;
                }
                break;
            }

            case PULSE_CODE_HEARTBEAT:
                total_heartbeats++;
                last_hb_sec = monotonic_sec();
                healthy = 1;
                break;

            default:
                break;
            }
            continue;
        }

        /* rcvid > 0: Handle name_open() _IO_CONNECT and synchronous client messages */
        if (msg.hdr.type == _IO_CONNECT) {
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }

        if (msg.type == MSG_TYPE_HEARTBEAT) {
            total_heartbeats++;
            last_seq = msg.seq;
            last_hb_sec = monotonic_sec();
            if (!healthy) {
                printf("[watchdog] RECOVERED: Telemetry heartbeat resumed (seq=%u)\n",
                       last_seq);
            }
            healthy = 1;

            watchdog_reply_t reply = {
                .healthy = healthy,
                .total_heartbeats = total_heartbeats,
                .missed_ticks = missed_ticks,
                .last_seq = last_seq
            };
            MsgReply(rcvid, EOK, &reply, sizeof(reply));
        } else if (msg.type == MSG_TYPE_QUERY_STATUS) {
            watchdog_reply_t reply = {
                .healthy = healthy,
                .total_heartbeats = total_heartbeats,
                .missed_ticks = missed_ticks,
                .last_seq = last_seq
            };
            MsgReply(rcvid, EOK, &reply, sizeof(reply));
        } else {
            MsgError(rcvid, ENOSYS);
        }
    }

    timer_delete(timer_id);
    ConnectDetach(timer_coid);
    name_detach(attach, 0);
    return EXIT_SUCCESS;
}
