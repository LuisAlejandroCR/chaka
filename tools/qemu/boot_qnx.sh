#!/bin/bash
# boot_qnx.sh: boots the QNX 8.0 QEMU image from ~/qnx-work/vm (WSL2, no KVM) with SSH on
# 127.0.0.1:2222 and the serial console in output/serial.log; waits until SSH answers.
# Stop it with: kill "$(cat ~/qnx-work/vm/output/qemu.pid)"
# It boots from the raw disk and not from disk-qemu.vmdk: QEMU adds a parentCID line to that 512-byte descriptor on
# every boot, and after about 20 the line that names the disk falls off the end and QNX finds no file system.
set -e
cd ~/qnx-work/vm
qemu-system-x86_64 -smp 2 -cpu max -m 1G -kernel output/ifs.bin \
  -drive file=output/disk-qemu,format=raw,if=ide,id=drv0 \
  -netdev user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22 -device virtio-net-pci,netdev=net0 \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
  -display none -serial file:output/serial.log -pidfile output/qemu.pid -daemonize 2>/dev/null
echo "boot_qnx: qemu pid $(cat output/qemu.pid)"
OPTS="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10 -i $HOME/.ssh/id_ed25519"
for i in $(seq 1 24); do
  if ssh $OPTS -p 2222 root@127.0.0.1 true 2>/dev/null; then echo "boot_qnx: ssh ready"; exit 0; fi
  sleep 5
done
echo "boot_qnx: ssh did not answer in 120 s; see output/serial.log" >&2
exit 1
