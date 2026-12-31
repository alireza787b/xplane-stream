#include "platform.hpp"

#include <windows.h>
#include <shellapi.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstring>
#include <cwctype>
#include <stdexcept>
#include <thread>

using namespace winrt;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;
using namespace std::chrono_literals;

namespace stream {
namespace {
std::wstring titleOf(HWND window) {
    wchar_t result[512]{};
    // Same-process GetWindowText sends a synchronous message to the simulator.
    // Keep discovery bounded when the simulator stops pumping messages at shutdown.
    if (!SendMessageTimeoutW(window, WM_GETTEXT, std::size(result), reinterpret_cast<LPARAM>(result),
                             SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, 100, nullptr)) return {};
    return result;
}

bool ownsWindow(HWND window, unsigned long pid) {
    DWORD owner{};
    return GetWindowThreadProcessId(window, &owner) && owner == pid;
}

// A connected RDP session can still be locked. Graphics Capture may keep
// supplying the last image with advancing timestamps on an inactive desktop.
bool onInputDesktop() {
    BOOL active = FALSE;
    DWORD size{};
    const auto desktop = GetThreadDesktop(GetCurrentThreadId());
    return desktop && GetUserObjectInformationW(desktop, UOI_IO, &active, sizeof(active), &size)
           && active;
}

struct Enumeration {
    unsigned long pid;
    std::vector<Window> windows;
};

BOOL CALLBACK visit(HWND window, LPARAM parameter) {
    auto& result = *reinterpret_cast<Enumeration*>(parameter);
    if (!ownsWindow(window, result.pid) || !IsWindowVisible(window)) return TRUE;
    DWORD cloaked{};
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked || GetWindow(window, GW_OWNER) != nullptr &&
        (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;

    const auto title = titleOf(window);
    if (title.empty() || title == L"X-Plane Stream") return TRUE;

    RECT rect{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))) &&
        !GetWindowRect(window, &rect)) return TRUE;
    if (rect.right - rect.left < 100 || rect.bottom - rect.top < 80) return TRUE;
    auto lower = title;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return std::towlower(c); });
    const bool main = lower.starts_with(L"x-plane") || lower.starts_with(L"x-system");
    result.windows.push_back({std::to_string(reinterpret_cast<uintptr_t>(window)), to_string(title),
        {rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top}, main});
    return TRUE;
}

class GraphicsDevice {
public:
    GraphicsDevice() {
        check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            device.put(), nullptr, context.put()));
        com_ptr<::IInspectable> inspectable;
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(device.as<IDXGIDevice>().get(), inspectable.put()));
        wrapped = inspectable.as<IDirect3DDevice>();
    }

    void read(const Direct3D11CaptureFrame& frame, int width, int height, std::vector<std::byte>& pixels) {
        const auto texture = frame.Surface().as<
            ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        com_ptr<ID3D11Texture2D> source;
        check_hresult(texture->GetInterface(__uuidof(ID3D11Texture2D), source.put_void()));
        D3D11_TEXTURE2D_DESC desc{};
        source->GetDesc(&desc);
        if (!staging || desc.Width != stagingWidth || desc.Height != stagingHeight) {
            staging = nullptr;
            stagingWidth = desc.Width;
            stagingHeight = desc.Height;
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            desc.MiscFlags = 0;
            check_hresult(device->CreateTexture2D(&desc, nullptr, staging.put()));
        }
        const int sourceWidth = std::min(static_cast<int>(desc.Width), frame.ContentSize().Width);
        const int sourceHeight = std::min(static_cast<int>(desc.Height), frame.ContentSize().Height);
        if (sourceWidth < 1 || sourceHeight < 1) return;
        context->CopyResource(staging.get(), source.get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        const int fittedWidth = std::max(1, std::min(width, height * sourceWidth / sourceHeight));
        const int fittedHeight = std::max(1, std::min(height, width * sourceHeight / sourceWidth));
        const int left = (width - fittedWidth) / 2;
        const int top = (height - fittedHeight) / 2;
        std::fill(pixels.begin(), pixels.end(), std::byte{});
        for (int y = 0; y < fittedHeight; ++y) {
            const auto* row = static_cast<const std::byte*>(mapped.pData) +
                static_cast<std::size_t>(y * sourceHeight / fittedHeight) * mapped.RowPitch;
            auto* target = pixels.data() + static_cast<std::size_t>((y + top) * width + left) * 4;
            if (sourceWidth == fittedWidth) {
                std::memcpy(target, row, static_cast<std::size_t>(fittedWidth) * 4);
                continue;
            }
            for (int x = 0; x < fittedWidth; ++x) {
                std::memcpy(target + x * 4, row + x * sourceWidth / fittedWidth * 4, 4);
            }
        }
        context->Unmap(staging.get(), 0);
    }

    IDirect3DDevice wrapped{nullptr};

private:
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<ID3D11Texture2D> staging;
    unsigned stagingWidth{}, stagingHeight{};
};
}

