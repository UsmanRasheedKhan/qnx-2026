# Codelab: Build a Deterministic Real-Time Sensor Telemetry Resource Manager & IPC Watchdog on QNX 8.0

**Duration:** ~45 minutes  
**Target OS:** QNX Neutrino RTOS 8.0 (QNX SDP 8.0)  
**Targets:** QEMU (`x86_64`) or Raspberry Pi 4 / 5 (`aarch64le`)  
**Prerequisites:** Basic C programming and POSIX file I/O familiarity

---

## 1. Overview & Why This Matters

In safety-critical **automotive ADAS, robotics, medical devices, and industrial automation**, sensor pipelines cannot afford silent hangs or unbounded garbage-collection pauses. A LiDAR or IMU driver that stops updating must be detected within a strict, deterministic time budget.

In **QNX 8.0**, user-space drivers are isolated processes called **Resource Managers**. Instead of running inside the kernel (where a driver bug crashes the entire OS), a Resource Manager registers a path such as `/dev/telemetry` in the POSIX pathname space and communicates with clients via **synchronous microkernel message passing (IPC)**.

By the end of this codelab, you will build:
1. **`telemetry_watchdog`** — A named QNX IPC server (`name_attach`) driven by a `CLOCK_MONOTONIC` 1 Hz timer pulse that detects missed sensor heartbeats within 3 seconds.
2. **`telemetry_resmgr`** — A QNX 8.0 Resource Manager exposing `/dev/telemetry` with custom `io_read` and `io_write` handlers that work with standard POSIX tools (`cat`, `echo`) and forward heartbeats to the watchdog.
3. **`telemetry_client`** — A C client combining POSIX `open`/`read`/`write` calls with direct `MsgSend` health queries.

---

## 2. System Architecture & IPC Flow

### Component Architecture

```mermaid
flowchart TB
    subgraph UserSpace["QNX 8.0 User Space (Isolated Processes)"]
        SHELL["POSIX Shell<br/>cat / echo"] -->|"open() / read() / write()"| DEV["/dev/telemetry"]
        CLIENT["telemetry_client"] -->|"POSIX I/O"| DEV
        DEV -->|"dispatch_block() / dispatch_handler()"| RESMGR["telemetry_resmgr"]
        RESMGR -->|"MsgSend(MSG_TYPE_HEARTBEAT)"| WD["telemetry_watchdog"]
        CLIENT -->|"MsgSend(MSG_TYPE_QUERY_STATUS)"| WD
        TIMER["CLOCK_MONOTONIC Timer<br/>(1 Hz)"] -->|"SIGEV_PULSE_INIT"| WD
    end
    subgraph Microkernel["QNX 8.0 Microkernel (procnto-smp)"]
        IPC["Synchronous Message Passing & Pulses<br/>(Priority Inheritance)"]
    end
    RESMGR --- IPC
    WD --- IPC
```

### Synchronous IPC & Pulse Sequence

```mermaid
sequenceDiagram
    participant Client as telemetry_client / shell
    participant ResMgr as telemetry_resmgr (/dev/telemetry)
    participant Watchdog as telemetry_watchdog
    participant Timer as CLOCK_MONOTONIC (1 Hz)

    Timer->>Watchdog: Pulse (rcvid == 0, PULSE_CODE_WATCHDOG_TICK)
    Note over Watchdog: Checks elapsed time since last heartbeat

    Client->>ResMgr: write("/dev/telemetry", "lidar_temp 42.5 C")
    activate ResMgr
    ResMgr->>Watchdog: MsgSend(MSG_TYPE_HEARTBEAT, seq=1)
    activate Watchdog
    Watchdog-->>ResMgr: MsgReply(EOK, healthy=1)
    deactivate Watchdog
    ResMgr-->>Client: _IO_SET_WRITE_NBYTES(nbytes)
    deactivate ResMgr

    Client->>Watchdog: MsgSend(MSG_TYPE_QUERY_STATUS)
    Watchdog-->>Client: MsgReply(EOK, healthy=1, heartbeats=1)
```

---

## 3. Step 1 — Set Up QNX 8.0 Target & `qcc` Toolchain

1. **Install QNX SDP 8.0 & Quick Start Target Image (QSTI)** via **QNX Software Center (QSC)**:
   - For **QEMU (x86_64)**: install `com.qnx.qnx800.quickstart.qemu` (image located under `~/qnx800/images/qemu/`).
   - For **Raspberry Pi 4 / 5 (ARM64)**: install `com.qnx.qnx800.quickstart`.
2. **Initialize the QNX 8.0 build environment** in your host terminal:
   ```bash
   source ~/qnx800/qnxsdp-env.sh
   qcc -V
   ```
3. **Boot your QNX 8.0 target** (QEMU script or Raspberry Pi SD card) and verify SSH/serial access:
   ```bash
   uname -a
   # Expected: QNX qnxpi 8.0.0 ... (aarch64le or x86_64)
   ```

---

## 4. Step 2 — Define Shared IPC Contracts (`src/telemetry_common.h`)

