"""Exercise the real CLI and local control transport without a simulator."""

import json
import os
from pathlib import Path
import socket
import stat
import subprocess
import sys
import tempfile
import time


def main():
    fixture, cli = sys.argv[1:]
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        prefs = root / "Output" / "preferences"
        prefs.mkdir(parents=True)
        with subprocess.Popen([fixture, str(prefs)], stdin=subprocess.PIPE) as plugin:
            try:
                exercise(root, prefs, cli, plugin)
            finally:
                plugin.stdin.write(b"\n")
                plugin.stdin.flush()
                assert plugin.wait(timeout=5) == 0
        assert not (prefs / "X-Plane Stream.endpoint").exists()


def exercise(root, prefs, cli, plugin):
    endpoint = prefs / "X-Plane Stream.endpoint"
    for _ in range(100):
        if endpoint.is_file():
            break
        assert plugin.poll() is None
        time.sleep(0.05)

    protocol, port, secret = endpoint.read_text(encoding="ascii").split()
    if os.name != "nt":
        assert stat.S_IMODE(endpoint.stat().st_mode) == 0o600

    def request(*args, expected=0):
        result = subprocess.run([sys.executable, cli, "--xplane", str(root), *args],
                                capture_output=True, text=True, timeout=5)
        assert result.returncode == expected, (result.stdout, result.stderr)
        return json.loads(result.stdout)

    def raw(line):
        with socket.create_connection(("127.0.0.1", int(port)), timeout=3) as client:
            client.sendall(line.encode("ascii"))
            with client.makefile("rb") as reply:
                try:
                    return reply.readline()
                except ConnectionResetError:
                    return b""

    status = request("status")
    assert status["network"]["port"] == 8554 and not status["ready"]
    assert not raw(f"{protocol} {'0' * 64} network port=9000\n")
    assert not raw(f"{protocol} {secret} {'x' * 1024}\n")
    assert json.loads(raw(f"{protocol} {secret} start 1 stale-view\n"))["ok"] is False
    assert request("status")["network"]["port"] == 8554
    assert request("network", "--port", "99999", expected=1)["ok"] is False
    assert request("network", "--port", "8559", "--bind", "local")["ok"]
    assert request("status")["network"]["bind"] == "127.0.0.1"
    assert request("network", "--bind", "lan")["ok"]
    assert request("status")["network"]["port"] == 8559
    assert request("start", "display-1", expected=1)["ok"] is False
    assert request("stop-all")["ok"]
    assert 'network 8559 ""' in (prefs / "X-Plane Stream.cfg").read_text(encoding="utf-8")


if __name__ == "__main__":
    main()
