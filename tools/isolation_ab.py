#!/usr/bin/env python3
"""A/B: the same CPU storm with QNX's protections switched on and off.

    python3 tools/isolation_ab.py http://localhost:8080 [--storm-s 15] [--out docs/results/isolation_ab.json]

For each mode the supervisor restarts the safety core with that configuration,
then the dashboard starts the same storm (2 busy processes per CPU):
  full      core isolation (safety core alone on the last CPU) + SCHED_FIFO 40
  priority  no core isolation, SCHED_FIFO 40 only
  none      no core isolation, safety core at the same priority as the load
The safety core times every 10 ms tick; a tick more than 10 ms late is a missed
deadline. Ends back in `full`. Standard library only.
"""
import argparse, json, time, urllib.request

EDGES = [0.05, 0.1, 0.2, 0.5, 1, 2, 3, 5, 10, 20, 50]
MODES = [("full", "core isolation + SCHED_FIFO"), ("priority", "SCHED_FIFO only"), ("none", "neither")]

def get(base):
    with urllib.request.urlopen(base + "/state", timeout=2) as r:
        return json.load(r)

def post(base, path):
    try: urllib.request.urlopen(urllib.request.Request(base + path, method="POST"), timeout=3).read()
    except Exception: pass

def wait(base, cond, limit=30):
    t0 = time.time()
    while time.time() - t0 < limit:
        try:
            d = get(base)
            if cond(d): return d
        except Exception: pass
        time.sleep(0.1)
    raise SystemExit("timed out waiting for the system")

def pctl(hist, q):
    n = sum(hist); k = 0
    for i, c in enumerate(hist):
        k += c
        if k >= q * n: return f"<= {EDGES[i]:g} ms" if i < len(EDGES) else "> 50 ms"
    return "--"

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("base", nargs="?", default="http://localhost:8080")
    ap.add_argument("--storm-s", type=float, default=15)
    ap.add_argument("--out")
    a = ap.parse_args()
    base = a.base.rstrip("/")
    rows = []
    for mode, label in MODES:
        pid = get(base)["safety"]["pid"]
        post(base, f"/chaos/mode?m={mode}")
        wait(base, lambda d: d["safety"]["pid"] != pid and d["safety"]["alive"] and d["safety"]["frames"] > 20)
        time.sleep(2.5)   # past the start-up window the core ignores
        post(base, f"/chaos/load?s={a.storm_s:.0f}")
        wait(base, lambda d: d["super"]["hog_procs"] > 0)
        wait(base, lambda d: d["super"]["hog_procs"] == 0 or d["super"]["hog_left_s"] <= 0, a.storm_s + 20)
        time.sleep(0.5)
        d = get(base)
        s = d["safety"]
        h = s["load_late_hist"]
        row = {"mode": mode, "label": label, "os": d["super"]["os"], "ncpus": d["super"]["ncpus"],
               "hogs": d["super"]["hog_procs"] or 2 * d["super"]["ncpus"], "sched_fifo": s["sched_fifo"],
               "ticks": s["load_ticks"], "missed": s["load_missed"], "worst_ms": s["loop_late_max_load_ms"],
               "p50": pctl(h, .5), "p99": pctl(h, .99), "hist": h, "hist_edges_ms": EDGES}
        rows.append(row)
        print(f"{mode:9s} worst {row['worst_ms']:8.2f} ms   p99 {row['p99']:>9s}   missed {row['missed']}/{row['ticks']}", flush=True)
        time.sleep(1)
    post(base, "/chaos/mode?m=full")
    print("\n| Configuration | Ticks under storm | p99 lateness | Worst | Missed 10 ms deadline |")
    print("|---|---:|---:|---:|---:|")
    for r in rows:
        print(f"| {r['label']} | {r['ticks']:,} | {r['p99']} | {r['worst_ms']:.2f} ms | **{r['missed']:,}** |")
    if a.out:
        json.dump(rows, open(a.out, "w"), indent=1)
        print(f"\nsaved {a.out}")

if __name__ == "__main__":
    main()
