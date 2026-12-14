#!/bin/bash
# Boot the bike360 QNX VM in the background (survives the WSL shell closing)
cd "${QNXVM:-$HOME/qnxvm}"; ./stop.sh >/dev/null 2>&1
systemd-run --user --unit=qnxvm --collect -p KillMode=process bash -c 'cd "${QNXVM:-$HOME/qnxvm}"; ./runvm.sh; sleep infinity'
