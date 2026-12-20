# Build and package

For applications that drive an installed plugin, see the [CLI integration guide](automation.md#developer-integration). The `stream-control` CTest runs the bundled CLI against the controller without starting X-Plane. It is included when CMake finds Python 3.8 or newer.

CMake 3.22 or newer and a C++20 compiler are required. The CI matrix builds Windows x64 with Visual Studio 2022, Linux x64 with GCC, and Apple Silicon and Intel macOS with Apple Clang. Use MSVC and the Windows SDK on Windows, Xcode on macOS, and `pkg-config` plus the OpenGL, GLib, XCB, XCB Composite, and XCB Res development packages on Linux. Install `xvfb` and `xauth` to run the Linux capture test.

On macOS, ScreenCaptureKit lives in the capture executable. Its main thread opens the helper's own WindowServer connection before querying sources or starting a stream. The simulator module enumerates window metadata and leaves pixel capture to the helper. Run `xplane-stream-capture --check-window-server` from the plugin's `bin` folder to test this startup step without requesting screen recording. Exit code 77 means the process has no desktop session.

## Build the plugin

Run these commands from the repository root. Replace the platform value with `windows_amd64.zip`, `linux_amd64.tar.gz`, `darwin_amd64.tar.gz`, or `darwin_arm64.tar.gz`.

```sh
python tools/fetch-dependencies.py --platform PLATFORM --sdk-only
cmake -S . -B build -DXPLANE_SDK=.deps/SDK -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --prefix stage --config Release
```

The SDK fetch verifies the SHA-256 of Laminar Research's SDK 4.4.0-r2 archive. To use an existing SDK, point `XPLANE_SDK` to the directory containing its `CHeaders` and `Libraries` directories.

The staged `X-Plane Stream` folder has a platform subfolder containing `X-Plane Stream.xpl` and a `bin` folder containing the capture helper. For local development, put compatible FFmpeg and MediaMTX executables named `ffmpeg` and `mediamtx` beside the capture helper, with the `.exe` extension on Windows. The plugin uses an FFmpeg build with `libx264`, RTSP networking, and optional platform hardware encoders.

## Assemble the complete archive

Install NASM, Make, and pkg-config or pkgconf. On Windows run the FFmpeg build script inside MSYS2 UCRT64 with the MinGW-w64 UCRT GCC, NASM, and pkgconf packages, plus MSYS make and diffutils. Build the X-Plane plugin with MSVC.

```sh
python tools/fetch-dependencies.py --platform PLATFORM
bash tools/build-ffmpeg.sh .deps .deps/ffmpeg
python tools/package-release.py --platform PLATFORM --check
```

The media fetch verifies the SHA-256 of the platform MediaMTX 1.22.1 release archive and the FFmpeg, x264, and NVIDIA codec-header source archives. The build script configures FFmpeg with libx264 and NVENC on Windows and Linux or VideoToolbox on macOS. The resulting archives in `dist` include the FFmpeg source and build scripts next to the executable's licenses. The FFmpeg subprocess has its own GPL license. See [NOTICE](../NOTICE) for details.

The package check extracts the finished archive and sends synthetic H.264 video through its bundled binaries. For manual simulator testing, see the [verification checklist](manual-verification.md).

CI saves a ZIP on Windows and a `.tar.gz` on Linux and macOS. Local builds default to the project's `-dev` version. Set `XPSTREAM_VERSION` at CMake configure time to match a release tag, excluding the leading `v`. The plugin's About panel and archive filename use that value. See [releasing](releasing.md) for tag builds, checksums, and platform release checks.