std::vector<Window> findWindows(unsigned long pid) {
    const auto previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Enumeration result{pid, {}};
    EnumWindows(visit, reinterpret_cast<LPARAM>(&result));
    if (previous) SetThreadDpiAwarenessContext(previous);
    return result.windows;
}

std::string discoveryHint() {
    return "Open the simulator view or pop out an instrument.";
}

void captureWindow(const std::string& id, unsigned long pid, int width, int height,
                   int fps, const FrameSink& sink) {
    uintptr_t number{};
    const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), number);
    const auto window = reinterpret_cast<HWND>(number);
    if (error != std::errc{} || end != id.data() + id.size() || !ownsWindow(window, pid)) {
        throw std::runtime_error("The selected simulator window is unavailable.");
    }
    try {
        init_apartment(apartment_type::multi_threaded);
        if (!GraphicsCaptureSession::IsSupported()) {
            throw std::runtime_error("Windows Graphics Capture is unavailable in this session.");
        }
        GraphicsDevice graphics;
        const auto interop = get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        GraphicsCaptureItem item{nullptr};
        check_hresult(interop->CreateForWindow(window, guid_of<IGraphicsCaptureItem>(), put_abi(item)));
        auto size = item.Size();
        if (size.Width < 1 || size.Height < 1) throw std::runtime_error("Restore the selected window.");
        const auto pool = Direct3D11CaptureFramePool::CreateFreeThreaded(graphics.wrapped,
            DirectXPixelFormat::B8G8R8A8UIntNormalized, 3, size);
        const auto session = pool.CreateCaptureSession(item);
        session.IsCursorCaptureEnabled(false);
        session.StartCapture();

        std::vector<std::byte> pixels(static_cast<std::size_t>(width) * height * 4);
        const auto interval = std::chrono::microseconds(1'000'000 / fps);
        auto next = std::chrono::steady_clock::now();
        auto lastFrame = next;
        bool received = false;
        while (ownsWindow(window, pid) && IsWindowVisible(window) && !IsIconic(window)) {
            if (!onInputDesktop()) {
                // Allow a brief secure-desktop prompt. Never feed cached pixels
                // to the encoder while the simulator desktop is unavailable.
                received = false;
                if (std::chrono::steady_clock::now() - lastFrame > 4s) {
                    throw std::runtime_error("Return to the unlocked simulator desktop and restart streaming.");
                }
                std::this_thread::sleep_for(100ms);
                continue;
            }
            Direct3D11CaptureFrame latest{nullptr};
            // Acquire only the newest frame in the bounded pool.
            for (int i = 0; i < 3; ++i) {
                auto frame = pool.TryGetNextFrame();
                if (!frame) break;
                latest = std::move(frame);
            }
            if (latest) {
                const auto contentSize = latest.ContentSize();
                if (contentSize.Width > 0 && contentSize.Height > 0 &&
                    (contentSize.Width != size.Width || contentSize.Height != size.Height)) {
                    latest.Close();
                    size = contentSize;
                    pool.Recreate(graphics.wrapped, DirectXPixelFormat::B8G8R8A8UIntNormalized, 3, size);
                } else {
                    graphics.read(latest, width, height, pixels);
                    latest.Close();
                    lastFrame = std::chrono::steady_clock::now();
                    received = true;
                }
            }
            if (std::chrono::steady_clock::now() - lastFrame > 4s) {
                throw std::runtime_error("The simulator window stopped producing frames. Restore it and try again.");
            }
            if (received && !sink(pixels)) break;
            next = std::max(next + interval, std::chrono::steady_clock::now());
            std::this_thread::sleep_until(next);
        }
        session.Close();
        pool.Close();
        if (!ownsWindow(window, pid) || !IsWindowVisible(window) || IsIconic(window)) {
            throw std::runtime_error("The selected simulator window closed or was minimized.");
        }
    } catch (const hresult_error& error) {
        throw std::runtime_error("Windows Graphics Capture failed: " + to_string(error.message()));
    }
}

bool openWebLink(const char* httpsUrl) {
    const auto target = to_hstring(httpsUrl);
    const auto result = ShellExecuteW(GetForegroundWindow(), L"open", target.c_str(),
                                      nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32;
}

bool copyToClipboard(const std::string& value) {
    const auto wide = to_hstring(value);
    const auto bytes = (wide.size() + 1) * sizeof(wchar_t);
    const auto storage = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!storage) return false;
    auto* memory = GlobalLock(storage);
    if (!memory) {
        GlobalFree(storage);
        return false;
    }
    std::memcpy(memory, wide.c_str(), bytes);
    GlobalUnlock(storage);
    const auto window = GetForegroundWindow();
    if (!OpenClipboard(window)) {
        GlobalFree(storage);
        return false;
    }
    const bool success = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, storage);
    CloseClipboard();
    if (!success) GlobalFree(storage);
    return success;
}
}  // namespace stream
