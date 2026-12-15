"""Original score, sound effects and final mix for the Bike360 demo.

Everything here is synthesized from scratch (no samples, no third-party music).
Scene starts mirror src/Demo.tsx. Writes public/audio/mix.wav.
    python mix.py
"""
import subprocess, os
import numpy as np
from scipy import signal
from scipy.io import wavfile

SR = 48000
FPS = 30
HERE = os.path.dirname(os.path.abspath(__file__))
PUB = os.path.join(HERE, "..", "public")
rng = np.random.default_rng(7)

# scene lengths in seconds, same order and rounding as Demo.tsx
SCENES = [("hook", 17.5), ("title", 9), ("build", 20.5), ("hand", 5.9), ("radar", 13), ("arch", 14.5),
          ("crash", 16), ("storm", 12), ("ab", 13), ("trace", 13.5), ("kill", 10), ("boot", 13), ("outro", 9)]
START, t = {}, 0
for k, d in SCENES:
    START[k] = t / FPS
    t += round(d * FPS)
TOTAL = t / FPS
N = int(TOTAL * SR) + SR


def tt(n):
    return np.arange(n) / SR


def env_adsr(n, a=0.01, d=0.1, s=0.7, r=0.2):
    e = np.ones(n) * s
    na, nd, nr = int(a * SR), int(d * SR), int(r * SR)
    na = min(na, n); e[:na] = np.linspace(0, 1, na)
    nd = min(nd, n - na); e[na:na + nd] = np.linspace(1, s, nd)
    nr = min(nr, n); e[n - nr:] *= np.linspace(1, 0, nr)
    return e


def lp(x, fc, order=2):
    b, a = signal.butter(order, fc / (SR / 2), "low")
    return signal.lfilter(b, a, x)


def hp(x, fc, order=2):
    b, a = signal.butter(order, fc / (SR / 2), "high")
    return signal.lfilter(b, a, x)


def bp(x, lo, hi, order=2):
    b, a = signal.butter(order, [lo / (SR / 2), hi / (SR / 2)], "band")
    return signal.lfilter(b, a, x)


def add(buf, x, at, gain=1.0):
    i = int(at * SR)
    if i >= len(buf):
        return
    x = x[: len(buf) - i]
    buf[i: i + len(x)] += gain * x


def hz(note):  # MIDI -> Hz
    return 440.0 * 2 ** ((note - 69) / 12)


# ---------------------------------------------------------------- instruments
def pad(notes, dur, bright=1400):
    n = int(dur * SR); x = np.zeros(n); tm = tt(n)
    for m in notes:
        for det in (-0.07, 0.0, 0.06):
            f = hz(m + det)
            ph = rng.random() * 2 * np.pi
            x += signal.sawtooth(2 * np.pi * f * tm + ph) * 0.18
    x = lp(x, bright, 2)
    x *= env_adsr(n, a=min(1.2, dur / 3), d=0.4, s=0.85, r=min(1.5, dur / 3))
    return x / max(1, len(notes))


def pluck(m, dur=0.9, bright=0.6):
    f = hz(m); n = int(dur * SR); tm = tt(n)
    x = sum((bright ** k) * np.sin(2 * np.pi * f * (k + 1) * tm) / (k + 1) for k in range(6))
    return x * np.exp(-tm * 5.5) * env_adsr(n, 0.003, 0.05, 1.0, 0.05)


def bass(m, dur):
    f = hz(m); n = int(dur * SR); tm = tt(n)
    x = np.sin(2 * np.pi * f * tm) + 0.25 * np.sin(2 * np.pi * 2 * f * tm)
    return lp(x, 600) * env_adsr(n, 0.01, 0.1, 0.8, 0.08)


def kick():
    n = int(0.35 * SR); tm = tt(n)
    f = 45 + 90 * np.exp(-tm * 30)
    return np.sin(2 * np.pi * np.cumsum(f) / SR) * np.exp(-tm * 9)


