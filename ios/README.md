# Bike360 for iPhone

A native SwiftUI companion that connects to the dashboard's live stream on QNX (`/events`, server-sent events at 10 Hz).

- **Radar:** the alarm state, distance and closing speed, and a top-down radar drawn from the live range; a haptic on every close pass.
- **Passes:** the close passes the QNX safety core logged.
- **QNX:** what the kernel is doing underneath: safety core on its own CPU at SCHED_FIFO 40 with a timer-pulse tick and locked abilities, the dashboard sandbox (uid 1000, 6 of 6 attacks refused), `/dev/bike360` push latency, and buttons to crash the dashboard or start a CPU storm. When the dashboard process is crashed, the app shows the stream dropping and checks that the safety core's pid never changed.

Demo (live data from QNX 8.0; taps scripted with `-demo`): [`docs/media/ios-app-demo.mp4`](../docs/media/ios-app-demo.mp4)

```sh
brew install xcodegen
cd ios && xcodegen generate && open Bike360.xcodeproj
```

The server defaults to `http://localhost:18080`; set the `server` user default to point it at your QNX host.
