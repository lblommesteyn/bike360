# Bike360 demo video script (target 2:40, hard limit under 3:00)

**Rules to respect:** public YouTube upload; under 3 minutes; shows the project running on QNX 8.0 (QEMU VM console plus the dashboard served from QNX at `:18080`); no copyrighted music (use your own voice-over, or silence plus on-screen captions); no third-party trademarks. The Pixabay clip in `demo/footage/` is covered by the Pixabay Content License, but scrub it for visible car badges or brand logos and blur or crop them if you see any.

**Before recording**
- Restart the simulator and monitor so the pass counter starts at 0.
- Phone: open `http://<qnx-host>:8080` (the QNX dashboard), tap the sound button once so audio is armed, screen brightness up.
- PC: QEMU console window visible, showing the QNX boot log.
- Desk: Arduino with HC-SR04 and buzzer wired and plugged in, sensor facing the camera side.
- Screen recorder on the phone (Control Center, Screen Recording, mic on if you want the beep captured).

| Time | Shot | On-screen caption | Voice-over |
|---|---|---|---|
| 0:00 to 0:12 | Pixabay clip: cyclist with cars approaching from behind. Slow push-in. | "43% of Ontario cyclist deaths involving a car: hit from behind." small source line: "Western University, 131 deaths 2010 to 2015" | "Most cyclists killed by drivers never see the car coming. In Ontario, almost half were hit from behind." |
| 0:12 to 0:20 | Title card on the light-blue background: Bike360 logo/name. | "Bike360. A rear alarm that can't crash. Built on QNX 8.0." | "This is Bike360: a rear radar for bikes, built like car safety software, on QNX." |
| 0:20 to 0:45 | **Live hardware.** Split screen: left, the desk camera on the Arduino and sensor; right, phone screen recording. Wave a hand slowly toward the sensor from 3 m to 0.5 m. | "Real sensor. Real buzzer. QNX decides." then "Close pass: 0.6 m" | "The sensor on the back of the bike streams distance to the safety core on QNX. As something closes in, the phone goes orange, then red, and the buzzer on the bike fires. The alarm decision is made on QNX in under a tenth of a millisecond." |
| 0:45 to 1:05 | Phone only: the 3D Radar view with a car approaching (simulator), then the Passes tab with logged passes and the Share ride report sheet. | "Every pass under 1.5 m: logged with distance, speed and a clip." | "Every close pass is logged with the minimum distance, the closing speed and a video clip. One tap shares a ride report that cites Ontario's one-metre passing law." |
| 1:05 to 1:45 | **Chaos.** Phone on the System tab. Press "Crash dashboard": the restart banner appears, then the toast "Safety core never stopped". Press "Freeze dashboard". Then "CPU storm 15 s", while you wave a hand at the sensor and the buzzer still fires. | "Crash the app." / "Freeze the app." / "Burn every CPU." / "The alarm never stops." | "Now let's break it. Crash the dashboard: it's back in a fraction of a second, and the safety core never stopped. Freeze it: the supervisor kills it. Burn every CPU with a storm: the alarm still fires on time." |
| 1:45 to 2:15 | Scroll to the "Proof from the QNX kernel" card. Zoom on the four CPU lanes; CPU 3 mostly empty with blue ticks. Then the stats rows. | "CPU 3: reserved for the safety core. 0.0% storm." / "Ready to running: 11 µs p99." | "Here's why. The safety core has CPU 3 to itself, and the dashboard runs on a fixed sporadic budget. This is a real QNX kernel trace recorded during the storm: CPUs 0 to 2 are flat out, CPU 3 only runs the safety core, which gets the CPU within 11 microseconds, 99 times out of 100." |
| (optional, 2:05) | PC terminal: `tail -f ~/qnxvm/output/qemu.out` showing lines like `[/dev/bike360] state=ALERT range_m=0.91 ...` appear as you wave at the sensor. | "Any QNX app can subscribe: /dev/bike360" | "Other apps on the bike subscribe through a QNX resource manager. Here a client wakes up on every alarm change over native message passing." |
| 2:15 to 2:30 | PC: restart the VM and show the QEMU console boot log scrolling, including "---> Bike360 safety core (boot image)"; then the phone System tab showing "Armed after boot 0.96 s". | "Alarm armed 0.96 s after the kernel starts." | "And it starts first. The safety core lives in the QNX boot image and is armed under a second after the kernel starts, before the disk or the network are even up." |
| 2:30 to 2:40 | Back to the bike/Arduino shot, buzzer beeping, then the end card. | "Bike360. Open source on GitHub." plus repo URL | "Bike360: the alarm that keeps working when everything else fails." |

**Notes**
- Keep every chaos action on screen long enough to read (about 2 s per caption).
- If the hardware is not ready, run 0:20 to 0:45 with the simulator and say so in the caption ("simulated sensor"). Don't imply hardware that isn't in the shot.
- Numbers used above, and where they come from: 0.6 m (whatever the live pass shows; edit the caption to match), alarm path p50 of 76 to 89 µs on QNX (System tab), 0.0% storm on CPU 3 and 11.2 µs p99 ready-to-running (kernel trace card), 0.96 s armed after boot (System tab).
- Export at 1080p. Title for YouTube: "Bike360: a crash-proof rear bike alarm on QNX 8.0 (QNX Global Hackathon)".