def hat(open_=False):
    n = int((0.18 if open_ else 0.05) * SR)
    return hp(rng.standard_normal(n), 7000) * np.exp(-tt(n) * (18 if open_ else 70)) * 0.5


def noise_sweep(dur, f0, f1, gain=1.0):
    n = int(dur * SR); x = rng.standard_normal(n); out = np.zeros(n); blk = 1024
    for i in range(0, n, blk):
        fc = f0 * (f1 / f0) ** (i / n)
        lo, hi = max(40, fc * 0.6), min(SR / 2 - 100, fc * 1.6)
        out[i:i + blk] = bp(x[i:i + blk], lo, hi, 1)
    return out * np.sin(np.pi * np.linspace(0, 1, n)) * gain


# ---------------------------------------------------------------- score
music = np.zeros(N)
BPM = 96; beat = 60 / BPM; bar = 4 * beat

# chord voicings (MIDI)
Bm, G, D, A, Em, Fs = [47, 54, 59, 62, 66], [43, 50, 55, 59, 62], [50, 54, 57, 62, 66], [45, 52, 57, 61, 64], [40, 47, 52, 55, 59], [42, 49, 54, 58, 61]
WARM = [D, A, Bm, G]
TENSE = [Bm, G, Em, Fs]
DRIVE = [Bm, G, D, A]


def section(t0, t1, chords, arp=False, drums=0, bassline=False, bright=1400, padgain=1.0):
    t = t0; i = 0
    while t < t1 - 0.01:
        d = min(bar, t1 - t)
        ch = chords[i % len(chords)]
        add(music, pad(ch, d + 0.6, bright), t, 0.5 * padgain)
        if bassline:
            for s in range(8):
                ts = t + s * beat / 2
                if ts < t1:
                    add(music, bass(ch[0] - 12, beat / 2 * 0.9), ts, 0.38)
        if arp:
            pat = [ch[1], ch[2], ch[3], ch[4], ch[3], ch[2], ch[3], ch[4]]
            for s, m in enumerate(pat):
                ts = t + s * beat / 2
                if ts < t1:
                    add(music, pluck(m + 12), ts, 0.10)
        if drums:
            for b in range(4):
                tb = t + b * beat
                if tb >= t1:
                    break
                if b % 2 == 0 or drums > 1:
                    add(music, kick(), tb, 0.55 if b % 2 == 0 else 0.35)
                add(music, hat(), tb + beat / 2, 0.16)
                if drums > 1:
                    add(music, hat(), tb + beat / 4 * 3, 0.07)
        t += bar; i += 1


S = START
section(0, S["title"], [Bm, G], bright=700, padgain=0.9)                         # hook: dark, still
section(S["title"], S["radar"], WARM, arp=True, bright=1500)                     # title, build, hand
section(S["radar"], S["crash"], WARM, arp=True, drums=1, bassline=True)         # radar, arch
section(S["crash"], S["ab"], TENSE, arp=False, drums=2, bassline=True, bright=1100)  # crash, storm
section(S["ab"], S["outro"], DRIVE, arp=True, drums=1, bassline=True, bright=1700)   # proof
# outro: one long resolving chord
add(music, pad(D + [69], TOTAL - S["outro"] + 0.5, 1800), S["outro"], 0.75)
add(music, pluck(74, 2.5), S["outro"] + 0.3, 0.18)
add(music, pluck(78, 2.5), S["outro"] + 0.55, 0.14)
add(music, pluck(81, 3.0), S["outro"] + 0.8, 0.12)
# risers into the chaos section and into the proof section
add(music, noise_sweep(2.4, 300, 6000, 0.22), S["crash"] - 2.4)
add(music, noise_sweep(1.6, 400, 5000, 0.16), S["ab"] - 1.6)

# ---------------------------------------------------------------- sound effects
sfx = np.zeros(N)


def tick(f=2200, g=1.0):
    n = int(0.045 * SR); tm = tt(n)
    return np.sin(2 * np.pi * f * tm) * np.exp(-tm * 120) * g