In QNX 8.0, a server receiving **both** synchronous messages (`rcvid > 0`) and asynchronous kernel pulses (`rcvid == 0`) places `struct _pulse hdr;` as the **first member** of its receive buffer.

Create `src/telemetry_common.h`:

```c
#ifndef TELEMETRY_COMMON_H
#define TELEMETRY_COMMON_H

#include <stdint.h>
#include <sys/neutrino.h>
#include <sys/iomsg.h>

#define TELEMETRY_DEV_PATH      "/dev/telemetry"
#define WATCHDOG_NAME           "telemetry_watchdog"

/* Custom pulse codes must be >= _PULSE_CODE_MINAVAIL */
#define PULSE_CODE_WATCHDOG_TICK    (_PULSE_CODE_MINAVAIL + 0)
#define PULSE_CODE_HEARTBEAT        (_PULSE_CODE_MINAVAIL + 1)

#define WATCHDOG_TIMEOUT_SEC        3

#define MSG_TYPE_HEARTBEAT          0x0101
#define MSG_TYPE_QUERY_STATUS       0x0102

typedef struct {
    uint32_t seq;
    uint64_t timestamp_ns;
    char     sensor_id[32];
    double   value;
    char     unit[16];
} telemetry_sample_t;

typedef struct {
    struct _pulse hdr; /* Must be first to receive pulses and messages in one buffer */
    uint16_t      type;
    uint32_t      seq;
    char          sensor_id[32];
    double        value;
} watchdog_msg_t;

typedef struct {
    uint32_t healthy;
    uint32_t total_heartbeats;
    uint32_t missed_ticks;
    uint32_t last_seq;
} watchdog_reply_t;

#endif
```

> **QNX 8.0 Note:** QNX 8.0 introduces the explicit `rcvid_t` type for receive IDs returned by `MsgReceive()` and passed to `MsgReply()` / `MsgError()`. Always use `rcvid_t` instead of `int` for QNX 8.0 portability.

---

## 5. Step 3 — Build the Deterministic IPC Watchdog (`src/telemetry_watchdog.c`)

The watchdog demonstrates three core QNX 8.0 patterns:
1. **`name_attach(NULL, WATCHDOG_NAME, 0)`**: Registers `/dev/name/local/telemetry_watchdog` so clients can find it without hardcoding PIDs or channel IDs.
2. **`SIGEV_PULSE_INIT` + `timer_create(CLOCK_MONOTONIC, ...)`**: Delivers a non-blocking 1 Hz pulse to the watchdog's channel via a self-attached side-channel connection (`ConnectAttach(ND_LOCAL_NODE, 0, attach->chid, _NTO_SIDE_CHANNEL, 0)`).
3. **`MsgReceive()` branching on `rcvid`**:
   - `rcvid == 0`: Kernel or timer pulse (`msg.hdr.code`). Never call `MsgReply()` on a pulse!
   - `rcvid > 0`: Client `MsgSend()` request. Process and call `MsgReply(rcvid, EOK, &reply, sizeof(reply))` to unblock the caller.

Key loop in `src/telemetry_watchdog.c`:

```c
rcvid_t rcvid = MsgReceive(attach->chid, &msg, sizeof(msg), NULL);
if (rcvid == 0) {
    if (msg.hdr.code == _PULSE_CODE_DISCONNECT) {
        ConnectDetach(msg.hdr.scoid);
    } else if (msg.hdr.code == PULSE_CODE_WATCHDOG_TICK) {
        if ((monotonic_sec() - last_hb_sec) > WATCHDOG_TIMEOUT_SEC) {
            healthy = 0;
            missed_ticks++;
        }
    }
    continue;
}
/* rcvid > 0: Handle MSG_TYPE_HEARTBEAT / MSG_TYPE_QUERY_STATUS and MsgReply() */
```

See the complete implementation in [src/telemetry_watchdog.c](../src/telemetry_watchdog.c).

---

## 6. Step 4 — Build the `/dev/telemetry` Resource Manager (`src/telemetry_resmgr.c`)

### Critical QNX Header Ordering Rule

In QNX 8.0, **`<sys/iofunc.h>` must be included before `<sys/resmgr.h>`** so that `iofunc_attr_t` and `iofunc_ocb_t` are defined before `resmgr.h` binds `RESMGR_ATTR_T` and `RESMGR_OCB_T`:

```c
#include <sys/iofunc.h>
#include <sys/resmgr.h>
#include <sys/dispatch.h>
```

### Resource Manager Lifecycle

1. **`dispatch_create()`** creates the dispatch handle.
2. **`iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs)`** populates POSIX defaults (`open`, `close`, `stat`, `lseek`), and we override `io_funcs.read = io_read;` and `io_funcs.write = io_write;`.
3. **`iofunc_attr_init(&io_attr, S_IFCHR | 0666, NULL, NULL)`** configures `/dev/telemetry` as a read/write character device.
4. **`resmgr_attach(dpp, &resmgr_attr, "/dev/telemetry", _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &io_attr)`** mounts the device into the QNX pathname space.
5. **`dispatch_context_alloc(dpp)`** + **`dispatch_block(ctp)`** / **`dispatch_handler(ctp)`** runs the event loop.

