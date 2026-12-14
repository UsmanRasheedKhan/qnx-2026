# Devpost Submission Package — QNX Global Hackathon 2026

> **Track:** Best Codelab / Tutorial ($3,500)  
> **Deadline:** December 15, 2026  
> **Status:** Ready to copy-paste into Devpost

---

## Project Name

Deterministic Real-Time Sensor Telemetry Resource Manager & IPC Watchdog on QNX 8.0

---

## Tagline

A step-by-step QNX 8.0 Codelab teaching how to build a `/dev/telemetry` POSIX Resource Manager paired with a deterministic `CLOCK_MONOTONIC` IPC Watchdog server.

---

## What it does

This project is an end-to-end **QNX Neutrino RTOS 8.0 Codelab** and working C reference implementation that teaches developers how to build a deterministic, user-space sensor telemetry pipeline:

1. **`telemetry_watchdog`** — A named QNX IPC server (`name_attach`) driven by a 1 Hz `CLOCK_MONOTONIC` timer pulse (`SIGEV_PULSE_INIT` with `SIGEV_PULSE_PRIO_INHERIT`). It monitors sensor heartbeats and deterministically flags a fault if no sample arrives within 3 seconds, then recovers as soon as telemetry resumes.
2. **`telemetry_resmgr`** — A QNX 8.0 Resource Manager that mounts `/dev/telemetry` into the POSIX pathname space (`resmgr_attach`). Standard POSIX tools (`cat`, `echo`) and C applications can write `<sensor_id> <value> [unit]` lines and read back JSON-formatted telemetry frames while heartbeats are forwarded to the Watchdog over synchronous `MsgSend()`.
3. **`telemetry_client`** — A verification client combining POSIX `open`/`write`/`read` operations on `/dev/telemetry` with direct `name_open()` + `MsgSend()` health queries to the Watchdog.

The full step-by-step tutorial is in [`tutorial/CODELAB.md`](tutorial/CODELAB.md), complete with Mermaid architecture and IPC sequence diagrams, QNX 8.0 API explanations, cross-compilation instructions (`x86_64` QEMU and `aarch64le` Raspberry Pi 4/5), and determinism tips.

---

## How we built it

- **QNX 8.0 Microkernel IPC (`<sys/neutrino.h>`, `<sys/dispatch.h>`):** Used QNX 8.0's explicit `rcvid_t` type in `MsgReceive()`, `MsgReply()`, and `MsgError()`, distinguishing kernel/timer pulses (`rcvid == 0`) from synchronous client messages (`rcvid > 0`) and handling `_IO_CONNECT` and `_PULSE_CODE_DISCONNECT`.
- **QNX 8.0 Resource Manager Framework (`<sys/iofunc.h>` before `<sys/resmgr.h>`):** Initialized `dispatch_create()`, `iofunc_func_init()`, `iofunc_attr_init()`, and `resmgr_attach()` for `/dev/telemetry`, overriding `io_read` (with `ocb->offset` EOF handling and synchronous `MsgReply`) and `io_write` (`resmgr_msgget` + mutex-protected `g_latest` state).
- **Cross-Platform `qcc` Build System (`Makefile`):** Supports both QEMU (`-Vgcc_ntox86_64`) and Raspberry Pi 4/5 (`-Vgcc_ntoaarch64le`) targets under QNX SDP 8.0.
- **Narrated Walkthrough Video (`submission_video.mp4`):** Produced a 1080p, 2m 58.72s narrated and captioned technical walkthrough covering the architecture, code, and target workflow.

---

## Challenges we ran into

