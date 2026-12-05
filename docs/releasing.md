# Releasing X-Plane Stream

The build workflow packages and smoke-tests four archives for Windows x64, Linux x64, Intel Mac, and Apple Silicon Mac. A tag starting with `v` also creates a GitHub Release draft after all four jobs pass. The draft gets the tested archives and `SHA256SUMS`. Tags with a suffix such as `-beta.1` are marked as prereleases.

## Prepare a draft

1. Confirm `main` is green. Update the version in the `project()` line in `CMakeLists.txt` if the next release has a new base version.
2. Push an annotated tag for the desired commit. The tag must match the CMake base version. Increment the prerelease number when building a replacement.

```sh
git tag -a v0.2.0-beta.2 -m "X-Plane Stream 0.2.0 beta 2"
git push origin v0.2.0-beta.2
```

3. Open the tag's workflow run. When it passes, confirm the draft has four platform packages and one checksum file. Review the notes for download guidance and known limitations.

## Publish

- For a beta, list the simulator and operating systems tested. Retain the prerelease marking.
- For a stable release, finish the [simulator acceptance checks](manual-verification.md) and record results. Verify the archive in a clean environment on each supported platform.
- For macOS, sign the executable sidecars and plugin with a Developer ID, notarize the distribution and verify Gatekeeper on a clean Mac. Update the final archive checksums after signing and notarization.
- Review [NOTICE](../NOTICE) against the shipped binaries. For a MediaMTX update, regenerate and review the embedded dependency notices from the exact binaries you intend to ship. See the [MediaMTX license page](https://mediamtx.org/docs/misc/license).
- Publish the reviewed draft in GitHub. Put subsequent binary changes under a new version and tag.

Run `python tools/update-mediamtx-notices.py` from the repository root to regenerate the MediaMTX notice bundle. Commit the regenerated notice file alongside an update to the pinned MediaMTX archives.

The workflow stops at a draft. Current CI packages are unsigned.

## Community listing

For a public freeware release, use **Downloads → Submit a file → Utilities** on X-Plane.org. Use GitHub Releases as the source for versioned platform archives and checksums. If the submission form accepts an external download link, use the specific release page. For an uploaded mirror, attach the original packages for that tag. [Downloads](https://forums.x-plane.org/files/) · [Utilities](https://forums.x-plane.org/files/category/9-utilities/)

Attach the [project cover](assets/xplane-stream-cover.jpg) and a real screenshot of a stream in use. State the release version, supported packages, and tested platforms. Link the [quick start](quick-start.md) and [verification status](verification-status.md). For forum images, use JPG files at or below 1280 × 1024 pixels. [X-Plane.org image policy](https://forums.x-plane.org/announcement/2-screenshot-policy/)

Laminar Research's [Third Party Announcements forum](https://community.x-plane.com/forum/28-third-party-announcements-%E2%9A%A0%EF%B8%8F/) is a separate place to announce the release and point readers to GitHub.
