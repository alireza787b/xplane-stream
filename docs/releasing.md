# Releasing X-Plane Stream

The build workflow packages and smoke-tests four archives for Windows x64, Linux x64, Intel Mac, and Apple Silicon Mac. A tag starting with `v` also creates a GitHub Release draft after all four jobs pass. The draft gets the tested archives and `SHA256SUMS`. Tags with a suffix such as `-preview.1` are marked as prereleases.

## Prepare a draft

1. Confirm `main` is green. Update the version in the `project()` line in `CMakeLists.txt` if the next release has a new base version.
2. Push an annotated tag for the desired commit. The tag must match the CMake base version. Increment the preview number when building a replacement.

```sh
git tag -a v0.1.0-preview.2 -m "X-Plane Stream 0.1.0 preview 2"
git push origin v0.1.0-preview.2
```

3. Open the tag's workflow run. When it passes, confirm the draft has four platform packages and one checksum file. Review the notes for download guidance and known limitations.

## Publish

- For a preview, label the simulator and operating systems actually tested. Retain the prerelease marking.
- For a stable release, finish the [simulator acceptance checks](manual-verification.md) and record results. Verify the archive in a clean environment on each supported platform.
- For macOS, sign the executable sidecars and plugin with a Developer ID, notarize the distribution and verify Gatekeeper on a clean Mac. Update the final archive checksums after signing and notarization.
- Review [NOTICE](../NOTICE) against the shipped binaries. For a MediaMTX update, regenerate and review the embedded dependency notices from the exact binaries you intend to ship. See the [MediaMTX license page](https://mediamtx.org/docs/misc/license).
- Publish the reviewed draft in GitHub. Put subsequent binary changes under a new version and tag.

Run `python tools/update-mediamtx-notices.py` from the repository root to regenerate the MediaMTX notice bundle. Commit the regenerated notice file alongside an update to the pinned MediaMTX archives.

The workflow stops at a draft. Current CI packages are unsigned.
