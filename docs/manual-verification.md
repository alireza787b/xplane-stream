# Manual verification

Run this checklist with X-Plane and VLC installed. Repeat it with the platform archive on Windows x64, Linux X11, macOS Intel, and macOS Apple Silicon.

1. Extract the archive into `Resources/plugins`. Confirm **X-Plane Stream** opens from the Plugins menu and initially shows streaming **Off**.
2. Turn streaming on with the default profile and open the copied URL in VLC on the same host. Verify that instrument and scenery motion are visible and the capture includes the intended simulator window.
3. Detach an instrument into its own desktop window and enable that row. Verify the simulator and instrument play concurrently at their own RTSP URLs.
4. Verify VLC from a second computer. Try default VLC settings and RTSP-over-TCP. Open a second VLC client while the first is playing. Switch one view to UDP and verify VLC receives MPEG-TS at its configured destination port.
5. Resize the simulator window and switch between windowed and full-screen modes where available. Check what happens when the source window is minimized and restored.
6. Exercise the hardware encoder on a supported test computer and verify software fallback on a computer without supported hardware.
7. Stop and start the stream, reload the plugin, then quit X-Plane with a stream active. Verify the capture helper, FFmpeg, and MediaMTX exit, and another process can bind the prior RTSP port.
8. Enter an invalid port or temporarily occupy the chosen valid port. Verify the plugin surfaces useful status and can recover once the port is available.
9. On macOS, start from a signed-in desktop. First deny and then grant Screen Recording permission. Check that the simulator stays open in both cases. After granting access, reopen X-Plane, enable the simulator view, and verify moving video in VLC. Repeat with a detached instrument.
10. Run the [CLI](automation.md) under the simulator account. Confirm it lists the main view and detached instrument, starts and edits the selected feed, and stops all feeds. Hover the About and footer links to verify the SDK's button cursor on current X-Plane releases.

For each run, record the simulator, OS, and VLC versions, profile, encoder, connection path, and pass or fail details.
