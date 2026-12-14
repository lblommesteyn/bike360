#!/usr/bin/env python3
"""Evidence camera for Bike360 (runs on the laptop, outside the safety system).

Keeps a rolling 30 s buffer from a webcam in 1 s segments. Listens to the
dashboard's live stream; when a close pass finishes it cuts a clip from 3 s
before the pass to 2 s after, stamps distance, closing speed and time on it,
saves a thumbnail, and serves both to the phone at http://<this-mac>:8090.

  python3 tools/clip_recorder.py --dash http://localhost:8080 --camera 0
"""
import argparse, glob, json, os, shutil, subprocess, sys, threading, time, urllib.request
from datetime import datetime
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "clips")
RING = os.path.join(ROOT, ".ring")
PRE_S, POST_S = 3.0, 2.0


def log(msg):
    print(f"[{datetime.now():%H:%M:%S}] clips  {msg}", flush=True)


def start_camera(camera, size, fps):
    shutil.rmtree(RING, ignore_errors=True)
    os.makedirs(RING, exist_ok=True)
    if os.path.isfile(camera):  # demo footage: loop a video file in real time instead of a webcam
        src = ["-stream_loop", "-1", "-re", "-i", camera, "-vf", f"scale={size.replace('x', ':')},fps={fps}"]
    else:
        src = ["-f", "avfoundation", "-pixel_format", "nv12", "-framerate", str(fps), "-video_size", size, "-i", f"{camera}:none"]
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", *src, "-an", "-c:v", "h264_videotoolbox", "-b:v", "4M",
           "-g", str(fps), "-f", "segment", "-segment_time", "1", "-segment_wrap", "40",
           "-reset_timestamps", "1", os.path.join(RING, "seg%03d.ts")]
    return subprocess.Popen(cmd, stdin=subprocess.DEVNULL)


def cut_clip(ev, ended_at):
    t0, t1 = ended_at - ev["duration_ms"] / 1000 - PRE_S, ended_at + POST_S
    segs = sorted((os.path.getmtime(p), p) for p in glob.glob(os.path.join(RING, "seg*.ts")))
    # a segment's mtime is its end time; keep the ones overlapping [t0, t1]
    use = [p for m, p in segs if m >= t0 and m - 1.2 <= t1]
    if not use:
        log(f"no camera footage for pass #{ev['id']}")
        return
    os.makedirs(ROOT, exist_ok=True)
    stamp = datetime.fromtimestamp(ended_at).strftime("%Y%m%d-%H%M%S")
    base = f"pass-{ev['id']:03d}-{stamp}"
    listfile = os.path.join(RING, f"{base}.txt")
    with open(listfile, "w") as f:
        for p in use:
            f.write(f"file '{p}'\n")
    label = (f"BIKE360  close pass #{ev['id']}  min {ev['min_m']:.2f} m"
             + (f"  closing {ev['peak_mps']:.1f} m/s" if ev["peak_mps"] > 0.3 else "")
             + f"  {datetime.fromtimestamp(ended_at):%Y-%m-%d %H\\:%M\\:%S}")
    out = os.path.join(ROOT, base + ".mp4")
    draw = (f"drawtext=text='{label}':x=24:y=h-60:fontsize=28:fontcolor=white:"
            "box=1:boxcolor=black@0.55:boxborderw=12")
    ok = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0",
                         "-i", listfile, "-vf", draw, "-c:v", "h264_videotoolbox", "-b:v", "4M",
                         "-movflags", "+faststart", out]).returncode == 0
    if not ok:  # drawtext unavailable: keep the footage without the label
        ok = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0",
                             "-i", listfile, "-c", "copy", "-movflags", "+faststart", out]).returncode == 0
    os.remove(listfile)
    if not ok:
        log(f"could not save clip for pass #{ev['id']}")
        return
    mid = max(0.0, PRE_S + ev["duration_ms"] / 2000)
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-ss", f"{mid:.2f}", "-i", out,
                    "-frames:v", "1", "-vf", "scale=320:-1", os.path.join(ROOT, base + ".jpg")])
    meta = dict(ev, video=base + ".mp4", thumb=base + ".jpg", saved_at=ended_at, segments=len(use))
    with open(os.path.join(ROOT, base + ".json"), "w") as f:
        json.dump(meta, f)
    log(f"saved {base}.mp4 ({len(use)} s of footage)")


def watch(dash):
    seen = {}
    while True:
        try:
            with urllib.request.urlopen(f"{dash}/events", timeout=10) as r:
                log(f"listening to {dash}")
                for raw in r:
                    line = raw.decode(errors="replace").strip()
                    if not line.startswith("data: "):
                        continue
                    state = json.loads(line[6:])
                    for ev in state.get("events", []):
                        if ev["status"] == "active" or seen.get(ev["id"]) == "done":
                            continue
                        if ev["ago_s"] * 1000 - ev["duration_ms"] > 15000:
                            seen[ev["id"]] = "done"  # older than our buffer
                            continue
                        seen[ev["id"]] = "done"
                        ended = time.time() - (ev["ago_s"] - ev["duration_ms"] / 1000)
                        threading.Timer(POST_S + 1.2, cut_clip, args=(ev, ended)).start()
        except Exception as e:  # dashboard restarting, network blip
            log(f"dashboard stream lost ({e.__class__.__name__}), retrying")
            time.sleep(1)


class Handler(SimpleHTTPRequestHandler):
    def __init__(self, *a, **k):
        super().__init__(*a, directory=ROOT, **k)

    def end_headers(self):
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def do_GET(self):
        if self.path.startswith("/clips.json"):
            items = []
            for p in sorted(glob.glob(os.path.join(ROOT, "pass-*.json"))):
                with open(p) as f:
                    items.append(json.load(f))
            body = json.dumps(items).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        super().do_GET()

    def log_message(self, *a):
        pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dash", default="http://localhost:8080")
    ap.add_argument("--camera", default="0", help="webcam index (ffmpeg -f avfoundation -list_devices true -i '') or a video file to loop for demos")
    ap.add_argument("--size", default="1280x720")
    ap.add_argument("--fps", type=int, default=30)
    ap.add_argument("--port", type=int, default=8090)
    args = ap.parse_args()
    os.makedirs(ROOT, exist_ok=True)
    cam = start_camera(args.camera, args.size, args.fps)
    time.sleep(2)
    if cam.poll() is not None:
        sys.exit("camera failed to start (check camera permission for this terminal app)")
    log(f"camera {args.camera} recording to a 40 s ring buffer")
    threading.Thread(target=watch, args=(args.dash.rstrip("/"),), daemon=True).start()
    srv = ThreadingHTTPServer(("0.0.0.0", args.port), Handler)
    log(f"serving clips on port {args.port}")
    try:
        srv.serve_forever()
    finally:
        cam.terminate()


if __name__ == "__main__":
    main()
