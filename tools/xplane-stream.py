#!/usr/bin/env python3
"""Control X-Plane Stream from a script on the simulator computer."""

import argparse
import json
import math
from pathlib import Path
import re
import socket
import sys
import time


PROTOCOL = "XPSTREAM/1"
MAX_REPLY = 1024 * 1024


class ControlError(Exception):
    pass


def installed_root():
    plugin = Path(__file__).resolve().parents[1]
    resources = plugin.parent.parent
    if resources.name.lower() == "resources" and plugin.parent.name.lower() == "plugins":
        return resources.parent


class Client:
    def __init__(self, root, deadline):
        self.endpoint = root / "Output" / "preferences" / "X-Plane Stream.endpoint"
        self.deadline = deadline
        self.address = None

    def request(self, *arguments):
        if self.address is None:
            parts = self.endpoint.read_text(encoding="ascii").split()
            if (len(parts) != 3 or parts[0] != PROTOCOL or not parts[1].isdigit()
                    or not 1 <= int(parts[1]) <= 65535 or not re.fullmatch(r"[a-f0-9]{64}", parts[2])):
                raise ControlError("Invalid local control endpoint. Restart X-Plane with the current plugin.")
            self.address = (int(parts[1]), parts[2])
        port, token = self.address
        remaining = self.deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("Timed out waiting for X-Plane Stream.")
        command = " ".join((PROTOCOL, token, *arguments)) + "\n"
        if not command.isascii() or len(command) > 1024:
            raise ControlError("Invalid command length or characters.")
        with socket.create_connection(("127.0.0.1", port), timeout=remaining) as connection:
            connection.sendall(command.encode("ascii"))
            with connection.makefile("rb") as response:
                body = response.readline(MAX_REPLY + 1)
        if not body.endswith(b"\n") or len(body) > MAX_REPLY:
            raise ControlError("No complete reply. Restart X-Plane if the plugin was reloaded.")
        try:
            reply = json.loads(body.decode("utf-8", errors="replace"))
        except ValueError as error:
            raise ControlError("Invalid reply from X-Plane Stream.") from error
        if not reply["ok"]:
            raise ControlError(reply["error"])
        return reply


def timeout_arg(value):
    seconds = float(value)
    if not math.isfinite(seconds) or seconds <= 0:
        raise argparse.ArgumentTypeError("Enter a positive timeout in seconds.")
    return seconds


def path_arg(value):
    if not re.fullmatch(r"[a-zA-Z0-9_-]{1,64}", value):
        raise argparse.ArgumentTypeError("Use 1–64 letters, digits, hyphens, or underscores.")
    return value


def address_arg(value):
    if not re.fullmatch(r"[0-9.]{7,15}", value):
        raise argparse.ArgumentTypeError("Enter an IPv4 address.")
    return value


def parser():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--xplane", type=Path, default=installed_root(), help="X-Plane installation folder")
    cli.add_argument("--timeout", type=timeout_arg, default=20, help="Seconds to wait (default 20)")
    commands = cli.add_subparsers(dest="command", required=True)
    commands.add_parser("status", help="List detected views and current settings")
    commands.add_parser("wait-ready", help="Wait for a capturable simulator view")
    commands.add_parser("stop-all", help="Stop all active streams")
    start = commands.add_parser("start", help="Enable a view and wait until it is streaming")
    start.add_argument("view", type=path_arg, help="Current stream path, such as display-1")
    start.add_argument("--no-wait", action="store_true", help="Return when the enable request is accepted")
    stop = commands.add_parser("stop", help="Disable one view")
    stop.add_argument("view", type=path_arg)
    edit = commands.add_parser("set", help="Change settings for one view")
    edit.add_argument("view", type=path_arg)
    edit.add_argument("--path", type=path_arg, help="New stream path")
    edit.add_argument("--profile", choices=["light", "balanced", "smooth", "custom"])
    edit.add_argument("--width", type=int, help="Custom maximum width")
    edit.add_argument("--height", type=int, help="Custom maximum height")
    edit.add_argument("--fps", type=int, help="Custom frame rate")
    edit.add_argument("--kbps", type=int, help="Custom video bitrate in kb/s")
    edit.add_argument("--transport", choices=["rtsp", "udp"])
    edit.add_argument("--udp-host", type=address_arg, help="Receiver IPv4 address")
    edit.add_argument("--udp-port", type=int)
    edit.add_argument("--autostart", choices=["on", "off"])
    network = commands.add_parser("network", help="Change the shared RTSP listener")
    network.add_argument("--port", type=int)
    network.add_argument("--bind", type=lambda value: value if value in ("local", "lan") else address_arg(value),
                         help="local, lan, or a specific IPv4 address")
    return cli


def pause(deadline):
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        raise TimeoutError("Timed out waiting for X-Plane Stream.")
    time.sleep(min(remaining, 0.2))


def run(args, client):
    cmd = args.command
    if cmd == "wait-ready":
        while True:
            try:
                status = client.request("status")
                if status["ready"]:
                    return status
            except (FileNotFoundError, ConnectionRefusedError):
                client.address = None
            pause(client.deadline)
    if cmd in ("status", "stop-all"):
        return client.request(cmd)
    options = [
        key.replace("_", "-") + "=" + str(value)
        for key, value in vars(args).items()
        if key not in ("xplane", "timeout", "command", "view", "no_wait") and value is not None
    ]
    if cmd in ("set", "network") and not options:
        raise ControlError("Specify at least one setting. See the command's --help.")
    if cmd == "network":
        return client.request(cmd, *options)
    status = client.request("status")
    matches = [view for view in status["views"] if view["available"] and view["path"] == args.view]
    if len(matches) != 1:
        raise ControlError(f"No unique available view at '{args.view}'. Run status for current paths.")
    source = matches[0]["id"]
    result = client.request(cmd, str(source), args.view, *options)
    if cmd != "start" or args.no_wait:
        return result
    while True:
        status = client.request("status")
        for view in status["views"]:
            if view["available"] and view["id"] == source and view["path"] == args.view:
                if view["live"]:
                    return {"ok": True, "view": view}
                if not view["enabled"]:
                    raise ControlError(status["message"] or view["status"])
                break
        else:
            raise ControlError("View changed or closed while starting.")
        pause(client.deadline)


def main():
    cli = parser()
    args = cli.parse_args()
    if args.xplane is None:
        cli.error("specify --xplane with the X-Plane installation folder")
    client = Client(args.xplane, time.monotonic() + args.timeout)
    try:
        result = run(args, client)
    except (FileNotFoundError, ConnectionRefusedError):
        print(json.dumps({"ok": False, "error": "Start X-Plane and enable X-Plane Stream first."}))
        return 1
    except (ControlError, OSError, UnicodeError) as error:
        print(json.dumps({"ok": False, "error": str(error)}))
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
