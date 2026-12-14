/**
 * @file telemetry_common.h
 * @brief Shared IPC message formats, pulse codes, and constants for the
 *        QNX 8.0 Real-Time Sensor Telemetry Resource Manager & Watchdog.
 */

#ifndef TELEMETRY_COMMON_H
#define TELEMETRY_COMMON_H

#include <stdint.h>
#include <sys/neutrino.h>
#include <sys/iomsg.h>

/* Resource Manager device path exposed in the QNX pathname space */
#define TELEMETRY_DEV_PATH      "/dev/telemetry"

/* Registered local IPC name for the Watchdog server (name_attach / name_open) */
#define WATCHDOG_NAME           "telemetry_watchdog"

/* Custom pulse codes (must be >= _PULSE_CODE_MINAVAIL) */
#define PULSE_CODE_WATCHDOG_TICK    (_PULSE_CODE_MINAVAIL + 0)
#define PULSE_CODE_HEARTBEAT        (_PULSE_CODE_MINAVAIL + 1)

/* Watchdog timing parameters */
#define WATCHDOG_TICK_NS            1000000000LL  /* 1.0 s periodic check */
#define WATCHDOG_TIMEOUT_SEC        3             /* Fault after 3 s silence */

/* IPC Message types sent to the Watchdog server */
#define MSG_TYPE_HEARTBEAT          0x0101
#define MSG_TYPE_QUERY_STATUS       0x0102

/* Telemetry sample structure */
typedef struct {
    uint32_t seq;
    uint64_t timestamp_ns;
    char     sensor_id[32];
    double   value;
    char     unit[16];
} telemetry_sample_t;

/* Message sent from Resource Manager or Client to Watchdog */
typedef struct {
    struct _pulse hdr; /* Allows receiving both pulses and messages in one buffer */
    uint16_t      type;
    uint32_t      seq;
    char          sensor_id[32];
    double        value;
} watchdog_msg_t;

/* Reply returned by Watchdog to callers */
typedef struct {
    uint32_t healthy;          /* 1 = OK, 0 = FAULT (heartbeat timeout) */
    uint32_t total_heartbeats;
    uint32_t missed_ticks;
    uint32_t last_seq;
} watchdog_reply_t;

#endif /* TELEMETRY_COMMON_H */
