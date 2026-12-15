#!/bin/bash
# start the bike360 QNX VM headless with user-mode networking (no sudo needed)
# COM1 -> console log file; COM2 -> TCP 7001 on the host, which QNX sees as /dev/ser2
# (the sensor link: bridge -> UART -> devc-ser8250 -> safety core, no network stack in the path)
# ib700: hardware watchdog the safety core kicks every tick; 2 s without a kick resets the machine
cd "${QNXVM:-$HOME/qnxvm}"
[ -f output/qemu.pid ] && kill $(cat output/qemu.pid) 2>/dev/null && sleep 1
KVM="-cpu max"; [ -w /dev/kvm ] && KVM="-enable-kvm -cpu host"
setsid nohup qemu-system-x86_64 -smp 4 $KVM -m 1G \
  -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
  -netdev user,id=net0,hostfwd=tcp::8080-:8080,hostfwd=tcp::7000-:7000,hostfwd=tcp::2222-:22 \
  -device virtio-net-pci,netdev=net0 \
  -device ib700 -action watchdog=reset \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
  -pidfile output/qemu.pid -display none -monitor none -kernel output/ifs.bin \
  -serial file:output/qemu.out -serial tcp:127.0.0.1:7001,server=on,wait=off $(cat output/build/qemu_options) >output/qemu.log 2>&1 </dev/null &
echo started