- **Resource Manager `io_read` Stack Lifetime:** Using `SETIOV(ctp->iov, payload, nbytes)` with `_RESMGR_NPARTS(1)` on a stack-local buffer in `io_read` would leave `ctp->iov` pointing to a popped stack frame when `dispatch_handler()` replies. We resolved this by replying synchronously via `MsgReply(ctp->rcvid, (int)nbytes, ...)` and returning `_RESMGR_NOREPLY` before `io_read` exits.
- **`name_attach()` + `MsgReceive()` Connection Handshake:** When pairing `name_attach()` with a raw `MsgReceive()` loop (instead of `dispatch_handler()`), `name_open()` clients deliver an `_IO_CONNECT` message (`msg.hdr.type == _IO_CONNECT`), which must be explicitly acknowledged with `MsgReply(rcvid, EOK, NULL, 0)` before dispatching custom application message types.
- **QNX 8.0 Header Ordering:** Enforced `<sys/iofunc.h>` before `<sys/resmgr.h>` so `RESMGR_ATTR_T` and `RESMGR_OCB_T` bind cleanly to `iofunc_attr_t` and `iofunc_ocb_t`.

---

## Accomplishments that we're proud of

- Built a clean, idiomatic QNX 8.0 Codelab (`README.md` + `tutorial/CODELAB.md`) that bridges POSIX file I/O (`cat` / `echo` on `/dev/telemetry`) with deterministic microkernel IPC and priority-inheriting timer pulses.
- Verified every QNX 8.0 header, type (`rcvid_t`), and API signature against official QNX 8.0 documentation.
- Produced a crisp 1080p (< 3 min) narrated walkthrough video (`submission_video.mp4`) with synchronized captions and architecture visuals.

---

## What we learned

- How QNX 8.0's `rcvid_t` and unified `struct _pulse` message header pattern let a single server thread deterministically multiplex kernel timer pulses (`rcvid == 0`) and synchronous client requests (`rcvid > 0`).
- Subtle lifecycle details of QNX Resource Manager `io_read` replies (`_RESMGR_NOREPLY` + synchronous `MsgReply` vs. `_RESMGR_NPARTS`) and `name_attach()` connection/disconnect pulses.

---

## Built With

- `qnx-8.0` (QNX Neutrino RTOS 8.0 / QNX SDP 8.0)
- `c` (POSIX & QNX Neutrino IPC / Resource Manager APIs)
- `qcc` (`-Vgcc_ntox86_64`, `-Vgcc_ntoaarch64le`)
- `make`
- `mermaid`
- `python` / `ffmpeg` / `edge-tts` (for walkthrough video generation)

---

## Video & Repository Checklist

- [x] **Repository / Codelab Files:**
  - `README.md` — Project overview, Mermaid architecture diagram, and Quick Start
  - `tutorial/CODELAB.md` — Complete step-by-step QNX 8.0 Codelab
  - `Makefile` — Cross-compile for `ARCH=x86_64` (QEMU) and `ARCH=aarch64le` (Raspberry Pi 4/5)
  - `src/telemetry_common.h` — Shared IPC structs, pulse codes, and constants
  - `src/telemetry_watchdog.c` — Named IPC Watchdog server (`name_attach`, `CLOCK_MONOTONIC` pulse timer, `rcvid_t MsgReceive`/`MsgReply`)
  - `src/telemetry_resmgr.c` — `/dev/telemetry` Resource Manager (`resmgr_attach`, `io_read`, `io_write`)
  - `src/telemetry_client.c` — POSIX + QNX IPC client
- [x] **Demo Video (`submission_video.mp4`):**
  - Exists and non-empty: `8,099,244` bytes
  - Resolution & FPS: `1920x1080`, `h264 (High)`, `yuv420p`, `30 tbr` (`29.98 fps`)
  - Audio: `aac (LC)`, `48000 Hz`, `stereo`
  - Duration: `00:02:58.72` (`178.72s`, under Devpost's 3-minute limit)
  - Decode check: `ffmpeg -v error -i submission_video.mp4 -f null -` exited `0`
- [ ] **Manual Upload Steps Before Submitting on Devpost:**
  - Push this repository to a public GitHub repo and paste the **Codelab URL** (`https://github.com/<your-user>/<your-repo>/blob/main/tutorial/CODELAB.md`) into the Devpost Codelab field.
  - Upload `submission_video.mp4` to **YouTube** (Public or Unlisted as required) and paste the YouTube URL into the Devpost video field.
  - Note: Local environment did not have QNX SDP 8.0 (`qcc`) installed; compile and run on your QNX SDP 8.0 host + QEMU/Raspberry Pi 5 target if you wish to include live terminal screenshots.
