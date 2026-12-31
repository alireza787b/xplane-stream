# Verification status

## Local playback on Windows 11

On December 31, 2026, X-Plane 12.4.4 and v0.2.0-beta.3 streamed the parked
ALIA simulator window over local RTSP/TCP. The Light preset yielded
1280 × 692 H.264 frames. PixEagle's native Windows decoder received 180
distinct frames twice at about 30 fps. A WSL 2 browser lab also displayed
the feed in Edge. Two Remote Desktop disconnects stopped capture. Restoring
the session and restarting Simulator restored playback both times.

## Original milestone

Tested December 5, 2026 on Windows 11 with X-Plane 12.4.4, Vulkan, and an NVIDIA GeForce RTX 3080 Ti. The remote desktop session exposed one 1920 × 1080 monitor.

| Original milestone | Status |
| --- | --- |
| Discover and capture the main simulator window | Verified on Windows in windowed mode. |
| Discover and capture a detached instrument | Verified with the stock Cessna Skyhawk 530 GPS. The main view and the GPS published concurrently on port 8554 at distinct paths. |
| Play in an off-the-shelf player and a custom receiver | The Windows main view played in VLC. VLC 3.0.21 displayed the GPS on its own. FFmpeg decoded both paths independently. |
| Match several configured full-screen visuals | Pending on a session with multiple monitors. Include a monitor left of primary, vertically stacked monitors, and mixed scaling. |
| Configure independent streams | Both sources were enabled separately. The GPS changed to Custom and then to UDP while the main RTSP stream stayed live. FFmpeg decoded the GPS over MPEG-TS UDP on localhost. Clean shutdown was verified with streams off. Source loss and reopening, active-stream shutdown, LAN UDP, and port recovery still need simulator testing. |
| Control from scripts | The CLI waited for capture discovery, started both views, edited the GPS independently, and stopped them separately and together. On Windows the control listener bound to loopback and the endpoint file had a private ACL. The About and footer links showed X-Plane's hand cursor. |
| Package for Windows, Linux, and macOS | GitHub Actions builds and checks Windows x64, Linux x64, macOS Intel, and macOS Apple Silicon with synthetic H.264 RTSP and CLI tests. Live X-Plane playback on Linux and macOS and clean-install validation are pending. Native Wayland windows are currently unavailable. |
| Publish and document | Source, the beginner guide, and real playback screenshots are public under Apache-2.0. Tag builds prepare a GitHub Release draft. Stable publication and signed and notarized macOS archives are pending. |

## Windows measurements

Balanced used NVIDIA NVENC for both streams. FFmpeg reported H.264 at 30 fps for the main window (1920 × 1038) and the detached GPS (392 × 426). The GPS was kept at its native size.

| Streams | Samples | Median simulator frame time | p95 |
| --- | ---: | ---: | ---: |
| Main window | 219 | 9.188 ms | 11.938 ms |
| Main window and GPS | 218 | 10.277 ms | 13.783 ms |

Each row is one 25-second windowed sample from the X-Plane Web API. Viewer activity and foreground focus varied. A controlled streams-off baseline, dropped-frame counts, wired-LAN latency, and an hour-long soak are still needed to evaluate the performance targets. Use [the frame-time sampler](../tools/sample-frame-time.py) with a flight loaded and the local Web API available.

## NVENC output delay

On Windows 11 with an RTX 3080 Ti and bundled FFmpeg 8.1.2, a 30 fps
timestamp pattern reached a local RTSP decoder in a median 103 ms,
39 ms with `-delay 0`, then 102 ms after restoring the original options.
Each run measured 20 seconds after warmup. This excludes desktop capture
and browser rendering. Repeat on Linux and other NVIDIA GPUs. Check frame
rate, missing sequence numbers and software fallback under load.

## Windows desktop loss check

1. With X-Plane visible in an unlocked session, start a local stream. Check a camera change in a player.
2. Lock that session for at least five seconds. Check from an independent receiver that the picture stops updating. A connected Remote Desktop session can still be locked.
3. Return to the same desktop. Expect a message to restart streaming. Start **Simulator** again and verify another camera change.

The Windows helper checks whether its desktop is receiving input. It can briefly pause during a secure prompt. This check cannot detect every frozen application on an active desktop.

## Release blockers

- Test on a simulator session with two full-screen visuals as well as an instrument pop-out. Confirm the right pixels on each path, including after display changes.
- Test from a separate wired LAN receiver and exercise UDP push over the LAN, viewer reconnect, source loss, and active-stream shutdown. Collect latency and a controlled performance baseline.
- Verify clean archives on all supported desktop targets, including macOS screen recording permissions. Sign and notarize the macOS packages before publishing a stable tag.
