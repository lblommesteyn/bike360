#!/usr/bin/env python3
"""Turn a QNX kernel trace (traceprinter text) into a compact per-CPU timeline.

    traceprinter -f storm.kev > storm.txt
    python3 kev_timeline.py storm.txt --safety PID --dash PID > trace.json

Output: which process ran on each CPU over a window during the CPU storm, plus
numbers measured by the kernel itself: how much of each CPU went to each role,
and how long the safety core waited between becoming ready and running.
"""
import argparse, json, re, sys

EV = re.compile(r"^t:0x([0-9a-f]+) CPU:(\d+) (\w+)\s*:(\w+)\s*(.*)$")
KV = re.compile(r"(\w+):(\S+)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--safety", type=int, required=True)
    ap.add_argument("--dash", type=int, required=True)
    ap.add_argument("--window-ms", type=float, default=100)
    a = ap.parse_args()

    hz = None
    names = {}                  # pid -> process path
    running = {}                # cpu -> (t, pid, tid, prio)
    segs = []                   # (cpu, t0, t1, pid, tid, prio)
    ready_at = {}               # (pid, tid) -> t when it became READY
    waits = []                  # safety core: READY -> RUNNING, in cycles
    t_first = t_last = None
    pending_name = None

    with open(a.trace, errors="replace") as f:
        for line in f:
            if hz is None and "TRACE_CYCLES_PER_SEC" in line:
                hz = int(line.split("::")[1])
                continue
            if pending_name is not None:
                s = line.strip()
                if s.startswith("pid:"):
                    pending_name["pid"] = int(s[4:])
                elif s.startswith("name:"):
                    if "pid" in pending_name:
                        names[pending_name["pid"]] = s[5:]
                    pending_name = None
                if not line.startswith("t:"):
                    continue
            m = EV.match(line)
            if not m:
                continue
            t = int(m.group(1), 16)
            cpu = int(m.group(2))
            cls, ev, rest = m.group(3), m.group(4), m.group(5)
            if cls == "PROCESS" and ev == "PROCCREATE_NAME":
                pending_name = {}
                continue
            if cls != "THREAD":
                continue
            kv = dict(KV.findall(rest))
            if "pid" not in kv:
                continue
            pid, tid, prio = int(kv["pid"]), int(kv.get("tid", 0)), int(kv.get("priority", -1))
            t_first = t if t_first is None else min(t_first, t)
            t_last = t if t_last is None else max(t_last, t)
            if ev == "THREADY":
                ready_at[(pid, tid)] = t
            elif ev == "THRUNNING":
                if cpu in running:
                    t0, p0, i0, pr0 = running[cpu]
                    segs.append((cpu, t0, t, p0, i0, pr0))
                running[cpu] = (t, pid, tid, prio)
                if pid == a.safety and (pid, tid) in ready_at:
                    waits.append(t - ready_at.pop((pid, tid)))

    hz = hz or 1e9
    bike = {p for p, n in names.items() if n.endswith("bike360")}

    def role(pid, tid, prio):
        if pid == a.safety: return "safety"
        if pid == a.dash: return "dash"
        if pid == 1: return "idle" if prio == 0 else "kernel"
        if pid in bike: return "load"          # storm processes (and the supervisor, which is almost always asleep)
        return "other"

    ncpu = 1 + max(s[0] for s in segs)
    # busiest stretch of the storm: the window where load processes ran the most
    span = t_last - t_first
    win = int(a.window_ms / 1000 * hz)
    best, best_t = -1, t_first
    step = max(1, win // 4)
    for w0 in range(t_first, t_last - win, step):
        load = sum(min(t1, w0 + win) - max(t0, w0) for c, t0, t1, p, i, pr in segs
                   if t1 > w0 and t0 < w0 + win and role(p, i, pr) == "load")
        if load > best:
            best, best_t = load, w0
    w0, w1 = best_t, best_t + win

    out_segs = []
    for c, t0, t1, p, i, pr in segs:
        if t1 <= w0 or t0 >= w1:
            continue
        r = role(p, i, pr)
        out_segs.append([c, round((max(t0, w0) - w0) / hz * 1000, 3), round((min(t1, w1) - w0) / hz * 1000, 3), r])

    share = {}
    for c, t0, t1, p, i, pr in segs:
        r = role(p, i, pr)
        share.setdefault(c, {}).setdefault(r, 0)
        share[c][r] += t1 - t0
    share = {c: {r: round(v / sum(d.values()) * 100, 2) for r, v in d.items()} for c, d in share.items()}

    waits_us = sorted(w / hz * 1e6 for w in waits)
    pct = lambda q: round(waits_us[min(len(waits_us) - 1, int(q * len(waits_us)))], 1) if waits_us else None
    json.dump({
        "cpus": ncpu, "window_ms": a.window_ms, "trace_s": round(span / hz, 3),
        "segments": out_segs,
        "share_pct": share,
        "safety_wakeups": len(waits_us),
        "safety_wait_us": {"p50": pct(.5), "p99": pct(.99), "max": round(waits_us[-1], 1) if waits_us else None},
        "load_procs": len([p for p in bike if p not in (a.safety, a.dash)]),
    }, sys.stdout, separators=(",", ":"))


if __name__ == "__main__":
    main()