def pop():
    n = int(0.12 * SR); tm = tt(n)
    f = 900 + 600 * np.exp(-tm * 40)
    return np.sin(2 * np.pi * np.cumsum(f) / SR) * np.exp(-tm * 35)


def chime(m=86):
    return (pluck(m, 1.2, 0.3) + 0.6 * pluck(m + 7, 1.2, 0.3)) * 0.8


def boom():
    n = int(1.6 * SR); tm = tt(n)
    f = 38 + 50 * np.exp(-tm * 6)
    x = np.sin(2 * np.pi * np.cumsum(f) / SR) * np.exp(-tm * 2.5)
    return x + lp(rng.standard_normal(n), 300) * np.exp(-tm * 6) * 0.3


def glitch(dur=0.35):
    n = int(dur * SR); x = rng.standard_normal(n)
    gate = (np.floor(tt(n) * 38) % 2).astype(float)
    sq = signal.square(2 * np.pi * 180 * tt(n)) * 0.4
    return (bp(x, 800, 5000) * 0.7 + sq) * gate * np.exp(-tt(n) * 4)


def stall(dur=2.3):
    n = int(dur * SR); tm = tt(n)
    f = 220 * np.exp(-tm * 1.2) + 40
    x = signal.sawtooth(2 * np.pi * np.cumsum(f) / SR) * 0.3
    return lp(x, 900) * env_adsr(n, 0.05, 0.2, 0.8, 0.6)


def buzzer(dur):
    """The board's alarm: 2.7 kHz tone, 90 ms on / 90 ms off."""
    n = int(dur * SR); tm = tt(n)
    on = (np.floor(tm / 0.09) % 2 == 0).astype(float)
    return signal.square(2 * np.pi * 2700 * tm) * on * 0.25


def whoosh(dur=0.7, g=0.5):
    return noise_sweep(dur, 300, 3500, g)


def keys():
    n = int(0.03 * SR)
    return bp(rng.standard_normal(n), 1500, 6000) * np.exp(-tt(n) * 160) * 0.6


add(sfx, whoosh(3.5, 0.18), 2.0)                          # hook: a car passing in the clip
add(sfx, boom(), S["title"] + 0.05, 0.55)                  # title lands
add(sfx, chime(86), S["title"] + 0.5, 0.25)
for i in range(5):                                         # build callouts
    add(sfx, pop(), S["build"] + 0.9 + i * 0.7, 0.30)
add(sfx, whoosh(0.6, 0.25), S["hand"] - 0.3)
add(sfx, pop(), S["radar"] + 8.6, 0.30)                    # 0.16 ms stat
add(sfx, buzzer(0.8), S["radar"] + 9.4, 0.20)              # close pass in the footage
for d in (0.2, 2.2, 5.0):                                  # architecture build-up
    add(sfx, whoosh(0.5, 0.25), S["arch"] + d)
add(sfx, tick(1400, 0.5), S["arch"] + 2.3)
c0 = S["crash"]
add(sfx, glitch(), c0 + 3.05, 0.55)                        # dashboard crashes
add(sfx, chime(91), c0 + 3.4, 0.30)                        # back in 0.3 s
add(sfx, stall(), c0 + 11.0, 0.45)                         # freeze
add(sfx, glitch(0.2), c0 + 13.35, 0.40)                    # supervisor kills it
add(sfx, chime(93), c0 + 13.45, 0.30)
st = S["storm"]
add(sfx, noise_sweep(1.2, 120, 2200, 0.35), st + 0.4)     # storm starts
add(sfx, lp(rng.standard_normal(int(9 * SR)), 180) * 0.25, st + 1.2)  # rumble under the storm
add(sfx, buzzer(0.75), st + 9.2, 0.22)                     # close pass mid-storm
add(sfx, pop(), st + 9.2, 0.30); add(sfx, pop(), st + 9.87, 0.30)
ab = S["ab"]
for i in range(3):
    add(sfx, tick(1800, 0.6), ab + 1.2 + i * 0.9)
