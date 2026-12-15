#!/usr/bin/env python3
"""Break a running Bike360 on purpose and check the safety guarantees held.

    python3 tools/chaos_test.py http://localhost:8080 [--storm-s 26] [--max-delay-ms 20]

Runs against any running system (QNX or a POSIX host) fed by a sensor or by
tools/fake_sonar.py. Steps:
  1. crash the dashboard (SIGSEGV)       -> it comes back, safety core untouched
  2. freeze the dashboard (busy loop)    -> supervisor kills it, safety core untouched
  3. CPU storm on every core             -> passes still detected, loop delay bounded
  4. kill -9 the safety core itself, N times -> supervisor re-arms it, sensor data back
Exit code 0 only if every check passes. Standard library only.
"""
import argparse, json, sys, time, urllib.request

def get(base, path="/state", timeout=1.0):
    with urllib.request.urlopen(base + path, timeout=timeout) as r:
        return json.load(r)

def post(base, path):
    try:
        urllib.request.urlopen(urllib.request.Request(base + path, method="POST"), timeout=2).read()
    except Exception:
        pass   # the crash/freeze endpoints may not answer cleanly; that's the point

def wait_new_dash(base, old_pid, limit_s):
    t0 = time.time()
    while time.time() - t0 < limit_s:
        try:
            d = get(base, timeout=0.5)
            if d["dash"]["pid"] != old_pid:
                return d, (time.time() - t0) * 1000
        except Exception:
            pass
        time.sleep(0.02)
    return None, None

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("base", nargs="?", default="http://localhost:8080")
    ap.add_argument("--storm-s", type=float, default=26, help="storm length; 26 s covers one fake_sonar scenario loop")
    ap.add_argument("--max-delay-ms", type=float, default=20, help="worst allowed safety-loop delay during the storm")
    ap.add_argument("--no-expect-pass", action="store_true", help="don't require a close pass during the storm (real sensor, nobody passing)")
    ap.add_argument("--kills", type=int, default=20, help="how many times to SIGKILL the safety core in step 4 (0 skips)")
    ap.add_argument("--max-rearm-ms", type=float, default=200, help="worst allowed kill -> re-armed time")
    ap.add_argument("--json", help="write the measurements to this file")
    a = ap.parse_args()
    base = a.base.rstrip("/")
    results = []
    def check(name, ok, detail):
        results.append((name, ok, detail))
        print(f"  {'PASS' if ok else 'FAIL'}  {name}: {detail}", flush=True)

    d0 = get(base)
    safety_pid, restarts0 = d0["safety"]["pid"], d0["super"]["safety_restarts"]
    print(f"Bike360 at {base}: {d0['super']['os']}, isolation: {d0['super']['partitions']}")

    print("1. crash the dashboard")
    post(base, "/chaos/crash")
    d, ms = wait_new_dash(base, d0["dash"]["pid"], 10)
    check("dashboard restarted after crash", d is not None, f"{ms:.0f} ms" if d else "did not come back in 10 s")
    if d: check("safety core untouched by crash", d["safety"]["pid"] == safety_pid and d["super"]["safety_restarts"] == restarts0,
                f"pid {d['safety']['pid']}, restarts {d['super']['safety_restarts']}")

    print("2. freeze the dashboard")
    d1 = get(base)
    post(base, "/chaos/hang")
    d, ms = wait_new_dash(base, d1["dash"]["pid"], 10)
    check("frozen dashboard killed and restarted", d is not None, f"{ms:.0f} ms" if d else "still frozen after 10 s")
    if d: check("safety core untouched by freeze", d["safety"]["pid"] == safety_pid and d["super"]["safety_restarts"] == restarts0,
                f"heartbeat {d['safety']['heartbeat_age_ms']:.0f} ms old")

    print(f"3. CPU storm for {a.storm_s:.0f} s")
    d2 = get(base)
    first_new = max([e["id"] for e in d2["events"]], default=0)
    post(base, f"/chaos/load?s={a.storm_s:.0f}")
    t0, states, hogs_seen, alert_while_storm = time.time(), set(), 0, False
    while time.time() - t0 < a.storm_s + 2:
        try:
            d = get(base, timeout=0.5)
            hogs_seen = max(hogs_seen, d["super"]["hog_procs"])
            states.add(d["state"])
            if d["state"] == "ALERT" and d["super"]["hog_procs"] > 0:
                alert_while_storm = True
        except Exception:
            pass
        time.sleep(0.1)
    d = get(base)
    new_passes = [e for e in d["events"] if e["id"] > first_new]
    check("storm ran", hogs_seen > 0, f"{hogs_seen} busy processes")
    if not a.no_expect_pass:
        check("close pass detected during the storm", alert_while_storm and len(new_passes) > 0,
              f"{len(new_passes)} new pass(es), closest {min((e['min_m'] for e in new_passes), default=0):.2f} m")
    worst = d["safety"]["loop_late_max_load_ms"]
    check(f"safety loop delay under storm <= {a.max_delay_ms:.0f} ms", 0 < worst <= a.max_delay_ms, f"worst {worst:.2f} ms")
    check("safety core never restarted", d["safety"]["pid"] == safety_pid and d["super"]["safety_restarts"] == restarts0,
          f"restarts {d['super']['safety_restarts']}")
    lat = d["latency"]
    if lat.get("p50_us") is not None:
        print(f"  info  alarm path (frame in -> buzzer byte out): p50 {lat['p50_us']:.0f} us, max {lat['max_us']:.0f} us")

    rearm, back = [], []
    if a.kills > 0:
        print(f"4. kill -9 the safety core {a.kills} times")
        for i in range(a.kills):
            before = get(base)["super"]
            post(base, "/chaos/kill_safety")
            t0, s = time.time(), None
            while time.time() - t0 < 5:
                try:
                    s = get(base, timeout=0.5)["super"]
                    if s["safety_kills"] > before["safety_kills"] and s["safety_rearm_ms"] > 0 and s["safety_sensor_back_ms"] > 0:
                        break
                except Exception:
                    pass
                time.sleep(0.01)
            if s and s["safety_rearm_ms"] > 0:
                rearm.append(s["safety_rearm_ms"])
                if s["safety_sensor_back_ms"] > 0: back.append(s["safety_sensor_back_ms"])
            time.sleep(0.4)
        def pct(v, q): v = sorted(v); return v[min(len(v) - 1, int(len(v) * q))] if v else float("nan")
        check("safety core re-armed after every kill", len(rearm) == a.kills, f"{len(rearm)}/{a.kills}")
        if rearm:
            check(f"kill -> re-armed <= {a.max_rearm_ms:.0f} ms", max(rearm) <= a.max_rearm_ms,
                  f"p50 {pct(rearm, .5):.1f} ms, max {max(rearm):.1f} ms")
        if back:
            print(f"  info  kill -> sensor data flowing again: p50 {pct(back, .5):.0f} ms, max {max(back):.0f} ms "
                  f"({len(back)}/{a.kills}; includes the sensor bridge reconnecting)")
    if a.json:
        json.dump({"results": [{"check": n, "ok": ok, "detail": det} for n, ok, det in results],
                   "rearm_ms": rearm, "sensor_back_ms": back, "os": d0["super"]["os"]}, open(a.json, "w"), indent=1)

    failed = [r for r in results if not r[1]]
    print(f"\n{len(results) - len(failed)}/{len(results)} checks passed" + ("" if not failed else ": " + ", ".join(r[0] for r in failed)))
    sys.exit(1 if failed else 0)

if __name__ == "__main__":
    main()
