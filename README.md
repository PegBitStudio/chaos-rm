# `chaos-rm` — QNX 8.0 Pathname-Interposition Fault-Injection Lab

**`chaos-rm`** is a deterministic fault-injection proxy for QNX OS 8.0 that demonstrates user-space pathname interposition (`_RESMGR_FLAG_BEFORE`) on `/dev/sensor` without modifying the client or underlying sensor driver.

> **Tutorial:** See [CODELAB.md](CODELAB.md) for a step-by-step walkthrough of how QNX pathname interposition works, why `_RESMGR_FLAG_BEFORE` does not auto-forward, and how to avoid pass-through deadlocks.

---

## Architecture & Scope

```text
Normal:      [sensor_client] --------------------------------> [/dev/sensor (sensor_rm)]
Interposed:  [sensor_client] ---> [/dev/sensor (chaos_rm)] --> [/dev/sensor (sensor_rm)]
                                    ^  ^
                                    |  +-- /dev/chaos_ctl  <-- [chaosctl]
                                    +----- pre-opened base_fd (opened BEFORE attach)
```

### Key QNX 8.0 Mechanisms Used
- `resmgr_attach()` with `_RESMGR_FLAG_BEFORE` to place `chaos_rm` ahead of `sensor_rm` in QNX's pathname resolution order for new `open("/dev/sensor", ...)` calls.
- Pre-opening the underlying `/dev/sensor` (`base_fd`) **before** calling `resmgr_attach(..., _RESMGR_FLAG_BEFORE, ...)` so `chaos_rm` does not recurse onto itself.
- Local `io_open` and `io_close_ocb` handling in `chaos_rm`, with `io_read` proxying through `base_fd` (explicitly **single-client** for v1, enforcing `EBUSY` on concurrent opens).
- A secondary control Resource Manager endpoint (`/dev/chaos_ctl`) controlled via `chaosctl`.
- `dispatch_create()`, `dispatch_block()`, `dispatch_handler()`, `iofunc_*`, `MsgReply()`, and `resmgr_detach()`.

### Honest Scope Boundaries
- Designed as a bounded, single-client fault-injection lab on `/dev/sensor` (not a universal multi-client transparent proxy for arbitrary system drivers).
- Existing open file descriptors remain bound to whichever Resource Manager handled their `open()`; clients must open `/dev/sensor` after `chaos_rm` attaches and reopen `/dev/sensor` after `chaos_rm` detaches.

---

## Platform, Toolchain & Target

- **QNX Version:** QNX OS 8.0.0 (QNX SDP 8.0)
- **Target:** QEMU `x86_64` (`QNX noname 8.0.0 x86pc x86_64` via `mkqnximage --type=qemu`)
- **Host:** Ubuntu 24.04 (native or WSL2 with `/dev/kvm`)
- **Toolchain:** `qcc -Vgcc_ntox86_64 -Wall -Wextra -O2`

---

## Build & Run

### 1. Cross-Compile
```bash
source ~/qnx800/qnxsdp-env.sh
make
```
Outputs in `build/`:
- `build/sensor_rm` — simulated `/dev/sensor` Resource Manager
- `build/chaos_rm` — `_RESMGR_FLAG_BEFORE` fault-injection proxy + `/dev/chaos_ctl`
- `build/chaosctl` — live fault-profile CLI
- `build/sensor_client` — unmodified-path client logging RTT, short reads, and recovery

### 2. Run the Guided Demo on QNX 8.0 QEMU
```bash
# Assuming QEMU is running with SSH forwarded to 127.0.0.1:2222
bash scripts/run_demo.sh
```

### 3. Run the Automated Audit Suite
```bash
make audit
```

---

## `chaosctl` Commands

```text
chaosctl status
chaosctl clear
chaosctl delay <ms> [--every N] [--count C]          # Capped at 2000 ms
chaosctl error <EIO|ETIMEDOUT|EAGAIN> [--every N] [--count C]
chaosctl short <bytes> [--every N] [--count C]       # Partial read (0 < bytes < nbytes), not 0/EOF
```

---

## License
MIT — see [LICENSE](LICENSE).
