# Stream settings and app integration

## RTSP

RTSP is the default. Start one or more views in X-Plane, then open a view's address in a player or receiver. Each enabled view has its own path on the shared TCP port, initially `8554`. Two viewers can use the same address at the same time.

- **Network → This computer and LAN** accepts viewers that can reach the listener. Use **This computer only** for host-only viewing, or choose a specific network interface.
- **Edit → Stream path** changes a view's address. Use a unique name of up to 64 characters. Letters, digits, hyphens, and underscores are accepted.
- **Link** shows the actual address. Copy it again after changing the path, port, or interface.

RTSP playback on this listener uses neither encryption nor viewer passwords. Use a trusted network and stop streams when finished.

To check the first view from a script with FFmpeg on the receiving computer, replace the example address with the one from the plugin. This command decodes 120 frames and exits.

```sh
ffmpeg -v error -xerror -rtsp_transport tcp -i rtsp://127.0.0.1:8554/display-1 -map 0:v:0 -frames:v 120 -f null -
```

An RTSP client should request TCP transport. The content is H.264 video.

## UDP push

Use **Edit → UDP push** when the receiver controls the UDP port. Enter the receiver's IPv4 address and port, then select **Apply**. For a local test use receiver `127.0.0.1` and port `5000`. Open `udp://@:5000` in the receiver. The stream is H.264 in MPEG-TS, sent to one destination. Set up a listener before enabling the view and permit inbound UDP where needed.

## Quality and startup

| Profile | Maximum output size | Frame rate | Target video bitrate |
| --- | --- | ---: | ---: |
| Light | 1280 × 720 | 30 fps | 3 Mb/s |
| Balanced | 1920 × 1080 | 30 fps | 6 Mb/s |
| Smooth | 1920 × 1080 | 60 fps | 10 Mb/s |
| Custom | Up to 3840 × 2160 | 1–60 fps | 100–50,000 kb/s |

The image keeps its aspect ratio, and a small source stays at its native size or is rounded down to even dimensions. Hardware encoding is tried first, with software H.264 as a fallback. If simulation slows down, try Light or enable fewer sources.

Change quality, transport, or path with **Edit**. Changes restart the affected stream. Network settings apply to the shared RTSP listener. **Autostart** is off by default and can be enabled for an individual source. Settings live in `Output/preferences/X-Plane Stream.cfg`.

## Capture behavior

The plugin streams individual simulator windows made available by the operating system. A docked instrument is part of the simulator view. Detach it into its own desktop window to get a separate stream. A configured display marked **No independent window** has no confirmed capture source in that setup. See [current verification status](verification-status.md) for what has been tested.
