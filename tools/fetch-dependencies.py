"""Fetch and verify the third-party archives used in a staged release."""

import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import urllib.request
import zipfile


SDK = (
    "https://developer.x-plane.com/wp-content/plugins/code-sample-generation/sdk_zip_files/XPSDK430.zip",
    "b9875ab27b593927b4f9b3e0ddfffe7401ee5dce6d86b50aea0da65f70ff7816",
)
FFMPEG_SOURCES = {
    "ffmpeg-8.1.2.tar.xz": (
        "https://ffmpeg.org/releases/ffmpeg-8.1.2.tar.xz",
        "464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c",
    ),
    "x264-c24e06c.tar.gz": (
        "https://codeload.github.com/mirror/x264/tar.gz/c24e06c2e184345ceb33eb20a15d1024d9fd3497",
        "090d730e867fc63631782a1287974635d1237d0fa7c6fd1d09fd543620a56689",
    ),
    "nv-codec-headers-n13.0.19.0.tar.gz": (
        "https://codeload.github.com/FFmpeg/nv-codec-headers/tar.gz/57f8cc0bb68e5f16f3787ea92cea59000f7bf97f",
        "bafc79a8183093dfcf7bf2ce316ef9eeb9f460199ebffdf4201ec249db87e6ab",
    ),
}
MEDIAMTX = {
    "windows_amd64.zip": "6e089bab90e6bc95ac1493665935c27c6f0c317df085785f14ed704c366b80a2",
    "linux_amd64.tar.gz": "654fefeaefacec7af6b439ab918cddef24189111a50a6df23ee29aa0c0c31d13",
    "darwin_amd64.tar.gz": "f6b1df4e97b18c1e0ca1a76e4f687c2afcb78b4c49521680565b28262204ad51",
    "darwin_arm64.tar.gz": "eb73011e3fc8ad2e709bf962e7101417cfcf700d465125d55686bbe6a50e85ce",
}


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def fetch(directory, name, url, expected):
    target = directory / name
    if target.exists() and sha256(target) == expected:
        return target
    temporary = directory / (name + ".partial")
    try:
        with urllib.request.urlopen(url, timeout=60) as response, temporary.open("wb") as stream:
            shutil.copyfileobj(response, stream)
        actual = sha256(temporary)
        if actual != expected:
            raise ValueError(f"{name} SHA-256 mismatch: expected {expected}, got {actual}")
        temporary.replace(target)
    finally:
        temporary.unlink(missing_ok=True)
    return target


def unpack(archive, directory, windows_zip=False):
    directory.mkdir(parents=True, exist_ok=True)
    if windows_zip:
        # Windows needs the headers/import libraries. The macOS framework links
        # are extracted with bsdtar on macOS and with unzip on Linux.
        with zipfile.ZipFile(archive) as source:
            source.extractall(directory)
    elif archive.suffix == ".zip":
        subprocess.run(["unzip", "-oq", str(archive), "-d", str(directory)], check=True)
    else:
        subprocess.run(["tar", "-xf", str(archive), "-C", str(directory)], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--platform", required=True, choices=MEDIAMTX)
    parser.add_argument("--output", type=Path, default=Path(".deps"))
    parser.add_argument("--sdk-only", action="store_true")
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    windows = args.platform.startswith("windows")
    if args.sdk_only:
        sdk = fetch(output, "XPSDK430.zip", *SDK)
        unpack(sdk, output, windows_zip=windows)
        return
    version = "v1.22.1"
    name = f"mediamtx_{version}_{args.platform}"
    url = f"https://github.com/bluenviron/mediamtx/releases/download/{version}/{name}"
    server = fetch(output, name, url, MEDIAMTX[args.platform])
    unpack(server, output / "mediamtx", windows_zip=windows)
    for name, (url, digest) in FFMPEG_SOURCES.items():
        fetch(output, name, url, digest)


if __name__ == "__main__":
    main()
