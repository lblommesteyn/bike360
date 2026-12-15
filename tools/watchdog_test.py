#!/usr/bin/env python3
"""Hang the safety core on purpose and measure how Bike360 recovers.

    python3 tools/watchdog_test.py http://<qnx-host>:8080 [--hangs 10] [--hang-all] [--out results.json]

1. --hangs N: SIGSTOP the safety core N times. It is alive but silent; the
   supervisor must notice the missing heartbeat, kill it and start a fresh one.
   Measures freeze -> new safety core armed.
2. --hang-all: SIGSTOP the safety core AND stop the supervisor. Nothing in
   software is left to help; the hardware watchdog (ib700, kicked by the safety
   core every 10 ms tick) must reset the machine. Measures freeze -> machine
   reset -> alarm re-armed by the boot image.
Standard library only.
"""
import argparse, json, time, urllib.request

def get(base, timeout=0.5):
    with urllib.request.urlopen(base + "/state", timeout=timeout) as r:
        return json.load(r)

def post(base, path):
    try: urllib.request.urlopen(urllib.request.Request(base + path, method="POST"), timeout=2).read()
    except Exception: pass

def pct(v, q): v = sorted(v); return v[min(len(v) - 1, int(len(v) * q))]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("base", nargs="?", default="http://localhost:8080")
    ap.add_argument("--hangs", type=int, default=10)
    ap.add_argument("--hang-all", action="store_true")
    ap.add_argument("--out")
    a = ap.parse_args()
    base = a.base.rstrip("/")
    res = {"hangs_ms": []}
    d0 = get(base)
    if not d0["safety"].get("watchdog"):
        print("note: hardware watchdog is not armed on this system")
    print(f"1. freeze the safety core {a.hangs} times (supervisor must notice and replace it)")
    for i in range(a.hangs):
        before = get(base)
        pid0 = before["safety"]["pid"]
        post(base, "/chaos/hang_safety")
        t0 = time.time()
        while time.time() - t0 < 5:
            try:
                d = get(base)
                if d["safety"]["pid"] != pid0 and d["super"]["safety_rearm_ms"] > 0:
                    res["hangs_ms"].append(d["super"]["safety_rearm_ms"])
                    break
            except Exception:
                pass
            time.sleep(0.02)
        time.sleep(0.6)
    h = res["hangs_ms"]
    if h:
        print(f"  {len(h)}/{a.hangs} replaced; freeze -> new core armed: p50 {pct(h, .5):.0f} ms, max {max(h):.0f} ms")
    if a.hang_all:
        print("2. freeze the safety core and the supervisor (only the hardware watchdog is left)")
        boot0 = get(base)["super"]["uptime_s"]
        t0 = time.time()
        post(base, "/chaos/hang_all")
        down = None
        while time.time() - t0 < 90:
            try:
                d = get(base, timeout=0.3)
                if d["super"]["uptime_s"] < boot0 and d["safety"]["frames"] > 0 and d["state"] != "WAITING":
                    res["hang_all_s"] = time.time() - t0
                    res["hang_all_down_s"] = down
                    res["armed_since_boot_s"] = d["safety"]["armed_since_boot_s"]
                    print(f"  machine reset by the watchdog; alarm live again {res['hang_all_s']:.1f} s after the freeze "
                          f"(armed {d['safety']['armed_since_boot_s']:.2f} s after the new kernel started)")
                    break
            except Exception:
                if down is None: down = time.time() - t0
            time.sleep(0.1)
        else:
            print("  FAIL: no recovery within 90 s")
    if a.out:
        json.dump(res, open(a.out, "w"), indent=1)

if __name__ == "__main__":
    main()
