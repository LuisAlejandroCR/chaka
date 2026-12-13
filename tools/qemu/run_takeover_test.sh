#!/bin/bash
# run_takeover_test.sh: end-to-end test of qnx/bridge and qnx/takeover_guard with no boards. Builds both with qcc,
# boots QNX in QEMU and runs them there against tools/host/fake_car.py. Checks P1 (the bridge as a path), P2 (one
# case per reason), P3 (the guard dies, the bridge lives) and P4 (run_guard_test.sh, the battery version).
# Always stops QEMU at the end. Needs the SDP in ~/qnx800 and the image in ~/qnx-work/vm. Exit code 0 only if all passed.
#   --skip-battery leaves P4 out, for quick runs while working on the rest.
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"; CAR_PID=; FAILED=0
PIDFILE=~/qnx-work/vm/output/qemu.pid
OPTS="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10
  -o ControlMaster=auto -o ControlPath=$TMP/ssh -o ControlPersist=yes -i $HOME/.ssh/id_ed25519"
qnx() { ssh $OPTS -p 2222 root@127.0.0.1 "$@" </dev/null; }

stop_qemu() {
  ssh $OPTS -p 2222 -O exit root@127.0.0.1 2>/dev/null
  if [ -f "$PIDFILE" ]; then kill "$(cat "$PIDFILE")" 2>/dev/null; sleep 2; fi
}
cleanup() {
  [ -n "$CAR_PID" ] && kill "$CAR_PID" 2>/dev/null
  stop_qemu
  pgrep -f qemu-system-x86_64 >/dev/null && echo "QEMU STILL RUNNING" || echo "QEMU stopped"
  rm -rf "$TMP"
}
trap cleanup EXIT
trap 'exit 130' INT TERM

if pgrep -f qemu-system-x86_64 >/dev/null; then
  echo "run_takeover_test: a QEMU is already running; stop it first:" >&2; pgrep -af qemu-system-x86_64 | cut -c1-160 >&2
  trap - EXIT; exit 1
fi

pass() { printf 'PASS  %-15s %s\n' "$1" "$2"; }
fail() { printf 'FAIL  %-15s %s\n' "$1" "$2"; FAILED=1; }
# check <case> <what it proves> <command...>: retries for about 10 s, so a slow guest is not a failure.
check() {
  local name="$1" what="$2" i; shift 2
  for i in $(seq 1 20); do "$@" && { pass "$name" "$what"; return; }; sleep 0.5; done
  fail "$name" "$what"
}
say() { echo "$1" >&3; }
log_has() { grep -qxF "$1" "$TMP/car.log"; }
box_is() { [ "$(grep '^box: ' "$TMP/car.log" | tail -1)" = "box: $1" ]; }
status_has() { qnx cat /dev/chaka/status | grep -q "$1"; }
decision_has() { qnx cat /dev/chaka/decision 2>/dev/null | grep -q "$1"; }
start_bridge() { qnx 'nohup /tmp/chaka_bridge 10.0.2.2 7100 >>/tmp/bridge.log 2>&1 &'; }
start_guard() { qnx 'nohup /tmp/takeover_guard >>/tmp/guard.log 2>&1 &'; }
# expect <case> <decision> <reason>: waits until the path in the guest and the simulated box agree on the answer.
expect() {
  local dev= i
  for i in $(seq 1 20); do
    dev="$(qnx cat /dev/chaka/decision)"
    if grep -qx "decision: $2" <<<"$dev" && grep -qx "reason: $3" <<<"$dev" && box_is "$2 ($3)"; then
      pass "$1" "/dev/chaka/decision and box: $2 ($3)"; return
    fi
    sleep 0.5
  done
  fail "$1" "wanted $2 ($3); $(grep '^box: ' "$TMP/car.log" | tail -1); /dev/chaka/decision:"; echo "$dev"
}

