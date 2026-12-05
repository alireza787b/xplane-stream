"""Verify that the staged FFmpeg and MediaMTX can exchange H.264 over RTSP."""

import argparse
from pathlib import Path
import socket
import subprocess
import tempfile
import time


def await_server(port, server):
    deadline = time.monotonic() + 8
    while server.poll() is None and time.monotonic() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.25):
                return
        except OSError:
            time.sleep(0.1)
    raise RuntimeError("The RTSP listener did not start")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bin", type=Path)
    args = parser.parse_args()
    binaries = args.bin.resolve()
    suffix = ".exe" if (binaries / "ffmpeg.exe").is_file() else ""
    ffmpeg = str(binaries / ("ffmpeg" + suffix))
    mediamtx = str(binaries / ("mediamtx" + suffix))
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    url = f"rtsp://127.0.0.1:{port}/smoke"

    with tempfile.TemporaryDirectory() as directory:
        config = Path(directory) / "mediamtx.yml"
        config.write_text(
            f"rtspAddress: 127.0.0.1:{port}\n"
            "rtspTransports: [tcp]\nrtmp: false\nhls: false\n"
            "webrtc: false\nsrt: false\nmoq: false\npaths:\n  smoke:\n",
            encoding="utf-8",
        )
        logs = [Path(directory) / f"{name}.log" for name in ("server", "publish", "read")]
        processes = []
        with logs[0].open("wb") as server_log, logs[1].open("wb") as publish_log:
            try:
                server = subprocess.Popen([mediamtx, str(config)], stdout=server_log, stderr=subprocess.STDOUT)
                processes.append(server)
                await_server(port, server)
                publisher = subprocess.Popen([
                    ffmpeg, "-nostdin", "-v", "error", "-re", "-f", "lavfi",
                    "-i", "testsrc2=size=160x90:rate=15", "-c:v", "libx264",
                    "-preset", "ultrafast", "-tune", "zerolatency", "-g", "15",
                    "-f", "rtsp", "-rtsp_transport", "tcp", url,
                ], stdout=publish_log, stderr=subprocess.STDOUT)
                processes.append(publisher)
                deadline = time.monotonic() + 8
                while publisher.poll() is None and time.monotonic() < deadline:
                    if "is publishing to path" in logs[0].read_text(errors="replace"):
                        break
                    time.sleep(0.1)
                else:
                    raise RuntimeError("FFmpeg did not publish the H.264 stream")
                with logs[2].open("wb") as reader_log:
                    subprocess.run([
                        ffmpeg, "-nostdin", "-v", "error", "-xerror", "-rtsp_transport", "tcp",
                        "-i", url, "-map", "0:v:0", "-frames:v", "10",
                        "-f", "rawvideo", str(Path(directory) / "decoded.yuv"),
                    ], check=True, stdout=reader_log, stderr=subprocess.STDOUT, timeout=15)
                if (Path(directory) / "decoded.yuv").stat().st_size != 10 * 160 * 90 * 3 // 2:
                    raise RuntimeError("The RTSP reader did not decode all ten frames")
            except Exception:
                for log in logs:
                    if log.exists():
                        print(f"{log.stem} log\n{log.read_text(errors='replace')}")
                raise
            finally:
                for process in reversed(processes):
                    if process.poll() is None:
                        process.terminate()
                        try:
                            process.wait(timeout=3)
                        except subprocess.TimeoutExpired:
                            process.kill()
                            process.wait()
    print("Decoded ten H.264 frames over RTSP/TCP")


if __name__ == "__main__":
    main()
