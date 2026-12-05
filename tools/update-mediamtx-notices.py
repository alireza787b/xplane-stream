"""Rebuild the combined notices for the four MediaMTX release binaries (Python 3.10+)."""

import argparse
import base64
from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import re
import runpy
import tarfile
import tempfile
import urllib.request
import zipfile


ROOT = Path(__file__).resolve().parents[1]
PLATFORMS = runpy.run_path(str(ROOT / "tools/fetch-dependencies.py"))["MEDIAMTX"]
VERSION = "v1.22.1"
GO = "go1.27.4"
HLS = "v1.7.4"
GO_SOURCE_HASH = "73cfb8571aec0c01177687db87163d46aa20e9779672772891aa17654d9a6099"
HLS_RELEASE_HASH = "933978ce8ec55b80216c2447b22d5c22c388a086612b88ee8382b3f70bd80165"
HLS_LICENSE_HASH = "ca8773cf798c7ed997d4dd7c8e23c348699f8d5b7462636694cc14de6cda12db"
HLS_LOCK_HASH = "c49bffb4dae80a043e6c511728f17da82c28fb29b053bd060c64adc86219ffb3"
LICENSE_NAME = re.compile(
    r"(?:(?:third[._ -]party|3rd[._ -]?party)[._ -])?"
    r"(?:licen[cs]es?|copying|copyright|notices?|patents|authors)(?:[._ -].*)?$", re.I
)


def fetch(url, cache):
    key = hashlib.sha256(url.encode()).hexdigest()
    path = cache / key
    if not path.is_file():
        with urllib.request.urlopen(url, timeout=90) as response:
            data = response.read()
        with tempfile.NamedTemporaryFile(dir=cache, delete=False) as temporary:
            temporary.write(data)
        Path(temporary.name).replace(path)
    return path.read_bytes()


def verify(data, expected, label):
    actual = hashlib.sha256(data).hexdigest()
    if actual != expected:
        raise ValueError(f"{label}: expected SHA-256 {expected}, found {actual}")
    return data


def go_build_info(binary):
    # Go 1.18+ embeds two consecutive unsigned-varint-prefixed strings.
    # See debug/buildinfo/buildinfo.go in the matching Go source release.
    header = binary.index(b"\xff Go buildinf:")
    if binary[header + 15] & 2 == 0:
        raise ValueError("Unsupported Go build information format")
    offset = header + 32

    def read_string():
        nonlocal offset
        length = 0
        for shift in range(0, 64, 7):
            octet = binary[offset]
            offset += 1
            length |= (octet & 127) << shift
            if octet < 128:
                start = offset
                offset += length
                return binary[start:offset]
        raise ValueError("Invalid Go build information length")

    version = read_string().decode()
    records = read_string()[16:-16].decode().splitlines()
    if version != GO or f"mod\tgithub.com/bluenviron/mediamtx\t{VERSION}\t" not in records:
        raise ValueError(f"Unexpected MediaMTX or Go version: {version}")
    if any(line.startswith("=>\t") for line in records):
        raise ValueError("Review replaced Go dependencies before updating notices")
    return records


def media_archive(platform, cache, dependencies):
    name = f"mediamtx_{VERSION}_{platform}"
    url = f"https://github.com/bluenviron/mediamtx/releases/download/{VERSION}/{name}"
    for existing in dependencies.rglob(name):
        data = existing.read_bytes()
        if hashlib.sha256(data).hexdigest() == PLATFORMS[platform]:
            break
    else:
        data = verify(fetch(url, cache), PLATFORMS[platform], name)
    if platform.endswith(".zip"):
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            return archive.read("mediamtx.exe")
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        return archive.extractfile("mediamtx").read()


def is_notice(path):
    name = PurePosixPath(path).name
    return LICENSE_NAME.fullmatch(name) and not name.lower().endswith((".go", ".sh", ".py", ".js"))


def read_notices(archive):
    return {
        entry.name: archive.extractfile(entry).read()
        for entry in archive if entry.isfile() and is_notice(entry.name)
    }


def module_notices(item, cache):
    path, version, expected = item
    escaped = re.sub("[A-Z]", lambda match: "!" + match.group().lower(), path)
    url = f"https://proxy.golang.org/{escaped}/@v/{version}.zip"
    with zipfile.ZipFile(io.BytesIO(fetch(url, cache))) as archive:
        # golang.org/x/mod/sumdb/dirhash.Hash1 hashes the sorted full entry
        # names and their SHA-256 digests, independently of ZIP compression.
        summary = hashlib.sha256()
        notices = {}
        for name in sorted(archive.namelist()):
            data = archive.read(name)
            summary.update(f"{hashlib.sha256(data).hexdigest()}  {name}\n".encode())
            if is_notice(name) and not name.endswith("/"):
                notices[name.removeprefix(f"{path}@{version}/")] = data
        # gosrt imports only aes/keywrap from this module. The permissive
        # license is in its implementation header rather than a separate file.
        if path == "github.com/benburkert/openpgp":
            source = "aes/keywrap/keywrap.go"
            body = archive.read(f"{path}@{version}/{source}")
            header, separator, _ = body.partition(b"\npackage keywrap")
            if not separator or b"Copyright 2014 Matthew Endsley" not in header:
                raise ValueError(f"Review the license header in {source}")
            notices[source] = header
        actual = "h1:" + base64.b64encode(summary.digest()).decode()
        if actual != expected or not notices:
            raise ValueError(f"{path}@{version}: expected {expected}, got {actual}, {len(notices)} notices")
    return f"{path} {version}\n{url}\n{expected}", notices


