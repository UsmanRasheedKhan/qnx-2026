# QNX 8.0 Codelab: Deterministic Real-Time Sensor Telemetry Resource Manager & IPC Watchdog

> **QNX Global Hackathon 2026** — Best Codelab / Tutorial Submission

Learn how to design, build, and deploy a **deterministic real-time sensor telemetry pipeline** on **QNX Neutrino RTOS 8.0** from scratch. You will implement a custom POSIX character device (`/dev/telemetry`) using the QNX Resource Manager framework and pair it with a priority-inheriting IPC Watchdog server powered by synchronous message passing and monotonic timer pulses.

## Read the Full Codelab

**[Start the Step-by-Step Codelab (`tutorial/CODELAB.md`)](tutorial/CODELAB.md)**

---

## Architecture Overview

```mermaid
flowchart LR
    CLI["POSIX Tools<br/>(cat / echo)"] -->|"open / read / write"| DEV["/dev/telemetry<br/>(Pathname Space)"]
    CLIENT["telemetry_client<br/>(POSIX + IPC)"] -->|"open / read / write"| DEV
    DEV -->|"dispatch_handler()"| RESMGR["telemetry_resmgr<br/>(io_read / io_write)"]
    RESMGR -->|"MsgSend(MSG_TYPE_HEARTBEAT)"| WD["telemetry_watchdog<br/>(name_attach / MsgReceive)"]
    CLIENT -->|"MsgSend(MSG_TYPE_QUERY_STATUS)"| WD
    TIMER["CLOCK_MONOTONIC<br/>1 Hz Timer"] -->|"SIGEV_PULSE_INIT"| WD
```

## Project Structure

```text
.
├── Makefile                    # Cross-compile for QNX 8.0 (x86_64 QEMU & aarch64le RPi)
├── README.md                   # Project overview & quick start
├── tutorial/
│   └── CODELAB.md              # Complete step-by-step QNX 8.0 Codelab
└── src/
    ├── telemetry_common.h      # Shared IPC message structs, pulse codes & constants
    ├── telemetry_watchdog.c    # Named IPC Watchdog server with 1 Hz timer pulses
    ├── telemetry_resmgr.c      # /dev/telemetry Resource Manager (io_read / io_write)
    └── telemetry_client.c      # POSIX + QNX IPC verification client
```

## Quick Start (QNX SDP 8.0)

1. **Source your QNX SDP 8.0 environment:**
   ```bash
   source ~/qnx800/qnxsdp-env.sh
   ```

2. **Cross-compile for your target:**
   ```bash
   # For QEMU (x86_64)
   make ARCH=x86_64

   # For Raspberry Pi 4 / 5 (ARM64)
   make ARCH=aarch64le
   ```

3. **Deploy binaries to your QNX 8.0 target and run:**
   ```bash
   # Terminal 1: Start the IPC Watchdog
   ./telemetry_watchdog &

   # Terminal 2: Start the /dev/telemetry Resource Manager
   ./telemetry_resmgr &

   # Terminal 3: Test via POSIX shell or the C client
   echo "lidar_temp 42.5 C" > /dev/telemetry
   cat /dev/telemetry
   ./telemetry_client imu_accel_z 9.81 m/s2
   ```

## Key QNX 8.0 Concepts Covered

- **Microkernel IPC**: Synchronous `MsgSend()`, `MsgReceive()`, `MsgReply()` with QNX 8.0's explicit `rcvid_t` type.
- **Named Services**: `name_attach()` and `name_open()` for location-transparent service discovery.
- **Pulses & Real-Time Timers**: `CLOCK_MONOTONIC` + `SIGEV_PULSE_INIT` (`rcvid == 0` non-blocking notifications).
- **Resource Managers**: `dispatch_create()`, `iofunc_func_init()`, `iofunc_attr_init()`, `resmgr_attach()`, and custom `io_read` / `io_write` handlers.
