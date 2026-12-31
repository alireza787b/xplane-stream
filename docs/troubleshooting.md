# Troubleshooting

## The plugin does not appear in X-Plane

Open a flight before looking for **Plugins**. Check that the folder is **X-Plane 12 → Resources → plugins → X-Plane Stream** and contains **bin** and one platform folder. If you see another **X-Plane Stream** folder nested inside it, move the inner folder into **plugins**. Close and reopen X-Plane after fixing the folders.

## First-time permissions

- **Windows.** If Windows Defender Firewall asks about **MediaMTX**, allow it on your private network if you want to watch on another device. For viewing on the simulator computer, choose **Network → This computer only** in the plugin. Leave public-network access off.
- **macOS.** Open **System Settings → Privacy & Security → Screen & System Audio Recording** (or **Screen Recording** on earlier versions). Follow the prompt for X-Plane or its capture helper, then reopen X-Plane.
- **Linux.** Choose an **X11** session at sign-in. Native Wayland windows are currently unavailable. If Copy is unavailable, you can still read and type the address shown in the plugin. The clipboard action uses `xclip` or `wl-copy` where available.

## macOS capture stops when you enable a view

If the log contains `CGS_REQUIRE_INIT` or `did_initialize`, update the whole plugin folder to Beta 3 or newer so the updated capture helper is installed. Start X-Plane from a signed-in macOS desktop, load a flight, and try the main simulator view. Follow any screen recording prompt, then reopen X-Plane if macOS asks you to.

If the stream still fails, report the version from **About**, the macOS version, whether X-Plane stayed open, and the stream status. If macOS created a crash report, include the process name and the crashed thread's stack. This identifies whether the capture helper or the simulator exited.

## An instrument is missing or the picture is black

Restore any minimized source. Move the instrument into its own desktop window using X-Plane's pop-out control. Wait a moment for the list to refresh. Desktops, docked panels, and sources without a confirmed independent window do not get a separate stream.

## Remote Desktop disconnected

On Windows a locked session can still say **Connected**. Beta 3 can repeat
the last picture even when the panel says **Streaming**.

1. Return to the same Windows session. Unlock it and keep X-Plane visible.
2. Switch **Simulator** off and on. For WSL, start the Windows publisher
   before starting a relay on the same port.
3. Open the [local link](quick-start.md#watch-on-this-computer), change
   camera views and confirm the player follows before resuming tracking.

## VLC cannot play the link

Check that the row says **Streaming**, then copy the link again. If playback hangs on connect, try enabling RTSP over TCP in VLC. Keep X-Plane open. If the plugin reports that the port is in use, open **Network**, change the RTSP port to the suggested free port, and copy the updated link.

## The phone cannot connect

Try VLC on the simulator computer first. Then confirm that the phone is on the same network, the plugin is listening on **This computer and LAN** or the matching adapter, and you copied the **LAN** address. Guest Wi-Fi often isolates devices. On a managed school network, ask whoever manages the network if one device can reach the other.

## Get help

Open **About** in the Streams panel to find the version and build code. Include them with your operating system, view type, and the steps that reproduce the problem. A screenshot of the plugin status can help. Remove any private paths or addresses you do not want to share before posting logs. [Open an issue](https://github.com/alireza787b/xplane-stream/issues/new/choose).
