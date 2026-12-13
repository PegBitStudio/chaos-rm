# Codelab: Verifying an AMR Range-Sensor Safety Contract on QNX 8.0 with `_RESMGR_FLAG_BEFORE`

**Target OS:** QNX OS 8.0.0 (`x86_64` QEMU)  
**Time:** ~15 minutes  
**What you'll learn:** How QNX Resource Manager pathname interposition works (`_RESMGR_FLAG_BEFORE`), how to avoid self-recursion deadlocks, and how to prove an Autonomous Mobile Robot (AMR) obstacle-range controller never acts on late, dropped, or truncated sensor frames.

---

## 1. The AMR Reliability Problem

An AMR reads obstacle distance from `/dev/range_sensor` (`seq=1;dist_cm=195;crc=XX\n`) on a 50 ms cycle. If the sensor stalls (`> 80 ms`), drops reads (`EAGAIN`), or returns a truncated frame (`seq=1;dist_cm=`), a naive controller that only checks `read() > 0` will:
- Parse a partial string into a bogus distance, or
- Keep cruising on a 200 ms stale reading.

Instead of modifying `sensor_rm` (the driver), we slip `chaos_rm` in front of `/dev/range_sensor` using QNX's user-space pathname resolution ordering.

---

## 2. How `_RESMGR_FLAG_BEFORE` Works (and Two Rules to Get Right)

1. **`_RESMGR_FLAG_BEFORE` changes lookup order only.** It does **not** automatically forward requests to the next manager.
2. **Open FDs stay bound.** Already-open descriptors stay attached to the manager that handled their `open()`. Clients must open `/dev/range_sensor` *after* `chaos_rm` attaches, and reopen after `chaos_rm` detaches.

To avoid self-recursion when `chaos_rm` opens the underlying driver, `chaos_rm` opens `/dev/range_sensor` **before** calling `resmgr_attach()`:

```c
/* 1. Open underlying sensor_rm BEFORE attaching _RESMGR_FLAG_BEFORE */
g_base_fd = open(CHAOS_SENSOR_PATH, O_RDONLY);

/* 2. Register ahead of sensor_rm; handle open/close locally, proxy io_read */
sensor_id = resmgr_attach(dpp, &resmgr_attr, CHAOS_SENSOR_PATH, _FTYPE_ANY,
                          _RESMGR_FLAG_BEFORE, &sensor_conn, &sensor_io, &sensor_attr);
```

---

## 3. Enforcing the AMR Safety Contract

In `src/sensor_client.c`, `--naive` vs `--hardened` run against the exact same injected faults:
- **Short Read (`chaosctl short 15 --every 2`):** Truncates the frame before `\n` and `crc=XX`. `--naive` parses the partial buffer (`VERDICT=FAIL`); `--hardened` rejects it (`BAD_FRAME_OR_CRC`).
- **Stall (`chaosctl delay 200 --every 2`):** Exceeds `AMR_DEADLINE_MS` (`80 ms`). `--naive` accepts the late frame (`VERDICT=FAIL`); `--hardened` rejects it (`DEADLINE_MISS`).
- **2x Consecutive Drops (`chaosctl error EAGAIN --count 2`):** Note that `chaos_rm` returns `EAGAIN` (not `0`, which means EOF). `--hardened` latches `SAFE_STOP (v=0.0 m/s)` on the 2nd consecutive fault, then transitions to `RECOVERED_CRUISE` when valid frames resume.

---

## 4. Run It Yourself on QNX 8.0 QEMU

```bash
source ~/qnx800/qnxsdp-env.sh
make
bash scripts/run_demo.sh   # Runs Naive vs Hardened scenarios + prints Acceptance Report
make audit                 # Runs all 23 static + live QNX 8.0 QEMU assertions
```
