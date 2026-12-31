# X-Plane Stream

<img src="docs/assets/xplane-stream-mark.png" width="104" height="104" align="right" alt="X-Plane Stream mark">

Watch an X-Plane 12 view or a detached instrument in VLC on the same computer or on another device on your network. Choose what to share directly from X-Plane.

**[Download the current beta](https://github.com/alireza787b/xplane-stream/releases)** · [Quick start](docs/quick-start.md) · [Documentation](docs/README.md) · [Tested platforms](docs/verification-status.md)

![X-Plane Stream with the main simulator window and GPS streaming](docs/screenshots/stream-panel.png)

## Quick start

1. Close X-Plane. [Download the package](docs/quick-start.md#download) for your computer and extract it.
2. Move the entire **X-Plane Stream** folder into **X-Plane 12 → Resources → plugins**.
3. Start a flight. Open **Plugins → X-Plane Stream → Open streams**. Choose **Network → This computer only → Apply**, then turn **Simulator** on. [Show the buttons](docs/quick-start.md#watch-on-this-computer).
4. Select **Link → Copy** on the **This computer** row. In VLC, open **Network Stream**, paste the address, and select **Play**.

[See the full walkthrough, including VLC on a phone.](docs/quick-start.md)

## More ways to use it

- [Settings and app integration](docs/streaming.md) covers quality profiles, multiple views, ports, UDP, and a receiver example.
- [Command-line control](docs/automation.md) shows how scripts can start, stop, and configure streams.
- [Troubleshooting](docs/troubleshooting.md) covers missing views, permissions, and playback.
- [Build from source](docs/build.md) and [contribute](CONTRIBUTING.md) to the plugin.

Maintained by [Alireza Ghaderi](https://www.linkedin.com/in/alireza787b/). The plugin is licensed under [Apache-2.0](LICENSE). See [NOTICE](NOTICE) for bundled components.