# After every DRIVER, and at the start: nothing is wrong any more, and AUTO still waits for a person.
BUTTON="driver took over"
CLEAR="path clear"
NOBODY="nobody took over"
hands_back() {
  expect "$1" DRIVER "${2:-$BUTTON}"
  check "$1" "/dev/chaka/decision: still wrong: none" decision_has '^still wrong: none$'
  if [ "${2:-}" = "$NOBODY" ]; then   # the first press only answers the warning
    say "driver give"; expect "first press" DRIVER "$BUTTON"; stays "first press" "it answers, and gives nothing back"
  fi
  say "driver give"; expect "button" AUTO "$CLEAR"
}
# warned <case> <command> <cause>: it fails in AUTO, the autopilot goes on, and the person answers with the button.
warned() {
  say "$2"; expect "$1" TAKEOVER "$3"
  say "driver take"; expect "$1" DRIVER "$BUTTON"
  check "$1" "/dev/chaka/decision: still wrong: $3" decision_has "^still wrong: $3\$"
}
# ten_seconds <case>: nobody answers. The warning that is on lasts its ten seconds and gets stronger after four.
ten_seconds() {
  local had now; had="$(grep -c '^warning: ' "$TMP/car.log")"
  for _ in $(seq 1 30); do [ "$(grep -c '^warning: ' "$TMP/car.log")" -gt "$had" ] && break; sleep 0.5; done
  now="$(grep '^warning: ' "$TMP/car.log" | tail -1)"
  if [ "$(grep -c '^warning: ' "$TMP/car.log")" -gt "$had" ] &&
     awk '{ exit !($2 >= 10.0 && $2 <= 11.0 && $6 >= 3.7 && $6 <= 4.6) }' <<<"$now"; then pass "$1" "$now"
  else fail "$1" "the warning did not last ten seconds: ${now:-none}"; fi
}
# stays <case> <what it proves>: still DRIVER long after the autopilot would have come back by itself.
stays() {
  sleep 2; local dev; dev="$(qnx cat /dev/chaka/decision)"
  if grep -qx "decision: DRIVER" <<<"$dev" && grep -qx "reason: $BUTTON" <<<"$dev" && box_is "DRIVER ($BUTTON)"; then pass "$1" "$2"
  else fail "$1" "$2"; echo "$dev"; fi
}

echo "== host tests"
for d in bridge takeover_guard charge_guard; do
  if make -C "$HERE/qnx/$d" clean test >"$TMP/host.log" 2>&1; then pass "host" "$d: $(tail -2 "$TMP/host.log" | grep checks)"
  else cat "$TMP/host.log"; fail "host" "$d"; exit 1; fi
done

echo "== build"
source ~/qnx800/qnxsdp-env.sh >/dev/null
for d in bridge takeover_guard; do
  make -C "$HERE/qnx/$d" all >"$TMP/build.log" 2>&1; BUILD=$?
  if [ $BUILD -ne 0 ] || grep -qi 'warning' "$TMP/build.log"; then cat "$TMP/build.log"; fail "build" "$d"; exit 1; fi
  pass "build" "$d: qcc -Wall -Wextra, no warnings"
done

echo "== boot"
bash "$HERE/tools/qemu/boot_qnx.sh" || exit 1
scp -O -q $OPTS -P 2222 "$HERE/qnx/bridge/build/chaka_bridge" "$HERE/qnx/takeover_guard/build/takeover_guard" \
  root@127.0.0.1:/tmp/ || exit 1
qnx uname -a

echo "== P1: the bus is a path in QNX"
start_bridge; sleep 1
check "no gateway" "/dev/chaka/status: link down" status_has '^link: down$'
if qnx 'echo 123#00 > /dev/chaka/can' 2>/dev/null; then fail "no gateway" "a write was accepted with no bus"
else pass "no gateway" "a write is refused: it would reach no bus"; fi
if qnx '/tmp/chaka_bridge 10.0.2.2' >/dev/null 2>&1; then fail "one bridge" "a second copy started"
else pass "one bridge" "a second copy refuses to start"; fi

mkfifo "$TMP/cmd"
python3 "$HERE/tools/host/fake_car.py" <"$TMP/cmd" >"$TMP/car.log" 2>&1 & CAR_PID=$!
exec 3>"$TMP/cmd"
check "gateway" "/dev/chaka/status: link up, bus running" status_has '^bus: running$'
qnx 'cat /dev/chaka/can >/tmp/a.txt & A=$!; cat /dev/chaka/can >/tmp/b.txt & B=$!; sleep 4; kill $A $B' &
sleep 2; say "frame 7a1 0102"; wait $!
for f in a b; do
  N="$(qnx "grep -c '^120#' /tmp/$f.txt")"
  if [ "$N" -gt 5 ] && qnx "grep -qx '7A1#0102' /tmp/$f.txt"; then pass "read ($f)" "cat /dev/chaka/can: the car's frames and 7A1#0102"
  else fail "read ($f)" "cat /dev/chaka/can got $N car frames"; fi