add(sfx, boom(), ab + 3.0, 0.45)                           # the 534 bar
tr = S["trace"]
add(sfx, pop(), tr + 2.0, 0.30); add(sfx, pop(), tr + 2.6, 0.30)
k0 = S["kill"]
for i in range(100):                                       # 100 kills fill in
    add(sfx, tick(2600 + (i % 5) * 120, 0.25), k0 + 0.8 + i * 0.034)
for d in (4.4, 5.0, 5.6):
    add(sfx, pop(), k0 + d, 0.32)
b0 = S["boot"]
for i in range(12):                                        # console lines appear
    for j in range(5):
        add(sfx, keys(), b0 + 0.6 + i * 0.55 + j * 0.045, 0.35)
add(sfx, chime(86), S["outro"] + 0.1, 0.22)

# ---------------------------------------------------------------- voice and clip audio
voice = np.zeros(N)
VOKEYS = {"hook": "hook", "title": "title", "build": "build", "hand": "hwA", "radar": "radar", "arch": "arch",
          "crash": "crash", "storm": "storm", "ab": "ab", "trace": "trace", "kill": "kill", "boot": "boot", "outro": "outro"}


def load(path):
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-ac", "1", "-ar", str(SR), "-f", "f32le", "-"],
                         capture_output=True, check=True).stdout
    return np.frombuffer(raw, dtype=np.float32).astype(np.float64)


for scene, k in VOKEYS.items():
    v = load(os.path.join(PUB, "vo", "final", f"{k}.wav"))
    add(voice, v, START[scene] + (0.15 if scene == "hand" else 10 / FPS))

# the real buzzer from the hand clip, slowed to match the 0.93x picture without changing pitch
clip = subprocess.run(["ffmpeg", "-v", "error", "-i", os.path.join(PUB, "user", "hardware.mp4"), "-vn", "-af", "atempo=0.93,highpass=f=120",
                       "-ac", "1", "-ar", str(SR), "-f", "f32le", "-"], capture_output=True, check=True).stdout
clipa = np.frombuffer(clip, dtype=np.float32).astype(np.float64)
clipa *= 0.5 / (np.max(np.abs(clipa)) + 1e-9)
fade = np.ones(len(clipa)); f = int(0.15 * SR); fade[:f] = np.linspace(0, 1, f); fade[-f:] = np.linspace(1, 0, f)
add(sfx, clipa * fade, START["hand"], 0.9)

# ---------------------------------------------------------------- mix: duck music under the voice
venv = np.abs(voice)
win = int(0.25 * SR)
venv = np.convolve(venv, np.ones(win) / win, mode="same")
speaking = (venv > 0.01).astype(float)
smooth = int(0.35 * SR)
speaking = np.convolve(speaking, np.ones(smooth) / smooth, mode="same")
duck = 1.0 - 0.62 * np.clip(speaking, 0, 1)

mix = voice * 1.0 + music * 0.30 * duck + sfx * 0.55 * (1.0 - 0.35 * np.clip(speaking, 0, 1))
# fade the whole thing in and out
fi, fo = int(0.6 * SR), int(2.5 * SR)
end = int(TOTAL * SR)
mix = mix[:end]
mix[:fi] *= np.linspace(0, 1, fi)
mix[-fo:] *= np.linspace(1, 0, fo)
mix /= max(1.0, np.max(np.abs(mix)) / 0.95)

os.makedirs(os.path.join(PUB, "audio"), exist_ok=True)
raw = os.path.join(PUB, "audio", "mix_raw.wav")
wavfile.write(raw, SR, (mix * 32767).astype(np.int16))
# loudness for YouTube with a true-peak ceiling
subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", raw, "-af", "loudnorm=I=-14:TP=-1.2:LRA=9", "-ar", str(SR),
                os.path.join(PUB, "audio", "mix.wav")], check=True)
os.remove(raw)
print(f"mix.wav: {TOTAL:.2f} s; scene starts:", {k: round(v, 2) for k, v in START.items()})
