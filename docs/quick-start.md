# Watch X-Plane on your computer

Use X-Plane 12.04 or newer with [VLC](https://www.videolan.org/vlc/).
[Have a link? Play it in VLC](#play-the-link-in-vlc) · [Using PixEagle? Start with its camera guide](https://github.com/alireza787b/PixEagle/blob/main/docs/WINDOWS_SITL_XPLANE.md).

## Download

Open [Releases](https://github.com/alireza787b/xplane-stream/releases). Under **Assets** in the newest release, choose the file for your computer.

| Your computer | File ending |
| --- | --- |
| Windows 64-bit | `windows-x64.zip` |
| Mac with an Apple chip | `macos-apple-silicon.tar.gz` |
| Mac with an Intel processor | `macos-intel.tar.gz` |
| Linux 64-bit with an X11 session | `linux-x64.tar.gz` |

On a Mac, **Apple menu → About This Mac** shows either **Chip** (Apple Silicon) or **Processor** (Intel). macOS requires version 13 or later. [Check current platform validation.](verification-status.md)

## Install

1. Close X-Plane.
2. Extract the package. On Windows, right-click the ZIP and choose **Extract All**. On a Mac, double-click the package.
3. Open the folder where you normally start X-Plane. Inside it, open **Resources**, then **plugins**.
4. If you see an old **X-Plane Stream** folder, move just that folder outside X-Plane as a backup.
5. Move the extracted **X-Plane Stream** folder into **plugins**. Keep the whole folder together.

<details>
<summary>Check the folder layout</summary>

```text
X-Plane 12
└── Resources
    └── plugins
        └── X-Plane Stream
            ├── bin
            └── win_x64
```

On Linux the last folder is `lin_x64`. On either Mac it is `mac_x64`.

</details>

## Watch on this computer

1. Open a flight in X-Plane. Choose **Plugins → X-Plane Stream → Open streams**.
2. Select **Network**. Cycle the setting under **Listen on** to **This computer only**. Select **Apply**.
3. Use **Balanced** for VLC or **Light** for a lower-resolution feed. On the **Simulator** row, click **Off** once to switch it on. Wait for **Streaming**.
4. Select **Link**, then **Copy** beside **This computer**. Close the panel with the red button so it stays out of the picture.

![Simulator row with arrows to Streaming, Link and the On toggle](screenshots/simulator-live.png)

<details>
<summary>Show the menu, start button and local link</summary>

![Find Open streams under Plugins](screenshots/simulator-open.png)

![Check Network, quality and the Off button](screenshots/simulator-publish.png)

![Copy the local RTSP address and close the panel](screenshots/simulator-link.png)

</details>

If you are using the ALIA lab, [return to PixEagle](https://github.com/alireza787b/PixEagle/blob/main/docs/WINDOWS_SITL_XPLANE.md#connect-pixeagle) once the stream is running.

### Play the link in VLC

1. Open VLC. On Windows or Linux choose **Media → Open Network Stream**. On a Mac choose **File → Open Network**.
2. Paste the address from **Link → This computer → Copy** and choose **Play** or **Open**.
3. Change the view in X-Plane. You should see the same change in VLC.

To stop one stream, reopen the panel and click **On** in that row. For
Remote Desktop, [keep the simulator session active](troubleshooting.md#remote-desktop-disconnected).

The first start may ask for permission. See [the Windows firewall and macOS Screen Recording steps](troubleshooting.md#first-time-permissions).

---

## Watch on your phone

<details>
<summary>Optional local network setup</summary>

1. Connect the phone to the same home or school network as the X-Plane computer.
2. On a trusted network, open **Network**, select **This computer and LAN** or the matching adapter and choose **Apply**. Anyone on that network can watch without a password. Wait for **Streaming**, then open **Link** and use the **LAN** row.
3. Open VLC on the phone and find **Open Network Stream**. Enter the full address shown in the LAN row, including `rtsp://`, the port, and the final path.
4. If the phone asks VLC for access to the local network, allow it. If the stream still cannot connect, [check the network steps](troubleshooting.md#the-phone-cannot-connect).

A phone needs the LAN address from the plugin. `127.0.0.1` points to the device where you enter it.

</details>

## Share a detached instrument

<details>
<summary>Optional second view</summary>

Click a supported instrument to open its floating panel, then use its pop-out button to move it to a separate desktop window. When that window appears in **X-Plane Stream**, enable its row and copy its own link.

![The detached GPS playing in VLC](screenshots/vlc-gps.png)

When you finish, turn the source off or select **Stop all**. Closing the Streams panel keeps active streams running.

If you want a different size, frame rate, or bitrate, see the [example custom presets](streaming.md#example-custom-presets).

</details>

<details>
<summary>For developers · Test an unreleased build</summary>

For development testing before a release is public, sign in to GitHub and open the [successful builds](https://github.com/alireza787b/xplane-stream/actions/workflows/build.yml?query=branch%3Amain+is%3Asuccess). Open the most recent run and scroll to **Artifacts**. Choose the entry matching your system. Its download contains the platform package inside an extra ZIP. Extract that ZIP first, then extract the package inside it. Automated macOS artifacts are unsigned previews.

</details>
