# Local video alignment

Open **Video reference** and select a browser-supported local video. The file is opened through a browser object URL. Video bytes are not sent to the Python server or included in exports. Recording metadata retains the reference filename, manual offset and clock-rate factor only; reload/reopen requires selecting the video again.

Mapping is `video_seconds = replay_elapsed_seconds * rate + offset_seconds`, where replay elapsed starts at the first receipt timestamp. Set timing fields and click **Apply timing**. To establish a manual sync point, disable **Follow replay**, select matching moments in the replay and video, then click **Align current frames**. Enable following again to synchronize playback and seeking. The clock-rate factor can accommodate manually estimated drift; no drift is estimated automatically.

Outside video coverage is shown explicitly. The tool does not clamp missing video to a stale frame and present that as current evidence. Media decoder/browser timing and the manually chosen point limit accuracy. Browser codec support and autoplay policies apply; selected videos start muted, with normal controls available.

Backend tests validate affine mapping, bounds, metadata roundtrip and rejection of malformed alignment. Browser verification uses MDN's public CC0 flower clip as a playback fixture, not footage of an actual pass: https://interactive-examples.mdn.mozilla.net/media/cc0-videos/flower.mp4
