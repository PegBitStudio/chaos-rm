# Codelab: Pathname-Interposition Fault Injection on QNX 8.0 (`_RESMGR_FLAG_BEFORE`)

**Target OS:** QNX OS 8.0.0 (`x86_64` QEMU)  
**Time:** ~15 minutes  
**What you'll learn:** How QNX Resource Manager pathname resolution works, what `_RESMGR_FLAG_BEFORE` actually does (and does *not* do), how to proxy `io_read` safely without self-recursion deadlocks, and how to inject deterministic faults on an unmodified device path.

---

## 1. Why QNX Pathname Interposition Is Different

In QNX's microkernel architecture, device paths like `/dev/sensor` are not kernel-owned files—they are **pathname registrations** owned by user-space Resource Manager processes via `resmgr_attach()`.

When a client calls `open("/dev/sensor", O_RDONLY)`, the process manager (`procnto`) resolves `/dev/sensor` against the registered Resource Managers in order. Passing `_RESMGR_FLAG_BEFORE` to `resmgr_attach()` inserts the new Resource Manager **ahead** of an existing registration at the same path.

### Two Critical Rules to Get Right
1. **`_RESMGR_FLAG_BEFORE` changes lookup order only.** It does **not** automatically forward requests to the next manager. If your interposer wants to pass reads through, it must hold its own handle to the underlying manager.
2. **Open FDs stay bound.** An already-open file descriptor stays connected to whichever Resource Manager handled its `open()`. New `open()` calls after `chaos_rm` attaches hit `chaos_rm`; after `chaos_rm` detaches, a client must reopen `/dev/sensor` to reconnect directly to `sensor_rm`.

---

## 2. Avoiding the Self-Recursion Deadlock

If `chaos_rm` called `resmgr_attach(..., _RESMGR_FLAG_BEFORE, ...)` *first* and then called `open("/dev/sensor", O_RDONLY)`, it would resolve to **itself** and deadlock.

Instead, `chaos_rm` opens the underlying `/dev/sensor` **before** registering:

```c
/* 1. Open underlying sensor_rm BEFORE attaching _RESMGR_FLAG_BEFORE */
g_base_fd = open("/dev/sensor", O_RDONLY);

/* 2. Now register ahead of sensor_rm */
sensor_id = resmgr_attach(dpp, &resmgr_attr, "/dev/sensor", _FTYPE_ANY,
                          _RESMGR_FLAG_BEFORE, &sensor_conn, &sensor_io, &sensor_attr);
```

Because `g_base_fd` was opened prior to `resmgr_attach()`, it remains permanently bound to `sensor_rm`. In `chaos_rm`:
- `io_open` and `io_close_ocb` are handled **locally** (single-client, rejecting concurrent opens with `EBUSY`).
- `io_read` proxies through `g_base_fd` (and optionally injects faults).

---

## 3. Designing Honest, Deterministic Faults

When simulating device failures in a POSIX/QNX `read()` handler, **do not return `0` bytes for a dropped read**: `0` means **EOF**, which causes normal clients to close the descriptor and exit.

`chaos-rm` implements three distinct, bounded fault modes in `src/chaos_rm.c`:
1. **Bounded Delay (`delay <ms>`):** Sleeps up to `CHAOS_MAX_DELAY_MS` (`2000 ms`) before proxying `read(g_base_fd, ...)`.
2. **Error / Drop (`error <EIO|ETIMEDOUT|EAGAIN>`):** Returns a QNX/POSIX `errno` directly from `io_read` without calling `MsgReply()`.
3. **Short Read (`short <bytes>`):** Reads from `g_base_fd`, truncates to `1 <= bytes < n`, and replies with the partial frame.

---

## 4. Run It Yourself on QNX 8.0 QEMU

### Step 1 — Build
```bash
source ~/qnx800/qnxsdp-env.sh
make
```

### Step 2 — Start `sensor_rm` and `chaos_rm` on QNX 8.0
```sh
/tmp/sensor_rm &
/tmp/chaos_rm &
```

### Step 3 — Inject Faults Live with `chaosctl`
```sh
# 150ms delay on every 2nd read
/tmp/chaosctl delay 150 --every 2
/tmp/sensor_client 4 50

# 2 transient EAGAIN errors, then automatic recovery
/tmp/chaosctl error EAGAIN --count 2
/tmp/sensor_client 4 50

# 8-byte short reads on every 2nd read
/tmp/chaosctl short 8 --every 2
/tmp/sensor_client 4 50
```

### Step 4 — Detach Cleanly
```sh
/tmp/chaosctl clear
slay -f chaos_rm
/tmp/sensor_client 2 50   # Reopens /dev/sensor directly against sensor_rm
```

---

## 5. Automated Verification
Run `make audit` from the host to verify repository hygiene, static safety guards, clean `qcc` compilation, and all 6 live QNX 8.0 QEMU assertions.
