#!/bin/bash
# run_echo_test.sh: CA2 helper. Boots QNX in QEMU, copies qnx/echo_client into the guest and runs it
# against <host> <port>. With no arguments it starts a local echo in WSL, reached as 10.0.2.2 from
# the guest (self-test). Always stops QEMU at the end.
HOST=${1:-10.0.2.2}; PORT=${2:-7000}
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
if [ "$HOST" = 10.0.2.2 ]; then
  python3 -c '
import socket
s=socket.socket();s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1);s.bind(("127.0.0.1",7000));s.listen()
c,_=s.accept()
while (d:=c.recv(4096)): c.sendall(d)
' & ECHO_PID=$!
fi
bash "$HERE/tools/qemu/boot_qnx.sh" || { kill "$(cat ~/qnx-work/vm/output/qemu.pid)" 2>/dev/null; exit 1; }
OPTS="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10 -i $HOME/.ssh/id_ed25519"
scp -O -q $OPTS -P 2222 "$HERE/qnx/echo_client/echo_client" root@127.0.0.1:/tmp/echo_client
ssh $OPTS -p 2222 root@127.0.0.1 "/tmp/echo_client $HOST $PORT 5; echo exit=\$?"
[ -n "$ECHO_PID" ] && kill "$ECHO_PID" 2>/dev/null
kill "$(cat ~/qnx-work/vm/output/qemu.pid)"; sleep 2
pgrep -f qemu-system-x86_64 >/dev/null && echo "QEMU STILL RUNNING" || echo "QEMU stopped"
