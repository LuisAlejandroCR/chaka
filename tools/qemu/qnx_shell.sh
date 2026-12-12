#!/bin/bash
# qnx_shell.sh: QNX behind a pipe, for tools/host/rehearse.py. Builds the bridge and the takeover guard, boots QNX in
# QEMU and copies them to /tmp there. Then every line of stdin runs in QNX: its output comes back, and after it a line
# "::<exit code>". The first "::0" means that QNX is ready. When stdin closes, QEMU stops, however the caller ended.
# Differs from run_takeover_test.sh, which holds its own cases and uses no boards. Needs the SDP and the image, as it does.
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"
PIDFILE=~/qnx-work/vm/output/qemu.pid
OPTS="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10
  -o ControlMaster=auto -o ControlPath=$TMP/ssh -o ControlPersist=yes -i $HOME/.ssh/id_ed25519"

if pgrep -x qemu-system-x86 >/dev/null; then
  echo "qnx_shell: a QEMU is already running; stop it first: kill \"\$(cat $PIDFILE)\"" >&2
  exit 1
fi
cleanup() {
  ssh $OPTS -p 2222 -O exit root@127.0.0.1 2>/dev/null
  [ -f "$PIDFILE" ] && kill "$(cat "$PIDFILE")" 2>/dev/null
  for _ in $(seq 1 20); do pgrep -x qemu-system-x86 >/dev/null || { echo "qnx_shell: QEMU stopped" >&2; return; }; sleep 0.5; done
  echo "qnx_shell: QEMU STILL RUNNING" >&2
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP

source ~/qnx800/qnxsdp-env.sh >/dev/null
for d in bridge takeover_guard; do
  make -C "$HERE/qnx/$d" all >"$TMP/build.log" 2>&1 || { cat "$TMP/build.log" >&2; exit 1; }
done
bash "$HERE/tools/qemu/boot_qnx.sh" >&2 </dev/null || exit 1
scp -O -q $OPTS -P 2222 "$HERE/qnx/bridge/build/chaka_bridge" "$HERE/qnx/takeover_guard/build/takeover_guard" \
  root@127.0.0.1:/tmp/ </dev/null || exit 1
echo "::0"
while IFS= read -r line; do
  out="$(ssh $OPTS -p 2222 root@127.0.0.1 "$line" 2>&1 </dev/null)"; code=$?
  [ -n "$out" ] && printf '%s\n' "$out"
  printf '::%s\n' "$code"
done
