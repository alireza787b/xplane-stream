# X-Plane Stream

Stream the X-Plane 12 simulator window and detached instrument windows as H.264. Open the streams in VLC over RTSP, or send MPEG-TS over UDP to a configured receiver. Each stream is video only.

> **Development preview.** The windowed simulator and a detached GPS played on Windows. The cross-platform build packages and [verification status](docs/verification-status.md) are available. Native Wayland windows are currently unavailable.

![The Streams panel with the simulator and detached GPS live](docs/screenshots/stream-panel.png)

## Install

1. Close X-Plane and choose the archive for your operating system and CPU. macOS has separate Intel and Apple Silicon archives.
2. Extract the archive and move its **X-Plane Stream** folder to **X-Plane 12/Resources/plugins**. Keep the platform folder and `bin` together. The archive includes the capture helper, FFmpeg, and MediaMTX.
3. Start X-Plane and open **Plugins → X-Plane Stream → Open streams**.

Windows uses Windows Graphics Capture. macOS requires version 13 or later and Screen Recording permission for X-Plane or its capture helper. You can change that permission under **System Settings → Privacy & Security → Screen Recording** or **Screen & System Audio Recording**, then reopen X-Plane. Linux requires an X11 session with the X Composite and XRes extensions and `libxcb`, `libxcb-composite`, and `libxcb-res` installed.

## Watch in VLC

1. If you want to stream an instrument separately, pop it out into a detached desktop window inside X-Plane.
2. Choose a profile for the desired view and turn streaming **On**.
3. Select **Link** beside the view, then **Copy** on the address you need. In VLC, choose **Open Network Stream**, paste the URL, and play.
4. Turn the view **Off** in X-Plane when you are done.

RTSP listens on TCP port **8554** by default. From another device, use the simulator computer's LAN address in the URL and permit inbound access to the configured port on the simulator computer. Any viewer that can reach the RTSP listener can play the streams. In **Network**, select **This computer only** for local playback or choose an interface.

For UDP, set the view's destination to the receiver's IPv4 address and UDP port. On that receiver, open `udp://@:5000` in VLC, substituting your configured port. Permit inbound UDP on that port on the receiver.

Use the view settings to adjust quality, path, transport, or autostart. Reduce resolution or frame rate if simulation or playback performance suffers. The encoder uses hardware when supported and falls back to software H.264 when needed.

If VLC connects but playback stalls, set it to use RTSP over TCP. If X-Plane cannot start streaming, check the plugin status and X-Plane's **Log.txt**. Keep the simulator window open so the capture helper can see it. Plugin preferences are stored in **Output/preferences/X-Plane Stream.cfg**.

![The detached GPS playing in VLC](docs/screenshots/vlc-gps.png)

## Build and package

See [build and packaging instructions](docs/build.md) and [manual verification](docs/manual-verification.md). The plugin is licensed under [Apache 2.0](LICENSE). See [NOTICE](NOTICE) for bundled components.
