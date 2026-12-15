# Bike360 demo video: shots and narration

Published: https://youtu.be/47tqxiumK-0

Cut: 2:34, 1080p, built in `video/` (Remotion). Everything is in the cut: footage recorded from the live QNX 8.0 dashboard and console, your helmet photo, and your desk clip of the real sensor and buzzer (its own audio). Only the narration is left. Rules: under 3:00, public on YouTube, no copyrighted music.

## Narration

Read each line at a relaxed pace; each fits its scene with room to spare. Record in a quiet room, phone about 20 cm from your mouth. Easiest: one Voice Memo per line, named by scene (`hook.m4a`, `title.m4a` ...), or one continuous take with a 2 s pause between lines and I will split it.

| Scene | Time | Line |
|---|---|---|
| hook | 0:00 | I ride Toronto's bike share all the time, and I share the road with delivery riders all day. So I wanted to see how cheaply a bike could warn you about the car behind you. In Ontario, almost half of cyclist deaths involving a car were hit from behind. |
| title | 0:15 | This is Bike360: a rear radar for your bike, built like car safety software, on QNX. |
| build | 0:23 | The build: a distance sensor on the back of my helmet, an Arduino and a buzzer on top, and a Raspberry Pi to run QNX right on the helmet. The Pi got soaked in the Toronto rain, so today QNX runs in a VM. |
| hand clip | 0:37 | Real sensor, real buzzer. QNX makes the call. |
| radar | 0:42 | My phone shows what's behind me. Amber under three metres, red under one and a half. The alarm decision takes under a fifth of a millisecond. |
| arch | 0:55 | Here's the trick: two worlds on one system. The safety core owns the sensor and the buzzer, alone on its own CPU. Everything else, including this dashboard, is allowed to fail. |
| crash | 1:08 | So let's make it fail. Crash the dashboard: it's back in a third of a second, and the safety core never noticed. Freeze it: the supervisor kills it and starts a fresh one. |
| storm | 1:24 | Now burn every CPU with eight runaway processes. A car still passes at under a metre, and the alarm fires on time. |
| ab | 1:36 | Same storm with QNX's protections switched off: over five hundred missed deadlines, and delays of a hundred and forty milliseconds. With them on: zero. |
| trace | 1:49 | And this is a real QNX kernel trace. CPUs zero to two are flat out. CPU three runs only the safety core, which gets the processor within eleven microseconds. |
| kill | 2:02 | We even killed the safety core itself, a hundred times. It came back every time, in about fourteen milliseconds. |
| boot | 2:12 | It lives in the QNX boot image, so the alarm is armed under a second after the kernel starts. And any app can subscribe to it through slash dev slash bike360. |
| outro | 2:25 | Bike360. The alarm that keeps working when everything else fails. Open source, on GitHub. |

## Where every number comes from

- About $30 of parts: Uno, HC-SR04, buzzer, jumpers. Check against your own receipts.
- 43%, Western University study: `docs/submission/devpost.md` sources (verify the link before submitting).
- Hand clip: QNX logged those passes (closest 0.05 m) from the real board at the time of filming.
- 0.16 ms alarm decision: real Arduino through the QNX safety core, p50 158.9 µs (System tab, Dec 14).
- Back in 0.3 s, freeze replaced: the crash take's state log (`video/public/footage/crash.states.json`).
- 0.75 m mid-storm, 2.4 ms worst delay: the storm take on QNX, pass #19 and the System tab.
- 0 / 0 / 534 missed deadlines, 2.1 / 1.9 / 143 ms: `docs/results/isolation_ab_qnx.json`.
- 0.0% storm on CPU 3, 11 µs p99: the kernel trace (`web/src/trace.json`).
- 100/100, 14 ms, 24 ms: `docs/results/chaos_qnx.json`.
- Armed 0.91 s: this boot's QNX serial console.

## Rebuild

```
cd video && npm i
npx remotion studio                       # preview
npx remotion render Bike360Demo out/bike360.mp4 --props='{"scratchVoice":false,"shotHardware":"user/hardware.mp4","shotCrash":"user/crash.mp4"}'
```
