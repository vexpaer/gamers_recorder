#include "gamers_recorder/capture/video_capture.hpp"

#include <algorithm>
#include <chrono>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <psapi.h>
#ifndef WDA_NONE
#define WDA_NONE 0x00000000
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#endif

namespace gamers_recorder {

VideoCaptureEngine::VideoCaptureEngine() = default;

VideoCaptureEngine::~VideoCaptureEngine() {
    stop();
}

CaptureBackendKind VideoCaptureEngine::select_optimal_backend(CaptureTargetType target_type) {
    // Section 12.1:
    // - Windows Graphics Capture for specific windows, mouse-selected windows, active window follow, specific monitors
    // - DXGI Desktop Duplication for entire monitor, multi-monitor combined, screen region, and fullscreen DirectX games
    switch (target_type) {
        case CaptureTargetType::SpecificWindow:
        case CaptureTargetType::MouseSelectedWindow:
        case CaptureTargetType::ActiveWindowFollow:
        case CaptureTargetType::SpecificMonitor:
            return CaptureBackendKind::WindowsGraphicsCapture;
        case CaptureTargetType::EntireMonitor:
        case CaptureTargetType::MultiMonitorCombined:
        case CaptureTargetType::ScreenRegion:
        case CaptureTargetType::FullscreenGame:
        default:
            return CaptureBackendKind::DxgiDesktopDuplication;
    }
}

bool VideoCaptureEngine::initialize(const CaptureTargetSpec& target, bool hdr_enabled, bool capture_cursor) {
    std::lock_guard<std::mutex> lock(mutex_);
    target_ = target;
    hdr_enabled_ = hdr_enabled;
    capture_cursor_ = capture_cursor;
    backend_kind_ = select_optimal_backend(target.type);
    active_dimensions_ = target.region;
    if (active_dimensions_.width <= 0) active_dimensions_.width = 1920;
    if (active_dimensions_.height <= 0) active_dimensions_.height = 1080;

#ifdef _WIN32
    if (!d3d11_device_) {
        D3D_FEATURE_LEVEL feature_levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        D3D_FEATURE_LEVEL created_level{};
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        if (FAILED(D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                feature_levels, 2, D3D11_SDK_VERSION, &dev, &created_level, &ctx))) {
            // Retry without VIDEO_SUPPORT flag on headless/virtual GPUs
            D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                feature_levels, 2, D3D11_SDK_VERSION, &dev, &created_level, &ctx);
        }
        d3d11_device_ = dev;
        d3d11_context_ = ctx;
    }
#endif

    capturing_.store(true);
    return true;
}

bool VideoCaptureEngine::switch_target(const CaptureTargetSpec& new_target) {
    std::lock_guard<std::mutex> lock(mutex_);
    target_ = new_target;
    backend_kind_ = select_optimal_backend(new_target.type);
    if (new_target.region.width > 0 && new_target.region.height > 0) {
        active_dimensions_ = new_target.region;
    }
    return true;
}

void VideoCaptureEngine::stop() {
    capturing_.store(false);
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef _WIN32
    if (d3d11_context_) {
        static_cast<ID3D11DeviceContext*>(d3d11_context_)->Release();
        d3d11_context_ = nullptr;
    }
    if (d3d11_device_) {
        static_cast<ID3D11Device*>(d3d11_device_)->Release();
        d3d11_device_ = nullptr;
    }
#endif
}

CaptureTargetSpec VideoCaptureEngine::current_target() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return target_;
}

ScreenRect VideoCaptureEngine::current_capture_dimensions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_dimensions_;
}

void VideoCaptureEngine::adapt_to_window_geometry(int32_t new_x, int32_t new_y, int32_t new_width, int32_t new_height) {
    std::lock_guard<std::mutex> lock(mutex_);
    // Ensure even dimensions for hardware video encoders (NVENC/AMF/QSV require mod-2)
    int32_t even_w = std::max<int32_t>(64, (new_width / 2) * 2);
    int32_t even_h = std::max<int32_t>(36, (new_height / 2) * 2);
    active_dimensions_ = ScreenRect{new_x, new_y, even_w, even_h};
    target_.region = active_dimensions_;
}

bool VideoCaptureEngine::exclude_window_from_capture(uint64_t hwnd, bool exclude) {
    if (hwnd == 0) return false;
#ifdef _WIN32
    DWORD affinity = exclude ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
    return SetWindowDisplayAffinity(reinterpret_cast<HWND>(hwnd), affinity) != FALSE;
#else
    (void)exclude;
    return true;
#endif
}

