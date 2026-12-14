#!/bin/bash
cd "${QNXVM:-$HOME/qnxvm}"; systemctl --user stop qnxvm 2>/dev/null; ./stopvm.sh
