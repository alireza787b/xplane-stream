"""Install verified sidecars into the staging tree and make a release archive."""

import argparse
from pathlib import Path
import shutil
import stat


PLATFORMS = {
    "windows_amd64.zip": "win_x64",
    "linux_amd64.tar.gz": "lin_x64",
    "darwin_amd64.tar.gz": "mac_x64",
    "darwin_arm64.tar.gz": "mac_arm64",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--platform", required=True, choices=PLATFORMS)
    parser.add_argument("--stage", type=Path, default=Path("stage"))
    parser.add_argument("--dependencies", type=Path, default=Path(".deps"))
    parser.add_argument("--output", type=Path, default=Path("dist"))
    args = parser.parse_args()
    plugin = args.stage / "X-Plane Stream"
    platform = PLATFORMS[args.platform]
    windows = platform == "win_x64"
    suffix = ".exe" if windows else ""
    binary = plugin / "bin"
    plugin_dir = "mac_x64" if platform.startswith("mac_") else platform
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
        if name != "nv-codec-headers-LICENSE" or not platform.startswith("mac_"):
            shutil.copy2(ffmpeg / name, licenses)
    for name in ("build-ffmpeg.sh", "fetch-dependencies.py"):
        shutil.copy2(Path(__file__).parent / name, ffmpeg_source)
    project = Path(__file__).resolve().parents[1]
    for name in ("LICENSE", "NOTICE", "README.md"):
        shutil.copy2(project / name, plugin)
    shutil.copytree(project / "docs", plugin / "docs", dirs_exist_ok=True)
    args.output.mkdir(parents=True, exist_ok=True)
    archive = shutil.make_archive(
        str(args.output.resolve() / f"xplane-stream-{platform}"),
        "zip" if windows else "gztar",
        root_dir=args.stage,
        base_dir=plugin.name,
    )
    print(archive)


if __name__ == "__main__":
    main()