def hls_notices(cache):
    base = f"https://raw.githubusercontent.com/video-dev/hls.js/{HLS}"
    lock = json.loads(verify(fetch(base + "/package-lock.json", cache), HLS_LOCK_HASH, "hls.js lock"))
    license_text = verify(fetch(base + "/LICENSE", cache), HLS_LICENSE_HASH, "hls.js LICENSE")
    url = f"https://github.com/video-dev/hls.js/releases/download/{HLS}/release.zip"
    with zipfile.ZipFile(io.BytesIO(verify(fetch(url, cache), HLS_RELEASE_HASH, url))) as archive:
        sources = json.loads(archive.read("dist/hls.min.js.map"))["sources"]
        js = archive.read("dist/hls.min.js")
    out = [(f"hls.js {HLS}\n{url}", {"LICENSE": license_text})]
    packages = set()
    for source in sources:
        if source.startswith("node_modules/"):
            parts = source.split("/")
            package_end = 3 if parts[1].startswith("@") else 2
            packages.add("/".join(parts[:package_end]))
    for path in sorted(packages):
        package = lock["packages"][path]
        data = fetch(package["resolved"], cache)
        digest = base64.b64encode(hashlib.sha512(data).digest()).decode()
        if "sha512-" + digest != package["integrity"]:
            raise ValueError(f"npm integrity check failed for {path}")
        with tarfile.open(fileobj=io.BytesIO(data)) as archive:
            notices = read_notices(archive)
        if not notices:
            raise ValueError(f"No notices in npm package {path}")
        title = f"{path.removeprefix('node_modules/')} {package['version']}\n{package['resolved']}"
        out.append((title, notices))
    return js, out


def format_sections(sections):
    lines = []
    for title, files in sections:
        lines += ["=" * 72, title, ""]
        for path, data in sorted(files.items()):
            try:
                notice = data.decode("utf-8-sig")
            except UnicodeDecodeError:
                notice = data.decode("latin-1")
            lines += [f"[{path}]", notice.replace("\r\n", "\n").rstrip(), ""]
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dependencies", type=Path, default=ROOT / ".deps")
    parser.add_argument("--cache", type=Path, default=Path(tempfile.gettempdir()) / "xplane-stream-notices")
    parser.add_argument("--output", type=Path, default=ROOT / "third-party" / f"mediamtx-{VERSION}-NOTICES.txt")
    args = parser.parse_args()
    args.cache.mkdir(parents=True, exist_ok=True)
    print(f"Checking the hls.js {HLS} release and embedded npm packages", flush=True)
    js, hls = hls_notices(args.cache)
    modules = set()
    platforms = []
    for platform in sorted(PLATFORMS):
        binary = media_archive(platform, args.cache, args.dependencies)
        records = go_build_info(binary)
        target = platform.split(".")[0]
        os_name, arch = target.split("_")
        if js not in binary or not {f"build\tGOOS={os_name}", f"build\tGOARCH={arch}"} <= set(records):
            raise ValueError(f"Unexpected browser asset or target in {platform}")
        deps = {tuple(line.split("\t")[1:]) for line in records if line.startswith("dep\t")}
        modules.update(deps)
        platforms.append(f"{target}: {len(deps)} linked Go modules, archive SHA-256 {PLATFORMS[platform]}")
        print(f"Verified the {target} release and {len(deps)} module records", flush=True)

    go_url = f"https://go.dev/dl/{GO}.src.tar.gz"
    go_source = verify(fetch(go_url, args.cache), GO_SOURCE_HASH, go_url)
    with tarfile.open(fileobj=io.BytesIO(go_source)) as archive:
        # The source release contains its runtime, standard library and vendored components.
        go_files = read_notices(archive)
    with ThreadPoolExecutor(max_workers=8) as pool:
        modules_text = list(pool.map(lambda item: module_notices(item, args.cache), sorted(modules)))
    header = "\n".join([
        f"MediaMTX {VERSION} bundled component notices", "",
        "Generated by tools/update-mediamtx-notices.py from the upstream archives.",
        "The separate MediaMTX-LICENSE covers the main program.",
        "The notices below cover the union of linked modules across these targets,",
        "the Go source distribution, and the JavaScript embedded in the HLS player.", "",
        *platforms, ""
    ])
    output = header + "\n" + format_sections([(f"Go {GO}\n{go_url}", go_files), *hls, *modules_text])
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(output, encoding="utf-8", newline="\n")
    print(f"Wrote {args.output} for {len(modules)} distinct Go dependencies")


if __name__ == "__main__":
    main()
