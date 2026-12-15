#!/bin/bash
# Boot the whole system against the simulated sensor and break it on purpose.
# Used by CI on every push; runs the same on QNX-less hosts (priority-only isolation).
#   tools/system_test.sh [max_storm_delay_ms]
set -u
cd "$(dirname "$0")/.."
MAXD="${1:-100}"
PORT="${B360_HTTP:-8080}"
WORK="$(mktemp -d)"
cleanup() { kill "$B360" "$SONAR" 2>/dev/null; wait 2>/dev/null; rm -rf "$WORK"; }
trap cleanup EXIT

make -C qnx build/bike360 >/dev/null || exit 1
python3 tools/fake_sonar.py >"$WORK/pty" 2>/dev/null &
SONAR=$!
for _ in $(seq 50); do [ -s "$WORK/pty" ] && break; sleep 0.1; done
PTY="$(head -1 "$WORK/pty")"
./qnx/build/bike360 run --serial "$PTY" --web web/index.html --http "$PORT" --log "$WORK/events.jsonl" >"$WORK/run.log" 2>&1 &
B360=$!
for _ in $(seq 100); do curl -sf "localhost:$PORT/state" >/dev/null && break; sleep 0.1; done
python3 tools/chaos_test.py "http://localhost:$PORT" --max-delay-ms "$MAXD" --storm-s "${B360_STORM_S:-26}" --kills "${B360_KILLS:-10}"
STATUS=$?
[ $STATUS -eq 0 ] || { echo "--- bike360 log"; tail -40 "$WORK/run.log"; }
exit $STATUS