### Implementing `io_read` and `io_write`

- In **`io_read`**:
  - Verify permissions with `iofunc_read_verify(ctp, msg, ocb, &nonblock)`.
  - Check `ocb->offset >= total_len` and return `0` bytes (`_IO_SET_READ_NBYTES(ctp, 0); return _RESMGR_NPARTS(0);`) so tools like `cat` see EOF and exit cleanly.
  - Advance `ocb->offset += nbytes` and reply synchronously with `MsgReply(ctp->rcvid, (int)nbytes, payload + offset_before, nbytes); return _RESMGR_NOREPLY;` so the stack-allocated `payload` buffer is copied before `io_read` returns.
- In **`io_write`**:
  - Verify permissions with `iofunc_write_verify(ctp, msg, ocb, &nonblock)`.
  - Extract the payload with `resmgr_msgget(ctp, buf, copy_len, sizeof(msg->i))`.
  - Parse `<sensor_id> <value> [unit]`, update the mutex-protected `g_latest` sample, notify the watchdog via `name_open(WATCHDOG_NAME, 0)` + `MsgSend()`, and return `_IO_SET_WRITE_NBYTES(ctp, nbytes)`.

See the complete implementation in [src/telemetry_resmgr.c](../src/telemetry_resmgr.c).

---

## 7. Step 5 — Build, Deploy & Test on QNX 8.0

### 1. Cross-Compile with `Makefile`

```bash
# Source QNX SDP 8.0 environment
source ~/qnx800/qnxsdp-env.sh

# Build for QEMU (x86_64)
make ARCH=x86_64

# Or build for Raspberry Pi 4 / 5 (aarch64le)
make ARCH=aarch64le
```

This produces three binaries in `bin/<ARCH>/`:
- `telemetry_watchdog`
- `telemetry_resmgr`
- `telemetry_client`

### 2. Copy Binaries to Your QNX 8.0 Target

```bash
scp bin/x86_64/telemetry_* qnxuser@<target-ip>:/tmp/
```

### 3. Run & Verify End-to-End

On the QNX 8.0 target:

```bash
# Start the Watchdog and Resource Manager in the background
/tmp/telemetry_watchdog &
/tmp/telemetry_resmgr &

# Verify /dev/telemetry is mounted
ls -l /dev/telemetry

# Write a sensor reading using standard POSIX echo
echo "lidar_temp 42.5 C" > /dev/telemetry

# Read back the JSON telemetry frame using cat
cat /dev/telemetry
# Output: {"seq":1,"timestamp_ns":18492014500,"sensor_id":"lidar_temp","value":42.500,"unit":"C"}

# Run the C client (writes sample, reads back, and queries Watchdog IPC)
/tmp/telemetry_client imu_accel_z 9.81 m/s2
# Output:
# [client] Wrote sample: imu_accel_z 9.810 m/s2
# [client] Read from /dev/telemetry: {"seq":2,"timestamp_ns":...,"sensor_id":"imu_accel_z","value":9.810,"unit":"m/s2"}
# [client] Watchdog -> healthy=1, heartbeats=2, missed_ticks=0, last_seq=2
```

### 4. Test Deterministic Fault Detection

Wait 4 seconds without writing to `/dev/telemetry`. The `CLOCK_MONOTONIC` 1 Hz timer pulse triggers in `telemetry_watchdog`, which logs:

```text
[watchdog] FAULT: No telemetry heartbeat for 4 s!
```

Write another sample (`echo "imu_accel_z 9.80 m/s2" > /dev/telemetry`), and the watchdog immediately recovers:

```text
[watchdog] RECOVERED: Telemetry heartbeat resumed (seq=3)
```

---

## 8. Determinism Tips & Common Pitfalls

- **Real-time scheduling:** On production targets, launch `telemetry_watchdog` at a higher `SCHED_FIFO` priority than non-critical tasks (e.g. `on -p 20f /tmp/telemetry_watchdog`). Because QNX IPC supports **priority inheritance**, `telemetry_resmgr` automatically inherits priority when servicing high-priority clients.
- **Header order:** Putting `<sys/resmgr.h>` before `<sys/iofunc.h>` causes compilation errors or mismatched `iofunc_attr_t` definitions.
- **EOF in `io_read`:** Forgetting to check and advance `ocb->offset` causes `cat /dev/telemetry` to loop infinitely.
- **Pulses vs. Messages:** Never call `MsgReply()` when `MsgReceive()` returns `rcvid == 0`.

---

## Next Steps

- Extend `telemetry_resmgr.c` with a lock-free ring buffer to stream historical samples.
- Add `procnto-smp` CPU pinning (`ThreadCtl(_NTO_TCTL_RUNMASK, ...)`) for multi-core Raspberry Pi 5 isolation.
