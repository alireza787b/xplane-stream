# Stream settings and app integration

[Documentation index](README.md) · [RTSP](#rtsp) · [UDP](#udp-push) · [Presets](#quality-presets) · [Custom quality](#custom-quality) · [Capture behavior](#capture-behavior)

The [command-line guide](automation.md) covers the same view and network settings for scripts.

## RTSP

For [first playback](quick-start.md#watch-on-this-computer) or the [PixEagle camera lab](https://github.com/alireza787b/PixEagle/blob/main/docs/WINDOWS_SITL_XPLANE.md), use the illustrated steps. The settings below are optional.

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

## Quality presets

| Profile | Maximum output size | Frame rate | Target video bitrate |
| --- | --- | ---: | ---: |
| Light | 1280 × 720 | 30 fps | 3 Mb/s |
| Balanced | 1920 × 1080 | 30 fps | 6 Mb/s |
| Smooth | 1920 × 1080 | 60 fps | 10 Mb/s |

Start with **Balanced**. Try **Light** if playback stutters or you want to run more feeds. Try **Smooth** for a moving outside view when your simulator and network can keep up.

## Custom quality

1. In the Streams panel, choose **Edit** on the view you want to change.
2. Click the quality setting until it says **Custom**. Four fields appear.
3. Use **Backspace** to clear the old numbers, enter your values, and select **Apply**. An active stream restarts with the new settings.

Each view saves its own Custom values. Select **Custom** again to return to them after using a built-in preset.

| Field | What it controls |
| --- | --- |
| **Max width** and **Max height** | The largest the streamed picture can be, in pixels. Enter any width up to 3840 and height up to 2160. The plugin fits the view inside that box, preserves its shape, and avoids enlarging small sources. It uses even output dimensions for H.264. |
| **FPS** | The target frames per second, from 1 to 60. Higher values make motion smoother and take more encoding work. Set it near the rate your simulator can sustain. |
| **Bitrate kb/s** | The target video bitrate, from 100 to 50,000 kilobits per second. Enter `6000` for 6 Mb/s. More bitrate can preserve cockpit text and scenery detail, especially during motion. It also uses more network capacity. |

### Example custom presets

| Preset to enter | Max width | Max height | FPS | Bitrate kb/s |
| --- | ---: | ---: | ---: | ---: |
| Sharper cockpit text | 1920 | 1080 | 30 | 8000 |
| Smoother outside view at a smaller size | 1280 | 720 | 60 | 6000 |
| A small GPS or instrument on a phone | 800 | 800 | 20 | 1500 |

Change one field at a time and check the result in your player. If the picture looks blocky, increase bitrate or reduce the size. If X-Plane slows down, reduce frame rate or output size first. If several viewers use the same stream, allow network capacity for each viewer. The plugin tries hardware encoding first and can fall back to software H.264.

## What applying settings changes

Quality, transport, and path are per view. Changing them restarts that stream. The **Network** settings apply to the shared RTSP listener. **Autostart** is off by default and can be enabled for an individual view. Preferences are stored in `Output/preferences/X-Plane Stream.cfg`.

## Capture behavior

The plugin streams individual simulator windows made available by the operating system. A docked instrument is part of the simulator view. Detach it into its own desktop window to get a separate stream. A configured display marked **No independent window** has no confirmed capture source in that setup. See [current verification status](verification-status.md) for what has been tested.
