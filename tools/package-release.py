"""Install verified sidecars into the staging tree and make a release archive."""

import argparse
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile


PLATFORMS = {
    "windows_amd64.zip": ("windows-x64", "win_x64"),
    "linux_amd64.tar.gz": ("linux-x64", "lin_x64"),
    "darwin_amd64.tar.gz": ("macos-intel", "mac_x64"),
    "darwin_arm64.tar.gz": ("macos-apple-silicon", "mac_x64"),
}


def smoke_test(archive, platform_dir, suffix, version):
    with tempfile.TemporaryDirectory(prefix="xplane-stream-") as directory:
        shutil.unpack_archive(archive, directory)
        plugin = Path(directory) / "X-Plane Stream"
        required = (
            plugin / platform_dir / "X-Plane Stream.xpl",
            plugin / "bin" / f"xplane-stream-capture{suffix}",
            plugin / "bin" / f"ffmpeg{suffix}",
            plugin / "bin" / f"mediamtx{suffix}",
            plugin / "tools" / "xplane-stream.py",
            plugin / "LICENSE",
            plugin / "NOTICE",
            plugin / "third-party" / "MediaMTX-LICENSE",
            plugin / "third-party" / "MediaMTX-NOTICES.txt",
            plugin / "third-party" / "ffmpeg-source" / "ffmpeg-8.1.2.tar.xz",
        )
        for path in required:
            if not path.is_file() or path.stat().st_size == 0:
                raise SystemExit(f"Archive is missing {path.relative_to(plugin)}")
        if (plugin / "VERSION").read_text(encoding="utf-8").strip() != version:
            raise SystemExit("Archive VERSION does not match its filename")
        subprocess.run([sys.executable, str(plugin / "tools" / "xplane-stream.py"), "--help"],
                       check=True, stdout=subprocess.DEVNULL)
        if platform_dir == "mac_x64":
            helper = plugin / "bin" / "xplane-stream-capture"
            probe = subprocess.run([str(helper), "--check-window-server"], timeout=15)
            if probe.returncode == 77:
                print("WindowServer smoke test skipped because the runner has no desktop session.")
            else:
                probe.check_returncode()
            libraries = subprocess.check_output(
                ["otool", "-L", str(plugin / platform_dir / "X-Plane Stream.xpl")], text=True,
            )
            if "ScreenCaptureKit.framework" in libraries:
                raise SystemExit("ScreenCaptureKit must be linked only into the capture helper")
        subprocess.run(
            [sys.executable, str(Path(__file__).with_name("check-media.py")), str(plugin / "bin")],
            check=True,
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--platform", required=True, choices=PLATFORMS)
    parser.add_argument("--stage", type=Path, default=Path("stage"))
    parser.add_argument("--dependencies", type=Path, default=Path(".deps"))
    parser.add_argument("--output", type=Path, default=Path("dist"))
    parser.add_argument("--check", action="store_true", help="Smoke-test the finished archive after extraction")
    args = parser.parse_args()
    plugin = args.stage / "X-Plane Stream"
    platform, plugin_dir = PLATFORMS[args.platform]
    windows = plugin_dir == "win_x64"
    suffix = ".exe" if windows else ""
    binary = plugin / "bin"
    version = (plugin / "VERSION").read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z]+(?:[.-][0-9A-Za-z]+)*)?", version):
        raise SystemExit(f"Invalid staged version: {version!r}")
    for required in (plugin / plugin_dir / "X-Plane Stream.xpl", binary / f"xplane-stream-capture{suffix}"):
        if not required.is_file():
            raise SystemExit(f"Missing staged CMake target: {required}")

    licenses = plugin / "third-party"
    ffmpeg_source = licenses / "ffmpeg-source"
    ffmpeg_source.mkdir(parents=True, exist_ok=True)
    ffmpeg = args.dependencies / "ffmpeg"
    mediamtx = args.dependencies / "mediamtx"
    for source in (ffmpeg / f"ffmpeg{suffix}", mediamtx / f"mediamtx{suffix}"):
        target = binary / source.name
        shutil.copy2(source, target)
        if not windows:
            target.chmod(target.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    shutil.copy2(mediamtx / "LICENSE", licenses / "MediaMTX-LICENSE")
    shutil.copy2(args.dependencies / "SDK" / "license.txt", licenses / "X-Plane-SDK-LICENSE")
    for name in (
        "ffmpeg-8.1.2.tar.xz",
        "x264-c24e06c.tar.gz",
        "nv-codec-headers-n13.0.19.0.tar.gz",
    ):
        shutil.copy2(args.dependencies / name, ffmpeg_source)
    for name in ("FFmpeg-COPYING.GPLv2", "x264-COPYING", "nv-codec-headers-LICENSE"):
        if name != "nv-codec-headers-LICENSE" or plugin_dir != "mac_x64":
            shutil.copy2(ffmpeg / name, licenses)
    for name in ("build-ffmpeg.sh", "fetch-dependencies.py"):
        shutil.copy2(Path(__file__).parent / name, ffmpeg_source)
    project = Path(__file__).resolve().parents[1]
    shutil.copy2(project / "third-party" / "mediamtx-v1.22.1-NOTICES.txt",
                 licenses / "MediaMTX-NOTICES.txt")
    for name in ("LICENSE", "NOTICE", "README.md", "CONTRIBUTING.md", "SECURITY.md"):
        shutil.copy2(project / name, plugin)
    shutil.copytree(project / "docs", plugin / "docs", dirs_exist_ok=True)
    (plugin / "tools").mkdir(exist_ok=True)
    shutil.copy2(project / "tools" / "sample-frame-time.py", plugin / "tools")
    args.output.mkdir(parents=True, exist_ok=True)
    archive = shutil.make_archive(
        str(args.output.resolve() / f"xplane-stream-v{version}-{platform}"),
        "zip" if windows else "gztar",
        root_dir=args.stage,
        base_dir=plugin.name,
    )
    print(archive)
    if args.check:
        smoke_test(archive, plugin_dir, suffix, version)


if __name__ == "__main__":
    main()
