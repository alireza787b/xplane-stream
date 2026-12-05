# Command-line control

[Documentation index](README.md) · [Start X-Plane](#start-x-plane) · [Control streams](#control-streams) · [Agent workflow](#agent-workflow) · [Developer integration](#developer-integration)

Use the bundled `tools/xplane-stream.py` from the computer that runs X-Plane. It needs Python 3.8 or newer and uses the running plugin's settings and source discovery. Install the plugin as shown in the [quick start](quick-start.md), then open a terminal in the installed **X-Plane Stream** folder. Use `python3` on macOS and Linux or `py -3` on Windows. The examples below use `python3`.

## Start X-Plane

Launch X-Plane in the desktop session where you want to capture video. From its installation folder, use the command for your operating system.

| Operating system | Launch command |
| --- | --- |
| Windows PowerShell | `Start-Process ".\X-Plane.exe"` |
| Linux | `./X-Plane-x86_64 &` |
| macOS | `open "X-Plane.app"` |

Load a flight. If a script also needs to set the aircraft and airport, X-Plane 12.4.0 and later can start a flight through Laminar's [local Web API v3](https://developer.x-plane.com/article/x-plane-web-api/#start-a-flight-v3). Allow the simulator's normal startup and OS screen-capture prompts to finish.

Back in the plugin folder, wait for a capturable main view. If the script is running a copy of the CLI from another folder, put `--xplane "/path/to/X-Plane 12"` before the command.

```sh
python3 tools/xplane-stream.py --timeout 120 wait-ready
```

## Control streams

Run `status` first and use a live listing's `path` field as the view name. The main view typically starts at `display-1`. A separately capturable GPS has its own entry.

```sh
python3 tools/xplane-stream.py status
python3 tools/xplane-stream.py start display-1
python3 tools/xplane-stream.py set display-1 --profile light
python3 tools/xplane-stream.py stop display-1
python3 tools/xplane-stream.py stop-all
```

Change only the fields you need. Dimensions, fps, and kb/s select Custom automatically. Each view retains its Custom values when switching to a built-in preset. Applying settings such as a new profile, path, or transport to a running view restarts that stream. Repeat `status` after renaming a path to get its new address.

```sh
python3 tools/xplane-stream.py set display-1 --width 1280 --height 720 --fps 30 --kbps 3500
python3 tools/xplane-stream.py set display-1 --path cockpit --autostart off
python3 tools/xplane-stream.py network --port 8554 --bind local
```

For RTSP, `--bind local` limits playback to this computer, `--bind lan` listens on all interfaces, and an IPv4 address selects one interface. This changes playback reachability. Stream controls remain local. To deliver UDP instead, set the view's transport and provide the receiver's address and port.

```sh
python3 tools/xplane-stream.py set cockpit --transport udp --udp-host 127.0.0.1 --udp-port 5000
```

Use `set --help` or `network --help` for all options. See [stream settings](streaming.md) for quality limits, presets, and UDP receiver details.

## Agent workflow

1. Launch X-Plane in the desktop session and load the requested flight. Run `wait-ready` with a startup timeout.
2. Read `status` and match the requested view by name and path. If nothing matches, report the available views. Ask the pilot which one to use if several match.
3. If the task calls for local playback only, use `network --bind local` before enabling a stream. Apply the requested settings with `set`, then use `start` and give the caller the returned playback address.
4. Stop the streams the task started when it is done. Leave `--autostart` off unless the pilot requests it.

## Developer integration

- Successful commands exit with code 0 and print JSON to standard output. Failed commands exit nonzero. Plugin and connection errors include an `error` field.
- `wait-ready` waits for source discovery and a capturable main view. `start` normally waits until the encoder reports live video and returns the view and its playback URL. Pass `--no-wait` when you only need confirmation that the enable request was accepted.
- `status` reports `available`, `enabled`, `live`, and the playback URL per source. After editing a live stream, check status again before using the address. If a view closes during a command, refresh the list and choose a current source.
- The CLI uses the simulator's OS account and a private, per-session control endpoint on loopback. Keep the endpoint file private. The RTSP port is for viewers. It accepts no plugin control commands.

Call the CLI with an argument list. Pin the plugin release for repeatable deployments, and use the bundled CLI from that release. A timeout can occur after a command was accepted. Read `status` before deciding whether to retry a change.

```python
import json
import subprocess
import sys

def stream_command(cli, *args):
    result = subprocess.run(
        [sys.executable, str(cli), "--timeout", "20", *args],
        capture_output=True, text=True, timeout=25,
    )
    if result.returncode:
        raise RuntimeError(result.stdout.strip() or result.stderr.strip())
    return json.loads(result.stdout)

# cli is the path to the installed tools/xplane-stream.py.
# Choose a current view path from stream_command(cli, "status")["views"].
playback_url = stream_command(cli, "start", "display-1")["view"]["url"]
```

See the [build guide](build.md) for running the control test without a simulator.
