#!/usr/bin/env bash
set -euo pipefail

QNX_IP="${QNX_IP:-127.0.0.1}"
QNX_PORT="${QNX_PORT:-2222}"
QNX_KEY="${QNX_KEY:-/root/.ssh/id_ed25519}"
SSH_OPTS="-p ${QNX_PORT} -i ${QNX_KEY} -o StrictHostKeyChecking=no"

echo "=== Building chaos-rm for QNX 8.0 (x86_64) ==="
make

echo "=== Deploying to QNX 8.0 QEMU (${QNX_IP}:${QNX_PORT}) ==="
ssh $SSH_OPTS "root@${QNX_IP}" "slay -f -s KILL sensor_rm chaos_rm sensor_client 2>/dev/null || true; rm -f /tmp/sensor_rm /tmp/chaos_rm /tmp/chaosctl /tmp/sensor_client"
scp -P "${QNX_PORT}" -i "${QNX_KEY}" -o StrictHostKeyChecking=no \
    build/sensor_rm build/chaos_rm build/chaosctl build/sensor_client \
    "root@${QNX_IP}:/tmp/"

ssh $SSH_OPTS "root@${QNX_IP}" '
    slay -f sensor_rm chaos_rm sensor_client 2>/dev/null || true

    echo "=== 1. Baseline: sensor_rm + sensor_client ==="
    /tmp/sensor_rm </dev/null >/tmp/sensor_rm.log 2>&1 &
    sleep 1
    /tmp/sensor_client 3 50

    echo "=== 2. Attach chaos_rm (_RESMGR_FLAG_BEFORE) ==="
    /tmp/chaos_rm </dev/null >/tmp/chaos_rm.log 2>&1 &
    sleep 1

    echo "=== 3. Inject 200ms delay every 2nd read ==="
    /tmp/chaosctl delay 200 --every 2
    /tmp/sensor_client 4 50

    echo "=== 4. Inject 2x EAGAIN errors, then observe recovery ==="
    /tmp/chaosctl error EAGAIN --count 2
    /tmp/sensor_client 4 50

    echo "=== 5. Inject 8-byte short reads every 2nd read ==="
    /tmp/chaosctl short 8 --every 2
    /tmp/sensor_client 4 50

    echo "=== 6. Clear faults, detach chaos_rm, reopen direct ==="
    /tmp/chaosctl clear
    slay -f chaos_rm
    sleep 1
    /tmp/sensor_client 3 50

    slay -f sensor_rm 2>/dev/null || true

    echo "=== 7. chaos_rm Event Log ==="
    cat /tmp/chaos_rm.log
'