std::vector<MonitorDescriptor> VideoCaptureEngine::enumerate_monitors() {
    std::vector<MonitorDescriptor> list;
#ifdef _WIN32
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR hMon, HDC, LPRECT, LPARAM lParam) -> BOOL {
            auto* vec = reinterpret_cast<std::vector<MonitorDescriptor>*>(lParam);
            MONITORINFOEXA mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoA(hMon, &mi)) {
                MonitorDescriptor d;
                d.index = static_cast<int32_t>(vec->size());
                d.device_name = mi.szDevice;
                d.bounds.x = mi.rcMonitor.left;
                d.bounds.y = mi.rcMonitor.top;
                d.bounds.width = mi.rcMonitor.right - mi.rcMonitor.left;
                d.bounds.height = mi.rcMonitor.bottom - mi.rcMonitor.top;
                d.is_primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
                vec->push_back(d);
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&list));
#endif
    if (list.empty()) {
        MonitorDescriptor primary;
        primary.index = 0;
        primary.device_name = "\\\\.\\DISPLAY1";
        primary.bounds = ScreenRect{0, 0, 1920, 1080};
        primary.is_primary = true;
        list.push_back(primary);
    }
    return list;
}

std::vector<WindowDescriptor> VideoCaptureEngine::enumerate_windows() {
    std::vector<WindowDescriptor> list;
#ifdef _WIN32
    EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            if (!IsWindowVisible(hwnd)) return TRUE;
            char title[256] = {0};
            if (GetWindowTextA(hwnd, title, sizeof(title)) <= 0) return TRUE;
            RECT rc{};
            GetWindowRect(hwnd, &rc);
            if (rc.right - rc.left < 64 || rc.bottom - rc.top < 36) return TRUE;

            WindowDescriptor wd;
            wd.hwnd = reinterpret_cast<uint64_t>(hwnd);
            wd.title = title;
            wd.bounds = ScreenRect{rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top};

            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid != 0) {
                HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                if (hProc) {
                    char path[MAX_PATH] = {0};
                    DWORD sz = MAX_PATH;
                    if (QueryFullProcessImageNameA(hProc, 0, path, &sz)) {
                        std::string p(path);
                        auto slash = p.find_last_of("/\\");
                        wd.exe_name = (slash != std::string::npos) ? p.substr(slash + 1) : p;
                    }
                    CloseHandle(hProc);
                }
            }
            reinterpret_cast<std::vector<WindowDescriptor>*>(lParam)->push_back(std::move(wd));
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&list));
#endif
    return list;
}

WindowDescriptor VideoCaptureEngine::get_foreground_window_info() {
    WindowDescriptor wd;
    wd.title = "Windows Desktop";
    wd.exe_name = "explorer.exe";
#ifdef _WIN32
    HWND hwnd = GetForegroundWindow();
    if (hwnd) {
        wd.hwnd = reinterpret_cast<uint64_t>(hwnd);
        char title[256] = {0};
        if (GetWindowTextA(hwnd, title, sizeof(title)) > 0) {
            wd.title = title;
        }
        RECT rc{};
        if (GetWindowRect(hwnd, &rc)) {
            wd.bounds = ScreenRect{rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top};
        }
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != 0) {
            HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (hProc) {
                char path[MAX_PATH] = {0};
                DWORD sz = MAX_PATH;
                if (QueryFullProcessImageNameA(hProc, 0, path, &sz)) {
                    std::string p(path);
                    auto slash = p.find_last_of("/\\");
                    wd.exe_name = (slash != std::string::npos) ? p.substr(slash + 1) : p;
                }
                CloseHandle(hProc);
            }
        }
    }
#endif
    return wd;
}

WindowDescriptor VideoCaptureEngine::get_window_at_cursor() {
#ifdef _WIN32
    POINT pt{};
    if (GetCursorPos(&pt)) {
        HWND hwnd = WindowFromPoint(pt);
        if (hwnd) {
            HWND root = GetAncestor(hwnd, GA_ROOT);
            if (root) hwnd = root;
            WindowDescriptor wd;
            wd.hwnd = reinterpret_cast<uint64_t>(hwnd);
            char title[256] = {0};
            GetWindowTextA(hwnd, title, sizeof(title));
            wd.title = title;
            RECT rc{};
            GetWindowRect(hwnd, &rc);
            wd.bounds = ScreenRect{rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top};
            return wd;
        }
    }
#endif
    return get_foreground_window_info();
}

void VideoCaptureEngine::set_frame_callback(FrameCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    frame_cb_ = std::move(cb);
}

void VideoCaptureEngine::set_app_switch_callback(AppSwitchCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    app_switch_cb_ = std::move(cb);
}

CapturedGpuFrame VideoCaptureEngine::capture_next_frame() {
    CapturedGpuFrame frame;
    FrameCallback cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        frame.frame_number = ++frame_counter_;
        using namespace std::chrono;
        frame.timestamp_qpc_us = duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
        frame.unix_time_ms = current_unix_ms();
        frame.width = static_cast<uint32_t>(active_dimensions_.width);
        frame.height = static_cast<uint32_t>(active_dimensions_.height);
        frame.is_hdr_10bit = hdr_enabled_;
        frame.cursor_visible = capture_cursor_;
        frame.d3d11_texture_ptr = d3d11_device_;
        cb = frame_cb_;
    }
    if (cb) {
        cb(frame);
    }
    return frame;
}

}  // namespace gamers_recorder
