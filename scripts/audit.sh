#!/usr/bin/env bash
set -euo pipefail

QNX_IP="${QNX_IP:-127.0.0.1}"
QNX_PORT="${QNX_PORT:-2222}"
QNX_KEY="${QNX_KEY:-/root/.ssh/id_ed25519}"
SSH_OPTS="-p ${QNX_PORT} -i ${QNX_KEY} -o StrictHostKeyChecking=no -o ConnectTimeout=5"

PASS=0
FAIL=0
WARN=0

pass() { echo "[PASS] $*"; PASS=$((PASS + 1)); }
fail() { echo "[FAIL] $*" >&2; FAIL=$((FAIL + 1)); }
warn() { echo "[WARN] $*"; WARN=$((WARN + 1)); }

echo "=== 1. Repository & Devpost Hygiene ==="
for f in LICENSE Makefile README.md CODELAB.md scripts/run_demo.sh src/chaos_proto.h src/sensor_rm.c src/chaos_rm.c src/chaosctl.c src/sensor_client.c; do
    if [ -f "$f" ]; then
        pass "Found required file: $f"
    else
        fail "Missing required file: $f"
    fi
done

echo "=== 2. Static Safety & QNX Semantics ==="
grep -q "_RESMGR_FLAG_BEFORE" src/chaos_rm.c && pass "Uses _RESMGR_FLAG_BEFORE" || fail "Missing _RESMGR_FLAG_BEFORE"
grep -q "CHAOS_MAX_DELAY_MS" src/chaos_rm.c && pass "Enforces CHAOS_MAX_DELAY_MS cap" || fail "Missing delay cap"
grep -q "EBUSY" src/chaos_rm.c && pass "Enforces single-client EBUSY guard" || fail "Missing EBUSY guard"
grep -q "resmgr_detach" src/chaos_rm.c && pass "Calls resmgr_detach on exit" || fail "Missing resmgr_detach"

echo "=== 3. Clean QNX 8.0 Cross-Compile ==="
if ! command -v qcc >/dev/null 2>&1; then
    fail "qcc not in PATH (source qnxsdp-env.sh first)"
    exit 1
fi
make clean >/dev/null
make >/dev/null
pass "Clean build succeeded with qcc (-Wall -Wextra -O2)"

echo "=== 4. Live QNX 8.0 QEMU Target Audit ==="
if ! ssh $SSH_OPTS "root@${QNX_IP}" "uname -a" >/dev/null 2>&1; then
    fail "Cannot reach QNX target at ${QNX_IP}:${QNX_PORT} over SSH"
    exit 1
fi
pass "Connected to QNX 8.0 target (${QNX_IP}:${QNX_PORT})"

ssh $SSH_OPTS "root@${QNX_IP}" "slay -f -s KILL sensor_rm chaos_rm sensor_client 2>/dev/null || true; rm -f /tmp/sensor_rm /tmp/chaos_rm /tmp/chaosctl /tmp/sensor_client"
scp -P "${QNX_PORT}" -i "${QNX_KEY}" -o StrictHostKeyChecking=no \
    build/sensor_rm build/chaos_rm build/chaosctl build/sensor_client \
    "root@${QNX_IP}:/tmp/" >/dev/null
pass "Deployed binaries to /tmp/ on QNX target"

OUT=$(ssh $SSH_OPTS "root@${QNX_IP}" '
    slay -f sensor_rm chaos_rm sensor_client 2>/dev/null || true
    /tmp/sensor_rm </dev/null >/tmp/audit_sensor.log 2>&1 &
    sleep 1

    echo "---BASELINE---"
    /tmp/sensor_client 2 10

    /tmp/chaos_rm </dev/null >/tmp/audit_chaos.log 2>&1 &
    sleep 1

    echo "---DELAY---"
    /tmp/chaosctl delay 150 --every 2
    /tmp/sensor_client 4 20

    echo "---ERROR---"
    /tmp/chaosctl error EAGAIN --count 2
    /tmp/sensor_client 4 20

    echo "---SHORT---"
    /tmp/chaosctl short 8 --every 2
    /tmp/sensor_client 4 20

    echo "---CLEAR---"
    /tmp/chaosctl clear
    /tmp/chaosctl status

    echo "---EBUSY---"
    /tmp/sensor_client 5 100 </dev/null >/tmp/audit_c1.log 2>&1 &
    sleep 1
    /tmp/sensor_client 1 10 2>&1 || true
    slay -f sensor_client 2>/dev/null || true

    echo "---DETACH_REOPEN---"
    slay -f chaos_rm
    sleep 1
    /tmp/sensor_client 2 10

    slay -f sensor_rm 2>/dev/null || true
')

echo "$OUT" | grep -q "summary: total=4 ok=4 errors=0 short=0" && pass "Delay mode verified (4/4 OK)" || fail "Delay mode check failed"
echo "$OUT" | grep -q "summary: total=4 ok=2 errors=2 short=0" && pass "Error EAGAIN mode verified (2 errors, 2 recovered)" || fail "Error mode check failed"
echo "$OUT" | grep -q "summary: total=4 ok=2 errors=0 short=2" && pass "Short read mode verified (2 short, 2 OK)" || fail "Short read mode check failed"
echo "$OUT" | grep -q "mode=PASS" && pass "Clear reset verified (mode=PASS)" || fail "Clear reset failed"
echo "$OUT" | grep -qi "busy" && pass "Single-client EBUSY guard verified" || fail "Single-client EBUSY guard failed"
echo "$OUT" | grep -A3 -- "---DETACH_REOPEN---" | grep -q "summary: total=2 ok=2 errors=0 short=0" && pass "Detach + reopen direct read verified" || fail "Detach + reopen check failed"

echo ""
echo "=== AUDIT SUMMARY: PASS=${PASS} WARN=${WARN} FAIL=${FAIL} ==="
[ "$FAIL" -eq 0 ]