done
if [ "$(qnx 'timeout 4 grep -m 3 "^120#" /dev/chaka/can | wc -l')" -eq 3 ]; then pass "filter" "grep on /dev/chaka/can works as on a pipe"
else fail "filter" "grep on /dev/chaka/can"; fi
echo "      $(qnx 'sed -n 3,6p /tmp/a.txt' | tr '\n' ' ')"
qnx 'echo 123#DEADBEEF > /dev/chaka/can'
check "write" "echo 123#DEADBEEF > /dev/chaka/can reached the bus" log_has 'bus: 123#DEADBEEF'
qnx 'printf "124#01\n125#02\n" > /dev/chaka/can'
check "write two" "two lines in one write are two frames" log_has 'bus: 125#02'
if qnx 'echo hello > /dev/chaka/can' 2>/dev/null || qnx 'printf "126#01\n12#02\n" > /dev/chaka/can' 2>/dev/null; then
  fail "bad line" "a malformed line was accepted"
else sleep 1; log_has 'bus: 126#01' && fail "bad line" "half of a bad write was sent" || pass "bad line" "refused, and nothing of that write is sent"; fi
say "car off"; sleep 1
qnx 'cat /dev/chaka/can >/dev/null & P=$!; sleep 1; grep "open" /dev/chaka/status >/tmp/open.txt; kill $P; sleep 1'
if qnx 'grep -q "open 1$" /tmp/open.txt' && status_has 'open 0$'; then pass "blocked reader" "waits without frames, and can be killed while it waits"
else fail "blocked reader" "$(qnx 'cat /tmp/open.txt; cat /dev/chaka/status')"; fi
say "car on"

echo "== P2: one case per reason"
start_guard; sleep 1
qnx 'pidin -p takeover_guard -F "%a %N" 2>/dev/null; pidin -p chaka_bridge -F "%a %N" 2>/dev/null'
if qnx '/tmp/takeover_guard' >/dev/null 2>&1; then fail "one guard" "a second copy started"
else pass "one guard" "a second copy refuses to start"; fi
expect "starts" DRIVER "$BUTTON"; stays "starts" "nobody handed the car over: no AUTO"
say "driver give"; expect "healthy" AUTO "$CLEAR"
say "laser 200"; say "ultra 210"; expect "obstacle" STOP "obstacle ahead"
say "laser 900"; say "ultra 900"; expect "gone" AUTO "$CLEAR"
say "ultra 200"; expect "disagree" DRIVER "sensors disagree"   # one of them sees an obstacle: no warning
say "driver give"; sleep 1; expect "pressed early" DRIVER "sensors disagree"
say "ultra 900"; expect "agree" DRIVER "$BUTTON"; stays "agree" "a press during the fault is not kept for later"
hands_back "agree"
warned "row 2: no laser" "laser off" "sensor missing"
say "laser 900"; hands_back "laser back"
warned "row 2: no ultrasonic" "ultra off" "sensor missing"
say "ultra 900"; hands_back "both back"
warned "row 2: disagree" "ultra 600" "sensors disagree"
say "ultra 900"; hands_back "agree"
warned "row 2: unsure pilot" "conf 40" "low confidence"
say "conf 90"; hands_back "sure pilot"
warned "row 2: pilot silent" "pilot off" "pilot silent"
say "pilot on"; hands_back "pilot back"
say "laser off"; expect "row 5" TAKEOVER "sensor missing"; ten_seconds "rows 3 and 5"; expect "row 5" DRIVER "$NOBODY"
say "laser 900"; hands_back "fixed" "$NOBODY"
say "laser blink"; expect "row 6: one bad frame" TAKEOVER "sensor missing"; ten_seconds "row 6"
hands_back "row 6" "$NOBODY"
say "laser off"; say "ultra off"; expect "row 7: blind" DRIVER "sensor missing"
say "laser 900"; say "ultra 900"; hands_back "they are back"
say "car off"; expect "row 7: car silent" DRIVER "car silent"
say "car on"; hands_back "car back"
say "conf 40"; expect "row 8" TAKEOVER "low confidence"
say "laser 200"; say "ultra 210"; expect "row 8: obstacle" DRIVER "low confidence"
say "conf 90"; say "laser 900"; say "ultra 900"; expect "gone" DRIVER "$BUTTON"
stays "gone" "the obstacle left and the fault is fixed, and the car still needs a person"; hands_back "gone"
say "ultra 600"; sleep 0.2; say "laser 250"; say "ultra 250"; expect "it comes" STOP "obstacle ahead"
say "laser 900"; say "ultra 400"; sleep 0.2; say "ultra 900"; expect "it goes" AUTO "$CLEAR"
# during FAULT FIXED REASON: the autopilot fails while an obstacle stops the car, and it is fine again before that leaves.
during() {
  say "laser 200"; say "ultra 210"; expect "obstacle" STOP "obstacle ahead"
  say "$1"; expect "$3 in a stop" DRIVER "$3"
  say "$2"; expect "fixed" DRIVER "$BUTTON"
  say "laser 900"; say "ultra 900"; stays "gone" "the obstacle left, and the fault still needs a person"
  hands_back "gone"
}
during "conf 40" "conf 90" "low confidence"
during "pilot off" "pilot on" "pilot silent"
say "qnx off"; expect "one way" DRIVER "$BUTTON"   # the car hears nothing and asks for it; QNX still hears the car
say "qnx on"; hands_back "heard again"
say "qnx off"; sleep 1; say "qnx on"; expect "one second" DRIVER "$BUTTON"
stays "one second" "the decisions came back by themselves, AUTO did not"; hands_back "one second"
say "driver take"; expect "button" DRIVER "$BUTTON"
say "driver none"; sleep 2; expect "car restarts" DRIVER "$BUTTON"
say "driver hold"; expect "given back" AUTO "$CLEAR"
say "conf 40"; expect "old car" TAKEOVER "low confidence"
say "conf 90"; ten_seconds "old car"; expect "old car" DRIVER "$NOBODY"
sleep 2; expect "old car" DRIVER "$NOBODY"   # a request repeated in every frame is one press
say "driver none"; sleep 1; hands_back "given back" "$NOBODY"
echo "-- cat /dev/chaka/decision"; qnx 'ls -l /dev/chaka/; cat /dev/chaka/decision'
if qnx 'echo AUTO > /dev/chaka/decision' 2>/dev/null; then fail "read-only" "/dev/chaka/decision accepted a write"
else pass "read-only" "/dev/chaka/decision refuses writes"; fi

echo "== P3: one dies, the other lives"
qnx 'slay -f takeover_guard >/dev/null'
check "guard killed" "box: UNSURE" box_is UNSURE
if ! qnx 'test -e /dev/chaka/decision' && status_has '^link: up$' && qnx 'echo 127#01 > /dev/chaka/can'; then
  check "bridge alive" "link up, and it still carries frames" log_has 'bus: 127#01'
else fail "bridge alive" "$(qnx cat /dev/chaka/status)"; fi
start_guard; hands_back "guard back"
qnx 'slay -f chaka_bridge >/dev/null'
check "bridge killed" "box: UNSURE" box_is UNSURE
check "guard alive" "/dev/chaka/decision: DRIVER, bridge missing" decision_has '^bridge: missing$'
decision_has '^decision: DRIVER$' || fail "guard alive" "it does not say DRIVER"
start_bridge; hands_back "bridge back"
say "gateway off"; check "gateway lost" "/dev/chaka/status: link down" status_has '^link: down$'
decision_has '^decision: DRIVER$' && pass "gateway lost" "/dev/chaka/decision: DRIVER" || fail "gateway lost" "not DRIVER"
say "gateway on"; expect "gateway back" DRIVER "$BUTTON"; stays "gateway back" "the link came back by itself, AUTO did not"
hands_back "gateway back"

echo "-- cat /dev/chaka/status"; qnx 'cat /dev/chaka/status'
echo "-- guard log in QNX (last lines)"; qnx 'tail -8 /tmp/guard.log'
if grep 'BAD' "$TMP/car.log"; then fail "bytes" "the gateway got malformed data"; fi
[ $FAILED -eq 0 ] && echo "P1 P2 P3: PASS" || echo "P1 P2 P3: FAILED"

if [ "$1" != "--skip-battery" ]; then
  echo "== P4: the battery version still passes"
  kill "$CAR_PID" 2>/dev/null; CAR_PID=; stop_qemu
  bash "$HERE/tools/qemu/run_guard_test.sh" >"$TMP/battery.log" 2>&1; BATTERY=$?
  grep -E '^(PASS|FAIL)|^run_guard_test' "$TMP/battery.log"
  [ $BATTERY -eq 0 ] && echo "P4: PASS" || { FAILED=1; echo "P4: FAILED"; }
fi
[ $FAILED -eq 0 ] && echo "run_takeover_test: ALL PASSED" || echo "run_takeover_test: FAILED"
exit $FAILED
