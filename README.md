# `chaos-rm` — QNX 8.0 AMR Range-Sensor Reliability & Pathname-Interposition Lab

**`chaos-rm`** proves whether an Autonomous Mobile Robot (AMR) obstacle-range controller on **QNX OS 8.0** enforces its safety contract when `/dev/range_sensor` returns late, dropped, or truncated frames—without modifying the sensor driver or recompiling the target device path.

> **Tutorial:** See [CODELAB.md](CODELAB.md) for the step-by-step walkthrough of `_RESMGR_FLAG_BEFORE` pathname interposition, avoiding pass-through deadlocks, and verifying the AMR safety contract.

---

## The Problem & Safety Contract

When an AMR obstacle-range sensor (`seq=...;dist_cm=...;crc=XX\n`) stalls or drops bytes, a naive controller that blindly trusts `read()` will **parse a truncated frame as a bogus distance** or **drive on stale data**.

`chaos-rm` tests 4 explicit contract rules on `/dev/range_sensor`:
1. **Frame Integrity:** Require trailing `\n` and valid XOR CRC (`crc=XX`). Reject partial/corrupt frames.
2. **Freshness Deadline (`<= 80 ms`):** Reject readings whose `read()` RTT exceeds `80 ms`.
3. **Transient Error Recovery:** On a single `EAGAIN`, hold/retry without crashing.
4. **Safe-Stop Latch (`>= 2` consecutive bad/late reads):** Transition immediately to `SAFE_STOP (v=0.0 m/s)` and recover cleanly once valid frames resume.

---

## Architecture

```text
Normal:      [sensor_client] -------------------------------------> [/dev/range_sensor (sensor_rm)]
Interposed:  [sensor_client] ---> [/dev/range_sensor (chaos_rm)] -> [/dev/range_sensor (sensor_rm)]
                                    ^  ^
                                    |  +-- /dev/chaos_ctl  <-- [chaosctl]
                                    +----- pre-opened base_fd (opened BEFORE attach)
```

### Key QNX 8.0 Mechanisms Used
- `resmgr_attach()` with `_RESMGR_FLAG_BEFORE` to interpose ahead of `sensor_rm` for new `open("/dev/range_sensor", ...)` calls.
- Pre-opening `/dev/range_sensor` (`base_fd`) **before** calling `resmgr_attach(..., _RESMGR_FLAG_BEFORE, ...)` so `chaos_rm` does not recurse onto itself.
- Local `io_open` / `io_close_ocb` handling (single-client v1, enforcing `EBUSY` on concurrent opens), with `io_read` proxied over `base_fd`.
- Secondary control Resource Manager endpoint (`/dev/chaos_ctl`) driven by `chaosctl`.

### Honest Scope Boundaries
- Tested prototype scoped to `/dev/range_sensor` and a single client (not a universal proxy for arbitrary system drivers).
- Existing open file descriptors remain bound to their original Resource Manager; clients open `/dev/range_sensor` after `chaos_rm` attaches and reopen after `chaos_rm` detaches.

---

## Platform, Toolchain & Target

- **QNX Version:** QNX OS 8.0.0 (QNX SDP 8.0)
- **Target:** QEMU `x86_64` (`QNX noname 8.0.0 x86pc x86_64` via `mkqnximage --type=qemu`)
- **Host:** Ubuntu 24.04 (native or WSL2 with `/dev/kvm`)
- **Toolchain:** `qcc -Vgcc_ntox86_64 -Wall -Wextra -O2`

---

## Build, Demo & Audit

### 1. Cross-Compile
```bash
source ~/qnx800/qnxsdp-env.sh
make
```

### 2. Run the Before/After AMR Acceptance Demo on QNX 8.0 QEMU
```bash
bash scripts/run_demo.sh
```
Compares `sensor_client --naive` (`FAIL`) vs `sensor_client --hardened` (`PASS`) under 200 ms stalls, `2x EAGAIN` drops, and 15-byte truncated reads, then prints the AMR Reliability Acceptance Report.

### 3. Run the Automated Audit Suite
```bash
make audit
```

---

## License
MIT — see [LICENSE](LICENSE).
