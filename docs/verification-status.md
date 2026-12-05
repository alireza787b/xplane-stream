# Verification status

Tested December 5, 2026 on Windows 11 with X-Plane 12.4.4, Vulkan, and an NVIDIA GeForce RTX 3080 Ti. The remote desktop session exposed one 1920 × 1080 monitor.

| Original milestone | Status |
| --- | --- |
| Discover and capture the main simulator window | Verified on Windows in windowed mode. |
| Discover and capture a detached instrument | Verified with the stock Cessna Skyhawk 530 GPS. The main view and the GPS published concurrently on port 8554 at distinct paths. |
| Play in an off-the-shelf player and a custom receiver | The Windows main view played in VLC. VLC 3.0.21 displayed the GPS on its own. FFmpeg decoded both paths independently. |
| Match several configured full-screen visuals | Pending on a session with multiple monitors. Include a monitor left of primary, vertically stacked monitors, and mixed scaling. |
| Configure independent streams | The simulator panel enabled both sources separately. A Windows shutdown hang in source discovery was fixed and clean shutdown was verified with the streams off. UDP push, switching a live profile, source loss and reopening, active-stream shutdown, and port recovery still need simulator testing. |
| Package for Windows, Linux, and macOS | GitHub Actions built and packaged Windows x64, Linux x64, macOS Intel, and macOS Apple Silicon and passed synthetic H.264 RTSP tests. Live X-Plane playback on Linux and macOS and clean-install validation are pending. Native Wayland windows are currently unavailable. |
| Publish and document | Source, the beginner guide, and real playback screenshots are public under Apache-2.0. Tag builds prepare a GitHub Release draft. Stable publication and signed and notarized macOS archives are pending. |

## Windows measurements

Balanced used NVIDIA NVENC for both streams. FFmpeg reported H.264 at 30 fps for the main window (1920 × 1038) and the detached GPS (392 × 426). The GPS was kept at its native size.

| Streams | Samples | Median simulator frame time | p95 |
| --- | ---: | ---: | ---: |
| Main window | 219 | 9.188 ms | 11.938 ms |
| Main window and GPS | 218 | 10.277 ms | 13.783 ms |

Each row is one 25-second windowed sample from the X-Plane Web API. Viewer activity and foreground focus varied. A controlled streams-off baseline, dropped-frame counts, wired-LAN latency, and an hour-long soak are still needed to evaluate the performance targets. Use [the frame-time sampler](../tools/sample-frame-time.py) with a flight loaded and the local Web API available.

## Release blockers

- Test on a simulator session with two full-screen visuals as well as an instrument pop-out. Confirm the right pixels on each path, including after display changes.
- Test from a separate wired LAN receiver and exercise UDP push, viewer reconnect, source loss, and plugin shutdown. Collect latency and a controlled performance baseline.
- Verify clean archives on all supported desktop targets, including macOS screen recording permissions. Sign and notarize the macOS packages before publishing a stable tag.
