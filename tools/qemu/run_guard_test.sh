#!/bin/bash
# run_guard_test.sh: end-to-end test of qnx/charge_guard with no boards. Builds the guard with qcc, boots QNX in
# QEMU, runs the guard there against tools/host/fake_gateway.py and checks, for every reason to allow or block,
# both `cat /dev/chaka` in the guest and what the box would show. Always stops QEMU at the end.
# Needs the SDP in ~/qnx800 and the image in ~/qnx-work/vm. Exit code 0 only if every case passed.
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"; GW_PID=; FAILED=0
PIDFILE=~/qnx-work/vm/output/qemu.pid
OPTS="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10
  -o ControlMaster=auto -o ControlPath=$TMP/ssh -o ControlPersist=yes -i $HOME/.ssh/id_ed25519"
qnx() { ssh $OPTS -p 2222 root@127.0.0.1 "$@" </dev/null; }

cleanup() {
  ssh $OPTS -p 2222 -O exit root@127.0.0.1 2>/dev/null
  [ -n "$GW_PID" ] && kill "$GW_PID" 2>/dev/null
  if [ -f "$PIDFILE" ]; then kill "$(cat "$PIDFILE")" 2>/dev/null; sleep 2; fi
  pgrep -f qemu-system-x86_64 >/dev/null && echo "QEMU STILL RUNNING" || echo "QEMU stopped"
  rm -rf "$TMP"
}
trap cleanup EXIT
trap 'exit 130' INT TERM

if pgrep -f qemu-system-x86_64 >/dev/null; then
  echo "run_guard_test: a QEMU is already running; stop it first" >&2; trap - EXIT; exit 1
fi

# expect <case> <decision> <reason> <box>: waits until the guest device and the box agree on the answer.
expect() {
  local dev= box= i
  for i in $(seq 1 20); do
    dev="$(qnx cat /dev/chaka)"
    box="$(grep '^box: ' "$TMP/gateway.log" | tail -1)"
    if grep -qx "decision: $2" <<<"$dev" && grep -qx "reason: $3" <<<"$dev" && [ "$box" = "box: $4 ($3)" ]; then
      printf 'PASS  %-12s /dev/chaka: %s, %-17s %s\n' "$1" "$2" "$3" "$box"; return
    fi
    sleep 0.5
  done
  printf 'FAIL  %-12s wanted %s (%s); got "%s" and /dev/chaka:\n%s\n' "$1" "$2" "$3" "$box" "$dev"; FAILED=1
}
say() { echo "$1" >&3; }

echo "== build"
source ~/qnx800/qnxsdp-env.sh >/dev/null
make -C "$HERE/qnx/charge_guard" clean all >"$TMP/build.log" 2>&1; BUILD=$?
grep '^qcc' "$TMP/build.log"
if [ $BUILD -ne 0 ] || grep -qi 'warning' "$TMP/build.log"; then cat "$TMP/build.log"; echo "FAIL  build"; exit 1; fi
echo "PASS  build        qcc -Wall -Wextra, no warnings"

echo "== boot"
bash "$HERE/tools/qemu/boot_qnx.sh" || exit 1
scp -O -q $OPTS -P 2222 "$HERE/qnx/charge_guard/build/charge_guard" root@127.0.0.1:/tmp/charge_guard || exit 1

echo "== guard on $(qnx uname -a)"
qnx 'nohup /tmp/charge_guard 10.0.2.2 7100 >/tmp/guard.log 2>&1 &'
sleep 1
qnx 'pidin -p charge_guard -F "%a %N" 2>/dev/null'

echo "== cases"
sleep 2
ALONE="$(qnx cat /dev/chaka)"
if grep -qx 'decision: BLOCK' <<<"$ALONE" && grep -qx 'gateway: down' <<<"$ALONE"; then
  echo "PASS  no gateway   /dev/chaka: BLOCK, gateway down"
else printf 'FAIL  no gateway   got:\n%s\n' "$ALONE"; FAILED=1; fi
if qnx '/tmp/charge_guard 10.0.2.2' >/dev/null 2>&1; then echo "FAIL  second guard started"; FAILED=1
else echo "PASS  one guard    a second copy refuses to start"; fi

mkfifo "$TMP/cmd"
python3 "$HERE/tools/host/fake_gateway.py" <"$TMP/cmd" >"$TMP/gateway.log" 2>&1 & GW_PID=$!
exec 3>"$TMP/cmd"
expect "healthy" ALLOW "BMS handshake ok" CHARGE
say "mute";      expect "silence"  BLOCK "BMS silent" BLOCK
say "talk";      expect "talks"    ALLOW "BMS handshake ok" CHARGE
say "fault ot";  expect "fault"    BLOCK "BMS fault" BLOCK
say "clear";     expect "cleared"  ALLOW "BMS handshake ok" CHARGE
say "reject on"; expect "rejected" BLOCK "BMS rejected" BLOCK
say "reject off"; expect "accepted" ALLOW "BMS handshake ok" CHARGE
say "noack on";  expect "no answer" BLOCK "no BMS ack" BLOCK
say "noack off"; expect "answers"  ALLOW "BMS handshake ok" CHARGE
say "soc 100";   expect "full"     BLOCK "battery full" BLOCK
say "soc 42";    expect "not full" ALLOW "BMS handshake ok" CHARGE

echo "== cat /dev/chaka (healthy)"
qnx 'ls -l /dev/chaka; cat /dev/chaka'
if qnx 'echo ALLOW > /dev/chaka' 2>/dev/null; then echo "FAIL  /dev/chaka accepted a write"; FAILED=1
else echo "PASS  read-only    /dev/chaka refuses writes"; fi

echo "== kill the guard"
qnx 'slay -f charge_guard >/dev/null'; sleep 3
if [ "$(grep '^box: ' "$TMP/gateway.log" | tail -1)" = "box: UNSURE" ] && ! qnx 'test -e /dev/chaka'; then
  echo "PASS  killed       simulated box: UNSURE, /dev/chaka is gone"
else echo "FAIL  killed"; tail -3 "$TMP/gateway.log"; FAILED=1; fi

echo "== guard log in QNX"
qnx 'cat /tmp/guard.log'
if grep 'BAD' "$TMP/gateway.log"; then echo "FAIL  the gateway got malformed data"; FAILED=1; fi
[ $FAILED -eq 0 ] && echo "run_guard_test: ALL PASSED" || echo "run_guard_test: FAILED"
exit $FAILED
